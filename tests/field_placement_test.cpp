// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the refinement of the placement of the fields of a mosaic (starbench/field_placement.h
// and the placement of Reproject to Sky Grid): fields cut from a truth sky
// (mosaic_test_support.h) whose headers carry solutions with known errors (a shift, a rotation,
// a scale, a distortion left out) are refined from the stars of their overlaps; afterwards the
// pairs of every overlap agree within a fraction of a pixel, the stars of the joined mosaic are
// single (their width that of the truth), and the distances agree with those Match Fields
// reports for the same overlaps.

#include "mosaic_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/field_matching.h>
#include <starbench/field_placement.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/sky_mosaic.h>
#include <starbench/star_measurement.h>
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
#include <numbers>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::FieldImage;
using starbench::FieldPlacement;
using starbench::GridBox;
using starbench::Image;
using starbench::ParameterSet;
using starbench::PlacementGauge;
using starbench::PlacementModel;
using starbench::PlacementOptions;
using starbench::PlacementScatter;
using starbench::Process;
using starbench::SkyGrid;
using starbench::SkyPosition;
using starbench::test::FieldCut;
using starbench::test::TruthSky;

namespace {

const SkyPosition sky_centre{83.8, -5.4};

const Process& reprojection() { return *starbench::find_process("sky_grid_reprojection"); }

/// The sky of the tests: stars of 6 arcseconds, about one in 400 pixels of 2 arcseconds, some 50
/// in each overlap of fields of 320 x 240 pixels that overlap by 30 %.
const TruthSky& sky() {
    static const TruthSky truth = starbench::test::truth_sky(sky_centre, 0.35, 3000, 6.0, 11);
    return truth;
}

/// Moves the solution in the field's header: the field's content stays where it is on the sky,
/// so that the header now puts it east by east_pixels and north by north_pixels (pixels of 2
/// arcseconds), turned by turn degrees and scaled by scale about the reference pixel; without
/// its distortion if asked.
void misplace(Image& field, double east_pixels, double north_pixels, double turn = 0.0,
              double scale = 1.0, bool drop_distortion = false) {
    auto solution = *starbench::read_world_coordinates(field.metadata()).solution;
    solution.reference =
        starbench::offset_position(solution.reference, 90.0, east_pixels * 2.0 / 3600.0);
    solution.reference =
        starbench::offset_position(solution.reference, 0.0, north_pixels * 2.0 / 3600.0);
    const double a = turn * std::numbers::pi / 180.0;
    const auto& m = solution.matrix;
    solution.matrix = {scale * (std::cos(a) * m[0] - std::sin(a) * m[2]),
                       scale * (std::cos(a) * m[1] - std::sin(a) * m[3]),
                       scale * (std::sin(a) * m[0] + std::cos(a) * m[2]),
                       scale * (std::sin(a) * m[1] + std::cos(a) * m[3])};
    if (drop_distortion) {
        solution.distortion = {};
    }
    starbench::write_world_coordinates(field.metadata(), solution);
}

std::vector<FieldImage> field_images(const std::vector<Image>& fields,
                                     const std::vector<FieldCut>& cuts) {
    std::vector<FieldImage> images;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        images.push_back(FieldImage{cuts[i].name, std::make_shared<Image>(fields[i]), nullptr});
    }
    return images;
}

std::vector<Image> rendered(const std::vector<FieldCut>& cuts) {
    std::vector<Image> fields;
    for (const FieldCut& cut : cuts) {
        fields.push_back(starbench::test::render_field(sky(), cut));
    }
    return fields;
}

SkyGrid grid_of(const std::vector<Image>& fields, const std::vector<FieldCut>& cuts) {
    std::vector<starbench::FieldOutline> outlines;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        outlines.push_back(starbench::field_outline(cuts[i].name, fields[i].metadata(),
                                                    fields[i].width(), fields[i].height()));
    }
    return starbench::plan_sky_grid(outlines, starbench::GridOrientation::north_up).grid;
}

/// The fields on the grid with their corrections (none where null).
std::vector<FieldImage> placed(const std::vector<Image>& fields, const std::vector<FieldCut>& cuts,
                               const SkyGrid& grid, const FieldPlacement* placement) {
    std::vector<FieldImage> images;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        starbench::ReprojectionOptions options;
        if (placement != nullptr && !placement->corrections[i].none()) {
            options.correction = placement->corrections[i];
        }
        images.push_back(FieldImage{cuts[i].name,
                                    std::make_shared<Image>(starbench::reproject_to_sky_grid(
                                        fields[i], cuts[i].name, grid, options)),
                                    nullptr});
    }
    return images;
}

/// The image with its samples without data set to its median, for measure_stars.
Image filled(const Image& image) {
    Image result = image;
    std::vector<float> known;
    for (const float value : image.plane(0)) {
        if (std::isfinite(value)) {
            known.push_back(value);
        }
    }
    std::nth_element(known.begin(), known.begin() + static_cast<std::ptrdiff_t>(known.size() / 2),
                     known.end());
    const float level = known.empty() ? 0.0F : known[known.size() / 2];
    for (float& value : result.plane(0)) {
        if (!std::isfinite(value)) {
            value = level;
        }
    }
    return result;
}

/// The largest share by which the FWHM of a star in an overlap of the joined mosaic exceeds that
/// of the same star in the truth on the grid (both fitted by measure_stars), over the stars of
/// the truth that lie where two fields or more cover a window of 4 FWHM and three pixels beyond
/// (the reach of Lanczos-3, which sees fewer samples next to the edge of a field's data); and
/// how many there are, and how many of them the mosaic lacks (none found within 2.5 pixels, the
/// mean of the corrections moving the mosaic by up to a pixel). A star doubled by fields that
/// disagree is wider.
struct Widening {
    double largest = 0.0;
    std::size_t stars = 0;
    std::size_t missing = 0;
    /// Where the widest lies on the canvas.
    double x = 0.0;
    double y = 0.0;
};

Widening widening(const std::vector<FieldImage>& fields, const SkyGrid& grid) {
    const starbench::JoinedFields joined =
        starbench::join_fields(fields, starbench::JoinOptions{.feather = 0.0, .maps = true});
    const GridBox& box = joined.report.canvas;
    const Image truth = starbench::test::render_on_grid(sky(), grid, box);
    const starbench::StarMeasurement in_truth = starbench::measure_stars(truth);
    const starbench::StarMeasurement in_mosaic = starbench::measure_stars(filled(joined.mosaic));
    const auto margin = static_cast<std::int64_t>(std::ceil(2.0 * sky().fwhm / grid.scale)) + 3;
    Widening found;
    for (const starbench::MeasuredStar& star : in_truth.stars) {
        if (star.saturated || star.crowded || star.edge) {
            continue;
        }
        const auto cx = static_cast<std::int64_t>(star.x);
        const auto cy = static_cast<std::int64_t>(star.y);
        bool inside = cx >= margin && cy >= margin &&
                      cx + margin < static_cast<std::int64_t>(box.width) &&
                      cy + margin < static_cast<std::int64_t>(box.height);
        for (std::int64_t v = cy - margin; v <= cy + margin && inside; ++v) {
            for (std::int64_t u = cx - margin; u <= cx + margin && inside; ++u) {
                inside =
                    joined.coverage.plane(
                        0)[static_cast<std::size_t>(v) * box.width + static_cast<std::size_t>(u)] >=
                    2.0F;
            }
        }
        if (!inside) {
            continue;
        }
        double share = std::numeric_limits<double>::quiet_NaN();
        for (const starbench::MeasuredStar& other : in_mosaic.stars) {
            if (std::hypot(other.x - star.x, other.y - star.y) < 2.5) {
                share = other.fwhm / star.fwhm - 1.0;
                break;
            }
        }
        if (std::isnan(share)) {
            ++found.missing;
            continue;
        }
        if (share > found.largest) {
            found.largest = share;
            found.x = star.x;
            found.y = star.y;
        }
        ++found.stars;
    }
    return found;
}

ExecutionContext with_images(const std::map<std::string, Image>& images) {
    auto held = std::make_shared<std::map<std::string, std::shared_ptr<const Image>>>();
    for (const auto& [name, image] : images) {
        held->emplace(name, std::make_shared<const Image>(image));
    }
    ExecutionContext context;
    context.images = [held](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = held->find(std::string(name));
        return found == held->end() ? nullptr : found->second;
    };
    return context;
}

std::string names_text(const std::vector<FieldCut>& cuts) {
    std::vector<std::string> names;
    for (const FieldCut& cut : cuts) {
        names.push_back(cut.name);
    }
    return starbench::field_names_text(names);
}

/// Whether two images have the same size and bit-identical samples (NaN equals NaN); their
/// headers aside, which a document keeps apart.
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

std::vector<FieldCut> two_by_two() {
    return starbench::test::layout(sky_centre, 2, 2, 0.3, 2.0, 0.0, false, 320, 240);
}

} // namespace

TEST_CASE("Placement: solutions with known errors are refined until the stars agree",
          "[sky_mosaic][placement]") {
    const std::vector<FieldCut> cuts = two_by_two();
    std::vector<Image> fields = rendered(cuts);
    const SkyGrid grid = grid_of(fields, cuts);
    const Widening exact = widening(placed(fields, cuts, grid, nullptr), grid);
    // Field 2 shifted, Field 3 turned, Field 4 scaled; Field 1 as it is. All below half a
    // FWHM (3 pixels), so that Match Fields pairs the stars as well.
    misplace(fields[1], 0.8, -0.5);
    misplace(fields[2], 0.0, 0.0, 0.15);
    misplace(fields[3], 0.0, 0.0, 0.0, 1.003);
    const std::vector<FieldImage> given = field_images(fields, cuts);
    const Widening doubled = widening(placed(fields, cuts, grid, nullptr), grid);

    const FieldPlacement placement = starbench::refine_placement(given, grid, {});
    const auto& report = placement.report;
    REQUIRE(report.fields.size() == 4);
    REQUIRE(report.groups == 1);
    std::size_t measured = 0;
    for (const auto& overlap : report.overlaps) {
        if (overlap.pairs < starbench::placement_pair_minimum) {
            continue;
        }
        ++measured;
        CAPTURE(overlap.first, overlap.second, overlap.pairs, overlap.rms_before,
                overlap.rms_after);
        CHECK(overlap.rms_after < 0.06);
        CHECK(overlap.rms_after < overlap.rms_before);
        CHECK_THAT(overlap.rms_after_arcsec, WithinAbs(overlap.rms_after * grid.scale, 1e-12));
        CHECK_FALSE(overlap.disagrees);
    }
    CHECK(measured >= 4);
    for (const auto& field : report.fields) {
        CAPTURE(field.name, field.pairs, field.error_x, field.error_y);
        CHECK(field.pairs >= 20);
        CHECK(field.error_x > 0.0);
        CHECK(field.error_x < 0.05);
        CHECK_FALSE(field.slope_x_held);
        CHECK_FALSE(field.slope_y_held);
    }
    // The mean gauge: the shifts at the centres average to none.
    double mean_x = 0.0;
    for (const auto& correction : placement.corrections) {
        mean_x += correction.x[0];
    }
    CHECK_THAT(mean_x / 4.0, WithinAbs(0.0, 1e-6));

    // Joined, the stars of the overlaps are single again: as wide as the truth's.
    const std::vector<FieldImage> refined = placed(fields, cuts, grid, &placement);
    const Widening single = widening(refined, grid);
    CAPTURE(exact.largest, doubled.largest, single.largest, single.stars, single.x, single.y,
            exact.missing, single.missing);
    std::string report_text;
    for (const std::string& line : starbench::placement_report_lines(report)) {
        report_text += line + "\n";
    }
    CAPTURE(report_text);
    CHECK(single.stars >= 10);
    // The refined fields are resampled at fractions of a pixel, which Lanczos-3 widens a star of
    // 3 pixels by about 1 %; the fields aligned with the grid are not resampled at all.
    CHECK(doubled.largest > 0.05);
    CHECK(single.largest < 0.02);
    // measure_stars passes over a faint star now and then, in any of the mosaics.
    CHECK(single.missing <= exact.missing + 1);
    CHECK(single.stars >= 100);

    // The report: a line for the solve, one per field and one per overlap.
    const std::vector<std::string> lines = starbench::placement_report_lines(report);
    REQUIRE(lines.size() == 1 + report.fields.size() + report.overlaps.size());
    CHECK_THAT(lines[0], ContainsSubstring("affine model"));
    CHECK_THAT(lines[2], ContainsSubstring("Field 2: moved by"));
    CHECK_THAT(lines[5], ContainsSubstring("arcsec) apart before"));

    // The text of the corrections reads back exactly.
    const std::string text = starbench::placement_solution_text(grid, placement.corrections);
    std::string problem;
    const auto recorded = starbench::parse_placement_solution(text, problem);
    REQUIRE(recorded);
    CHECK(recorded->grid == grid);
    CHECK(recorded->corrections == placement.corrections);
    CHECK_FALSE(starbench::parse_placement_solution("field 1 2 3 4 Field", problem));
    CHECK_THAT(problem, ContainsSubstring("begin with their grid"));
}

TEST_CASE("Placement: the distances are those Match Fields reports", "[sky_mosaic][placement]") {
    // Shifts only, so that the distance is the same over any of the stars of an overlap, which
    // Match Fields measures with its wider annulus.
    const std::vector<FieldCut> cuts = two_by_two();
    std::vector<Image> fields = rendered(cuts);
    const SkyGrid grid = grid_of(fields, cuts);
    misplace(fields[1], 0.8, -0.5);
    misplace(fields[2], -0.4, 0.6);
    misplace(fields[3], 0.3, 0.7);
    const FieldPlacement placement =
        starbench::refine_placement(field_images(fields, cuts), grid, {});
    const starbench::FieldMatch before =
        starbench::match_fields(placed(fields, cuts, grid, nullptr), starbench::MatchOptions{});
    const starbench::FieldMatch after =
        starbench::match_fields(placed(fields, cuts, grid, &placement), starbench::MatchOptions{});
    std::size_t compared = 0;
    for (const auto& overlap : placement.report.overlaps) {
        for (std::size_t k = 0; k < before.report.overlaps.size(); ++k) {
            const auto& matched_before = before.report.overlaps[k];
            if (matched_before.first != overlap.first || matched_before.second != overlap.second ||
                overlap.pairs < 10 || matched_before.stars < 10) {
                continue;
            }
            const auto& matched_after = after.report.overlaps[k];
            CAPTURE(overlap.first, overlap.second, overlap.rms_before, matched_before.star_offset,
                    overlap.rms_after, matched_after.star_offset);
            CHECK_THAT(overlap.rms_before, WithinAbs(matched_before.star_offset, 0.03));
            CHECK_THAT(overlap.rms_after, WithinAbs(matched_after.star_offset, 0.03));
            ++compared;
        }
    }
    CHECK(compared >= 4);
}

TEST_CASE("Placement: the models, a distortion left out and the reference gauge",
          "[sky_mosaic][placement]") {
    // Three by three fields; the middle one rendered with a distortion its header leaves out.
    std::vector<FieldCut> cuts =
        starbench::test::layout(sky_centre, 3, 3, 0.3, 2.0, 0.0, false, 320, 240);
    cuts[4].distortion = 1.2;
    std::vector<Image> fields = rendered(cuts);
    const SkyGrid grid = grid_of(fields, cuts);
    misplace(fields[4], 0.0, 0.0, 0.0, 1.0, true);
    misplace(fields[0], 0.6, 0.3);
    const std::vector<FieldImage> given = field_images(fields, cuts);
    const auto worst_of = [&](const FieldPlacement& placement) {
        double worst = 0.0;
        for (const auto& overlap : placement.report.overlaps) {
            if (overlap.pairs >= 10 && (overlap.first == 4 || overlap.second == 4)) {
                worst = std::max(worst, overlap.rms_after);
            }
        }
        return worst;
    };
    const FieldPlacement shift =
        starbench::refine_placement(given, grid, PlacementOptions{.model = PlacementModel::shift});
    const FieldPlacement affine = starbench::refine_placement(given, grid, PlacementOptions{});
    const FieldPlacement second = starbench::refine_placement(
        given, grid, PlacementOptions{.model = PlacementModel::second_degree});
    CAPTURE(worst_of(shift), worst_of(affine), worst_of(second));
    CHECK(worst_of(second) < 0.6 * worst_of(affine));
    CHECK(worst_of(second) < 0.15);
    CHECK(worst_of(affine) <= worst_of(shift) + 1e-9);
    // The middle field has stars on every side: its curvature is free; a corner field's
    // overlaps lie on two sides only, which still pins its slopes (the bottom overlap spans the
    // field) but not every curvature.
    CHECK_FALSE(second.report.fields[4].curvature_held);
    CHECK(second.report.fields[0].curvature_held);
    for (const auto& correction : shift.corrections) {
        for (std::size_t t = 1; t < 6; ++t) {
            CHECK(correction.x[t] == 0.0);
            CHECK(correction.y[t] == 0.0);
        }
    }

    // The reference gauge: the field with the most pairs keeps its solution, the middle one.
    const FieldPlacement referenced = starbench::refine_placement(
        given, grid, PlacementOptions{.gauge = PlacementGauge::most_connected});
    CHECK(referenced.report.fields[4].reference);
    CHECK(referenced.corrections[4].none());
    CHECK(referenced.report.fields[4].error_x == 0.0);
    std::size_t references = 0;
    for (const auto& field : referenced.report.fields) {
        references += field.reference ? 1U : 0U;
    }
    CHECK(references == 1);
    // Both gauges bring the stars together alike.
    for (std::size_t o = 0; o < affine.report.overlaps.size(); ++o) {
        CHECK_THAT(referenced.report.overlaps[o].rms_after,
                   WithinAbs(affine.report.overlaps[o].rms_after, 0.02));
    }
}

TEST_CASE("Placement: the mean of the curvature stays 0 for fields of 20000 pixels",
          "[sky_mosaic][placement]") {
    // Two fields 20000 pixels wide and 120 high, one above the other, with 150 stars along
    // their overlap; the solution of the first leaves out a distortion.
    TruthSky wide;
    wide.centre = sky_centre;
    wide.fwhm = 6.0;
    const starbench::WorldCoordinates place = starbench::SkyGrid{sky_centre, 2.0, 0.0}.solution();
    for (int k = 0; k < 150; ++k) {
        const double x = -9800.0 + 131.0 * static_cast<double>(k);
        const double y = static_cast<double>((k * 7) % 11) - 5.0;
        wide.stars.push_back({place.pixel_to_sky({x, y}), 0.3 + 0.01 * ((k * 13) % 40)});
    }
    std::vector<FieldCut> cuts(2);
    std::vector<Image> fields;
    for (std::size_t k = 0; k < 2; ++k) {
        cuts[k].name = "Field " + std::to_string(k + 1);
        cuts[k].centre = place.pixel_to_sky({0.0, k == 0 ? -25.0 : 25.0});
        cuts[k].width = 20000;
        cuts[k].height = 120;
        cuts[k].noise = 0.002;
        cuts[k].seed = static_cast<unsigned>(k + 1);
        cuts[k].distortion = k == 0 ? 3.0 : 0.0;
        fields.push_back(starbench::test::render_field(wide, cuts[k]));
    }
    misplace(fields[0], 0.3, 0.0, 0.0, 1.0, true);
    PlacementOptions options;
    options.model = PlacementModel::second_degree;
    options.gauge = PlacementGauge::mean;
    const FieldPlacement placement = starbench::refine_placement(
        field_images(fields, cuts), SkyGrid{sky_centre, 2.0, 0.0}, options);
    REQUIRE(placement.corrections.size() == 2);
    CAPTURE(placement.report.fields[0].pairs);
    const auto& first = placement.corrections[0];
    const auto& second = placement.corrections[1];
    CAPTURE(first.x[0], first.x[1], first.x[3], second.x[0], second.x[1], second.x[3]);
    CHECK(std::abs(first.x[3]) > 0.1);
    CHECK_THAT(first.x[3] + second.x[3], WithinAbs(0.0, 1e-4));
    CHECK_THAT(first.x[1] + second.x[1], WithinAbs(0.0, 1e-4));
    CHECK_THAT(first.x[0] + second.x[0], WithinAbs(0.0, 1e-4));
}

TEST_CASE("Placement: a pair is measured by the scatter in both directions",
          "[sky_mosaic][placement]") {
    // Two fields without noise, whose stars agree far better than 0.05 pixel; the second sees one
    // star of the overlap 0.28 pixel further north. That is more than 4.685 times the least
    // scatter along one axis (0.23 pixel) and less than sqrt(2) times as much (0.33 pixel).
    const std::vector<FieldCut> cuts =
        starbench::test::layout(sky_centre, 2, 1, 0.3, 2.0, 0.0, false, 320, 240);
    TruthSky other = sky();
    const auto middle =
        std::min_element(other.stars.begin(), other.stars.end(), [](const auto& a, const auto& b) {
            // Bright ones near the centre first: they are surely measured.
            const auto rank = [](const auto& star) {
                return starbench::angular_distance(star.position, sky_centre) +
                       (star.peak < 0.4 ? 10.0 : 0.0);
            };
            return rank(a) < rank(b);
        });
    middle->position = starbench::offset_position(middle->position, 0.0, 0.28 * 2.0 / 3600.0);
    const std::vector<Image> fields{starbench::test::render_field(sky(), cuts[0]),
                                    starbench::test::render_field(other, cuts[1])};
    const SkyGrid grid = grid_of(fields, cuts);
    const FieldPlacement placement =
        starbench::refine_placement(field_images(fields, cuts), grid, {});
    REQUIRE(placement.report.overlaps.size() == 1);
    CAPTURE(placement.report.scatter, placement.report.overlaps[0].pairs);
    CHECK(placement.report.scatter < 0.05);
    CHECK(placement.report.overlaps[0].rejected == 0);
    // By the scatter along one axis it is left out.
    const FieldPlacement strict = starbench::refine_placement(
        field_images(fields, cuts), grid, PlacementOptions{.scatter = PlacementScatter::one_axis});
    CHECK(strict.report.overlaps[0].rejected == 1);
    CHECK(strict.report.overlaps[0].pairs + 1 == placement.report.overlaps[0].pairs);

    // The process has the same choice and the same default, and does not give the one solution
    // for the other.
    std::map<std::string, Image> images;
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        images.emplace(cuts[i].name, fields[i]);
    }
    ExecutionContext context = with_images(images);
    context.target_name = cuts[0].name;
    ParameterSet parameters = reprojection().default_parameters();
    CHECK(parameters.choice("placement_scatter") == "both_axes");
    // A stored step or icon that does not name the choice takes the default too.
    CHECK(reprojection().stored_parameters().choice("placement_scatter") == "both_axes");
    parameters.set(std::string(starbench::fields_parameter), names_text(cuts));
    parameters.set("placement", std::string("refined"));
    parameters.set("grid", std::string("given"));
    parameters.set("centre_ra", grid.centre.ra);
    parameters.set("centre_dec", grid.centre.dec);
    parameters.set("scale", grid.scale);
    parameters.set("rotation", grid.rotation);
    const auto corrections = [&](const ParameterSet& set) {
        return reprojection()
            .settle(fields[0], set, context)
            .parameters.text("placement_corrections");
    };
    CHECK(corrections(parameters) ==
          starbench::placement_solution_text(grid, placement.corrections));
    parameters.set("placement_scatter", std::string("one_axis"));
    CHECK(corrections(parameters) == starbench::placement_solution_text(grid, strict.corrections));
}

TEST_CASE("Placement: a chain of eight does not let the errors grow", "[sky_mosaic][placement]") {
    const std::vector<FieldCut> cuts =
        starbench::test::layout(sky_centre, 8, 1, 0.3, 2.0, 0.0, false, 180, 180);
    std::vector<Image> fields = rendered(cuts);
    const SkyGrid grid = grid_of(fields, cuts);
    // Errors of up to a pixel, along the chain and across it.
    const std::vector<double> east{0.0, 0.7, -0.6, 0.9, -0.8, 0.5, -0.4, 0.8};
    const std::vector<double> north{0.0, -0.5, 0.6, 0.3, -0.7, 0.8, -0.2, 0.4};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        misplace(fields[i], east[i], north[i]);
    }
    const FieldPlacement placement = starbench::refine_placement(
        field_images(fields, cuts), grid, PlacementOptions{.model = PlacementModel::shift});
    REQUIRE(placement.report.groups == 1);
    // What is left of each field's error after its correction: the same for all fields (the
    // gauge), to a few hundredths of a pixel at either end of the chain as in its middle. The
    // header moved the field east (towards -x on a grid with north up) and north (-y).
    std::vector<double> left_x;
    std::vector<double> left_y;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        left_x.push_back(placement.corrections[i].x[0] - east[i]);
        left_y.push_back(placement.corrections[i].y[0] - north[i]);
    }
    const double mean_x = std::accumulate(left_x.begin(), left_x.end(), 0.0) / 8.0;
    const double mean_y = std::accumulate(left_y.begin(), left_y.end(), 0.0) / 8.0;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        CAPTURE(i, left_x[i] - mean_x, left_y[i] - mean_y, placement.report.fields[i].error_x);
        CHECK(std::abs(left_x[i] - mean_x) < 0.06);
        CHECK(std::abs(left_y[i] - mean_y) < 0.06);
    }
    // The errors of the corrections grow towards the ends only as the overlaps' count drops.
    CHECK(placement.report.fields[0].error_x < 0.06);
    for (const auto& overlap : placement.report.overlaps) {
        if (overlap.pairs >= starbench::placement_pair_minimum) {
            CHECK(overlap.rms_after < 0.06);
        }
    }
}

TEST_CASE("Placement: one-sided overlaps, groups apart, too few stars and fields on the grid",
          "[sky_mosaic][placement]") {
    SECTION("A pair: the slope across the overlap is held and said so") {
        const std::vector<FieldCut> cuts =
            starbench::test::layout(sky_centre, 2, 1, 0.3, 2.0, 0.0, false, 320, 240);
        std::vector<Image> fields = rendered(cuts);
        const SkyGrid grid = grid_of(fields, cuts);
        misplace(fields[1], 0.5, 0.4, 0.1);
        const FieldPlacement placement =
            starbench::refine_placement(field_images(fields, cuts), grid, {});
        for (const auto& field : placement.report.fields) {
            CHECK(field.slope_x_held);
            CHECK_FALSE(field.slope_y_held);
        }
        for (const auto& correction : placement.corrections) {
            CHECK(correction.x[1] == 0.0);
            CHECK(correction.y[1] == 0.0);
        }
        CHECK(placement.report.overlaps[0].rms_after < 0.06);
        const std::vector<std::string> lines = starbench::placement_report_lines(placement.report);
        CHECK_THAT(lines[1], ContainsSubstring("held: the slopes along x"));
    }
    SECTION("Two groups apart are placed each on its own") {
        std::vector<FieldCut> cuts =
            starbench::test::layout(sky_centre, 4, 1, 0.25, 2.0, 0.0, false, 180, 180);
        // The second pair moves away to the west (to the right), leaving a gap.
        for (std::size_t i = 2; i < 4; ++i) {
            cuts[i].centre = starbench::offset_position(cuts[i].centre, 270.0, 0.06);
        }
        std::vector<Image> fields = rendered(cuts);
        const SkyGrid grid = grid_of(fields, cuts);
        misplace(fields[1], 0.6, 0.0);
        misplace(fields[3], -0.5, 0.4);
        const FieldPlacement placement =
            starbench::refine_placement(field_images(fields, cuts), grid, {});
        CHECK(placement.report.groups == 2);
        CHECK(placement.report.fields[0].group == placement.report.fields[1].group);
        CHECK(placement.report.fields[0].group != placement.report.fields[2].group);
        // Each pair's corrections average to none within the pair.
        CHECK_THAT(placement.corrections[0].x[0] + placement.corrections[1].x[0],
                   WithinAbs(0.0, 1e-6));
        CHECK_THAT(placement.corrections[2].x[0] + placement.corrections[3].x[0],
                   WithinAbs(0.0, 1e-6));
        bool said = false;
        for (const std::string& caution : placement.report.cautions) {
            said = said || caution.find("2 groups") != std::string::npos;
        }
        CHECK(said);
    }
    SECTION("Too few stars: the field keeps its solution") {
        const TruthSky sparse = starbench::test::truth_sky(sky_centre, 0.3, 12, 6.0, 3);
        const std::vector<FieldCut> cuts =
            starbench::test::layout(sky_centre, 2, 1, 0.25, 2.0, 0.0, false, 180, 180);
        std::vector<Image> fields;
        for (const FieldCut& cut : cuts) {
            fields.push_back(starbench::test::render_field(sparse, cut));
        }
        const SkyGrid grid = grid_of(fields, cuts);
        const FieldPlacement placement =
            starbench::refine_placement(field_images(fields, cuts), grid, {});
        for (const auto& field : placement.report.fields) {
            CHECK(field.too_few);
            CHECK(field.correction.none());
        }
        REQUIRE_FALSE(placement.report.cautions.empty());
        CHECK_THAT(placement.report.cautions[0], ContainsSubstring("too few to measure"));
    }
    SECTION("A field on the grid already keeps its place and is not resampled again") {
        const std::vector<FieldCut> cuts =
            starbench::test::layout(sky_centre, 2, 1, 0.25, 2.0, 0.0, false, 240, 180);
        std::vector<Image> fields = rendered(cuts);
        const SkyGrid grid = grid_of(fields, cuts);
        fields[0] = starbench::reproject_to_sky_grid(fields[0], "Field 1", grid, {});
        misplace(fields[1], 0.7, 0.0);
        const FieldPlacement placement =
            starbench::refine_placement(field_images(fields, cuts), grid, {});
        CHECK(placement.report.fields[0].on_grid);
        CHECK(placement.corrections[0].none());
        // The other is placed against it: its whole error is corrected.
        CHECK_THAT(placement.corrections[1].x[0], WithinAbs(0.7, 0.06));
        REQUIRE_FALSE(placement.report.cautions.empty());
        CHECK_THAT(placement.report.cautions[0], ContainsSubstring("not resampled again"));
        // A correction for a field on the grid is refused, not applied by a second resampling.
        starbench::ReprojectionOptions options;
        options.correction = placement.corrections[1];
        CHECK_THROWS_WITH(starbench::reproject_to_sky_grid(fields[0], "Field 1", grid, options),
                          ContainsSubstring("resample it a second time"));
    }
}

TEST_CASE("Placement: the process settles the corrections; undo, redo, icons and replay",
          "[sky_mosaic][placement][document]") {
    const std::vector<FieldCut> cuts = two_by_two();
    std::vector<Image> fields = rendered(cuts);
    misplace(fields[1], 0.8, -0.5);
    misplace(fields[3], 0.0, 0.0, 0.1);
    std::map<std::string, Image> images;
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        images.emplace(cuts[i].name, fields[i]);
    }
    std::vector<std::string> messages;
    ExecutionContext context = with_images(images);
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    ParameterSet parameters = reprojection().default_parameters();
    parameters.set(std::string(starbench::fields_parameter), names_text(cuts));
    parameters.set("placement", std::string("refined"));
    CHECK(reprojection().needs_images(parameters));

    // Settled on every field: the same grid and corrections, solved once.
    std::vector<ParameterSet> settled;
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        ExecutionContext own = context;
        own.target_name = cuts[i].name;
        settled.push_back(reprojection().settle(fields[i], parameters, own).parameters);
    }
    for (const ParameterSet& each : settled) {
        CHECK(each == settled.front());
    }
    const ParameterSet& recorded = settled.front();
    CHECK(recorded.choice("placement") == "recorded");
    CHECK(recorded.choice("grid") == "given");
    CHECK_FALSE(reprojection().needs_images(recorded));
    CHECK(std::count_if(messages.begin(), messages.end(), [](const std::string& message) {
              return message.find("placement refined from the stars") != std::string::npos;
          }) == 1);
    std::string problem;
    const auto corrections =
        starbench::parse_placement_solution(recorded.text("placement_corrections"), problem);
    REQUIRE(corrections);
    REQUIRE(corrections->corrections.size() == 4);

    // Replayed without the other fields, a field comes out as the refinement places it.
    const SkyGrid grid{{recorded.real("centre_ra"), recorded.real("centre_dec")},
                       recorded.real("scale"),
                       recorded.real("rotation")};
    Image alone = fields[1];
    reprojection().apply(alone, recorded);
    starbench::ReprojectionOptions options;
    options.correction = corrections->corrections[1];
    CHECK(starbench::test::identical(
        alone, starbench::reproject_to_sky_grid(fields[1], "Field 2", grid, options)));
    // Unsettled (the command line), the same.
    Image direct = fields[1];
    ExecutionContext own = context;
    own.target_name = "Field 2";
    reprojection().apply(direct, parameters, own);
    CHECK(starbench::test::identical(direct, alone));

    // A document: undo, redo, and a process icon of the step on every other field.
    starbench::Document document(fields[1]);
    document.apply(reprojection(), parameters, own);
    CHECK_THAT(document.history()[0].description, ContainsSubstring("placement refined"));
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    CHECK(sequence.steps[0].parameter_set(reprojection()) == recorded);
    document.undo();
    CHECK(document.width() == fields[1].width());
    document.redo();
    CHECK(same_pixels(*document.layer_at(0).pixels(), alone));
    CHECK(document.metadata() == alone.metadata());
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        starbench::Document other(fields[i]);
        other.replay(sequence);
        starbench::ReprojectionOptions each;
        if (!corrections->corrections[i].none()) {
            each.correction = corrections->corrections[i];
        }
        const Image expected =
            starbench::reproject_to_sky_grid(fields[i], cuts[i].name, grid, each);
        CHECK(same_pixels(*other.layer_at(0).pixels(), expected));
        CHECK(other.metadata() == expected.metadata());
    }

    // An image that is none of the fields is refused, saying what to do.
    FieldCut stranger = cuts[0];
    stranger.centre = starbench::offset_position(stranger.centre, 45.0, 0.05);
    Image apart = starbench::test::render_field(sky(), stranger);
    CHECK_THROWS_WITH(reprojection().apply(apart, recorded),
                      ContainsSubstring("not one of the fields whose placement was refined"));
    // Wrong corrections are found when the parameters are checked.
    ParameterSet wrong = recorded;
    wrong.set("placement_corrections", std::string("grid 1 2"));
    REQUIRE(reprojection().check(wrong));
    CHECK_THAT(*reprojection().check(wrong), ContainsSubstring("four numbers"));
}
