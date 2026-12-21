// SPDX-License-Identifier: GPL-3.0-or-later

// What saving to integer samples limits (SaveResult::limited, ExportResult::limited) and how a
// save reports it to its context: once, for every format and integer sample format, never for
// floating point.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/sample_range.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <any>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::FileFormat;
using starbench::Image;
using starbench::SampleFormat;
using starbench::SampleRangeCount;
using starbench::SampleRangeFindings;

namespace {

/// An image of 3 channels with, among samples within 0 to 1, 3 above 1 (highest 2.5), 2 below 0
/// (lowest -0.75), 2 infinite and 1 without a value.
Image outlying_image() {
    Image image(4, 3, 3);
    float value = 0.0F;
    for (float& sample : image.samples()) {
        sample = value;
        value = std::fmod(value + 0.07F, 1.0F);
    }
    const float infinity = std::numeric_limits<float>::infinity();
    image.at(0, 0, 0) = 1.25F;
    image.at(1, 0, 1) = 2.5F;
    image.at(2, 0, 2) = 1.0001F;
    image.at(3, 0, 0) = -0.75F;
    image.at(0, 1, 1) = -0.001F;
    image.at(1, 1, 2) = infinity;
    image.at(2, 1, 0) = -infinity;
    image.at(3, 1, 1) = std::numeric_limits<float>::quiet_NaN();
    return image;
}

void check_outlying_count(const SampleRangeCount& count) {
    CHECK(count.above == 3);
    CHECK(count.highest == 2.5);
    CHECK(count.below == 2);
    CHECK(count.lowest == -0.75);
    CHECK(count.infinite == 2);
    CHECK(count.without_value == 1);
}

/// A context that keeps the cautions and the findings it hears.
struct Heard {
    std::vector<std::string> cautions;
    std::vector<std::any> findings;
    ExecutionContext context() {
        ExecutionContext context;
        context.cautions = [this](std::string_view text) { cautions.emplace_back(text); };
        context.findings = [this](const std::any& found) { findings.push_back(found); };
        return context;
    }
};

std::shared_ptr<const SampleRangeFindings> range_findings(const Heard& heard) {
    REQUIRE(heard.findings.size() == 1);
    const auto* range =
        std::any_cast<std::shared_ptr<const SampleRangeFindings>>(&heard.findings.front());
    REQUIRE(range != nullptr);
    REQUIRE(*range != nullptr);
    return *range;
}

} // namespace

TEST_CASE("saving to integer samples counts and reports what it limits", "[image_io][range]") {
    const auto directory = starbench::test::fresh_directory("saved_sample_range");
    const auto [extension, format] =
        GENERATE(std::pair{".fits", FileFormat::fits}, std::pair{".xisf", FileFormat::xisf},
                 std::pair{".tif", FileFormat::tiff});
    const auto samples = GENERATE(SampleFormat::uint8, SampleFormat::uint16, SampleFormat::uint32);
    if (!starbench::format_available(format)) {
        SKIP("this build has no " << starbench::format_name(format));
    }
    const std::string name = "limited" + std::string(extension);
    INFO(name << " " << starbench::sample_format_name(samples));
    starbench::SaveOptions options;
    options.sample_format = samples;
    Heard heard;
    const starbench::SaveResult result =
        starbench::save_image(outlying_image(), directory / name, options, heard.context());
    check_outlying_count(result.limited);
    // One caution, once, with the counts and the extremes.
    REQUIRE(heard.cautions.size() == 1);
    const std::string& caution = heard.cautions.front();
    CHECK_THAT(caution,
               ContainsSubstring(name + ": written with integer samples (" +
                                 std::string(starbench::sample_format_name(samples)) + ")"));
    CHECK_THAT(caution, ContainsSubstring("3 samples above 1 (the highest 2.5) to 1"));
    CHECK_THAT(caution, ContainsSubstring("2 below 0 (the lowest -0.75) to 0"));
    CHECK_THAT(caution, ContainsSubstring("2 infinite ones to 1 or 0 by sign"));
    CHECK_THAT(caution, ContainsSubstring("1 without a value to 0"));
    CHECK_THAT(caution, ContainsSubstring("a floating-point format (f32) keeps such samples"));
    const auto findings = range_findings(heard);
    CHECK(findings->kind == SampleRangeFindings::Kind::stored);
    CHECK(findings->file == name);
    CHECK(findings->sample_format == starbench::sample_format_name(samples));
    check_outlying_count(findings->count);
    CHECK(findings->warnings == heard.cautions);
    // The file is written all the same, the samples limited.
    const Image loaded = starbench::load_image(directory / name);
    CHECK(loaded.at(1, 0, 1) == 1.0F);
    CHECK(loaded.at(3, 0, 0) == 0.0F);
    CHECK(loaded.at(3, 1, 1) == 0.0F);
}

TEST_CASE("saving as floating point or within 0 to 1 reports nothing", "[image_io][range]") {
    const auto directory = starbench::test::fresh_directory("saved_sample_range_none");
    Heard heard;
    // Floating point keeps the samples outside 0 to 1.
    for (const auto* name : {"float.fits", "float.xisf", "float.tif"}) {
        if (!starbench::format_available(*starbench::format_from_extension(name))) {
            continue;
        }
        const auto result =
            starbench::save_image(outlying_image(), directory / name, {}, heard.context());
        CHECK(result.limited.empty());
    }
    // Integers with every sample within 0 to 1, 0 and 1 included.
    Image within(5, 2, 1);
    float value = 0.0F;
    for (float& sample : within.samples()) {
        sample = std::fmin(value, 1.0F);
        value += 0.125F;
    }
    within.at(4, 1) = 1.0F;
    starbench::SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    CHECK(starbench::save_image(within, directory / "within.fits", options, heard.context())
              .limited.empty());
    CHECK(heard.cautions.empty());
    CHECK(heard.findings.empty());
    // Without a context, the count still comes back.
    check_outlying_count(
        starbench::save_image(outlying_image(), directory / "quiet.fits", options).limited);
}

TEST_CASE("the caution of a save words the parts it has", "[image_io][range]") {
    SampleRangeCount count;
    CHECK(starbench::stored_range_caution("a.tif", "u16", count).empty());
    count.count(1.5F);
    CHECK(starbench::stored_range_caution("a.tif", "u16", count) ==
          "a.tif: written with integer samples (u16), which hold 0 to 1 only, so saving limited 1 "
          "sample above 1 (the highest 1.5) to 1. Written all the same; a floating-point format "
          "(f32) keeps such samples.");
    SampleRangeCount odd;
    odd.count(std::numeric_limits<float>::infinity());
    odd.count(std::numeric_limits<float>::quiet_NaN());
    CHECK(starbench::stored_range_caution("a.fits", "u8", odd) ==
          "a.fits: written with integer samples (u8), which hold 0 to 1 only, so saving limited 1 "
          "infinite sample to 1 or 0 by sign and 1 without a value to 0. Written all the same; a "
          "floating-point format (f32) keeps such samples.");
}

TEST_CASE("an export counts and reports what its integers limit", "[export][range]") {
    const auto directory = starbench::test::fresh_directory("exported_sample_range");
    for (const auto* name : {"limited.png", "limited.jpg"}) {
        INFO(name);
        Heard heard;
        const starbench::ExportResult result =
            starbench::export_image(outlying_image(), directory / name, {}, heard.context());
        check_outlying_count(result.limited);
        REQUIRE(heard.cautions.size() == 1);
        CHECK_THAT(heard.cautions.front(),
                   ContainsSubstring(std::string(name) + ": written with integer samples (u8)"));
        const auto findings = range_findings(heard);
        CHECK(findings->kind == SampleRangeFindings::Kind::stored);
        CHECK(findings->sample_format == "u8");
    }
    // A 16-bit PNG names its samples so; one within 0 to 1 says nothing.
    starbench::ExportOptions sixteen;
    sixteen.png_bits = 16;
    Heard heard;
    starbench::export_image(outlying_image(), directory / "sixteen.png", sixteen, heard.context());
    REQUIRE(heard.cautions.size() == 1);
    CHECK_THAT(heard.cautions.front(), ContainsSubstring("(u16)"));
    Heard quiet;
    Image within(4, 4, 1);
    for (float& sample : within.samples()) {
        sample = 0.5F;
    }
    CHECK(starbench::export_image(within, directory / "within.png", {}, quiet.context())
              .limited.empty());
    CHECK(quiet.cautions.empty());
}
