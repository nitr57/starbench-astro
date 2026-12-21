// SPDX-License-Identifier: GPL-3.0-or-later

// Shapes of selections: their coverage of the pixels (the method and its sources are at the top
// of starbench/selection_shape.h), and Document::select_shape.

#include "document/document_implementation.h"
#include "document/mixing.h"
#include "document/selection_making.h"
#include "process/parallel.h"

#include <starbench/document.h>
#include <starbench/selection_shape.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <memory>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

/// Rows of pixels per block of the parallel loop.
constexpr std::size_t rows_per_block = 8;
constexpr double line_weight = 1.0 / static_cast<double>(shape_sub_scanlines);

/// The height of sub-scanline k of row j.
double line_height(std::size_t row, std::size_t k) {
    return static_cast<double>(row) +
           (static_cast<double>(k) + 0.5) / static_cast<double>(shape_sub_scanlines);
}

/// The coverage of one row of pixels, gathered over its sub-scanlines: for each pixel the
/// number of lines whose inside covers it wholly (as differences between neighbours, so that a
/// long interval costs two entries) and the lengths of the parts of the lines that cover it in
/// part.
class RowCoverage {
  public:
    explicit RowCoverage(std::size_t width) : width_(width), whole_(width + 1), partial_(width) {}

    void clear() {
        std::fill(whole_.begin(), whole_.end(), 0);
        std::fill(partial_.begin(), partial_.end(), 0.0);
    }

    /// Adds the interval from a to b of one line, clipped to the row.
    void add(double a, double b) {
        const double extent = static_cast<double>(width_);
        a = std::max(a, 0.0);
        b = std::min(b, extent);
        if (!(a < b)) {
            return;
        }
        const auto first = static_cast<std::size_t>(std::floor(a));
        const auto last = std::min(static_cast<std::size_t>(std::floor(b)), width_);
        if (first == last) {
            partial_[first] += b - a;
            return;
        }
        partial_[first] += static_cast<double>(first + 1) - a;
        if (first + 1 < last) {
            ++whole_[first + 1];
            --whole_[last];
        }
        if (last < width_) {
            partial_[last] += b - static_cast<double>(last);
        }
    }

    /// Writes the coverage of the row.
    void write(float* row) const {
        std::int64_t whole = 0;
        for (std::size_t x = 0; x < width_; ++x) {
            whole += whole_[x];
            const double covered = (static_cast<double>(whole) + partial_[x]) * line_weight;
            row[x] = static_cast<float>(std::clamp(covered, 0.0, 1.0));
        }
    }

  private:
    std::size_t width_;
    std::vector<std::int64_t> whole_;
    std::vector<double> partial_;
};

/// An edge of a polygon that is not horizontal, from its upper end to its lower end.
struct Edge {
    double top = 0.0;
    double bottom = 0.0;
    double x_top = 0.0;
    double x_bottom = 0.0;
    /// +1 if the polygon runs downwards along the edge, -1 if upwards.
    int direction = 1;

    /// Where the edge crosses the line at height y, for top <= y < bottom.
    [[nodiscard]] double x_at(double y) const {
        return x_top + (x_bottom - x_top) * ((y - top) / (bottom - top));
    }
};

/// The edges of a polygon, sorted by their upper end.
std::vector<Edge> polygon_edges(const std::vector<ShapePoint>& points) {
    std::vector<Edge> edges;
    if (points.size() < 3) {
        return edges;
    }
    edges.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const ShapePoint& from = points[i];
        const ShapePoint& to = points[(i + 1) % points.size()];
        if (from.y == to.y) {
            continue;
        }
        if (from.y < to.y) {
            edges.push_back(Edge{from.y, to.y, from.x, to.x, 1});
        } else {
            edges.push_back(Edge{to.y, from.y, to.x, from.x, -1});
        }
    }
    std::stable_sort(edges.begin(), edges.end(),
                     [](const Edge& a, const Edge& b) { return a.top < b.top; });
    return edges;
}

/// The rows from first to last (exclusive) that the heights from top to bottom touch.
struct RowRange {
    std::size_t first = 0;
    std::size_t last = 0;
};

RowRange rows_between(double top, double bottom, std::size_t height) {
    const double extent = static_cast<double>(height);
    if (!(top < bottom) || bottom <= 0.0 || top >= extent) {
        return {};
    }
    const auto first = static_cast<std::size_t>(std::floor(std::max(top, 0.0)));
    const auto last = static_cast<std::size_t>(std::ceil(std::min(bottom, extent)));
    return RowRange{first, std::min(last, height)};
}

/// Fills the rows of the image outside the range with 0 and calls fill(row, samples) for the rows
/// within it, block by block on the threads of the context.
template <typename Fill>
void fill_rows(Image& image, RowRange range, const ExecutionContext& context, const Fill& fill) {
    const std::size_t width = image.width();
    float* samples = image.samples().data();
    detail::parallel_for(
        image.height(), rows_per_block, context,
        [&](std::size_t begin, std::size_t end) { fill(begin, end, range, samples, width); });
}

Image rectangle_coverage(const ShapePoint& a, const ShapePoint& b, std::size_t width,
                         std::size_t height, const ExecutionContext& context) {
    const double left = std::min(a.x, b.x);
    const double right = std::max(a.x, b.x);
    const double top = std::min(a.y, b.y);
    const double bottom = std::max(a.y, b.y);
    // The overlap of the unit interval from i to i + 1 with the interval from low to high.
    const auto overlap = [](double low, double high, std::size_t i) {
        const double begin = std::max(low, static_cast<double>(i));
        const double end = std::min(high, static_cast<double>(i + 1));
        return std::max(0.0, end - begin);
    };
    std::vector<double> across(width);
    for (std::size_t x = 0; x < width; ++x) {
        across[x] = overlap(left, right, x);
    }
    Image image = Image::uninitialized(width, height, 1);
    fill_rows(image, rows_between(top, bottom, height), context,
              [&](std::size_t begin, std::size_t end, RowRange range, float* samples,
                  std::size_t row_width) {
                  for (std::size_t y = begin; y < end; ++y) {
                      float* row = samples + y * row_width;
                      const double down =
                          y >= range.first && y < range.last ? overlap(top, bottom, y) : 0.0;
                      for (std::size_t x = 0; x < row_width; ++x) {
                          row[x] = static_cast<float>(std::min(1.0, across[x] * down));
                      }
                  }
              });
    return image;
}

Image ellipse_coverage(const ShapePoint& a, const ShapePoint& b, double rotation, std::size_t width,
                       std::size_t height, const ExecutionContext& context) {
    const double left = std::min(a.x, b.x);
    const double right = std::max(a.x, b.x);
    const double top = std::min(a.y, b.y);
    const double bottom = std::max(a.y, b.y);
    const double centre_x = (left + right) / 2.0;
    const double centre_y = (top + bottom) / 2.0;
    const double half_width = (right - left) / 2.0;
    const double half_height = (bottom - top) / 2.0;
    // On a horizontal scan line the chord of a rotated ellipse shifts linearly with y.
    // The projected vertical radius h and the half-chord at the centre satisfy
    // h * half_chord = half_width * half_height (rotation preserves area).
    double h = half_height;
    double radius = half_width;
    double shift = 0.0;
    RowRange rows = half_width > 0.0 ? rows_between(top, bottom, height) : RowRange{};
    const double degrees = std::remainder(rotation, 180.0);
    if (degrees != 0.0 && half_width != half_height && half_width > 0.0 && half_height > 0.0) {
        if (std::abs(degrees) == 90.0) {
            std::swap(h, radius);
        } else {
            const double angle = degrees * std::numbers::pi / 180.0;
            const double c = std::cos(angle);
            const double s = std::sin(angle);
            h = std::hypot(half_width * s, half_height * c);
            radius = half_width * (half_height / h);
            shift = (half_width * half_width - half_height * half_height) * s * c / h;
        }
        rows = rows_between(centre_y - h, centre_y + h, height);
    }
    Image image = Image::uninitialized(width, height, 1);
    fill_rows(image, rows, context,
              [&](std::size_t begin, std::size_t end, RowRange range, float* samples,
                  std::size_t row_width) {
                  RowCoverage coverage(row_width);
                  for (std::size_t y = begin; y < end; ++y) {
                      float* row = samples + y * row_width;
                      if (y < range.first || y >= range.last) {
                          std::fill(row, row + row_width, 0.0F);
                          continue;
                      }
                      coverage.clear();
                      for (std::size_t k = 0; k < shape_sub_scanlines; ++k) {
                          const double t = (line_height(y, k) - centre_y) / h;
                          if (t * t < 1.0) {
                              const double middle = centre_x + shift * t;
                              const double half_chord = radius * std::sqrt(1.0 - t * t);
                              coverage.add(middle - half_chord, middle + half_chord);
                          }
                      }
                      coverage.write(row);
                  }
              });
    return image;
}

Image polygon_coverage(const std::vector<ShapePoint>& points, std::size_t width, std::size_t height,
                       const ExecutionContext& context) {
    const std::vector<Edge> edges = polygon_edges(points);
    RowRange rows;
    if (!edges.empty()) {
        double top = edges.front().top;
        double bottom = top;
        for (const Edge& edge : edges) {
            bottom = std::max(bottom, edge.bottom);
        }
        rows = rows_between(top, bottom, height);
    }
    Image image = Image::uninitialized(width, height, 1);
    fill_rows(image, rows, context,
              [&](std::size_t begin, std::size_t end, RowRange range, float* samples,
                  std::size_t row_width) {
                  const std::size_t inside_begin = std::max(begin, range.first);
                  const std::size_t inside_end = std::min(end, range.last);
                  for (std::size_t y = begin; y < end; ++y) {
                      if (y < inside_begin || y >= inside_end) {
                          std::fill(samples + y * row_width, samples + (y + 1) * row_width, 0.0F);
                      }
                  }
                  if (inside_begin >= inside_end) {
                      return;
                  }
                  // The edges that reach into these rows, in the order of their upper ends.
                  const double block_top = static_cast<double>(inside_begin);
                  const double block_bottom = static_cast<double>(inside_end);
                  std::vector<const Edge*> candidates;
                  for (const Edge& edge : edges) {
                      if (edge.top >= block_bottom) {
                          break;
                      }
                      if (edge.bottom > block_top) {
                          candidates.push_back(&edge);
                      }
                  }
                  // The scan line from Foley et al. (see starbench/selection_shape.h): the active
                  // edges are those that the line crosses, top <= y < bottom; edges join the list
                  // as the line reaches their upper end and leave it at their lower end.
                  std::vector<const Edge*> active;
                  std::vector<std::pair<double, int>> crossings;
                  std::size_t next = 0;
                  RowCoverage coverage(row_width);
                  for (std::size_t y = inside_begin; y < inside_end; ++y) {
                      coverage.clear();
                      for (std::size_t k = 0; k < shape_sub_scanlines; ++k) {
                          const double line = line_height(y, k);
                          while (next < candidates.size() && candidates[next]->top <= line) {
                              active.push_back(candidates[next]);
                              ++next;
                          }
                          std::erase_if(active,
                                        [line](const Edge* edge) { return edge->bottom <= line; });
                          crossings.clear();
                          for (const Edge* edge : active) {
                              crossings.emplace_back(edge->x_at(line), edge->direction);
                          }
                          std::sort(crossings.begin(), crossings.end());
                          // The non-zero winding rule: inside where the sum of the directions of
                          // the edges crossed so far, from the left, is not 0.
                          int winding = 0;
                          double start = 0.0;
                          for (const auto& [x, direction] : crossings) {
                              const int before = winding;
                              winding += direction;
                              if (before == 0 && winding != 0) {
                                  start = x;
                              } else if (before != 0 && winding == 0) {
                                  coverage.add(start, x);
                              }
                          }
                      }
                      coverage.write(samples + y * row_width);
                  }
              });
    return image;
}

/// Keep the exact overlap calculation for every quarter turn. At other angles use the
/// same clipped, antialiased scan lines as any other four-sided polygon.
Image rotated_rectangle(const ShapePoint& a, const ShapePoint& b, double rotation,
                        std::size_t width, std::size_t height, const ExecutionContext& context) {
    const double degrees = std::remainder(rotation, 180.0);
    if (degrees == 0.0 || a.x == b.x || a.y == b.y) {
        return rectangle_coverage(a, b, width, height, context);
    }
    const double cx = (a.x + b.x) / 2.0;
    const double cy = (a.y + b.y) / 2.0;
    const double dx = std::abs(b.x - a.x) / 2.0;
    const double dy = std::abs(b.y - a.y) / 2.0;
    if (std::abs(degrees) == 90.0) {
        return rectangle_coverage({cx - dy, cy - dx}, {cx + dy, cy + dx}, width, height, context);
    }
    const double angle = degrees * std::numbers::pi / 180.0;
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    const auto corner = [&](double x, double y) {
        return ShapePoint{cx + c * x - s * y, cy + s * x + c * y};
    };
    return polygon_coverage({corner(-dx, -dy), corner(dx, -dy), corner(dx, dy), corner(-dx, dy)},
                            width, height, context);
}

std::string number_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// The words of a step that made the selection from a shape.
std::string shape_description(const SelectionShape& shape, double feather,
                              SelectionCombination combination) {
    struct Words {
        const char* title;
        const char* noun;
    };
    Words words{"Rectangle", "a rectangle"};
    switch (shape.kind) {
    case ShapeKind::rectangle:
        break;
    case ShapeKind::ellipse:
        words = {"Ellipse", "an ellipse"};
        break;
    case ShapeKind::polygon:
        words = {"Polygon", "a polygon"};
        break;
    case ShapeKind::lasso:
        words = {"Lasso", "a lasso shape"};
        break;
    }
    std::string text;
    switch (combination) {
    case SelectionCombination::replace:
        text = std::string(words.title) + " selection";
        break;
    case SelectionCombination::add:
        text = "Add " + std::string(words.noun) + " to the selection";
        break;
    case SelectionCombination::subtract:
        text = "Subtract " + std::string(words.noun) + " from the selection";
        break;
    case SelectionCombination::intersect:
        text = "Intersect the selection with " + std::string(words.noun);
        break;
    }
    if (shape.rotation != 0.0) {
        text += " (" + number_text(shape.rotation) + "°)";
    }
    return text + detail::feather_words(feather);
}

} // namespace

SelectionShape SelectionShape::rectangle(double left, double top, double right, double bottom) {
    return SelectionShape{ShapeKind::rectangle, {{left, top}, {right, bottom}}};
}

SelectionShape SelectionShape::ellipse(double left, double top, double right, double bottom,
                                       double rotation) {
    return SelectionShape{ShapeKind::ellipse, {{left, top}, {right, bottom}}, rotation};
}

SelectionShape SelectionShape::polygon(std::vector<ShapePoint> points) {
    return SelectionShape{ShapeKind::polygon, std::move(points)};
}

SelectionShape SelectionShape::lasso(std::vector<ShapePoint> points) {
    return SelectionShape{ShapeKind::lasso, std::move(points)};
}

std::optional<std::string> shape_problem(const SelectionShape& shape) {
    const bool boxed = shape.kind == ShapeKind::rectangle || shape.kind == ShapeKind::ellipse;
    if (!std::isfinite(shape.rotation) || (!boxed && shape.rotation != 0.0)) {
        return "Only a rectangle or ellipse can have a rotation, and its angle must be finite.";
    }
    if (boxed && shape.points.size() != 2) {
        return std::string(shape.kind == ShapeKind::rectangle ? "A rectangle" : "An ellipse") +
               " needs two opposite corners, but " + std::to_string(shape.points.size()) +
               (shape.points.size() == 1 ? " point was" : " points were") + " given.";
    }
    for (std::size_t i = 0; i < shape.points.size(); ++i) {
        const ShapePoint& point = shape.points[i];
        for (const double value : {point.x, point.y}) {
            if (!std::isfinite(value) || std::abs(value) > largest_shape_coordinate) {
                return "Point " + std::to_string(i + 1) + " of the shape has the coordinate " +
                       number_text(value) +
                       "; coordinates must be finite numbers of pixels from -1e9 to 1e9.";
            }
        }
    }
    return std::nullopt;
}

Image shape_coverage(const SelectionShape& shape, std::size_t width, std::size_t height,
                     const ExecutionContext& context) {
    if (const auto problem = shape_problem(shape)) {
        throw std::invalid_argument(*problem);
    }
    if (width == 0 || height == 0) {
        throw std::invalid_argument("The coverage of a shape needs an image of at least one "
                                    "pixel.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    switch (shape.kind) {
    case ShapeKind::rectangle:
        return rotated_rectangle(shape.points[0], shape.points[1], shape.rotation, width, height,
                                 context);
    case ShapeKind::ellipse:
        return ellipse_coverage(shape.points[0], shape.points[1], shape.rotation, width, height,
                                context);
    case ShapeKind::polygon:
    case ShapeKind::lasso:
        break;
    }
    return polygon_coverage(shape.points, width, height, context);
}

namespace detail {

void check_feather(double feather) {
    const Process* blur = find_process("gaussian_blur");
    if (blur == nullptr) {
        throw std::logic_error("the process list lacks gaussian_blur");
    }
    const auto* radius =
        std::get_if<RealParameter>(&blur->declaration().find_parameter("radius")->kind);
    if (!std::isfinite(feather) ||
        (feather != 0.0 && (feather < radius->minimum || feather > radius->maximum))) {
        throw DocumentError("The feather radius is " + number_text(feather) +
                            ", but it must be 0 (no feathering) or from " +
                            number_text(radius->minimum) + " to " + number_text(radius->maximum) +
                            " pixels.");
    }
}

std::string feather_words(double feather) {
    return feather > 0.0 ? " (feather " + number_text(feather) + " px)" : std::string();
}

Selection combine_selection(const std::optional<Selection>& before, Image made, double feather,
                            SelectionCombination combination, const ExecutionContext& context) {
    const bool combine = before.has_value() && combination != SelectionCombination::replace;
    const double made_share = combine ? 0.7 : 1.0;
    if (feather > 0.0) {
        const Process* blur = find_process("gaussian_blur");
        if (blur == nullptr) {
            throw std::logic_error("the process list lacks gaussian_blur");
        }
        ParameterSet parameters = blur->default_parameters();
        parameters.set("radius", feather);
        blur->apply(made, parameters, context.part(0.0, made_share));
        made.metadata() = {};
        // The blur of weights from 0 to 1 stays within them up to rounding.
        for (float& sample : made.samples()) {
            sample = std::clamp(sample, 0.0F, 1.0F);
        }
    }
    if (!combine) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const bool inverted = !before && combination == SelectionCombination::subtract;
        return DocumentAccess::make_selection(std::make_shared<const Image>(std::move(made)),
                                              inverted, true);
    }
    // As Document::select: the new samples s + (c - s) x from the stored samples s, with c 1 or 0
    // and x the weights r or 1 - r, by the mixing rule.
    const bool before_inverted = before->inverted();
    const bool to_one = (combination == SelectionCombination::add) != before_inverted;
    const bool through_complement = combination == SelectionCombination::intersect;
    const float constant = to_one ? 1.0F : 0.0F;
    const Image& stored = *before->image();
    Image combined = Image::uninitialized(stored.width(), stored.height(), 1);
    const float* s = stored.samples().data();
    const float* r = made.samples().data();
    float* out = combined.samples().data();
    const MixWeights weights{.factor = 1.0, .values = r, .inverted = through_complement};
    constexpr std::size_t pixels_per_block = std::size_t{1} << 16U;
    parallel_for(combined.plane_size(), pixels_per_block, context.part(made_share, 1.0),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t i = begin; i < end; ++i) {
                         out[i] = mix(s[i], constant, weights.at(i));
                     }
                 });
    return DocumentAccess::make_selection(std::make_shared<const Image>(std::move(combined)),
                                          before_inverted, true);
}

} // namespace detail

void Document::select_shape(const SelectionShape& shape, double feather,
                            SelectionCombination combination, const ExecutionContext& context) {
    Implementation& self = implementation();
    if (const auto problem = shape_problem(shape)) {
        throw DocumentError(*problem);
    }
    detail::check_feather(feather);
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    detail::DocumentState state = self.current();
    const bool combine =
        state.selection.has_value() && combination != SelectionCombination::replace;
    const double covered_share = feather > 0.0 || combine ? 0.3 : 1.0;
    Image made = shape_coverage(shape, state.width, state.height, context.part(0.0, covered_share));
    Selection selection = detail::combine_selection(state.selection, std::move(made), feather,
                                                    combination, context.part(covered_share, 1.0));
    self.check_weights(*selection.image(), "The selection");
    state.selection = std::move(selection);
    self.record(std::move(state),
                HistoryStep{.kind = StepKind::set_selection,
                            .description = shape_description(shape, feather, combination),
                            .target = std::nullopt,
                            .process = std::nullopt,
                            .replayable = false},
                context);
}

} // namespace starbench
