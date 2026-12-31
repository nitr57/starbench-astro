// SPDX-License-Identifier: GPL-3.0-or-later

// The picture of Annotation (annotation/scene.h).
//
// Method (provenance). The labels are placed one after the other in the order of the objects'
// importance, each at the best of a ranked set of candidate positions that is free: the eight
// positions around a point and their order of preference (above right first, then above left,
// below left, below right, right, above, left, below) are those of J. Christensen, J. Marks and
// S. Shieber, "An Empirical Study of Algorithms for Point-Feature Label Placement", ACM
// Transactions on Graphics 14 (1995) 203-232, after E. Imhof, "Positioning Names on
// Maps", The American Cartographer 2 (1975) 128-144. Candidates further away with a leader line
// come after those. A candidate is free when it overlaps no other label, no marker's line, no
// star's core and stays inside the picture; among the free ones the cost adds the rank, the
// brightness of the picture under the label (a label reads best over dark sky) and the length of
// a leader. This is the greedy method of the study; it never moves a label once placed, so a
// more important object never gives way to a less important one. A label must also be
// unambiguous, Imhof's rule: a candidate nearer to another object's marker than to its own (by
// 0.3 em) is refused, and the labels of different objects keep 0.6 em apart. The colours of the
// markers and designations contrast with the light of their own kind (blue on red emission
// nebulae, pink on blue reflection nebulae); check_colours.py beside this file derives them,
// raising the lightness where the contrast over a bright core under the halo would fall below
// 4.5, and prints their contrasts and their differences under simulated colour vision
// deficiencies.
//
// The figure lines of the constellations (the stick figures of the IAU's charts, made with Sky &
// Telescope, as d3-celestial gives them; constellations.cpp reads them) are drawn as an atlas
// draws them, and take no part in the placing of labels: each arc between two stars follows its
// great circle in steps of about twelve pixels through the solution with its distortion, so
// that it bends as the picture does; a piece ends where a point falls behind the camera or far
// outside the picture, or where two points jump a quarter of the picture apart (the projection's
// horizon between them), and what remains is clipped at the frame. A line stops short of each
// star it ends on, so that the star stays visible: by the radius of the marker drawn there and
// 0.15 em more, or, unmarked, where the ticks of a star's marker of its magnitude would begin
// (figure_gap). The lines are painted after the grid and the dashed borders and before the
// halo, the markers, the labels and the grid labels, so that everything with a meaning lies
// above them; in a light blue at 0.65 in Chart and 0.5 in Quiet, and at 0.45 and thinner in
// Poster, under its brackets and leaders (check_colours.py, LINES).

#include "annotation/scene.h"

#include "annotation/constellations.h"
#include "annotation/text.h"
#include "annotation/text_numbers.h"
#include "processes/geometry_core.h"
#include "text/number_text.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <variant>

namespace starbench::detail::annotation {

namespace {

using glyphs::Face;

constexpr double degree = std::numbers::pi / 180.0;

constexpr Colour label_colour{0.95, 0.95, 0.95};
constexpr Colour minor_label_colour{0.90, 0.90, 0.90};
constexpr Colour name_colour{0.90, 0.90, 0.90};
constexpr Colour white{1.0, 1.0, 1.0};
constexpr Colour halo_colour{0.03, 0.03, 0.035};
constexpr Colour grid_colour{0.80, 0.82, 0.86};
constexpr Colour grid_label_colour{0.85, 0.85, 0.85};
constexpr Colour neutral_marker{0.90, 0.90, 0.90};
/// #050506.
constexpr Colour band_colour{5.0 / 255.0, 5.0 / 255.0, 6.0 / 255.0};
constexpr Colour credit_colour{0.70, 0.70, 0.70};
/// The borders and names of constellations: a muted warm grey, apart from the grid's cool one.
constexpr Colour border_colour{0.86, 0.78, 0.58};
constexpr Colour constellation_colour{0.88, 0.82, 0.66};
/// The figure lines of constellations: a calm light blue, solid, apart from the dashed warm
/// borders and the faint grey grid (check_colours.py, LINES), #8FB0E8.
constexpr Colour figure_colour{0.561, 0.690, 0.910};
/// The warm white of the labels of Chart and Poster, #EEE8DC.
constexpr Colour warm_white{0.933, 0.910, 0.863};

/// The lines of the legend that are no kind of marker.
enum class LegendLine { figure, border };
/// An entry of the legend: a kind of marker or a line.
using LegendEntry = std::variant<SkyObjectKind, LegendLine>;

// --- Coverage accumulated over the whole picture -----------------------------------------------

/// The union of coverages (the largest value per pixel), kept per row.
class Layer {
  public:
    explicit Layer(std::size_t height) : rows_(height) {}

    void add(const Coverage& coverage) {
        for (const CoverageRow& row : coverage.rows) {
            if (row.y < 0 || row.y >= static_cast<long>(rows_.size()) || row.values.empty()) {
                continue;
            }
            CoverageRow& target = rows_[static_cast<std::size_t>(row.y)];
            target.y = row.y;
            if (target.values.empty()) {
                target.first_x = row.first_x;
                target.values = row.values;
                continue;
            }
            const long first = std::min(target.first_x, row.first_x);
            const long end = std::max(target.first_x + static_cast<long>(target.values.size()),
                                      row.first_x + static_cast<long>(row.values.size()));
            if (first != target.first_x ||
                end != target.first_x + static_cast<long>(target.values.size())) {
                std::vector<float> grown(static_cast<std::size_t>(end - first), 0.0F);
                std::copy(target.values.begin(), target.values.end(),
                          grown.begin() + (target.first_x - first));
                target.values = std::move(grown);
                target.first_x = first;
            }
            for (std::size_t i = 0; i < row.values.size(); ++i) {
                float& value = target.values[static_cast<std::size_t>(row.first_x - target.first_x +
                                                                      static_cast<long>(i))];
                value = std::max(value, row.values[i]);
            }
        }
    }

    [[nodiscard]] Coverage coverage() const {
        Coverage result;
        for (const CoverageRow& row : rows_) {
            if (!row.values.empty()) {
                result.rows.push_back(row);
            }
        }
        return result;
    }

  private:
    std::vector<CoverageRow> rows_;
};

// --- The picture's brightness and what is taken, on a grid of cells ----------------------------

struct Box {
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;

    [[nodiscard]] double width() const { return right - left; }
    [[nodiscard]] double height() const { return bottom - top; }
    [[nodiscard]] double area() const { return std::max(0.0, width()) * std::max(0.0, height()); }
    [[nodiscard]] Box grown(double by) const {
        return {left - by, top - by, right + by, bottom + by};
    }
    [[nodiscard]] Box moved(double dx, double dy) const {
        return {left + dx, top + dy, right + dx, bottom + dy};
    }
};

class Cells {
  public:
    Cells(const Image& image, double cell) : cell_(cell) {
        columns_ = static_cast<std::size_t>(std::ceil(static_cast<double>(image.width()) / cell));
        rows_ = static_cast<std::size_t>(std::ceil(static_cast<double>(image.height()) / cell));
        columns_ = std::max<std::size_t>(columns_, 1);
        rows_ = std::max<std::size_t>(rows_, 1);
        const std::size_t count = columns_ * rows_;
        std::vector<double> sum(count, 0.0);
        std::vector<double> n(count, 0.0);
        maximum_.assign(count, 0.0F);
        taken_.assign(count, 0);
        const std::size_t width = image.width();
        const std::size_t channels = image.channels();
        for (std::size_t y = 0; y < image.height(); ++y) {
            const std::size_t cy =
                std::min(rows_ - 1, static_cast<std::size_t>(static_cast<double>(y) / cell));
            for (std::size_t x = 0; x < width; ++x) {
                const std::size_t at = y * width + x;
                double value = 0.0;
                if (channels >= 3) {
                    value = 0.2126 * image.plane(0)[at] + 0.7152 * image.plane(1)[at] +
                            0.0722 * image.plane(2)[at];
                } else if (channels > 0) {
                    value = image.plane(0)[at];
                }
                if (!std::isfinite(value)) {
                    value = 0.0;
                }
                value = std::clamp(value, 0.0, 1.0);
                const std::size_t cx =
                    std::min(columns_ - 1, static_cast<std::size_t>(static_cast<double>(x) / cell));
                sum[cy * columns_ + cx] += value;
                n[cy * columns_ + cx] += 1.0;
                float& m = maximum_[cy * columns_ + cx];
                m = std::max(m, static_cast<float>(value));
            }
        }
        // Integral image of the mean brightness of the cells.
        integral_.assign((columns_ + 1) * (rows_ + 1), 0.0);
        for (std::size_t y = 0; y < rows_; ++y) {
            double row_sum = 0.0;
            for (std::size_t x = 0; x < columns_; ++x) {
                const std::size_t at = y * columns_ + x;
                row_sum += n[at] > 0.0 ? sum[at] / n[at] : 0.0;
                integral_[(y + 1) * (columns_ + 1) + x + 1] =
                    integral_[y * (columns_ + 1) + x + 1] + row_sum;
            }
        }
        // The cores of stars: cells whose brightest pixel is near white. Where most of the
        // picture is that bright (an overexposed picture), cores are no obstacle.
        std::vector<float> sorted = maximum_;
        std::sort(sorted.begin(), sorted.end());
        const float high = sorted[static_cast<std::size_t>(0.997 * static_cast<double>(count - 1))];
        core_threshold_ = std::max(0.9F, high);
        std::size_t cores = 0;
        for (const float m : maximum_) {
            cores += m >= core_threshold_ ? 1 : 0;
        }
        cores_count_ = cores > count / 7 ? 0 : 1;
    }

    [[nodiscard]] double cell() const { return cell_; }

    /// What a cell holds; spaced: the room kept around the label of an object.
    enum : std::uint8_t { marker = 1, label = 2, reserved = 4, edge = 8, spaced = 16 };

    /// The cells a box touches.
    template <typename Visit> void each(const Box& box, const Visit& visit) const {
        const long x0 = std::max(0L, static_cast<long>(std::floor(box.left / cell_)));
        const long y0 = std::max(0L, static_cast<long>(std::floor(box.top / cell_)));
        const long x1 = std::min(static_cast<long>(columns_) - 1,
                                 static_cast<long>(std::floor(box.right / cell_)));
        const long y1 = std::min(static_cast<long>(rows_) - 1,
                                 static_cast<long>(std::floor(box.bottom / cell_)));
        for (long y = y0; y <= y1; ++y) {
            for (long x = x0; x <= x1; ++x) {
                visit(static_cast<std::size_t>(y) * columns_ + static_cast<std::size_t>(x));
            }
        }
    }

    /// Whether a label may lie in the box: nothing taken there, no star's core.
    [[nodiscard]] bool free(const Box& box, std::uint8_t avoid, bool cores = true) const {
        bool ok = true;
        each(box, [&](std::size_t at) {
            ok = ok && (taken_[at] & avoid) == 0 &&
                 !(cores && cores_count_ != 0 && maximum_[at] >= core_threshold_);
        });
        return ok;
    }

    void take(const Box& box, std::uint8_t what) {
        each(box, [&](std::size_t at) { taken_[at] |= what; });
    }

    void take_point(Point p, std::uint8_t what) {
        if (p.x < 0.0 || p.y < 0.0) {
            return;
        }
        const auto x = static_cast<std::size_t>(p.x / cell_);
        const auto y = static_cast<std::size_t>(p.y / cell_);
        if (x < columns_ && y < rows_) {
            taken_[y * columns_ + x] |= what;
        }
    }

    void take_line(const std::vector<Point>& points, bool closed, std::uint8_t what) {
        const std::size_t count = points.size();
        for (std::size_t i = 0; i + (closed ? 0 : 1) < count; ++i) {
            const Point a = points[i];
            const Point b = points[(i + 1) % count];
            const double len = std::hypot(b.x - a.x, b.y - a.y);
            const int steps = std::max(1, static_cast<int>(std::ceil(len / (cell_ * 0.5))));
            for (int k = 0; k <= steps; ++k) {
                const double t = static_cast<double>(k) / steps;
                take_point({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}, what);
            }
        }
    }

    /// Whether the line from a to b crosses taken cells or a core.
    [[nodiscard]] bool line_free(Point a, Point b, std::uint8_t avoid) const {
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        const int steps = std::max(1, static_cast<int>(std::ceil(len / (cell_ * 0.5))));
        for (int k = 0; k <= steps; ++k) {
            const double t = static_cast<double>(k) / steps;
            const Point p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
            if (p.x < 0.0 || p.y < 0.0) {
                return false;
            }
            const auto x = static_cast<std::size_t>(p.x / cell_);
            const auto y = static_cast<std::size_t>(p.y / cell_);
            if (x >= columns_ || y >= rows_) {
                return false;
            }
            const std::size_t at = y * columns_ + x;
            if ((taken_[at] & avoid) != 0 ||
                (cores_count_ != 0 && maximum_[at] >= core_threshold_)) {
                return false;
            }
        }
        return true;
    }

    /// The mean brightness of the picture in the box, 0 to 1.
    [[nodiscard]] double brightness(const Box& box) const {
        const auto clampx = [&](double v) {
            return static_cast<std::size_t>(
                std::clamp(std::floor(v / cell_), 0.0, static_cast<double>(columns_)));
        };
        const auto clampy = [&](double v) {
            return static_cast<std::size_t>(
                std::clamp(std::floor(v / cell_), 0.0, static_cast<double>(rows_)));
        };
        const std::size_t x0 = clampx(box.left);
        const std::size_t y0 = clampy(box.top);
        const std::size_t x1 = std::max(x0 + 1, std::min(columns_, clampx(box.right) + 1));
        const std::size_t y1 = std::max(y0 + 1, std::min(rows_, clampy(box.bottom) + 1));
        if (x0 >= columns_ || y0 >= rows_) {
            return 1.0;
        }
        const std::size_t stride = columns_ + 1;
        const double total = integral_[y1 * stride + x1] - integral_[y0 * stride + x1] -
                             integral_[y1 * stride + x0] + integral_[y0 * stride + x0];
        return total / static_cast<double>((x1 - x0) * (y1 - y0));
    }

  private:
    double cell_;
    std::size_t columns_ = 0;
    std::size_t rows_ = 0;
    std::vector<float> maximum_;
    std::vector<std::uint8_t> taken_;
    std::vector<double> integral_;
    float core_threshold_ = 1.0F;
    int cores_count_ = 1;
};

// --- Text ---------------------------------------------------------------------------------------

struct TextPiece {
    TextLine line;
    Point origin; // start of the baseline
    Colour colour;
    double opacity = 1.0;
};

/// The part of the path's contours above the line y = limit (keep_above) or below it.
Path clipped_at(const Path& path, double limit, bool keep_above) {
    Path inside;
    for (const Contour& contour : path.contours) {
        Contour cut;
        for (std::size_t i = 0; i < contour.size(); ++i) {
            const Point a = contour[i];
            const Point b = contour[(i + 1) % contour.size()];
            const bool a_in = keep_above ? a.y <= limit : a.y >= limit;
            const bool b_in = keep_above ? b.y <= limit : b.y >= limit;
            if (a_in) {
                cut.push_back(a);
            }
            if (a_in != b_in) {
                const double t = (limit - a.y) / (b.y - a.y);
                cut.push_back({a.x + (b.x - a.x) * t, limit});
            }
        }
        inside.add(std::move(cut));
    }
    return inside;
}

struct Ink {
    Layer halo;
    std::vector<std::pair<Path, Colour>> lines;
    std::vector<TextPiece> texts;
    std::size_t width;
    std::size_t height;
    double halo_radius;
    /// Where the markers end: the edges of the caption's band, or the picture's.
    double marker_top = 0.0;
    double marker_bottom;

    Ink(std::size_t w, std::size_t h, double radius)
        : halo(h), width(w), height(h), halo_radius(radius), marker_bottom(static_cast<double>(h)) {
    }

    /// A line drawn in a colour of the width, with its halo; a marker's line ends at the band.
    void stroke(const std::vector<Point>& points, bool closed, double line_width,
                const Colour& colour, bool round_caps = true, bool marker = false) {
        if (points.size() < 2) {
            return;
        }
        // The band covers what lies under it: the path is cut by the band's edge.
        const auto clipped = [&](Path path) {
            if (marker && marker_bottom < static_cast<double>(height)) {
                path = clipped_at(path, marker_bottom, true);
            }
            if (marker && marker_top > 0.0) {
                path = clipped_at(path, marker_top, false);
            }
            return path;
        };
        halo.add(
            fill(clipped(stroke_path(points, line_width + 2.0 * halo_radius, closed, round_caps)),
                 width, height));
        lines.emplace_back(clipped(stroke_path(points, line_width, closed, round_caps)), colour);
    }

    void text(const TextLine& line, Point origin, const Colour& colour, bool with_halo = true,
              double opacity = 1.0) {
        if (with_halo) {
            const Coverage letters = fill(moved(line.outline, origin.x, origin.y), width, height);
            halo.add(dilate(letters, halo_radius * 1.6, width, height));
        }
        texts.push_back({line, origin, colour, opacity});
    }
};

// --- Numbers in the picture ---------------------------------------------------------------------

std::string signed_degrees_text(double value, double step_arcsec) {
    const char* sign = value < 0.0 ? "−" : "+";
    const double magnitude = std::abs(value);
    if (step_arcsec >= 3600.0 - 1e-6) {
        return sign + integer_text(static_cast<std::int64_t>(std::lround(magnitude))) + "°";
    }
    if (step_arcsec >= 60.0 - 1e-6) {
        const auto total = static_cast<std::int64_t>(std::lround(magnitude * 60.0));
        return sign + integer_text(total / 60) + "°" + two_digits(total % 60) + "′";
    }
    const auto total = static_cast<std::int64_t>(std::lround(magnitude * 3600.0));
    return sign + integer_text(total / 3600) + "°" + two_digits((total / 60) % 60) + "′" +
           two_digits(total % 60) + "″";
}

std::string hours_text(double ra_degrees, double step_seconds) {
    double hours = std::fmod(ra_degrees / 15.0, 24.0);
    if (hours < 0.0) {
        hours += 24.0;
    }
    if (step_seconds >= 3600.0 - 1e-6) {
        return integer_text(std::lround(hours) % 24) + "ʰ";
    }
    if (step_seconds >= 60.0 - 1e-6) {
        const auto total = static_cast<std::int64_t>(std::lround(hours * 60.0)) % (24 * 60);
        return integer_text(total / 60) + "ʰ" + two_digits(total % 60) + "ᵐ";
    }
    const auto total = static_cast<std::int64_t>(std::lround(hours * 3600.0)) % (24 * 3600);
    return integer_text(total / 3600) + "ʰ" + two_digits((total / 60) % 60) + "ᵐ" +
           two_digits(total % 60) + "ˢ";
}

/// The round angle of the scale bar, without decimals: "30″", "2′", "1°".
std::string bar_text(double arcsec) {
    if (arcsec >= 3600.0 - 1e-6) {
        return integer_text(static_cast<std::int64_t>(std::lround(arcsec / 3600.0))) + "°";
    }
    if (arcsec >= 60.0 - 1e-6) {
        return integer_text(static_cast<std::int64_t>(std::lround(arcsec / 60.0))) + "′";
    }
    return integer_text(static_cast<std::int64_t>(std::lround(arcsec))) + "″";
}

/// A field's size, both sides in the unit of the smaller: "78′ × 53′", "5.3° × 3.5°".
std::string field_size_text(double width_degrees, double height_degrees) {
    const double smaller = std::min(width_degrees, height_degrees);
    double factor = 1.0;
    const char* unit = "°";
    if (smaller * 60.0 < 1.0) {
        factor = 3600.0;
        unit = "″";
    } else if (smaller < 1.0) {
        factor = 60.0;
        unit = "′";
    }
    const auto side = [&](double degrees) {
        const double value = degrees * factor;
        return fixed_text(value, value >= 10.0 ? 0 : 1) + unit;
    };
    return side(width_degrees) + " × " + side(height_degrees);
}

std::optional<std::string> keyword_text(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name != name) {
            continue;
        }
        if (const auto* text = std::get_if<std::string>(&keyword.value)) {
            return std::string(trimmed_text(*text));
        }
        if (const auto* real = std::get_if<double>(&keyword.value)) {
            return shortest_real_text(*real);
        }
        if (const auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            return integer_text(*integer);
        }
    }
    return std::nullopt;
}

std::optional<double> keyword_number(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name != name) {
            continue;
        }
        if (const auto* real = std::get_if<double>(&keyword.value)) {
            return *real;
        }
        if (const auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            return static_cast<double>(*integer);
        }
        if (const auto* text = std::get_if<std::string>(&keyword.value)) {
            return parse_real(trimmed_text(*text));
        }
    }
    return std::nullopt;
}

/// The exposure of the caption: the total, and for a stack of frames of one exposure that
/// exposure and the number of frames. An integration of Starbench writes the total as EXPTIME
/// and TEXPTIME and the exposure of each frame, where they have the same, as DIT; a stack that
/// has NCOMBINE above 1 but neither DIT nor TEXPTIME, as other programs write it, holds the
/// exposure of one frame in EXPTIME.
struct CaptionExposure {
    std::optional<double> total;
    std::optional<double> each;
    std::optional<double> frames;
};

CaptionExposure caption_exposure(const ImageMetadata& metadata) {
    CaptionExposure exposure;
    const auto time = keyword_number(metadata, "EXPTIME");
    if (!time || !(*time > 0.0)) {
        return exposure;
    }
    exposure.total = time;
    const auto frames = keyword_number(metadata, "NCOMBINE");
    if (!frames || !(*frames > 1.0)) {
        return exposure;
    }
    exposure.frames = frames;
    if (const auto each = keyword_number(metadata, "DIT"); each && *each > 0.0) {
        // The exposures the total holds: an integration of integrations counts its files in
        // NCOMBINE, not their frames.
        const double count = std::round(*time / *each);
        if (count > 1.0 && std::abs(count * *each - *time) <= 1e-6 * *time) {
            exposure.each = each;
            exposure.frames = count;
        }
    } else if (!keyword_number(metadata, "TEXPTIME")) {
        exposure.each = time;
        exposure.total = *time * *frames;
    }
    return exposure;
}

std::string duration_text(double seconds) {
    if (seconds >= 3600.0) {
        const auto minutes = static_cast<std::int64_t>(std::lround(seconds / 60.0));
        return integer_text(minutes / 60) + " h " + integer_text(minutes % 60) + " min";
    }
    if (seconds >= 120.0) {
        return integer_text(static_cast<std::int64_t>(std::lround(seconds / 60.0))) + " min";
    }
    return fixed_text(seconds, seconds < 10.0 ? 1 : 0) + " s";
}

// --- Objects ------------------------------------------------------------------------------------

std::string fold(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c != ' ' && c != '\t') {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return out;
}

bool ends_with(const std::string& text, const std::string& end) {
    return text.size() >= end.size() &&
           text.compare(text.size() - end.size(), end.size(), end) == 0;
}

/// Latin letters in capitals; other characters as they are.
std::string capitals(std::string_view text) {
    std::string out(text);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto c = static_cast<unsigned char>(out[i]);
        if (c >= 'a' && c <= 'z') {
            out[i] = static_cast<char>(c - 'a' + 'A');
        } else if (c == 0xC3 && i + 1 < out.size()) {
            // The small letters of Latin-1 (à to þ, not ÷), as in "Boötes".
            const auto next = static_cast<unsigned char>(out[i + 1]);
            if (next >= 0xA0 && next <= 0xBE && next != 0xB7) {
                out[i + 1] = static_cast<char>(next - 0x20);
            }
            ++i;
        }
    }
    return out;
}

/// A Messier number ("M 42"), not one of Minkowski's planetary nebulae ("M 1-1").
bool is_messier(const std::string& designation) {
    return designation.size() > 2 && designation.rfind("M ", 0) == 0 &&
           std::all_of(designation.begin() + 2, designation.end(),
                       [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
}

std::optional<std::string> messier_of(const SkyObject& object) {
    if (is_messier(object.designation)) {
        return object.designation;
    }
    for (const std::string& other : object.other_designations) {
        if (is_messier(other)) {
            return other;
        }
    }
    return std::nullopt;
}

bool is_caldwell(const std::string& designation) { return designation.rfind("C ", 0) == 0; }

bool caldwell_of(const SkyObject& object) {
    return is_caldwell(object.designation) ||
           std::any_of(object.other_designations.begin(), object.other_designations.end(),
                       [](const std::string& d) { return is_caldwell(d); });
}

/// An object as the picture shows it.
struct Shown {
    const SkyObject* object = nullptr;
    /// The common name as labels show it (common_name_text), and the designation that labels it.
    std::string name;
    std::string designation;
    Point centre;
    /// The outline of its extent in pixels (72 points), empty for an object without a size.
    std::vector<Point> extent;
    double priority = 0.0;
    /// A Messier or Caldwell object, one with a common name, or a named star.
    bool notable = false;
    /// The label's lines, their faces, sizes (in em) and colours; the first may be spaced out.
    std::string line1;
    std::string line2;
    Face face1 = Face::medium;
    Face face2 = Face::serif_italic;
    double size1 = 1.0;
    double size2 = 0.85;
    double tracking1 = 0.0;
    Colour colour1 = label_colour;
    Colour colour2 = name_colour;
    double opacity1 = 1.0;
    /// Chart: the radius (in em) of the mark of the kind's colour before the first line; 0 for
    /// none.
    double mark = 0.0;
    Colour mark_colour = label_colour;
    /// Whether the label carries the common name; off where a neighbour prints the same name.
    bool show_name = true;
    /// The marker's lines, the factor of the line width, and the points that bound it (for the
    /// label's candidates and their association).
    std::vector<std::vector<Point>> marker_lines;
    std::vector<bool> marker_closed;
    double line_factor = 1.0;
    std::vector<Point> hull;
    bool labelled = false;
    /// Larger than nine tenths of the picture: no marker, a region label.
    bool too_large = false;
    /// A star inside the nebula named after it: the nebula's label names both, the star keeps
    /// its marker only.
    const SkyObject* merged_into = nullptr;
    /// The objects a joint marker stands for besides this one, which leads it, and their
    /// designations as their labels would show them.
    std::vector<const SkyObject*> joined_objects;
    std::vector<std::string> joined;
};

double magnitude_or(const SkyObject& object, double fallback) {
    return std::isfinite(object.magnitude) ? object.magnitude : fallback;
}

std::vector<Point> extent_outline(const SkyObject& object, const WorldCoordinates& solution) {
    std::vector<Point> points;
    if (!std::isfinite(object.major) || object.major <= 0.0) {
        return points;
    }
    const double a = object.major / 120.0; // semi-axes in degrees
    const double b = std::isfinite(object.minor) && object.minor > 0.0 ? object.minor / 120.0 : a;
    const double pa = std::isfinite(object.position_angle) ? object.position_angle : 0.0;
    constexpr int count = 72;
    for (int i = 0; i < count; ++i) {
        // The position angle of the point; the first lies at the end of the major axis, so that
        // points 0, 18, 36 and 54 are the ends of the axes.
        const double theta = pa + 360.0 * i / count;
        const double phi = (theta - pa) * degree;
        const double r = a * b / std::hypot(b * std::cos(phi), a * std::sin(phi));
        const auto pixel = solution.sky_to_pixel(offset_position(object.position, theta, r));
        if (pixel) {
            points.push_back({pixel->x, pixel->y});
        }
    }
    if (points.size() < count) {
        points.clear();
    }
    return points;
}

/// The points of an ellipse in pixels around a centre; the first lies at the end of the major
/// axis, so that a quarter of the points apart lie the ends of the axes.
std::vector<Point> ellipse(Point centre, double a, double b, double angle, int count = 72) {
    std::vector<Point> points;
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    for (int i = 0; i < count; ++i) {
        const double t = 2.0 * std::numbers::pi * i / count;
        const double x = a * std::cos(t);
        const double y = b * std::sin(t);
        points.push_back({centre.x + x * c - y * s, centre.y + x * s + y * c});
    }
    return points;
}

/// The extent scaled up about its centre so that its smaller half-width is at least the minimum,
/// or a circle of the minimum where there is none.
std::vector<Point> marker_outline(const Shown& shown, double minimum_radius) {
    if (shown.extent.empty()) {
        return ellipse(shown.centre, minimum_radius, minimum_radius, 0.0);
    }
    double smallest = std::numeric_limits<double>::infinity();
    double largest = 0.0;
    for (const Point& p : shown.extent) {
        const double r = std::hypot(p.x - shown.centre.x, p.y - shown.centre.y);
        smallest = std::min(smallest, r);
        largest = std::max(largest, r);
    }
    // A little larger than the catalogue's size, so that the line frames the object rather than
    // cuts through its faint outskirts: 1.22 times for a small object, 1.06 for a large one.
    const double size = largest / std::max(minimum_radius, 1e-9);
    const double frame = 1.22 - 0.16 * std::clamp((size - 2.0) / 8.0, 0.0, 1.0);
    const double scale = std::max(frame, std::max(minimum_radius * 0.5 / std::max(smallest, 1e-9),
                                                  minimum_radius / std::max(largest, 1e-9)));
    std::vector<Point> points;
    for (const Point& p : shown.extent) {
        points.push_back({shown.centre.x + (p.x - shown.centre.x) * scale,
                          shown.centre.y + (p.y - shown.centre.y) * scale});
    }
    return points;
}

Box bounds(const std::vector<Point>& points) {
    Box box{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
            -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
    for (const Point& p : points) {
        box.left = std::min(box.left, p.x);
        box.top = std::min(box.top, p.y);
        box.right = std::max(box.right, p.x);
        box.bottom = std::max(box.bottom, p.y);
    }
    return box;
}

/// An ellipse of 72 points broken at the ends of its axes by gaps of twice the half gap; empty
/// where it is too small for that.
std::vector<std::vector<Point>> broken_at_axes(const std::vector<Point>& outline, double half_gap) {
    std::vector<std::vector<Point>> arcs;
    const std::size_t quarter = outline.size() / 4;
    if (outline.size() != 72) {
        return arcs;
    }
    const double perimeter = length(outline, true);
    const auto skip = static_cast<std::size_t>(
        std::ceil(static_cast<double>(quarter) * half_gap / std::max(perimeter / 4.0, 1e-9)));
    if (2 * skip + 2 > quarter) {
        return arcs;
    }
    for (std::size_t k = 0; k < 4; ++k) {
        std::vector<Point> arc;
        for (std::size_t i = k * quarter + skip; i <= (k + 1) * quarter - skip; ++i) {
            arc.push_back(outline[i % outline.size()]);
        }
        arcs.push_back(std::move(arc));
    }
    return arcs;
}

struct MarkerLines {
    std::vector<std::vector<Point>> lines;
    std::vector<bool> closed;

    void add(std::vector<Point> points, bool is_closed) {
        lines.push_back(std::move(points));
        closed.push_back(is_closed);
    }
    void add_dashed(const std::vector<Point>& points, double dash, double gap) {
        for (auto& piece : dashed(points, true, dash, gap)) {
            add(std::move(piece), false);
        }
    }
    /// Four ticks of the length around a centre, outside a circle of the radius.
    void add_ticks(Point c, double radius, double tick) {
        add({{c.x - radius - tick, c.y}, {c.x - radius, c.y}}, false);
        add({{c.x + radius, c.y}, {c.x + radius + tick, c.y}}, false);
        add({{c.x, c.y - radius - tick}, {c.x, c.y - radius}}, false);
        add({{c.x, c.y + radius}, {c.x, c.y + radius + tick}}, false);
    }
    /// The corners of a box, arms of the length.
    void add_corners(const Box& box, double arm) {
        const std::array<std::array<double, 4>, 4> corners{{{box.left, box.top, 1, 1},
                                                            {box.right, box.top, -1, 1},
                                                            {box.right, box.bottom, -1, -1},
                                                            {box.left, box.bottom, 1, -1}}};
        for (const auto& k : corners) {
            add({{k[0] + k[2] * arm, k[1]}, {k[0], k[1]}, {k[0], k[1] + k[3] * arm}}, false);
        }
    }
    /// The corners of a diamond of the radius, arms of the length.
    void add_diamond(Point c, double r, double arm) {
        const std::array<Point, 4> tips{
            {{c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}}};
        for (std::size_t k = 0; k < 4; ++k) {
            const Point tip = tips[k];
            const auto toward = [&](Point to) {
                const double len = std::hypot(to.x - tip.x, to.y - tip.y);
                return Point{tip.x + (to.x - tip.x) / len * arm,
                             tip.y + (to.y - tip.y) / len * arm};
            };
            add({toward(tips[(k + 3) % 4]), tip, toward(tips[(k + 1) % 4])}, false);
        }
    }
    /// A circle with four ticks from it, inwards (globular clusters) or outwards (planetary
    /// nebulae).
    void add_ticked_circle(Point c, double r, double inner, double outer) {
        add(ellipse(c, r, r, 0.0), true);
        for (int k = 0; k < 4; ++k) {
            const double angle = k * std::numbers::pi / 2.0;
            const Point d{std::cos(angle), std::sin(angle)};
            add({{c.x + d.x * inner, c.y + d.y * inner}, {c.x + d.x * outer, c.y + d.y * outer}},
                false);
        }
    }
    /// A ring broken into four arcs by gaps of the length.
    void add_broken_ring(Point c, double r, double gap) {
        const auto ring = ellipse(c, r, r, 0.0, 96);
        const double circumference = 2.0 * std::numbers::pi * r;
        const double g = std::min(gap, circumference / 12.0);
        add_dashed(ring, circumference / 4.0 - g, g);
    }
};

/// The lines of a marker of the kind around the outline (in pixels), in units of em.
void build_marker(Shown& shown, double em, double scale) {
    const SkyObjectKind kind = shown.object->kind;
    MarkerLines m;
    const Point c = shown.centre;
    if (shown.too_large) {
        shown.hull = shown.extent;
        return;
    }
    if (kind == SkyObjectKind::star) {
        // Four ticks around a gap that grows with the star's brightness.
        const double brightness = std::clamp(6.0 - magnitude_or(*shown.object, 6.0), 0.0, 7.0);
        const double r = (0.35 + 0.07 * brightness) * em * scale;
        const double tick = 0.4 * em * scale;
        m.add_ticks(c, r, tick);
        shown.marker_lines = std::move(m.lines);
        shown.marker_closed = std::move(m.closed);
        shown.hull = ellipse(c, r + tick, r + tick, 0.0, 16);
        return;
    }
    const double base = 0.55 * em * scale;
    const std::vector<Point> outline = marker_outline(shown, base);
    const Box box = bounds(outline);
    const double radius = std::max(box.width(), box.height()) / 2.0;
    shown.hull = outline;
    switch (kind) {
    case SkyObjectKind::galaxy: {
        // The ellipse broken at the ends of its axes, which leaves the light of the galaxy's
        // tips free and makes the line lighter; closed where its largest radius is below an em,
        // where the gaps would leave only two brackets.
        double largest = 0.0;
        for (const Point& p : outline) {
            largest = std::max(largest, std::hypot(p.x - c.x, p.y - c.y));
        }
        auto arcs = shown.extent.empty() || largest < em ? std::vector<std::vector<Point>>{}
                                                         : broken_at_axes(outline, 0.2 * em);
        if (arcs.empty()) {
            m.add(outline, true);
        }
        for (auto& arc : arcs) {
            m.add(std::move(arc), false);
        }
        break;
    }
    case SkyObjectKind::galaxy_group:
    case SkyObjectKind::dark_nebula:
        m.add_dashed(outline, 0.45 * em, 0.3 * em);
        break;
    case SkyObjectKind::open_cluster: {
        const auto circle = ellipse(c, radius, radius, 0.0);
        m.add_dashed(circle, 0.06 * em, 0.3 * em);
        shown.hull = circle;
        break;
    }
    case SkyObjectKind::globular_cluster:
        m.add_ticked_circle(c, radius, radius * 0.7, radius);
        shown.hull = ellipse(c, radius, radius, 0.0);
        break;
    case SkyObjectKind::planetary_nebula: {
        const double r = std::max(radius, 0.4 * em * scale);
        m.add_ticked_circle(c, r, r, r + 0.4 * em);
        shown.hull = ellipse(c, r + 0.4 * em, r + 0.4 * em, 0.0, 16);
        break;
    }
    case SkyObjectKind::cluster_nebula:
    case SkyObjectKind::emission_nebula:
    case SkyObjectKind::nebula: {
        // Corners of the box around the extent.
        m.add_corners(box, std::max(0.35 * em, 0.22 * std::min(box.width(), box.height())));
        if (kind == SkyObjectKind::cluster_nebula) {
            // The dotted ring of the cluster touches each side of the box the corners mark, an
            // ellipse where the box is longer one way, so that ring and corners read as one
            // marker.
            m.add_dashed(ellipse(c, box.width() / 2.0, box.height() / 2.0, 0.0), 0.06 * em,
                         0.3 * em);
        }
        shown.hull = {{box.left, box.top},
                      {box.right, box.top},
                      {box.right, box.bottom},
                      {box.left, box.bottom}};
        break;
    }
    case SkyObjectKind::reflection_nebula: {
        // Corners of a diamond around the extent.
        const double r = std::max(box.width(), box.height()) / 2.0 * 1.2;
        m.add_diamond(c, r, std::max(0.35 * em, 0.3 * r));
        shown.hull = {{c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}};
        break;
    }
    case SkyObjectKind::supernova_remnant:
        m.add_broken_ring(c, radius, 0.4 * em);
        shown.hull = ellipse(c, radius, radius, 0.0, 96);
        break;
    case SkyObjectKind::star:
    case SkyObjectKind::other: {
        const double r = 0.4 * em * scale;
        const double tick = 0.4 * em * scale;
        m.add_ticks(c, r, tick);
        shown.hull = ellipse(c, r + tick, r + tick, 0.0, 16);
        break;
    }
    }
    shown.marker_lines = std::move(m.lines);
    shown.marker_closed = std::move(m.closed);
}

/// The family of markers that join where they overlap: 1 for the bright nebulae (corners and
/// diamonds), 2 for open clusters, 3 for dark nebulae; 0 for the kinds that never join, whose
/// markers keep their own shape (galaxies, globular clusters, planetary nebulae, supernova
/// remnants, groups of galaxies, stars).
int joining_family(SkyObjectKind kind) {
    switch (kind) {
    case SkyObjectKind::emission_nebula:
    case SkyObjectKind::cluster_nebula:
    case SkyObjectKind::nebula:
    case SkyObjectKind::reflection_nebula:
        return 1;
    case SkyObjectKind::open_cluster:
        return 2;
    case SkyObjectKind::dark_nebula:
        return 3;
    default:
        return 0;
    }
}

/// The marker of objects joined into one, around the box of their markers, in the shape of the
/// kind of the one that leads.
void build_joint_marker(Shown& shown, const Box& box, double em) {
    MarkerLines m;
    const Point c{(box.left + box.right) / 2.0, (box.top + box.bottom) / 2.0};
    switch (shown.object->kind) {
    case SkyObjectKind::open_cluster: {
        const double r = std::max(box.width(), box.height()) / 2.0;
        const auto circle = ellipse(c, r, r, 0.0);
        m.add_dashed(circle, 0.06 * em, 0.3 * em);
        shown.hull = circle;
        break;
    }
    case SkyObjectKind::dark_nebula: {
        const auto outline = ellipse(c, box.width() / 2.0, box.height() / 2.0, 0.0);
        m.add_dashed(outline, 0.45 * em, 0.3 * em);
        shown.hull = outline;
        break;
    }
    case SkyObjectKind::reflection_nebula: {
        const double r = std::max(box.width(), box.height()) / 2.0 * 1.2;
        m.add_diamond(c, r, std::max(0.35 * em, 0.3 * r));
        shown.hull = {{c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}};
        break;
    }
    default:
        m.add_corners(box, std::max(0.35 * em, 0.22 * std::min(box.width(), box.height())));
        if (shown.object->kind == SkyObjectKind::cluster_nebula) {
            m.add_dashed(ellipse(c, box.width() / 2.0, box.height() / 2.0, 0.0), 0.06 * em,
                         0.3 * em);
        }
        shown.hull = {{box.left, box.top},
                      {box.right, box.top},
                      {box.right, box.bottom},
                      {box.left, box.bottom}};
        break;
    }
    shown.marker_lines = std::move(m.lines);
    shown.marker_closed = std::move(m.closed);
}

// --- The symbols of Chart ----------------------------------------------------------------------
// The conventions of printed star atlases: a galaxy an ellipse, an open cluster a dashed circle,
// a globular cluster a circle with a cross, a planetary nebula a circle with four spikes, a
// bright nebula corner brackets, a dark nebula a dashed outline, a supernova remnant a dotted
// circle. Every symbol differs in shape from every other, so that the shape alone tells the kind
// and the colour only adds to it.

/// A dash pattern of long dashes with a dot between each two, along a closed line.
void add_dash_dot(MarkerLines& m, const std::vector<Point>& outline, double em) {
    m.add_dashed(outline, 0.5 * em, 0.5 * em);
    // The dots in the middles of the gaps: the dash pattern starts its dots 0.72 em along.
    for (auto& piece : dashed(outline, true, 0.06 * em, 0.94 * em, 0.28 * em)) {
        m.add(std::move(piece), false);
    }
}

/// A circle with a cross whose arms stop short of the centre, leaving the cluster's core free.
void add_crossed_circle(MarkerLines& m, Point c, double r, double em) {
    m.add(ellipse(c, r, r, 0.0), true);
    const double inner = std::min(0.3 * em, 0.4 * r);
    for (int k = 0; k < 4; ++k) {
        const double angle = k * std::numbers::pi / 2.0;
        const Point d{std::cos(angle), std::sin(angle)};
        m.add({{c.x + d.x * inner, c.y + d.y * inner}, {c.x + d.x * r, c.y + d.y * r}}, false);
    }
}

void build_chart_marker(Shown& shown, double em, double scale) {
    const SkyObjectKind kind = shown.object->kind;
    if (shown.too_large || kind == SkyObjectKind::star || kind == SkyObjectKind::other) {
        build_marker(shown, em, scale); // a region label, or the ticks of a star
        return;
    }
    MarkerLines m;
    const Point c = shown.centre;
    const double base = 0.55 * em * scale;
    const std::vector<Point> outline = marker_outline(shown, base);
    const Box box = bounds(outline);
    const double radius = std::max(box.width(), box.height()) / 2.0;
    shown.hull = outline;
    switch (kind) {
    case SkyObjectKind::galaxy:
        m.add(outline, true);
        break;
    case SkyObjectKind::galaxy_group:
        add_dash_dot(m, outline, em);
        break;
    case SkyObjectKind::dark_nebula:
        m.add_dashed(outline, 0.45 * em, 0.3 * em);
        break;
    case SkyObjectKind::open_cluster: {
        const auto circle = ellipse(c, radius, radius, 0.0);
        m.add_dashed(circle, 0.3 * em, 0.22 * em);
        shown.hull = circle;
        break;
    }
    case SkyObjectKind::globular_cluster:
        add_crossed_circle(m, c, radius, em);
        shown.hull = ellipse(c, radius, radius, 0.0);
        break;
    case SkyObjectKind::planetary_nebula: {
        const double r = std::max(radius, 0.4 * em * scale);
        m.add_ticked_circle(c, r, r, r + 0.4 * em);
        shown.hull = ellipse(c, r + 0.4 * em, r + 0.4 * em, 0.0, 16);
        break;
    }
    case SkyObjectKind::supernova_remnant: {
        const auto circle = ellipse(c, radius, radius, 0.0, 96);
        m.add_dashed(circle, 0.01 * em, 0.26 * em);
        shown.hull = circle;
        shown.line_factor = 1.8; // dots, not specks
        break;
    }
    default: {
        // The bright nebulae: corners of the box around the extent; with the dashed ring of a
        // cluster inside them for a cluster with nebulosity.
        m.add_corners(box, std::max(0.35 * em, 0.22 * std::min(box.width(), box.height())));
        if (kind == SkyObjectKind::cluster_nebula) {
            m.add_dashed(ellipse(c, box.width() / 2.0, box.height() / 2.0, 0.0), 0.3 * em,
                         0.22 * em);
        }
        shown.hull = {{box.left, box.top},
                      {box.right, box.top},
                      {box.right, box.bottom},
                      {box.left, box.bottom}};
        break;
    }
    }
    shown.marker_lines = std::move(m.lines);
    shown.marker_closed = std::move(m.closed);
}

/// The joint marker of Chart: the symbol of the leading object's kind around the objects.
void build_chart_joint_marker(Shown& shown, const Box& box, double em) {
    MarkerLines m;
    const Point c{(box.left + box.right) / 2.0, (box.top + box.bottom) / 2.0};
    switch (shown.object->kind) {
    case SkyObjectKind::open_cluster: {
        const double r = std::max(box.width(), box.height()) / 2.0;
        const auto circle = ellipse(c, r, r, 0.0);
        m.add_dashed(circle, 0.3 * em, 0.22 * em);
        shown.hull = circle;
        break;
    }
    case SkyObjectKind::dark_nebula: {
        const auto outline = ellipse(c, box.width() / 2.0, box.height() / 2.0, 0.0);
        m.add_dashed(outline, 0.45 * em, 0.3 * em);
        shown.hull = outline;
        break;
    }
    default:
        m.add_corners(box, std::max(0.35 * em, 0.22 * std::min(box.width(), box.height())));
        if (shown.object->kind == SkyObjectKind::cluster_nebula) {
            m.add_dashed(ellipse(c, box.width() / 2.0, box.height() / 2.0, 0.0), 0.3 * em,
                         0.22 * em);
        }
        shown.hull = {{box.left, box.top},
                      {box.right, box.top},
                      {box.right, box.bottom},
                      {box.left, box.bottom}};
        break;
    }
    shown.marker_lines = std::move(m.lines);
    shown.marker_closed = std::move(m.closed);
}

MarkerLines legend_symbol(SkyObjectKind kind, Point c, double em);

/// The symbol of a kind in the legend of Chart, in the box of legend_symbol.
MarkerLines chart_legend_symbol(SkyObjectKind kind, Point c, double em) {
    MarkerLines m;
    switch (kind) {
    case SkyObjectKind::galaxy:
        m.add(ellipse(c, 0.65 * em, 0.3 * em, -30.0 * degree), true);
        break;
    case SkyObjectKind::galaxy_group:
        add_dash_dot(m, ellipse(c, 0.65 * em, 0.32 * em, -30.0 * degree), 0.55 * em);
        break;
    case SkyObjectKind::dark_nebula:
        m.add_dashed(ellipse(c, 0.65 * em, 0.35 * em, 0.0), 0.25 * em, 0.15 * em);
        break;
    case SkyObjectKind::open_cluster:
        m.add_dashed(ellipse(c, 0.4 * em, 0.4 * em, 0.0), 0.18 * em, 0.14 * em);
        break;
    case SkyObjectKind::globular_cluster:
        add_crossed_circle(m, c, 0.4 * em, 0.4 * em);
        break;
    case SkyObjectKind::planetary_nebula:
        m.add_ticked_circle(c, 0.22 * em, 0.22 * em, 0.42 * em);
        break;
    case SkyObjectKind::supernova_remnant:
        m.add_dashed(ellipse(c, 0.4 * em, 0.4 * em, 0.0, 96), 0.01 * em, 0.17 * em);
        break;
    case SkyObjectKind::cluster_nebula:
        m.add_corners({c.x - 0.6 * em, c.y - 0.4 * em, c.x + 0.6 * em, c.y + 0.4 * em}, 0.25 * em);
        m.add_dashed(ellipse(c, 0.36 * em, 0.36 * em, 0.0), 0.14 * em, 0.11 * em);
        break;
    case SkyObjectKind::star:
    case SkyObjectKind::other:
        return legend_symbol(kind, c, em);
    default:
        m.add_corners({c.x - 0.6 * em, c.y - 0.4 * em, c.x + 0.6 * em, c.y + 0.4 * em}, 0.25 * em);
        break;
    }
    return m;
}

/// Whether the point lies inside the polygon (even-odd rule).
bool inside_polygon(const std::vector<Point>& polygon, Point p) {
    bool inside = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const Point a = polygon[i];
        const Point b = polygon[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) {
            inside = !inside;
        }
    }
    return inside;
}

double point_segment_distance(Point p, Point a, Point b);

/// Whether a point lies inside the outline or within the distance of it.
bool within(const std::vector<Point>& outline, Point p, double by) {
    if (inside_polygon(outline, p)) {
        return true;
    }
    for (std::size_t i = 0; i < outline.size(); ++i) {
        if (point_segment_distance(p, outline[i], outline[(i + 1) % outline.size()]) < by) {
            return true;
        }
    }
    return false;
}

/// The marker's lines without their parts inside the outline or within the distance of it,
/// followed in steps of the length; pieces shorter than least are dropped. A line that keeps all
/// its points stays as it was.
void cut_lines(Shown& shown, const std::vector<Point>& area, double by, double least, double step) {
    std::vector<std::vector<Point>> lines;
    std::vector<bool> closed;
    for (std::size_t k = 0; k < shown.marker_lines.size(); ++k) {
        const std::vector<Point>& line = shown.marker_lines[k];
        const bool is_closed = shown.marker_closed[k];
        const std::size_t count = line.size();
        std::vector<Point> dense;
        for (std::size_t i = 0; i + (is_closed ? 0 : 1) < count; ++i) {
            const Point a = line[i];
            const Point b = line[(i + 1) % count];
            const int n =
                std::max(1, static_cast<int>(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / step)));
            for (int t = 0; t < n; ++t) {
                const double f = static_cast<double>(t) / n;
                dense.push_back({a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f});
            }
        }
        if (!is_closed && count > 0) {
            dense.push_back(line.back());
        }
        std::vector<bool> in(dense.size(), false);
        std::size_t first_in = dense.size();
        for (std::size_t i = 0; i < dense.size(); ++i) {
            in[i] = within(area, dense[i], by);
            if (in[i] && first_in == dense.size()) {
                first_in = i;
            }
        }
        if (first_in == dense.size() || count < 2) {
            lines.push_back(line);
            closed.push_back(is_closed);
            continue;
        }
        // A closed line starts at a point that is cut, so that no piece wraps around its start.
        const std::size_t start = is_closed ? first_in : 0;
        const std::size_t n = dense.size();
        std::vector<Point> piece;
        const auto finish = [&] {
            if (piece.size() >= 2 && length(piece, false) >= least) {
                lines.push_back(piece);
                closed.push_back(false);
            }
            piece.clear();
        };
        for (std::size_t s = 0; s < (is_closed ? n + 1 : n); ++s) {
            const std::size_t i = (start + s) % n;
            if (in[i]) {
                finish();
            } else {
                piece.push_back(dense[i]);
            }
        }
        finish();
    }
    shown.marker_lines = std::move(lines);
    shown.marker_closed = std::move(closed);
}

/// The symbol of a kind in the legend, inside a box 1.4 em wide and 0.9 em tall around the
/// centre: the shape of the marker at a fixed size.
MarkerLines legend_symbol(SkyObjectKind kind, Point c, double em) {
    MarkerLines m;
    switch (kind) {
    case SkyObjectKind::galaxy: {
        const auto outline = ellipse(c, 0.65 * em, 0.3 * em, -30.0 * degree);
        for (auto& arc : broken_at_axes(outline, 0.2 * em)) {
            m.add(std::move(arc), false);
        }
        if (m.lines.empty()) {
            m.add(outline, true);
        }
        break;
    }
    case SkyObjectKind::galaxy_group:
        m.add_dashed(ellipse(c, 0.65 * em, 0.3 * em, -30.0 * degree), 0.25 * em, 0.15 * em);
        break;
    case SkyObjectKind::dark_nebula:
        m.add_dashed(ellipse(c, 0.65 * em, 0.35 * em, 0.0), 0.25 * em, 0.15 * em);
        break;
    case SkyObjectKind::open_cluster:
        m.add_dashed(ellipse(c, 0.4 * em, 0.4 * em, 0.0), 0.06 * em, 0.22 * em);
        break;
    case SkyObjectKind::globular_cluster:
        m.add_ticked_circle(c, 0.4 * em, 0.28 * em, 0.4 * em);
        break;
    case SkyObjectKind::planetary_nebula:
        m.add_ticked_circle(c, 0.22 * em, 0.22 * em, 0.42 * em);
        break;
    case SkyObjectKind::cluster_nebula:
    case SkyObjectKind::emission_nebula:
    case SkyObjectKind::nebula:
        m.add_corners({c.x - 0.6 * em, c.y - 0.4 * em, c.x + 0.6 * em, c.y + 0.4 * em}, 0.25 * em);
        if (kind == SkyObjectKind::cluster_nebula) {
            m.add_dashed(ellipse(c, 0.4 * em, 0.4 * em, 0.0), 0.06 * em, 0.2 * em);
        }
        break;
    case SkyObjectKind::reflection_nebula:
        m.add_diamond(c, 0.44 * em, 0.22 * em);
        break;
    case SkyObjectKind::supernova_remnant:
        m.add_broken_ring(c, 0.4 * em, 0.22 * em);
        break;
    case SkyObjectKind::star:
        m.add_ticks(c, 0.2 * em, 0.3 * em);
        break;
    case SkyObjectKind::other:
        m.add_ticks(c, 0.15 * em, 0.25 * em);
        break;
    }
    return m;
}

// --- Geometry of labels and the caption -------------------------------------------------------

double point_box_distance(Point p, const Box& b) {
    const double dx = std::max({b.left - p.x, 0.0, p.x - b.right});
    const double dy = std::max({b.top - p.y, 0.0, p.y - b.bottom});
    return std::hypot(dx, dy);
}

double box_distance(const Box& a, const Box& b) {
    const double dx = std::max({a.left - b.right, 0.0, b.left - a.right});
    const double dy = std::max({a.top - b.bottom, 0.0, b.top - a.bottom});
    return std::hypot(dx, dy);
}

double point_segment_distance(Point p, Point a, Point b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double squared = dx * dx + dy * dy;
    const double t =
        squared > 0.0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / squared, 0.0, 1.0) : 0.0;
    return std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
}

/// Whether the segment meets the box (Liang-Barsky).
bool segment_meets_box(Point a, Point b, const Box& box) {
    double t0 = 0.0;
    double t1 = 1.0;
    const auto clip = [&](double p, double q) {
        if (p == 0.0) {
            return q >= 0.0;
        }
        const double r = q / p;
        if (p < 0.0) {
            if (r > t1) {
                return false;
            }
            t0 = std::max(t0, r);
        } else {
            if (r < t0) {
                return false;
            }
            t1 = std::min(t1, r);
        }
        return true;
    };
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    return clip(-dx, a.x - box.left) && clip(dx, box.right - a.x) && clip(-dy, a.y - box.top) &&
           clip(dy, box.bottom - a.y);
}

/// The distance of a box from a closed outline: 0 where the outline runs through it.
double outline_distance(const Box& box, const std::vector<Point>& outline) {
    if (outline.empty()) {
        return std::numeric_limits<double>::infinity();
    }
    if (outline.size() == 1) {
        return point_box_distance(outline.front(), box);
    }
    double best = std::numeric_limits<double>::infinity();
    const std::array<Point, 4> corners{{{box.left, box.top},
                                        {box.right, box.top},
                                        {box.right, box.bottom},
                                        {box.left, box.bottom}}};
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Point a = outline[i];
        const Point b = outline[(i + 1) % outline.size()];
        if (segment_meets_box(a, b, box)) {
            return 0.0;
        }
        best = std::min({best, point_box_distance(a, box), point_box_distance(b, box)});
        for (const Point& corner : corners) {
            best = std::min(best, point_segment_distance(corner, a, b));
        }
    }
    return best;
}

/// The distance of a box from the lines of a marker as drawn, each open unless closed says so.
double lines_distance(const Box& box, const std::vector<std::vector<Point>>& lines,
                      const std::vector<bool>& closed) {
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < lines.size(); ++k) {
        const std::vector<Point>& line = lines[k];
        if (line.size() == 1 || (k < closed.size() && closed[k])) {
            best = std::min(best, outline_distance(box, line));
            continue;
        }
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            best = std::min(best, outline_distance(box, {line[i], line[i + 1]}));
        }
    }
    return best;
}

/// The part of a polygon inside a box (Sutherland-Hodgman).
std::vector<Point> clipped_polygon(std::vector<Point> polygon, const Box& box) {
    for (int side = 0; side < 4 && !polygon.empty(); ++side) {
        const auto inside = [&](Point p) {
            switch (side) {
            case 0:
                return p.x >= box.left;
            case 1:
                return p.x <= box.right;
            case 2:
                return p.y >= box.top;
            default:
                return p.y <= box.bottom;
            }
        };
        const auto cross = [&](Point a, Point b) {
            if (side < 2) {
                const double x = side == 0 ? box.left : box.right;
                return Point{x, a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x)};
            }
            const double y = side == 2 ? box.top : box.bottom;
            return Point{a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y), y};
        };
        std::vector<Point> out;
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const Point current = polygon[i];
            const Point previous = polygon[(i + polygon.size() - 1) % polygon.size()];
            if (inside(current)) {
                if (!inside(previous)) {
                    out.push_back(cross(previous, current));
                }
                out.push_back(current);
            } else if (inside(previous)) {
                out.push_back(cross(previous, current));
            }
        }
        polygon = std::move(out);
    }
    return polygon;
}

double polygon_area(const std::vector<Point>& polygon) {
    double twice = 0.0;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Point a = polygon[i];
        const Point b = polygon[(i + 1) % polygon.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return std::abs(twice) / 2.0;
}

// --- Labels -------------------------------------------------------------------------------------

struct LabelText {
    TextLine first;
    TextLine second;
    bool two_lines = false;
    double width = 0.0;
    /// From the top of the box to the first baseline, from it to the second, and the box's
    /// height.
    double first_baseline = 0.0;
    double second_offset = 0.0;
    double height = 0.0;
};

/// The room the mark of a label of Chart takes before its first line.
double mark_room(const Shown& shown, double em) { return (2.0 * shown.mark + 0.3) * em; }

LabelText label_text(const Shown& shown, double em) {
    LabelText text;
    text.first = lay_out(shown.line1, shown.face1, shown.size1 * em, shown.tracking1);
    text.width = text.first.width;
    if (shown.mark > 0.0) {
        text.width += mark_room(shown, em);
    }
    text.first_baseline = text.first.cap_height;
    text.height = text.first.cap_height + 0.22 * shown.size1 * em;
    if (!shown.line2.empty()) {
        text.second = lay_out(shown.line2, shown.face2, shown.size2 * em);
        text.two_lines = true;
        text.width = std::max(text.width, text.second.width);
        // The first line's descenders and the second line's ascenders, a little apart.
        text.second_offset = (0.25 * shown.size1 + 0.85 * shown.size2) * em;
        text.height = text.first.cap_height + text.second_offset + 0.25 * shown.size2 * em;
    }
    return text;
}

struct Candidate {
    Box box;
    double cost = 0.0;
    bool leader = false;
    Point leader_from;
    Point leader_to;
};

Point support(const std::vector<Point>& hull, Point direction) {
    Point best = hull.front();
    double best_dot = -std::numeric_limits<double>::infinity();
    for (const Point& p : hull) {
        const double dot = p.x * direction.x + p.y * direction.y;
        if (dot > best_dot) {
            best_dot = dot;
            best = p;
        }
    }
    return best;
}

/// The box of a label of the size whose corner or edge (by the direction's signs) touches the
/// point.
Box box_at(Point at, Point direction, double width, double height) {
    double left = at.x;
    double top = at.y;
    if (direction.x > 0.3) {
        left = at.x;
    } else if (direction.x < -0.3) {
        left = at.x - width;
    } else {
        left = at.x - width / 2.0;
    }
    if (direction.y > 0.3) {
        top = at.y;
    } else if (direction.y < -0.3) {
        top = at.y - height;
    } else {
        top = at.y - height / 2.0;
    }
    return {left, top, left + width, top + height};
}

Point nearest_on_box(const Box& box, Point p) {
    return {std::clamp(p.x, box.left, box.right), std::clamp(p.y, box.top, box.bottom)};
}

// --- The coordinate grid ------------------------------------------------------------------------

/// The largest of the steps that is at most the target; the smallest where none is.
double nice_step(double target, std::span<const double> steps) {
    double chosen = steps.front();
    for (const double step : steps) {
        if (step <= target * (1.0 + 1e-9)) {
            chosen = step;
        }
    }
    return chosen;
}

struct EdgeCrossing {
    int edge = 0; // 0 top, 1 right, 2 bottom, 3 left
    Point at;
};

std::vector<EdgeCrossing> crossings(const std::vector<Point>& line, const Box& frame) {
    std::vector<EdgeCrossing> found;
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const Point a = line[i];
        const Point b = line[i + 1];
        const auto cross_x = [&](double x, int edge) {
            if ((a.x - x) * (b.x - x) < 0.0) {
                const double t = (x - a.x) / (b.x - a.x);
                const double y = a.y + (b.y - a.y) * t;
                if (y >= frame.top && y <= frame.bottom) {
                    found.push_back({edge, {x, y}});
                }
            }
        };
        const auto cross_y = [&](double y, int edge) {
            if ((a.y - y) * (b.y - y) < 0.0) {
                const double t = (y - a.y) / (b.y - a.y);
                const double x = a.x + (b.x - a.x) * t;
                if (x >= frame.left && x <= frame.right) {
                    found.push_back({edge, {x, y}});
                }
            }
        };
        cross_y(frame.top, 0);
        cross_x(frame.right, 1);
        cross_y(frame.bottom, 2);
        cross_x(frame.left, 3);
    }
    return found;
}

/// The pieces of the line of constant coordinate in pixels, split where the projection fails.
std::vector<std::vector<Point>> trace(const WorldCoordinates& solution, bool constant_ra,
                                      double value, double from, double to, int samples,
                                      double jump) {
    std::vector<std::vector<Point>> pieces;
    std::vector<Point> current;
    for (int i = 0; i <= samples; ++i) {
        const double t = from + (to - from) * i / samples;
        const SkyPosition position = constant_ra ? SkyPosition{value, t} : SkyPosition{t, value};
        const auto pixel = solution.sky_to_pixel(position);
        if (!pixel || (!current.empty() && std::hypot(pixel->x - current.back().x,
                                                      pixel->y - current.back().y) > jump)) {
            if (current.size() >= 2) {
                pieces.push_back(std::move(current));
            }
            current.clear();
        }
        if (pixel) {
            current.push_back({pixel->x, pixel->y});
        }
    }
    if (current.size() >= 2) {
        pieces.push_back(std::move(current));
    }
    return pieces;
}

} // namespace

double em_size(std::size_t width, std::size_t height, double text_size) {
    const double shorter = static_cast<double>(std::min(width, height));
    return std::max(11.0, shorter / 60.0) * std::clamp(text_size, 0.25, 4.0);
}

std::size_t label_count(Density density) {
    switch (density) {
    case Density::few:
        return 8;
    case Density::normal:
        return 25;
    case Density::many:
        return 60;
    }
    return 25;
}

double automatic_star_limit(double diagonal) {
    return std::clamp(5.5 - 1.5 * std::log10(std::max(diagonal, 1e-3)), 3.5, 7.0);
}

Colour kind_colour(SkyObjectKind kind) {
    switch (kind) {
    case SkyObjectKind::galaxy:
    case SkyObjectKind::galaxy_group:
        return {0.949, 0.71, 0.267}; // #F2B544
    case SkyObjectKind::open_cluster:
    case SkyObjectKind::globular_cluster:
        return {0.941, 0.894, 0.259}; // #F0E442
    case SkyObjectKind::planetary_nebula:
        return {0.254, 0.822, 0.664}; // #3FD0A8 at L* 75.97
    case SkyObjectKind::cluster_nebula:
    case SkyObjectKind::emission_nebula:
        return {0.486, 0.78, 0.941}; // #7CC7F0
    case SkyObjectKind::reflection_nebula:
        return {0.938, 0.649, 0.815}; // #E39AC4 at L* 76.10
    case SkyObjectKind::nebula:
        return {0.851, 0.851, 0.851}; // #D9D9D9
    case SkyObjectKind::supernova_remnant:
        return {0.804, 0.679, 0.998}; // #C9A7FF at L* 76.12
    case SkyObjectKind::dark_nebula:
        return {0.747, 0.719, 0.861}; // #B9B2D6 at L* 76.18
    case SkyObjectKind::star:
        return {0.93, 0.93, 0.93};
    case SkyObjectKind::other:
        return {0.80, 0.80, 0.80};
    }
    return {0.9, 0.9, 0.9};
}

Colour chart_colour(SkyObjectKind kind) {
    // check_colours.py, CHART: after the palette of Okabe and Ito, lightened for a dark sky.
    switch (kind) {
    case SkyObjectKind::galaxy:
    case SkyObjectKind::galaxy_group:
        return {0.949, 0.71, 0.267}; // #F2B544
    case SkyObjectKind::open_cluster:
        return {0.941, 0.894, 0.259}; // #F0E442
    case SkyObjectKind::globular_cluster:
        return {0.999, 0.649, 0.547}; // #FF7F5C at L* 76.18
    case SkyObjectKind::planetary_nebula:
        return {0.254, 0.822, 0.664}; // #3FD0A8 at L* 75.97
    case SkyObjectKind::cluster_nebula:
    case SkyObjectKind::emission_nebula:
    case SkyObjectKind::reflection_nebula:
    case SkyObjectKind::nebula:
        return {0.598, 0.74, 0.998}; // #8FB8FF at L* 76.19
    case SkyObjectKind::supernova_remnant:
        return {0.938, 0.649, 0.815}; // #E39AC4 at L* 76.10
    case SkyObjectKind::dark_nebula:
        return {0.867, 0.867, 0.867}; // #DDDDDD
    case SkyObjectKind::star:
        return {0.93, 0.93, 0.93};
    case SkyObjectKind::other:
        return {0.80, 0.80, 0.80};
    }
    return {0.9, 0.9, 0.9};
}

double figure_gap(double em, double marker_scale, double magnitude, double marker) {
    if (marker > 0.0) {
        return marker + 0.15 * em;
    }
    // The inner radius of a star's marker (build_marker): the line ends where its ticks would.
    const double v = std::isfinite(magnitude) ? magnitude : 4.0;
    const double brightness = std::clamp(6.0 - v, 0.0, 7.0);
    return (0.35 + 0.07 * brightness) * em * marker_scale;
}

SkyObjectKind chart_kind(SkyObjectKind kind) {
    return kind == SkyObjectKind::reflection_nebula || kind == SkyObjectKind::nebula
               ? SkyObjectKind::emission_nebula
               : kind;
}

double poster_em_size(std::size_t width, std::size_t height, double text_size) {
    const double longer = static_cast<double>(std::max(width, height));
    return std::max(11.0, longer / 86.0) * std::clamp(text_size, 0.25, 4.0);
}

std::size_t poster_capacity(Density density) {
    switch (density) {
    case Density::few:
        return 8;
    case Density::normal:
        return 16;
    case Density::many:
        return 24;
    }
    return 16;
}

std::string common_name_text(std::string_view name) {
    std::string_view text = trimmed_text(name);
    bool capitalise = false;
    if (text.size() > 4 && std::tolower(static_cast<unsigned char>(text[0])) == 't' &&
        std::tolower(static_cast<unsigned char>(text[1])) == 'h' &&
        std::tolower(static_cast<unsigned char>(text[2])) == 'e' && text[3] == ' ') {
        text = trimmed_text(text.substr(4));
        capitalise = true;
    }
    // The Bayer abbreviations of the Bright Star Catalogue.
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 25> letters{{
        {"alf", "α"}, {"bet", "β"}, {"gam", "γ"}, {"del", "δ"}, {"eps", "ε"},
        {"zet", "ζ"}, {"eta", "η"}, {"tet", "θ"}, {"iot", "ι"}, {"kap", "κ"},
        {"lam", "λ"}, {"mu", "μ"},  {"nu", "ν"},  {"ksi", "ξ"}, {"xi", "ξ"},
        {"omi", "ο"}, {"pi", "π"},  {"rho", "ρ"}, {"sig", "σ"}, {"tau", "τ"},
        {"ups", "υ"}, {"phi", "φ"}, {"chi", "χ"}, {"psi", "ψ"}, {"ome", "ω"},
    }};
    const std::size_t space = text.find(' ');
    if (space != std::string_view::npos) {
        const std::string_view first = text.substr(0, space);
        for (const auto& [abbreviation, letter] : letters) {
            if (first == abbreviation) {
                return std::string(letter) + std::string(text.substr(space));
            }
        }
    }
    std::string result(text);
    if (capitalise && !result.empty() && result[0] >= 'a' && result[0] <= 'z') {
        result[0] = static_cast<char>(result[0] - 'a' + 'A');
    }
    return result;
}

namespace {

// --- Poster ----------------------------------------------------------------------------------
// The picture stays nearly clean: small corner brackets (rings for stars and small objects) mark
// the objects, and their names stand in dark margins around the picture as callouts, boundary
// labelling after M. A. Bekos, M. Kaufmann, A. Symvonis and A. Wolff, "Boundary labeling:
// Models and efficient algorithms for rectangular maps", Computational Geometry 36 (2007)
// 215-236. Each leader runs straight from its marker to the frame, where it bends into the
// margin and runs along it to its callout, which stands at the height where the leader meets
// the frame: the leaders of one margin are thus the straight leaders of that work (type s, to
// ports on one side of the rectangle), plus pieces in the margin that no other leader reaches.
// Its observation that a set of straight leaders of least total length never crosses (two that
// crossed could swap their ports and both get shorter, by the triangle inequality) is used as
// it stands: the callouts of a margin are stacked as near the heights of their objects as they
// fit (an isotonic regression of the heights, as the pool-adjacent-violators algorithm computes
// it), and the objects are matched to the places by the least total length (the Hungarian
// method), which orders them without a crossing; places and matching are recomputed until they
// agree, and a crossing that remains is undone by exchanging the two, as in the proof. The
// objects nearer the left edge go left and the others right, split at one x, so that the
// leaders of the two margins keep apart; where a margin is full, the split moves. A leader keeps
// clear of the other objects' markers (poster_leader_clearance): where one passes a marker, its
// callout moves above or below the marker's shadow on the frame within the room of the stack
// (clear_markers), else the object tries the other margin, else the less important of the two
// is left out and named.

/// The mount of Poster, #121316, and the grey of its small capitals.
constexpr Colour mount_colour{0.071, 0.075, 0.086};
constexpr Colour capitals_colour{0.70, 0.69, 0.66};
constexpr Colour poster_grey{0.62, 0.61, 0.58};

/// Rows and columns of one plain colour at the picture's edges (left, top, right, bottom), such
/// as the room that Crop adds in its mode Margins; none where the picture is plain throughout.
std::array<std::size_t, 4> plain_edges(const Image& image) {
    const std::size_t w = image.width();
    const std::size_t h = image.height();
    const std::size_t channels = image.channels();
    std::vector<float> corner(channels);
    for (std::size_t c = 0; c < channels; ++c) {
        corner[c] = image.plane(c)[0];
    }
    const auto same = [&](std::size_t x, std::size_t y) {
        for (std::size_t c = 0; c < channels; ++c) {
            const float v = image.plane(c)[y * w + x];
            if (!(v == corner[c] || (std::isnan(v) && std::isnan(corner[c])))) {
                return false;
            }
        }
        return true;
    };
    const auto row_plain = [&](std::size_t y) {
        for (std::size_t x = 0; x < w; ++x) {
            if (!same(x, y)) {
                return false;
            }
        }
        return true;
    };
    const auto column_plain = [&](std::size_t x) {
        for (std::size_t y = 0; y < h; ++y) {
            if (!same(x, y)) {
                return false;
            }
        }
        return true;
    };
    std::array<std::size_t, 4> edges{};
    const std::size_t most_x = w * 2 / 5;
    const std::size_t most_y = h * 2 / 5;
    while (edges[1] < most_y && row_plain(edges[1])) {
        ++edges[1];
    }
    while (edges[3] < most_y && row_plain(h - 1 - edges[3])) {
        ++edges[3];
    }
    while (edges[0] < most_x && column_plain(edges[0])) {
        ++edges[0];
    }
    while (edges[2] < most_x && column_plain(w - 1 - edges[2])) {
        ++edges[2];
    }
    if (edges[0] >= most_x || edges[1] >= most_y || edges[2] >= most_x || edges[3] >= most_y) {
        return {};
    }
    return edges;
}

/// The least-cost assignment of rows to columns of a square cost matrix (the Hungarian method
/// with potentials, O(n^3)): the column of each row.
std::vector<std::size_t> least_cost_assignment(const std::vector<std::vector<double>>& cost) {
    const std::size_t n = cost.size();
    constexpr double infinity = std::numeric_limits<double>::infinity();
    std::vector<double> u(n + 1, 0.0);
    std::vector<double> v(n + 1, 0.0);
    std::vector<std::size_t> p(n + 1, 0);
    std::vector<std::size_t> way(n + 1, 0);
    for (std::size_t i = 1; i <= n; ++i) {
        p[0] = i;
        std::size_t j0 = 0;
        std::vector<double> least(n + 1, infinity);
        std::vector<bool> used(n + 1, false);
        do {
            used[j0] = true;
            const std::size_t i0 = p[j0];
            double delta = infinity;
            std::size_t j1 = 0;
            for (std::size_t j = 1; j <= n; ++j) {
                if (used[j]) {
                    continue;
                }
                const double current = cost[i0 - 1][j - 1] - u[i0] - v[j];
                if (current < least[j]) {
                    least[j] = current;
                    way[j] = j0;
                }
                if (least[j] < delta) {
                    delta = least[j];
                    j1 = j;
                }
            }
            for (std::size_t j = 0; j <= n; ++j) {
                if (used[j]) {
                    u[p[j]] += delta;
                    v[j] -= delta;
                } else {
                    least[j] -= delta;
                }
            }
            j0 = j1;
        } while (p[j0] != 0);
        do {
            const std::size_t j1 = way[j0];
            p[j0] = p[j1];
            j0 = j1;
        } while (j0 != 0);
    }
    std::vector<std::size_t> column(n, 0);
    for (std::size_t j = 1; j <= n; ++j) {
        if (p[j] != 0) {
            column[p[j] - 1] = j - 1;
        }
    }
    return column;
}

/// The tops of boxes of the heights, in this order from top to bottom with the gap between
/// them, as near the wished tops as they fit (least squares) within top and bottom: an
/// isotonic regression of the wished tops less the room of the boxes before (pool adjacent
/// violators), clamped to the bounds. Empty where they do not fit.
std::vector<double> stacked_tops(const std::vector<double>& wished,
                                 const std::vector<double>& heights, double gap, double top,
                                 double bottom) {
    const std::size_t n = wished.size();
    std::vector<double> before(n, 0.0);
    for (std::size_t i = 1; i < n; ++i) {
        before[i] = before[i - 1] + heights[i - 1] + gap;
    }
    if (n == 0) {
        return {};
    }
    const double lowest = top;
    const double highest = bottom - heights[n - 1] - before[n - 1];
    if (highest < lowest - 1e-6) {
        return {};
    }
    // Pools of (mean, count).
    std::vector<std::pair<double, std::size_t>> pools;
    for (std::size_t i = 0; i < n; ++i) {
        pools.emplace_back(wished[i] - before[i], 1);
        while (pools.size() >= 2 && pools[pools.size() - 2].first > pools.back().first) {
            const auto [mean, count] = pools.back();
            pools.pop_back();
            auto& previous = pools.back();
            const std::size_t total = previous.second + count;
            previous.first = (previous.first * static_cast<double>(previous.second) +
                              mean * static_cast<double>(count)) /
                             static_cast<double>(total);
            previous.second = total;
        }
    }
    std::vector<double> tops;
    for (const auto& [mean, count] : pools) {
        for (std::size_t k = 0; k < count; ++k) {
            tops.push_back(std::clamp(mean, lowest, std::max(lowest, highest)) +
                           before[tops.size()]);
        }
    }
    return tops;
}

/// As stacked_tops, with bounds of each top besides (lowest[i] <= top i <= highest[i]): the
/// pool-adjacent-violators algorithm holds for any convex cost of each box, here the squared
/// distance within its bounds, a pool standing at its mean clamped to the bounds of all its
/// members. Empty where they do not fit.
std::vector<double> stacked_tops_within(const std::vector<double>& wished,
                                        const std::vector<double>& heights,
                                        const std::vector<double>& lowest,
                                        const std::vector<double>& highest, double gap, double top,
                                        double bottom) {
    const std::size_t n = wished.size();
    if (n == 0) {
        return {};
    }
    std::vector<double> before(n, 0.0);
    for (std::size_t i = 1; i < n; ++i) {
        before[i] = before[i - 1] + heights[i - 1] + gap;
    }
    // The bounds of each top less the room before it, so that the values only rise.
    std::vector<double> low(n);
    std::vector<double> high(n);
    const double last = bottom - heights[n - 1] - before[n - 1];
    double running = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < n; ++i) {
        low[i] = std::max(top, lowest[i] - before[i]);
        high[i] = std::min(last, highest[i] - before[i]);
        running = std::max(running, low[i]);
        if (running > high[i] + 1e-6) {
            return {};
        }
    }
    struct Pool {
        double sum = 0.0;
        std::size_t count = 0;
        double low = 0.0;
        double high = 0.0;
        [[nodiscard]] double value() const {
            return std::clamp(sum / static_cast<double>(count), low, std::max(low, high));
        }
    };
    std::vector<Pool> pools;
    for (std::size_t i = 0; i < n; ++i) {
        pools.push_back({wished[i] - before[i], 1, low[i], high[i]});
        while (pools.size() >= 2 && pools[pools.size() - 2].value() > pools.back().value()) {
            const Pool merged = pools.back();
            pools.pop_back();
            Pool& previous = pools.back();
            previous.sum += merged.sum;
            previous.count += merged.count;
            previous.low = std::max(previous.low, merged.low);
            previous.high = std::min(previous.high, merged.high);
        }
    }
    std::vector<double> tops;
    for (const Pool& pool : pools) {
        for (std::size_t k = 0; k < pool.count; ++k) {
            tops.push_back(pool.value() + before[tops.size()]);
        }
    }
    return tops;
}

/// A marker of Poster as the leaders keep clear of it: the box of its corner brackets, or its
/// ring (the circle about centre of the radius; box then bounds it).
struct MarkerShape {
    bool ring = false;
    Point centre;
    double radius = 0.0;
    Box box;
};

MarkerShape marker_shape(const Shown& shown) {
    MarkerShape shape;
    if (shown.hull.size() == 4) {
        shape.box = bounds(shown.hull);
        shape.centre = {(shape.box.left + shape.box.right) / 2.0,
                        (shape.box.top + shape.box.bottom) / 2.0};
        return shape;
    }
    shape.ring = true;
    shape.centre = shown.centre;
    for (const Point& p : shown.hull) {
        shape.radius =
            std::max(shape.radius, std::hypot(p.x - shape.centre.x, p.y - shape.centre.y));
    }
    shape.box =
        Box{shape.centre.x, shape.centre.y, shape.centre.x, shape.centre.y}.grown(shape.radius);
    return shape;
}

/// Whether a line from a to b passes the marker closer than the clearance: through the box of
/// its brackets grown by the clearance on every side, or nearer its ring's centre than its
/// radius and the clearance.
bool leader_meets(Point a, Point b, const MarkerShape& marker, double clearance) {
    if (marker.ring) {
        return point_segment_distance(marker.centre, a, b) < marker.radius + clearance;
    }
    return segment_meets_box(a, b, marker.box.grown(clearance));
}

/// Whether two markers touch or lie within the clearance of each other (a small galaxy in a
/// large one, a star in its nebula): the leader of the one then starts within the other's room,
/// and leaves it.
bool markers_touch(const MarkerShape& a, const MarkerShape& b, double clearance) {
    if (a.ring && b.ring) {
        return std::hypot(a.centre.x - b.centre.x, a.centre.y - b.centre.y) <
               a.radius + b.radius + clearance;
    }
    if (a.ring || b.ring) {
        const MarkerShape& ring = a.ring ? a : b;
        const MarkerShape& box = a.ring ? b : a;
        return point_box_distance(ring.centre, box.box.grown(clearance)) < ring.radius;
    }
    const Box grown = b.box.grown(clearance);
    return a.box.left < grown.right && grown.left < a.box.right && a.box.top < grown.bottom &&
           grown.top < a.box.bottom;
}

/// The room a leader keeps from the marker as a convex polygon that holds it: the grown box, or
/// a polygon of 16 sides about the grown ring.
std::vector<Point> clearance_polygon(const MarkerShape& marker, double clearance) {
    if (!marker.ring) {
        const Box box = marker.box.grown(clearance);
        return {{box.left, box.top},
                {box.right, box.top},
                {box.right, box.bottom},
                {box.left, box.bottom}};
    }
    constexpr int sides = 16;
    const double r = (marker.radius + clearance) / std::cos(std::numbers::pi / sides);
    return ellipse(marker.centre, r, r, 0.0, sides);
}

/// The heights on the frame's edge (the line x = edge) at which a straight line from c to there
/// meets the convex polygon, which does not hold c: the polygon's part between c and the edge
/// projected from c onto the edge. Nothing where no such line meets it.
std::optional<std::pair<double, double>> shadow_on_edge(Point c, double edge,
                                                        const std::vector<Point>& polygon) {
    const double huge = std::numeric_limits<double>::max() / 4.0;
    const std::vector<Point> part =
        clipped_polygon(polygon, {std::min(c.x, edge), -huge, std::max(c.x, edge), huge});
    if (part.empty()) {
        return std::nullopt;
    }
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    for (const Point& p : part) {
        double y = 0.0;
        if (std::abs(p.x - c.x) < 1e-9) {
            y = p.y < c.y ? -huge : huge;
        } else {
            y = c.y + (p.y - c.y) * (edge - c.x) / (p.x - c.x);
        }
        low = std::min(low, y);
        high = std::max(high, y);
    }
    return std::pair{low, high};
}

/// Where a leader of Poster leaves its marker on the way to its port on the frame: the
/// direction, the length from the centre, where the ray leaves the outline (and its edge), and
/// the start of the drawn line (at that edge for brackets, 0.25 em beyond it for a ring).
struct LeaderStart {
    Point direction;
    double length = 0.0;
    double exit = 0.0;
    std::size_t exit_edge = 0;
    Point from;
};

LeaderStart leader_start(const Shown& s, Point port, int side, double em) {
    LeaderStart start;
    const Point c = s.centre;
    start.length = std::hypot(port.x - c.x, port.y - c.y);
    const double length = start.length;
    const Point d = length > 0.0 ? Point{(port.x - c.x) / length, (port.y - c.y) / length}
                                 : Point{side == 0 ? -1.0 : 1.0, 0.0};
    start.direction = d;
    // Where the ray from the centre leaves the marker's outline (convex).
    for (std::size_t k = 0; k < s.hull.size(); ++k) {
        const Point a = s.hull[k];
        const Point b = s.hull[(k + 1) % s.hull.size()];
        const Point e{b.x - a.x, b.y - a.y};
        const double denominator = d.x * e.y - d.y * e.x;
        if (std::abs(denominator) < 1e-12) {
            continue;
        }
        const double t = ((a.x - c.x) * e.y - (a.y - c.y) * e.x) / denominator;
        const double u = ((a.x - c.x) * d.y - (a.y - c.y) * d.x) / denominator;
        if (t > 0.0 && u >= -1e-9 && u <= 1.0 + 1e-9 && t > start.exit) {
            start.exit = t;
            start.exit_edge = k;
        }
    }
    const bool brackets = s.hull.size() == 4;
    const double reach = std::min(length, brackets ? start.exit : start.exit + 0.25 * em);
    start.from = {c.x + d.x * reach, c.y + d.y * reach};
    return start;
}

/// Of two sets of objects whose leaders pass other markers, each sorted by importance, whether the
/// first is the clearer: its most important such object is less important than the other's, or
/// it has fewer.
bool clearer(const std::vector<std::size_t>& a, const std::vector<std::size_t>& b) {
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        if (a[i] != b[i]) {
            return a[i] > b[i];
        }
    }
    return a.size() < b.size();
}

/// Whether two segments cross (touching at an end point counts).
bool segments_cross(Point a, Point b, Point c, Point d) {
    const auto side = [](Point p, Point q, Point r) {
        return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
    };
    const double d1 = side(c, d, a);
    const double d2 = side(c, d, b);
    const double d3 = side(a, b, c);
    const double d4 = side(a, b, d);
    if (((d1 > 0.0 && d2 < 0.0) || (d1 < 0.0 && d2 > 0.0)) &&
        ((d3 > 0.0 && d4 < 0.0) || (d3 < 0.0 && d4 > 0.0))) {
        return true;
    }
    const auto on = [](Point p, Point q, Point r) {
        return std::min(p.x, q.x) <= r.x && r.x <= std::max(p.x, q.x) &&
               std::min(p.y, q.y) <= r.y && r.y <= std::max(p.y, q.y);
    };
    return (d1 == 0.0 && on(c, d, a)) || (d2 == 0.0 && on(c, d, b)) || (d3 == 0.0 && on(a, b, c)) ||
           (d4 == 0.0 && on(a, b, d));
}

/// The kind of an object in words for a callout, and for several of one kind.
std::string kind_words(SkyObjectKind kind, std::size_t count) {
    if (count <= 1) {
        return std::string(sky_object_kind_label(kind));
    }
    switch (kind) {
    case SkyObjectKind::galaxy:
        return count == 2 ? "Galaxy pair" : "Galaxies";
    case SkyObjectKind::galaxy_group:
        return "Groups of galaxies";
    case SkyObjectKind::open_cluster:
        return "Open clusters";
    case SkyObjectKind::globular_cluster:
        return "Globular clusters";
    case SkyObjectKind::cluster_nebula:
        return "Clusters with nebulae";
    case SkyObjectKind::planetary_nebula:
        return "Planetary nebulae";
    case SkyObjectKind::emission_nebula:
        return "Emission nebulae";
    case SkyObjectKind::reflection_nebula:
        return "Reflection nebulae";
    case SkyObjectKind::dark_nebula:
        return "Dark nebulae";
    case SkyObjectKind::supernova_remnant:
        return "Supernova remnants";
    case SkyObjectKind::star:
        return "Stars";
    case SkyObjectKind::nebula:
    case SkyObjectKind::other:
        break;
    }
    return "Nebulae";
}

/// An angular size in the unit that suits it: "8.4′", "25′", "1.5°".
std::string size_words(double arcmin) {
    if (arcmin >= 60.0) {
        return fixed_text(arcmin / 60.0, 1) + "°";
    }
    return fixed_text(arcmin, arcmin >= 10.0 ? 0 : 1) + "′";
}

/// The size of an object for its callout: "8.4′ × 3.0′", "5.0′"; empty without one.
std::string object_size_words(const SkyObject& object) {
    if (!std::isfinite(object.major) || object.major <= 0.0) {
        return {};
    }
    if (std::isfinite(object.minor) && object.minor > 0.0 &&
        std::abs(object.minor - object.major) > 0.05 * object.major) {
        return size_words(object.major) + " × " + size_words(object.minor);
    }
    return size_words(object.major);
}

/// The designations of joined objects for one callout: "NGC 7240 and 7241", "NGC 1977, 1975 and
/// 1973", and "+n" after the fourth (or after most); a prefix they share is written once.
std::string joined_words(const std::string& lead, const std::vector<std::string>& others,
                         std::size_t most = 4) {
    const std::size_t space = lead.rfind(' ');
    const std::string prefix =
        space == std::string::npos ? std::string() : lead.substr(0, space + 1);
    std::vector<std::string> parts{lead};
    for (const std::string& other : others) {
        parts.push_back(!prefix.empty() && other.size() > prefix.size() &&
                                other.rfind(prefix, 0) == 0
                            ? other.substr(prefix.size())
                            : other);
    }
    if (parts.size() > most) {
        const std::size_t more = parts.size() - most;
        parts.resize(most);
        std::string text = parts[0];
        for (std::size_t k = 1; k < parts.size(); ++k) {
            text += ", " + parts[k];
        }
        return text + " +" + std::to_string(more);
    }
    std::string text = parts[0];
    for (std::size_t k = 1; k < parts.size(); ++k) {
        text += (k + 1 == parts.size() ? " and " : ", ") + parts[k];
    }
    return text;
}

/// A callout's text laid out: the first line (the common name in the serif italic, else the
/// designation), then the small capitals of the interface face, wrapped at its dots.
struct CalloutText {
    TextLine first;
    std::vector<TextLine> capitals;
    double width = 0.0;
    double height = 0.0;
    /// From the top of the box to the first baseline, and to the height where the leader meets
    /// the callout (the middle of the first line's small letters).
    double first_baseline = 0.0;
    double port = 0.0;
};

/// The sizes of a callout in em: the first line, the small capitals, their tracking and the
/// distances of the lines.
constexpr double callout_first = 1.0;
constexpr double callout_capitals = 0.8;
constexpr double callout_tracking = 0.08;
constexpr double callout_capitals_gap = 1.12;
constexpr double callout_capitals_step = 0.98;

CalloutText callout_text(const std::string& first, Face face, const std::vector<std::string>& parts,
                         double em, double width) {
    CalloutText text;
    text.first = lay_out(first, face, callout_first * em);
    text.width = text.first.width;
    text.first_baseline = text.first.cap_height;
    text.port = text.first_baseline - 0.3 * em;
    std::string current;
    const double size = callout_capitals * em;
    const auto flush = [&] {
        if (!current.empty()) {
            text.capitals.push_back(lay_out(current, Face::regular, size, callout_tracking));
            text.width = std::max(text.width, text.capitals.back().width);
            current.clear();
        }
    };
    for (const std::string& part : parts) {
        if (part.empty()) {
            continue;
        }
        const std::string attempt = current.empty() ? part : current + " · " + part;
        if (!current.empty() &&
            text_width(attempt, Face::regular, size, callout_tracking) > width) {
            flush();
            current = part;
        } else {
            current = attempt;
        }
    }
    flush();
    text.height = text.first.cap_height + 0.25 * em;
    if (!text.capitals.empty()) {
        text.height = text.first.cap_height + callout_capitals_gap * em +
                      static_cast<double>(text.capitals.size() - 1) * callout_capitals_step * em +
                      0.25 * em;
    }
    return text;
}

/// One object of Poster with its marker and callout.
struct PosterItem {
    Shown shown;
    CalloutText text;
    int side = 0;
    double top = 0.0;
    Point port;
    /// The margin it is sent to against the split (0 left, 1 right), -1 for the split's.
    int sent = -1;
};

/// A box kept inside the frame, a line's width from its edges.
Box inside_frame(const Box& box, const Box& frame, double margin) {
    return {std::max(box.left, frame.left + margin), std::max(box.top, frame.top + margin),
            std::min(box.right, frame.right - margin), std::min(box.bottom, frame.bottom - margin)};
}

/// A small ring, or corner brackets around the object's extent, kept inside the frame.
void build_poster_marker(Shown& shown, double em, double scale, const Box& frame) {
    MarkerLines m;
    const Point c = shown.centre;
    if (shown.object->kind == SkyObjectKind::star || shown.object->kind == SkyObjectKind::other) {
        const double brightness = std::clamp(6.0 - magnitude_or(*shown.object, 6.0), 0.0, 7.0);
        const double r = (0.42 + 0.05 * brightness) * em * scale;
        m.add(ellipse(c, r, r, 0.0, 48), true);
        shown.hull = ellipse(c, r, r, 0.0, 16);
    } else {
        const std::vector<Point> outline = marker_outline(shown, 0.5 * em * scale);
        const Box box = inside_frame(bounds(outline), frame, 0.15 * em);
        if (std::max(box.width(), box.height()) < 1.6 * em) {
            const double r = std::max(box.width(), box.height()) / 2.0;
            m.add(ellipse(c, r, r, 0.0, 48), true);
            shown.hull = ellipse(c, r, r, 0.0, 16);
        } else {
            m.add_corners(
                box, std::clamp(0.2 * std::min(box.width(), box.height()), 0.4 * em, 1.2 * em));
            shown.hull = {{box.left, box.top},
                          {box.right, box.top},
                          {box.right, box.bottom},
                          {box.left, box.bottom}};
        }
    }
    shown.marker_lines = std::move(m.lines);
    shown.marker_closed = std::move(m.closed);
}

/// The family of markers that join in Poster: the quiet style's, and the galaxies as well,
/// whose brackets would otherwise close into one box.
int poster_family(SkyObjectKind kind) {
    if (kind == SkyObjectKind::galaxy || kind == SkyObjectKind::galaxy_group) {
        return 4;
    }
    return joining_family(kind);
}

/// The caption of Poster below the picture: a title, the data in columns under small headers,
/// the credit line; the compass and the scale bar at its right.
struct PosterCaption {
    std::vector<std::pair<std::string, std::vector<std::string>>> columns;
    std::vector<std::string> credit;
    /// Columns per row, as they fit.
    std::vector<std::size_t> rows;
    double height = 0.0;
};

} // namespace

namespace {

// --- The figure lines of the constellations -----------------------------------------------------

/// A piece of a figure line in pixels: the great-circle arc between two stars, or the part of it
/// near the picture, with the stars it starts or ends on and their V magnitudes (NaN where the
/// field's objects do not hold the star).
struct FigureRun {
    std::vector<Point> points;
    bool from_star = false;
    bool to_star = false;
    double from_magnitude = std::numeric_limits<double>::quiet_NaN();
    double to_magnitude = std::numeric_limits<double>::quiet_NaN();
};

/// A marker drawn at a place: its centre and the radius of its outer edge, in pixels.
struct DrawnMarker {
    Point centre;
    double radius = 0.0;
};

/// The V magnitude of the brightest star among the objects within half an arcminute of the
/// place, else NaN.
double star_magnitude(std::span<const SkyObject> objects, const SkyPosition& place) {
    double found = std::numeric_limits<double>::quiet_NaN();
    for (const SkyObject& object : objects) {
        if (object.kind == SkyObjectKind::star && std::isfinite(object.magnitude) &&
            angular_distance(object.position, place) <= 0.5 / 60.0 &&
            !(object.magnitude >= found)) {
            found = object.magnitude;
        }
    }
    return found;
}

/// The figure lines as pieces in pixels: each arc between two stars followed in steps of about
/// twelve pixels where it passes near the field, broken where a point falls behind the camera or
/// far outside the picture, or where two points lie a quarter of the picture apart (the
/// projection's horizon between them); pieces that do not reach the picture are left out.
std::vector<FigureRun> figure_runs(const WorldCoordinates& solution,
                                   std::span<const SkyObject> objects,
                                   const std::vector<ConstellationFigure>& figures,
                                   std::size_t width, std::size_t height) {
    std::vector<FigureRun> runs;
    const double scale = solution.pixel_scale();
    if (figures.empty() || !(scale > 0.0)) {
        return runs;
    }
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    const double step = std::clamp(scale * 12.0 / 3600.0, 0.002, 0.5);
    const SkyPosition centre = solution.field_centre(width, height);
    const double reach = solution.field_radius(width, height) * 1.5 + 0.1;
    const auto near_picture = [&](Point p) {
        return p.x > -0.5 * w && p.x < 1.5 * w && p.y > -0.5 * h && p.y < 1.5 * h;
    };
    for (const ConstellationFigure& figure : figures) {
        for (const auto& line : figure.lines) {
            for (std::size_t i = 0; i + 1 < line.size(); ++i) {
                const SkyPosition& a = line[i];
                const SkyPosition& b = line[i + 1];
                if (arc_distance(centre, a, b) > reach) {
                    continue;
                }
                const std::vector<SkyPosition> points = great_circle_points(a, b, step);
                FigureRun run;
                const auto flush = [&](bool at_end) {
                    run.to_star = at_end;
                    if (run.points.size() >= 2) {
                        const Box box = bounds(run.points);
                        if (box.right >= 0.0 && box.left <= w && box.bottom >= 0.0 &&
                            box.top <= h) {
                            run.from_magnitude =
                                run.from_star ? star_magnitude(objects, a) : run.from_magnitude;
                            run.to_magnitude =
                                run.to_star ? star_magnitude(objects, b) : run.to_magnitude;
                            runs.push_back(run);
                        }
                    }
                    run = FigureRun{};
                };
                for (std::size_t k = 0; k < points.size(); ++k) {
                    const auto pixel = solution.sky_to_pixel(points[k]);
                    if (!pixel || !near_picture({pixel->x, pixel->y})) {
                        flush(false);
                        continue;
                    }
                    const Point q{pixel->x, pixel->y};
                    if (!run.points.empty() && std::hypot(q.x - run.points.back().x,
                                                          q.y - run.points.back().y) > 0.25 * w) {
                        flush(false);
                    }
                    if (run.points.empty()) {
                        run.from_star = k == 0;
                    }
                    run.points.push_back(q);
                }
                flush(true);
            }
        }
    }
    return runs;
}

/// The points from the first one at least by away from the centre on, the line cut where it
/// leaves the circle; empty where the whole line lies within it.
std::vector<Point> cut_from_start(const std::vector<Point>& points, Point centre, double by) {
    const auto distance = [&](Point p) { return std::hypot(p.x - centre.x, p.y - centre.y); };
    std::size_t i = 0;
    while (i < points.size() && distance(points[i]) < by) {
        ++i;
    }
    if (i == 0 || i == points.size()) {
        return i == 0 ? points : std::vector<Point>{};
    }
    // Where the segment from points[i - 1] (inside) to points[i] (outside) meets the circle.
    const Point a = points[i - 1];
    const Point b = points[i];
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double fx = a.x - centre.x;
    const double fy = a.y - centre.y;
    const double qa = dx * dx + dy * dy;
    const double qb = 2.0 * (fx * dx + fy * dy);
    const double qc = fx * fx + fy * fy - by * by;
    const double root = std::sqrt(std::max(0.0, qb * qb - 4.0 * qa * qc));
    const double t = qa > 0.0 ? std::clamp((-qb + root) / (2.0 * qa), 0.0, 1.0) : 1.0;
    std::vector<Point> cut{{a.x + t * dx, a.y + t * dy}};
    cut.insert(cut.end(), points.begin() + static_cast<std::ptrdiff_t>(i), points.end());
    return cut;
}

/// The pieces of the line inside the box (Liang and Barsky's clipping of each segment).
std::vector<std::vector<Point>> clipped(const std::vector<Point>& points, const Box& box) {
    std::vector<std::vector<Point>> pieces;
    std::vector<Point> current;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const Point a = points[i];
        const Point b = points[i + 1];
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        double t0 = 0.0;
        double t1 = 1.0;
        bool visible = true;
        const std::array<std::pair<double, double>, 4> edges{{{-dx, a.x - box.left},
                                                              {dx, box.right - a.x},
                                                              {-dy, a.y - box.top},
                                                              {dy, box.bottom - a.y}}};
        for (const auto& [p, q] : edges) {
            if (p == 0.0) {
                visible = visible && q >= 0.0;
            } else if (p < 0.0) {
                t0 = std::max(t0, q / p);
            } else {
                t1 = std::min(t1, q / p);
            }
        }
        if (!visible || t0 > t1) {
            if (current.size() >= 2) {
                pieces.push_back(std::move(current));
            }
            current.clear();
            continue;
        }
        const Point from{a.x + t0 * dx, a.y + t0 * dy};
        const Point to{a.x + t1 * dx, a.y + t1 * dy};
        if (current.empty() || t0 > 0.0) {
            if (current.size() >= 2) {
                pieces.push_back(std::move(current));
            }
            current = {from};
        }
        current.push_back(to);
        if (t1 < 1.0) {
            pieces.push_back(std::move(current));
            current.clear();
        }
    }
    if (current.size() >= 2) {
        pieces.push_back(std::move(current));
    }
    return pieces;
}

/// The figure lines as drawn: each piece shortened at the stars it ends on (figure_gap, with the
/// marker drawn there, if any: one whose centre lies within 0.3 em of the star and whose radius is
/// at most 3 em), then clipped at the frame.
std::vector<std::vector<Point>> finished_figure_lines(const std::vector<FigureRun>& runs,
                                                      const std::vector<DrawnMarker>& markers,
                                                      double em, double marker_scale,
                                                      const Box& frame) {
    const auto marker_at = [&](Point star) {
        double radius = 0.0;
        for (const DrawnMarker& marker : markers) {
            if (marker.radius <= 3.0 * em &&
                std::hypot(marker.centre.x - star.x, marker.centre.y - star.y) <= 0.3 * em) {
                radius = std::max(radius, marker.radius);
            }
        }
        return radius;
    };
    std::vector<std::vector<Point>> lines;
    for (const FigureRun& run : runs) {
        std::vector<Point> points = run.points;
        if (run.from_star) {
            const Point star = points.front();
            points = cut_from_start(
                points, star, figure_gap(em, marker_scale, run.from_magnitude, marker_at(star)));
        }
        if (run.to_star && !points.empty()) {
            const Point star = points.back();
            std::reverse(points.begin(), points.end());
            points = cut_from_start(
                points, star, figure_gap(em, marker_scale, run.to_magnitude, marker_at(star)));
            std::reverse(points.begin(), points.end());
        }
        if (points.size() < 2) {
            continue;
        }
        for (auto& piece : clipped(points, frame)) {
            lines.push_back(std::move(piece));
        }
    }
    return lines;
}

/// Paints the figure lines, solid, of the width and at the opacity of the style.
void paint_figure_lines(Image& image, const std::vector<std::vector<Point>>& lines,
                        double line_width, double opacity) {
    if (lines.empty()) {
        return;
    }
    Path path;
    for (const auto& line : lines) {
        path.add(stroke_path(line, line_width, false, false));
    }
    paint(image, fill(path, image.width(), image.height()), figure_colour, opacity);
}

// A null output measures the opening for the mouse tools without drawing or resampling.
bool draw_poster(const Image& source, Image* output, WorldCoordinates solution,
                 const Settings& settings, std::vector<Shown> shown,
                 std::vector<std::vector<Point>> border_lines, std::vector<FigureRun> figure_lines,
                 Outcome& outcome, const ExecutionContext& context) {
    const std::size_t width = source.width();
    const std::size_t height = source.height();
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    const std::array<std::size_t, 4> plain = plain_edges(source);
    const double em = poster_em_size(width - plain[0] - plain[2], height - plain[1] - plain[3],
                                     settings.text_size);
    const double line_width = std::max(1.0, 0.065 * em);
    const double halo_radius = std::max(0.75, 0.09 * em);
    const double halo_opacity = std::clamp(settings.halo, 0.0, 1.0);
    double scale = solution.pixel_scale();
    const ImageMetadata& metadata = source.metadata();
    const bool caption = settings.caption != CaptionPlace::off;

    // --- The margins -----------------------------------------------------------------------------
    const double tail = 1.4 * em;
    const double outer = 0.8 * em;
    const double side_margin = 13.0 * em;
    const double text_room = side_margin - tail - outer;
    const double top_margin = (settings.grid ? 2.6 : 1.4) * em;
    const auto side_edge = [&](double needed, std::size_t edge) {
        return std::max(std::round(needed), static_cast<double>(edge));
    };
    // A picture taller than wide keeps its callouts in one margin, on the side where its most
    // important objects lie, so that the picture keeps most of its width.
    int only_side = -1;
    if (w <= h) {
        double sum = 0.0;
        std::size_t n = 0;
        for (const Shown& item : shown) {
            if (n == label_count(settings.density)) {
                break;
            }
            sum += item.centre.x;
            ++n;
        }
        only_side = n > 0 && sum / static_cast<double>(n) < w / 2.0 ? 0 : 1;
    }
    const double narrow_margin = 1.4 * em;
    Box frame{side_edge(only_side == 1 ? narrow_margin : side_margin, plain[0]),
              side_edge(top_margin, plain[1]),
              w - side_edge(only_side == 0 ? narrow_margin : side_margin, plain[2]), 0.0};

    // The caption's data, in columns.
    const auto sky_directions = [&](Point at) -> std::optional<std::pair<Point, Point>> {
        const SkyPosition position = solution.pixel_to_sky({at.x, at.y});
        const auto p0 = solution.sky_to_pixel(position);
        if (!p0) {
            return std::nullopt;
        }
        const auto toward = [&](double angle) -> std::optional<Point> {
            const auto p1 = solution.sky_to_pixel(
                offset_position(position, angle, std::max(scale * 10.0 / 3600.0, 1e-5)));
            if (!p1) {
                return std::nullopt;
            }
            const double len = std::hypot(p1->x - p0->x, p1->y - p0->y);
            if (len <= 0.0) {
                return std::nullopt;
            }
            return Point{(p1->x - p0->x) / len, (p1->y - p0->y) / len};
        };
        const auto north = toward(0.0);
        const auto east = toward(90.0);
        if (!north || !east) {
            return std::nullopt;
        }
        return std::pair{*north, *east};
    };
    const double title_size = 1.7 * em;
    const double header_size = 0.72 * em;
    const double value_size = 0.88 * em;
    const double credit_size = 0.7 * em;
    const double compass_length = 2.0 * em;
    const double photo_w = static_cast<double>(width - plain[0] - plain[2]);
    const double photo_h = static_cast<double>(height - plain[1] - plain[3]);
    const Box source_photo{static_cast<double>(plain[0]), static_cast<double>(plain[1]),
                           w - static_cast<double>(plain[2]), h - static_cast<double>(plain[3])};
    Box photo = source_photo;
    PosterCaption plan;
    // The columns of data; their sky values follow the frame, set below once it is known.
    const auto data_columns = [&](const Box& inner) {
        std::vector<std::pair<std::string, std::vector<std::string>>> columns;
        // The mount is not sky. Count only the photograph visible through the opening.
        const double fw =
            scale *
            std::max(0.0, std::min(inner.right, photo.right) - std::max(inner.left, photo.left)) /
            3600.0;
        const double fh =
            scale *
            std::max(0.0, std::min(inner.bottom, photo.bottom) - std::max(inner.top, photo.top)) /
            3600.0;
        const SkyPosition centre = solution.pixel_to_sky(
            {(inner.left + inner.right) / 2.0, (inner.top + inner.bottom) / 2.0});
        if (settings.caption_centre) {
            columns.push_back({"Centre (ICRS)",
                               {"RA " + hours_text(centre.ra, 1.0),
                                "Dec " + signed_degrees_text(centre.dec, 1.0)}});
        }
        if (settings.caption_field) {
            outcome.field = "Field " + field_size_text(fw, fh) + ", " +
                            fixed_text(scale, scale >= 10.0 ? 1 : 2) + "″/px";
            columns.push_back({"Field",
                               {field_size_text(fw, fh),
                                fixed_text(scale, scale >= 10.0 ? 1 : 2) + "″ per pixel"}});
        }
        if (settings.caption_orientation) {
            const Point middle{(inner.left + inner.right) / 2.0, (inner.top + inner.bottom) / 2.0};
            if (const auto at_centre = sky_directions(middle)) {
                const auto [north, east] = *at_centre;
                const double up = std::atan2(-east.y, -north.y) / degree;
                std::string text = std::abs(up) < 0.05
                                       ? std::string("North up")
                                       : "North " + fixed_text(std::abs(up), 1) + "° " +
                                             (up > 0.0 ? "west" : "east") + " of up";
                outcome.orientation = text + (solution.mirrored() ? ", mirrored" : "");
                columns.push_back(
                    {"Orientation", {text, solution.mirrored() ? "mirrored" : "not mirrored"}});
            }
        }
        if (settings.caption_date) {
            if (const auto date = keyword_text(metadata, "DATE-OBS"); date && date->size() >= 10) {
                columns.push_back({"Date", {date->substr(0, 10)}});
            }
        }
        if (settings.caption_optics) {
            std::vector<std::string> optics;
            if (const auto telescope = keyword_text(metadata, "TELESCOP");
                telescope && !telescope->empty()) {
                optics.push_back(*telescope);
            }
            std::string second;
            if (const auto focal = keyword_number(metadata, "FOCALLEN"); focal && *focal > 0.0) {
                second = fixed_text(*focal, 0) + " mm";
            }
            if (const auto camera = keyword_text(metadata, "INSTRUME");
                camera && !camera->empty()) {
                second += (second.empty() ? "" : ", ") + *camera;
            }
            if (!second.empty()) {
                optics.push_back(second);
            }
            if (!optics.empty()) {
                columns.push_back({"Optics", optics});
            }
        }
        if (settings.caption_exposure) {
            const auto [total, each, frames] = caption_exposure(metadata);
            if (total) {
                if (frames && each) {
                    columns.push_back({"Exposure",
                                       {duration_text(*total),
                                        fixed_text(*frames, 0) + " × " + duration_text(*each)}});
                } else {
                    columns.push_back({"Exposure", {duration_text(*total)}});
                }
            }
        }
        if (!settings.photographer.empty()) {
            columns.push_back({"Image", {"© " + settings.photographer}});
        }
        return columns;
    };
    const auto column_width = [&](const std::pair<std::string, std::vector<std::string>>& c) {
        double widest = text_width(capitals(c.first), Face::regular, header_size, 0.1);
        for (const std::string& value : c.second) {
            widest = std::max(widest, text_width(value, Face::regular, value_size));
        }
        return widest + 1.8 * em;
    };
    // The block of the compass and the scale bar at the caption's right.
    const double block_width = (settings.compass || settings.scale_bar) ? 12.0 * em : 0.0;
    const auto plan_caption = [&](const Box& inner) {
        plan = PosterCaption{};
        const double room = inner.width() - block_width;
        if (caption) {
            plan.columns = data_columns(inner);
            double used = 0.0;
            for (const auto& c : plan.columns) {
                const double cw = column_width(c);
                if (plan.rows.empty() || (used + cw > room && used > 0.0)) {
                    plan.rows.push_back(0);
                    used = 0.0;
                }
                ++plan.rows.back();
                used += cw;
            }
        }
        if (settings.credit_line && !settings.credit.empty()) {
            std::string current;
            std::size_t from = 0;
            const double available = caption ? room : inner.width() - block_width;
            while (from < settings.credit.size()) {
                std::size_t end = settings.credit.find(' ', from);
                end = end == std::string::npos ? settings.credit.size() : end;
                const std::string word = settings.credit.substr(from, end - from);
                from = end + 1;
                if (word.empty()) {
                    continue;
                }
                const std::string attempt = current.empty() ? word : current + " " + word;
                if (!current.empty() &&
                    text_width(attempt, Face::regular, credit_size) > available) {
                    plan.credit.push_back(current);
                    current = word;
                } else {
                    current = attempt;
                }
            }
            if (!current.empty()) {
                plan.credit.push_back(current);
            }
        }
        double y = 0.9 * em;
        if (caption) {
            // The title, then per row of columns its headers and two lines of values.
            y += title_size * 0.95 + static_cast<double>(plan.rows.size()) * 4.1 * em;
        }
        if (!plan.credit.empty()) {
            y += (caption ? 1.6 : 0.9) * em +
                 static_cast<double>(plan.credit.size() - 1) * credit_size * 1.3;
        }
        const double block = (settings.compass || settings.scale_bar) ? 4.6 * em : 0.0;
        plan.height = std::max(y + 0.9 * em, block + 1.0 * em);
        if (!caption && plan.credit.empty() && block == 0.0) {
            plan.height = top_margin;
        }
    };
    plan_caption({frame.left, 0.0, frame.right, h});
    frame.bottom = h - side_edge(std::max(plan.height, top_margin), plain[3]);
    const auto original = solution;
    GeometryPlan placement;
    PosterView& view = outcome.view;
    view.top_left = {source_photo.left, source_photo.top};
    view.bottom_right = {source_photo.right, source_photo.bottom};
    // A changed scale or sky position can wrap a column onto another row.
    // Grow the margin monotonically and measure again before resampling once.
    for (;;) {
        if (frame.width() < 12.0 * em || frame.height() < 8.0 * em) {
            return false;
        }
        view.middle = {(frame.left + frame.right) / 2.0, (frame.top + frame.bottom) / 2.0};
        view.width = frame.width();
        view.height = frame.height();
        if (settings.poster_zoom == 0.0) {
            view.zoom = std::min(frame.width() / photo_w, frame.height() / photo_h);
            view.centre = {source_photo.left + photo_w / 2.0, source_photo.top + photo_h / 2.0};
        } else {
            view.zoom = settings.poster_zoom / 100.0;
            view.centre = {settings.poster_x < 0.0 ? view.middle.x : w * settings.poster_x / 100.0,
                           settings.poster_y < 0.0 ? view.middle.y : h * settings.poster_y / 100.0};
        }
        placement.width = width;
        placement.height = height;
        placement.to_result.matrix = {view.zoom, 0.0, 0.0, view.zoom};
        placement.to_result.offset = {view.middle.x - view.zoom * view.centre.x,
                                      view.middle.y - view.zoom * view.centre.y};
        placement.to_source = inverse(placement.to_result);
        const auto first = placement.to_result({source_photo.left, source_photo.top});
        const auto last = placement.to_result({source_photo.right, source_photo.bottom});
        photo = {first.x, first.y, last.x, last.y};
        solution =
            with_pixels_moved(original, placement.to_result.matrix, placement.to_result.offset);
        scale = solution.pixel_scale();
        plan_caption(frame);
        const double bottom = h - side_edge(std::max(plan.height, top_margin), plain[3]);
        if (bottom >= frame.bottom) {
            break;
        }
        frame.bottom = bottom;
    }
    outcome.em = em;
    outcome.margins = {static_cast<std::size_t>(frame.left), static_cast<std::size_t>(frame.top),
                       static_cast<std::size_t>(w - frame.right),
                       static_cast<std::size_t>(h - frame.bottom)};
    // Room needed beyond the plain edges: the margins cover that much of the picture.
    for (std::size_t k = 0; k < 4; ++k) {
        outcome.covered[k] = outcome.margins[k] > plain[k] ? outcome.margins[k] - plain[k] : 0;
    }
    outcome.frame = {frame.left, frame.top, frame.right, frame.bottom};
    if (!output) {
        return true;
    }
    Image& image = *output;
    if (view.zoom != 1.0 || view.centre != view.middle) {
        // Keep the margins fixed. The same map moves the pixels, the WCS (including SIP)
        // and all the geometry already projected from the original field.
        for (std::size_t k = 0; k < placement.fill.size(); ++k) {
            placement.fill[k] = static_cast<float>(mount_colour[k]);
        }
        finish_plan(placement, std::nullopt);
        image = apply_geometry(source, placement, "Poster", context.part(0.0, 0.6));
        const auto place = [&](Point& point) {
            const auto mapped = placement.to_result({point.x, point.y});
            point = {mapped.x, mapped.y};
        };
        for (auto& item : shown) {
            place(item.centre);
            for (auto& point : item.extent) {
                place(point);
            }
        }
        for (auto& line : border_lines) {
            for (auto& point : line) {
                place(point);
            }
        }
        for (auto& line : figure_lines) {
            for (auto& point : line.points) {
                place(point);
            }
        }
        // Report only source pixels that really fall outside the opening.
        const auto first = placement.to_source({frame.left, frame.top});
        const auto last = placement.to_source({frame.right, frame.bottom});
        const std::array<double, 4> cuts{first.x, first.y, w - last.x, h - last.y};
        for (std::size_t k = 0; k < cuts.size(); ++k) {
            outcome.covered[k] = static_cast<std::size_t>(
                std::max(0.0, std::round(cuts[k]) - static_cast<double>(plain[k])));
        }
    } else if (&image != &source) {
        image = source;
    }

    // A coloured border supplied by Crop must not reappear inside the opening.
    const Box visible{std::clamp(photo.left, frame.left, frame.right),
                      std::clamp(photo.top, frame.top, frame.bottom),
                      std::clamp(photo.right, frame.left, frame.right),
                      std::clamp(photo.bottom, frame.top, frame.bottom)};
    // --- The objects in the frame ------------------------------------------------------------
    std::erase_if(shown, [&](const Shown& item) {
        return item.centre.x < visible.left || item.centre.x >= visible.right ||
               item.centre.y < visible.top || item.centre.y >= visible.bottom;
    });
    for (Shown& item : shown) {
        item.too_large = false;
        if (!item.extent.empty()) {
            const Box box = bounds(item.extent);
            item.too_large =
                box.width() > 0.9 * frame.width() || box.height() > 0.9 * frame.height();
        }
    }
    outcome.in_field = shown.size();
    // As many as Labels gives the quiet style, by importance: the candidates for a callout.
    const std::size_t count = label_count(settings.density);
    std::size_t stars_left = settings.deep_sky ? std::max<std::size_t>(count / 3, 2) : count;
    const bool few = settings.density == Density::few;
    const auto notable_count = static_cast<std::size_t>(
        std::count_if(shown.begin(), shown.end(), [](const Shown& s) { return s.notable; }));
    std::size_t fillers = notable_count >= 3 ? 0 : 3 - notable_count;
    std::vector<Shown> chosen;
    for (Shown& item : shown) {
        if (chosen.size() >= count) {
            break;
        }
        if (few && !item.notable) {
            if (fillers == 0) {
                continue;
            }
            --fillers;
        }
        if (item.object->kind == SkyObjectKind::star) {
            if (stars_left == 0) {
                continue;
            }
            --stars_left;
        }
        chosen.push_back(std::move(item));
    }
    // A star inside the nebula named after it is named by the nebula's callout.
    std::erase_if(chosen, [&](const Shown& item) {
        return item.merged_into != nullptr &&
               std::any_of(chosen.begin(), chosen.end(),
                           [&](const Shown& other) { return other.object == item.merged_into; });
    });
    // An object larger than the frame has no marker: the caption's title may name it.
    std::string title = settings.caption_title;
    std::string title_second;
    const Shown* lead = nullptr;
    for (const Shown& item : chosen) {
        if (item.object->kind != SkyObjectKind::star) {
            lead = &item;
            break;
        }
    }
    if (title.empty() && lead != nullptr) {
        const bool named = !lead->name.empty() && settings.name_rule != NameRule::designation;
        title = named ? lead->name : lead->designation;
        title_second = named && settings.name_rule != NameRule::name ? lead->designation : "";
    }
    if (title.empty()) {
        const SkyPosition centre = solution.pixel_to_sky(
            {(frame.left + frame.right) / 2.0, (frame.top + frame.bottom) / 2.0});
        title =
            "Field at " + hours_text(centre.ra, 60.0) + " " + signed_degrees_text(centre.dec, 60.0);
    }
    for (const Shown& item : chosen) {
        if (item.too_large && &item != lead) {
            outcome.dropped.push_back(item.designation);
        }
    }
    std::erase_if(chosen, [](const Shown& item) { return item.too_large; });

    // --- Markers: joined where they overlap, a larger one giving way to a smaller --------------
    for (Shown& item : chosen) {
        build_poster_marker(item, em, settings.marker_scale, frame);
    }
    {
        std::vector<std::size_t> leader(chosen.size());
        std::iota(leader.begin(), leader.end(), std::size_t{0});
        const auto root = [&](std::size_t i) {
            while (leader[i] != i) {
                i = leader[i];
            }
            return i;
        };
        for (std::size_t i = 0; i < chosen.size(); ++i) {
            for (std::size_t j = i + 1; j < chosen.size(); ++j) {
                const Shown& a = chosen[i];
                const Shown& b = chosen[j];
                const int family = poster_family(a.object->kind);
                if (family == 0 || family != poster_family(b.object->kind)) {
                    continue;
                }
                if (!a.name.empty() && !b.name.empty() && fold(a.name) != fold(b.name)) {
                    continue;
                }
                const Box ba = bounds(a.hull);
                const Box bb = bounds(b.hull);
                const Box common{std::max(ba.left, bb.left), std::max(ba.top, bb.top),
                                 std::min(ba.right, bb.right), std::min(ba.bottom, bb.bottom)};
                const double smaller = std::min(ba.area(), bb.area());
                const double larger = std::max(ba.area(), bb.area());
                if (common.width() > 0.0 && common.height() > 0.0 &&
                    common.area() > 0.25 * smaller && smaller >= 0.15 * larger) {
                    const std::size_t ri = root(i);
                    const std::size_t rj = root(j);
                    if (ri != rj) {
                        leader[std::max(ri, rj)] = std::min(ri, rj);
                    }
                }
            }
        }
        std::vector<Box> joint(chosen.size());
        std::vector<bool> leads(chosen.size(), false);
        for (std::size_t i = 0; i < chosen.size(); ++i) {
            const std::size_t r = root(i);
            if (r == i) {
                continue;
            }
            if (!leads[r]) {
                leads[r] = true;
                joint[r] = bounds(chosen[r].hull);
            }
            const Box b = bounds(chosen[i].hull);
            joint[r] = {std::min(joint[r].left, b.left), std::min(joint[r].top, b.top),
                        std::max(joint[r].right, b.right), std::max(joint[r].bottom, b.bottom)};
            chosen[r].joined.push_back(chosen[i].designation);
            chosen[r].joined_objects.push_back(chosen[i].object);
        }
        std::vector<Shown> kept;
        for (std::size_t i = 0; i < chosen.size(); ++i) {
            if (leads[i]) {
                MarkerLines m;
                const Box box = inside_frame(joint[i], frame, 0.15 * em);
                m.add_corners(
                    box, std::clamp(0.2 * std::min(box.width(), box.height()), 0.4 * em, 1.2 * em));
                chosen[i].marker_lines = std::move(m.lines);
                chosen[i].marker_closed = std::move(m.closed);
                chosen[i].hull = {{box.left, box.top},
                                  {box.right, box.top},
                                  {box.right, box.bottom},
                                  {box.left, box.bottom}};
                chosen[i].centre = {(box.left + box.right) / 2.0, (box.top + box.bottom) / 2.0};
            }
            if (root(i) == i) {
                kept.push_back(std::move(chosen[i]));
            }
        }
        chosen = std::move(kept);
    }

    // --- Callouts: the texts, then as many as the style and the margins hold ---------------------
    std::vector<PosterItem> items;
    for (Shown& item : chosen) {
        const SkyObject& o = *item.object;
        const bool star = o.kind == SkyObjectKind::star;
        const bool named = !item.name.empty() && settings.name_rule != NameRule::designation;
        std::string designation =
            item.joined.empty() ? item.designation : joined_words(item.designation, item.joined);
        std::string first = named ? item.name : designation;
        // Joined designations too wide for the margin name the first ones and how many more:
        // "IC 2002, 2000 +1", "IC 2002 +2".
        for (std::size_t most = std::min<std::size_t>(item.joined.size(), 3);
             !named && most > 0 && text_width(first, Face::medium, callout_first * em) > text_room;
             --most) {
            first = joined_words(item.designation, item.joined, most);
        }
        const Face face = named ? Face::serif_italic : Face::medium;
        std::vector<std::string> parts;
        if (named && settings.name_rule == NameRule::name_and_designation) {
            parts.push_back(designation);
        }
        std::size_t of_kind = 1 + item.joined_objects.size();
        SkyObjectKind kind = o.kind;
        for (const SkyObject* other : item.joined_objects) {
            if (other->kind != kind) {
                kind = SkyObjectKind::nebula; // mixed: nebulae, or galaxies
                if (poster_family(o.kind) == 4) {
                    kind = SkyObjectKind::galaxy;
                }
            }
        }
        parts.push_back(capitals(kind_words(kind, of_kind)));
        if (star) {
            if (std::isfinite(o.magnitude)) {
                parts.push_back("mag " + fixed_text(o.magnitude, 1));
            }
        } else if (item.joined_objects.empty()) {
            parts.push_back(object_size_words(o));
        }
        if (settings.other_designations) {
            std::vector<std::string> all{o.designation};
            all.insert(all.end(), o.other_designations.begin(), o.other_designations.end());
            int others = 0;
            for (const std::string& d : all) {
                if (d == item.designation || d.rfind("HR ", 0) == 0 || others == 3) {
                    continue;
                }
                parts.push_back(d);
                ++others;
            }
        }
        PosterItem poster_item;
        poster_item.text = callout_text(first, face, parts, em, text_room);
        poster_item.shown = std::move(item);
        items.push_back(std::move(poster_item));
    }
    const double gap = 0.55 * em;
    outcome.capacity = std::min(poster_capacity(settings.density), items.size());
    const auto name_of = [](const PosterItem& item) {
        return item.shown.joined.empty() ? item.shown.designation
                                         : joined_words(item.shown.designation, item.shown.joined);
    };
    const auto leave_out_beyond = [&](std::size_t keep) {
        for (std::size_t k = keep; k < items.size(); ++k) {
            outcome.beyond.push_back(name_of(items[k]));
        }
        items.resize(std::min(keep, items.size()));
    };
    if (items.size() > poster_capacity(settings.density)) {
        leave_out_beyond(poster_capacity(settings.density));
    }
    const auto room_needed = [&](const std::vector<std::size_t>& on_side) {
        double total = 0.0;
        for (const std::size_t k : on_side) {
            total += items[k].text.height;
        }
        return total + gap * static_cast<double>(on_side.empty() ? 0 : on_side.size() - 1);
    };
    const double frame_middle = (frame.left + frame.right) / 2.0;
    const double longest_leader = 0.62 * frame.width();
    // The leaders keep clear of the other markers: the first other marker (by importance) that
    // the leader of an object passes, if any.
    const double clearance = poster_leader_clearance * em;
    const auto marker_in_the_way = [&](std::size_t k) -> std::optional<std::size_t> {
        const PosterItem& item = items[k];
        const MarkerShape own = marker_shape(item.shown);
        const Point from = leader_start(item.shown, item.port, item.side, em).from;
        for (std::size_t j = 0; j < items.size(); ++j) {
            if (j == k) {
                continue;
            }
            const MarkerShape other = marker_shape(items[j].shown);
            if (!markers_touch(own, other, clearance) &&
                leader_meets(from, item.port, other, clearance)) {
                return j;
            }
        }
        return std::nullopt;
    };
    // Moves the callouts of one margin, placed without a crossing in this order, so that their
    // leaders pass no other marker where they can: a leader that does is bound to pass above or
    // below the markers in its way (the heights on the frame from which a line to the object
    // would meet them, its shadow), with the object kept in its place in the order or moved to
    // where its port now lies; the stack is placed again as near the wished heights as these
    // bounds let it (stacked_tops_within), and of the ways without a crossing or an overlong
    // leader the one that is clearest (clearer: a more important object counts before the number
    // of leaders over markers), then the shortest, is kept, as long as it is clearer than before.
    // What remains is the rule's (below).
    const auto clear_markers = [&](std::vector<std::size_t> order, int side) {
        // The objects whose leaders pass another marker, by importance.
        const auto hits_in = [&](const std::vector<std::size_t>& in_order) {
            std::vector<std::size_t> hit;
            for (const std::size_t k : in_order) {
                if (marker_in_the_way(k)) {
                    hit.push_back(k);
                }
            }
            std::sort(hit.begin(), hit.end());
            return hit;
        };
        std::vector<std::size_t> hits = hits_in(order);
        if (hits.empty()) {
            return;
        }
        const double edge_x = side == 0 ? frame.left : frame.right;
        constexpr double unbounded = std::numeric_limits<double>::infinity();
        std::vector<double> low(items.size(), -unbounded);
        std::vector<double> high(items.size(), unbounded);
        const auto place_within = [&](const std::vector<std::size_t>& in_order,
                                      const std::vector<double>& lows,
                                      const std::vector<double>& highs) {
            std::vector<double> wished;
            std::vector<double> heights;
            std::vector<double> lowest;
            std::vector<double> highest;
            for (const std::size_t k : in_order) {
                wished.push_back(items[k].shown.centre.y - items[k].text.port);
                heights.push_back(items[k].text.height);
                lowest.push_back(lows[k] - items[k].text.port);
                highest.push_back(highs[k] - items[k].text.port);
            }
            const std::vector<double> tops =
                stacked_tops_within(wished, heights, lowest, highest, gap, frame.top, frame.bottom);
            if (tops.empty()) {
                return false;
            }
            for (std::size_t i = 0; i < in_order.size(); ++i) {
                PosterItem& item = items[in_order[i]];
                item.side = side;
                item.top = tops[i];
                item.port = {edge_x, tops[i] + item.text.port};
            }
            return true;
        };
        const auto acceptable = [&](const std::vector<std::size_t>& in_order) {
            for (std::size_t i = 0; i < in_order.size(); ++i) {
                const PosterItem& a = items[in_order[i]];
                if (std::hypot(a.port.x - a.shown.centre.x, a.port.y - a.shown.centre.y) >
                    longest_leader) {
                    return false;
                }
                for (std::size_t j = i + 1; j < in_order.size(); ++j) {
                    const PosterItem& b = items[in_order[j]];
                    if (segments_cross(a.shown.centre, a.port, b.shown.centre, b.port)) {
                        return false;
                    }
                }
            }
            return true;
        };
        const auto total_length = [&](const std::vector<std::size_t>& in_order) {
            double total = 0.0;
            for (const std::size_t k : in_order) {
                total += std::hypot(items[k].port.x - items[k].shown.centre.x,
                                    items[k].port.y - items[k].shown.centre.y);
            }
            return total;
        };
        // The places kept, to go back to.
        std::vector<std::pair<double, Point>> kept;
        const auto keep = [&] {
            kept.clear();
            for (const std::size_t k : order) {
                kept.emplace_back(items[k].top, items[k].port);
            }
        };
        keep();
        const double step = 0.05 * em;
        for (std::size_t round = 0; round < 4 * order.size() && !hits.empty(); ++round) {
            // The most important object of the margin whose leader passes another marker.
            const std::size_t k = hits.front();
            // Its shadows on the frame, joined where they overlap; the one its port lies in.
            const MarkerShape own = marker_shape(items[k].shown);
            std::vector<std::pair<double, double>> shadows;
            for (std::size_t j = 0; j < items.size(); ++j) {
                const MarkerShape other = marker_shape(items[j].shown);
                if (j == k || markers_touch(own, other, clearance)) {
                    continue;
                }
                if (const auto shadow = shadow_on_edge(items[k].shown.centre, edge_x,
                                                       clearance_polygon(other, clearance))) {
                    shadows.push_back(*shadow);
                }
            }
            std::sort(shadows.begin(), shadows.end());
            std::vector<std::pair<double, double>> joined;
            for (const auto& shadow : shadows) {
                if (!joined.empty() && shadow.first <= joined.back().second) {
                    joined.back().second = std::max(joined.back().second, shadow.second);
                } else {
                    joined.push_back(shadow);
                }
            }
            const double port_y = items[k].port.y;
            const auto in_shadow = std::find_if(joined.begin(), joined.end(), [&](const auto& s) {
                return s.first - step <= port_y && port_y <= s.second + step;
            });
            if (in_shadow == joined.end()) {
                break;
            }
            struct Way {
                std::vector<std::size_t> order;
                std::vector<double> low;
                std::vector<double> high;
                std::vector<std::size_t> hits;
                double length = 0.0;
            };
            std::optional<Way> best;
            // The heights of the ports as they stand, for the place in the order of a moved one.
            std::vector<double> standing(items.size(), 0.0);
            for (const std::size_t i : order) {
                standing[i] = items[i].port.y;
            }
            for (const bool above : {true, false}) {
                const double bound = above ? in_shadow->first - step : in_shadow->second + step;
                Way way{order, low, high, {}, 0.0};
                if (above) {
                    way.high[k] = std::min(way.high[k], bound);
                } else {
                    way.low[k] = std::max(way.low[k], bound);
                }
                if (way.low[k] > way.high[k]) {
                    continue;
                }
                for (const bool move : {false, true}) {
                    std::vector<std::size_t> in_order = order;
                    if (move) {
                        in_order.erase(std::find(in_order.begin(), in_order.end(), k));
                        const auto at =
                            std::find_if(in_order.begin(), in_order.end(),
                                         [&](std::size_t i) { return standing[i] > bound; });
                        in_order.insert(at, k);
                        if (in_order == order) {
                            continue;
                        }
                    }
                    if (place_within(in_order, way.low, way.high) && acceptable(in_order)) {
                        const std::vector<std::size_t> found = hits_in(in_order);
                        const double length = total_length(in_order);
                        if (!best || clearer(found, best->hits) ||
                            (found == best->hits && length < best->length)) {
                            best = Way{in_order, way.low, way.high, found, length};
                        }
                    }
                }
            }
            if (!best || !clearer(best->hits, hits)) {
                break;
            }
            order = best->order;
            low = best->low;
            high = best->high;
            hits = best->hits;
            place_within(order, low, high);
            keep();
        }
        for (std::size_t i = 0; i < order.size(); ++i) {
            items[order[i]].side = side;
            items[order[i]].top = kept[i].first;
            items[order[i]].port = kept[i].second;
        }
    };
    // Places the callouts of one side. Where a crossing could not be undone, the least important
    // of the objects whose leaders cross.
    const auto place_side = [&](std::vector<std::size_t> order,
                                int side) -> std::optional<std::size_t> {
        if (order.empty()) {
            return std::nullopt;
        }
        const double edge_x = side == 0 ? frame.left : frame.right;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return items[a].shown.centre.y < items[b].shown.centre.y;
        });
        const auto place = [&](const std::vector<std::size_t>& in_order) {
            std::vector<double> wished;
            std::vector<double> heights;
            for (const std::size_t k : in_order) {
                wished.push_back(items[k].shown.centre.y - items[k].text.port);
                heights.push_back(items[k].text.height);
            }
            const std::vector<double> tops =
                stacked_tops(wished, heights, gap, frame.top, frame.bottom);
            for (std::size_t i = 0; i < in_order.size(); ++i) {
                PosterItem& item = items[in_order[i]];
                item.side = side;
                item.top = tops[i];
                item.port = {edge_x, tops[i] + item.text.port};
            }
        };
        for (int round = 0; round < 8; ++round) {
            place(order);
            // The least total length of the straight leaders to these places.
            std::vector<Point> ports;
            for (const std::size_t k : order) {
                ports.push_back(items[k].port);
            }
            std::vector<std::vector<double>> cost(order.size(),
                                                  std::vector<double>(order.size(), 0.0));
            for (std::size_t i = 0; i < order.size(); ++i) {
                for (std::size_t j = 0; j < order.size(); ++j) {
                    const Point c = items[order[i]].shown.centre;
                    cost[i][j] = std::hypot(ports[j].x - c.x, ports[j].y - c.y);
                }
            }
            const std::vector<std::size_t> slot = least_cost_assignment(cost);
            std::vector<std::size_t> next(order.size());
            for (std::size_t i = 0; i < order.size(); ++i) {
                next[slot[i]] = order[i];
            }
            if (next == order) {
                break;
            }
            order = std::move(next);
        }
        place(order);
        // A crossing left by the different heights of the callouts is undone by exchanging the
        // two, which shortens the leaders.
        for (std::size_t attempt = 0;; ++attempt) {
            std::optional<std::pair<std::size_t, std::size_t>> crossed;
            for (std::size_t i = 0; i < order.size() && !crossed; ++i) {
                for (std::size_t j = i + 1; j < order.size() && !crossed; ++j) {
                    const PosterItem& a = items[order[i]];
                    const PosterItem& b = items[order[j]];
                    if (segments_cross(a.shown.centre, a.port, b.shown.centre, b.port)) {
                        crossed = std::pair{i, j};
                    }
                }
            }
            if (!crossed) {
                clear_markers(order, side);
                return std::nullopt;
            }
            if (attempt >= order.size() * order.size()) {
                std::size_t least = 0;
                for (const std::size_t i : order) {
                    for (const std::size_t j : order) {
                        if (i < j && segments_cross(items[i].shown.centre, items[i].port,
                                                    items[j].shown.centre, items[j].port)) {
                            least = std::max(least, j);
                        }
                    }
                }
                return least;
            }
            std::swap(order[crossed->first], order[crossed->second]);
            place(order);
        }
    };
    // Places every callout: false where the margins do not hold them. tidy is cleared where a
    // crossing stayed; crossed_leader is then the least important object whose leader crosses
    // another, worst the least important one whose leader is longer than the bound.
    bool tidy = true;
    std::optional<std::size_t> crossed_leader;
    std::optional<std::size_t> worst;
    const auto place_all = [&] {
        // Split at one x: the objects nearer the left edge go left, as far as the margins hold;
        // an object sent to the other margin goes there.
        std::vector<std::size_t> by_x(items.size());
        std::iota(by_x.begin(), by_x.end(), std::size_t{0});
        std::stable_sort(by_x.begin(), by_x.end(), [&](std::size_t a, std::size_t b) {
            return items[a].shown.centre.x < items[b].shown.centre.x;
        });
        const auto wished_left = static_cast<std::size_t>(
            std::count_if(items.begin(), items.end(), [&](const PosterItem& item) {
                return item.shown.centre.x < frame_middle;
            }));
        const auto margins_at = [&](long k) {
            std::array<std::vector<std::size_t>, 2> margins;
            for (long i = 0; i < static_cast<long>(by_x.size()); ++i) {
                const std::size_t item = by_x[static_cast<std::size_t>(i)];
                const int sent = items[item].sent;
                margins[static_cast<std::size_t>(sent >= 0 ? sent : (i < k ? 0 : 1))].push_back(
                    item);
            }
            return margins;
        };
        std::optional<std::size_t> split;
        for (std::size_t distance = 0; distance <= items.size() && !split; ++distance) {
            for (const int sign : {-1, 1}) {
                const auto k = static_cast<long>(wished_left) + sign * static_cast<long>(distance);
                if (k < 0 || k > static_cast<long>(items.size()) ||
                    (only_side == 0 && k != static_cast<long>(items.size())) ||
                    (only_side == 1 && k != 0)) {
                    continue;
                }
                const auto [left, right] = margins_at(k);
                if (room_needed(left) <= frame.height() - 1e-6 &&
                    room_needed(right) <= frame.height() - 1e-6) {
                    split = static_cast<std::size_t>(k);
                    break;
                }
            }
        }
        if (!split) {
            return false;
        }
        const auto [left, right] = margins_at(static_cast<long>(*split));
        const std::optional<std::size_t> crossing_left = place_side(left, 0);
        const std::optional<std::size_t> crossing_right = place_side(right, 1);
        // No object is less than any.
        crossed_leader = std::max(crossing_left, crossing_right);
        tidy = !crossed_leader;
        // An object sent across the split may cross a leader of the other margin.
        for (const std::size_t a : left) {
            for (const std::size_t b : right) {
                if (tidy && (items[a].sent >= 0 || items[b].sent >= 0) &&
                    segments_cross(items[a].shown.centre, items[a].port, items[b].shown.centre,
                                   items[b].port)) {
                    tidy = false;
                    crossed_leader = std::max(a, b);
                }
            }
        }
        worst.reset();
        for (std::size_t k = 0; k < items.size(); ++k) {
            const PosterItem& item = items[k];
            const double length =
                std::hypot(item.port.x - item.shown.centre.x, item.port.y - item.shown.centre.y);
            if (length > longest_leader) {
                worst = k;
            }
        }
        return true;
    };
    const auto over_markers = [&] {
        std::vector<std::size_t> found;
        for (std::size_t k = 0; k < items.size(); ++k) {
            if (marker_in_the_way(k)) {
                found.push_back(k);
            }
        }
        return found;
    };
    for (int round = 0;; ++round) {
        for (PosterItem& item : items) {
            item.sent = -1;
        }
        if (!place_all()) {
            // The margins hold fewer than the style: the least important go.
            outcome.limited = true;
            leave_out_beyond(items.size() - 1);
            outcome.capacity = items.size();
            continue;
        }
        // An object whose leader still passes another marker tries the other margin, by
        // importance; it stays there where that leaves fewer leaders over markers, with no
        // crossing and no overlong leader.
        if (only_side < 0 && tidy && !worst) {
            std::vector<std::size_t> over = over_markers();
            for (std::size_t k = 0; k < items.size() && !over.empty(); ++k) {
                if (!marker_in_the_way(k)) {
                    continue;
                }
                items[k].sent = 1 - items[k].side;
                if (place_all() && tidy && !worst && clearer(over_markers(), over)) {
                    over = over_markers();
                    continue;
                }
                items[k].sent = -1;
                (void)place_all();
            }
        }
        // A leader longer than the bound, or a crossing that stayed: the least important of
        // those objects goes, and the callouts are placed again.
        if (!worst) {
            worst = crossed_leader;
        }
        // A leader that still passes another marker: the less important of the two objects goes,
        // its marker with it, and the callouts are placed again (each round leaves one out, so
        // this ends; no leader over a marker stays).
        std::optional<std::size_t> blocked;
        if (!worst) {
            for (std::size_t k = 0; k < items.size() && !blocked; ++k) {
                if (const auto j = marker_in_the_way(k)) {
                    blocked = std::max(k, *j);
                }
            }
        }
        if (blocked) {
            outcome.blocked.push_back(name_of(items[*blocked]));
            items.erase(items.begin() + static_cast<long>(*blocked));
            continue;
        }
        if (!worst || round > 64) {
            break;
        }
        outcome.dropped.push_back(name_of(items[*worst]));
        items.erase(items.begin() + static_cast<long>(*worst));
    }
    outcome.limited = outcome.limited || !outcome.beyond.empty();

    // --- Drawing -------------------------------------------------------------------------------
    Ink ink(width, height, halo_radius);
    const Colour marker_colour = warm_white;
    // Lines of a larger marker give way to a smaller one.
    for (std::size_t a = 0; a < items.size(); ++a) {
        for (std::size_t b = 0; b < items.size(); ++b) {
            const Shown& big = items[a].shown;
            const Shown& small = items[b].shown;
            if (a == b) {
                continue;
            }
            const double area_a = bounds(big.hull).area();
            const double area_b = bounds(small.hull).area();
            if (area_a < area_b || (area_a == area_b && a < b)) {
                continue;
            }
            const Box reach = bounds(small.hull).grown(0.5 * em);
            const Box own = bounds(big.hull).grown(line_width);
            if (reach.right < own.left || own.right < reach.left || reach.bottom < own.top ||
                own.bottom < reach.top) {
                continue;
            }
            cut_lines(items[a].shown, small.hull, 0.5 * em, 0.3 * em, 0.1 * em);
        }
    }
    std::vector<std::array<Point, 2>> leader_segments;
    std::size_t marked = 0;
    for (PosterItem& item : items) {
        Shown& s = item.shown;
        for (std::size_t k = 0; k < s.marker_lines.size(); ++k) {
            ink.stroke(s.marker_lines[k], s.marker_closed[k], line_width, marker_colour);
        }
        marked += 1 + s.joined_objects.size();
        outcome.markers.push_back({s.object->designation, s.marker_lines, s.joined});
        // The leader starts at the marker's edge, towards the frame.
        const Point c = s.centre;
        const LeaderStart start = leader_start(s, item.port, item.side, em);
        const double length = start.length;
        const Point d = start.direction;
        const double exit = start.exit;
        const std::size_t exit_edge = start.exit_edge;
        // Corner brackets: where the leader meets an edge between the corners, a short piece of
        // that edge gives it a line to end at; it ends there, a ring's leader 0.25 em short.
        const bool brackets = s.hull.size() == 4;
        if (brackets && exit > 0.0 && exit < length) {
            const Box box = bounds(s.hull);
            const double arm =
                std::clamp(0.2 * std::min(box.width(), box.height()), 0.4 * em, 1.2 * em);
            const Point a = s.hull[exit_edge];
            const Point b = s.hull[(exit_edge + 1) % 4];
            const double edge = std::hypot(b.x - a.x, b.y - a.y);
            const Point at{c.x + d.x * exit, c.y + d.y * exit};
            const double along = std::hypot(at.x - a.x, at.y - a.y);
            const double half = 0.4 * em;
            if (along > arm + half && edge - along > arm + half) {
                const Point unit{(b.x - a.x) / edge, (b.y - a.y) / edge};
                ink.stroke({{at.x - unit.x * half, at.y - unit.y * half},
                            {at.x + unit.x * half, at.y + unit.y * half}},
                           false, line_width, marker_colour);
            }
        }
        const Point from = start.from;
        const double text_x = item.side == 0 ? frame.left - tail : frame.right + tail;
        const Point to{item.side == 0 ? text_x + 0.35 * em : text_x - 0.35 * em, item.port.y};
        ink.stroke({from, item.port, to}, false, 0.85 * line_width, poster_grey);
        leader_segments.push_back({from, item.port});
        // The callout.
        const double baseline = item.top + item.text.first_baseline;
        const auto x_of = [&](const TextLine& line) {
            return item.side == 0 ? text_x - line.width : text_x;
        };
        ink.texts.push_back({item.text.first, {x_of(item.text.first), baseline}, warm_white, 1.0});
        double y = baseline + callout_capitals_gap * em;
        for (const TextLine& line : item.text.capitals) {
            ink.texts.push_back({line, {x_of(line), y}, capitals_colour, 1.0});
            y += callout_capitals_step * em;
        }
        const double box_left = item.side == 0 ? text_x - item.text.width : text_x;
        Outcome::Callout callout;
        callout.designation = s.object->designation;
        callout.joined = s.joined;
        callout.box = {box_left, item.top, box_left + item.text.width, item.top + item.text.height};
        callout.side = item.side;
        callout.from = from;
        callout.bend = item.port;
        callout.to = to;
        callout.anchor = c;
        const MarkerShape shape = marker_shape(s);
        callout.marker = {shape.box.left, shape.box.top, shape.box.right, shape.box.bottom};
        callout.ring = shape.ring;
        outcome.callouts.push_back(callout);
        outcome.labels.push_back(
            {s.object->designation, callout.box, c, true, false, from, item.port});
    }
    outcome.marked = marked;
    outcome.labelled = outcome.labels.size();

    // --- Coordinate ticks on the frame ----------------------------------------------------------
    const double tick = 0.45 * em;
    const double tick_label = 0.75 * em;
    Path tick_path;
    std::vector<Box> top_labels;
    if (settings.grid && scale > 0.0) {
        static constexpr std::array<double, 22> dec_steps{
            1,   2,    5,    10,   15,   20,    30,    60,    120,   300,   600,
            900, 1200, 1800, 3600, 7200, 10800, 18000, 36000, 54000, 72000, 108000};
        static constexpr std::array<double, 23> ra_steps{
            1,   2,    5,    10,   15,   20,    30,    60,    120,   240,   300,  600,
            900, 1200, 1800, 3600, 7200, 10800, 14400, 21600, 28800, 43200, 86400};
        const SkyPosition centre = solution.pixel_to_sky(
            {(frame.left + frame.right) / 2.0, (frame.top + frame.bottom) / 2.0});
        const double shorter_degrees = std::min(frame.width(), frame.height()) * scale / 3600.0;
        const double dec_step = settings.grid_spacing > 0.0
                                    ? settings.grid_spacing * 60.0
                                    : nice_step(shorter_degrees * 3600.0 / 4.0, dec_steps);
        const double cos_dec = std::max(std::cos(centre.dec * degree), 0.02);
        const double ra_step = nice_step(dec_step / 15.0 / cos_dec, ra_steps);
        const double radius = solution.field_radius(width, height) * 1.05;
        const double dec_low = std::max(-90.0, centre.dec - radius);
        const double dec_high = std::min(90.0, centre.dec + radius);
        const bool pole = dec_high >= 90.0 || dec_low <= -90.0;
        const double max_abs = std::max(std::abs(dec_low), std::abs(dec_high));
        const double ra_half =
            pole ? 180.0 : std::min(180.0, radius / std::max(std::cos(max_abs * degree), 0.01));
        const double ra_low = pole ? 0.0 : centre.ra - ra_half;
        const double ra_high = pole ? 360.0 : centre.ra + ra_half;
        const double jump = std::max(w, h) * 0.5;
        const double tick_width = std::max(0.8, 0.05 * em);
        const auto mark = [&](const std::vector<Point>& piece, const std::string& text) {
            for (const EdgeCrossing& crossing : crossings(piece, frame)) {
                const Point at = crossing.at;
                std::vector<Point> stub;
                switch (crossing.edge) {
                case 0:
                    stub = {at, {at.x, at.y - tick}};
                    break;
                case 2:
                    stub = {at, {at.x, at.y + tick}};
                    break;
                case 3:
                    stub = {at, {at.x + tick, at.y}};
                    break;
                default:
                    stub = {at, {at.x - tick, at.y}};
                    break;
                }
                tick_path.add(stroke_path(stub, tick_width, false, false));
                if (crossing.edge != 0) {
                    continue;
                }
                TextLine line = lay_out(text, Face::regular, tick_label);
                const Point origin{at.x - line.width / 2.0, frame.top - tick - 0.4 * em};
                const Box box{origin.x - 0.3 * em, origin.y - line.cap_height,
                              origin.x + line.width + 0.3 * em, origin.y};
                if (box.left < 0.0 || box.right > w ||
                    std::any_of(top_labels.begin(), top_labels.end(), [&](const Box& other) {
                        return box_distance(box, other) <= 0.0;
                    })) {
                    continue;
                }
                top_labels.push_back(box);
                ink.texts.push_back({std::move(line), origin, poster_grey, 1.0});
            }
        };
        const double dec_step_degrees = dec_step / 3600.0;
        const double first_dec = std::ceil(dec_low / dec_step_degrees) * dec_step_degrees;
        for (double dec = first_dec; dec <= dec_high + 1e-9; dec += dec_step_degrees) {
            if (std::abs(dec) >= 90.0 - 1e-9) {
                continue;
            }
            for (auto& piece : trace(solution, false, dec, ra_low, ra_high, 400, jump)) {
                mark(piece, signed_degrees_text(dec, dec_step));
                // The value of the declination inside the frame at its left edge, where no
                // leader or marker is.
                for (const EdgeCrossing& crossing : crossings(piece, frame)) {
                    if (crossing.edge != 3) {
                        continue;
                    }
                    TextLine line =
                        lay_out(signed_degrees_text(dec, dec_step), Face::regular, tick_label);
                    const Point origin{frame.left + tick + 0.3 * em, crossing.at.y + 0.3 * em};
                    const Box box{origin.x - 0.2 * em, origin.y - line.cap_height - 0.2 * em,
                                  origin.x + line.width + 0.2 * em, origin.y + 0.2 * em};
                    const bool clear =
                        box.top > frame.top && box.bottom < frame.bottom &&
                        std::none_of(leader_segments.begin(), leader_segments.end(),
                                     [&](const std::array<Point, 2>& s) {
                                         return segment_meets_box(s[0], s[1], box.grown(0.2 * em));
                                     }) &&
                        std::none_of(items.begin(), items.end(), [&](const PosterItem& item) {
                            return box_distance(box, bounds(item.shown.hull)) < 0.3 * em;
                        });
                    if (clear) {
                        ink.text(line, origin, poster_grey);
                    }
                }
            }
        }
        const double ra_step_degrees = ra_step / 240.0;
        const double first_ra = std::ceil(ra_low / ra_step_degrees) * ra_step_degrees;
        for (double ra = first_ra; ra < ra_high - 1e-9 || (!pole && ra <= ra_high + 1e-9);
             ra += ra_step_degrees) {
            const double normal = std::fmod(std::fmod(ra, 360.0) + 360.0, 360.0);
            for (auto& piece : trace(solution, true, normal, std::max(dec_low, -89.9),
                                     std::min(dec_high, 89.9), 400, jump)) {
                mark(piece, hours_text(normal, ra_step));
            }
        }
    }

    // --- Caption, compass, scale bar ------------------------------------------------------------
    const Box bottom_box{0.0, frame.bottom, w, h};
    outcome.caption = caption ? CaptionLayout::bottom : CaptionLayout::none;
    outcome.caption_box = {bottom_box.left, bottom_box.top, bottom_box.right, bottom_box.bottom};
    double y = frame.bottom + 0.9 * em;
    if (caption) {
        outcome.title = title_second.empty() ? title : title + " · " + title_second;
        y += title_size * 0.95;
        TextLine main = lay_out(title, Face::serif_italic, title_size);
        const double title_room = frame.width() - block_width;
        ink.texts.push_back({main, {frame.left, y}, warm_white, 1.0});
        if (!title_second.empty()) {
            TextLine second = lay_out(title_second, Face::regular, 1.05 * em);
            if (main.width + 0.8 * em + second.width <= title_room) {
                ink.texts.push_back(
                    {std::move(second), {frame.left + main.width + 0.8 * em, y}, poster_grey, 1.0});
            }
        }
        std::size_t index = 0;
        for (const std::size_t in_row : plan.rows) {
            double x = frame.left;
            const double header_y = y + 1.55 * em;
            for (std::size_t k = 0; k < in_row; ++k, ++index) {
                const auto& column = plan.columns[index];
                ink.texts.push_back(
                    {lay_out(capitals(column.first), Face::regular, header_size, 0.1),
                     {x, header_y},
                     poster_grey,
                     1.0});
                double value_y = header_y + 1.3 * em;
                for (const std::string& value : column.second) {
                    ink.texts.push_back(
                        {lay_out(value, Face::regular, value_size), {x, value_y}, warm_white, 1.0});
                    value_y += 1.25 * em;
                }
                x += column_width(column);
            }
            y = header_y + 1.3 * em + 1.25 * em;
        }
    }
    for (std::size_t i = 0; i < plan.credit.size(); ++i) {
        y += i == 0 ? (caption ? 1.6 : 0.9) * em : credit_size * 1.3;
        ink.texts.push_back({lay_out(plan.credit[i], Face::regular, credit_size),
                             {frame.left, y},
                             poster_grey,
                             1.0});
    }
    if (settings.scale_bar && scale > 0.0) {
        static constexpr std::array<double, 22> bar_steps{
            1,   2,    5,    10,   15,   20,    30,    60,    120,   300,   600,
            900, 1200, 1800, 3600, 7200, 10800, 18000, 36000, 54000, 72000, 108000};
        const double target = std::min(frame.width() / 6.0, 7.5 * em) * scale;
        double value = bar_steps.front();
        for (const double step : bar_steps) {
            if (step <= target) {
                value = step;
            }
        }
        const double length = value / scale;
        const double bar_y = frame.bottom + 4.0 * em;
        const double right = frame.right;
        const double bar_tick = 0.35 * em;
        ink.stroke({{right - length, bar_y - bar_tick},
                    {right - length, bar_y},
                    {right, bar_y},
                    {right, bar_y - bar_tick}},
                   false, line_width * 1.1, warm_white);
        outcome.scale_bar = bar_text(value);
        TextLine line = lay_out(outcome.scale_bar, Face::regular, 0.8 * em);
        ink.texts.push_back({line,
                             {right - length / 2.0 - line.width / 2.0, bar_y - bar_tick - 0.3 * em},
                             warm_white,
                             1.0});
    }
    if (settings.compass) {
        const Point c{frame.right - (settings.scale_bar ? 9.5 : 1.5) * em, frame.bottom + 4.0 * em};
        const Point middle{(frame.left + frame.right) / 2.0, (frame.top + frame.bottom) / 2.0};
        if (const auto directions = sky_directions(middle)) {
            const auto [north, east] = *directions;
            outcome.north = north;
            outcome.east = east;
            const Point n_end{c.x + north.x * compass_length, c.y + north.y * compass_length};
            const Point e_end{c.x + east.x * compass_length * 0.7,
                              c.y + east.y * compass_length * 0.7};
            ink.stroke({c, n_end}, false, line_width * 1.1, warm_white);
            ink.stroke({c, e_end}, false, line_width * 1.1, warm_white);
            const double head = 0.4 * em;
            const Point side{-north.y, north.x};
            const std::vector<Point> arrow{
                {n_end.x + north.x * head * 0.6, n_end.y + north.y * head * 0.6},
                {n_end.x - north.x * head * 0.4 + side.x * head * 0.45,
                 n_end.y - north.y * head * 0.4 + side.y * head * 0.45},
                {n_end.x - north.x * head * 0.4 - side.x * head * 0.45,
                 n_end.y - north.y * head * 0.4 - side.y * head * 0.45}};
            Path head_path;
            head_path.add(arrow);
            ink.lines.emplace_back(head_path, warm_white);
            const auto letter = [&](const char* text, Point end, Point dir) {
                TextLine line = lay_out(text, Face::medium, 0.72 * em);
                ink.texts.push_back({line,
                                     {end.x + dir.x * 0.7 * em - line.width / 2.0,
                                      end.y + dir.y * 0.7 * em + line.cap_height / 2.0},
                                     warm_white,
                                     1.0});
            };
            letter("N", n_end, north);
            letter("E", e_end, east);
        }
    }

    // --- Paint -----------------------------------------------------------------------------------
    if (!border_lines.empty()) {
        Path border_path;
        for (const auto& line : border_lines) {
            for (const auto& piece : dashed(line, false, 0.5 * em, 0.3 * em)) {
                border_path.add(stroke_path(piece, std::max(0.8, 0.055 * em), false, false));
            }
        }
        paint(image, fill(border_path, width, height), border_colour, 0.5);
        outcome.borders = true;
    }
    // The figure lines, fainter than in the other styles, under the brackets and the leaders.
    if (!figure_lines.empty()) {
        std::vector<DrawnMarker> drawn;
        for (const Outcome::Callout& callout : outcome.callouts) {
            const double half_width = (callout.marker[2] - callout.marker[0]) / 2.0;
            const double half_height = (callout.marker[3] - callout.marker[1]) / 2.0;
            drawn.push_back({{callout.marker[0] + half_width, callout.marker[1] + half_height},
                             std::max(half_width, half_height)});
        }
        outcome.figure_lines =
            finished_figure_lines(figure_lines, drawn, em, settings.marker_scale, visible);
        paint_figure_lines(image, outcome.figure_lines, std::max(0.8, 0.05 * em), 0.45);
    }
    Path mount;
    mount.add(Contour{{0.0, 0.0}, {w, 0.0}, {w, visible.top}, {0.0, visible.top}});
    mount.add(Contour{{0.0, visible.bottom}, {w, visible.bottom}, {w, h}, {0.0, h}});
    mount.add(Contour{{0.0, visible.top},
                      {visible.left, visible.top},
                      {visible.left, visible.bottom},
                      {0.0, visible.bottom}});
    mount.add(Contour{{visible.right, visible.top},
                      {w, visible.top},
                      {w, visible.bottom},
                      {visible.right, visible.bottom}});
    paint(image, fill(mount, width, height), mount_colour, 1.0);
    // A hairline around the picture.
    const double hairline = std::max(1.0, 0.05 * em);
    Path rim;
    rim.add(Contour{{frame.left - hairline, frame.top - hairline},
                    {frame.right + hairline, frame.top - hairline},
                    {frame.right + hairline, frame.top},
                    {frame.left - hairline, frame.top}});
    rim.add(Contour{{frame.left - hairline, frame.bottom},
                    {frame.right + hairline, frame.bottom},
                    {frame.right + hairline, frame.bottom + hairline},
                    {frame.left - hairline, frame.bottom + hairline}});
    rim.add(Contour{{frame.left - hairline, frame.top},
                    {frame.left, frame.top},
                    {frame.left, frame.bottom},
                    {frame.left - hairline, frame.bottom}});
    rim.add(Contour{{frame.right, frame.top},
                    {frame.right + hairline, frame.top},
                    {frame.right + hairline, frame.bottom},
                    {frame.right, frame.bottom}});
    paint(image, fill(rim, width, height), white, 0.22);
    if (!tick_path.empty()) {
        paint(image, fill(tick_path, width, height), poster_grey, 1.0);
    }
    paint(image, ink.halo.coverage(), halo_colour, halo_opacity);
    for (const auto& [path, colour] : ink.lines) {
        paint(image, fill(path, width, height), colour, 1.0);
    }
    for (const TextPiece& piece : ink.texts) {
        paint(image, fill(moved(piece.line.outline, piece.origin.x, piece.origin.y), width, height),
              piece.colour, piece.opacity);
    }
    return true;
}

std::vector<Shown> shown_objects(const WorldCoordinates& solution,
                                 std::span<const SkyObject> objects, const Settings& settings,
                                 double w, double h) {
    const double field_w = solution.pixel_scale() * w / 3600.0;
    const double field_h = solution.pixel_scale() * h / 3600.0;
    // --- Objects of the picture ----------------------------------------------------------------
    std::set<std::string> hidden;
    for (const std::string& name : settings.hide) {
        if (!fold(name).empty()) {
            hidden.insert(fold(name));
        }
    }
    const double diagonal = std::hypot(field_w, field_h);
    // The density moves the faintest star of the field's choice, and in a wide field the
    // smallest unnamed object.
    const double density_shift = settings.density == Density::few    ? -1.0
                                 : settings.density == Density::many ? 1.5
                                                                     : 0.0;
    const double star_limit = settings.star_limit > 0.0
                                  ? settings.star_limit
                                  : automatic_star_limit(diagonal) + density_shift;
    // In a field under 2 degrees high every object of the catalogue; above, those with a name,
    // a Messier or Caldwell number, or at least a hundredth of the picture across (Many: half
    // that).
    const bool wide_field = std::min(field_w, field_h) >= 2.0;
    const double shorter_degrees = std::min(field_w, field_h);
    const double least_size = settings.density == Density::many ? 0.005 : 0.01;
    std::vector<Shown> shown;
    for (const SkyObject& object : objects) {
        const bool star = object.kind == SkyObjectKind::star;
        if ((star && !settings.stars) || (!star && !settings.deep_sky)) {
            continue;
        }
        std::string name = common_name_text(object.name);
        if (hidden.count(fold(object.designation)) != 0 ||
            (!name.empty() &&
             (hidden.count(fold(name)) != 0 || hidden.count(fold(object.name)) != 0)) ||
            std::any_of(object.other_designations.begin(), object.other_designations.end(),
                        [&](const std::string& d) { return hidden.count(fold(d)) != 0; })) {
            continue;
        }
        if (star) {
            if (magnitude_or(object, 99.0) > star_limit + (name.empty() ? 0.0 : 1.5)) {
                continue;
            }
            // A star known only by its Flamsteed number at Many only.
            const bool flamsteed_only =
                name.empty() && !object.designation.empty() &&
                std::isdigit(static_cast<unsigned char>(object.designation.front())) != 0;
            if (flamsteed_only && settings.density != Density::many) {
                continue;
            }
        }
        if (!star && wide_field && name.empty() && !messier_of(object) && !caldwell_of(object) &&
            (!std::isfinite(object.major) || object.major / 60.0 < least_size * shorter_degrees)) {
            continue; // in a wide field only the notable objects
        }
        const auto pixel = solution.sky_to_pixel(object.position);
        if (!pixel || pixel->x < 0.0 || pixel->y < 0.0 || pixel->x >= w || pixel->y >= h) {
            continue;
        }
        Shown item;
        item.object = &object;
        item.name = std::move(name);
        item.centre = {pixel->x, pixel->y};
        item.extent = extent_outline(object, solution);
        // An object larger than nine tenths of the picture gets no marker, whose outline would
        // run along the picture's edges, but a region label.
        if (!item.extent.empty()) {
            const Box box = bounds(item.extent);
            item.too_large = box.width() > 0.9 * w || box.height() > 0.9 * h;
        }
        shown.push_back(std::move(item));
    }

    // One object, one label: an object listed twice (by cross-identification, or at the same
    // place) is shown once, as the entry with the most to say. Of two nebulae whose names share
    // their ending ("Merope Nebula", "Barnard's Merope Nebula"), one inside the other, only the
    // larger is shown.
    const auto richness = [](const Shown& s) {
        return (s.name.empty() ? 0 : 4) + (std::isfinite(s.object->major) ? 2 : 0) +
               static_cast<int>(s.object->other_designations.size());
    };
    const auto nebular = [](SkyObjectKind kind) {
        return kind == SkyObjectKind::nebula || kind == SkyObjectKind::emission_nebula ||
               kind == SkyObjectKind::reflection_nebula;
    };
    const auto size_of = [](const SkyObject& o) {
        return std::isfinite(o.major) && o.major > 0.0 ? o.major : 0.0;
    };
    std::vector<bool> gone(shown.size(), false);
    for (std::size_t i = 0; i < shown.size(); ++i) {
        for (std::size_t j = i + 1; j < shown.size() && !gone[i]; ++j) {
            if (gone[j]) {
                continue;
            }
            const SkyObject& a = *shown[i].object;
            const SkyObject& b = *shown[j].object;
            const auto names_of = [](const SkyObject& o) {
                std::set<std::string> names{fold(o.designation)};
                for (const std::string& d : o.other_designations) {
                    // A star's HR number is its own; Arp's number of a view names each of its
                    // galaxies.
                    if ((d.rfind("HR ", 0) != 0 || o.kind == SkyObjectKind::star) &&
                        d.rfind("Arp ", 0) != 0) {
                        names.insert(fold(d));
                    }
                }
                return names;
            };
            const auto na = names_of(a);
            const auto nb = names_of(b);
            bool same = std::any_of(na.begin(), na.end(),
                                    [&](const std::string& n) { return nb.count(n) != 0; });
            const double separation = angular_distance(a.position, b.position) * 3600.0;
            // A star in a cluster is another object than the cluster, even at its centre.
            same = same || (separation < 10.0 &&
                            (a.kind == SkyObjectKind::star) == (b.kind == SkyObjectKind::star));
            // A nebula named after its star (NGC 1990, "Alnilam"): the star keeps the name.
            const bool named_after_star =
                (a.kind == SkyObjectKind::star) != (b.kind == SkyObjectKind::star) &&
                !shown[i].name.empty() && fold(shown[i].name) == fold(shown[j].name) &&
                separation < 300.0;
            const std::string fa = fold(shown[i].name);
            const std::string fb = fold(shown[j].name);
            const bool nested = nebular(a.kind) && nebular(b.kind) && !fa.empty() && !fb.empty() &&
                                (ends_with(fa, fb) || ends_with(fb, fa)) &&
                                separation / 60.0 <= std::max(size_of(a), size_of(b)) / 2.0;
            if (same || named_after_star || nested) {
                const bool b_richer = named_after_star ? b.kind == SkyObjectKind::star
                                      : nested         ? size_of(b) > size_of(a)
                                      : richness(shown[j]) != richness(shown[i])
                                          ? richness(shown[j]) > richness(shown[i])
                                          : magnitude_or(b, 99.0) < magnitude_or(a, 99.0);
                if (b_richer) {
                    gone[i] = true;
                } else {
                    gone[j] = true;
                }
            }
        }
    }
    {
        std::vector<Shown> kept;
        for (std::size_t i = 0; i < shown.size(); ++i) {
            if (!gone[i]) {
                kept.push_back(std::move(shown[i]));
            }
        }
        shown = std::move(kept);
    }
    // A star inside the nebula named after it ("Maia", "Maia Nebula"): one label for both.
    for (Shown& star : shown) {
        if (star.object->kind != SkyObjectKind::star || star.name.empty()) {
            continue;
        }
        for (const Shown& nebula : shown) {
            if (nebula.object->kind != SkyObjectKind::star &&
                fold(nebula.name) == fold(star.name + " Nebula") &&
                angular_distance(star.object->position, nebula.object->position) * 60.0 <=
                    size_of(*nebula.object) / 2.0) {
                star.merged_into = nebula.object;
                break;
            }
        }
    }
    // Importance: Messier objects first (if wished), then objects with a common name, then by
    // apparent size and brightness; stars by brightness and name.
    const double shorter = std::min(w, h);
    for (Shown& item : shown) {
        const SkyObject& o = *item.object;
        const auto messier = messier_of(o);
        double priority = 0.0;
        if (o.kind == SkyObjectKind::star) {
            priority = (item.name.empty() ? 0.0 : 150.0) + (7.0 - magnitude_or(o, 7.0)) * 25.0;
            item.notable = !item.name.empty();
        } else {
            priority += messier && settings.messier_first ? 1000.0 : 0.0;
            priority += item.name.empty() ? 0.0 : 300.0;
            priority += caldwell_of(o) ? 150.0 : 0.0;
            double size = 0.0;
            if (!item.extent.empty()) {
                const Box box = bounds(item.extent);
                size = std::max(box.width(), box.height()) / shorter;
            }
            priority += 200.0 * std::min(size, 1.0) + 40.0 * std::sqrt(std::min(size, 1.0));
            priority += (16.0 - std::clamp(magnitude_or(o, 16.0), 0.0, 20.0)) * 8.0;
            item.notable = messier || caldwell_of(o) || !item.name.empty();
        }
        item.priority = priority;
        item.designation = settings.messier_first && messier && o.kind != SkyObjectKind::star
                               ? *messier
                               : o.designation;
    }
    std::stable_sort(shown.begin(), shown.end(),
                     [](const Shown& a, const Shown& b) { return a.priority > b.priority; });
    return shown;
}

} // namespace

std::optional<PosterView> measure_poster(const Image& image, const WorldCoordinates& solution,
                                         std::span<const SkyObject> objects,
                                         const Settings& settings) {
    // Only the single-column layout depends on the positions of the objects.
    std::vector<Shown> shown;
    if (image.width() <= image.height()) {
        shown = shown_objects(solution, objects, settings, static_cast<double>(image.width()),
                              static_cast<double>(image.height()));
    }
    Outcome outcome;
    if (draw_poster(image, nullptr, solution, settings, std::move(shown), {}, {}, outcome, {})) {
        return outcome.view;
    }
    return std::nullopt;
}

Outcome draw(const Image& source, Image& image, const WorldCoordinates& solution,
             std::span<const SkyObject> objects, const Settings& settings,
             const ExecutionContext& context) {
    Outcome outcome;
    const std::size_t width = source.width();
    const std::size_t height = source.height();
    if (width == 0 || height == 0) {
        image = source;
        return outcome;
    }
    const double w = static_cast<double>(width);
    outcome.frame = {0.0, 0.0, w, static_cast<double>(height)};
    const double h = static_cast<double>(height);
    const bool chart = settings.style == Style::chart;
    const double em = em_size(width, height, settings.text_size);
    outcome.em = em;
    // The figure lines: thin and calm in Quiet, a little firmer in Chart, as an atlas draws them.
    const double figure_width = std::max(0.8, (chart ? 0.07 : 0.055) * em);
    const double line_width = std::max(1.0, 0.075 * em);
    const double halo_radius = std::max(0.75, 0.09 * em);
    const double halo_opacity = std::clamp(settings.halo, 0.0, 1.0);
    const double margin = 0.5 * em;
    const ImageMetadata& metadata = source.metadata();
    const double scale = solution.pixel_scale();

    // The directions of north and east at a pixel, as unit vectors in pixels.
    const auto sky_directions = [&](Point at) -> std::optional<std::pair<Point, Point>> {
        const SkyPosition position = solution.pixel_to_sky({at.x, at.y});
        const auto p0 = solution.sky_to_pixel(position);
        if (!p0) {
            return std::nullopt;
        }
        const auto toward = [&](double angle) -> std::optional<Point> {
            const auto p1 = solution.sky_to_pixel(
                offset_position(position, angle, std::max(scale * 10.0 / 3600.0, 1e-5)));
            if (!p1) {
                return std::nullopt;
            }
            const double len = std::hypot(p1->x - p0->x, p1->y - p0->y);
            if (len <= 0.0) {
                return std::nullopt;
            }
            return Point{(p1->x - p0->x) / len, (p1->y - p0->y) / len};
        };
        const auto north = toward(0.0);
        const auto east = toward(90.0);
        if (!north || !east) {
            return std::nullopt;
        }
        return std::pair{*north, *east};
    };

    // --- The caption's texts, to know the band's height ---------------------------------------
    const double title_size = 1.15 * em;
    const double data_size = 0.8 * em;
    const double credit_size = 0.66 * em;
    std::vector<std::string> data;
    const SkyPosition centre = solution.field_centre(width, height);
    const double field_w = scale * w / 3600.0;
    const double field_h = scale * h / 3600.0;
    if (settings.caption_centre) {
        data.push_back("RA " + hours_text(centre.ra, 1.0) + "  Dec " +
                       signed_degrees_text(centre.dec, 1.0));
    }
    if (settings.caption_field) {
        outcome.field = "Field " + field_size_text(field_w, field_h) + ", " +
                        fixed_text(scale, scale >= 10.0 ? 1 : 2) + "″/px";
        data.push_back(outcome.field);
    }
    if (settings.caption_orientation) {
        if (const auto at_centre = sky_directions({w / 2.0, h / 2.0})) {
            // The position angle of the picture's up direction, east of north: north lies that
            // far west of up (east for a negative angle).
            const auto [north, east] = *at_centre;
            const double up = std::atan2(-east.y, -north.y) / degree;
            std::string text = std::abs(up) < 0.05 ? std::string("North up")
                                                   : "North " + fixed_text(std::abs(up), 1) + "° " +
                                                         (up > 0.0 ? "west" : "east") + " of up";
            if (solution.mirrored()) {
                text += ", mirrored";
            }
            outcome.orientation = text;
            data.push_back(text);
        }
    }
    if (settings.caption_date) {
        if (const auto date = keyword_text(metadata, "DATE-OBS"); date && date->size() >= 10) {
            data.push_back(date->substr(0, 10));
        }
    }
    if (settings.caption_optics) {
        std::string optics;
        if (const auto telescope = keyword_text(metadata, "TELESCOP");
            telescope && !telescope->empty()) {
            optics = *telescope;
        }
        if (const auto focal = keyword_number(metadata, "FOCALLEN"); focal && *focal > 0.0) {
            optics += (optics.empty() ? "" : ", ") + fixed_text(*focal, 0) + " mm";
        }
        if (const auto camera = keyword_text(metadata, "INSTRUME"); camera && !camera->empty()) {
            optics += (optics.empty() ? "" : ", ") + *camera;
        }
        if (!optics.empty()) {
            data.push_back(optics);
        }
    }
    if (settings.caption_exposure) {
        const auto [total, each, frames] = caption_exposure(metadata);
        if (total) {
            if (frames && each) {
                data.push_back(duration_text(*total) + " (" + fixed_text(*frames, 0) + " × " +
                               duration_text(*each) + ")");
            } else {
                data.push_back(duration_text(*total));
            }
        }
    }
    if (!settings.photographer.empty()) {
        data.push_back("© " + settings.photographer);
    }

    const double shorter_degrees = std::min(field_w, field_h);
    std::vector<Shown> shown = shown_objects(solution, objects, settings, w, h);
    outcome.in_field = shown.size();

    // The borders of the constellations: each edge of their outlines, a circle or a parallel of
    // B1875, followed in steps of about twelve pixels at J2000, as the border lies on the sky.
    std::vector<std::vector<Point>> border_lines;
    if (settings.constellation_borders && !settings.constellations.empty() && scale > 0.0) {
        const double step = std::clamp(scale * 12.0 / 3600.0, 0.002, 0.5);
        const auto near_picture = [&](Point p) {
            return p.x > -0.5 * w && p.x < 1.5 * w && p.y > -0.5 * h && p.y < 1.5 * h;
        };
        for (const auto& piece : border_edges(settings.constellations, step)) {
            std::vector<Point> run;
            const auto flush = [&] {
                if (run.size() >= 2 && std::any_of(run.begin(), run.end(), [&](Point p) {
                        return p.x >= 0.0 && p.x <= w && p.y >= 0.0 && p.y <= h;
                    })) {
                    border_lines.push_back(run);
                }
                run.clear();
            };
            for (const SkyPosition& position : piece) {
                const auto pixel = solution.sky_to_pixel(position);
                if (!pixel || !near_picture({pixel->x, pixel->y})) {
                    flush();
                    continue;
                }
                const Point q{pixel->x, pixel->y};
                if (!run.empty() && std::hypot(q.x - run.back().x, q.y - run.back().y) > 0.25 * w) {
                    flush();
                }
                run.push_back(q);
            }
            flush();
        }
    }
    outcome.borders = !border_lines.empty();
    // The figure lines of the constellations: the arcs between their stars near the picture,
    // shortened at the stars and clipped at the frame when they are painted.
    const std::vector<FigureRun> figure_lines =
        settings.constellation_lines
            ? figure_runs(solution, objects, settings.figures, width, height)
            : std::vector<FigureRun>{};

    if (settings.style == Style::poster) {
        Outcome poster;
        if (draw_poster(source, &image, solution, settings, shown, border_lines, figure_lines,
                        poster, context)) {
            return poster;
        }
        // Too small for the margins: drawn quietly.
        outcome.fell_back = true;
    }
    if (&image != &source) {
        image = source;
    }
    Ink ink(width, height, halo_radius);
    Cells cells(image, std::max(2.0, em / 6.0));
    const std::size_t count = label_count(settings.density);
    // Stars take at most a third of the labels when deep-sky objects are shown too.
    std::size_t stars_left = settings.deep_sky ? std::max<std::size_t>(count / 3, 2) : count;
    // Few takes only the notable objects; where a field has fewer than three, the most important
    // others make up three.
    const bool few = settings.density == Density::few;
    const auto notable_count = static_cast<std::size_t>(
        std::count_if(shown.begin(), shown.end(), [](const Shown& s) { return s.notable; }));
    std::size_t fillers = notable_count >= 3 ? 0 : 3 - notable_count;
    std::vector<Shown> chosen;
    for (Shown& item : shown) {
        if (chosen.size() >= count) {
            break;
        }
        if (few && !item.notable) {
            if (fillers == 0) {
                continue;
            }
            --fillers;
        }
        if (item.object->kind == SkyObjectKind::star) {
            if (stars_left == 0) {
                continue;
            }
            --stars_left;
        }
        chosen.push_back(std::move(item));
    }
    const auto settle_merged = [&] {
        for (Shown& item : chosen) {
            if (item.merged_into != nullptr &&
                std::none_of(chosen.begin(), chosen.end(), [&](const Shown& other) {
                    return other.object == item.merged_into;
                })) {
                item.merged_into = nullptr;
            }
        }
    };
    settle_merged();

    // --- Markers' shapes -------------------------------------------------------------------------
    // Each marker in the shape of its kind. Markers of one family (bright nebulae, open clusters,
    // dark nebulae) of comparable size (the smaller box at least 0.15 of the larger) that overlap
    // by more than a quarter of the smaller box become one joint marker around both, led by the
    // more important, with one label for all. Then, of every two markers, the lines of the
    // larger give way where they run into the smaller (grown by 0.6 em): lines never meet or
    // cross, so that no two markers read as one, and a marker inside another stays its own.
    // Objects kept apart: their joint marker found no place for its label, so each is tried on
    // its own.
    std::set<const SkyObject*> apart;
    const auto shape = [&](std::vector<Shown> items) {
        for (Shown& item : items) {
            item.joined.clear();
            item.joined_objects.clear();
            if (chart) {
                build_chart_marker(item, em, settings.marker_scale);
            } else {
                build_marker(item, em, settings.marker_scale);
            }
        }
        std::vector<std::size_t> leader(items.size());
        std::iota(leader.begin(), leader.end(), std::size_t{0});
        const auto root = [&](std::size_t i) {
            while (leader[i] != i) {
                i = leader[i];
            }
            return i;
        };
        for (std::size_t i = 0; i < items.size(); ++i) {
            for (std::size_t j = i + 1; j < items.size(); ++j) {
                const Shown& a = items[i];
                const Shown& b = items[j];
                const int family = joining_family(a.object->kind);
                if (family == 0 || family != joining_family(b.object->kind) || a.too_large ||
                    b.too_large || a.hull.size() < 3 || b.hull.size() < 3 ||
                    apart.count(a.object) != 0 || apart.count(b.object) != 0) {
                    continue;
                }
                // Two objects known by names of their own are two objects.
                if (!a.name.empty() && !b.name.empty() && fold(a.name) != fold(b.name)) {
                    continue;
                }
                const Box ba = bounds(a.hull);
                const Box bb = bounds(b.hull);
                const Box common{std::max(ba.left, bb.left), std::max(ba.top, bb.top),
                                 std::min(ba.right, bb.right), std::min(ba.bottom, bb.bottom)};
                const double smaller = std::min(ba.area(), bb.area());
                const double larger = std::max(ba.area(), bb.area());
                if (common.width() > 0.0 && common.height() > 0.0 &&
                    common.area() > 0.25 * smaller && smaller >= 0.15 * larger) {
                    const std::size_t ri = root(i);
                    const std::size_t rj = root(j);
                    if (ri != rj) {
                        // The more important (earlier) leads.
                        leader[std::max(ri, rj)] = std::min(ri, rj);
                    }
                }
            }
        }
        std::vector<Box> joint(items.size());
        std::vector<bool> leads(items.size(), false);
        for (std::size_t i = 0; i < items.size(); ++i) {
            const std::size_t r = root(i);
            if (r == i) {
                continue;
            }
            if (!leads[r]) {
                leads[r] = true;
                joint[r] = bounds(items[r].hull);
            }
            const Box b = bounds(items[i].hull);
            joint[r] = {std::min(joint[r].left, b.left), std::min(joint[r].top, b.top),
                        std::max(joint[r].right, b.right), std::max(joint[r].bottom, b.bottom)};
            items[r].joined.push_back(items[i].designation);
            items[r].joined_objects.push_back(items[i].object);
        }
        std::vector<Shown> kept;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (leads[i] && chart) {
                build_chart_joint_marker(items[i], joint[i], em);
            } else if (leads[i]) {
                build_joint_marker(items[i], joint[i], em);
            }
            if (root(i) == i) {
                kept.push_back(std::move(items[i]));
            }
        }
        // The lines of the larger marker give way to the smaller.
        const std::vector<Shown> uncut = kept;
        for (std::size_t a = 0; a < kept.size(); ++a) {
            for (std::size_t b = 0; b < uncut.size(); ++b) {
                const Shown& small = uncut[b];
                if (a == b || kept[a].too_large || small.too_large || uncut[a].hull.size() < 3 ||
                    small.hull.size() < 3) {
                    continue;
                }
                const double area_a = bounds(uncut[a].hull).area();
                const double area_b = bounds(small.hull).area();
                if (area_a < area_b || (area_a == area_b && a < b)) {
                    continue;
                }
                const Box reach = bounds(small.hull).grown(0.6 * em);
                const Box own = bounds(uncut[a].hull).grown(line_width);
                if (reach.right < own.left || own.right < reach.left || reach.bottom < own.top ||
                    own.bottom < reach.top) {
                    continue;
                }
                cut_lines(kept[a], small.hull, 0.6 * em, 0.3 * em, 0.1 * em);
            }
        }
        return kept;
    };
    std::vector<Shown> pool = std::move(chosen);
    chosen = shape(pool);
    settle_merged();

    // --- Reserved areas: caption, compass, scale bar -------------------------------------------
    const double frame = 0.3 * em;
    cells.take({0, 0, w, frame}, Cells::edge);
    cells.take({0, h - frame, w, h}, Cells::edge);
    cells.take({0, 0, frame, h}, Cells::edge);
    cells.take({w - frame, 0, w, h}, Cells::edge);

    // The title: the most important object with a label (estimated here from the most
    // important deep-sky object, chosen after the labels are placed).
    const auto title_of = [&](const Shown& item) {
        std::string text = item.designation;
        if (!item.name.empty() && item.name != item.designation) {
            text += " · " + item.name;
        }
        return text;
    };
    const auto fallback_title = [&] {
        return "Field at " + hours_text(centre.ra, 60.0) + " " +
               signed_degrees_text(centre.dec, 60.0);
    };
    std::string title_estimate = settings.caption_title;
    if (title_estimate.empty()) {
        const auto lead = std::find_if(chosen.begin(), chosen.end(), [](const Shown& item) {
            return item.object->kind != SkyObjectKind::star;
        });
        title_estimate = lead != chosen.end() ? title_of(*lead) : fallback_title();
    }
    // The legend: the kinds of the markers that are shown, the figure lines and the border of
    // constellations where they are drawn; only where it tells at least two apart.
    std::vector<LegendEntry> legend_kinds;
    const auto collect_legend = [&](bool reserve) {
        legend_kinds.clear();
        if (!settings.legend) {
            return;
        }
        std::set<SkyObjectKind> kinds;
        for (const Shown& item : chosen) {
            if (!item.too_large) {
                kinds.insert(chart ? chart_kind(item.object->kind) : item.object->kind);
                // Without a caption, reserve room for separate kinds in case a joint
                // marker splits when its label finds no place.
                if (reserve) {
                    for (const SkyObject* joined : item.joined_objects) {
                        kinds.insert(chart ? chart_kind(joined->kind) : joined->kind);
                    }
                }
            }
        }
        legend_kinds.assign(kinds.begin(), kinds.end());
        if (!figure_lines.empty()) {
            legend_kinds.emplace_back(LegendLine::figure);
        }
        if (!border_lines.empty()) {
            legend_kinds.emplace_back(LegendLine::border);
        }
        if (legend_kinds.size() < 2) {
            legend_kinds.clear();
        }
    };
    const auto legend_label = [chart](const LegendEntry& entry) {
        if (const auto* line = std::get_if<LegendLine>(&entry)) {
            return std::string(*line == LegendLine::figure ? "Constellation line"
                                                           : "Constellation border");
        }
        const SkyObjectKind kind = std::get<SkyObjectKind>(entry);
        if (chart && kind == SkyObjectKind::emission_nebula) {
            return std::string("Bright nebula");
        }
        return std::string(sky_object_kind_label(kind));
    };
    const bool caption = settings.caption != CaptionPlace::off;
    collect_legend(!caption);
    const double legend_size = 0.75 * em;
    const double legend_symbol_width = 1.4 * em;
    const double legend_gap = 0.4 * em;
    const double legend_row = 1.15 * em;
    double legend_column_width = 0.0;
    for (const auto& kind : legend_kinds) {
        legend_column_width = std::max(
            legend_column_width, legend_symbol_width + legend_gap +
                                     text_width(legend_label(kind), Face::regular, legend_size));
    }
    legend_column_width += 0.8 * em;

    const double pad = 0.6 * em;
    std::size_t legend_rows = 0;
    std::size_t legend_columns = 0;
    const auto legend_shape = [&](std::size_t rows) {
        legend_rows = std::min(rows, legend_kinds.size());
        legend_columns =
            legend_rows == 0 ? 0 : (legend_kinds.size() + legend_rows - 1) / legend_rows;
    };
    std::vector<std::string> data_lines;
    // The credit line, broken between words where it is wider than the room: it grows with
    // every catalogue the picture uses.
    const std::string credit = settings.credit_line ? settings.credit : std::string();
    std::vector<std::string> credit_lines;
    const auto wrap_credit = [&](double available) {
        credit_lines.clear();
        std::string current;
        std::size_t from = 0;
        while (from < credit.size()) {
            std::size_t end = credit.find(' ', from);
            end = end == std::string::npos ? credit.size() : end;
            const std::string word = credit.substr(from, end - from);
            from = end + 1;
            if (word.empty()) {
                continue;
            }
            const std::string attempt = current.empty() ? word : current + " " + word;
            if (!current.empty() && text_width(attempt, Face::regular, credit_size) > available) {
                credit_lines.push_back(current);
                current = word;
            } else {
                current = attempt;
            }
        }
        if (!current.empty()) {
            credit_lines.push_back(current);
        }
    };
    const auto wrap = [&](double available) {
        wrap_credit(available);
        data_lines.clear();
        std::string current;
        for (const std::string& item : data) {
            const std::string attempt = current.empty() ? item : current + "  ·  " + item;
            if (!current.empty() && text_width(attempt, Face::regular, data_size) > available) {
                data_lines.push_back(current);
                current = item;
            } else {
                current = attempt;
            }
        }
        if (!current.empty()) {
            data_lines.push_back(current);
        }
    };
    const auto text_height = [&](std::size_t title_lines) {
        return title_size * 1.25 * static_cast<double>(title_lines) +
               static_cast<double>(data_lines.size()) * data_size * 1.35 +
               (credit_lines.empty()
                    ? 0.0
                    : credit_size * (1.5 + 1.25 * static_cast<double>(credit_lines.size() - 1)));
    };
    // The footprints of the five most important objects, weighted 5 to 1.
    std::vector<const std::vector<Point>*> leading;
    for (const Shown& item : chosen) {
        const std::vector<Point>& footprint = item.too_large ? item.extent : item.hull;
        if (footprint.size() >= 3) {
            leading.push_back(&footprint);
        }
        if (leading.size() == 5) {
            break;
        }
    }
    const auto covered = [&](const Box& box) {
        double sum = 0.0;
        for (std::size_t k = 0; k < leading.size(); ++k) {
            sum += static_cast<double>(5 - k) * polygon_area(clipped_polygon(*leading[k], box));
        }
        return sum;
    };
    Box caption_box{};
    CaptionLayout layout = CaptionLayout::none;
    std::size_t title_lines = 1;
    double band_height = 0.0;
    if (caption) {
        // Find the legend's shape that leaves the caption room: rows up to that of the caption.
        const double caption_width_total = w - 2.0 * pad;
        legend_shape(3);
        double legend_width = static_cast<double>(legend_columns) * legend_column_width;
        if (legend_width > 0.55 * caption_width_total) {
            legend_shape(legend_kinds.size());
            legend_width = std::min(legend_width, legend_column_width);
        }
        wrap(caption_width_total - legend_width - pad);
        band_height = std::max(text_height(1), static_cast<double>(legend_rows) * legend_row) +
                      2.0 * pad * 0.75;
        // At the bottom or the top, whichever covers less of the most important objects; on a
        // tie at the bottom.
        const Box bottom_band{0.0, h - band_height, w, h};
        const Box top_band{0.0, 0.0, w, band_height};
        const double at_bottom = covered(bottom_band);
        const double at_top = covered(top_band);
        layout = at_top < at_bottom * (1.0 - 1e-9) ? CaptionLayout::top : CaptionLayout::bottom;
        caption_box = layout == CaptionLayout::top ? top_band : bottom_band;
        // Both would cut more than a tenth of the main object: a compact block in a corner.
        if (!leading.empty()) {
            const double whole = polygon_area(clipped_polygon(*leading[0], {0.0, 0.0, w, h}));
            const auto cut = [&](const Box& band) {
                return polygon_area(clipped_polygon(*leading[0], band)) / whole;
            };
            if (whole > 0.0 && cut(bottom_band) > 0.1 && cut(top_band) > 0.1) {
                layout = CaptionLayout::corner;
            }
        }
        if (layout == CaptionLayout::corner) {
            const double block_width = 0.4 * w;
            const double inner = block_width - 2.0 * pad;
            wrap(inner);
            title_lines = text_width(title_estimate, Face::medium, title_size) > inner ? 2 : 1;
            legend_columns =
                legend_kinds.empty()
                    ? 0
                    : std::clamp<std::size_t>(static_cast<std::size_t>(inner / legend_column_width),
                                              1, legend_kinds.size());
            legend_rows = legend_columns == 0
                              ? 0
                              : (legend_kinds.size() + legend_columns - 1) / legend_columns;
            const double block_height =
                text_height(title_lines) +
                (legend_rows == 0 ? 0.0
                                  : 0.3 * em + static_cast<double>(legend_rows) * legend_row) +
                2.0 * pad * 0.75;
            // The free corner of the darkest sky: not where the compass or the scale bar go,
            // and covering as little of the most important objects as can be.
            std::vector<Box> corners{{0.0, 0.0, block_width, block_height},
                                     {w - block_width, h - block_height, w, h}};
            if (!settings.scale_bar) {
                corners.push_back({0.0, h - block_height, block_width, h});
            }
            if (!settings.compass) {
                corners.push_back({w - block_width, 0.0, w, block_height});
            }
            double best = std::numeric_limits<double>::infinity();
            for (const Box& corner : corners) {
                const double cost = 10.0 * covered(corner) / std::max(corner.area(), 1.0) +
                                    cells.brightness(corner);
                if (cost < best) {
                    best = cost;
                    caption_box = corner;
                }
            }
        }
        cells.take(caption_box, Cells::reserved);
    }
    outcome.caption = layout;
    outcome.caption_box = {caption_box.left, caption_box.top, caption_box.right,
                           caption_box.bottom};
    const bool band = settings.caption == CaptionPlace::band &&
                      (layout == CaptionLayout::bottom || layout == CaptionLayout::top);
    // The part of the picture the band leaves.
    const double area_top = layout == CaptionLayout::top ? caption_box.bottom : 0.0;
    const double area_bottom = layout == CaptionLayout::bottom ? caption_box.top : h;
    if (band) {
        ink.marker_top = area_top;
        ink.marker_bottom = area_bottom;
    }
    // Objects under the caption are not shown, and their kinds leave the legend.
    const auto fit_legend = [&] {
        collect_legend(false);
        if (layout == CaptionLayout::corner) {
            legend_rows = legend_columns == 0 || legend_kinds.empty()
                              ? 0
                              : (legend_kinds.size() + legend_columns - 1) / legend_columns;
        } else {
            legend_shape(std::min(legend_rows, legend_kinds.size()));
        }
    };
    if (caption) {
        const auto under_caption = [&](const Shown& item) {
            return item.centre.x >= caption_box.left && item.centre.x <= caption_box.right &&
                   item.centre.y >= caption_box.top && item.centre.y <= caption_box.bottom;
        };
        std::erase_if(pool, under_caption);
        chosen = shape(pool);
        settle_merged();
    } else if (!legend_kinds.empty()) {
        legend_shape(legend_kinds.size());
        cells.take({w - margin - static_cast<double>(legend_columns) * legend_column_width,
                    h - margin - static_cast<double>(legend_rows) * legend_row, w, h},
                   Cells::reserved);
    }
    // Without a caption the credit line stands at the bottom left, the scale bar above it.
    if (!caption) {
        wrap_credit(0.6 * w);
    }
    const double credit_room =
        !caption && !credit.empty()
            ? 1.1 * em + static_cast<double>(credit_lines.size() - 1) * credit_size * 1.25
            : 0.0;
    if (credit_room > 0.0) {
        cells.take({0.0, h - margin - credit_room, 0.6 * w + margin, h}, Cells::reserved);
    }

    if (settings.scale_bar && scale > 0.0) {
        static constexpr std::array<double, 22> bar_steps{
            1,   2,    5,    10,   15,   20,    30,    60,    120,   300,   600,
            900, 1200, 1800, 3600, 7200, 10800, 18000, 36000, 54000, 72000, 108000};
        const double target = w / 6.0 * scale; // arcseconds
        double value = bar_steps.front();
        for (const double step : bar_steps) {
            if (step <= target) {
                value = step;
            }
        }
        const double length = value / scale;
        const double y = area_bottom - margin - 0.4 * em - credit_room;
        const double x = margin + 0.4 * em;
        const double tick = 0.35 * em;
        ink.stroke({{x, y - tick}, {x, y}, {x + length, y}, {x + length, y - tick}}, false,
                   line_width * 1.2, label_colour);
        outcome.scale_bar = bar_text(value);
        TextLine line = lay_out(outcome.scale_bar, Face::regular, 0.75 * em);
        const Point at{x + length / 2.0 - line.width / 2.0, y - tick - 0.25 * em};
        ink.text(line, at, label_colour);
        cells.take(
            {x - 0.6 * em, at.y - line.cap_height - 0.6 * em, x + length + 0.6 * em, y + 0.6 * em},
            Cells::reserved);
    }

    // The compass's place, kept free of grid labels: its arrows may point anywhere.
    const double compass_length = 2.4 * em;
    const double compass_reach = compass_length + 1.3 * em;
    const Point compass_centre{w - frame - compass_reach, area_top + frame + compass_reach};
    if (settings.compass) {
        cells.take({compass_centre.x - compass_reach, compass_centre.y - compass_reach,
                    compass_centre.x + compass_reach, compass_centre.y + compass_reach},
                   Cells::reserved);
    }

    // --- The coordinate grid --------------------------------------------------------------------
    Path grid_path;
    if (settings.grid && scale > 0.0) {
        static constexpr std::array<double, 22> dec_steps{
            1,   2,    5,    10,   15,   20,    30,    60,    120,   300,   600,
            900, 1200, 1800, 3600, 7200, 10800, 18000, 36000, 54000, 72000, 108000};
        static constexpr std::array<double, 23> ra_steps{
            1,   2,    5,    10,   15,   20,    30,    60,    120,   240,   300,  600,
            900, 1200, 1800, 3600, 7200, 10800, 14400, 21600, 28800, 43200, 86400};
        // The largest round step that gives at least four lines across the shorter side.
        const double dec_step =
            settings.grid_spacing > 0.0
                ? settings.grid_spacing * 60.0
                : nice_step(shorter_degrees * 3600.0 / 4.0, dec_steps); // arcseconds
        const double cos_dec = std::max(std::cos(centre.dec * degree), 0.02);
        const double ra_step = nice_step(dec_step / 15.0 / cos_dec, ra_steps); // seconds of time
        const double radius = solution.field_radius(width, height) * 1.05;
        const double dec_low = std::max(-90.0, centre.dec - radius);
        const double dec_high = std::min(90.0, centre.dec + radius);
        const bool pole = dec_high >= 90.0 || dec_low <= -90.0;
        const double max_abs = std::max(std::abs(dec_low), std::abs(dec_high));
        const double ra_half =
            pole ? 180.0 : std::min(180.0, radius / std::max(std::cos(max_abs * degree), 0.01));
        const double ra_low = pole ? 0.0 : centre.ra - ra_half;
        const double ra_high = pole ? 360.0 : centre.ra + ra_half;
        const double jump = std::max(w, h) * 0.5;
        const Box inner{0.0, area_top, w, area_bottom};
        const double grid_label = 0.8 * em;
        std::vector<std::pair<TextLine, Point>> grid_labels;
        // A value at the left or right edge stands above its line, at the top or the bottom to
        // the right of it, so that the line never runs through its own value.
        const auto place_grid_label = [&](const std::vector<EdgeCrossing>& found,
                                          const std::string& text, std::array<int, 4> order) {
            for (const int edge : order) {
                for (const EdgeCrossing& crossing : found) {
                    if (crossing.edge != edge) {
                        continue;
                    }
                    TextLine line = lay_out(text, Face::regular, grid_label);
                    const double tw = line.width;
                    const double th = line.cap_height;
                    const double inset = 0.45 * em;
                    const double off = 0.2 * em;
                    double x = crossing.at.x + off;
                    double y = crossing.at.y - off; // baseline
                    if (edge == 0) {
                        y = area_top + inset + th;
                    } else if (edge == 2) {
                        y = area_bottom - inset;
                    } else if (edge == 3) {
                        x = inset;
                    } else {
                        x = w - inset - tw;
                    }
                    x = std::clamp(x, inset, w - inset - tw);
                    y = std::clamp(y, area_top + inset + th, area_bottom - inset);
                    const Box box{x - 0.15 * em, y - th - 0.15 * em, x + tw + 0.15 * em,
                                  y + 0.15 * em};
                    if (!cells.free(box, Cells::label | Cells::reserved, false)) {
                        continue;
                    }
                    cells.take(box, Cells::label);
                    // Object labels keep a little apart, so that the two never read as one.
                    cells.take(box.grown(0.4 * em), Cells::spaced);
                    grid_labels.emplace_back(std::move(line), Point{x, y});
                    return;
                }
            }
        };
        // Lines of constant declination.
        const double dec_step_degrees = dec_step / 3600.0;
        const double first_dec = std::ceil(dec_low / dec_step_degrees) * dec_step_degrees;
        for (double dec = first_dec; dec <= dec_high + 1e-9; dec += dec_step_degrees) {
            if (std::abs(dec) >= 90.0 - 1e-9) {
                continue;
            }
            for (auto& piece : trace(solution, false, dec, ra_low, ra_high, 400, jump)) {
                place_grid_label(crossings(piece, inner), signed_degrees_text(dec, dec_step),
                                 {3, 1, 0, 2});
                grid_path.add(stroke_path(piece, std::max(0.8, 0.045 * em), false, false));
            }
        }
        // Lines of constant right ascension.
        const double ra_step_degrees = ra_step / 240.0;
        const double first_ra = std::ceil(ra_low / ra_step_degrees) * ra_step_degrees;
        for (double ra = first_ra; ra < ra_high - 1e-9 || (!pole && ra <= ra_high + 1e-9);
             ra += ra_step_degrees) {
            const double normal = std::fmod(std::fmod(ra, 360.0) + 360.0, 360.0);
            for (auto& piece : trace(solution, true, normal, std::max(dec_low, -89.9),
                                     std::min(dec_high, 89.9), 400, jump)) {
                place_grid_label(crossings(piece, inner), hours_text(normal, ra_step),
                                 {0, 2, 1, 3});
                grid_path.add(stroke_path(piece, std::max(0.8, 0.045 * em), false, false));
            }
        }
        for (auto& [line, at] : grid_labels) {
            ink.text(line, at, grid_label_colour);
        }
    }

    // --- Compass --------------------------------------------------------------------------------
    if (settings.compass) {
        const double length = compass_length;
        const Point c = compass_centre;
        if (const auto directions = sky_directions(c)) {
            const auto [north, east] = *directions;
            outcome.north = north;
            outcome.east = east;
            const Point n_end{c.x + north.x * length, c.y + north.y * length};
            const Point e_end{c.x + east.x * length * 0.7, c.y + east.y * length * 0.7};
            ink.stroke({c, n_end}, false, line_width * 1.2, label_colour);
            ink.stroke({c, e_end}, false, line_width * 1.2, label_colour);
            // The arrowhead of north.
            const double head = 0.45 * em;
            const Point side{-north.y, north.x};
            const std::vector<Point> arrow{
                {n_end.x + north.x * head * 0.6, n_end.y + north.y * head * 0.6},
                {n_end.x - north.x * head * 0.4 + side.x * head * 0.45,
                 n_end.y - north.y * head * 0.4 + side.y * head * 0.45},
                {n_end.x - north.x * head * 0.4 - side.x * head * 0.45,
                 n_end.y - north.y * head * 0.4 - side.y * head * 0.45}};
            ink.stroke(arrow, true, line_width, label_colour);
            Path head_path;
            head_path.add(arrow);
            ink.lines.emplace_back(head_path, label_colour);
            const auto letter = [&](const char* text, Point end, Point dir) {
                TextLine line = lay_out(text, Face::medium, 0.8 * em);
                const Point at{end.x + dir.x * 0.75 * em - line.width / 2.0,
                               end.y + dir.y * 0.75 * em + line.cap_height / 2.0};
                ink.text(line, at, label_colour);
            };
            letter("N", n_end, north);
            letter("E", e_end, east);
        }
    }
    // --- Markers and labels ---------------------------------------------------------------------
    // A marker and its label live together: an object whose label finds no free place is left
    // out, marker and all, and the labels are placed again without it, so that its marker's room
    // goes to the others; after the fourth and last placement what finds no place still goes, with
    // the stars that share its label. Every object left out is named in the outcome.
    const auto joint_designation = [](const Shown& item) {
        std::string text = item.designation;
        const std::size_t space = item.designation.rfind(' ');
        const std::string prefix =
            space == std::string::npos ? std::string() : item.designation.substr(0, space + 1);
        for (std::size_t k = 0; k < item.joined.size(); ++k) {
            if (k == 3) {
                text += " +" + std::to_string(item.joined.size() - 3);
                break;
            }
            const std::string& other = item.joined[k];
            text += ", " +
                    (!prefix.empty() && other.size() > prefix.size() && other.rfind(prefix, 0) == 0
                         ? other.substr(prefix.size())
                         : other);
        }
        return text;
    };
    // The other designations of an object, where asked for: three at most, not the one shown.
    const auto others_of = [&](const Shown& item) {
        std::string text;
        if (!settings.other_designations) {
            return text;
        }
        std::vector<std::string> all{item.object->designation};
        all.insert(all.end(), item.object->other_designations.begin(),
                   item.object->other_designations.end());
        int shown_others = 0;
        for (const std::string& d : all) {
            if (d == item.designation || d.rfind("HR ", 0) == 0 || shown_others == 3) {
                continue;
            }
            text += (text.empty() ? "" : ", ") + d;
            ++shown_others;
        }
        return text;
    };
    const Cells before_markers = cells;
    static const std::array<Point, 8> directions{{{0.7071, -0.7071},
                                                  {-0.7071, -0.7071},
                                                  {-0.7071, 0.7071},
                                                  {0.7071, 0.7071},
                                                  {1.0, 0.0},
                                                  {0.0, -1.0},
                                                  {-1.0, 0.0},
                                                  {0.0, 1.0}}};
    const double gap = 0.3 * em;
    const double pad_box = 0.12 * em;
    std::vector<std::optional<Candidate>> placed;
    std::vector<LabelText> texts;
    for (int pass = 0;; ++pass) {
        if (pass > 0) {
            cells = before_markers;
        }
        for (Shown& item : chosen) {
            for (std::size_t k = 0; k < item.marker_lines.size(); ++k) {
                cells.take_line(item.marker_lines[k], item.marker_closed[k], Cells::marker);
            }
        }

        // The label texts. A common name that two labelled objects within 12 em share is
        // printed once, under the brighter.
        for (Shown& item : chosen) {
            item.show_name = true;
        }
        for (std::size_t i = 0; i < chosen.size(); ++i) {
            for (std::size_t j = i + 1; j < chosen.size(); ++j) {
                Shown& a = chosen[i];
                Shown& b = chosen[j];
                if (a.name.empty() || fold(a.name) != fold(b.name) || a.merged_into != nullptr ||
                    b.merged_into != nullptr ||
                    std::hypot(a.centre.x - b.centre.x, a.centre.y - b.centre.y) >= 12.0 * em) {
                    continue;
                }
                const double ma = magnitude_or(*a.object, 99.0);
                const double mb = magnitude_or(*b.object, 99.0);
                (mb < ma ? a : b).show_name = false; // on a tie the less important
            }
        }
        for (Shown& item : chosen) {
            const SkyObject& o = *item.object;
            const std::string name = item.show_name ? item.name : std::string();
            const Colour type = !settings.colour_by_type ? label_colour
                                : chart                  ? warm_white
                                                         : kind_colour(o.kind);
            const std::string others = others_of(item);
            item.line2.clear();
            item.tracking1 = 0.0;
            item.opacity1 = 1.0;
            if (item.too_large) {
                // A region label: the name in spaced capitals, the designation below.
                const bool named = !name.empty() && settings.name_rule != NameRule::designation;
                item.line1 = named ? capitals(name) : joint_designation(item);
                item.face1 = Face::medium;
                item.size1 = 1.2;
                item.tracking1 = 0.15;
                item.colour1 = white;
                item.opacity1 = 0.85;
                if (named && settings.name_rule != NameRule::name) {
                    item.line2 = joint_designation(item) + (others.empty() ? "" : " · " + others);
                    item.face2 = Face::medium;
                    item.size2 = 0.8;
                    item.colour2 = type;
                }
            } else if (o.kind == SkyObjectKind::star) {
                const bool by_name = !name.empty() && settings.name_rule != NameRule::designation;
                item.line1 = by_name ? name : item.designation;
                item.face1 = by_name ? Face::serif_italic : Face::regular;
                item.size1 = 0.9;
                item.colour1 = label_colour;
                if (by_name && settings.name_rule == NameRule::name_and_designation) {
                    item.line2 = item.designation;
                    item.face2 = Face::regular;
                    item.size2 = 0.75;
                    item.colour2 = name_colour;
                }
            } else {
                // Messier, Caldwell and named objects in Medium; the other NGC and IC objects a
                // step smaller in Regular.
                const Face face = item.notable ? Face::medium : Face::regular;
                const double size = item.notable ? 1.0 : 0.88;
                const Colour colour = settings.colour_by_type
                                          ? type
                                          : (item.notable ? label_colour : minor_label_colour);
                item.line1 = joint_designation(item) + (others.empty() ? "" : " · " + others);
                item.face1 = face;
                item.size1 = size;
                item.colour1 = colour;
                if (settings.name_rule == NameRule::name_and_designation && !name.empty()) {
                    item.line2 = name;
                    item.face2 = Face::serif_italic;
                    item.size2 = 0.85;
                    item.colour2 = name_colour;
                } else if (settings.name_rule == NameRule::name && !name.empty()) {
                    item.line1 = name;
                    item.face1 = Face::serif_italic;
                    item.colour1 = label_colour;
                }
            }
            if (chart) {
                // Chart's text stays warm white, which reads on a coloured nebula as on the
                // dark sky; its kind is told by the symbol and a small mark of its colour.
                item.colour1 = item.too_large ? item.colour1 : warm_white;
                item.colour2 = warm_white;
                const bool marked =
                    settings.colour_by_type && !item.too_large && o.kind != SkyObjectKind::star;
                item.mark = marked ? 0.2 * item.size1 : 0.0;
                item.mark_colour = chart_colour(o.kind);
            }
        }

        // The labels, in the order of importance.
        placed.assign(chosen.size(), std::nullopt);
        texts.assign(chosen.size(), LabelText{});
        for (std::size_t index = 0; index < chosen.size(); ++index) {
            Shown& item = chosen[index];
            if (item.merged_into != nullptr) {
                continue; // the nebula's label names it
            }
            const LabelText text = label_text(item, em);
            texts[index] = text;
            const double bw = text.width + 2.0 * pad_box;
            const double bh = text.height + 2.0 * pad_box;
            // Unambiguous: nearer to its own marker than to any other by 0.3 em; with a leader,
            // or as a region label, clear of other markers.
            const auto associated = [&](const Box& box, bool leader) {
                const double own =
                    item.too_large || leader ? 0.0 : outline_distance(box, item.hull);
                const double need = item.too_large ? 1.0 * em : leader ? 0.45 * em : own + 0.3 * em;
                for (std::size_t k = 0; k < chosen.size(); ++k) {
                    const Shown& other = chosen[k];
                    if (k == index || other.too_large || other.hull.size() < 3 ||
                        box_distance(box, bounds(other.hull)) >= need) {
                        continue;
                    }
                    if (outline_distance(box, other.hull) < need) {
                        return false;
                    }
                }
                return true;
            };
            std::optional<Candidate> best;
            const auto consider = [&](Candidate candidate) {
                if (candidate.box.left < frame || candidate.box.top < area_top + frame ||
                    candidate.box.right > w - frame || candidate.box.bottom > area_bottom - frame) {
                    return;
                }
                if (item.too_large && point_box_distance(item.centre, candidate.box) < 3.0 * em) {
                    return; // a region label never covers the middle of its object
                }
                if (!cells.free(candidate.box, Cells::label | Cells::marker | Cells::reserved |
                                                   Cells::edge | Cells::spaced)) {
                    return;
                }
                if (candidate.leader &&
                    !cells.line_free(candidate.leader_from, candidate.leader_to,
                                     Cells::label | Cells::reserved | Cells::edge)) {
                    return;
                }
                if (candidate.leader) {
                    // Nor does a leader cross another marker's line, past its own marker.
                    const Point a = candidate.leader_from;
                    const Point b = candidate.leader_to;
                    const double length = std::hypot(b.x - a.x, b.y - a.y);
                    const double skip = 0.4 * em;
                    if (length > skip && !cells.line_free({a.x + (b.x - a.x) * skip / length,
                                                           a.y + (b.y - a.y) * skip / length},
                                                          b, Cells::marker)) {
                        return;
                    }
                }
                if (!associated(candidate.box, candidate.leader)) {
                    return;
                }
                // A label stands at a line of its marker as drawn, not where its lines gave way
                // to another marker; a leader starts at one.
                if (!item.too_large && !item.marker_lines.empty()) {
                    const double reach =
                        candidate.leader
                            ? lines_distance(Box{candidate.leader_from.x, candidate.leader_from.y,
                                                 candidate.leader_from.x, candidate.leader_from.y},
                                             item.marker_lines, item.marker_closed) -
                                  0.5 * em
                            : lines_distance(candidate.box, item.marker_lines, item.marker_closed) -
                                  outline_distance(candidate.box, item.hull) - 1.0 * em;
                    if (reach > 0.0) {
                        return;
                    }
                }
                candidate.cost += 6.0 * cells.brightness(candidate.box);
                if (!best || candidate.cost < best->cost) {
                    best = candidate;
                }
            };
            const std::vector<Point>& around = item.too_large ? item.extent : item.hull;
            for (std::size_t rank = 0; rank < directions.size(); ++rank) {
                const Point d = directions[rank];
                const Point s = support(around, d);
                const Point at{s.x + d.x * gap, s.y + d.y * gap};
                consider({box_at(at, d, bw, bh), static_cast<double>(rank) * 0.35, false, {}, {}});
            }
            if (item.too_large) {
                // Inside the extent, at least 0.6 of the way out, where the picture is darkest;
                // nearer the middle where it is alike.
                for (std::size_t k = 0; k < item.extent.size(); k += 3) {
                    for (const double f : {0.6, 0.75, 0.9}) {
                        const Point p{item.centre.x + f * (item.extent[k].x - item.centre.x),
                                      item.centre.y + f * (item.extent[k].y - item.centre.y)};
                        consider({box_at(p, {0.0, 0.0}, bw, bh), 2.5 + 1.5 * f, false, {}, {}});
                    }
                }
                if (!best) {
                    // An extent far beyond the picture: anywhere free, away from the middle.
                    for (const double distance : {3.5, 5.0, 7.0, 9.0, 12.0}) {
                        for (int k = 0; k < 16; ++k) {
                            const double angle =
                                -std::numbers::pi / 4.0 + k * std::numbers::pi / 8.0;
                            const Point at{item.centre.x + std::cos(angle) * distance * em,
                                           item.centre.y + std::sin(angle) * distance * em};
                            consider({box_at(at, {0.0, 0.0}, bw, bh),
                                      5.0 + 0.3 * distance,
                                      false,
                                      {},
                                      {}});
                        }
                    }
                }
            } else {
                // Inside a large marker, under its top edge.
                const Box hull_box = bounds(item.hull);
                if (hull_box.width() > 3.0 * bw && hull_box.height() > 4.0 * bh) {
                    const Point top = support(item.hull, {0.0, -1.0});
                    consider({box_at({top.x, top.y + 1.2 * gap}, {0.0, 1.0}, bw, bh),
                              1.0,
                              false,
                              {},
                              {}});
                    const Point bottom = support(item.hull, {0.0, 1.0});
                    consider({box_at({bottom.x, bottom.y - 1.2 * gap}, {0.0, -1.0}, bw, bh),
                              1.5,
                              false,
                              {},
                              {}});
                }
            }
            if (!best && !item.too_large) {
                // Further away, with a leader.
                for (const double distance : {1.5, 2.5, 4.0, 6.0}) {
                    for (int k = 0; k < 16; ++k) {
                        const double angle = -std::numbers::pi / 4.0 + k * std::numbers::pi / 8.0;
                        const Point d{std::cos(angle), std::sin(angle)};
                        const Point s = support(item.hull, d);
                        const Point at{s.x + d.x * distance * em, s.y + d.y * distance * em};
                        Candidate candidate;
                        candidate.box = box_at(at, d, bw, bh);
                        candidate.leader = true;
                        candidate.leader_from = {s.x + d.x * 0.25 * em, s.y + d.y * 0.25 * em};
                        candidate.leader_to = nearest_on_box(candidate.box.grown(-pad_box * 0.5),
                                                             candidate.leader_from);
                        candidate.cost = 4.0 + distance + 0.05 * k;
                        consider(candidate);
                    }
                    if (best) {
                        break;
                    }
                }
            }
            if (!best) {
                continue;
            }
            cells.take(best->box, Cells::label);
            cells.take(best->box.grown(0.6 * em), Cells::spaced);
            if (best->leader) {
                cells.take_line({best->leader_from, best->leader_to}, false, Cells::label);
            }
            placed[index] = best;
        }

        // What found no place is left out; the objects of a joint marker are first tried apart.
        const bool last = pass == 3;
        std::set<const SkyObject*> left_out;
        bool parted = false;
        for (std::size_t index = 0; index < chosen.size(); ++index) {
            const Shown& item = chosen[index];
            if (placed[index] || item.merged_into != nullptr) {
                continue;
            }
            if (!last && !item.joined_objects.empty()) {
                apart.insert(item.object);
                apart.insert(item.joined_objects.begin(), item.joined_objects.end());
                parted = true;
                continue;
            }
            left_out.insert(item.object);
            outcome.dropped.push_back(item.too_large ? joint_designation(item) : item.line1);
        }
        // A star that shares the label of its nebula keeps it only where that label stands near
        // the star; else the star's marker would stand without a label, so it gets its own.
        bool freed = false;
        for (std::size_t index = 0; index < chosen.size() && !last; ++index) {
            const Shown& item = chosen[index];
            if (item.merged_into == nullptr) {
                continue;
            }
            for (std::size_t host = 0; host < chosen.size(); ++host) {
                if (chosen[host].object != item.merged_into || !placed[host]) {
                    continue;
                }
                const Box star{item.centre.x, item.centre.y, item.centre.x, item.centre.y};
                if (box_distance(placed[host]->box, star) > 6.0 * em) {
                    for (Shown& unshaped : pool) {
                        if (unshaped.object == item.object) {
                            unshaped.merged_into = nullptr;
                            freed = true;
                        }
                    }
                }
            }
        }
        if (left_out.empty() && !parted && !freed) {
            break;
        }
        if (last) {
            std::vector<Shown> kept;
            std::vector<std::optional<Candidate>> kept_placed;
            std::vector<LabelText> kept_texts;
            for (std::size_t index = 0; index < chosen.size(); ++index) {
                const Shown& item = chosen[index];
                if (left_out.count(item.object) != 0 ||
                    (item.merged_into != nullptr && left_out.count(item.merged_into) != 0)) {
                    continue;
                }
                kept.push_back(std::move(chosen[index]));
                kept_placed.push_back(placed[index]);
                kept_texts.push_back(texts[index]);
            }
            chosen = std::move(kept);
            placed = std::move(kept_placed);
            texts = std::move(kept_texts);
            break;
        }
        // The objects a left-out joint marker stood for go with it.
        for (const Shown& item : chosen) {
            if (left_out.count(item.object) != 0) {
                left_out.insert(item.joined_objects.begin(), item.joined_objects.end());
            }
        }
        std::erase_if(pool, [&](const Shown& item) { return left_out.count(item.object) != 0; });
        chosen = shape(pool);
        settle_merged();
    }

    // --- Constellations' names
    // -------------------------------------------------------------------- Last, so that they give
    // way to every label: each constellation of the picture named once, in wide-spaced capitals, at
    // the free place inside it nearest the middle of its part of the picture, where it covers no
    // label, marker or star and the sky is dark.
    if (settings.constellation_names && !settings.constellations.empty()) {
        const std::vector<ConstellationOutline>& outlines = settings.constellations;
        const double step = 1.5 * em;
        std::vector<std::vector<Point>> inside(outlines.size());
        const auto outline_at = [&](Point p) -> std::optional<std::size_t> {
            const SkyPosition sky = solution.pixel_to_sky({p.x, p.y});
            for (std::size_t k = 0; k < outlines.size(); ++k) {
                if (outline_contains(outlines[k], sky)) {
                    return k;
                }
            }
            return std::nullopt;
        };
        for (double y = area_top + frame + step / 2.0; y < area_bottom - frame; y += step) {
            for (double x = frame + step / 2.0; x < w - frame; x += step) {
                if (const auto k = outline_at({x, y})) {
                    inside[*k].push_back({x, y});
                }
            }
        }
        // Whether the box lies wholly in the outline: its edge does, looked at in steps of
        // 0.1 em (no outline has another inside it).
        const auto holds = [&](const ConstellationOutline& outline, const Box& box) {
            const auto in = [&](double x, double y) {
                return outline_contains(outline, solution.pixel_to_sky({x, y}));
            };
            const auto along = std::ceil(box.width() / (0.1 * em));
            const auto down = std::ceil(box.height() / (0.1 * em));
            for (double i = 0.0; i <= along; ++i) {
                const double x = box.left + box.width() * i / along;
                if (!in(x, box.top) || !in(x, box.bottom)) {
                    return false;
                }
            }
            for (double i = 1.0; i < down; ++i) {
                const double y = box.top + box.height() * i / down;
                if (!in(box.left, y) || !in(box.right, y)) {
                    return false;
                }
            }
            return true;
        };
        std::vector<std::size_t> order(outlines.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return inside[a].size() > inside[b].size();
        });
        std::set<std::string> named;
        for (const std::size_t k : order) {
            const std::string name = constellation_name(outlines[k].abbreviation);
            if (inside[k].empty() || name.empty() || named.count(name) != 0) {
                continue;
            }
            TextLine line = lay_out(capitals(name), Face::medium, 0.95 * em, 0.35);
            Point middle{0.0, 0.0};
            for (const Point& p : inside[k]) {
                middle.x += p.x / static_cast<double>(inside[k].size());
                middle.y += p.y / static_cast<double>(inside[k].size());
            }
            std::optional<std::pair<double, Box>> best;
            for (const Point& p : inside[k]) {
                const Box box{
                    p.x - line.width / 2.0 - pad_box, p.y - line.cap_height / 2.0 - pad_box,
                    p.x + line.width / 2.0 + pad_box, p.y + line.cap_height / 2.0 + pad_box};
                if (box.left < frame || box.right > w - frame || box.top < area_top + frame ||
                    box.bottom > area_bottom - frame ||
                    !cells.free(box, Cells::label | Cells::marker | Cells::reserved | Cells::edge |
                                         Cells::spaced)) {
                    continue;
                }
                const double cost =
                    std::hypot(p.x - middle.x, p.y - middle.y) / em + 6.0 * cells.brightness(box);
                if ((!best || cost < best->first) && holds(outlines[k], box)) {
                    best = {cost, box};
                }
            }
            if (!best) {
                continue;
            }
            const Box& box = best->second;
            cells.take(box, Cells::label);
            ink.text(line, {box.left + pad_box, box.bottom - pad_box}, constellation_colour, true,
                     0.75);
            named.insert(name);
            outcome.constellations.push_back(name);
        }
    }

    // --- Drawing the labels and markers
    // -----------------------------------------------------------
    for (std::size_t index = 0; index < chosen.size(); ++index) {
        Shown& item = chosen[index];
        if (!placed[index]) {
            continue;
        }
        const Candidate& best = *placed[index];
        const LabelText& text = texts[index];
        item.labelled = true;
        if (best.leader) {
            ink.stroke({best.leader_from, best.leader_to}, false, 0.8 * line_width, neutral_marker);
        }
        const double x = best.box.left + pad_box;
        const double y = best.box.top + pad_box + text.first_baseline;
        // Lines of a two-line label are aligned on the side away from the marker.
        const bool right_aligned = !item.too_large && best.box.right <= item.centre.x;
        const auto x_of = [&](const TextLine& line) {
            return right_aligned ? best.box.right - pad_box - line.width : x;
        };
        double first_x = x_of(text.first);
        if (item.mark > 0.0) {
            // The mark of the kind's colour before the first line, on its x height.
            const double room = mark_room(item, em);
            if (!right_aligned) {
                first_x += room;
            }
            const Point c{first_x - room + item.mark * em, y - 0.3 * em * item.size1};
            Path dot;
            dot.add(disc(c, item.mark * em));
            Path rim;
            rim.add(disc(c, item.mark * em + halo_radius * 1.6));
            ink.halo.add(fill(rim, width, height));
            ink.lines.emplace_back(std::move(dot), item.mark_colour);
        }
        ink.text(text.first, {first_x, y}, item.colour1, true, item.opacity1);
        if (text.two_lines) {
            ink.text(text.second, {x_of(text.second), y + text.second_offset}, item.colour2);
        }
        outcome.labels.push_back({item.object->designation,
                                  {best.box.left, best.box.top, best.box.right, best.box.bottom},
                                  item.centre,
                                  best.leader,
                                  item.too_large,
                                  best.leader_from,
                                  best.leader_to});
    }
    std::size_t marked = 0;
    for (const Shown& item : chosen) {
        const Colour colour = !settings.colour_by_type ? neutral_marker
                              : chart                  ? chart_colour(item.object->kind)
                                                       : kind_colour(item.object->kind);
        for (std::size_t k = 0; k < item.marker_lines.size(); ++k) {
            ink.stroke(item.marker_lines[k], item.marker_closed[k], line_width * item.line_factor,
                       colour, true, true);
        }
        if (!item.too_large) {
            outcome.markers.push_back({item.object->designation, item.marker_lines, item.joined});
        }
        marked += 1 + item.joined_objects.size();
    }
    outcome.marked = marked;
    outcome.labelled = outcome.labels.size();
    // The legend shows what is left.
    fit_legend();

    // --- Caption and legend ----------------------------------------------------------------------
    std::string title = settings.caption_title;
    if (title.empty()) {
        // The most important object with a label; never one the caption hides.
        const auto lead = std::find_if(chosen.begin(), chosen.end(), [](const Shown& item) {
            return item.object->kind != SkyObjectKind::star && item.labelled;
        });
        title = lead != chosen.end() ? title_of(*lead) : fallback_title();
    }
    outcome.title = title;
    const auto draw_legend = [&](double left, double top) {
        for (std::size_t i = 0; i < legend_kinds.size(); ++i) {
            const std::size_t column = i / legend_rows;
            const std::size_t row = i % legend_rows;
            const double x = left + static_cast<double>(column) * legend_column_width;
            const double y = top + static_cast<double>(row) * legend_row;
            const Point c{x + legend_symbol_width / 2.0, y + legend_row / 2.0};
            if (const auto* kind = std::get_if<SkyObjectKind>(&legend_kinds[i])) {
                const MarkerLines symbol =
                    chart ? chart_legend_symbol(*kind, c, em) : legend_symbol(*kind, c, em);
                const Colour colour = !settings.colour_by_type ? neutral_marker
                                      : chart                  ? chart_colour(*kind)
                                                               : kind_colour(*kind);
                const double factor =
                    chart && *kind == SkyObjectKind::supernova_remnant ? 1.8 : 1.0;
                for (std::size_t k = 0; k < symbol.lines.size(); ++k) {
                    ink.stroke(symbol.lines[k], symbol.closed[k], line_width * factor, colour);
                }
            } else if (std::get<LegendLine>(legend_kinds[i]) == LegendLine::figure) {
                // A piece of figure line between two stars, stopping short of them as in the
                // picture.
                ink.stroke({{c.x - 0.4 * em, c.y}, {c.x + 0.4 * em, c.y}}, false, figure_width,
                           figure_colour, false);
                for (const double side : {-1.0, 1.0}) {
                    ink.stroke(ellipse({c.x + side * 0.62 * em, c.y}, 0.08 * em, 0.08 * em, 0.0),
                               true, std::max(0.8, 0.1 * em), label_colour, false);
                }
            } else {
                // A piece of border, dashed as in the picture.
                for (auto& piece : dashed({{c.x - 0.6 * em, c.y}, {c.x + 0.6 * em, c.y}}, false,
                                          0.3 * em, 0.18 * em)) {
                    ink.stroke(piece, false, std::max(0.8, 0.055 * em), border_colour, false);
                }
            }
            outcome.legend.push_back(legend_label(legend_kinds[i]));
            TextLine line = lay_out(outcome.legend.back(), Face::regular, legend_size);
            ink.text(line,
                     {x + legend_symbol_width + legend_gap,
                      y + legend_row / 2.0 + line.cap_height / 2.0},
                     label_colour, !band);
        }
    };
    if (caption) {
        const double left = caption_box.left + pad;
        const double available =
            layout == CaptionLayout::corner
                ? caption_box.width() - 2.0 * pad
                : caption_box.width() - 2.0 * pad - pad -
                      static_cast<double>(legend_columns) * legend_column_width;
        // A title too long for its room: the designation and the name on two lines where the
        // block has them, else the designation alone.
        std::vector<std::string> title_text{title};
        const std::size_t dot = title.find(" · ");
        if (text_width(title, Face::medium, title_size) > available && dot != std::string::npos) {
            title_text = {title.substr(0, dot)};
            if (title_lines >= 2) {
                title_text.push_back(title.substr(dot + 4));
            }
        }
        double y = caption_box.top + 0.75 * pad;
        for (std::size_t i = 0; i < title_text.size(); ++i) {
            y += i == 0 ? title_size * 0.95 : title_size * 1.25;
            ink.text(lay_out(title_text[i], Face::medium, title_size), {left, y}, label_colour,
                     !band);
        }
        y += title_size * 0.3;
        for (const std::string& line : data_lines) {
            y += data_size * 1.35;
            ink.text(lay_out(line, Face::regular, data_size), {left, y}, name_colour, !band);
        }
        for (std::size_t i = 0; i < credit_lines.size(); ++i) {
            y += credit_size * (i == 0 ? 1.5 : 1.25);
            ink.text(lay_out(credit_lines[i], Face::regular, credit_size), {left, y}, credit_colour,
                     !band);
        }
        if (!legend_kinds.empty() && legend_rows > 0) {
            if (layout == CaptionLayout::corner) {
                const double top =
                    caption_box.top + 0.75 * pad + text_height(title_lines) + 0.3 * em;
                draw_legend(left, top);
            } else {
                draw_legend(w - pad - static_cast<double>(legend_columns) * legend_column_width,
                            caption_box.top + 0.75 * pad);
            }
        }
    } else {
        for (std::size_t i = 0; i < credit_lines.size(); ++i) {
            const double rise =
                static_cast<double>(credit_lines.size() - 1 - i) * credit_size * 1.25;
            ink.text(lay_out(credit_lines[i], Face::regular, credit_size),
                     {margin, h - margin - rise}, credit_colour);
        }
        if (!legend_kinds.empty()) {
            draw_legend(w - margin - static_cast<double>(legend_columns) * legend_column_width,
                        h - margin - static_cast<double>(legend_rows) * legend_row);
        }
    }

    // --- Paint ----------------------------------------------------------------------------------
    if (!grid_path.empty()) {
        paint(image, fill(grid_path, width, height), grid_colour, 0.2);
    }
    if (!border_lines.empty()) {
        Path border_path;
        for (const auto& line : border_lines) {
            for (const auto& piece : dashed(line, false, 0.5 * em, 0.3 * em)) {
                border_path.add(stroke_path(piece, std::max(0.8, 0.055 * em), false, false));
            }
        }
        paint(image, fill(border_path, width, height), border_colour, 0.5);
    }
    if (!figure_lines.empty()) {
        std::vector<DrawnMarker> drawn;
        for (const Shown& item : chosen) {
            if (item.too_large || item.hull.empty()) {
                continue;
            }
            double radius = 0.0;
            for (const Point& p : item.hull) {
                radius = std::max(radius, std::hypot(p.x - item.centre.x, p.y - item.centre.y));
            }
            drawn.push_back({item.centre, radius});
        }
        outcome.figure_lines = finished_figure_lines(figure_lines, drawn, em, settings.marker_scale,
                                                     Box{0.0, 0.0, w, h});
        paint_figure_lines(image, outcome.figure_lines, figure_width, chart ? 0.65 : 0.5);
    }
    if (band && caption_box.height() > 0.0) {
        Path band_path;
        band_path.add(Contour{{caption_box.left, caption_box.top},
                              {caption_box.right, caption_box.top},
                              {caption_box.right, caption_box.bottom},
                              {caption_box.left, caption_box.bottom}});
        paint(image, fill(band_path, width, height), band_colour, 0.92);
        // A hairline along the band's edge towards the picture.
        const double hairline = std::max(1.0, 0.06 * em);
        const double edge =
            layout == CaptionLayout::bottom ? caption_box.top : caption_box.bottom - hairline;
        Path line_path;
        line_path.add(
            Contour{{0.0, edge}, {w, edge}, {w, edge + hairline}, {0.0, edge + hairline}});
        paint(image, fill(line_path, width, height), white, 0.18);
    }
    paint(image, ink.halo.coverage(), halo_colour, halo_opacity);
    for (const auto& [path, colour] : ink.lines) {
        paint(image, fill(path, width, height), colour, 1.0);
    }
    for (const TextPiece& piece : ink.texts) {
        paint(image, fill(moved(piece.line.outline, piece.origin.x, piece.origin.y), width, height),
              piece.colour, piece.opacity);
    }
    return outcome;
}

} // namespace starbench::detail::annotation
