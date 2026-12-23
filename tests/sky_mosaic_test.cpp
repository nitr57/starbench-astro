// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of mosaics (starbench/sky_mosaic.h and the processes Reproject to Sky Grid and Join
// Fields): fields cut from a truth sky (mosaic_test_support.h) in several layouts, each with its
// own solution, are put onto one grid and joined, and the mosaic is compared with the truth
// rendered on the grid.

#include "mosaic_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/flux_scale.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/sky_mosaic.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::FieldImage;
using starbench::GridBox;
using starbench::GridOrientation;
using starbench::GridPlan;
using starbench::Image;
using starbench::JoinedFields;
using starbench::JoinOptions;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::SkyGrid;
using starbench::SkyPosition;
using starbench::test::FieldCut;
using starbench::test::TruthSky;

namespace {

const SkyPosition sky_centre{83.8, -5.4};

const Process& reprojection() { return *starbench::find_process("sky_grid_reprojection"); }
const Process& join() { return *starbench::find_process("field_join"); }

std::vector<starbench::FieldOutline> outlines_of(const std::vector<Image>& fields,
                                                 const std::vector<FieldCut>& cuts) {
    std::vector<starbench::FieldOutline> outlines;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        outlines.push_back(starbench::field_outline(cuts[i].name, fields[i].metadata(),
                                                    fields[i].width(), fields[i].height()));
    }
    return outlines;
}

/// The fields of the cuts, put onto their automatic grid and joined.
struct Mosaic {
    std::vector<Image> fields;
    GridPlan plan;
    std::vector<Image> reprojected;
    JoinedFields joined;
    Image truth;
};

Mosaic make_mosaic(const TruthSky& sky, const std::vector<FieldCut>& cuts,
                   GridOrientation orientation = GridOrientation::north_up,
                   JoinOptions options = {}) {
    Mosaic mosaic;
    for (const FieldCut& cut : cuts) {
        mosaic.fields.push_back(starbench::test::render_field(sky, cut));
    }
    mosaic.plan = starbench::plan_sky_grid(outlines_of(mosaic.fields, cuts), orientation);
    std::vector<FieldImage> fields;
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        mosaic.reprojected.push_back(
            starbench::reproject_to_sky_grid(mosaic.fields[i], cuts[i].name, mosaic.plan.grid, {}));
        fields.push_back(
            FieldImage{cuts[i].name, std::make_shared<Image>(mosaic.reprojected.back()), nullptr});
    }
    options.maps = true;
    mosaic.joined = starbench::join_fields(fields, options);
    mosaic.truth = starbench::test::render_on_grid(sky, mosaic.plan.grid, mosaic.plan.canvas,
                                                   cuts.front().channels);
    return mosaic;
}

/// Whether every pixel within margin pixels (a square) has a value in the image.
std::vector<bool> interior(const Image& image, std::size_t margin) {
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    std::vector<bool> inside(width * height, false);
    const auto plane = image.plane(0);
    for (std::size_t y = margin; y + margin < height; ++y) {
        for (std::size_t x = margin; x + margin < width; ++x) {
            bool all = true;
            for (std::size_t v = y - margin; v <= y + margin && all; ++v) {
                for (std::size_t u = x - margin; u <= x + margin && all; ++u) {
                    all = std::isfinite(plane[v * width + u]);
                }
            }
            inside[y * width + x] = all;
        }
    }
    return inside;
}

struct Difference {
    double largest = 0.0;
    double rms = 0.0;
    std::size_t pixels = 0;
};

Difference difference(const Image& result, const Image& truth, const std::vector<bool>& where) {
    Difference d;
    double squares = 0.0;
    for (std::size_t c = 0; c < result.channels(); ++c) {
        for (std::size_t i = 0; i < result.plane_size(); ++i) {
            if (!where[i]) {
                continue;
            }
            const double e = static_cast<double>(result.plane(c)[i]) - truth.plane(c)[i];
            d.largest = std::max(d.largest, std::abs(e));
            squares += e * e;
            ++d.pixels;
        }
    }
    d.rms = d.pixels == 0 ? 0.0 : std::sqrt(squares / static_cast<double>(d.pixels));
    return d;
}

/// The centroid, width (root mean square radius) and sum above the window's lowest value of a
/// star at about (x, y) of the image, in a window of the radius.
struct StarMeasure {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double sum = 0.0;
};

StarMeasure measure_star(const Image& image, double x, double y, double radius) {
    const auto plane = image.plane(0);
    const auto left = static_cast<std::size_t>(std::floor(x - radius));
    const auto top = static_cast<std::size_t>(std::floor(y - radius));
    const auto right = static_cast<std::size_t>(std::ceil(x + radius));
    const auto bottom = static_cast<std::size_t>(std::ceil(y + radius));
    double floor_value = std::numeric_limits<double>::infinity();
    for (std::size_t v = top; v <= bottom; ++v) {
        for (std::size_t u = left; u <= right; ++u) {
            floor_value = std::min(floor_value, static_cast<double>(plane[v * image.width() + u]));
        }
    }
    double sum = 0.0;
    double sx = 0.0;
    double sy = 0.0;
    for (std::size_t v = top; v <= bottom; ++v) {
        for (std::size_t u = left; u <= right; ++u) {
            const double w = plane[v * image.width() + u] - floor_value;
            sum += w;
            sx += w * (static_cast<double>(u) + 0.5);
            sy += w * (static_cast<double>(v) + 0.5);
        }
    }
    StarMeasure m{sx / sum, sy / sum, 0.0, sum};
    double r2 = 0.0;
    for (std::size_t v = top; v <= bottom; ++v) {
        for (std::size_t u = left; u <= right; ++u) {
            const double w = plane[v * image.width() + u] - floor_value;
            const double dx = static_cast<double>(u) + 0.5 - m.x;
            const double dy = static_cast<double>(v) + 0.5 - m.y;
            r2 += w * (dx * dx + dy * dy);
        }
    }
    m.width = std::sqrt(r2 / sum);
    return m;
}

/// The largest error of position (pixels) and of width and sum (shares) of the stars that lie
/// well inside the mosaic, measured alike in the mosaic and the truth; and how many.
struct StarErrors {
    double position = 0.0;
    double width = 0.0;
    double sum = 0.0;
    std::size_t stars = 0;
};

StarErrors star_errors(const Mosaic& mosaic, const TruthSky& sky) {
    const auto& grid = mosaic.plan.grid;
    const GridBox& box = mosaic.plan.canvas;
    const double sigma = sky.fwhm / 2.3548 / grid.scale;
    const double radius = 4.0 * sigma;
    const auto margin = static_cast<std::size_t>(std::ceil(radius)) + 2;
    const std::vector<bool> inside = interior(mosaic.joined.mosaic, margin);
    StarErrors errors;
    for (const auto& star : sky.stars) {
        const auto at = grid.solution().sky_to_pixel(star.position);
        if (!at) {
            continue;
        }
        const double x = at->x - static_cast<double>(box.left);
        const double y = at->y - static_cast<double>(box.top);
        if (x < 0.0 || y < 0.0 || x >= static_cast<double>(box.width) ||
            y >= static_cast<double>(box.height) ||
            !inside[static_cast<std::size_t>(y) * box.width + static_cast<std::size_t>(x)]) {
            continue;
        }
        const StarMeasure found = measure_star(mosaic.joined.mosaic, x, y, radius);
        const StarMeasure truth = measure_star(mosaic.truth, x, y, radius);
        errors.position =
            std::max(errors.position, std::hypot(found.x - truth.x, found.y - truth.y));
        errors.width = std::max(errors.width, std::abs(found.width / truth.width - 1.0));
        errors.sum = std::max(errors.sum, std::abs(found.sum / truth.sum - 1.0));
        ++errors.stars;
    }
    return errors;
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

} // namespace

TEST_CASE("Sky grid: lists of fields, boxes and the record in the header", "[sky_mosaic]") {
    CHECK(starbench::field_names(" Field 1 \n\nField 2\r\nField 1\n") ==
          std::vector<std::string>{"Field 1", "Field 2"});
    CHECK(starbench::field_names_text(std::vector<std::string>{"A", "B"}) == "A\nB");

    const GridBox a{-10, 5, 20, 10};
    const GridBox b{0, 0, 30, 8};
    CHECK(starbench::united(a, b) == GridBox{-10, 0, 40, 15});
    CHECK(starbench::intersected(a, b) == GridBox{0, 5, 10, 3});
    CHECK(starbench::intersected(a, GridBox{50, 50, 1, 1}).empty());

    // The record and the solution of a box agree; sky_grid_placement finds the box again.
    const SkyGrid grid{{83.5, -5.25}, 1.75, 12.5};
    Image image(20, 10, 1);
    starbench::write_sky_grid(image.metadata(), grid, a);
    const auto placement = starbench::sky_grid_placement(image.metadata(), 20, 10);
    REQUIRE(placement);
    CHECK(placement->grid.same_as(grid));
    CHECK(placement->box == a);
    // The pixel (i, j) of the box is the pixel (left + i, top + j) of the grid.
    const auto solution = starbench::read_world_coordinates(image.metadata()).solution;
    REQUIRE(solution);
    const SkyPosition corner = solution->pixel_to_sky({3.5, 2.5});
    const SkyPosition expected = grid.solution().pixel_to_sky({-10.0 + 3.5, 5.0 + 2.5});
    CHECK(starbench::angular_distance(corner, expected) < 1e-12);

    // A FITS file keeps it.
    const auto directory = starbench::test::fresh_directory("sky_mosaic_record");
    starbench::save_image(image, directory / "field.fits");
    const Image loaded = starbench::load_image(directory / "field.fits");
    const auto again = starbench::sky_grid_placement(loaded.metadata(), 20, 10);
    REQUIRE(again);
    CHECK(again->grid.same_as(grid));
    CHECK(again->box == a);

    // Crop keeps the image on its grid and moves its box; Rotate takes it off.
    ParameterSet crop = starbench::find_process("crop")->default_parameters();
    crop.set("mode", std::string("rectangle"));
    crop.set("left", std::int64_t{4});
    crop.set("top", std::int64_t{3});
    crop.set("width", std::int64_t{10});
    crop.set("height", std::int64_t{5});
    Image cropped = image;
    starbench::find_process("crop")->apply(cropped, crop);
    const auto moved = starbench::sky_grid_placement(cropped.metadata(), 10, 5);
    REQUIRE(moved);
    CHECK(moved->box == GridBox{-6, 8, 10, 5});
    ParameterSet turn = starbench::find_process("rotate")->default_parameters();
    turn.set("operation", std::string("clockwise"));
    Image turned = image;
    starbench::find_process("rotate")->apply(turned, turn);
    CHECK_FALSE(starbench::sky_grid_placement(turned.metadata(), 10, 20));
    CHECK(starbench::recorded_sky_grid(turned.metadata()));
}

TEST_CASE("Sky grid: the automatic grid of the fields", "[sky_mosaic]") {
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.5, 0, 10.0, 3);
    std::vector<FieldCut> cuts = starbench::test::layout(sky_centre, 3, 1, 0.2, 2.0, 0.0);
    cuts[1].scale = 1.8;
    std::vector<Image> fields;
    for (const FieldCut& cut : cuts) {
        fields.push_back(starbench::test::render_field(sky, cut));
    }
    const GridPlan plan =
        starbench::plan_sky_grid(outlines_of(fields, cuts), GridOrientation::north_up);
    // Centred on the fields, at the finest scale, north up.
    CHECK(starbench::angular_distance(plan.grid.centre, cuts[1].centre) < 1e-3);
    CHECK_THAT(plan.grid.scale, WithinRel(1.8, 1e-9));
    CHECK(plan.grid.rotation == 0.0);
    CHECK(plan.adopted_from.empty());
    // A different scale is said.
    REQUIRE(plan.cautions.size() == 1);
    CHECK_THAT(plan.cautions[0], ContainsSubstring("different pixel scales"));
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        CHECK(plan.boxes[i] == starbench::field_box(plan.grid, outlines_of(fields, cuts)[i]));
        CHECK(starbench::intersected(plan.boxes[i], plan.canvas) == plan.boxes[i]);
    }

    // The smallest area of a chain turned by 30 degrees turns the grid with it.
    const std::vector<FieldCut> turned = starbench::test::layout(sky_centre, 4, 1, 0.1, 2.0, 30.0);
    std::vector<Image> turned_fields;
    for (const FieldCut& cut : turned) {
        turned_fields.push_back(starbench::test::render_field(sky, cut));
    }
    const GridPlan smallest = starbench::plan_sky_grid(outlines_of(turned_fields, turned),
                                                       GridOrientation::smallest_area);
    CHECK(std::abs(std::remainder(smallest.grid.rotation - 30.0, 90.0)) < 0.05);
    const GridPlan north =
        starbench::plan_sky_grid(outlines_of(turned_fields, turned), GridOrientation::north_up);
    const auto area = [](const GridBox& box) {
        return static_cast<double>(box.width) * static_cast<double>(box.height);
    };
    CHECK(area(smallest.canvas) < 0.6 * area(north.canvas));

    // A field on a grid lends its grid; fields on two grids are refused.
    const Image placed = starbench::reproject_to_sky_grid(fields[0], "Field 1", plan.grid, {});
    std::vector<starbench::FieldOutline> mixed = outlines_of(fields, cuts);
    mixed[0] =
        starbench::field_outline("Field 1", placed.metadata(), placed.width(), placed.height());
    const GridPlan adopted = starbench::plan_sky_grid(mixed, GridOrientation::smallest_area);
    CHECK(adopted.grid.same_as(plan.grid));
    CHECK(adopted.adopted_from == "Field 1");
    const Image other = starbench::reproject_to_sky_grid(fields[1], "Field 2",
                                                         SkyGrid{plan.grid.centre, 2.5, 0.0}, {});
    mixed[1] = starbench::field_outline("Field 2", other.metadata(), other.width(), other.height());
    CHECK_THROWS_WITH(starbench::plan_sky_grid(mixed, GridOrientation::north_up),
                      ContainsSubstring("lie on different sky grids"));

    // A field far from the others, a mosaic wider than the projection holds well, a mirrored
    // field.
    std::vector<FieldCut> scattered = cuts;
    scattered[2].centre = starbench::offset_position(sky_centre, 90.0, 4.0);
    scattered[1].mirrored = true;
    std::vector<Image> scattered_fields;
    for (const FieldCut& cut : scattered) {
        scattered_fields.push_back(starbench::test::render_field(sky, cut));
    }
    const GridPlan wide = starbench::plan_sky_grid(outlines_of(scattered_fields, scattered),
                                                   GridOrientation::north_up);
    std::string all;
    for (const std::string& caution : wide.cautions) {
        all += caution + "\n";
    }
    CHECK_THAT(all, ContainsSubstring("Field 3 overlaps none of the other fields"));
    CHECK_THAT(all, ContainsSubstring("Field 2 is mirrored"));
    std::vector<FieldCut> wider = cuts;
    wider[2].centre = starbench::offset_position(sky_centre, 90.0, 12.0);
    std::vector<Image> wider_fields;
    for (const FieldCut& cut : wider) {
        wider_fields.push_back(starbench::test::render_field(sky, cut));
    }
    const GridPlan too_wide =
        starbench::plan_sky_grid(outlines_of(wider_fields, wider), GridOrientation::north_up);
    all.clear();
    for (const std::string& caution : too_wide.cautions) {
        all += caution + "\n";
    }
    CHECK_THAT(all, ContainsSubstring("suits mosaics up to about ten degrees across"));
}

TEST_CASE("Mosaics of fields cut from a truth sky equal the sky", "[sky_mosaic]") {
    // Stars of 10 arcseconds (5 pixels) with peaks up to 0.8 on a sky with emission, no noise:
    // the mosaic differs from the sky on the grid by the interpolation alone. Pixels within 2
    // pixels of the mosaic's edge, where the kernel runs off the fields, are left out. Measured:
    // at most 0.0004 (root mean square 1e-5) for fields of one scale; 0.006 for a field of 1.3
    // times the grid's scale; 0.014 (1.7e-4) and star positions within 0.022 pixels for SIP terms
    // that move the corners of these small fields by 3 pixels, a far stronger curvature than a
    // real optical system has over 16 pixels (the lattice of the exact map).
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.4, 400, 10.0, 5);
    struct Case {
        std::string name;
        std::vector<FieldCut> cuts;
        GridOrientation orientation = GridOrientation::north_up;
    };
    std::vector<Case> cases;
    cases.push_back({"chain", starbench::test::layout(sky_centre, 3, 1, 0.2, 2.0)});
    cases.push_back({"2x2", starbench::test::layout(sky_centre, 2, 2, 0.2, 2.0)});
    cases.push_back({"3x3", starbench::test::layout(sky_centre, 3, 3, 0.15, 2.0)});
    cases.push_back({"staggered", starbench::test::layout(sky_centre, 3, 2, 0.2, 2.0, 0.0, true)});
    cases.push_back({"rotated", starbench::test::layout(sky_centre, 2, 2, 0.2, 2.0, 7.0),
                     GridOrientation::smallest_area});
    {
        std::vector<FieldCut> scales = starbench::test::layout(sky_centre, 3, 1, 0.25, 2.0);
        scales[1].scale = 2.6;
        cases.push_back({"scales", scales});
    }
    {
        std::vector<FieldCut> distorted = starbench::test::layout(sky_centre, 2, 2, 0.2, 2.0, 3.0);
        for (FieldCut& cut : distorted) {
            cut.distortion = 3.0;
        }
        cases.push_back({"SIP order 3", distorted});
    }
    {
        std::vector<FieldCut> mirrored = starbench::test::layout(sky_centre, 3, 1, 0.2, 2.0);
        mirrored[1].mirrored = true;
        cases.push_back({"mirrored", mirrored});
    }
    {
        std::vector<FieldCut> colour = starbench::test::layout(sky_centre, 2, 1, 0.2, 2.0);
        for (FieldCut& cut : colour) {
            cut.channels = 3;
        }
        cases.push_back({"colour", colour});
    }
    for (const Case& c : cases) {
        CAPTURE(c.name);
        const Mosaic mosaic = make_mosaic(sky, c.cuts, c.orientation);
        const Difference d =
            difference(mosaic.joined.mosaic, mosaic.truth, interior(mosaic.joined.mosaic, 2));
        CAPTURE(d.largest, d.rms, d.pixels);
        CHECK(d.pixels > mosaic.plan.canvas.width * mosaic.plan.canvas.height / 2);
        CHECK(d.largest < 0.02);
        CHECK(d.rms < 0.0005);
        // Stars are where they belong, single, and keep their flux.
        const StarErrors stars = star_errors(mosaic, sky);
        CAPTURE(stars.position, stars.width, stars.sum, stars.stars);
        CHECK(stars.stars > 5);
        CHECK(stars.position < 0.05);
        CHECK(stars.width < 0.005);
        CHECK(stars.sum < 0.005);
        // The header carries the grid and the canvas.
        const auto placement = starbench::sky_grid_placement(mosaic.joined.mosaic.metadata(),
                                                             mosaic.joined.mosaic.width(),
                                                             mosaic.joined.mosaic.height());
        REQUIRE(placement);
        CHECK(placement->grid.same_as(mosaic.plan.grid));
        CHECK(placement->box == mosaic.plan.canvas);
        // The coverage map counts the fields; the field index names one where any has data.
        std::size_t disagreeing = 0;
        for (std::size_t i = 0; i < mosaic.joined.mosaic.plane_size(); ++i) {
            const bool data = std::isfinite(mosaic.joined.mosaic.plane(0)[i]);
            disagreeing += (mosaic.joined.coverage.plane(0)[i] > 0.0F) != data ||
                                   (mosaic.joined.field_index.plane(0)[i] > 0.0F) != data
                               ? 1U
                               : 0U;
        }
        CHECK(disagreeing == 0);
    }
}

TEST_CASE("Mosaics: a field off by two pixels doubles its stars, which the measure sees",
          "[sky_mosaic]") {
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.4, 400, 10.0, 5);
    std::vector<FieldCut> cuts = starbench::test::layout(sky_centre, 2, 1, 0.5, 2.0);
    Mosaic good = make_mosaic(sky, cuts, GridOrientation::north_up, JoinOptions{.feather = 0.0});
    // The second field's header says it lies 4 arcseconds further east than it does.
    Image wrong = good.fields[1];
    auto solution = *starbench::read_world_coordinates(wrong.metadata()).solution;
    solution.reference = starbench::offset_position(solution.reference, 90.0, 4.0 / 3600.0);
    starbench::write_world_coordinates(wrong.metadata(), solution);
    std::vector<FieldImage> fields{
        FieldImage{"Field 1", std::make_shared<Image>(good.reprojected[0]), nullptr},
        FieldImage{"Field 2",
                   std::make_shared<Image>(
                       starbench::reproject_to_sky_grid(wrong, "Field 2", good.plan.grid, {})),
                   nullptr}};
    Mosaic bad = good;
    bad.joined = starbench::join_fields(fields, JoinOptions{.feather = 0.0});
    const StarErrors fine = star_errors(good, sky);
    const StarErrors doubled = star_errors(bad, sky);
    CAPTURE(fine.position, fine.width, doubled.position, doubled.width);
    CHECK(fine.position < 0.05);
    CHECK(fine.width < 0.02);
    CHECK(doubled.position > 0.5);
    CHECK(doubled.width > 0.02);
}

TEST_CASE("Sky Grid Reprojection keeps masks and the selection within 0 to 1",
          "[sky_mosaic][document]") {
    // A field of 3 arcseconds per pixel onto a grid of 1.4, turned by 7 degrees, with a mask
    // and a selection that step from 0 to 1: the light that the clamp's overshoot would give
    // back lifted pixels at 1 above it, which a mask may not hold.
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.3, 60, 15.0, 9);
    FieldCut cut;
    cut.name = "Coarse";
    cut.centre = sky_centre;
    cut.scale = 3.0;
    cut.width = 120;
    cut.height = 90;
    const Image field = starbench::test::render_field(sky, cut);
    Image step(cut.width, cut.height, 1);
    for (std::size_t j = 0; j < cut.height; ++j) {
        for (std::size_t i = 0; i < cut.width; ++i) {
            step.at(i, j, 0) = i < 61 ? 0.0F : 1.0F;
        }
    }
    for (const char* interpolation : {"bicubic", "lanczos3"}) {
        INFO(interpolation);
        ParameterSet parameters = reprojection().default_parameters();
        parameters.set("grid", std::string("given"));
        parameters.set("centre_ra", sky_centre.ra);
        parameters.set("centre_dec", sky_centre.dec);
        parameters.set("scale", 1.4);
        parameters.set("rotation", 7.0);
        parameters.set("interpolation", std::string(interpolation));
        starbench::Document document(field);
        document.set_layer_mask(document.active_layer(), step);
        document.set_selection(step);
        REQUIRE_NOTHROW(document.apply(reprojection(), parameters));
        const Image& mask = *document.layer_at(0).mask();
        const Image& selection = *document.selection()->image();
        float highest = 0.0F;
        for (const Image* weights : {&mask, &selection}) {
            for (const float value : weights->plane(0)) {
                REQUIRE((value >= 0.0F && value <= 1.0F));
                highest = std::max(highest, value);
            }
        }
        CHECK(highest == 1.0F);
        // The field itself keeps the light the clamp changes; a mask reprojected directly with
        // ExecutionContext::mask is the document's.
        Image with_header = step;
        with_header.metadata() = field.metadata();
        ExecutionContext as_mask;
        as_mask.mask = true;
        starbench::ReprojectionOptions options;
        options.interpolation = interpolation == std::string("bicubic")
                                    ? starbench::Interpolation::bicubic
                                    : starbench::Interpolation::lanczos3;
        options.zero_without_data = true;
        const SkyGrid grid{sky_centre, 1.4, 7.0};
        const Image direct =
            starbench::reproject_to_sky_grid(with_header, "Mask", grid, options, as_mask);
        REQUIRE(direct.plane_size() == mask.plane_size());
        for (std::size_t i = 0; i < mask.plane_size(); ++i) {
            REQUIRE(direct.plane(0)[i] == mask.plane(0)[i]);
        }
        // Without the mark of a mask the same step does give the light back, and lifts the
        // plateau above 1.
        const Image as_light = starbench::reproject_to_sky_grid(with_header, "Mask", grid, options);
        CHECK(*std::max_element(as_light.plane(0).begin(), as_light.plane(0).end()) > 1.0F);
    }
}

TEST_CASE("Reprojection onto a coarser grid takes the ringing limit's range as wide as the kernel",
          "[sky_mosaic][clamped_light]") {
    // Columns 0, 1, 1, 0 repeated, onto a grid four times coarser: the widened kernel averages
    // them, but the two nearest columns of many places are both 1, and with them alone the
    // ringing limit 0.3 held those places at 0.7 and kept the light it made. With the range as
    // wide as the kernel the sum is that of the limit 1, the unclamped kernel's.
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.3, 10, 15.0, 9);
    FieldCut cut;
    cut.name = "Lines";
    cut.centre = sky_centre;
    cut.scale = 1.0;
    cut.width = 400;
    cut.height = 120;
    Image field = starbench::test::render_field(sky, cut);
    for (std::size_t j = 0; j < cut.height; ++j) {
        for (std::size_t i = 0; i < cut.width; ++i) {
            field.at(i, j, 0) = i % 4 == 1 || i % 4 == 2 ? 1.0F : 0.0F;
        }
    }
    const SkyGrid grid{sky_centre, 4.0, 0.0};
    const auto sum = [&](starbench::Interpolation interpolation, double limit) {
        starbench::ReprojectionOptions options;
        options.interpolation = interpolation;
        options.ringing_limit = limit;
        const Image coarse = starbench::reproject_to_sky_grid(field, "Lines", grid, options);
        double total = 0.0;
        for (const float value : coarse.plane(0)) {
            if (std::isfinite(value)) {
                total += static_cast<double>(value);
            }
        }
        return total;
    };
    for (const auto interpolation :
         {starbench::Interpolation::bicubic, starbench::Interpolation::lanczos3}) {
        const double limited = sum(interpolation, 0.3);
        const double unlimited = sum(interpolation, 1.0);
        CAPTURE(limited, unlimited);
        CHECK_THAT(limited, WithinRel(unlimited, 1e-5));
    }
}

TEST_CASE("Reprojection keeps surface brightness and says how sums change", "[sky_mosaic]") {
    // A field of 3 arcseconds per pixel onto a grid of 2: a flat sky stays at its level, and a
    // star's sum over its area grows by (3/2)^2.
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.3, 60, 15.0, 9);
    FieldCut cut;
    cut.name = "Coarse";
    cut.centre = sky_centre;
    cut.scale = 3.0;
    cut.width = 200;
    cut.height = 160;
    const Image field = starbench::test::render_field(sky, cut);
    const SkyGrid grid{sky_centre, 2.0, 0.0};
    const Image fine = starbench::reproject_to_sky_grid(field, "Coarse", grid, {});
    const auto placement =
        starbench::sky_grid_placement(fine.metadata(), fine.width(), fine.height());
    REQUIRE(placement);
    const Image truth = starbench::test::render_on_grid(sky, grid, placement->box);
    const Difference d = difference(fine, truth, interior(fine, 4));
    CAPTURE(d.largest, d.rms);
    CHECK(d.rms < 0.003);
    std::string history;
    for (const auto& keyword : fine.metadata().keywords) {
        if (keyword.name == "HISTORY") {
            history += keyword.comment + "\n";
        }
    }
    CHECK_THAT(history, ContainsSubstring("values are surface brightness"));
    CHECK_THAT(history, ContainsSubstring("a sum over an area is 2.25 times that of the field"));
    // The star sums agree with that.
    std::size_t measured = 0;
    for (const auto& star : sky.stars) {
        const auto in_field = starbench::read_world_coordinates(field.metadata())
                                  .solution->sky_to_pixel(star.position);
        const auto in_grid = starbench::read_world_coordinates(fine.metadata())
                                 .solution->sky_to_pixel(star.position);
        if (!in_field || !in_grid || in_field->x < 12 || in_field->y < 12 || in_field->x > 188 ||
            in_field->y > 148) {
            continue;
        }
        const double sum_field = measure_star(field, in_field->x, in_field->y, 8.0).sum;
        const double sum_grid = measure_star(fine, in_grid->x, in_grid->y, 12.0).sum;
        CHECK_THAT(sum_grid / sum_field, WithinRel(2.25, 0.03));
        ++measured;
    }
    CHECK(measured > 3);
}

TEST_CASE("Reprojection moves the zero points of a flux calibration to the grid's pixels",
          "[sky_mosaic][flux_calibration]") {
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.1, 5, 15.0, 9);
    FieldCut cut;
    cut.name = "Coarse";
    cut.centre = sky_centre;
    cut.scale = 3.0;
    Image field = starbench::test::render_field(sky, cut);
    starbench::FluxScale scale;
    starbench::FluxChannelScale channel;
    channel.zero_point = 24.0;
    channel.zero_point_error = 0.02;
    channel.pivot_wavelength = 550.0;
    channel.passband = "test";
    scale.channels = {channel};
    scale.pixel_scale = 3.0;
    scale.catalogue = "test";
    starbench::write_flux_scale(field.metadata(), scale);
    const auto number = [](const Image& image, std::string_view name) {
        for (const auto& keyword : image.metadata().keywords) {
            if (keyword.name == name) {
                return std::get<double>(keyword.value);
            }
        }
        return std::numeric_limits<double>::quiet_NaN();
    };
    // A star's sum grows by (3/2)^2, so the zero point does by 5 log10(3/2).
    const SkyGrid grid{sky_centre, 2.0, 0.0};
    const Image fine = starbench::reproject_to_sky_grid(field, "Coarse", grid, {});
    CHECK_THAT(number(fine, "PHOTZP"), WithinAbs(24.0 + 5.0 * std::log10(1.5), 1e-6));
    CHECK_THAT(number(fine, "FLUXPSCL"), WithinAbs(2.0, 1e-6));
    const auto read = starbench::read_flux_scale(fine.metadata(), 1);
    REQUIRE(read);
    CHECK_THAT(read->channels[0].zero_point, WithinAbs(24.0 + 5.0 * std::log10(1.5), 1e-6));
    // A field on the grid already is copied with both as they are.
    const Image again = starbench::reproject_to_sky_grid(fine, "Coarse", grid, {});
    CHECK(number(again, "PHOTZP") == number(fine, "PHOTZP"));
    CHECK(number(again, "FLUXPSCL") == number(fine, "FLUXPSCL"));
}

TEST_CASE("Join: the feather hides a step that the plain mean shows", "[sky_mosaic]") {
    // Two flat fields side by side on one grid, half overlapping; the second is 0.1 brighter.
    const SkyGrid grid{sky_centre, 2.0, 0.0};
    const auto flat = [&](const GridBox& box, float value) {
        Image image(box.width, box.height, 1);
        std::fill(image.samples().begin(), image.samples().end(), value);
        starbench::write_sky_grid(image.metadata(), grid, box);
        return std::make_shared<Image>(image);
    };
    std::vector<FieldImage> fields{FieldImage{"Left", flat({0, 0, 200, 50}, 0.2F), nullptr},
                                   FieldImage{"Right", flat({100, 0, 200, 50}, 0.3F), nullptr}};
    const auto largest_jump = [](const Image& image) {
        double jump = 0.0;
        const auto row = image.plane(0).subspan(25 * image.width(), image.width());
        for (std::size_t x = 1; x < row.size(); ++x) {
            jump = std::max(jump, std::abs(static_cast<double>(row[x]) - row[x - 1]));
        }
        return jump;
    };
    const JoinedFields plain =
        starbench::join_fields(fields, JoinOptions{.feather = 0.0, .noise_weights = false});
    const JoinedFields feathered =
        starbench::join_fields(fields, JoinOptions{.feather = 50.0, .noise_weights = false});
    CHECK_THAT(largest_jump(plain.mosaic), WithinAbs(0.05, 1e-6));
    // A smooth step over the 100 pixels of the overlap: at most 1.5 x 0.1 / 50 per pixel.
    CHECK(largest_jump(feathered.mosaic) < 0.004);
    // Where one field alone has data, its value; the overlap's step in noise units is reported
    // (no noise here, so none).
    CHECK(feathered.mosaic.plane(0)[25 * 300 + 10] == 0.2F);
    CHECK(feathered.mosaic.plane(0)[25 * 300 + 290] == 0.3F);
    REQUIRE(feathered.report.overlaps.size() == 1);
    CHECK(feathered.report.overlaps[0].pixels == 100 * 50);
    CHECK_THAT(feathered.report.overlaps[0].difference[0], WithinAbs(-0.1, 1e-6));
}

TEST_CASE("Join: noise weights give the noise of an inverse-variance mean", "[sky_mosaic]") {
    // Two fields on the same box of a grid, of noise 0.01 and 0.02 around one flat level.
    const SkyGrid grid{sky_centre, 2.0, 0.0};
    const GridBox box{-150, -150, 300, 300};
    const auto noisy = [&](double sigma, unsigned seed, double level) {
        Image image(box.width, box.height, 1);
        for (std::size_t i = 0; i < image.plane_size(); ++i) {
            image.plane(0)[i] =
                static_cast<float>(level + sigma * starbench::test::gaussian_deviate(seed, i));
        }
        starbench::write_sky_grid(image.metadata(), grid, box);
        return std::make_shared<Image>(image);
    };
    const std::vector<FieldImage> fields{FieldImage{"Deep", noisy(0.01, 1, 0.2), nullptr},
                                         FieldImage{"Shallow", noisy(0.02, 2, 0.25), nullptr}};
    const auto noise_of = [](const Image& image) {
        double sum = 0.0;
        double squares = 0.0;
        std::size_t count = 0;
        // Away from the edges, where the feather is full.
        for (std::size_t y = 60; y < 240; ++y) {
            for (std::size_t x = 60; x < 240; ++x) {
                const double v = image.plane(0)[y * 300 + x];
                sum += v;
                squares += v * v;
                ++count;
            }
        }
        const double mean = sum / static_cast<double>(count);
        return std::sqrt(squares / static_cast<double>(count) - mean * mean);
    };
    const JoinedFields weighted =
        starbench::join_fields(fields, JoinOptions{.feather = 50.0, .noise_weights = true});
    const JoinedFields alike =
        starbench::join_fields(fields, JoinOptions{.feather = 50.0, .noise_weights = false});
    CHECK_THAT(noise_of(weighted.mosaic), WithinRel(1.0 / std::sqrt(1e4 + 2.5e3), 0.05));
    CHECK_THAT(noise_of(alike.mosaic), WithinRel(std::sqrt(1e-4 + 4e-4) / 2.0, 0.05));
    REQUIRE(weighted.report.fields.size() == 2);
    CHECK(weighted.report.fields[0].weight[0] == 1.0);
    CHECK_THAT(weighted.report.fields[1].weight[0], WithinRel(0.25, 0.1));
    CHECK_THAT(weighted.report.fields[0].noise[0], WithinRel(0.01, 0.05));
    // The step of the overlap in noise units: -0.05 over sqrt(0.01^2 + 0.02^2).
    REQUIRE(weighted.report.overlaps.size() == 1);
    CHECK_THAT(weighted.report.overlaps[0].step[0], WithinRel(-0.05 / std::sqrt(5e-4), 0.1));
    const std::vector<std::string> lines = starbench::join_report_lines(weighted.report);
    REQUIRE(lines.size() == 4);
    CHECK_THAT(lines[1], ContainsSubstring("Deep: box at -150, -150, 300 x 300 px"));
    CHECK_THAT(lines[3], ContainsSubstring("they do not match"));
}

TEST_CASE("Join: what it refuses, with what to do", "[sky_mosaic]") {
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.4, 50, 10.0, 5);
    const std::vector<FieldCut> cuts = starbench::test::layout(sky_centre, 2, 1, 0.2, 2.0);
    const Image first = starbench::test::render_field(sky, cuts[0]);
    const Image second = starbench::test::render_field(sky, cuts[1]);
    const SkyGrid grid{sky_centre, 2.0, 0.0};
    const auto on = [](const Image& image) { return std::make_shared<Image>(image); };
    const auto a = on(starbench::reproject_to_sky_grid(first, "A", grid, {}));
    const auto b = on(starbench::reproject_to_sky_grid(second, "B", grid, {}));
    const auto elsewhere =
        on(starbench::reproject_to_sky_grid(second, "B", SkyGrid{sky_centre, 2.0, 1.0}, {}));

    CHECK_THROWS_WITH(starbench::join_fields({}, {}), ContainsSubstring("Choose the fields"));
    CHECK_THROWS_WITH(
        starbench::join_fields(std::vector<FieldImage>{{"A", on(first), nullptr}}, {}),
        ContainsSubstring("A is not on a sky grid: apply Reproject to Sky Grid"));
    CHECK_THROWS_WITH(
        starbench::join_fields(
            std::vector<FieldImage>{{"A", a, nullptr}, {"B", elsewhere, nullptr}}, {}),
        ContainsSubstring("A and B lie on different sky grids"));
    FieldCut colour = cuts[1];
    colour.channels = 3;
    const auto three = on(starbench::reproject_to_sky_grid(
        starbench::test::render_field(sky, colour), "B", grid, {}));
    CHECK_THROWS_WITH(starbench::join_fields(
                          std::vector<FieldImage>{{"A", a, nullptr}, {"B", three, nullptr}}, {}),
                      ContainsSubstring("make one mosaic per filter"));
    CHECK_THROWS_WITH(
        starbench::join_fields(std::vector<FieldImage>{{"A", a, nullptr}, {"B", b, nullptr}},
                               JoinOptions{.memory_limit = 1000}),
        ContainsSubstring("need about") && ContainsSubstring("more than the 0 GB"));
    // A field taken off its grid.
    Image turned = *b;
    ParameterSet turn = starbench::find_process("rotate")->default_parameters();
    turn.set("operation", std::string("clockwise"));
    starbench::find_process("rotate")->apply(turned, turn);
    CHECK_THROWS_WITH(
        starbench::join_fields(
            std::vector<FieldImage>{{"A", a, nullptr}, {"B", on(turned), nullptr}}, {}),
        ContainsSubstring("its solution has changed since"));
    // The problem without joining.
    CHECK(starbench::join_fields_problem(
              std::vector<FieldImage>{{"A", a, nullptr}, {"B", b, nullptr}})
              .empty());

    // A field without a solution cannot be reprojected.
    Image unsolved = first;
    unsolved.metadata() = {};
    CHECK_THROWS_WITH(starbench::reproject_to_sky_grid(unsolved, "Light 1", grid, {}),
                      ContainsSubstring("Light 1 has no astrometric solution") &&
                          ContainsSubstring("Plate Solve"));
}

TEST_CASE("Join: a crop keeps a field on its grid", "[sky_mosaic]") {
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.4, 300, 10.0, 5);
    const std::vector<FieldCut> cuts = starbench::test::layout(sky_centre, 2, 1, 0.3, 2.0);
    Mosaic mosaic = make_mosaic(sky, cuts);
    // Cropping the second field by 10 pixels on the left moves its box and leaves the rest.
    Image cropped = mosaic.reprojected[1];
    ParameterSet crop = starbench::find_process("crop")->default_parameters();
    crop.set("mode", std::string("rectangle"));
    crop.set("left", std::int64_t{10});
    crop.set("top", std::int64_t{0});
    crop.set("width", static_cast<std::int64_t>(cropped.width() - 10));
    crop.set("height", static_cast<std::int64_t>(cropped.height()));
    starbench::find_process("crop")->apply(cropped, crop);
    const auto box =
        starbench::sky_grid_placement(cropped.metadata(), cropped.width(), cropped.height());
    REQUIRE(box);
    CHECK(box->box.left == mosaic.plan.boxes[1].left + 10);
    const JoinedFields joined = starbench::join_fields(
        std::vector<FieldImage>{
            {"Field 1", std::make_shared<Image>(mosaic.reprojected[0]), nullptr},
            {"Field 2", std::make_shared<Image>(cropped), nullptr}},
        {});
    const Difference d = difference(joined.mosaic, mosaic.truth, interior(joined.mosaic, 2));
    CHECK(d.rms < 0.002);
}

TEST_CASE("Join Fields on an image carries its masks and selection onto the mosaic unmixed",
          "[sky_mosaic][document]") {
    // The image lies right of the field it is joined with, so its pixels move by 24 columns.
    const SkyGrid grid{sky_centre, 2.0, 0.0};
    const auto on_grid = [&grid](const GridBox& box, float value, std::size_t channels) {
        Image image(box.width, box.height, channels);
        for (std::size_t c = 0; c < channels; ++c) {
            std::fill(image.plane(c).begin(), image.plane(c).end(), value);
        }
        starbench::write_sky_grid(image.metadata(), grid, box);
        return image;
    };
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        for (const char* seam : {"mean", "seam_line"}) {
            CAPTURE(channels, seam);
            const Image own = on_grid(GridBox{0, 0, 64, 48}, 0.2F, channels);
            const Image other = on_grid(GridBox{-24, 0, 64, 48}, 0.4F, channels);
            Image mask(64, 48, 1);
            Image selected(64, 48, 1);
            for (std::size_t y = 0; y < 48; ++y) {
                for (std::size_t x = 0; x < 64; ++x) {
                    mask.at(x, y, 0) = x < 30 ? 0.0F : 1.0F;
                    selected.at(x, y, 0) = y < 20 ? 0.75F : 0.0F;
                }
            }
            starbench::Document document(own);
            document.set_layer_mask(document.active_layer(), mask);
            document.set_selection(selected);
            ParameterSet parameters = join().default_parameters();
            parameters.set(std::string(starbench::fields_parameter), std::string("Other"));
            parameters.set("seam", std::string(seam));
            REQUIRE_NOTHROW(document.apply(join(), parameters, with_images({{"Other", other}})));
            REQUIRE(document.width() == 88);
            REQUIRE(document.height() == 48);
            const Image& new_mask = *document.layer_at(0).mask();
            const Image& new_selection = *document.selection()->image();
            std::size_t wrong = 0;
            for (std::size_t y = 0; y < 48; ++y) {
                for (std::size_t x = 0; x < 88; ++x) {
                    const bool inside = x >= 24;
                    wrong += new_mask.at(x, y, 0) != (inside ? mask.at(x - 24, y, 0) : 0.0F);
                    wrong +=
                        new_selection.at(x, y, 0) != (inside ? selected.at(x - 24, y, 0) : 0.0F);
                }
            }
            CHECK(wrong == 0);
        }
    }
}

TEST_CASE("The processes: settled grids, process icons, undo and redo", "[sky_mosaic][document]") {
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.4, 300, 10.0, 5);
    const std::vector<FieldCut> cuts = starbench::test::layout(sky_centre, 2, 2, 0.2, 2.0, 5.0);
    std::map<std::string, Image> images;
    std::vector<Image> fields;
    for (const FieldCut& cut : cuts) {
        fields.push_back(starbench::test::render_field(sky, cut));
        images.emplace(cut.name, fields.back());
    }
    const ExecutionContext context = with_images(images);
    ParameterSet parameters = reprojection().default_parameters();
    parameters.set(std::string(starbench::fields_parameter), names_text(cuts));
    CHECK(reprojection().needs_images(parameters));

    // Settled: the automatic grid of the four fields, the same on every one of them.
    const GridPlan plan =
        starbench::plan_sky_grid(outlines_of(fields, cuts), GridOrientation::north_up);
    const starbench::Settlement settled = reprojection().settle(fields[2], parameters, context);
    CHECK(settled.parameters.choice("grid") == "given");
    CHECK_FALSE(reprojection().needs_images(settled.parameters));
    const SkyGrid given{
        {settled.parameters.real("centre_ra"), settled.parameters.real("centre_dec")},
        settled.parameters.real("scale"),
        settled.parameters.real("rotation")};
    CHECK(given == plan.grid);
    CHECK(reprojection().settle(fields[0], parameters, context).parameters == settled.parameters);

    // Applied unsettled (the command line) and settled, the same field on the grid.
    Image direct = fields[2];
    reprojection().apply(direct, parameters, context);
    Image replayed = fields[2];
    reprojection().apply(replayed, settled.parameters);
    CHECK(starbench::test::identical(direct, replayed));
    CHECK(starbench::test::identical(
        direct, starbench::reproject_to_sky_grid(fields[2], "Field 3", plan.grid, {})));

    // A document keeps the settled grid; undo and redo give the same pixels; a process icon of
    // the step puts another field onto the same grid without reading the fields.
    starbench::Document document(fields[2]);
    document.apply(reprojection(), parameters, context);
    CHECK(document.width() == direct.width());
    CHECK(document.metadata() == direct.metadata());
    const Image after = *document.layer_at(0).pixels();
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    const ParameterSet recorded = sequence.steps[0].parameter_set(reprojection());
    CHECK(recorded.choice("grid") == "given");
    CHECK_THAT(document.history()[0].description, ContainsSubstring("RA "));
    document.undo();
    CHECK(document.width() == fields[2].width());
    document.redo();
    CHECK(document.metadata() == direct.metadata());
    for (std::size_t i = 0; i < after.plane_size(); ++i) {
        const float x = document.layer_at(0).pixels()->plane(0)[i];
        const float y = after.plane(0)[i];
        CHECK(((std::isnan(x) && std::isnan(y)) || x == y));
    }
    starbench::Document other(fields[0]);
    other.replay(sequence);
    const auto placement =
        starbench::sky_grid_placement(other.metadata(), other.width(), other.height());
    REQUIRE(placement);
    CHECK(placement->grid.same_as(plan.grid));
    CHECK(placement->box == plan.boxes[0]);

    // Join Fields applied to one field with the others named joins all four once.
    std::map<std::string, Image> placed;
    std::vector<FieldImage> on_grid;
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        placed.emplace(cuts[i].name,
                       starbench::reproject_to_sky_grid(fields[i], cuts[i].name, plan.grid, {}));
        on_grid.push_back(
            FieldImage{cuts[i].name, std::make_shared<Image>(placed.at(cuts[i].name)), nullptr});
    }
    ParameterSet joining = join().default_parameters();
    joining.set(std::string(starbench::fields_parameter), names_text(cuts));
    Image joined = placed.at("Field 1");
    std::vector<std::string> messages;
    ExecutionContext join_context = with_images(placed);
    join_context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    join().apply(joined, joining, join_context);
    const JoinedFields expected = starbench::join_fields(on_grid, {});
    CHECK(joined.width() == expected.mosaic.width());
    CHECK(joined.height() == expected.mosaic.height());
    for (std::size_t i = 0; i < joined.plane_size(); ++i) {
        const float x = joined.plane(0)[i];
        const float y = expected.mosaic.plane(0)[i];
        CHECK(((std::isnan(x) && std::isnan(y)) || x == y));
    }
    REQUIRE_FALSE(messages.empty());
    CHECK_THAT(messages[0], ContainsSubstring("Join Fields: 4 fields"));
    // The named fields through join_named_fields, as the window makes a new image.
    const JoinedFields named = starbench::join_named_fields(joining, with_images(placed));
    CHECK(starbench::test::identical(named.mosaic, expected.mosaic));

    // Without a solution the reprojection is refused, saying what to do.
    Image unsolved = fields[0];
    unsolved.metadata() = {};
    ParameterSet alone = reprojection().default_parameters();
    CHECK_THROWS_WITH(reprojection().apply(unsolved, alone),
                      ContainsSubstring("Solve it first: with Plate Solve"));
}

// The generic tests of every process (process_test.cpp) run on images without a solution, which
// these processes refuse (test_support.h, builtin_processes); the same checks on solved fields.
TEST_CASE("The processes: threads, progress and cancelling on solved fields", "[sky_mosaic]") {
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.3, 120, 10.0, 9);
    std::vector<FieldCut> cuts = starbench::test::layout(sky_centre, 2, 1, 0.25, 2.0, 7.0);
    for (FieldCut& cut : cuts) {
        cut.channels = 3;
        cut.noise = 0.01;
        cut.width = 211;
        cut.height = 157;
    }
    std::map<std::string, Image> images;
    std::vector<Image> fields;
    for (const FieldCut& cut : cuts) {
        fields.push_back(starbench::test::render_field(sky, cut));
        images.emplace(cut.name, fields.back());
    }
    ParameterSet reproject = reprojection().default_parameters();
    reproject.set(std::string(starbench::fields_parameter), names_text(cuts));
    reproject = reprojection().settle(fields[0], reproject, with_images(images)).parameters;
    Image placed = fields[1];
    reprojection().apply(placed, reproject);
    images.clear();
    images.emplace(cuts[1].name, placed);
    Image target = fields[0];
    reprojection().apply(target, reproject);
    ParameterSet joining = join().default_parameters();
    joining.set(std::string(starbench::fields_parameter), cuts[1].name);

    const std::vector<std::pair<const Process*, ParameterSet>> runs{{&reprojection(), reproject},
                                                                    {&join(), joining}};
    const std::vector<Image> inputs{fields[0], target};
    for (std::size_t r = 0; r < runs.size(); ++r) {
        const auto& [process, parameters] = runs[r];
        CAPTURE(process->declaration().identifier);
        const Image& original = inputs[r];
        // The same result on one thread as on several.
        ExecutionContext one = with_images(images);
        one.thread_limit = 1;
        Image single = original;
        process->apply(single, parameters, one);
        for (const unsigned threads : {2U, 3U, 0U}) {
            ExecutionContext several = with_images(images);
            several.thread_limit = threads;
            Image result = original;
            process->apply(result, parameters, several);
            CHECK(starbench::test::identical(result, single));
        }
        // Progress rises up to 1, on the calling thread.
        std::vector<double> reported;
        ExecutionContext watched = with_images(images);
        watched.progress = [&reported](double fraction) { reported.push_back(fraction); };
        Image watched_image = original;
        process->apply(watched_image, parameters, watched);
        REQUIRE_FALSE(reported.empty());
        CHECK(std::is_sorted(reported.begin(), reported.end()));
        CHECK(reported.back() == 1.0);
        // Cancelled before it starts and at its first report, the image stays as it was.
        const std::atomic<bool> cancelled{true};
        ExecutionContext stopped = with_images(images);
        stopped.cancel = &cancelled;
        Image kept = original;
        CHECK_THROWS_AS(process->apply(kept, parameters, stopped), starbench::ProcessCancelled);
        CHECK(starbench::test::identical(kept, original));
        std::atomic<bool> later{false};
        ExecutionContext midway = with_images(images);
        midway.cancel = &later;
        midway.progress = [&later](double fraction) {
            if (fraction > 0.0) {
                later = true;
            }
        };
        Image half = original;
        try {
            process->apply(half, parameters, midway);
            CHECK(starbench::test::identical(half, single));
        } catch (const starbench::ProcessCancelled&) {
            CHECK(starbench::test::identical(half, original));
        }
    }
}
