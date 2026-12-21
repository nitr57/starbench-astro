// SPDX-License-Identifier: GPL-3.0-or-later

// Brush strokes (the weights of starbench/brush.h), and Document::paint_stroke and
// Document::erase_stroke.

#include "document/document_implementation.h"
#include "document/mixing.h"
#include "process/float_result.h"
#include "process/parallel.h"

#include <starbench/brush.h>
#include <starbench/document.h>
#include <starbench/mask_brush.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// The side of the square tiles in which the weights are computed, in pixels.
constexpr std::size_t tile_side = 64;

std::string number_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// The footprint f of a brush and the kernel g of the build-up (see the top of
/// starbench/brush.h).
struct Footprint {
    /// f is 1 up to inner and 0 from outer on; g is 0 from outer on.
    double inner = 0.0;
    double outer = 0.0;
    /// The integral of g along a line through the centre: c = 4 outer / 3.
    double chord = 0.0;

    [[nodiscard]] double at(double distance) const noexcept {
        if (distance <= inner) {
            return 1.0;
        }
        if (distance >= outer) {
            return 0.0;
        }
        const double t = (outer - distance) / (outer - inner);
        return t * t * (3.0 - 2.0 * t);
    }
};

Footprint footprint_of(const Brush& brush) {
    const double radius = brush.diameter / 2.0;
    Footprint footprint;
    footprint.inner = brush.hardness * radius;
    footprint.outer = radius;
    if (footprint.outer - footprint.inner < 1.0) {
        const double middle = (footprint.inner + footprint.outer) / 2.0;
        footprint.inner = middle - 0.5;
        footprint.outer = middle + 0.5;
    }
    footprint.chord = 4.0 * footprint.outer / 3.0;
    return footprint;
}

/// One segment of the path: its start, its direction of length 1 and its length (0 for a
/// single point), and its bounding box.
struct Segment {
    ShapePoint start;
    double ux = 1.0;
    double uy = 0.0;
    double length = 0.0;
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;

    Segment(const ShapePoint& a, const ShapePoint& b) : start(a) {
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        length = std::sqrt(dx * dx + dy * dy);
        // A single point gets any direction, so that along and across measure the distance.
        ux = length > 0.0 ? dx / length : 1.0;
        uy = length > 0.0 ? dy / length : 0.0;
        left = std::min(a.x, b.x);
        right = std::max(a.x, b.x);
        top = std::min(a.y, b.y);
        bottom = std::max(a.y, b.y);
    }

    /// The square of the distance from (x, y) to the segment.
    [[nodiscard]] double distance_squared(double x, double y) const noexcept {
        const double dx = x - start.x;
        const double dy = y - start.y;
        const double along = dx * ux + dy * uy;
        const double across = dx * uy - dy * ux;
        const double beyond = along - std::clamp(along, 0.0, length);
        return across * across + beyond * beyond;
    }
};

/// Pixels in image coordinates: columns left to right - 1, rows top to bottom - 1.
struct PixelRange {
    std::size_t left = 0;
    std::size_t top = 0;
    std::size_t right = 0;
    std::size_t bottom = 0;

    [[nodiscard]] bool empty() const noexcept { return left >= right || top >= bottom; }
};

/// The pixels whose centres may lie within reach of the box from (x0, y0) to (x1, y1), within
/// limit (a range of the image).
PixelRange pixels_near(double x0, double y0, double x1, double y1, double reach,
                       const PixelRange& limit) {
    const auto first = [](double value, std::size_t low, std::size_t high) {
        // The first pixel whose centre i + 0.5 is at or beyond value.
        const double index = std::ceil(value - 0.5);
        return static_cast<std::size_t>(
            std::clamp(index, static_cast<double>(low), static_cast<double>(high)));
    };
    const auto past = [](double value, std::size_t low, std::size_t high) {
        // One past the last pixel whose centre is at or before value.
        const double index = std::floor(value - 0.5) + 1.0;
        return static_cast<std::size_t>(
            std::clamp(index, static_cast<double>(low), static_cast<double>(high)));
    };
    return PixelRange{
        first(x0 - reach, limit.left, limit.right), first(y0 - reach, limit.top, limit.bottom),
        past(x1 + reach, limit.left, limit.right), past(y1 + reach, limit.top, limit.bottom)};
}

/// The weights of a stroke for the pixels of one tile, row by row (width x height values).
struct TileWeights {
    PixelRange pixels;
    const double* weights = nullptr;
    /// Distance to the closest segment, valid where the weight is positive.
    const double* distances = nullptr;
};

/// Where a stroke paints on an image of a size, and the weights tile by tile.
class StrokePlan {
  public:
    StrokePlan(const BrushStroke& stroke, std::size_t width, std::size_t height)
        : brush_(stroke.brush), footprint_(footprint_of(stroke.brush)) {
        if (brush_.opacity <= 0.0 || brush_.flow <= 0.0) {
            return;
        }
        // The path without repeated points; a single point is one segment of length 0.
        std::vector<ShapePoint> points;
        points.reserve(stroke.points.size());
        for (const ShapePoint& point : stroke.points) {
            if (points.empty() || !(point == points.back())) {
                points.push_back(point);
            }
        }
        if (points.size() == 1) {
            segments_.emplace_back(points.front(), points.front());
        }
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            segments_.emplace_back(points[i], points[i + 1]);
            length_ += segments_.back().length;
        }
        double x0 = points.front().x;
        double x1 = x0;
        double y0 = points.front().y;
        double y1 = y0;
        for (const ShapePoint& point : points) {
            x0 = std::min(x0, point.x);
            x1 = std::max(x1, point.x);
            y0 = std::min(y0, point.y);
            y1 = std::max(y1, point.y);
        }
        region_ = pixels_near(x0, y0, x1, y1, footprint_.outer, PixelRange{0, 0, width, height});
        if (region_.empty()) {
            return;
        }
        columns_ = (region_.right - region_.left + tile_side - 1) / tile_side;
        rows_ = (region_.bottom - region_.top + tile_side - 1) / tile_side;
        tiles_.resize(columns_ * rows_);
        for (std::size_t i = 0; i < segments_.size(); ++i) {
            bin(static_cast<std::uint32_t>(i));
        }
    }

    [[nodiscard]] bool empty() const noexcept { return region_.empty(); }
    [[nodiscard]] PixelRange region() const noexcept { return region_; }

    /// Calls body with the weights of every tile that the stroke may reach, on the threads of the
    /// context; tiles without a segment nearby are left out (their weights are 0).
    void run(const ExecutionContext& context,
             const std::function<void(const TileWeights&)>& body) const {
        if (empty()) {
            return;
        }
        detail::parallel_for(tiles_.size(), 1, context, [&](std::size_t begin, std::size_t end) {
            std::vector<double> weights(tile_side * tile_side);
            std::vector<double> exposure(tile_side * tile_side);
            for (std::size_t tile = begin; tile < end; ++tile) {
                if (tiles_[tile].empty()) {
                    continue;
                }
                const PixelRange pixels = tile_pixels(tile);
                compute(tile, pixels, weights, exposure);
                body(TileWeights{pixels, weights.data(), exposure.data()});
            }
        });
    }

  private:
    [[nodiscard]] PixelRange tile_pixels(std::size_t tile) const {
        const std::size_t left = region_.left + (tile % columns_) * tile_side;
        const std::size_t top = region_.top + (tile / columns_) * tile_side;
        return PixelRange{left, top, std::min(left + tile_side, region_.right),
                          std::min(top + tile_side, region_.bottom)};
    }

    /// Adds the segment to the list of every tile that it may reach: within the outer radius of
    /// the footprint, tested from the tile's centre with the tile's half diagonal added.
    void bin(std::uint32_t index) {
        const Segment& segment = segments_[index];
        const PixelRange near = pixels_near(segment.left, segment.top, segment.right,
                                            segment.bottom, footprint_.outer, region_);
        if (near.empty()) {
            return;
        }
        const double half_diagonal = std::sqrt(2.0) * static_cast<double>(tile_side) / 2.0;
        const double reach = footprint_.outer + half_diagonal;
        const std::size_t first_column = (near.left - region_.left) / tile_side;
        const std::size_t last_column = (near.right - 1 - region_.left) / tile_side;
        const std::size_t first_row = (near.top - region_.top) / tile_side;
        const std::size_t last_row = (near.bottom - 1 - region_.top) / tile_side;
        for (std::size_t row = first_row; row <= last_row; ++row) {
            for (std::size_t column = first_column; column <= last_column; ++column) {
                const std::size_t tile = row * columns_ + column;
                const PixelRange pixels = tile_pixels(tile);
                const double cx = static_cast<double>(pixels.left + pixels.right) / 2.0;
                const double cy = static_cast<double>(pixels.top + pixels.bottom) / 2.0;
                if (segment.distance_squared(cx, cy) <= reach * reach) {
                    tiles_[tile].push_back(index);
                }
            }
        }
    }

    /// The weights of one tile into weights (the squares of the distances on the way); exposure
    /// is room for the build-up.
    void compute(std::size_t tile, const PixelRange& pixels, std::vector<double>& weights,
                 std::vector<double>& exposure) const {
        const std::size_t width = pixels.right - pixels.left;
        const std::size_t count = width * (pixels.bottom - pixels.top);
        const bool build_up = brush_.flow < 1.0;
        const double outer = footprint_.outer;
        const double outer_squared = outer * outer;
        std::fill_n(weights.begin(), count, std::numeric_limits<double>::infinity());
        std::fill_n(exposure.begin(), count, 0.0);
        for (const std::uint32_t index : tiles_[tile]) {
            const Segment& segment = segments_[index];
            const PixelRange near = pixels_near(segment.left, segment.top, segment.right,
                                                segment.bottom, outer, pixels);
            for (std::size_t y = near.top; y < near.bottom; ++y) {
                const std::size_t row = (y - pixels.top) * width;
                const double dy = static_cast<double>(y) + 0.5 - segment.start.y;
                for (std::size_t x = near.left; x < near.right; ++x) {
                    const std::size_t at = row + (x - pixels.left);
                    const double dx = static_cast<double>(x) + 0.5 - segment.start.x;
                    // Along and across the segment, from its start.
                    const double along = dx * segment.ux + dy * segment.uy;
                    const double across = dx * segment.uy - dy * segment.ux;
                    const double across_squared = across * across;
                    const double beyond = along - std::clamp(along, 0.0, segment.length);
                    weights[at] = std::min(weights[at], across_squared + beyond * beyond);
                    if (!build_up || across_squared >= outer_squared) {
                        continue;
                    }
                    // The integral of g = 1 - r^2 / outer^2 along the part of the segment within
                    // outer of the pixel: along the line s runs from -along to length - along,
                    // r^2 = across^2 + s^2, and g > 0 for s from -half to half.
                    const double half = std::sqrt(outer_squared - across_squared);
                    const double s0 = std::max(-along, -half);
                    const double s1 = std::min(segment.length - along, half);
                    if (s0 < s1) {
                        exposure[at] += (1.0 - across_squared / outer_squared) * (s1 - s0) -
                                        (s1 * s1 * s1 - s0 * s0 * s0) / (3.0 * outer_squared);
                    }
                }
            }
        }
        // (1 - flow)^(E / c) as exp((E / c) log(1 - flow)); B is 1 minus it. A path shorter than
        // c counts as one pass: its exposure is scaled up to c, and a click's is c g(r).
        const double log_rest = build_up ? std::log1p(-brush_.flow) : 0.0;
        const double scale = length_ > 0.0 ? std::max(1.0, footprint_.chord / length_) : 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            const double distance = std::sqrt(weights[i]);
            const double coverage = footprint_.at(distance);
            double weight = brush_.opacity * coverage;
            if (build_up && coverage > 0.0) {
                const double exposed = length_ > 0.0
                                           ? exposure[i] * scale
                                           : footprint_.chord * (1.0 - weights[i] / outer_squared);
                weight *= -std::expm1(exposed / footprint_.chord * log_rest);
            }
            weights[i] = weight;
            // Exposure is no longer needed. Reuse its buffer for distances to the path.
            exposure[i] = distance;
        }
    }

    Brush brush_;
    Footprint footprint_;
    std::vector<Segment> segments_;
    /// The length of the path.
    double length_ = 0.0;
    PixelRange region_;
    std::size_t columns_ = 0;
    std::size_t rows_ = 0;
    /// By tile: the segments that may reach it, in the order of the path.
    std::vector<std::vector<std::uint32_t>> tiles_;
};

/// Paints the stroke into result, whose samples are those of the target before the stroke: every
/// pixel becomes v + (paint - v) w s, with v its sample and s the selection's weight (1 without
/// a selection or with one that is switched off), channel by channel. Returns whether any weight
/// is above 0.
bool paint_image(const StrokePlan& plan, Image& result, std::span<const float> paint,
                 const std::optional<Selection>& selection, const ExecutionContext& context) {
    const bool limited = selection && selection->enabled();
    const detail::MixWeights selection_weights{
        .factor = 1.0,
        .values = limited ? selection->image()->samples().data() : nullptr,
        .inverted = limited && selection->inverted()};
    const std::size_t width = result.width();
    const std::size_t plane = result.plane_size();
    float* samples = result.samples().data();
    std::atomic<bool> any{false};
    plan.run(context, [&](const TileWeights& tile) {
        const std::size_t tile_width = tile.pixels.right - tile.pixels.left;
        bool painted = false;
        for (std::size_t y = tile.pixels.top; y < tile.pixels.bottom; ++y) {
            const double* weights = tile.weights + (y - tile.pixels.top) * tile_width;
            for (std::size_t x = tile.pixels.left; x < tile.pixels.right; ++x) {
                const double stroke = weights[x - tile.pixels.left];
                if (stroke <= 0.0) {
                    continue;
                }
                const std::size_t pixel = y * width + x;
                const double weight = stroke * selection_weights.at(pixel);
                painted = painted || weight > 0.0;
                for (std::size_t channel = 0; channel < paint.size(); ++channel) {
                    float& sample = samples[channel * plane + pixel];
                    sample = detail::mix(sample, paint[channel], weight);
                }
            }
        }
        if (painted) {
            any.store(true, std::memory_order_relaxed);
        }
    });
    return any.load();
}

// The median of a non-empty buffer of finite samples, allowing the algorithm to reorder it.
double median(std::span<double> values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return values.size() % 2 == 1 ? *middle
                                  : 0.5 * (*middle + *std::max_element(values.begin(), middle));
}

// Extend the measured differences at the stroke boundary into its interior. Initialise
// each level from the coarser one, then relax the unknowns towards the average of their
// neighbours. The fixed boundary samples constrain even a very wide stroke. No part of
// the field depends on the worker tiles.
struct CorrectionField {
    std::size_t width;
    std::size_t height;
    std::vector<double> values;
    std::vector<unsigned> counts;

    CorrectionField(std::size_t w, std::size_t h)
        : width(w), height(h), values(w * h), counts(w * h) {}

    void add(std::size_t x, std::size_t y, double value) {
        const auto i = y * width + x;
        values[i] += value;
        ++counts[i];
    }

    [[nodiscard]] double at(double x, double y) const {
        const auto left = static_cast<std::size_t>(x);
        const auto top = static_cast<std::size_t>(y);
        const auto right = std::min(left + 1, width - 1);
        const auto bottom = std::min(top + 1, height - 1);
        const double u = x - static_cast<double>(left);
        const auto row = [&](std::size_t j) {
            return std::lerp(values[j * width + left], values[j * width + right], u);
        };
        return std::lerp(row(top), row(bottom), y - static_cast<double>(top));
    }

    void extend(const ExecutionContext& context) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (counts[i]) {
                values[i] /= counts[i];
            }
        }
        if (width == 1 && height == 1) {
            return;
        }
        CorrectionField coarse((width + 1) / 2, (height + 1) / 2);
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (counts[i]) {
                coarse.add(i % width / 2, i / width / 2, values[i]);
            }
        }
        coarse.extend(context);
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (!counts[i]) {
                values[i] = coarse.at(static_cast<double>(i % width) / 2.0,
                                      static_cast<double>(i / width) / 2.0);
            }
        }
        for (unsigned pass = 0; pass < 8; ++pass) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (counts[i]) {
                    continue;
                }
                const auto x = i % width;
                const auto y = i / width;
                values[i] =
                    0.25 * (values[x ? i - 1 : i] + values[x + 1 < width ? i + 1 : i] +
                            values[y ? i - width : i] + values[y + 1 < height ? i + width : i]);
            }
        }
    }
};

constexpr double wide_brush_diameter = 40.0;

// Look for a filament crossing the repair. Project the rim onto parallel lines and
// compare the profiles at their opposite ends after removing the slow background.
// Only the part supported by both ends can guide the interpolation. A bright star
// at one end must not turn into a streak. All channels use the same direction.
struct Filament {
    static constexpr int bins = 80;
    using Profile = std::array<double, bins>;
    struct Pair {
        Profile a{};
        Profile b{};
        Profile common{};
    };
    double nx = 0.0;
    double ny = 0.0;
    double confidence = 0.0;
    std::vector<Profile> profiles;

    [[nodiscard]] double at(double x, double y, std::size_t channel) const {
        const double t = nx * x + ny * y + bins / 2;
        if (t < 0.0 || t >= bins - 1) {
            return 0.0;
        }
        const auto i = static_cast<std::size_t>(t);
        return confidence * std::lerp(profiles[channel][i], profiles[channel][i + 1],
                                      t - static_cast<double>(i));
    }

    static Filament find(const std::vector<CorrectionField>& fields, double diameter,
                         const ExecutionContext& context) {
        const auto w = fields.front().width;
        const auto h = fields.front().height;
        Filament best;
        if (diameter < wide_brush_diameter ||
            static_cast<double>(std::max(w, h)) > 2.0 * diameter) {
            return best;
        }
        struct Sample {
            double x, y;
            std::size_t i;
        };
        std::vector<Sample> rim;
        for (std::size_t i = 0; i < w * h; ++i) {
            if (fields.front().counts[i]) {
                rim.push_back({static_cast<double>(i % w) - static_cast<double>(w / 2),
                               static_cast<double>(i / w) - static_cast<double>(h / 2), i});
            }
        }
        // The middle 64 bins cover one diameter. Compare only long chords with
        // samples on both sides of the centre.
        constexpr int directions = 96;
        for (int angle = 0; angle < directions; ++angle) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            const double theta = angle * std::numbers::pi / directions;
            const double nx = 64.0 * std::cos(theta) / diameter;
            const double ny = 64.0 * std::sin(theta) / diameter;
            std::vector<Pair> sides(fields.size());
            Pair weights;
            for (const auto& p : rim) {
                const double along = p.x * ny - p.y * nx;
                const double t = p.x * nx + p.y * ny + bins / 2;
                if (std::abs(along) < 12.0 || t < 0.0 || t >= bins - 1) {
                    continue;
                }
                const auto left = static_cast<std::size_t>(t);
                for (auto j : {left, left + 1}) {
                    const double weight = 1.0 - std::abs(t - static_cast<double>(j));
                    (along < 0 ? weights.a : weights.b)[j] += weight;
                    for (std::size_t c = 0; c < fields.size(); ++c) {
                        (along < 0 ? sides[c].a : sides[c].b)[j] +=
                            weight * fields[c].values[p.i] / fields[c].counts[p.i];
                    }
                }
            }
            const auto valid = [&](std::size_t j) {
                return weights.a[j] > 0.1 && weights.b[j] > 0.1;
            };
            // Do not extend a pattern across gaps in the measured rim.
            constexpr std::size_t start = 16;
            constexpr std::size_t end = bins - start;
            std::size_t paired = 0;
            for (std::size_t j = start; j <= end; ++j) {
                paired += valid(j);
            }
            if (paired != end - start + 1) {
                continue;
            }
            double energy = 0.0;
            double match = 0.0;
            for (auto& side : sides) {
                for (std::size_t j = 0; j < bins; ++j) {
                    if (valid(j)) {
                        side.a[j] /= weights.a[j];
                        side.b[j] /= weights.b[j];
                    }
                }
                // Compare local departures from a broad, symmetric moving average.
                // A constant sky or a linear gradient alone supplies no direction.
                constexpr std::size_t radius = 10;
                for (std::size_t j = start; j <= end; ++j) {
                    double a = 0.0;
                    double b = 0.0;
                    unsigned n = 0;
                    for (std::size_t k = 1; k <= radius; ++k) {
                        if (valid(j - k) && valid(j + k)) {
                            a += side.a[j] - 0.5 * (side.a[j - k] + side.a[j + k]);
                            b += side.b[j] - 0.5 * (side.b[j - k] + side.b[j + k]);
                            ++n;
                        }
                    }
                    // Even near the ends, retain the shared profile below.
                    if (n >= radius / 2) {
                        a /= n;
                        b /= n;
                        energy += a * a + b * b;
                        match += 2 * a * b;
                    }
                    // Continue the shared profile itself. Using its high-pass response
                    // here would draw a dark halo along a bright filament and conversely.
                    const auto departure = [j](const Profile& values) {
                        const double t = static_cast<double>(j - start) / (end - start);
                        return values[j] - std::lerp(values[start], values[end], t);
                    };
                    const double u = departure(side.a);
                    const double v = departure(side.b);
                    if (u * v > 0.0) {
                        side.common[j] = std::abs(u) < std::abs(v) ? u : v;
                    }
                }
            }
            if (energy <= 0.0) {
                continue;
            }
            const double confidence = std::clamp((match / energy - 0.75) / 0.25, 0.0, 1.0);
            if (confidence > best.confidence) {
                best = {nx, ny, confidence, {}};
                for (const auto& side : sides) {
                    best.profiles.push_back(side.common);
                }
            }
        }
        return best;
    }
};

// Choose a single translation for the entire stroke, including self-intersections and
// portions hidden by the selection. Only the application of the result is tiled.
class SpotSource {
  public:
    SpotSource(const StrokePlan& plan, const Image& source, double diameter,
               ExecutionContext context)
        : image_(source), box_(plan.region()), stride_(box_.right - box_.left),
          covered_(stride_ * (box_.bottom - box_.top)) {
        context.progress = {};
        // A byte initially records a distance band (one-based, zero for outside).
        // After measuring the defect it holds the additional feather weight.
        const auto bins = diameter >= wide_brush_diameter
                              ? std::min(static_cast<std::size_t>(diameter / 2), max_bands)
                              : 1;
        // Keep single-pixel resolution near the centre even for very large brushes.
        // Otherwise a hot pixel shares the first band with its unaffected neighbours.
        const double scale =
            std::max(1.0, (diameter / 2 - fine_radius) / (max_bands - fine_radius));
        plan.run(context, [&](const TileWeights& tile) {
            std::size_t i = 0;
            for (auto y = tile.pixels.top; y < tile.pixels.bottom; ++y) {
                for (auto x = tile.pixels.left; x < tile.pixels.right; ++x, ++i) {
                    if (tile.weights[i] > 0.0) {
                        const double r = tile.distances[i];
                        const auto band = static_cast<std::size_t>(
                            r <= fine_radius ? r : fine_radius + (r - fine_radius) / scale);
                        covered_[index(x, y)] =
                            static_cast<unsigned char>(1 + std::min(band, bins - 1));
                    }
                }
            }
        });
        if (bins > 1) {
            diameter = narrow(diameter, bins, scale, context);
        }
        // Store horizontal runs instead of a list of every pixel under a large brush.
        std::vector<Run> runs;
        std::vector<PixelOffset> rim;
        for (auto y = box_.top; y < box_.bottom; ++y) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            for (auto x = box_.left; x < box_.right; ++x) {
                if (!covered_[index(x, y)]) {
                    continue;
                }
                if (runs.empty() || runs.back().y != y || runs.back().end != x) {
                    runs.push_back({x, x, y});
                }
                ++runs.back().end;
                const PixelOffset p{static_cast<std::int64_t>(x), static_cast<std::int64_t>(y)};
                for (const PixelOffset d : {PixelOffset{1, 0}, PixelOffset{-1, 0},
                                            PixelOffset{0, 1}, PixelOffset{0, -1}}) {
                    const PixelOffset q{p.x + d.x, p.y + d.y};
                    if (available(q)) {
                        rim.push_back(q);
                    }
                }
            }
        }
        if (rim.empty()) {
            return;
        }
        offset_ = best_match(runs, rim, diameter, context);
        prepare_texture(rim, diameter);
        interpolate(rim, diameter, context);
    }

    [[nodiscard]] double weight(std::size_t x, std::size_t y) const {
        return narrowed_ ? static_cast<double>(covered_[index(x, y)]) / 255.0 : 1.0;
    }
    [[nodiscard]] bool empty() const { return fields_.empty(); }
    [[nodiscard]] std::optional<PixelOffset> offset() const { return offset_; }
    [[nodiscard]] double sample(std::size_t x, std::size_t y, std::size_t c) const {
        const PixelOffset p{static_cast<std::int64_t>(x), static_cast<std::int64_t>(y)};
        return texture(image_.plane(c), moved(p, offset_.value_or(PixelOffset{})), c) +
               fields_[c].at(static_cast<double>(x + 1 - box_.left) / static_cast<double>(step_),
                             static_cast<double>(y + 1 - box_.top) / static_cast<double>(step_));
    }

  private:
    static constexpr std::size_t max_bands = 128;
    static constexpr double fine_radius = 16.0;

    void prepare_texture(std::span<const PixelOffset> rim, double diameter) {
        residual_.resize(image_.channels());
        if (!offset_) {
            return;
        }
        // Compare the mismatch to the high-frequency variation along the rim.
        // Where the donor is a poor match use only its bounded fine texture.
        std::vector<double> differences;
        for (std::size_t c = 0; c < image_.channels(); ++c) {
            const auto plane = image_.plane(c);
            differences.clear();
            for (const auto p : rim) {
                differences.push_back(std::abs(detail_at(plane, p)));
            }
            const double limit = 5.0 * median(differences);
            limits_.push_back(limit);
            differences.clear();
            for (const auto p : rim) {
                const auto q = moved(p, *offset_);
                if (available(q)) {
                    differences.push_back(static_cast<double>(plane[pixel(p)]) - plane[pixel(q)]);
                }
            }
            const double centre = median(differences);
            double mismatch = 0.0;
            for (const auto v : differences) {
                mismatch += std::abs(v - centre);
            }
            residual_[c] = mismatch > limit * static_cast<double>(differences.size());
        }
        // A wide patch can include unrelated stars. Transferring one in just one
        // channel would leave a coloured spot.
        if (diameter >= wide_brush_diameter &&
            std::find(residual_.begin(), residual_.end(), true) != residual_.end()) {
            std::fill(residual_.begin(), residual_.end(), true);
        }
    }

    void interpolate(std::span<const PixelOffset> rim, double diameter,
                     const ExecutionContext& context) {
        // One cell of padding includes the rim. Bound the grid for large or long strokes.
        const auto h = box_.bottom - box_.top;
        step_ = std::max({std::size_t{1}, static_cast<std::size_t>(diameter / 96.0),
                          (std::max(stride_, h) + 1023) / 1024});
        for (std::size_t c = 0; c < image_.channels(); ++c) {
            auto& field = fields_.emplace_back((stride_ + 1) / step_ + 1, (h + 1) / step_ + 1);
            const auto plane = image_.plane(c);
            std::vector<double> differences;
            const auto visit = [&](auto collect) {
                for (const auto p : rim) {
                    const auto q = moved(p, offset_.value_or(PixelOffset{}));
                    if (available(q)) {
                        collect(p, plane[pixel(p)] - texture(plane, q, c));
                    }
                }
            };
            visit([&](PixelOffset, double v) { differences.push_back(v); });
            // Suppress isolated stars on either rim without clipping the image range.
            const double centre = median(differences);
            for (auto& v : differences) {
                v = std::abs(v - centre);
            }
            const double range = 5.0 * median(differences);
            visit([&](PixelOffset p, double v) {
                field.add((static_cast<std::size_t>(p.x) + 1 - box_.left) / step_,
                          (static_cast<std::size_t>(p.y) + 1 - box_.top) / step_,
                          std::clamp(v, centre - range, centre + range));
            });
        }
        // Subtract the shared profile before relaxing and add it back afterwards.
        // This leaves the boundary values fixed without smoothing across the strand.
        const auto guide = Filament::find(fields_, diameter / static_cast<double>(step_), context);
        for (std::size_t c = 0; c < fields_.size(); ++c) {
            auto& field = fields_[c];
            if (guide.profiles.empty()) {
                field.extend(context);
                continue;
            }
            const auto profile = [&](std::size_t i) {
                return guide.at(
                    static_cast<double>(i % field.width) - static_cast<double>(field.width / 2),
                    static_cast<double>(i / field.width) - static_cast<double>(field.height / 2),
                    c);
            };
            for (std::size_t i = 0; i < field.values.size(); ++i) {
                if (field.counts[i]) {
                    field.values[i] -= field.counts[i] * profile(i);
                }
            }
            field.extend(context);
            for (std::size_t i = 0; i < field.values.size(); ++i) {
                field.values[i] += profile(i);
            }
        }
    }

    // An oversized brush can cover far more nebula than a bright speck or a dark
    // trail. Narrow the repair only if the centre is exceptional and a clean band
    // separates it from the outer part of the brush. Compare profiles across the
    // stroke, independent of how often the pointer reported the same part of it.
    double narrow(double diameter, std::size_t bins, double scale,
                  const ExecutionContext& context) {
        // Sample each distance band evenly, bounding the cost of the medians on long trails.
        std::vector<std::size_t> counts(bins);
        for (const auto band : covered_) {
            if (band) {
                ++counts[band - 1];
            }
        }
        if (counts.back() == 0 ||
            (covered_.size() == image_.plane_size() &&
             std::find(covered_.begin(), covered_.end(), 0) == covered_.end())) {
            return diameter;
        }
        std::vector<std::vector<std::size_t>> samples(bins);
        std::vector<std::size_t> seen(bins);
        for (std::size_t i = 0; i < covered_.size(); ++i) {
            if (i % stride_ == 0 && context.cancel_requested()) {
                throw ProcessCancelled();
            }
            if (!covered_[i]) {
                continue;
            }
            const auto band = static_cast<std::size_t>(covered_[i] - 1);
            if (seen[band]++ % (1 + counts[band] / 512) == 0) {
                samples[band].push_back((box_.top + i / stride_) * image_.width() + box_.left +
                                        i % stride_);
            }
        }
        std::vector<bool> quiet(bins, true);
        std::size_t last_strong = 0;
        bool peak = false;
        for (std::size_t c = 0; c < image_.channels(); ++c) {
            const auto plane = image_.plane(c);
            std::vector<double> sky;
            for (auto j = bins / 2; j < bins; ++j) {
                for (auto p : samples[j]) {
                    if (std::isfinite(plane[p])) {
                        sky.push_back(plane[p]);
                    }
                }
            }
            if (sky.size() < 32) {
                return diameter;
            }
            const double level = median(sky);
            for (auto& value : sky) {
                value = std::abs(value - level);
            }
            const double mad = median(sky);
            for (std::size_t j = 0; j < bins / 2; ++j) {
                std::size_t high = 0, outside = 0;
                for (auto p : samples[j]) {
                    const auto contrast = std::abs(plane[p] - level);
                    high += !std::isfinite(contrast) || contrast > 10.0 * mad;
                    outside += !std::isfinite(contrast) || contrast > 4.0 * mad;
                }
                // A click between pixel centres places up to four pixels in the first
                // band. A single outlier there is enough. Require a majority on trails.
                if (high * 2 > samples[j].size() || (j == 0 && counts[j] <= 4 && high > 0)) {
                    peak = peak || j == 0;
                    last_strong = std::max(last_strong, j);
                }
                if (samples[j].empty() || outside * 10 > samples[j].size()) {
                    quiet[j] = false;
                }
            }
        }
        if (!peak) {
            return diameter;
        }
        // Leave a margin around the last affected band and feather into the intact image.
        std::size_t clear = 0;
        for (std::size_t j = last_strong + 1; j < bins / 2; ++j) {
            clear = quiet[j] ? clear + 1 : 0;
            if (clear >= 4) {
                const double edge = static_cast<double>(j + 1);
                const double outer = edge + std::max(0.0, edge - fine_radius) * (scale - 1.0);
                for (auto& band : covered_) {
                    if (band) {
                        const double t = std::clamp((edge - band + 0.5) / 2, 0.0, 1.0);
                        band = static_cast<unsigned char>(std::lround(255.0 * t * t * (3 - 2 * t)));
                    }
                }
                narrowed_ = true;
                return 2 * outer;
            }
        }
        return diameter;
    }

    struct Run {
        std::size_t start, end, y;
    };

    static PixelOffset moved(PixelOffset p, PixelOffset shift) {
        return {p.x + shift.x, p.y + shift.y};
    }

    [[nodiscard]] std::size_t pixel(PixelOffset p) const {
        return static_cast<std::size_t>(p.y) * image_.width() + static_cast<std::size_t>(p.x);
    }

    [[nodiscard]] double detail_at(std::span<const float> plane, PixelOffset p) const {
        double sum = 0.0;
        unsigned count = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const PixelOffset q{p.x + dx, p.y + dy};
                if ((dx || dy) && available(q)) {
                    sum += plane[pixel(q)];
                    ++count;
                }
            }
        }
        return count ? plane[pixel(p)] - sum / count : 0.0;
    }

    [[nodiscard]] double texture(std::span<const float> plane, PixelOffset p, std::size_t c) const {
        if (!offset_) {
            return 0.0;
        }
        return residual_[c] ? std::clamp(detail_at(plane, p), -limits_[c], limits_[c])
                            : plane[pixel(p)];
    }

    [[nodiscard]] std::optional<PixelOffset> best_match(std::span<const Run> runs,
                                                        std::span<const PixelOffset> rim,
                                                        double diameter,
                                                        const ExecutionContext& context) const {
        std::optional<PixelOffset> best;
        double lowest = std::numeric_limits<double>::infinity();
        std::vector<PixelOffset> shifts;
        for (const double scale : {1.1, 1.5, 2.0, 3.0}) {
            for (int i = 0; i < 16; ++i) {
                const double angle = std::numbers::pi * i / 8.0;
                const PixelOffset shift{std::llround(scale * diameter * std::cos(angle)),
                                        std::llround(scale * diameter * std::sin(angle))};
                if (std::find(shifts.begin(), shifts.end(), shift) == shifts.end()) {
                    shifts.push_back(shift);
                }
            }
        }
        std::vector<double> differences;
        std::vector<std::pair<std::size_t, std::size_t>> pairs;
        for (const auto shift : shifts) {
            pairs.clear();
            for (const auto p : rim) {
                const auto q = moved(p, shift);
                if (available(q)) {
                    pairs.emplace_back(pixel(p), pixel(q));
                }
            }
            if (pairs.size() * 2 < rim.size()) {
                continue;
            }
            // Compare the rim after removing its median colour difference. Penalise
            // bright stars or dark holes inside the candidate. Keep colours registered.
            double score = 0.0;
            for (std::size_t c = 0; c < image_.channels(); ++c) {
                const auto plane = image_.plane(c);
                differences.clear();
                double low = std::numeric_limits<double>::infinity();
                double high = -low;
                for (const auto& [p, q] : pairs) {
                    const double v = plane[p];
                    differences.push_back(v - plane[q]);
                    low = std::min(low, v);
                    high = std::max(high, v);
                }
                const double correction = median(differences);
                double mismatch = 0.0;
                for (const double d : differences) {
                    mismatch += std::abs(d - correction);
                }
                score += mismatch / static_cast<double>(differences.size()) +
                         0.01 * std::abs(correction);
                double excess = 0.0;
                for (const auto& run : runs) {
                    if (context.cancel_requested()) {
                        throw ProcessCancelled();
                    }
                    const auto sy = static_cast<std::int64_t>(run.y) + shift.y;
                    for (auto x = run.start; x < run.end; ++x) {
                        const PixelOffset q{static_cast<std::int64_t>(x) + shift.x, sy};
                        if (c == 0 && !available(q)) {
                            excess = std::numeric_limits<double>::infinity();
                            break;
                        }
                        const double v = plane[pixel(q)] + correction;
                        excess = std::max({excess, v - high, low - v});
                    }
                    if (score + excess >= lowest) {
                        break;
                    }
                }
                score += excess;
                if (score >= lowest) {
                    break;
                }
            }
            if (score < lowest) {
                lowest = score;
                best = shift;
                if (score == 0.0) {
                    break;
                }
            }
        }
        return best;
    }

    [[nodiscard]] std::size_t index(std::size_t x, std::size_t y) const {
        return (y - box_.top) * stride_ + x - box_.left;
    }

    [[nodiscard]] bool available(PixelOffset point) const {
        const auto x = static_cast<std::size_t>(point.x);
        const auto y = static_cast<std::size_t>(point.y);
        if (x >= image_.width() || y >= image_.height() ||
            (x >= box_.left && x < box_.right && y >= box_.top && y < box_.bottom &&
             covered_[index(x, y)])) {
            return false;
        }
        for (std::size_t c = 0; c < image_.channels(); ++c) {
            if (!std::isfinite(
                    image_.samples()[c * image_.plane_size() + y * image_.width() + x])) {
                return false;
            }
        }
        return true;
    }

    const Image& image_;
    PixelRange box_;
    std::size_t stride_;
    std::vector<unsigned char> covered_;
    bool narrowed_ = false;
    std::size_t step_ = 1;
    std::optional<PixelOffset> offset_;
    std::vector<CorrectionField> fields_;
    std::vector<double> limits_;
    std::vector<bool> residual_;
};

// Estimate the background difference on a sparse grid. A ring avoids sampling the defect
// itself. The median rejects isolated stars on either side. Only the correction is
// interpolated, leaving the noise and fine detail of the donor pixels intact. The grid is
// anchored to the image, so neighbouring tiles agree and each worker needs only a small patch.
class HealingGrid {
  public:
    HealingGrid(const Image& image, PixelOffset offset, double diameter)
        : image_(image), offset_(offset) {
        const auto width = static_cast<std::int64_t>(image.width()) - std::abs(offset.x);
        const auto height = static_cast<std::int64_t>(image.height()) - std::abs(offset.y);
        const double radius =
            std::clamp(diameter * 0.65, 1.0,
                       std::max(1.0, 0.5 * static_cast<double>(std::max(width, height))));
        step_ = std::max(std::size_t{1}, static_cast<std::size_t>(radius / 3.0));
        for (std::size_t i = 0; i < ring_.size(); ++i) {
            const double angle =
                2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(ring_.size());
            const PixelOffset point{std::llround(radius * std::cos(angle)),
                                    std::llround(radius * std::sin(angle))};
            if (count_ == 0 || (point != ring_[count_ - 1] && point != ring_[0])) {
                ring_[count_++] = point;
            }
        }
    }

    /// The four surrounding grid nodes per pixel, shared across the tile.
    struct Patch {
        std::size_t left;
        std::size_t top;
        std::size_t step;
        std::size_t columns;
        std::vector<double> values;

        [[nodiscard]] double at(std::size_t x, std::size_t y) const {
            const std::size_t i = (y / step - top) * columns + (x / step - left);
            const double u = static_cast<double>(x % step) / static_cast<double>(step);
            const double v = static_cast<double>(y % step) / static_cast<double>(step);
            return std::lerp(std::lerp(values[i], values[i + 1], u),
                             std::lerp(values[i + columns], values[i + columns + 1], u), v);
        }
    };

    [[nodiscard]] Patch patch(const PixelRange& box, std::size_t channel) const {
        const auto left = box.left / step_;
        const auto top = box.top / step_;
        const auto columns = (box.right - 1) / step_ - left + 2;
        const auto rows = (box.bottom - 1) / step_ - top + 2;
        Patch result{left, top, step_, columns, {}};
        result.values.reserve(rows * columns);
        const auto samples = image_.plane(channel);
        for (std::size_t j = 0; j < rows; ++j) {
            for (std::size_t i = 0; i < columns; ++i) {
                result.values.push_back(background(samples,
                                                   static_cast<std::int64_t>((left + i) * step_),
                                                   static_cast<std::int64_t>((top + j) * step_)));
            }
        }
        return result;
    }

  private:
    [[nodiscard]] double background(std::span<const float> samples, std::int64_t x,
                                    std::int64_t y) const {
        const auto width = static_cast<std::int64_t>(image_.width());
        const auto height = static_cast<std::int64_t>(image_.height());
        // An outer grid node can fall beyond the overlap even if the pixel lies inside.
        // Centre its ring on the nearest point shared by source and destination.
        const auto bound = [](std::int64_t centre, std::int64_t delta, std::int64_t extent) {
            return std::clamp(centre, std::max(std::int64_t{0}, -delta),
                              extent - 1 - std::max(std::int64_t{0}, delta));
        };
        x = bound(x, offset_.x, width);
        y = bound(y, offset_.y, height);
        std::array<double, 32> differences;
        auto end = differences.begin();
        for (std::size_t i = 0; i < count_; ++i) {
            const auto dx = x + ring_[i].x;
            const auto dy = y + ring_[i].y;
            const auto sx = dx + offset_.x;
            const auto sy = dy + offset_.y;
            if (dx < 0 || dx >= width || dy < 0 || dy >= height || sx < 0 || sx >= width ||
                sy < 0 || sy >= height) {
                continue;
            }
            const double a = samples[static_cast<std::size_t>(dy * width + dx)];
            const double b = samples[static_cast<std::size_t>(sy * width + sx)];
            if (std::isfinite(a) && std::isfinite(b)) {
                *end++ = a - b;
            }
        }
        const auto count = end - differences.begin();
        if (count == 0) {
            return 0.0;
        }
        const auto middle = differences.begin() + count / 2;
        std::nth_element(differences.begin(), middle, end);
        return count % 2 == 1 ? *middle
                              : 0.5 * (*middle + *std::max_element(differences.begin(), middle));
    }

    const Image& image_;
    PixelOffset offset_;
    std::size_t step_;
    std::array<PixelOffset, 32> ring_;
    std::size_t count_ = 0;
};

/// Paints the clone stroke into result, whose samples are those of the target before the stroke:
/// every pixel p whose source p + offset lies in the image becomes v + (s - v) w with s the
/// source's sample there, as paint_image paints. source has result's size and is not result.
/// Returns whether any pixel got a weight above 0.
bool clone_image(const StrokePlan& plan, Image& result, const Image& source, PixelOffset offset,
                 const HealingGrid* healing, const SpotSource* spot,
                 const std::optional<Selection>& selection, const ExecutionContext& context) {
    const bool limited = selection && selection->enabled();
    const detail::MixWeights selection_weights{
        .factor = 1.0,
        .values = limited ? selection->image()->samples().data() : nullptr,
        .inverted = limited && selection->inverted()};
    const std::size_t width = result.width();
    const auto columns = static_cast<std::int64_t>(width);
    const auto rows = static_cast<std::int64_t>(result.height());
    if (std::abs(offset.x) >= columns || std::abs(offset.y) >= rows) {
        return false;
    }
    const std::size_t plane = result.plane_size();
    const std::size_t channels = result.channels();
    float* samples = result.samples().data();
    const float* from = source.samples().data();
    std::atomic<bool> any{false};
    plan.run(context, [&](const TileWeights& tile) {
        std::vector<HealingGrid::Patch> corrections;
        if (healing) {
            corrections.reserve(channels);
            for (std::size_t channel = 0; channel < channels; ++channel) {
                corrections.push_back(healing->patch(tile.pixels, channel));
            }
        }
        const std::size_t tile_width = tile.pixels.right - tile.pixels.left;
        bool painted = false;
        for (std::size_t y = tile.pixels.top; y < tile.pixels.bottom; ++y) {
            const std::int64_t source_y = static_cast<std::int64_t>(y) + offset.y;
            if (source_y < 0 || source_y >= rows) {
                continue;
            }
            const double* weights = tile.weights + (y - tile.pixels.top) * tile_width;
            for (std::size_t x = tile.pixels.left; x < tile.pixels.right; ++x) {
                const double stroke = weights[x - tile.pixels.left];
                const std::int64_t source_x = static_cast<std::int64_t>(x) + offset.x;
                if (stroke <= 0.0 || source_x < 0 || source_x >= columns) {
                    continue;
                }
                const std::size_t pixel = y * width + x;
                const auto taken = static_cast<std::size_t>(source_y * columns + source_x);
                const double weight =
                    stroke * selection_weights.at(pixel) * (spot ? spot->weight(x, y) : 1.0);
                if (weight <= 0.0) {
                    continue;
                }
                for (std::size_t channel = 0; channel < channels; ++channel) {
                    float& sample = samples[channel * plane + pixel];
                    float donor = from[channel * plane + taken];
                    if (healing || spot) {
                        donor = detail::float_result(spot ? spot->sample(x, y, channel)
                                                          : static_cast<double>(donor) +
                                                                corrections[channel].at(x, y));
                        if (!std::isfinite(donor)) {
                            continue;
                        }
                    }
                    sample = detail::mix(sample, donor, weight);
                    painted = true;
                }
            }
        }
        if (painted) {
            any.store(true, std::memory_order_relaxed);
        }
    });
    return any.load();
}

void check_stroke(const BrushStroke& stroke) {
    if (const auto problem = brush_stroke_problem(stroke)) {
        throw DocumentError(*problem);
    }
}

} // namespace

std::optional<std::string> brush_stroke_problem(const BrushStroke& stroke) {
    if (stroke.points.empty()) {
        return std::string("A stroke needs at least one point.");
    }
    if (stroke.points.size() > largest_stroke_point_count) {
        return "A stroke has at most " + std::to_string(largest_stroke_point_count) +
               " points, but " + std::to_string(stroke.points.size()) + " were given.";
    }
    for (std::size_t i = 0; i < stroke.points.size(); ++i) {
        const ShapePoint& point = stroke.points[i];
        for (const double value : {point.x, point.y}) {
            if (!std::isfinite(value) || std::abs(value) > largest_shape_coordinate) {
                return "Point " + std::to_string(i + 1) + " of the stroke has the coordinate " +
                       number_text(value) +
                       "; coordinates must be finite numbers of pixels from -1e9 to 1e9.";
            }
        }
    }
    const Brush& brush = stroke.brush;
    struct Range {
        const char* name;
        double value;
        double minimum;
        double maximum;
        const char* unit;
    };
    const Range ranges[] = {
        {"diameter", brush.diameter, smallest_brush_diameter, largest_brush_diameter, " pixels"},
        {"hardness", brush.hardness, 0.0, 1.0, ""},
        {"opacity", brush.opacity, 0.0, 1.0, ""},
        {"flow", brush.flow, 0.0, 1.0, ""},
    };
    for (const Range& range : ranges) {
        if (!(range.value >= range.minimum && range.value <= range.maximum)) {
            return std::string("The brush's ") + range.name + " is " + number_text(range.value) +
                   ", but it must be from " + number_text(range.minimum) + " to " +
                   number_text(range.maximum) + range.unit + ".";
        }
    }
    return std::nullopt;
}

Image brush_stroke_weights(const BrushStroke& stroke, std::size_t width, std::size_t height,
                           const ExecutionContext& context) {
    if (const auto problem = brush_stroke_problem(stroke)) {
        throw std::invalid_argument(*problem);
    }
    if (width == 0 || height == 0) {
        throw std::invalid_argument("The weights of a stroke need an image of at least one pixel.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    Image weights(width, height, 1);
    float* out = weights.samples().data();
    const StrokePlan plan(stroke, width, height);
    plan.run(context, [&](const TileWeights& tile) {
        const std::size_t tile_width = tile.pixels.right - tile.pixels.left;
        for (std::size_t y = tile.pixels.top; y < tile.pixels.bottom; ++y) {
            for (std::size_t x = tile.pixels.left; x < tile.pixels.right; ++x) {
                out[y * width + x] = static_cast<float>(
                    tile.weights[(y - tile.pixels.top) * tile_width + (x - tile.pixels.left)]);
            }
        }
    });
    context.report_progress(1.0);
    return weights;
}

void paint_mask_strokes(Image& weights, std::span<const MaskStroke> strokes,
                        const ExecutionContext& context) {
    if (weights.channels() != 1) {
        throw std::invalid_argument("A mask must have one channel.");
    }
    // A restore stroke needs the original mask, even when it follows several corrections.
    const bool restore = std::any_of(strokes.begin(), strokes.end(), [](const MaskStroke& edit) {
        return edit.action == MaskAction::restore;
    });
    const Image original = restore ? weights : Image{};
    const auto target = weights.plane(0);
    const auto count = static_cast<double>(strokes.size());
    for (std::size_t i = 0; i < strokes.size(); ++i) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const auto& edit = strokes[i];
        if (const auto problem = brush_stroke_problem(edit.stroke)) {
            throw std::invalid_argument(*problem);
        }
        const auto part =
            context.part(static_cast<double>(i) / count, static_cast<double>(i + 1) / count);
        const StrokePlan plan(edit.stroke, weights.width(), weights.height());
        plan.run(part, [&](const TileWeights& tile) {
            const auto& box = tile.pixels;
            const double* coverage = tile.weights;
            for (auto y = box.top; y < box.bottom; ++y) {
                for (auto x = box.left; x < box.right; ++x, ++coverage) {
                    const auto pixel = y * weights.width() + x;
                    const float paint = edit.action == MaskAction::restore
                                            ? original.samples()[pixel]
                                            : (edit.action == MaskAction::add ? 1.0F : 0.0F);
                    target[pixel] = detail::mix(target[pixel], paint, *coverage);
                }
            }
        });
    }
}

bool Document::paint_stroke(const BrushStroke& stroke, std::span<const double> paint,
                            const Target& target, const ExecutionContext& context) {
    Implementation& self = implementation();
    check_stroke(stroke);
    detail::DocumentState state = self.current();
    const std::size_t position = self.position_of(target.layer);
    const Layer& layer = *state.layers[position];
    const bool on_mask = target.part == TargetPart::mask;
    if (!on_mask && layer.kind() != LayerKind::pixel) {
        throw DocumentError("The layer " + self.layer_label(layer) + detail::no_pixels(layer) +
                            " to paint on; paint on its mask instead.");
    }
    if (on_mask && !layer.mask()) {
        throw DocumentError("The layer " + self.layer_label(layer) + " has no mask to paint on.");
    }
    const std::size_t channels = on_mask ? 1 : state.channels;
    if (paint.size() != channels) {
        throw DocumentError("A stroke on " +
                            (on_mask ? "the mask of " + self.layer_label(layer)
                                     : "the pixels of " + self.layer_label(layer)) +
                            " needs " + std::to_string(channels) + " paint value" +
                            (channels == 1 ? "" : "s") + " (one per channel), but " +
                            std::to_string(paint.size()) + " were given.");
    }
    std::vector<float> values;
    for (const double value : paint) {
        const bool usable =
            on_mask ? value >= 0.0 && value <= 1.0
                    : std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max();
        if (!usable) {
            throw DocumentError(on_mask ? "The paint for a mask must be a value from 0 to 1, not " +
                                              number_text(value) + "."
                                        : "The paint value " + number_text(value) +
                                              " is not a finite number.");
        }
        values.push_back(static_cast<float>(value));
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const StrokePlan plan(stroke, state.width, state.height);
    if (plan.empty()) {
        return false;
    }
    Image painted = detail::copy_image(on_mask ? *layer.mask() : *layer.pixels(), context);
    if (!paint_image(plan, painted, values, state.selection, context)) {
        return false;
    }
    std::string description =
        std::string("Brush stroke on ") + (on_mask ? "the mask of " : "") + self.layer_label(layer);
    const auto changed = self.changed_copy(layer);
    auto image = std::make_shared<const Image>(std::move(painted));
    if (on_mask) {
        detail::DocumentAccess::set_mask(*changed, std::move(image));
    } else {
        detail::DocumentAccess::set_pixels(*changed, std::move(image));
    }
    state.layers[position] = changed;
    self.record(std::move(state),
                HistoryStep{.kind = StepKind::paint,
                            .description = std::move(description),
                            .target = target,
                            .process = std::nullopt,
                            .replayable = false},
                context);
    return true;
}

bool Document::erase_stroke(const BrushStroke& stroke, const Target& target,
                            const ExecutionContext& context) {
    Implementation& self = implementation();
    check_stroke(stroke);
    detail::DocumentState state = self.current();
    const std::size_t position = self.position_of(target.layer);
    const Layer& layer = *state.layers[position];
    const bool on_mask = target.part == TargetPart::mask;
    if (on_mask && !layer.mask()) {
        throw DocumentError("The layer " + self.layer_label(layer) + " has no mask to erase on.");
    }
    if (!on_mask && detail::block_start(state.layers, position) == 0) {
        throw DocumentError(
            (layer.kind() == LayerKind::group
                 ? "The group " + self.layer_label(layer) + " starts at the bottom of the stack"
                 : "The layer " + self.layer_label(layer) + " is the bottom layer") +
            ", and a document has no transparency: erasing it would only show "
            "the black that the composite starts from. To hide parts of it, "
            "paint on its mask; to cover something in it, paint over it with the "
            "brush.");
    }
    if (!on_mask && layer.mask() && !layer.mask_enabled()) {
        throw DocumentError(
            "The mask of " + self.named(layer) +
            " is switched off, so the eraser, which hides the layer through its mask, would hide "
            "nothing that shows. Switch the mask on first, or choose the mask to paint on it.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const StrokePlan plan(stroke, state.width, state.height);
    if (plan.empty()) {
        return false;
    }
    const bool adds_mask = !layer.mask();
    Image painted;
    if (adds_mask) {
        // A mask that shows everything, for the stroke to hide parts of.
        painted = Image::uninitialized(state.width, state.height, 1);
        std::fill(painted.samples().begin(), painted.samples().end(), 1.0F);
    } else {
        painted = detail::copy_image(*layer.mask(), context);
    }
    const float hide[] = {0.0F};
    if (!paint_image(plan, painted, hide, state.selection, context)) {
        return false;
    }
    std::string description = std::string("Eraser stroke on ") + (on_mask ? "the mask of " : "") +
                              self.layer_label(layer) + (adds_mask ? " (adds a mask)" : "");
    const auto changed = self.changed_copy(layer);
    auto image = std::make_shared<const Image>(std::move(painted));
    if (adds_mask) {
        // A mask the stroke makes is on, whatever switch the layer kept without one.
        detail::DocumentAccess::set_mask_on(*changed, std::move(image));
    } else {
        detail::DocumentAccess::set_mask(*changed, std::move(image));
    }
    state.layers[position] = changed;
    self.record(std::move(state),
                HistoryStep{.kind = StepKind::paint,
                            .description = std::move(description),
                            .target = Target{target.layer, TargetPart::mask},
                            .process = std::nullopt,
                            .replayable = false},
                context);
    return true;
}

bool Document::clone_stroke(const BrushStroke& stroke, PixelOffset offset, CloneSource source,
                            const Target& target, const ExecutionContext& context, CloneMode mode) {
    Implementation& self = implementation();
    check_stroke(stroke);
    for (const std::int64_t part : {offset.x, offset.y}) {
        if (part < -largest_clone_offset || part > largest_clone_offset) {
            throw DocumentError("The offset of a clone stroke has the part " +
                                std::to_string(part) +
                                "; offsets must be whole numbers of pixels from -1e9 to 1e9.");
        }
    }
    if (mode != CloneMode::copy && mode != CloneMode::heal && mode != CloneMode::spot_heal) {
        throw DocumentError("A retouching stroke must copy, heal or spot heal.");
    }
    if (mode == CloneMode::spot_heal && offset != PixelOffset{}) {
        throw DocumentError("Spot healing chooses its own source. Pass a zero offset.");
    }
    if (source != CloneSource::layer && source != CloneSource::image) {
        throw DocumentError("The source of a clone stroke must be the layer or the image.");
    }
    detail::DocumentState state = self.current();
    const std::size_t position = self.position_of(target.layer);
    const Layer& layer = *state.layers[position];
    if (target.part == TargetPart::mask) {
        throw DocumentError("A clone stroke paints the pixels of a layer, not a mask; choose the "
                            "layer " +
                            self.layer_label(layer) + " rather than its mask.");
    }
    if (layer.kind() != LayerKind::pixel) {
        throw DocumentError("The layer " + self.layer_label(layer) + detail::no_pixels(layer) +
                            " to clone on.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const StrokePlan plan(stroke, state.width, state.height);
    if (plan.empty()) {
        return false;
    }
    // The source as it is before the stroke; the stroke paints into a copy.
    std::shared_ptr<const Image> from = layer.pixels();
    if (source == CloneSource::image) {
        // The groups the layer is in mix as they do in the stack.
        from = self.composite_of_layers(detail::stack_up_to(state.layers, position), context);
    }
    Image painted = detail::copy_image(*layer.pixels(), context);
    std::optional<HealingGrid> healing;
    if (mode == CloneMode::heal) {
        healing.emplace(*from, offset, stroke.brush.diameter);
    }
    std::optional<SpotSource> spot;
    if (mode == CloneMode::spot_heal) {
        spot.emplace(plan, *from, stroke.brush.diameter, context);
        if (spot->empty()) {
            return false;
        }
        offset = spot->offset().value_or(PixelOffset{});
    }
    if (!clone_image(plan, painted, *from, offset, healing ? &*healing : nullptr,
                     spot ? &*spot : nullptr, state.selection, context)) {
        return false;
    }
    std::string description = (spot      ? "Spot healing stroke on "
                               : healing ? "Healing stroke on "
                                         : "Clone stroke on ") +
                              self.layer_label(layer) +
                              (source == CloneSource::image ? " from the image" : " from itself");
    if (!spot) {
        description +=
            ", offset (" + std::to_string(offset.x) + ", " + std::to_string(offset.y) + ")";
    }
    const auto changed = self.changed_copy(layer);
    detail::DocumentAccess::set_pixels(*changed, std::make_shared<const Image>(std::move(painted)));
    state.layers[position] = changed;
    self.record(std::move(state),
                HistoryStep{.kind = StepKind::paint,
                            .description = std::move(description),
                            .target = Target{target.layer, TargetPart::pixels},
                            .process = std::nullopt,
                            .replayable = false},
                context);
    return true;
}

} // namespace starbench
