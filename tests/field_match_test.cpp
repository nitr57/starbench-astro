// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of Match Fields (starbench/field_matching.h and the process field_match): fields rendered
// from a truth sky (mosaic_test_support.h) straight onto boxes of one grid, each with its own
// gain, background and noise, are matched; the corrected fields are compared with the truth, up
// to the gauge (the reference field keeps its values, and here it has none to lose).

#include "mosaic_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/field_matching.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/sky_mosaic.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::FieldBackground;
using starbench::FieldImage;
using starbench::FieldMatch;
using starbench::FieldSolution;
using starbench::GridBox;
using starbench::Image;
using starbench::MatchOptions;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::SkyGrid;
using starbench::SkyPosition;
using starbench::test::GridField;
using starbench::test::TruthSky;

namespace {

const SkyPosition sky_centre{201.4, 41.2};
const SkyGrid sky_grid{sky_centre, 2.0, 0.0};

const Process& matching() { return *starbench::find_process("field_match"); }

/// A sky of many small stars around the grid's tangent point.
TruthSky test_sky(unsigned seed = 3) {
    return starbench::test::truth_sky(sky_centre, 0.2, 2500, 6.0, seed);
}

/// The fields and their truth, without gain, background or noise.
struct Scene {
    std::vector<GridField> layout;
    std::vector<Image> fields;
    std::vector<Image> truth;
};

Scene render(const TruthSky& sky, std::vector<GridField> layout, std::size_t channels = 1) {
    Scene scene;
    for (const GridField& field : layout) {
        scene.fields.push_back(starbench::test::render_grid_field(sky, sky_grid, field, channels));
        scene.truth.push_back(starbench::test::render_on_grid(sky, sky_grid, field.box, channels));
    }
    scene.layout = std::move(layout);
    return scene;
}

std::vector<FieldImage> field_images(const Scene& scene) {
    std::vector<FieldImage> fields;
    for (std::size_t k = 0; k < scene.fields.size(); ++k) {
        fields.push_back(FieldImage{scene.layout[k].name,
                                    std::make_shared<const Image>(scene.fields[k]), nullptr});
    }
    return fields;
}

ExecutionContext with_images(const Scene& scene) {
    auto held = std::make_shared<std::map<std::string, std::shared_ptr<const Image>>>();
    for (std::size_t k = 0; k < scene.fields.size(); ++k) {
        held->emplace(scene.layout[k].name, std::make_shared<const Image>(scene.fields[k]));
    }
    ExecutionContext context;
    context.images = [held](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = held->find(std::string(name));
        return found == held->end() ? nullptr : found->second;
    };
    return context;
}

std::string names_of(const Scene& scene) {
    std::vector<std::string> names;
    for (const GridField& field : scene.layout) {
        names.push_back(field.name);
    }
    return starbench::field_names_text(names);
}

std::vector<Image> corrected(const Scene& scene, const FieldSolution& solution) {
    std::vector<Image> result;
    for (const Image& field : scene.fields) {
        result.push_back(starbench::correct_field(field, solution));
    }
    return result;
}

/// Whether the samples are the same bits (a layer's pixels keep no header).
bool same_samples(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    for (std::size_t c = 0; c < a.channels(); ++c) {
        if (!std::equal(
                a.plane(c).begin(), a.plane(c).end(), b.plane(c).begin(), [](float x, float y) {
                    return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
                })) {
            return false;
        }
    }
    return true;
}

/// The largest error of the smooth part: the mean of a corrected field minus its truth over
/// blocks of 16 x 16 pixels, the largest over blocks and channels.
double smooth_error(const Image& result, const Image& truth) {
    constexpr std::size_t block = 16;
    double largest = 0.0;
    for (std::size_t c = 0; c < result.channels(); ++c) {
        for (std::size_t y0 = 0; y0 + block <= result.height(); y0 += block) {
            for (std::size_t x0 = 0; x0 + block <= result.width(); x0 += block) {
                double sum = 0.0;
                std::size_t count = 0;
                for (std::size_t y = y0; y < y0 + block; ++y) {
                    for (std::size_t x = x0; x < x0 + block; ++x) {
                        const std::size_t i = y * result.width() + x;
                        const float v = result.plane(c)[i];
                        if (std::isfinite(v)) {
                            sum += static_cast<double>(v) - truth.plane(c)[i];
                            ++count;
                        }
                    }
                }
                if (count > 0) {
                    largest = std::max(largest, std::abs(sum / static_cast<double>(count)));
                }
            }
        }
    }
    return largest;
}

/// A plane of the box's coordinates (field_background's terms).
std::array<double, 6> plane(double offset, double across_x, double across_y) {
    return {offset, across_x, across_y, 0.0, 0.0, 0.0};
}

/// The correction that undoes a field's gain and background: 1 / gain and -background / gain.
starbench::ChannelCorrection undoing(const GridField& field, std::size_t channel) {
    starbench::ChannelCorrection correction;
    const double gain = channel < field.gain.size() ? field.gain[channel] : 1.0;
    correction.gain = 1.0 / gain;
    if (channel < field.background.size()) {
        for (std::size_t t = 0; t < 6; ++t) {
            correction.background[t] = -field.background[channel][t] / gain;
        }
    }
    return correction;
}

} // namespace

TEST_CASE("match fields: the solution as text reads back to the same doubles", "[field_match]") {
    FieldSolution solution;
    solution.grid = sky_grid;
    solution.fields.push_back({"Field 1", GridBox{-300, -10, 200, 150}, {{1.0, {}}}});
    solution.fields.push_back(
        {"Panel two (Ha)",
         GridBox{-140, -10, 200, 150},
         {{0.912345678901234, {1e-5, -2.5e-3, 3.0 / 7.0, 0.0, -1e-9, 0.25}}}});
    const std::string text = starbench::field_solution_text(solution);
    std::string problem;
    const auto parsed = starbench::parse_field_solution(text, problem);
    REQUIRE(parsed);
    CHECK(*parsed == solution);
    CHECK_THAT(text, ContainsSubstring("\nfield -140 -10 200 150 1 0.912345678901234"));
    CHECK_THAT(text, ContainsSubstring(" Panel two (Ha)"));

    std::size_t where = 0;
    CHECK_FALSE(starbench::parse_field_solution("", problem, &where));
    CHECK_THAT(problem, ContainsSubstring("Solution set to Solve"));
    CHECK_FALSE(
        starbench::parse_field_solution("grid 1 2 3 4\nfield 0 0 10 10 1 0.5", problem, &where));
    CHECK(where == 13);
    CHECK_FALSE(starbench::parse_field_solution("grid 1 2 3 4\nfield 0 0 10 10 1 -1 0 0 0 0 0 0 A",
                                                problem));
    CHECK_THAT(problem, ContainsSubstring("gain above 0"));
    CHECK_FALSE(starbench::parse_field_solution(
        "grid 1 2 3 4\nfield 0 0 10 10 1 1 0 0 0 0 0 0 A\nfield 0 0 10 10 1 1 0 0 0 0 0 0 B",
        problem));
    CHECK_THAT(problem, ContainsSubstring("same box"));
}

namespace {

/// A 3 x 3 layout of three channels whose gains differ by field and channel, with offsets,
/// slopes and noise; Field 5, in the middle, keeps its values. Every field has overlaps on both
/// sides of its centre along both axes (a corner's overlap below it spans its width), so every
/// slope can be seen.
std::vector<GridField> varied_three_by_three(double noise) {
    std::vector<GridField> layout = starbench::test::grid_layout(3, 3, 200, 150, 60);
    const std::array<double, 9> gains{1.0, 0.9, 1.12, 0.95, 1.0, 0.85, 1.2, 1.04, 0.93};
    for (std::size_t k = 0; k < layout.size(); ++k) {
        GridField& field = layout[k];
        field.noise = noise;
        if (k == 4) {
            continue;
        }
        const double s = static_cast<double>(k);
        for (std::size_t c = 0; c < 3; ++c) {
            const double t = static_cast<double>(c);
            field.gain.push_back(gains[k] * (1.0 + 0.03 * t * std::cos(s)));
            field.background.push_back(plane(0.01 * std::sin(s + t), 0.004 * std::cos(2 * s + t),
                                             -0.003 * std::sin(3 * s - t)));
        }
    }
    return layout;
}

} // namespace

TEST_CASE(
    "match fields: 3 x 3 fields of three channels with gains, planes and noise give the truth",
    "[field_match]") {
    const TruthSky sky = test_sky();
    const double noise = 0.002;
    const std::vector<GridField> layout = varied_three_by_three(noise);
    const Scene scene = render(sky, layout, 3);
    const FieldMatch match = starbench::match_fields(field_images(scene), MatchOptions{});
    const auto& report = match.report;
    for (const std::string& line : starbench::match_report_lines(report)) {
        UNSCOPED_INFO(line);
    }
    REQUIRE(report.fields.size() == 9);
    CHECK(report.fields[4].reference);
    CHECK(report.overlaps.size() == 20);
    CHECK(report.groups.size() == 1);
    CHECK(report.cautions.empty());
    for (std::size_t k = 0; k < 9; ++k) {
        CAPTURE(k);
        const auto& field = report.fields[k];
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            CHECK_FALSE(field.gain_held[c]);
            CHECK(field.stars[c] >= 30);
            if (k != 4) {
                // Within 2.5 times its own error, which is below 1 %.
                CHECK(field.gain_error[c] < 0.01);
                CHECK(std::abs(std::log(field.gain[c] / undoing(layout[k], c).gain)) <
                      2.5 * field.gain_error[c]);
            }
        }
        CHECK_FALSE(field.slope_x_held);
        CHECK_FALSE(field.slope_y_held);
        // The noise after the correction is the noise before times the gain.
        CHECK_THAT(field.noise[0], WithinRel(noise, 0.05));
        CHECK_THAT(field.corrected_noise[1], WithinRel(field.noise[1] * field.gain[1], 1e-12));
    }
    const std::vector<Image> result = corrected(scene, match.solution);
    for (std::size_t k = 0; k < 9; ++k) {
        CAPTURE(k);
        // The block means of the corrected fields are the truth within 0.6 times the noise: the
        // gains are known to about 0.5 %, and the sky (emission and stars in a block) reaches
        // 0.2, which a gain error scales.
        CHECK(smooth_error(result[k], scene.truth[k]) < 0.6 * noise);
    }
    for (const auto& overlap : report.overlaps) {
        CAPTURE(overlap.first, overlap.second);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::abs(overlap.step_after[c]) < 0.1);
        }
        // The overlaps along a side hold many stars, those at a corner a few.
        CHECK(overlap.stars >= (overlap.pixels >= 9000 ? 10U : 2U));
        CHECK(overlap.star_offset < 0.2);
        CHECK(overlap.disagreement < 2.0);
        CHECK_FALSE(overlap.disagrees);
    }

    // Joined, the mosaic is the truth on the canvas.
    std::vector<FieldImage> matched;
    GridBox canvas;
    for (std::size_t k = 0; k < 9; ++k) {
        matched.push_back(
            FieldImage{layout[k].name, std::make_shared<const Image>(result[k]), nullptr});
        canvas = starbench::united(canvas, layout[k].box);
    }
    const starbench::JoinedFields joined = starbench::join_fields(matched, {});
    const Image truth = starbench::test::render_on_grid(sky, sky_grid, canvas, 3);
    CHECK(smooth_error(joined.mosaic, truth) < 0.6 * noise);
    // Join Fields measures the noise of the corrected fields and reports their steps as the
    // match did: the same figures.
    for (std::size_t k = 0; k < 9; ++k) {
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK_THAT(joined.report.fields[k].noise[c],
                       WithinRel(report.fields[k].corrected_noise[c], 0.02));
        }
    }
    REQUIRE(joined.report.overlaps.size() == report.overlaps.size());
    for (std::size_t o = 0; o < report.overlaps.size(); ++o) {
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK_THAT(joined.report.overlaps[o].step[c],
                       WithinAbs(report.overlaps[o].step_after[c], 0.01));
        }
    }
}

TEST_CASE("match fields: over a bright nebula fields of unequal seeing get the right gains",
          "[field_match]") {
    // Two fields of the 2 x 2 show stars of 3 pixels, two of 4, all of the same light, on a nebula
    // of narrow knots that is as bright as the stars.
    // The stars stand far enough apart for the wider ones to be measured alone.
    TruthSky sharp = starbench::test::truth_sky(sky_centre, 0.2, 2500, 8.0, 3);
    sharp.fwhm = 6.0;
    std::mt19937 generator(17);
    const auto uniform = [&] { return static_cast<double>(generator()) / 4294967296.0; };
    for (int k = 0; k < 60; ++k) {
        const double dec = sky_centre.dec + 0.36 * (uniform() - 0.5);
        const double ra = sky_centre.ra + 0.48 * (uniform() - 0.5);
        const double peak = 0.02 + 0.11 * uniform();
        sharp.blobs.push_back(TruthSky::Blob{{ra, dec}, peak, 30.0 + 30.0 * uniform()});
    }
    TruthSky wide = sharp;
    wide.fwhm = 8.0;
    for (auto& star : wide.stars) {
        star.peak *= (sharp.fwhm * sharp.fwhm) / (wide.fwhm * wide.fwhm);
    }
    std::vector<GridField> layout = starbench::test::grid_layout(2, 2, 300, 250, 120);
    const std::array<double, 4> gains{1.0, 0.9, 1.1, 0.95};
    Scene scene;
    for (std::size_t k = 0; k < 4; ++k) {
        layout[k].noise = 0.002;
        layout[k].gain = {gains[k]};
        scene.fields.push_back(starbench::test::render_grid_field(k == 0 || k == 3 ? sharp : wide,
                                                                  sky_grid, layout[k], 1));
    }
    scene.layout = layout;
    MatchOptions options;
    options.reference = layout[0].name;
    const auto& report = starbench::match_fields(field_images(scene), options).report;
    for (const std::string& line : starbench::match_report_lines(report)) {
        UNSCOPED_INFO(line);
    }
    REQUIRE(report.fields.size() == 4);
    for (std::size_t k = 0; k < 4; ++k) {
        CAPTURE(k, report.fields[k].gain[0]);
        CHECK_FALSE(report.fields[k].gain_held[0]);
        CHECK_THAT(report.fields[k].gain[0] * gains[k], WithinAbs(1.0, 0.02));
    }
}

TEST_CASE("match fields: 2 x 2 fields with the mean as the gauge", "[field_match]") {
    const TruthSky sky = test_sky(4);
    std::vector<GridField> layout = starbench::test::grid_layout(2, 2, 200, 150, 60);
    const std::array<double, 4> gains{1.1, 0.9, 1.05, 0.95};
    const std::array<double, 4> offsets{0.01, -0.02, 0.005, 0.005};
    for (std::size_t k = 0; k < 4; ++k) {
        layout[k].gain = {gains[k]};
        layout[k].background = {plane(offsets[k], 0.0, 0.0)};
        layout[k].noise = 0.002;
    }
    const Scene scene = render(sky, layout);
    MatchOptions options;
    options.mean_gauge = true;
    options.background = FieldBackground::constant;
    const FieldMatch match = starbench::match_fields(field_images(scene), options);
    double log_sum = 0.0;
    for (std::size_t k = 0; k < 4; ++k) {
        CHECK_FALSE(match.report.fields[k].reference);
        log_sum += std::log(match.report.fields[k].gain[0]);
        // Relative to each other the gains undo the fields' own.
        CHECK_THAT(match.report.fields[k].gain[0] * gains[k],
                   WithinRel(match.report.fields[0].gain[0] * gains[0], 0.004));
    }
    CHECK_THAT(log_sum, WithinAbs(0.0, 1e-9));
    // The corrected fields agree with each other: each is the truth times one common gain plus
    // one common offset.
    const std::vector<Image> result = corrected(scene, match.solution);
    const double common_gain = match.report.fields[0].gain[0] * gains[0];
    double common_offset = 0.0;
    for (std::size_t k = 0; k < 4; ++k) {
        common_offset +=
            match.report.fields[k].background[0][0] + match.report.fields[k].gain[0] * offsets[k];
    }
    common_offset /= 4.0;
    for (std::size_t k = 0; k < 4; ++k) {
        CAPTURE(k);
        CHECK_THAT(match.report.fields[k].background[0][0] +
                       match.report.fields[k].gain[0] * offsets[k],
                   WithinAbs(common_offset, 1.2e-3));
        Image expected = scene.truth[k];
        for (float& v : expected.plane(0)) {
            v = static_cast<float>(common_gain * v + common_offset);
        }
        CHECK(smooth_error(result[k], expected) < 1.2e-3);
    }
    // The common offset of the mean gauge is the least correction: the mean of the offsets.
    double mean_offset = 0.0;
    for (std::size_t k = 0; k < 4; ++k) {
        mean_offset += match.report.fields[k].background[0][0];
    }
    CHECK_THAT(mean_offset, WithinAbs(0.0, 1e-9));
}

namespace {

/// Solves a 3 x 3 system by elimination with partial pivoting.
std::array<double, 3> solve3(std::array<std::array<double, 4>, 3> m) {
    for (std::size_t i = 0; i < 3; ++i) {
        std::size_t pivot = i;
        for (std::size_t r = i + 1; r < 3; ++r) {
            if (std::abs(m[r][i]) > std::abs(m[pivot][i])) {
                pivot = r;
            }
        }
        std::swap(m[i], m[pivot]);
        for (std::size_t r = 0; r < 3; ++r) {
            if (r != i) {
                const double f = m[r][i] / m[i][i];
                for (std::size_t c = i; c < 4; ++c) {
                    m[r][c] -= f * m[i][c];
                }
            }
        }
    }
    return {m[0][3] / m[0][0], m[1][3] / m[1][1], m[2][3] / m[2][2]};
}

/// Pairwise chaining, as a method that matches each field to the one before it alone would: the
/// plane (in the field's coordinates) that the overlap with the field before, corrected already,
/// gives by least squares over its pixels, added to the field.
std::vector<Image> chained(const Scene& scene) {
    std::vector<Image> result{scene.fields[0]};
    for (std::size_t k = 1; k < scene.fields.size(); ++k) {
        const GridBox& before = scene.layout[k - 1].box;
        const GridBox& box = scene.layout[k].box;
        const GridBox common = starbench::intersected(before, box);
        std::array<std::array<double, 4>, 3> normal{};
        const auto at = [](const GridBox& b, std::int64_t x, std::int64_t y) {
            return static_cast<std::size_t>(y - b.top) * b.width +
                   static_cast<std::size_t>(x - b.left);
        };
        for (std::int64_t y = common.top; y < common.bottom(); ++y) {
            for (std::int64_t x = common.left; x < common.right(); ++x) {
                const double d = static_cast<double>(result.back().plane(0)[at(before, x, y)]) -
                                 static_cast<double>(scene.fields[k].plane(0)[at(box, x, y)]);
                starbench::ChannelCorrection unit;
                const double u = (unit.background = {0, 1, 0, 0, 0, 0},
                                  starbench::field_background(unit, box, x, y));
                const double w = (unit.background = {0, 0, 1, 0, 0, 0},
                                  starbench::field_background(unit, box, x, y));
                const std::array<double, 3> phi{1.0, u, w};
                for (std::size_t i = 0; i < 3; ++i) {
                    for (std::size_t j = 0; j < 3; ++j) {
                        normal[i][j] += phi[i] * phi[j];
                    }
                    normal[i][3] += phi[i] * d;
                }
            }
        }
        const std::array<double, 3> terms = solve3(normal);
        starbench::ChannelCorrection correction;
        correction.background = {terms[0], terms[1], terms[2], 0.0, 0.0, 0.0};
        Image field = scene.fields[k];
        for (std::size_t y = 0; y < box.height; ++y) {
            for (std::size_t x = 0; x < box.width; ++x) {
                field.plane(0)[y * box.width + x] = starbench::corrected_sample(
                    field.plane(0)[y * box.width + x], 1.0,
                    starbench::field_background(correction, box,
                                                box.left + static_cast<std::int64_t>(x),
                                                box.top + static_cast<std::int64_t>(y)));
            }
        }
        result.push_back(std::move(field));
    }
    return result;
}

} // namespace

TEST_CASE("match fields: a chain of 8 fields solved together, and chained pairwise",
          "[field_match]") {
    const TruthSky sky = test_sky(6);
    std::vector<GridField> layout = starbench::test::grid_layout(8, 1, 200, 150, 50);
    const double noise = 0.01;
    for (std::size_t k = 0; k < layout.size(); ++k) {
        GridField& field = layout[k];
        field.noise = noise;
        const double s = static_cast<double>(k);
        // Field 1 keeps its values; the last field's slope across x cannot be seen (its only
        // overlap lies on one side), so it has none.
        if (k > 0) {
            field.background = {plane(0.02 * std::sin(s),
                                      k + 1 < layout.size() ? 0.01 * std::cos(s) : 0.0,
                                      0.005 * std::sin(2 * s))};
        }
    }
    const Scene scene = render(sky, layout);
    MatchOptions options;
    options.gains = false;
    options.reference = "Field 1";
    const FieldMatch match = starbench::match_fields(field_images(scene), options);
    CHECK(match.report.fields[0].reference);
    CHECK(match.report.fields[7].slope_x_held);
    CHECK_FALSE(match.report.fields[7].slope_y_held);
    for (std::size_t k = 0; k < 8; ++k) {
        CHECK(match.report.fields[k].gain[0] == 1.0);
        CHECK(match.report.fields[k].gain_held[0] == (k > 0));
    }
    const std::vector<Image> joint = corrected(scene, match.solution);
    const std::vector<Image> pairwise = chained(scene);
    std::vector<double> joint_error;
    std::vector<double> pairwise_error;
    for (std::size_t k = 0; k < 8; ++k) {
        joint_error.push_back(smooth_error(joint[k], scene.truth[k]));
        pairwise_error.push_back(smooth_error(pairwise[k], scene.truth[k]));
        UNSCOPED_INFO("Field " << k + 1 << ": joint " << joint_error.back() << ", pairwise "
                               << pairwise_error.back());
    }
    // A slope is seen only through the narrow overlaps, about 1e-3 each here: solved together,
    // its errors add up along the chain as a random walk does, and every field stays within the
    // noise of a pixel of the truth (the means of 16 x 16 pixels, whose own noise reaches 1.6e-3);
    // chained pairwise, each field extrapolates the slope of one overlap across its width, and
    // the last is more than four times further off, its error grown twice as fast.
    const double joint_largest = *std::max_element(joint_error.begin(), joint_error.end());
    CHECK(joint_largest < noise);
    CHECK(pairwise_error[7] > 4.0 * joint_error[7]);
    CHECK(pairwise_error[7] / pairwise_error[1] > 2.0 * joint_error[7] / joint_error[1]);

    // Offsets alone are pinned by every overlap to 2.4e-4: no error grows that the means of the
    // blocks would show.
    std::vector<GridField> offsets = layout;
    for (std::size_t k = 1; k < offsets.size(); ++k) {
        offsets[k].background[0][1] = 0.0;
        offsets[k].background[0][2] = 0.0;
    }
    const Scene flat = render(sky, offsets);
    options.background = FieldBackground::constant;
    const FieldMatch constant = starbench::match_fields(field_images(flat), options);
    const std::vector<Image> matched = corrected(flat, constant.solution);
    for (std::size_t k = 0; k < 8; ++k) {
        CAPTURE(k);
        CHECK_FALSE(constant.report.fields[k].slope_x_held);
        CHECK(smooth_error(matched[k], flat.truth[k]) < 0.25 * noise);
        CHECK_THAT(
            constant.report.fields[k].background[0][0],
            WithinAbs(offsets[k].background.empty() ? 0.0 : -offsets[k].background[0][0], 1.5e-3));
    }
}

TEST_CASE("match fields: a field with overlaps on one side keeps that slope; groups apart",
          "[field_match]") {
    const TruthSky sky = test_sky(7);
    std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 200, 150, 60);
    layout[1].noise = layout[0].noise = 0.002;
    layout[1].background = {plane(0.01, 0.0, 0.004)};
    const Scene scene = render(sky, layout);
    const FieldMatch match = starbench::match_fields(field_images(scene), MatchOptions{});
    const auto& second = match.report.fields[1];
    // Its overlap lies left of its centre: the slope across x is held, that across y is seen.
    CHECK(second.slope_x_held);
    CHECK_FALSE(second.slope_y_held);
    CHECK(second.background[0][1] == 0.0);
    CHECK_THAT(second.background[0][2], WithinAbs(-0.004 * second.gain[0], 3e-4));
    CHECK_THAT(second.background[0][0], WithinAbs(-0.01 * second.gain[0], 6e-4));
    const auto lines = starbench::match_report_lines(match.report);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& line) {
        return line.starts_with("Field 2:") &&
               line.find("held at 0 for want of overlaps on both sides: the slope across x") !=
                   std::string::npos;
    }));
    // The reference holds nothing.
    CHECK_FALSE(match.report.fields[0].slope_x_held);
    CHECK_FALSE(match.report.fields[0].slope_y_held);

    // Two pairs that do not touch: each pair is matched on its own, with a warning naming the
    // fields apart.
    std::vector<GridField> apart = starbench::test::grid_layout(4, 1, 200, 150, 60);
    for (std::size_t k = 2; k < 4; ++k) {
        apart[k].box.left += 100;
    }
    apart[1].background = {plane(0.02, 0.0, 0.0)};
    apart[3].background = {plane(-0.015, 0.0, 0.0)};
    for (GridField& field : apart) {
        field.noise = 0.002;
    }
    const Scene groups = render(sky, apart);
    const FieldMatch split = starbench::match_fields(field_images(groups), MatchOptions{});
    REQUIRE(split.report.groups.size() == 2);
    CHECK(split.report.groups[0] == std::vector<std::size_t>{0, 1});
    CHECK(split.report.groups[1] == std::vector<std::size_t>{2, 3});
    CHECK(split.report.fields[0].reference);
    CHECK(split.report.fields[2].reference);
    CHECK(split.report.fields[3].group == 1);
    CHECK_THAT(split.report.fields[1].background[0][0],
               WithinAbs(-0.02 * split.report.fields[1].gain[0], 6e-4));
    CHECK_THAT(split.report.fields[3].background[0][0],
               WithinAbs(0.015 * split.report.fields[3].gain[0], 6e-4));
    REQUIRE_FALSE(split.report.cautions.empty());
    CHECK_THAT(split.report.cautions[0],
               ContainsSubstring("Field 3 and Field 4 overlap each other but none of the other "
                                 "fields"));
}

TEST_CASE("match fields: the report names the held terms of a curved background", "[field_match]") {
    const TruthSky sky = test_sky(7);
    std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 200, 150, 60);
    layout[1].noise = layout[0].noise = 0.002;
    const Scene scene = render(sky, layout);
    MatchOptions options;
    options.background = FieldBackground::curved;
    const FieldMatch match = starbench::match_fields(field_images(scene), options);
    // The overlap lies left of the second field's centre over its whole height: only the bend
    // across y is seen.
    const auto& terms = match.report.fields[1].background[0];
    CHECK(terms[3] == 0.0);
    CHECK(terms[4] == 0.0);
    CHECK(terms[5] != 0.0);
    const auto lines = starbench::match_report_lines(match.report);
    REQUIRE(lines.size() > 2);
    CHECK_THAT(lines[2], ContainsSubstring("curvature held at 0: x^2 and x y;"));
    // The reference holds nothing.
    CHECK_THAT(lines[1], !ContainsSubstring("curvature held"));
}

TEST_CASE("match fields: a star counts only with a full ring in both fields", "[field_match]") {
    // The second field shows its stars a pixel further right, within what still pairs. Stars at
    // growing distances from the right edge of the overlap: the ring of one of them reaches
    // beyond it in the second field only. The pairs do not depend on which field comes first.
    TruthSky sky;
    sky.centre = sky_centre;
    sky.fwhm = 6.0;
    const GridBox box{0, 0, 120, 600};
    const auto solution = sky_grid.solution();
    for (std::size_t k = 0; k < 14; ++k) {
        const auto distance = 8.0 + static_cast<double>(k);
        sky.stars.push_back(
            {solution.pixel_to_sky({120.0 - distance, 25.0 + 40.0 * static_cast<double>(k)}), 0.5});
    }
    Image second = starbench::test::render_on_grid(sky, sky_grid, GridBox{-1, 0, 120, 600});
    const auto noisy = [](Image image, unsigned seed) {
        for (std::size_t i = 0; i < image.plane_size(); ++i) {
            image.plane(0)[i] +=
                static_cast<float>(0.001 * starbench::test::gaussian_deviate(seed, i));
        }
        return image;
    };
    // The first field reaches further right, so that the boxes differ and the overlap ends where
    // the second field does.
    const Image wide =
        noisy(starbench::test::render_on_grid(sky, sky_grid, GridBox{0, 0, 121, 600}), 1);
    second = noisy(second, 2);
    starbench::write_sky_grid(second.metadata(), sky_grid, box);
    const FieldImage a{"A", std::make_shared<const Image>(wide), nullptr};
    const FieldImage b{"B", std::make_shared<const Image>(second), nullptr};
    const auto pairs = [](const std::vector<FieldImage>& fields) {
        const FieldMatch match = starbench::match_fields(fields, MatchOptions{});
        REQUIRE(match.report.overlaps.size() == 1);
        return match.report.overlaps[0].stars;
    };
    const std::size_t forth = pairs({a, b});
    CHECK(forth > 0);
    CHECK(forth < sky.stars.size());
    CHECK(forth == pairs({b, a}));
}

TEST_CASE("match fields: a field without stars in its overlaps keeps a gain of 1, and says so",
          "[field_match]") {
    TruthSky sky = test_sky(8);
    std::vector<GridField> layout = starbench::test::grid_layout(3, 1, 200, 150, 60);
    // No stars where the third field lies: its overlap with the second holds none, as narrowband
    // fields may hold too few.
    const auto solution = sky_grid.solution();
    const GridBox& third = layout[2].box;
    std::erase_if(sky.stars, [&](const starbench::test::MosaicStar& star) {
        const auto at = solution.sky_to_pixel(star.position);
        return at && at->x > static_cast<double>(third.left) - 20.0;
    });
    for (std::size_t k = 0; k < 3; ++k) {
        layout[k].noise = 0.002;
    }
    layout[0].gain = {0.9};
    layout[2].background = {plane(0.01, 0.0, 0.0)};
    const Scene scene = render(sky, layout);
    const FieldMatch match = starbench::match_fields(field_images(scene), MatchOptions{});
    const auto& report = match.report;
    CHECK(report.fields[1].reference);
    CHECK_FALSE(report.fields[0].gain_held[0]);
    CHECK_THAT(report.fields[0].gain[0], WithinRel(1.0 / 0.9, 0.015));
    CHECK(report.fields[2].gain_held[0]);
    CHECK(report.fields[2].gain[0] == 1.0);
    CHECK(report.fields[2].stars[0] < starbench::gain_star_minimum);
    CHECK(std::isnan(report.fields[2].gain_error[0]));
    REQUIRE(report.cautions.size() == 1);
    CHECK_THAT(report.cautions[0], ContainsSubstring("The gain of Field 3 stays 1"));
    CHECK_THAT(report.cautions[0], ContainsSubstring("fewer than 5 stars"));
    // Its background is matched all the same: the steps are gone.
    CHECK_THAT(report.fields[2].background[0][0], WithinAbs(-0.01, 2e-3));
    for (const auto& overlap : report.overlaps) {
        CHECK(std::abs(overlap.step_after[0]) < 0.2);
    }
    const auto lines = starbench::match_report_lines(report);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& line) {
        return line.starts_with("Field 3:") && line.find(" held)") != std::string::npos;
    }));

    // Without gains every gain stays 1 and no caution is given for it.
    MatchOptions plain;
    plain.gains = false;
    const FieldMatch offsets = starbench::match_fields(field_images(scene), plain);
    CHECK(offsets.report.cautions.empty());
    for (const auto& field : offsets.report.fields) {
        CHECK(field.gain[0] == 1.0);
    }
}

TEST_CASE("match fields: a field whose background the model cannot hold is named",
          "[field_match]") {
    const TruthSky sky = test_sky(9);
    std::vector<GridField> layout = starbench::test::grid_layout(3, 3, 200, 150, 60);
    for (GridField& field : layout) {
        field.noise = 0.002;
    }
    // Field 5 has a bowl of ten times the noise: no plane of it fits any of its neighbours.
    layout[4].background = {{0.0, 0.0, 0.0, 0.02, 0.0, 0.02}};
    layout[2].background = {plane(0.01, 0.003, -0.002)};
    const Scene scene = render(sky, layout);
    MatchOptions options;
    options.gains = false;
    options.reference = "Field 1";
    const FieldMatch match = starbench::match_fields(field_images(scene), options);
    const auto& report = match.report;
    CHECK(report.fields[4].fits_no_neighbour);
    for (std::size_t k = 0; k < 9; ++k) {
        CAPTURE(k);
        if (k != 4) {
            CHECK_FALSE(report.fields[k].fits_no_neighbour);
            CHECK(report.fields[k].misfit < report.fields[4].misfit);
        }
    }
    for (const auto& overlap : report.overlaps) {
        CAPTURE(overlap.first, overlap.second);
        if (overlap.first != 4 && overlap.second != 4) {
            CHECK_FALSE(overlap.disagrees);
        }
    }
    CHECK(std::any_of(report.cautions.begin(), report.cautions.end(), [](const std::string& c) {
        return c.starts_with("Field 5 fits none of its neighbours");
    }));
    // A curved background holds it.
    options.background = FieldBackground::curved;
    const FieldMatch curved = starbench::match_fields(field_images(scene), options);
    CHECK_FALSE(curved.report.fields[4].fits_no_neighbour);
    CHECK(curved.report.fields[4].misfit < 2.0);
    CHECK_THAT(curved.report.fields[4].background[0][3], WithinAbs(-0.02, 2e-3));
    CHECK_THAT(curved.report.fields[4].background[0][5], WithinAbs(-0.02, 2e-3));
}

TEST_CASE("match fields: fields of different pixel scales reprojected onto one grid",
          "[field_match]") {
    const TruthSky sky = test_sky(10);
    std::vector<starbench::test::FieldCut> cuts =
        starbench::test::layout(sky_centre, 2, 1, 0.3, 2.0, 0.0, false, 240, 180);
    cuts[1].scale = 2.6;
    cuts[1].gain = 1.1;
    cuts[1].offset = 0.01;
    for (auto& cut : cuts) {
        cut.noise = 0.002;
    }
    std::vector<Image> fields;
    std::vector<starbench::FieldOutline> outlines;
    for (const auto& cut : cuts) {
        fields.push_back(starbench::test::render_field(sky, cut));
        outlines.push_back(starbench::field_outline(cut.name, fields.back().metadata(),
                                                    fields.back().width(), fields.back().height()));
    }
    const auto plan = starbench::plan_sky_grid(outlines, starbench::GridOrientation::north_up);
    std::vector<FieldImage> placed;
    for (std::size_t k = 0; k < 2; ++k) {
        placed.push_back(FieldImage{cuts[k].name,
                                    std::make_shared<const Image>(starbench::reproject_to_sky_grid(
                                        fields[k], cuts[k].name, plan.grid, {})),
                                    nullptr});
    }
    const FieldMatch match = starbench::match_fields(placed, MatchOptions{});
    CHECK(match.report.fields[0].reference);
    const auto& second = match.report.fields[1];
    CHECK_FALSE(second.gain_held[0]);
    CHECK_THAT(second.gain[0], WithinRel(1.0 / 1.1, 0.01));
    CHECK_THAT(second.background[0][0], WithinAbs(-0.01 / 1.1, 1e-3));
    CHECK(std::abs(match.report.overlaps[0].step_before[0]) > 5.0);
    CHECK(std::abs(match.report.overlaps[0].step_after[0]) < 0.3);
}

TEST_CASE("match fields: what it refuses, with what to do", "[field_match]") {
    const TruthSky sky = test_sky();
    const std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 200, 150, 60);
    const Scene scene = render(sky, layout);
    std::vector<FieldImage> fields = field_images(scene);

    CHECK_THROWS_WITH(starbench::match_fields(std::span(fields).first(1), {}),
                      ContainsSubstring("at least two images on one sky grid"));
    // Not on a grid.
    Image loose = scene.fields[1];
    loose.metadata() = {};
    std::vector<FieldImage> unplaced{fields[0], {"Loose", std::make_shared<Image>(loose), nullptr}};
    CHECK_THAT(starbench::match_fields_problem(unplaced),
               ContainsSubstring("Loose is not on a sky grid: apply Reproject to Sky Grid"));
    // On another grid.
    Image other = scene.fields[1];
    starbench::write_sky_grid(other.metadata(), SkyGrid{sky_centre, 2.5, 0.0}, layout[1].box);
    std::vector<FieldImage> two_grids{fields[0],
                                      {"Other", std::make_shared<Image>(other), nullptr}};
    CHECK_THROWS_WITH(starbench::match_fields(two_grids, {}),
                      ContainsSubstring("lie on different sky grids"));
    // Other channels.
    const Image colour = starbench::test::render_grid_field(sky, sky_grid, layout[1], 3);
    std::vector<FieldImage> mixed{fields[0], {"Colour", std::make_shared<Image>(colour), nullptr}};
    CHECK_THAT(starbench::match_fields_problem(mixed),
               ContainsSubstring("match the fields of each filter on their own"));
    // The same box twice: two filters of one field.
    std::vector<FieldImage> twice{fields[0], {"Again", fields[0].image, nullptr}};
    CHECK_THAT(starbench::match_fields_problem(twice), ContainsSubstring("take the same box"));
    // A reference that is not among the fields.
    MatchOptions options;
    options.reference = "Field 9";
    CHECK_THROWS_WITH(starbench::match_fields(fields, options),
                      ContainsSubstring("The reference Field 9 is not among the fields"));

    // A solution corrects only the fields of its own grid and boxes, of their channels.
    const FieldMatch match = starbench::match_fields(fields, {});
    CHECK_THROWS_WITH(starbench::correct_field(loose, match.solution),
                      ContainsSubstring("this image lies on none"));
    CHECK_THROWS_WITH(starbench::correct_field(other, match.solution),
                      ContainsSubstring("another sky grid"));
    GridField moved = layout[1];
    moved.box.left += 7;
    const Image elsewhere = starbench::test::render_grid_field(sky, sky_grid, moved);
    CHECK_THROWS_WITH(starbench::correct_field(elsewhere, match.solution),
                      ContainsSubstring("is not one of the fields of the solution"));
    const Image wide = starbench::test::render_grid_field(sky, sky_grid, layout[1], 3);
    CHECK_THROWS_WITH(starbench::correct_field(wide, match.solution),
                      ContainsSubstring("holds 1 channel for Field 2"));
}

TEST_CASE(
    "match fields: the corrected field keeps NaN, scales its noise keywords and says what it did",
    "[field_match]") {
    const TruthSky sky = test_sky();
    const std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 200, 150, 60);
    Image field = starbench::test::render_grid_field(sky, sky_grid, layout[1], 2);
    field.plane(1)[17] = std::numeric_limits<float>::quiet_NaN();
    field.metadata().keywords.push_back({"NOISE00", 0.004, "noise"});
    field.metadata().keywords.push_back({"MNOISE01", std::int64_t{2}, "noise"});
    FieldSolution solution;
    solution.grid = sky_grid;
    solution.fields.push_back(
        {"Field 2", layout[1].box, {{0.5, {0.1, 0, 0, 0, 0, 0}}, {2.0, {0, 0, 0, 0, 0, 0}}}});
    const Image result = starbench::correct_field(field, solution);
    CHECK(std::isnan(result.plane(1)[17]));
    CHECK(result.plane(0)[3] == starbench::corrected_sample(field.plane(0)[3], 0.5, 0.1));
    CHECK(result.plane(1)[3] == field.plane(1)[3] * 2.0F);
    const auto& keywords = result.metadata().keywords;
    const auto value = [&keywords](const std::string& name) {
        for (const auto& keyword : keywords) {
            if (keyword.name == name) {
                return keyword.value;
            }
        }
        return starbench::HeaderValue{};
    };
    CHECK(std::get<double>(value("NOISE00")) == 0.002);
    CHECK(std::get<double>(value("MNOISE01")) == 4.0);
    CHECK(std::any_of(keywords.begin(), keywords.end(), [](const auto& keyword) {
        return keyword.name == "HISTORY" &&
               keyword.comment.starts_with("Match Fields: Field 2 gain 0.5, 2");
    }));
    // An identity copies every bit.
    solution.fields[0].channels = {{}, {}};
    const Image same = starbench::correct_field(field, solution);
    for (std::size_t c = 0; c < 2; ++c) {
        for (std::size_t i = 0; i < field.plane_size(); ++i) {
            const float a = same.plane(c)[i];
            const float b = field.plane(c)[i];
            CHECK(((std::isnan(a) && std::isnan(b)) || a == b));
        }
    }
}

TEST_CASE("match fields, the process: settled solution, Apply to All, process icons, undo, redo "
          "and replay",
          "[field_match][document]") {
    const TruthSky sky = test_sky(11);
    std::vector<GridField> layout = starbench::test::grid_layout(2, 2, 200, 150, 60);
    for (std::size_t k = 0; k < 4; ++k) {
        layout[k].noise = 0.002;
        layout[k].background = {plane(0.005 * static_cast<double>(k), 0.0, 0.0)};
    }
    layout[3].gain = {1.1};
    const Scene scene = render(sky, layout);
    ParameterSet parameters = matching().default_parameters();
    parameters.set(std::string(starbench::fields_parameter), names_of(scene));
    CHECK(matching().needs_images(parameters));
    CHECK(matching().declaration().applies_to_named_images == starbench::fields_parameter);
    CHECK(matching().declaration().reads_metadata);
    CHECK(matching().declaration().settles_images);

    // Settled: the whole solution, the same whichever field is settled, as Apply to All Fields
    // settles every one of them.
    const FieldMatch match = starbench::match_fields(field_images(scene), MatchOptions{});
    ExecutionContext context = with_images(scene);
    std::vector<std::string> messages;
    context.messages = [&messages](std::string_view message) { messages.emplace_back(message); };
    context.target_name = "Field 3";
    const starbench::Settlement settled = matching().settle(scene.fields[2], parameters, context);
    CHECK(settled.parameters.choice("solution") == "given");
    CHECK_FALSE(matching().needs_images(settled.parameters));
    std::string problem;
    const auto given =
        starbench::parse_field_solution(settled.parameters.text("given_solution"), problem);
    REQUIRE(given);
    CHECK(*given == match.solution);
    REQUIRE_FALSE(messages.empty());
    CHECK_THAT(messages[0], ContainsSubstring("Match Fields: 4 fields, 6 overlaps"));
    CHECK_THAT(messages.back(), ContainsSubstring("Match Fields: Field 3 gain"));
    for (std::size_t k = 0; k < 4; ++k) {
        ExecutionContext each = with_images(scene);
        each.target_name = layout[k].name;
        CHECK(matching().settle(scene.fields[k], parameters, each).parameters ==
              settled.parameters);
    }

    // Applied unsettled (the command line) and settled, the same field.
    const std::vector<Image> expected = corrected(scene, match.solution);
    Image direct = scene.fields[2];
    matching().apply(direct, parameters, with_images(scene));
    CHECK(starbench::test::identical(direct, expected[2]));
    Image replayed = scene.fields[2];
    matching().apply(replayed, settled.parameters);
    CHECK(starbench::test::identical(replayed, expected[2]));

    // A document keeps the settled solution; undo and redo give the same pixels.
    starbench::Document document(scene.fields[2]);
    document.apply(matching(), parameters, context);
    CHECK(same_samples(*document.layer_at(0).pixels(), expected[2]));
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    CHECK(sequence.steps[0].parameter_set(matching()).choice("solution") == "given");
    CHECK_THAT(document.history()[0].description, ContainsSubstring("4 fields"));
    document.undo();
    CHECK(same_samples(*document.layer_at(0).pixels(), scene.fields[2]));
    document.redo();
    CHECK(same_samples(*document.layer_at(0).pixels(), expected[2]));

    // The step's process icon (its sequence) on every field, without reading any other image,
    // corrects each as Apply to All Fields does; a saved history replays the same way.
    for (std::size_t k = 0; k < 4; ++k) {
        CAPTURE(k);
        starbench::Document other(scene.fields[k]);
        other.replay(sequence);
        CHECK(same_samples(*other.layer_at(0).pixels(), expected[k]));
    }

    // Applied to an image that is not among the fields, or to a field of another mosaic, the
    // step says what to do.
    ExecutionContext stranger = with_images(scene);
    stranger.target_name = "Image 9";
    Image refused = scene.fields[0];
    CHECK_THROWS_WITH(matching().apply(refused, parameters, stranger),
                      ContainsSubstring("Image 9 is not among the fields to match: add it to "
                                        "Fields"));
    CHECK(starbench::test::identical(refused, scene.fields[0]));
    GridField moved = layout[0];
    moved.box.top -= 500;
    Image elsewhere = starbench::test::render_grid_field(sky, sky_grid, moved);
    CHECK_THROWS_WITH(matching().apply(elsewhere, settled.parameters),
                      ContainsSubstring("not one of the fields of the solution"));
    CHECK_THROWS_WITH(matching().apply(elsewhere, parameters, with_images(scene)),
                      ContainsSubstring("not one of the fields to match"));
    // A reference that is not among the fields is a problem of the parameters.
    ParameterSet named = parameters;
    named.set("reference", std::string("field"));
    named.set("reference_field", std::string("Field 7"));
    CHECK_THAT(matching().check(named).value_or(""),
               ContainsSubstring("The reference field Field 7 is not among the fields"));
    named.set("reference_field", std::string(" Field 4 "));
    CHECK_FALSE(matching().check(named));
    // A given solution that is not one points at its line.
    ParameterSet broken = settled.parameters;
    broken.set("given_solution", std::string("grid 1 2 3 4\nfield 1"));
    const auto broken_problem = matching().check_problem(broken);
    REQUIRE(broken_problem);
    CHECK_THAT(broken_problem->message, ContainsSubstring("A field line needs its box"));
    REQUIRE(broken_problem->position);
    CHECK(broken_problem->position->offset == 13);
}

TEST_CASE("match fields, the process: a layer mask is refused, solved or given",
          "[field_match][document]") {
    const TruthSky sky = starbench::test::truth_sky(sky_centre, 0.12, 900, 6.0, 13);
    std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 140, 110, 60);
    layout[1].background = {plane(0.01, 0.0, 0.0)};
    const Scene scene = render(sky, layout);
    ParameterSet parameters = matching().default_parameters();
    parameters.set(std::string(starbench::fields_parameter), names_of(scene));
    ExecutionContext context = with_images(scene);
    context.target_name = "Field 2";
    const ParameterSet given = matching().settle(scene.fields[1], parameters, context).parameters;

    Image mask(scene.fields[1].width(), scene.fields[1].height(), 1);
    for (std::size_t i = 0; i < mask.sample_count(); ++i) {
        mask.samples()[i] = static_cast<float>(i % 5) / 4.0F;
    }
    starbench::Document document(scene.fields[1]);
    const starbench::LayerId layer = document.active_layer();
    document.set_layer_mask(layer, mask);
    const std::size_t steps = document.history().size();
    // The mask has the size of the field, but no place on the sky grid.
    document.set_active_layer(layer, true);
    REQUIRE(document.mask_selected());
    for (const ParameterSet& set : {parameters, given}) {
        CAPTURE(set.choice("solution"));
        CHECK_THROWS_WITH(document.apply(matching(), set, context),
                          ContainsSubstring("Match Fields corrects a field on a sky grid, and this "
                                            "image lies on none"));
        CHECK(document.history().size() == steps);
        CHECK(same_samples(*document.layer_at(0).mask(), mask));
        CHECK(same_samples(*document.layer_at(0).pixels(), scene.fields[1]));
    }
    // The same step on the pixels of the layer goes through and leaves the mask.
    document.set_active_layer(layer, false);
    document.apply(matching(), given);
    CHECK(document.history().size() == steps + 1);
    CHECK_FALSE(same_samples(*document.layer_at(0).pixels(), scene.fields[1]));
    CHECK(same_samples(*document.layer_at(0).mask(), mask));
}

// The generic tests of every process (process_test.cpp) run on images without a solution, which
// this process refuses (test_support.h, builtin_processes); the same checks on fields of a grid.
TEST_CASE("match fields, the process: threads, progress and cancelling", "[field_match]") {
    const TruthSky sky = test_sky(12);
    std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 211, 157, 70);
    layout[1].background = {plane(0.01, 0.0, 0.0), plane(0.02, 0.0, 0.0), plane(0.0, 0, 0)};
    layout[1].gain = {1.1, 0.9, 1.0};
    for (GridField& field : layout) {
        field.noise = 0.01;
    }
    const Scene scene = render(sky, layout, 3);
    ParameterSet parameters = matching().default_parameters();
    parameters.set(std::string(starbench::fields_parameter), names_of(scene));
    const Image& original = scene.fields[1];
    ExecutionContext one = with_images(scene);
    one.thread_limit = 1;
    Image single = original;
    matching().apply(single, parameters, one);
    for (const unsigned threads : {2U, 3U, 0U}) {
        ExecutionContext several = with_images(scene);
        several.thread_limit = threads;
        Image result = original;
        matching().apply(result, parameters, several);
        CHECK(starbench::test::identical(result, single));
    }
    std::vector<double> reported;
    ExecutionContext watched = with_images(scene);
    watched.progress = [&reported](double fraction) { reported.push_back(fraction); };
    Image watched_image = original;
    matching().apply(watched_image, parameters, watched);
    REQUIRE_FALSE(reported.empty());
    CHECK(std::is_sorted(reported.begin(), reported.end()));
    CHECK(reported.back() == 1.0);
    const std::atomic<bool> cancelled{true};
    ExecutionContext stopped = with_images(scene);
    stopped.cancel = &cancelled;
    Image kept = original;
    CHECK_THROWS_AS(matching().apply(kept, parameters, stopped), starbench::ProcessCancelled);
    CHECK(starbench::test::identical(kept, original));
    std::atomic<bool> started{false};
    ExecutionContext midway = with_images(scene);
    midway.cancel = &started;
    midway.progress = [&started](double fraction) {
        if (fraction > 0.0) {
            started = true;
        }
    };
    Image half = original;
    try {
        matching().apply(half, parameters, midway);
        CHECK(starbench::test::identical(half, single));
    } catch (const starbench::ProcessCancelled&) {
        CHECK(starbench::test::identical(half, original));
    }
    // After a cancelled solve the next one solves again.
    Image again = original;
    matching().apply(again, parameters, with_images(scene));
    CHECK(starbench::test::identical(again, single));
}

TEST_CASE("match fields, the process: Join Fields' noise weights follow the corrected noise",
          "[field_match][sky_mosaic]") {
    const TruthSky sky = test_sky(13);
    std::vector<GridField> layout = starbench::test::grid_layout(2, 1, 200, 150, 60);
    layout[0].noise = 0.002;
    layout[1].noise = 0.002;
    layout[1].gain = {2.0};
    const Scene scene = render(sky, layout);
    // Before: equal noise, equal weights. After: the second field's noise is halved with its
    // values, and Join Fields gives it four times the weight.
    const starbench::JoinedFields before = starbench::join_fields(field_images(scene), {});
    CHECK_THAT(before.report.fields[1].weight[0], WithinRel(1.0, 0.05));
    const FieldMatch match = starbench::match_fields(field_images(scene), MatchOptions{});
    CHECK_THAT(match.report.fields[1].gain[0], WithinRel(0.5, 0.01));
    CHECK_THAT(match.report.fields[1].corrected_noise[0], WithinRel(0.001, 0.05));
    const std::vector<Image> result = corrected(scene, match.solution);
    std::vector<FieldImage> matched;
    for (std::size_t k = 0; k < 2; ++k) {
        matched.push_back(
            FieldImage{layout[k].name, std::make_shared<const Image>(result[k]), nullptr});
    }
    const starbench::JoinedFields after = starbench::join_fields(matched, {});
    CHECK_THAT(after.report.fields[1].noise[0],
               WithinRel(match.report.fields[1].corrected_noise[0], 0.02));
    CHECK_THAT(after.report.fields[0].weight[0], WithinRel(0.25, 0.05));
    CHECK(after.report.fields[1].weight[0] == 1.0);
}
