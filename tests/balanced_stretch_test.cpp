// SPDX-License-Identifier: GPL-3.0-or-later

#include "test_support.h"

#include <starbench/balanced_stretch.h>
#include <starbench/gpu.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <any>
#include <atomic>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::test::identical;

namespace {

const starbench::Process& balanced() {
    const auto* process = starbench::find_process("balanced_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

// The ten fitted ranks are 10, 20, ..., 100. Their brightness lies exactly on a line
// through (0, 3192/65536). Neither a cold pixel nor the brightest star decides that fit.
Image ramp() {
    Image image(10001, 1, 1);
    for (std::size_t i = 0; i < image.width(); ++i) {
        image.at(i, 0) = static_cast<float>(3192 + i) / 65536.0F;
    }
    image.at(0, 0) = 0.00001F;
    image.at(10000, 0) = 0.75F;
    return image;
}

} // namespace

TEST_CASE("Balanced Stretch fits the tail and maps the sky to the target", "[balanced_stretch]") {
    const Image input = ramp();
    const auto sky = starbench::measure_balanced_stretch(input);
    CHECK(sky.median == 0.125);
    CHECK_THAT(sky.foot, WithinAbs(3192.0 / 65536.0, 1e-14));
    CHECK(sky.peak == 0.75);

    auto set = balanced().default_parameters();
    const auto curve = starbench::balanced_stretch_curve(sky, set);
    CHECK_THAT(curve.black, WithinAbs(2692.0 / 65536.0, 1e-14));
    CHECK(curve.white == 0.75);
    Image output = input;
    balanced().apply(output, set);
    CHECK(output.at(0, 0) == 0.0F);
    CHECK(output.at(1, 0) > 0.0F);
    CHECK(output.at(5000, 0) == 0.20F);
    CHECK(output.at(10000, 0) == 1.0F);
    CHECK(std::is_sorted(output.samples().begin(), output.samples().end()));

    set.set("auto_white", false);
    set.set("shadow_reserve", 0.0);
    set.set("target_median", 0.375);
    set.set("strength", 0.5);
    const auto half = starbench::balanced_stretch_curve(sky, set);
    CHECK_THAT(half.black, WithinAbs(0.5 * sky.foot, 1e-14));
    CHECK(half.white == 1.0);
    output = input;
    balanced().apply(output, set);
    CHECK(output.at(5000, 0) == 0.25F);
    CHECK(output.at(10000, 0) < 1.0F);

    set.set("strength", 0.0);
    output = input;
    balanced().apply(output, set);
    CHECK(identical(input, output));
}

TEST_CASE("Balanced Stretch links channels and ignores empty borders", "[balanced_stretch]") {
    const Image mono = ramp();
    Image input(mono.width() * 3, 1, 3);
    for (std::size_t i = 0; i < mono.width(); ++i) {
        input.at(i, 0, 0) = mono.at(i, 0);
        input.at(i, 0, 1) = mono.at(i, 0) * 0.5F;
    }
    input.at(0, 0, 2) = std::numeric_limits<float>::quiet_NaN();
    input.at(1, 0, 2) = -0.5F;
    input.at(2, 0, 2) = std::numeric_limits<float>::infinity();
    const auto sky = starbench::measure_balanced_stretch(input);
    CHECK(sky.median == 0.09375);
    CHECK_THAT(sky.foot, WithinAbs(1596.0 / 65536.0, 1e-14));
    CHECK(sky.peak == 0.75);
    balanced().apply(input, balanced().default_parameters());
    CHECK(input.at(904, 0, 0) == input.at(5000, 0, 1));
    CHECK(input.at(2952, 0, 0) == 0.20F);
    CHECK(input.at(11000, 0, 1) == 0.0F);
    CHECK(std::isnan(input.at(0, 0, 2)));
    CHECK(input.at(1, 0, 2) == 0.0F);
    CHECK(input.at(2, 0, 2) == 1.0F);
}

TEST_CASE("Balanced Stretch reuses its measurement on reduced previews", "[balanced_stretch]") {
    Image input(401, 501, 1);
    for (std::size_t i = 0; i < input.samples().size(); ++i) {
        input.samples()[i] = static_cast<float>(1 + i % 997) * 1e-8F;
    }
    auto set = balanced().default_parameters();
    ExecutionContext run;
    run.thread_limit = 1;
    std::any measured;
    run.measurements = [&](const std::any& value) { measured = value; };
    Image full = input;
    balanced().apply(full, set, run);
    CHECK_FALSE(balanced().runs_measured(set, std::any(2)));
    set.set("target_median", 0.3);
    set.set("shadow_reserve", 0.2);
    REQUIRE(balanced().runs_measured(set, measured));
    full = input;
    balanced().apply(full, set);
    Image small(21, 1, 1);
    for (std::size_t i = 0; i < small.width(); ++i) {
        small.at(i, 0) = input.samples()[i * 193];
    }
    run.measured = measured;
    run.measurements = [](const std::any&) { FAIL("Re-measured the reduced preview"); };
    balanced().apply(small, set, run);
    for (std::size_t i = 0; i < small.width(); ++i) {
        CHECK(small.at(i, 0) == full.samples()[i * 193]);
    }
}

TEST_CASE("Balanced Stretch leaves a composite whose sky is at white as it is",
          "[balanced_stretch][composite]") {
    // One channel at white is enough, although the mean of the three lies below it.
    Image bright(101, 21, 3);
    std::fill(bright.plane(0).begin(), bright.plane(0).end(), 0.1F);
    std::fill(bright.plane(1).begin(), bright.plane(1).end(), 1.25F);
    std::fill(bright.plane(2).begin(), bright.plane(2).end(), 0.2F);
    bright.at(5, 5, 0) = -0.25F;
    bright.at(6, 5, 0) = std::numeric_limits<float>::quiet_NaN();
    const auto set = balanced().default_parameters();
    Image refused = bright;
    CHECK_THROWS_AS(balanced().apply(refused, set), starbench::ProcessError);
    CHECK_THROWS_AS(starbench::measure_balanced_stretch(bright), starbench::ProcessError);

    std::vector<std::string> cautions;
    std::any measured;
    ExecutionContext run;
    run.composite = true;
    run.cautions = [&](std::string_view text) { cautions.emplace_back(text); };
    run.measurements = [&](const std::any& found) { measured = found; };
    Image layer = bright;
    balanced().apply(layer, set, run);
    CHECK(identical(layer, bright));
    CHECK(cautions == std::vector<std::string>{"Balanced Stretch: the sky is at or above white, "
                                               "so the image is left as it is."});

    // A preview of a part, with what was measured on the whole; without the composite below a
    // layer the same measurement refuses the image.
    REQUIRE(balanced().runs_measured(set, measured));
    ExecutionContext preview;
    preview.composite = true;
    preview.measured = measured;
    Image pixel(1, 1, 3);
    std::fill(pixel.samples().begin(), pixel.samples().end(), 0.3F);
    const Image before = pixel;
    balanced().apply(pixel, set, preview);
    CHECK(identical(pixel, before));
    preview.composite = false;
    CHECK_THROWS_AS(balanced().apply(pixel, set, preview), starbench::ProcessError);

    starbench::test::on_each_device([&](starbench::GpuDevice& device) {
        ExecutionContext context;
        context.composite = true;
        context.gpu.device = &device;
        Image computed = bright;
        balanced().apply(computed, set, context);
        CHECK(identical(computed, bright));
    });
}

TEST_CASE("Balanced Stretch handles a flat sky and refuses unusable data", "[balanced_stretch]") {
    const auto set = balanced().default_parameters();
    Image flat(33, 1, 1);
    std::fill(flat.samples().begin(), flat.samples().end(), 0.002F);
    balanced().apply(flat, set);
    CHECK(flat.at(0, 0) == 0.20F);
    for (float value : {0.0F, -1.0F, 1.0F, 4720.0F}) {
        std::fill(flat.samples().begin(), flat.samples().end(), value);
        const Image before = flat;
        CHECK_THROWS_AS(balanced().apply(flat, set), starbench::ProcessError);
        CHECK(identical(flat, before));
    }
    Image image = ramp();
    std::atomic<bool> stop{true};
    ExecutionContext run;
    run.cancel = &stop;
    CHECK_THROWS_AS(balanced().apply(image, set, run), starbench::ProcessCancelled);
    CHECK(identical(image, ramp()));
}
