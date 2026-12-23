// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the seam lines of Join Fields (JoinSeam::seam_line, starbench/sky_mosaic.h): fields
// on one grid cut from a truth sky (mosaic_test_support.h), of different star sizes, gains and
// noise, in pairs and in corners of 2 x 2 and 3 x 3, are joined with seam lines and compared with
// the fields and with the feathered mean.
//
// The measure of a star from one field: every pixel of a disc of twice the larger FWHM around
// the star's place equals the same field's pixel (within 1e-6 of its value). The bound of a step:
// every pixel of the mosaic lies within the range of the fields that have data there, since the
// shares and the noise weights are never negative.

#include "mosaic_test_support.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::FieldImage;
using starbench::GridBox;
using starbench::Image;
using starbench::JoinedFields;
using starbench::JoinOptions;
using starbench::JoinSeam;
using starbench::SkyGrid;
using starbench::SkyPosition;
using starbench::test::GridField;
using starbench::test::TruthSky;

namespace {

const SkyPosition sky_centre{83.8, -5.4};
const SkyGrid grid{sky_centre, 2.0, 0.0};

const TruthSky& sky() {
    static const TruthSky truth = starbench::test::truth_sky(sky_centre, 0.3, 1500, 6.0, 21);
    return truth;
}

/// Fewer stars: their discs (of 2 FWHM + 2 pixels and half the band) rarely touch in a chain
/// across a whole overlap, which only a line through the chain could part.
const TruthSky& sparse_sky() {
    static const TruthSky truth = starbench::test::truth_sky(sky_centre, 0.3, 600, 6.0, 23);
    return truth;
}

/// The same stars, wider.
TruthSky wider(const TruthSky& narrow, double fwhm) {
    TruthSky other = narrow;
    other.fwhm = fwhm;
    return other;
}

std::vector<FieldImage> rendered(const std::vector<GridField>& layout,
                                 const std::vector<const TruthSky*>& skies) {
    std::vector<FieldImage> fields;
    for (std::size_t i = 0; i < layout.size(); ++i) {
        fields.push_back(FieldImage{layout[i].name,
                                    std::make_shared<Image>(starbench::test::render_grid_field(
                                        *skies[std::min(i, skies.size() - 1)], grid, layout[i])),
                                    nullptr});
    }
    return fields;
}

/// The value of a field at a pixel of the canvas; NaN outside its box.
float value_of(const FieldImage& field, const GridBox& canvas, std::size_t x, std::size_t y) {
    const auto placement = starbench::sky_grid_placement(
        field.image->metadata(), field.image->width(), field.image->height());
    const GridBox& box = placement->box;
    const std::int64_t gx = canvas.left + static_cast<std::int64_t>(x);
    const std::int64_t gy = canvas.top + static_cast<std::int64_t>(y);
    if (gx < box.left || gx >= box.right() || gy < box.top || gy >= box.bottom()) {
        return std::numeric_limits<float>::quiet_NaN();
    }
    return field.image->plane(0)[static_cast<std::size_t>(gy - box.top) * box.width +
                                 static_cast<std::size_t>(gx - box.left)];
}

/// Of the stars where two fields or more overlap: how many there are and how many come whole
/// from one field (the measure above).
struct Whole {
    std::size_t stars = 0;
    std::size_t whole = 0;
    /// The places of the others on the canvas.
    std::string split;
};

Whole whole_stars(const TruthSky& truth, const JoinedFields& joined,
                  const std::vector<FieldImage>& fields, double fwhm_pixels) {
    const GridBox& canvas = joined.report.canvas;
    const double radius = 2.0 * fwhm_pixels;
    Whole found;
    for (const auto& star : truth.stars) {
        const auto at = grid.solution().sky_to_pixel(star.position);
        if (!at) {
            continue;
        }
        const double x = at->x - static_cast<double>(canvas.left);
        const double y = at->y - static_cast<double>(canvas.top);
        if (x < radius + 1 || y < radius + 1 ||
            x + radius + 1 > static_cast<double>(canvas.width) ||
            y + radius + 1 > static_cast<double>(canvas.height) ||
            joined.coverage.plane(
                0)[static_cast<std::size_t>(y) * canvas.width + static_cast<std::size_t>(x)] <
                2.0F) {
            continue;
        }
        ++found.stars;
        bool from_one = false;
        for (const FieldImage& field : fields) {
            bool same = true;
            for (auto v = static_cast<std::size_t>(y - radius);
                 v <= static_cast<std::size_t>(y + radius) && same; ++v) {
                for (auto u = static_cast<std::size_t>(x - radius);
                     u <= static_cast<std::size_t>(x + radius) && same; ++u) {
                    const double dx = static_cast<double>(u) + 0.5 - x;
                    const double dy = static_cast<double>(v) + 0.5 - y;
                    if (dx * dx + dy * dy > radius * radius) {
                        continue;
                    }
                    const float own = value_of(field, canvas, u, v);
                    const float mosaic = joined.mosaic.plane(0)[v * canvas.width + u];
                    same = std::isfinite(own) && std::abs(mosaic - own) <= 1e-6F * std::abs(own);
                }
            }
            if (same) {
                from_one = true;
                break;
            }
        }
        if (from_one) {
            ++found.whole;
        } else {
            found.split += " (" + std::to_string(x) + ", " + std::to_string(y) + ")";
        }
    }
    return found;
}

/// The largest amount by which a pixel of the mosaic leaves the range of the fields with data
/// there, and whether every pixel that a field covers has a value and a field index of a field
/// with data there.
struct Bound {
    double beyond = 0.0;
    bool holes = false;
    bool wrong_index = false;
};

Bound bound_of(const JoinedFields& joined, const std::vector<FieldImage>& fields) {
    const GridBox& canvas = joined.report.canvas;
    Bound bound;
    for (std::size_t y = 0; y < canvas.height; ++y) {
        for (std::size_t x = 0; x < canvas.width; ++x) {
            double low = std::numeric_limits<double>::infinity();
            double high = -low;
            for (const FieldImage& field : fields) {
                const float v = value_of(field, canvas, x, y);
                if (std::isfinite(v)) {
                    low = std::min(low, static_cast<double>(v));
                    high = std::max(high, static_cast<double>(v));
                }
            }
            const float mosaic = joined.mosaic.plane(0)[y * canvas.width + x];
            if (!(low <= high)) {
                continue;
            }
            if (!std::isfinite(mosaic)) {
                bound.holes = true;
                continue;
            }
            const double m = mosaic;
            bound.beyond = std::max({bound.beyond, low - m, m - high});
            const auto index =
                static_cast<std::size_t>(joined.field_index.plane(0)[y * canvas.width + x]);
            if (index == 0 || index > fields.size() ||
                !std::isfinite(value_of(fields[index - 1], canvas, x, y))) {
                bound.wrong_index = true;
            }
        }
    }
    return bound;
}

/// Whether two images have the same size and samples (NaN equals NaN), their headers aside.
bool same_pixels(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    for (std::size_t c = 0; c < a.channels(); ++c) {
        for (std::size_t i = 0; i < a.plane_size(); ++i) {
            const float x = a.plane(c)[i];
            const float y = b.plane(c)[i];
            if (!((std::isnan(x) && std::isnan(y)) || x == y)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

TEST_CASE("Seam lines: each star comes from one field where the star sizes differ",
          "[sky_mosaic][seam]") {
    // Two fields side by side, overlapping by 150 pixels; stars of 3 pixels in the first, 4.5 in
    // the second.
    std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 300, 400, 150);
    for (GridField& field : layout) {
        field.noise = 0.002;
    }
    const TruthSky soft = wider(sparse_sky(), 9.0);
    const std::vector<FieldImage> fields = rendered(layout, {&sparse_sky(), &soft});
    const JoinedFields seamed =
        starbench::join_fields(fields, JoinOptions{.seam = JoinSeam::seam_line, .maps = true});
    const JoinedFields mean = starbench::join_fields(fields, JoinOptions{.maps = true});
    const Whole in_seam = whole_stars(sparse_sky(), seamed, fields, 4.5);
    const Whole in_mean = whole_stars(sparse_sky(), mean, fields, 4.5);
    CAPTURE(in_seam.stars, in_seam.whole, in_seam.split, in_mean.whole);
    CHECK(in_seam.stars >= 20);
    CHECK(in_seam.whole == in_seam.stars);
    CHECK(in_mean.whole < in_mean.stars / 4);
    // The report: no star in a band, most of the overlap from one field alone.
    REQUIRE(seamed.report.overlaps.size() == 1);
    CHECK(seamed.report.seam == JoinSeam::seam_line);
    CHECK(seamed.report.seam_stars >= 20);
    CHECK(seamed.report.seam_stars_in_band == 0);
    CHECK(seamed.report.overlaps[0].single_share > 0.85);
    CHECK(mean.report.overlaps[0].single_share < 0.01);
    // Coverage and the steps are those of the mean.
    CHECK(same_pixels(seamed.coverage, mean.coverage));
    CHECK(seamed.report.overlaps[0].step == mean.report.overlaps[0].step);
    CHECK(seamed.report.overlaps[0].difference == mean.report.overlaps[0].difference);
    const std::vector<std::string> lines = starbench::join_report_lines(seamed.report);
    CHECK_THAT(lines[0], ContainsSubstring("seam lines with a band of 8 px"));
    CHECK_THAT(lines.back(), ContainsSubstring("% from one field alone, 0 of its stars in a band"));
    bool recorded = false;
    for (const auto& keyword : seamed.mosaic.metadata().keywords) {
        recorded =
            recorded || keyword.comment.find("seam lines with a band of 8 px") != std::string::npos;
    }
    CHECK(recorded);
}

TEST_CASE("Seam lines: in a crowded overlap the line parts chains of stars between them",
          "[sky_mosaic][seam]") {
    // Discs of stars that touch from one side of the overlap to the other: the line must cross
    // the chain, and it does so where the stars lie farthest apart, so nearly every star stays
    // whole.
    std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 300, 240, 100);
    for (GridField& field : layout) {
        field.noise = 0.002;
    }
    const TruthSky soft = wider(sky(), 9.0);
    const std::vector<FieldImage> fields = rendered(layout, {&sky(), &soft});
    const JoinedFields seamed =
        starbench::join_fields(fields, JoinOptions{.seam = JoinSeam::seam_line, .maps = true});
    const Whole in_seam = whole_stars(sky(), seamed, fields, 4.5);
    CAPTURE(in_seam.stars, in_seam.whole, in_seam.split);
    CHECK(in_seam.stars >= 25);
    CHECK(static_cast<double>(in_seam.whole) >= 0.9 * static_cast<double>(in_seam.stars));
    CHECK(seamed.report.seam_stars_in_band * 10 <= seamed.report.seam_stars);
    // The console names for the overlap how many of its stars the band crosses.
    REQUIRE(seamed.report.overlaps.size() == 1);
    CHECK_THAT(starbench::join_report_lines(seamed.report).back(),
               ContainsSubstring(std::to_string(seamed.report.seam_stars_in_band) +
                                 " of its stars in a band"));
}

TEST_CASE("Seam lines: no step beyond the fields, no holes, in corners of 2 x 2 and 3 x 3",
          "[sky_mosaic][seam]") {
    for (const std::size_t side : {2U, 3U}) {
        CAPTURE(side);
        std::vector<GridField> layout = starbench::test::grid_layout(side, side, 220, 180, 70);
        // Different gains, backgrounds and noise: the line has fields to tell apart.
        for (std::size_t i = 0; i < layout.size(); ++i) {
            layout[i].gain = {1.0 + 0.02 * static_cast<double>(i % 3)};
            layout[i].background = {{0.003 * static_cast<double>(i % 2), 0, 0, 0, 0, 0}};
            layout[i].noise = 0.002;
        }
        const std::vector<FieldImage> fields = rendered(layout, {&sky()});
        const JoinedFields seamed =
            starbench::join_fields(fields, JoinOptions{.seam = JoinSeam::seam_line, .maps = true});
        const Bound bound = bound_of(seamed, fields);
        CHECK(bound.beyond < 1e-6);
        CHECK_FALSE(bound.holes);
        CHECK_FALSE(bound.wrong_index);
        // Identical fields without noise give the truth itself, every pixel.
        std::vector<GridField> plain = starbench::test::grid_layout(side, side, 220, 180, 70);
        const std::vector<FieldImage> same = rendered(plain, {&sky()});
        const JoinedFields exact =
            starbench::join_fields(same, JoinOptions{.seam = JoinSeam::seam_line, .maps = true});
        const Image truth = starbench::test::render_on_grid(sky(), grid, exact.report.canvas);
        double largest = 0.0;
        for (std::size_t i = 0; i < truth.plane_size(); ++i) {
            if (exact.coverage.plane(0)[i] > 0.0F) {
                largest = std::max(largest, std::abs(static_cast<double>(exact.mosaic.plane(0)[i] -
                                                                         truth.plane(0)[i])));
            }
        }
        CHECK(largest < 1e-6);
    }
}

TEST_CASE("Seam lines: the noise of the result is the one the report gives", "[sky_mosaic][seam]") {
    // Two flat fields of equal noise, overlapping by 120 pixels: the mean halves the variance
    // in the overlap, a seam line leaves each pixel one field's noise.
    const GridBox first{-200, -100, 280, 200};
    const GridBox second{-40, -100, 280, 200};
    const auto noisy = [&](const GridBox& box, unsigned seed) {
        Image image(box.width, box.height, 1);
        for (std::size_t i = 0; i < image.plane_size(); ++i) {
            image.plane(0)[i] =
                static_cast<float>(0.1 + 0.01 * starbench::test::gaussian_deviate(seed, i));
        }
        starbench::write_sky_grid(image.metadata(), grid, box);
        return std::make_shared<Image>(image);
    };
    const std::vector<FieldImage> fields{FieldImage{"West", noisy(first, 3), nullptr},
                                         FieldImage{"East", noisy(second, 4), nullptr}};
    // The noise of the mosaic over the middle of the overlap, measured.
    const auto measured = [](const JoinedFields& joined) {
        double sum = 0.0;
        double squares = 0.0;
        std::size_t count = 0;
        const GridBox& canvas = joined.report.canvas;
        for (std::size_t y = 20; y + 20 < canvas.height; ++y) {
            for (std::size_t x = 165; x < 235; ++x) {
                const double v = joined.mosaic.plane(0)[y * canvas.width + x];
                sum += v;
                squares += v * v;
                ++count;
            }
        }
        const double mean = sum / static_cast<double>(count);
        return std::sqrt(squares / static_cast<double>(count) - mean * mean);
    };
    const JoinedFields mean = starbench::join_fields(fields, JoinOptions{.feather = 0.0});
    const JoinedFields seamed =
        starbench::join_fields(fields, JoinOptions{.seam = JoinSeam::seam_line});
    CAPTURE(measured(mean), measured(seamed), mean.report.overlaps[0].result_noise[0],
            seamed.report.overlaps[0].result_noise[0]);
    CHECK_THAT(measured(mean), WithinRel(0.01 / std::sqrt(2.0), 0.06));
    CHECK_THAT(mean.report.overlaps[0].result_noise[0], WithinRel(0.01 / std::sqrt(2.0), 0.06));
    // Away from the band a pixel has one field's noise; the band (8 of 120 pixels) a little
    // less.
    CHECK_THAT(measured(seamed), WithinRel(0.01, 0.08));
    CHECK_THAT(seamed.report.overlaps[0].result_noise[0], WithinRel(0.01, 0.06));
    CHECK(seamed.report.overlaps[0].result_noise[0] >
          1.3 * mean.report.overlaps[0].result_noise[0]);
}

TEST_CASE("Seam lines: the process, its default and its help", "[sky_mosaic][seam]") {
    const starbench::Process& join = *starbench::find_process("field_join");
    const starbench::ParameterSet defaults = join.default_parameters();
    CHECK(defaults.choice("seam") == "mean");
    CHECK(starbench::join_options(defaults).seam == JoinSeam::feathered_mean);
    CHECK_THAT(join.declaration().description, ContainsSubstring("sqrt(2) = 1.41 times"));
    const std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 200, 160, 60);
    const std::vector<FieldImage> fields = rendered(layout, {&sky()});
    std::map<std::string, std::shared_ptr<const Image>> held;
    for (const FieldImage& field : fields) {
        held.emplace(field.name, field.image);
    }
    ExecutionContext context;
    context.images = [&held](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = held.find(std::string(name));
        return found == held.end() ? nullptr : found->second;
    };
    starbench::ParameterSet parameters = defaults;
    const std::vector<std::string> names{"Field 1", "Field 2"};
    parameters.set(std::string(starbench::fields_parameter), starbench::field_names_text(names));
    parameters.set("seam", std::string("seam_line"));
    Image joined = *fields[0].image;
    join.apply(joined, parameters, context);
    const JoinedFields expected =
        starbench::join_fields(fields, JoinOptions{.seam = JoinSeam::seam_line});
    CHECK(same_pixels(joined, expected.mosaic));
    // The memory a seam line takes is counted.
    const GridBox canvas{0, 0, 1000, 1000};
    CHECK(starbench::join_memory(canvas, 1, false, 200.0, JoinSeam::seam_line) >
          starbench::join_memory(canvas, 1, false, 200.0));
}
