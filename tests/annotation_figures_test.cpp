// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the figure lines of the constellations in Annotation, all with invented figures (no
// file of the set is part of the tests): the reading of the file and what it refuses, the
// epoch, the text of the parameter figures, the great-circle arcs across right ascension 0 and
// over a pole, the lines in the picture (subdivided, clipped at the frame, none through the
// point at infinity, stopping short of their stars, under the markers), the setting in each
// style and the legend, the step that keeps its figures and replays without the file, an older
// step, the message without the file, the download of the set through a replaced transport, and
// the credit.

#include "annotation/catalogue_sets.h"
#include "annotation/constellations.h"
#include "annotation/scene.h"

#include <starbench/annotation.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace starbench;
using namespace starbench::detail::annotation;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using Point = starbench::detail::annotation::Point;

/// Invented figures in the layout of the file: one across right ascension 0 (its first star at
/// a negative longitude), one over the north pole, and Serpens in two features, the second a
/// LineString.
const std::string invented_lines =
    R"({"type":"FeatureCollection","features":[)"
    R"({"type":"Feature","id":"Psc","properties":{"rank":"1"},"geometry":{"type":)"
    R"("MultiLineString","coordinates":[[[-5,2],[5,3],[10,-1]]]}},)"
    R"({"type":"Feature","id":"UMi","properties":{"rank":"2"},"geometry":{"type":)"
    R"("MultiLineString","coordinates":[[[0,85],[180,85]]]}},)"
    R"({"type":"Feature","id":"Ser","properties":{"rank":"1"},"geometry":{"type":)"
    R"("MultiLineString","coordinates":[[[-130,10],[-125,12]]]}},)"
    R"({"type":"Feature","id":"Ser","properties":{"rank":"1"},"geometry":{"type":)"
    R"("LineString","coordinates":[[-90,-10],[-85,-12]]}}]})";

std::string feature(const std::string& id, const std::string& geometry) {
    return R"({"type":"FeatureCollection","features":[{"type":"Feature","id":")" + id +
           R"(","geometry":)" + geometry + "}]}";
}

Image sky(std::size_t width, std::size_t height, float level = 0.08F) {
    Image image(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::fill(image.plane(c).begin(), image.plane(c).end(), level);
    }
    return image;
}

SkyObject object(SkyObjectKind kind, const std::string& designation, double ra, double dec,
                 double major, double magnitude) {
    SkyObject o;
    o.kind = kind;
    o.designation = designation;
    o.position = {ra, dec};
    o.major = major;
    o.minor = major;
    o.magnitude = magnitude;
    return o;
}

ConstellationFigure figure(const std::string& abbreviation,
                           std::vector<std::vector<SkyPosition>> lines) {
    return {abbreviation, std::move(lines)};
}

double distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

Point pixel(const WorldCoordinates& solution, const SkyPosition& position) {
    const auto p = solution.sky_to_pixel(position);
    REQUIRE(p);
    return {p->x, p->y};
}

bool same_pixels(const Image& a, const Image& b) {
    for (std::size_t c = 0; c < 3; ++c) {
        if (!std::equal(a.plane(c).begin(), a.plane(c).end(), b.plane(c).begin())) {
            return false;
        }
    }
    return true;
}

// --- The file and the parameter ------------------------------------------------------------------

TEST_CASE("the figure lines are read at J2000, and a bad file is refused saying why",
          "[annotation][annotation_figures]") {
    const auto figures = read_constellation_lines(invented_lines);
    REQUIRE(figures.size() == 3);
    CHECK(figures[0].abbreviation == "Psc");
    REQUIRE(figures[0].lines.size() == 1);
    REQUIRE(figures[0].lines[0].size() == 3);
    // The longitudes of 12h to 24h stand below zero: right ascension 355°, the declination as
    // it is (the file is at J2000 already).
    CHECK(figures[0].lines[0][0].ra == Approx(355.0));
    CHECK(figures[0].lines[0][0].dec == Approx(2.0));
    CHECK(figures[0].lines[0][1].ra == Approx(5.0));
    // Serpens in two parts is one figure of two lines.
    CHECK(figures[2].abbreviation == "Ser");
    REQUIRE(figures[2].lines.size() == 2);
    CHECK(figures[2].lines[0][0].ra == Approx(230.0));
    CHECK(figures[2].lines[1][1].ra == Approx(275.0));

    const auto refusal = [](const std::string& text) {
        try {
            (void)read_constellation_lines(text);
        } catch (const CatalogueError& error) {
            return std::string(error.what());
        }
        FAIL("a bad file was read: " << text);
        return std::string();
    };
    CHECK_THAT(refusal("not json"), ContainsSubstring("not JSON"));
    CHECK_THAT(refusal(R"({"features":5})"), ContainsSubstring("no list of features"));
    CHECK_THAT(refusal(R"({"features":[]})"), ContainsSubstring("no figure"));
    CHECK_THAT(refusal(feature("Xyz", R"({"type":"LineString","coordinates":[[1,2],[3,4]]})")),
               ContainsSubstring("names no constellation"));
    CHECK_THAT(refusal(feature("Ori", R"({"type":"Point","coordinates":[1,2]})")),
               ContainsSubstring("without lines"));
    CHECK_THAT(refusal(feature("Ori", R"({"type":"MultiLineString","coordinates":[[[1,2]]]})")),
               ContainsSubstring("fewer than two stars"));
    CHECK_THAT(refusal(feature("Ori", R"({"type":"LineString","coordinates":[[1,2],[3,95]]})")),
               ContainsSubstring("not a longitude and a latitude"));
    CHECK_THAT(refusal(feature("Ori", R"({"type":"LineString","coordinates":[[1,2],["a",3]]})")),
               ContainsSubstring("feature 1 (Ori)"));
}

TEST_CASE("the parameter figures keeps the lines as text and finds its mistakes",
          "[annotation][annotation_figures]") {
    const auto figures = read_constellation_lines(invented_lines);
    const std::string list = write_figure_list(figures);
    CHECK_THAT(list, ContainsSubstring("Psc 23.666667 2, 0.333333 3, 0.666667 -1\n"));
    const auto back = read_figure_list(list);
    REQUIRE(back.size() == figures.size());
    for (std::size_t i = 0; i < back.size(); ++i) {
        CHECK(back[i].abbreviation == figures[i].abbreviation);
        REQUIRE(back[i].lines.size() == figures[i].lines.size());
        for (std::size_t j = 0; j < back[i].lines.size(); ++j) {
            for (std::size_t k = 0; k < back[i].lines[j].size(); ++k) {
                CHECK(back[i].lines[j][k].ra == Approx(figures[i].lines[j][k].ra).margin(2e-5));
                CHECK(back[i].lines[j][k].dec == Approx(figures[i].lines[j][k].dec));
            }
        }
    }
    // The rows written for Serpens join again; comments are skipped.
    CHECK(read_figure_list(std::string(figure_list_none)).empty());
    CHECK(read_figure_list(std::string(figure_list_not_stored)).empty());
    CHECK_THROWS_AS(read_figure_list("Ori 5 10"), std::invalid_argument);
    CHECK_THROWS_AS(read_figure_list("Ori 5 10, 6"), std::invalid_argument);
    CHECK_THROWS_AS(read_figure_list("Xyz 5 10, 6 11"), std::invalid_argument);
    CHECK_THROWS_AS(read_figure_list("Ori 25 10, 6 11"), std::invalid_argument);
    try {
        (void)read_figure_list("# a comment\nOri 5 10, 6 11\nOri 5 100, 6 11\n");
        FAIL("a declination of 100° was read");
    } catch (const std::invalid_argument& error) {
        CHECK_THAT(error.what(), ContainsSubstring("Row 3"));
    }

    // The annotate process finds the mistake before it draws.
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    ParameterSet parameters = process->default_parameters();
    parameters.set("figures", std::string("Ori 5 10, 6"));
    CHECK(process->check_problem(parameters));
    parameters.set("figures", list);
    CHECK_FALSE(process->check_problem(parameters));
}

TEST_CASE("the arcs between stars are great circles, across RA 0 and over a pole",
          "[annotation][annotation_figures]") {
    // Across right ascension 0: the short way, through 0°, not round through 180°.
    const auto across = great_circle_points({355.0, 2.0}, {5.0, 3.0}, 0.5);
    REQUIRE(across.size() >= 20);
    for (std::size_t i = 0; i < across.size(); ++i) {
        CHECK((across[i].ra >= 354.999 || across[i].ra <= 5.001));
        if (i > 0) {
            CHECK(angular_distance(across[i - 1], across[i]) <= 0.5 + 1e-9);
        }
    }
    CHECK(angular_distance(across.front(), {355.0, 2.0}) < 1e-9);
    CHECK(angular_distance(across.back(), {5.0, 3.0}) < 1e-9);

    // Over the pole: the arc between opposite right ascensions at +85° passes through +90°.
    const auto over = great_circle_points({0.0, 85.0}, {180.0, 85.0}, 0.5);
    double highest = -90.0;
    for (const SkyPosition& p : over) {
        highest = std::max(highest, p.dec);
    }
    CHECK(highest == Approx(90.0).margin(1e-6));
    CHECK(arc_distance({0.0, 90.0}, {0.0, 85.0}, {180.0, 85.0}) == Approx(0.0).margin(1e-9));
    // Off the arc, beyond its ends: the distance to the nearer star.
    CHECK(arc_distance({20.0, 2.0}, {355.0, 2.0}, {5.0, 2.0}) ==
          Approx(angular_distance({20.0, 2.0}, {5.0, 2.0})));

    // The figures near a field keep whole lines that pass within its reach.
    const auto figures = read_constellation_lines(invented_lines);
    const auto near_zero = figures_near(figures, {0.0, 2.0}, 3.0);
    REQUIRE(near_zero.size() == 1);
    CHECK(near_zero[0].abbreviation == "Psc");
    const auto near_pole = figures_near(figures, {90.0, 89.0}, 2.0);
    REQUIRE(near_pole.size() == 1);
    CHECK(near_pole[0].abbreviation == "UMi");
    CHECK(figures_near(figures, {120.0, -40.0}, 5.0).empty());
}

// --- The picture ---------------------------------------------------------------------------------

TEST_CASE("figure lines are subdivided, clipped at the frame and never pass through infinity",
          "[annotation][annotation_figures]") {
    // A field of about 33° by 22° at right ascension 0. One line crosses RA 0 in the field; a
    // long one runs from the field to far behind the camera; one lies wholly behind it.
    const std::size_t w = 1200;
    const std::size_t h = 800;
    const auto solution = WorldCoordinates::from_pointing({0.0, 2.0}, w, h, 100.0, 15.0, false);
    Settings settings;
    settings.constellation_lines = true;
    settings.figures = {
        figure("Psc", {{{355.0, 2.0}, {5.0, 3.0}, {10.0, -1.0}}}),
        figure("Cet", {{{8.0, -8.0}, {130.0, -30.0}}}),
        figure("Vir", {{{170.0, 0.0}, {190.0, 0.0}}}),
    };
    Image image = sky(w, h);
    const Outcome outcome = draw(image, solution, {}, settings);
    REQUIRE_FALSE(outcome.figure_lines.empty());

    // The arc each drawn point belongs to.
    std::vector<std::pair<SkyPosition, SkyPosition>> arcs;
    for (const auto& f : settings.figures) {
        for (const auto& line : f.lines) {
            for (std::size_t i = 0; i + 1 < line.size(); ++i) {
                arcs.emplace_back(line[i], line[i + 1]);
            }
        }
    }
    const auto off_the_arcs = [&](Point p) {
        const SkyPosition at = solution.pixel_to_sky({p.x, p.y});
        double nearest = 180.0;
        for (const auto& [a, b] : arcs) {
            nearest = std::min(nearest, arc_distance(at, a, b));
        }
        return nearest;
    };
    const double pixel_degrees = solution.pixel_scale() / 3600.0;
    bool reaches_far = false;
    for (const auto& line : outcome.figure_lines) {
        REQUIRE(line.size() >= 2);
        for (std::size_t i = 0; i < line.size(); ++i) {
            const Point p = line[i];
            CHECK(p.x >= -1e-9);
            CHECK(p.x <= static_cast<double>(w) + 1e-9);
            CHECK(p.y >= -1e-9);
            CHECK(p.y <= static_cast<double>(h) + 1e-9);
            CHECK(off_the_arcs(p) < 0.5 * pixel_degrees);
            if (i > 0) {
                // A segment through the point at infinity would join two points of the arc
                // through the far side of the projection: its middle lies off every arc.
                const Point middle{(line[i - 1].x + p.x) / 2.0, (line[i - 1].y + p.y) / 2.0};
                CHECK(off_the_arcs(middle) < 2.0 * pixel_degrees);
            }
            reaches_far =
                reaches_far || arc_distance(solution.pixel_to_sky({p.x, p.y}), {8.0, -8.0},
                                            {130.0, -30.0}) < 0.5 * pixel_degrees;
        }
    }
    // The long line is drawn where it is in the picture.
    CHECK(reaches_far);

    // Lines off: nothing of them.
    settings.constellation_lines = false;
    Image plain = sky(w, h);
    CHECK(draw(plain, solution, {}, settings).figure_lines.empty());
    CHECK_FALSE(same_pixels(plain, image));
}

TEST_CASE("a figure line over the pole is drawn through it", "[annotation][annotation_figures]") {
    const std::size_t w = 900;
    const std::size_t h = 600;
    const auto solution = WorldCoordinates::from_pointing({0.0, 90.0}, w, h, 60.0, 0.0, false);
    Settings settings;
    settings.constellation_lines = true;
    settings.figures = {figure("UMi", {{{0.0, 85.0}, {180.0, 85.0}}})};
    Image image = sky(w, h);
    const Outcome outcome = draw(image, solution, {}, settings);
    REQUIRE_FALSE(outcome.figure_lines.empty());
    const Point pole = pixel(solution, {0.0, 90.0});
    double nearest = 1e9;
    for (const auto& line : outcome.figure_lines) {
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            // The distance from the pole to the segment.
            const double dx = line[i + 1].x - line[i].x;
            const double dy = line[i + 1].y - line[i].y;
            const double t = std::clamp(((pole.x - line[i].x) * dx + (pole.y - line[i].y) * dy) /
                                            std::max(1e-12, dx * dx + dy * dy),
                                        0.0, 1.0);
            nearest = std::min(nearest, distance(pole, {line[i].x + t * dx, line[i].y + t * dy}));
        }
    }
    CHECK(nearest < 0.5);
}

TEST_CASE("a figure line stops short of the stars it ends on", "[annotation][annotation_figures]") {
    const std::size_t w = 1200;
    const std::size_t h = 800;
    const SkyPosition centre{83.0, 0.0};
    const auto solution = WorldCoordinates::from_pointing(centre, w, h, 20.0, 0.0, false);
    const SkyPosition first{82.8, -0.05};
    const SkyPosition second{83.3, 0.1};
    Settings settings;
    settings.constellation_lines = true;
    settings.figures = {figure("Ori", {{first, second}})};
    const double em = em_size(w, h, settings.text_size);

    // No star among the objects: the line ends where the ticks of a star of magnitude 4 would.
    Image image = sky(w, h);
    Outcome outcome = draw(image, solution, {}, settings);
    REQUIRE(outcome.figure_lines.size() == 1);
    const double unmarked = figure_gap(em, 1.0, std::numeric_limits<double>::quiet_NaN(), 0.0);
    CHECK(unmarked == Approx((0.35 + 0.07 * 2.0) * em));
    CHECK(distance(outcome.figure_lines[0].front(), pixel(solution, first)) ==
          Approx(unmarked).margin(1e-6));
    CHECK(distance(outcome.figure_lines[0].back(), pixel(solution, second)) ==
          Approx(unmarked).margin(1e-6));
    // A brighter star leaves a wider gap; a marker drawn there, its edge and a little more.
    CHECK(figure_gap(em, 1.0, 0.5, 0.0) > unmarked);
    CHECK(figure_gap(em, 2.0, 4.0, 0.0) == Approx(2.0 * unmarked));
    CHECK(figure_gap(em, 1.0, 4.0, 30.0) == Approx(30.0 + 0.15 * em));

    // A bright star marked at the first end: the line starts outside its marker.
    const std::vector<SkyObject> objects{object(SkyObjectKind::star, "α Ori", first.ra, first.dec,
                                                std::numeric_limits<double>::quiet_NaN(), 0.5)};
    image = sky(w, h);
    outcome = draw(image, solution, objects, settings);
    REQUIRE(outcome.markers.size() == 1);
    REQUIRE(outcome.figure_lines.size() == 1);
    const Point star = pixel(solution, first);
    double reach = 0.0;
    for (const auto& line : outcome.markers[0].lines) {
        for (const Point& p : line) {
            reach = std::max(reach, distance(p, star));
        }
    }
    REQUIRE(reach > 0.0);
    const double gap = distance(outcome.figure_lines[0].front(), star);
    CHECK(gap >= reach + 0.15 * em - 1e-6);
    CHECK(gap >= figure_gap(em, 1.0, 0.5, 0.0));
    CHECK(distance(outcome.figure_lines[0].back(), pixel(solution, second)) ==
          Approx(unmarked).margin(1e-6));
}

TEST_CASE("figure lines lie under the markers and labels", "[annotation][annotation_figures]") {
    // A line through a galaxy's marker and along its label: where the marker or the label is
    // opaque, the picture is the same with and without the line. Opaque is what does not change
    // with the sky below it.
    const std::size_t w = 1200;
    const std::size_t h = 800;
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, w, h, 6.0, 0.0, false);
    std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 1", centre.ra, centre.dec, 8.0, 10.0)};
    objects[0].name = "Invented Galaxy";
    Settings settings;
    settings.text_size = 2.0;
    for (const Style style : {Style::quiet, Style::chart}) {
        settings.style = style;
        settings.constellation_lines = false;
        Image dark = sky(w, h, 0.08F);
        Image lighter = sky(w, h, 0.12F);
        const Outcome first = draw(dark, solution, objects, settings);
        (void)draw(lighter, solution, objects, settings);
        REQUIRE(first.labels.size() == 1);
        // Through the galaxy, and along the label at a quarter and three quarters of its height
        // (through its two lines of text): straight lines in the picture, since a great circle
        // is one in this projection.
        const auto& box = first.labels[0].box;
        const Point anchor = first.labels[0].anchor;
        const auto at = [&](double x, double y) { return solution.pixel_to_sky({x, y}); };
        std::vector<std::vector<SkyPosition>> lines{
            {at(anchor.x - 100.0, anchor.y - 30.0), at(anchor.x + 100.0, anchor.y + 30.0)}};
        for (const double part : {0.25, 0.75}) {
            const double row = box[1] + part * (box[3] - box[1]);
            lines.push_back({at(box[0] - 60.0, row), at(box[2] + 60.0, row)});
        }
        settings.figures = {figure("Leo", lines)};
        settings.constellation_lines = true;
        Image lined = sky(w, h, 0.08F);
        const Outcome outcome = draw(lined, solution, objects, settings);
        REQUIRE_FALSE(outcome.figure_lines.empty());
        const auto near_line = [&](double x, double y) {
            for (const auto& line : outcome.figure_lines) {
                for (std::size_t i = 0; i + 1 < line.size(); ++i) {
                    const double dx = line[i + 1].x - line[i].x;
                    const double dy = line[i + 1].y - line[i].y;
                    const double t = std::clamp(((x - line[i].x) * dx + (y - line[i].y) * dy) /
                                                    std::max(1e-12, dx * dx + dy * dy),
                                                0.0, 1.0);
                    if (distance({x, y}, {line[i].x + t * dx, line[i].y + t * dy}) < 0.5) {
                        return true;
                    }
                }
            }
            return false;
        };
        std::size_t opaque_on_line = 0;
        std::size_t covered_changed = 0;
        std::size_t changed = 0;
        for (std::size_t y = 0; y < h; ++y) {
            for (std::size_t x = 0; x < w; ++x) {
                bool opaque = true;
                bool differs = false;
                for (std::size_t c = 0; c < 3; ++c) {
                    const std::size_t i = y * w + x;
                    opaque = opaque && dark.plane(c)[i] == lighter.plane(c)[i];
                    differs = differs || lined.plane(c)[i] != dark.plane(c)[i];
                }
                if (differs) {
                    ++changed;
                }
                if (opaque) {
                    if (differs) {
                        ++covered_changed;
                    }
                    if (near_line(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5)) {
                        ++opaque_on_line;
                    }
                }
            }
        }
        INFO("style " << static_cast<int>(style));
        CHECK(changed > 0);
        CHECK(opaque_on_line > 0);
        CHECK(covered_changed == 0);
    }
}

TEST_CASE("Chart draws the figure lines by default; Quiet and Poster offer them",
          "[annotation][annotation_figures]") {
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    const ParameterDeclaration* lines = nullptr;
    const ParameterDeclaration* figures = nullptr;
    for (const auto& parameter : process->declaration().parameters) {
        if (parameter.identifier == "constellation_lines") {
            lines = &parameter;
        }
        if (parameter.identifier == "figures") {
            figures = &parameter;
        }
    }
    REQUIRE(lines != nullptr);
    REQUIRE(figures != nullptr);
    CHECK(lines->default_value() == ParameterValue(false));

    ParameterSet chart = process->default_parameters();
    chart.set("style", std::string("chart"));
    CHECK(chart.boolean("constellation_lines"));
    CHECK(parameter_used(*figures, chart));
    ParameterSet chosen = process->default_parameters();
    chosen.set("constellation_lines", false);
    chosen.set("style", std::string("chart"));
    CHECK_FALSE(chosen.boolean("constellation_lines"));
    for (const std::string style : {"quiet", "poster"}) {
        ParameterSet other = process->default_parameters();
        other.set("style", style);
        CHECK_FALSE(other.boolean("constellation_lines"));
        CHECK(parameter_used(*lines, other));
        CHECK_FALSE(parameter_used(*figures, other));
        other.set("constellation_lines", true);
        CHECK(parameter_used(*figures, other));
    }
}

TEST_CASE("the legend has an entry for the figure lines beside the border",
          "[annotation][annotation_figures]") {
    const std::size_t w = 1200;
    const std::size_t h = 800;
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, w, h, 6.0, 0.0, false);
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 1", centre.ra + 0.2, centre.dec, 3.0, 10.0),
        object(SkyObjectKind::globular_cluster, "NGC 2", centre.ra - 0.2, centre.dec, 3.0, 9.0)};
    Settings settings;
    settings.style = Style::chart;
    settings.legend = true;
    settings.constellation_lines = true;
    settings.figures = {figure(
        "Leo", {{{centre.ra - 0.6, centre.dec - 0.3}, {centre.ra + 0.6, centre.dec + 0.3}}})};
    Image image = sky(w, h);
    Outcome outcome = draw(image, solution, objects, settings);
    REQUIRE(outcome.legend.size() == 3);
    CHECK(outcome.legend.back() == "Constellation line");
    // A figure out of the picture: no entry.
    settings.figures = {figure("Ori", {{{80.0, 0.0}, {85.0, 2.0}}})};
    image = sky(w, h);
    outcome = draw(image, solution, objects, settings);
    CHECK(outcome.figure_lines.empty());
    CHECK(outcome.legend.size() == 2);
}

// --- The step ------------------------------------------------------------------------------------

/// Points the catalogue folder at an empty folder while it lives: nothing of the sets is stored.
struct EmptyCatalogueFolder {
    std::filesystem::path folder;
    explicit EmptyCatalogueFolder(const std::string& name)
        : folder(std::filesystem::path(STARBENCH_TEST_OUTPUT_DIR) / "annotation_figures" / name) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        set_object_catalogue_folder(folder);
    }
    ~EmptyCatalogueFolder() { set_object_catalogue_folder({}); }
    EmptyCatalogueFolder(const EmptyCatalogueFolder&) = delete;
    EmptyCatalogueFolder& operator=(const EmptyCatalogueFolder&) = delete;
};

struct Applied {
    Image image;
    std::vector<std::string> cautions;
};

Applied apply(const Process& process, const ParameterSet& parameters, const Image& input) {
    Applied applied{input, {}};
    ExecutionContext context;
    context.cautions = [&](std::string_view caution) { applied.cautions.emplace_back(caution); };
    process.apply(applied.image, parameters, context);
    return applied;
}

bool any_says(const std::vector<std::string>& texts, const std::string& part) {
    return std::any_of(texts.begin(), texts.end(), [&](const std::string& text) {
        return text.find(part) != std::string::npos;
    });
}

/// The object list of a galaxy in the field of solved_sky({83, 0}).
std::string one_galaxy() {
    return write_sky_object_list(
        std::vector{object(SkyObjectKind::galaxy, "NGC 1", 83.1, 0.1, 2.0, 11.0)});
}

Image solved_sky(const SkyPosition& centre) {
    Image image = sky(900, 600, 0.1F);
    write_world_coordinates(image.metadata(),
                            WorldCoordinates::from_pointing(centre, 900, 600, 20.0, 0.0, false));
    return image;
}

TEST_CASE("Poster needs the boundaries of the constellations for the borders, not for the names",
          "[annotation]") {
    const EmptyCatalogueFolder nothing_stored("poster_names");
    const Process& process = *find_process("annotate");
    // A picture for the margins of Poster, and one drawn as Quiet instead.
    const std::array<std::size_t, 2> size =
        GENERATE(std::array<std::size_t, 2>{1200, 800}, std::array<std::size_t, 2>{300, 200});
    CAPTURE(size[0]);
    Image input = sky(size[0], size[1]);
    write_world_coordinates(input.metadata(), WorldCoordinates::from_pointing(
                                                  {80.0, 0.0}, size[0], size[1], 6.0, 0.0, false));
    ParameterSet parameters = process.default_parameters();
    parameters.set("objects", std::string("galaxy | NGC 1 | | | 80 | 0 | | | | |\n"));
    parameters.set("style", std::string("poster"));
    const Applied plain = apply(process, parameters, input);
    const auto misses = [](const Applied& applied) {
        return std::any_of(applied.cautions.begin(), applied.cautions.end(),
                           [](const std::string& caution) {
                               return caution.find("drew no constellations") != std::string::npos;
                           });
    };
    parameters.set("constellation_names", true);
    const Applied named = apply(process, parameters, input);
    CHECK_FALSE(misses(named));
    // Boundaries given with the layer are not drawn from and not credited either.
    parameters.set("constellations", std::string("ORI 5 10, 6 10, 6 -10, 5 -10"));
    const Applied given = apply(process, parameters, input);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::ranges::equal(named.image.plane(c), plain.image.plane(c)));
        CHECK(std::ranges::equal(given.image.plane(c), plain.image.plane(c)));
    }
    parameters.set("constellations", std::string());
    parameters.set("constellation_borders", true);
    CHECK(misses(apply(process, parameters, input)));
}

TEST_CASE("a step keeps its figures and replays without the file; an older step draws none",
          "[annotation][annotation_figures]") {
    const EmptyCatalogueFolder empty("replay");
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    const SkyPosition centre{83.0, 0.0};
    const Image input = solved_sky(centre);
    const std::vector<ConstellationFigure> figures{
        figure("Ori", {{{82.6, -0.5}, {83.2, 0.3}, {83.5, 0.6}}})};

    ParameterSet parameters = process->default_parameters();
    parameters.set("style", std::string("chart"));
    parameters.set("objects", one_galaxy());
    parameters.set("constellation_borders", false);
    parameters.set("constellation_names", false);
    parameters.set("figures", write_figure_list(figures));
    REQUIRE(parameters.boolean("constellation_lines"));
    const Applied drawn = apply(*process, parameters, input);
    CHECK_FALSE(any_says(drawn.cautions, "constellation lines"));
    ParameterSet without = parameters;
    without.set("constellation_lines", false);
    const Applied plain = apply(*process, without, input);
    CHECK_FALSE(same_pixels(drawn.image, plain.image));

    // The step as stored, read back: the same picture, without the file or a network.
    const ProcessStep step = ProcessStep::from_parameters(parameters, "Annotation");
    const ParameterSet replayed = step.parameter_set(*process);
    CHECK(replayed.text("figures") == parameters.text("figures"));
    CHECK(same_pixels(apply(*process, replayed, input).image, drawn.image));

    // A step stored before the figure lines existed lists neither parameter: Chart does not
    // switch the lines on for it, and its picture is the one without them.
    ProcessStep older;
    older.process = "annotate";
    older.label = "Annotation";
    for (const ParameterAssignment& assignment : step.parameters) {
        if (assignment.parameter != "constellation_lines" && assignment.parameter != "figures") {
            older.parameters.push_back(assignment);
        }
    }
    const ParameterSet old_set = older.parameter_set(*process);
    CHECK(old_set.choice("style") == "chart");
    CHECK_FALSE(old_set.boolean("constellation_lines"));
    CHECK(same_pixels(apply(*process, old_set, input).image, plain.image));
    // A stored set without the boolean stands for its stored default, given.
    CHECK_FALSE(process->stored_parameters().boolean("constellation_lines"));
}

TEST_CASE("without the figure lines the picture is drawn without them and says what to fetch",
          "[annotation][annotation_figures]") {
    const EmptyCatalogueFolder empty("missing");
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    const Image input = solved_sky({83.0, 0.0});
    ParameterSet parameters = process->default_parameters();
    parameters.set("style", std::string("chart"));
    parameters.set("objects", one_galaxy());
    parameters.set("constellation_borders", false);
    parameters.set("constellation_names", false);
    ParameterSet without = parameters;
    without.set("constellation_lines", false);
    const Applied plain = apply(*process, without, input);

    // Nothing stored and nothing kept: drawn without lines, with what to fetch and where.
    const Applied missing = apply(*process, parameters, input);
    CHECK(same_pixels(missing.image, plain.image));
    CHECK(any_says(missing.cautions, "drew no constellation lines"));
    CHECK(any_says(missing.cautions, "--set constellation_lines"));
    CHECK(any_says(missing.cautions, "d3-celestial.constellations.lines.json"));

    // A layer made while they were not stored keeps that, and says how to take them.
    parameters.set("figures", std::string(figure_list_not_stored));
    const Applied kept = apply(*process, parameters, input);
    CHECK(same_pixels(kept.image, plain.image));
    CHECK(any_says(kept.cautions, "not stored when the layer was made"));
    CHECK(any_says(kept.cautions, "empty Figures"));

    // And the field's list asked for directly is refused, naming the set.
    try {
        (void)field_figure_list(
            empty.folder, WorldCoordinates::from_pointing({83.0, 0.0}, 900, 600, 20.0, 0.0, false),
            900, 600);
        FAIL("the figure lines were read from an empty folder");
    } catch (const CatalogueError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("constellation_lines"));
    }
}

// --- The set -------------------------------------------------------------------------------------

/// Serves a fixed text for every address, as a server would, without a network; keeps the
/// addresses asked for.
class OneTextServer final : public HttpTransport {
  public:
    std::vector<std::string> asked;
    std::string text = "not the file\n";

    HttpResponse post(const HttpRequest& /*request*/,
                      const std::atomic<bool>* /*cancel*/) override {
        throw CatalogueError("not a file server");
    }
    [[nodiscard]] bool fetches_files() const override { return true; }
    HttpPartResponse
    get_part(const HttpPartRequest& request, const std::atomic<bool>* /*cancel*/,
             const std::function<void(const TransferProgress&)>& /*received*/) override {
        asked.push_back(request.url);
        const std::string part = text.substr(
            static_cast<std::size_t>(std::min<std::uint64_t>(request.first, text.size())),
            static_cast<std::size_t>(request.length));
        return {206, "application/octet-stream", part, text.size()};
    }
};

TEST_CASE("the figure lines are a set of the download, fetched from d3-celestial and credited",
          "[annotation][annotation_figures]") {
    const ObjectCatalogueSet* set = find_object_catalogue_set(constellation_lines_set_identifier);
    REQUIRE(set != nullptr);
    CHECK_FALSE(set->objects);
    REQUIRE(set->files.size() == 3);
    CHECK(set->files.front().name == "d3-celestial.ReadMe");
    CHECK(set->files.back().name == "d3-celestial.constellations.lines.json");
    for (const ObjectCatalogueFile& file : set->files) {
        CHECK(
            file.url.starts_with("https://raw.githubusercontent.com/ofrohn/d3-celestial/v0.7.32/"));
        CHECK(file.host == "raw.githubusercontent.com");
        CHECK_THAT(file.licence, ContainsSubstring("CC BY 4.0"));
    }
    // Not a set of objects to name in the parameter catalogues.
    CHECK_THROWS_AS(object_catalogue_set_list(std::string(constellation_lines_set_identifier)),
                    CatalogueError);

    // Fetched through the transport given, each file checked: a wrong file is not kept.
    const EmptyCatalogueFolder empty("download");
    OneTextServer server;
    try {
        download_object_catalogue(empty.folder, server, {}, set->files);
        FAIL("a wrong file was kept");
    } catch (const CatalogueError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("d3-celestial.ReadMe"));
    }
    REQUIRE_FALSE(server.asked.empty());
    CHECK(server.asked.front() == set->files.front().url);
    CHECK_FALSE(object_catalogue_state(empty.folder, set->files).complete());
    CHECK_FALSE(std::filesystem::exists(empty.folder / "d3-celestial.ReadMe"));

    // The credit of a picture with figure lines names their sources; the process credits the
    // data.
    const std::string credit = object_catalogue_credit(
        std::vector<std::string>{std::string(constellation_lines_set_identifier)});
    CHECK_THAT(credit, ContainsSubstring("constellation lines: IAU and Sky & Telescope"));
    CHECK_THAT(credit, ContainsSubstring("CC BY 4.0"));
    CHECK_THAT(credit, ContainsSubstring("BSD-3-Clause"));
    CHECK_THAT(credit, ContainsSubstring("d3-celestial"));
    CHECK_THAT(object_catalogue_credit(), !ContainsSubstring("d3-celestial"));
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    const auto& credits = process->declaration().credits;
    CHECK(std::any_of(credits.begin(), credits.end(), [](const Credit& c) {
        return c.kind == CreditKind::data && c.program == "d3-celestial" &&
               c.licence == "BSD-3-Clause";
    }));
}

} // namespace
