// SPDX-License-Identifier: GPL-3.0-or-later

// crop. Expected results are written out from the definition: the sample at x, y of the result
// is the sample at left + x, top + y of the input, in every channel; CRPIX1 and CRPIX2 go down
// by Left and Top.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <variant>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& crop() {
    const Process* process = starbench::find_process("crop");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet rectangle(std::int64_t left, std::int64_t top, std::int64_t width,
                       std::int64_t height) {
    ParameterSet set = crop().default_parameters();
    set.set("left", left);
    set.set("top", top);
    set.set("width", width);
    set.set("height", height);
    return set;
}

/// An image whose samples tell where they are: channel * 10000 + y * 100 + x.
Image numbered(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = static_cast<float>(c * 10000 + y * 100 + x);
            }
        }
    }
    return image;
}

/// Whether result is the rectangle of input, sample for sample and bit for bit.
bool is_rectangle_of(const Image& result, const Image& input, std::size_t left, std::size_t top,
                     std::size_t width, std::size_t height) {
    if (result.width() != width || result.height() != height ||
        result.channels() != input.channels()) {
        return false;
    }
    for (std::size_t c = 0; c < input.channels(); ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                if (std::bit_cast<std::uint32_t>(result.at(x, y, c)) !=
                    std::bit_cast<std::uint32_t>(input.at(left + x, top + y, c))) {
                    return false;
                }
            }
        }
    }
    return true;
}

/// The message of the ProcessError the crop throws, and checks that the image is left as it was.
std::string refusal(const Image& original, const ParameterSet& set) {
    Image image = original;
    std::string message;
    try {
        crop().apply(image, set);
    } catch (const starbench::ProcessError& error) {
        message = error.what();
    }
    CHECK(starbench::test::identical(image, original));
    return message;
}

} // namespace

TEST_CASE("crop declares a rectangle in pixels", "[crop]") {
    const auto& declaration = crop().declaration();
    CHECK(declaration.label == "Crop");
    CHECK_FALSE(declaration.keeps_size);
    // The mode comes first; its default is the rectangle in pixels of the first version, whose
    // four parameters follow with their meaning, so that stored sets replay as they did.
    REQUIRE(declaration.parameters.size() > 5);
    CHECK(declaration.parameters[0].identifier == "mode");
    CHECK(crop().default_parameters().choice("mode") == "rectangle");
    const char* names[] = {"left", "top", "width", "height"};
    for (std::size_t i = 0; i < 4; ++i) {
        CAPTURE(i);
        const auto& parameter = declaration.parameters[i + 1];
        CHECK(parameter.identifier == names[i]);
        CHECK_FALSE(parameter.advanced);
        const auto& kind = std::get<starbench::IntegerParameter>(parameter.kind);
        CHECK(kind.default_value == 0);
        CHECK(kind.minimum == 0);
        CHECK(kind.maximum == 1'000'000);
        CHECK(kind.unit == "px");
    }
    ParameterSet set = crop().default_parameters();
    CHECK_THROWS_AS(set.set("left", std::int64_t{-1}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("width", std::int64_t{1'000'001}), starbench::ParameterError);
    // Whether a rectangle fits depends on the image, so no combination is refused in advance.
    CHECK_FALSE(crop().check(rectangle(1'000'000, 1'000'000, 1'000'000, 1'000'000)).has_value());
}

TEST_CASE("crop keeps the rectangle and nothing else", "[crop]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        const Image original = numbered(7, 5, channels);

        Image image = original;
        crop().apply(image, rectangle(2, 1, 3, 2));
        REQUIRE(image.width() == 3);
        REQUIRE(image.height() == 2);
        REQUIRE(image.channels() == channels);
        // Written out: row 1, columns 2 to 4, and row 2.
        CHECK(image.at(0, 0) == 102.0F);
        CHECK(image.at(2, 0) == 104.0F);
        CHECK(image.at(0, 1) == 202.0F);
        CHECK(image.at(2, 1) == 204.0F);
        CHECK(image.at(1, 1, channels - 1) == static_cast<float>((channels - 1) * 10000 + 203));
        CHECK(is_rectangle_of(image, original, 2, 1, 3, 2));

        // A width or height of 0 reaches the right or bottom edge.
        image = original;
        crop().apply(image, rectangle(2, 1, 0, 0));
        CHECK(is_rectangle_of(image, original, 2, 1, 5, 4));
        image = original;
        crop().apply(image, rectangle(0, 3, 4, 0));
        CHECK(is_rectangle_of(image, original, 0, 3, 4, 2));

        // The last pixel alone, and a single row and column.
        image = original;
        crop().apply(image, rectangle(6, 4, 1, 1));
        CHECK(is_rectangle_of(image, original, 6, 4, 1, 1));
        image = original;
        crop().apply(image, rectangle(0, 2, 7, 1));
        CHECK(is_rectangle_of(image, original, 0, 2, 7, 1));
        image = original;
        crop().apply(image, rectangle(3, 0, 1, 5));
        CHECK(is_rectangle_of(image, original, 3, 0, 1, 5));

        // The whole image, given in full or by the defaults, stays as it is.
        image = original;
        crop().apply(image, rectangle(0, 0, 7, 5));
        CHECK(starbench::test::identical(image, original));
        image = original;
        crop().apply(image, crop().default_parameters());
        CHECK(starbench::test::identical(image, original));
    }

    // A one-pixel image can only be kept whole.
    Image pixel(1, 1, 3);
    pixel.at(0, 0, 1) = 0.25F;
    const Image before = pixel;
    crop().apply(pixel, crop().default_parameters());
    CHECK(starbench::test::identical(pixel, before));
    crop().apply(pixel, rectangle(0, 0, 1, 1));
    CHECK(starbench::test::identical(pixel, before));
    CHECK_THAT(refusal(before, rectangle(1, 0, 0, 0)),
               ContainsSubstring("the image is 1 x 1 pixels"));
}

TEST_CASE("crop refuses a rectangle outside the image and names the image size", "[crop]") {
    const Image original = numbered(7, 5, 3);
    CHECK(refusal(original, rectangle(7, 0, 0, 0)) ==
          "Crop: the image is 7 x 5 pixels, so Left (7) must be below its width, 7.");
    CHECK(refusal(original, rectangle(0, 5, 0, 0)) ==
          "Crop: the image is 7 x 5 pixels, so Top (5) must be below its height, 5.");
    CHECK(refusal(original, rectangle(3, 0, 5, 0)) ==
          "Crop: the image is 7 x 5 pixels, but Left 3 plus Width 5 is 8, beyond its right edge. "
          "From Left 3 the width can be at most 4.");
    CHECK(refusal(original, rectangle(0, 2, 0, 4)) ==
          "Crop: the image is 7 x 5 pixels, but Top 2 plus Height 4 is 6, beyond its bottom edge. "
          "From Top 2 the height can be at most 3.");
    // The largest values the parameters allow.
    CHECK_THAT(refusal(original, rectangle(0, 0, 1'000'000, 1'000'000)),
               ContainsSubstring("the width can be at most 7"));
    CHECK_THAT(refusal(original, rectangle(1'000'000, 1'000'000, 1'000'000, 1'000'000)),
               ContainsSubstring("Left (1000000) must be below its width"));
}

TEST_CASE("crop checks a rectangle against the size of an image before it runs", "[crop]") {
    const starbench::ImageSize size{7, 5, 3};
    const Image original = numbered(7, 5, 3);
    // The same messages as the run gives, for every way the rectangle can miss the image.
    for (const ParameterSet& set :
         {rectangle(7, 0, 0, 0), rectangle(0, 5, 0, 0), rectangle(3, 0, 5, 0),
          rectangle(0, 2, 0, 4), rectangle(0, 0, 1'000'000, 1'000'000)}) {
        const auto problem = crop().check_for(set, size);
        REQUIRE(problem.has_value());
        CHECK(*problem == refusal(original, set));
        // The parameters themselves are fine: check, which does not know the image, accepts
        // them.
        CHECK_FALSE(crop().check(set).has_value());
    }
    CHECK_FALSE(crop().check_for(rectangle(0, 0, 0, 0), size).has_value());
    CHECK_FALSE(crop().check_for(rectangle(2, 1, 5, 4), size).has_value());
    CHECK_FALSE(crop().check_for(rectangle(6, 4, 1, 1), size).has_value());
    // Only the width and height matter, not the number of channels (masks are single-channel).
    CHECK_FALSE(crop().check_for(rectangle(2, 1, 5, 4), starbench::ImageSize{7, 5, 1}).has_value());
    // A smaller image: the rectangle that fitted does not fit any more.
    CHECK(crop().check_for(rectangle(2, 1, 5, 4), starbench::ImageSize{5, 4, 3}) ==
          "Crop: the image is 5 x 4 pixels, but Left 2 plus Width 5 is 7, beyond its right edge. "
          "From Left 2 the width can be at most 3.");
}

TEST_CASE("processes that do not depend on the image size accept every size", "[crop][process]") {
    const Process* midtone = starbench::find_process("midtone_stretch");
    REQUIRE(midtone != nullptr);
    ParameterSet set = midtone->default_parameters();
    CHECK_FALSE(midtone->check_for(set, starbench::ImageSize{1, 1, 1}).has_value());
    CHECK_FALSE(midtone->check_for(set, starbench::ImageSize{9000, 6000, 3}).has_value());
    // check_for checks the parameters first.
    set.set("black_point", 0.5);
    set.set("white_point", 0.4);
    CHECK(midtone->check_for(set, starbench::ImageSize{9, 6, 3}) == midtone->check(set));
    CHECK(midtone->check_for(set, starbench::ImageSize{9, 6, 3}).has_value());
    CHECK_THROWS_AS(crop().check_for(set, starbench::ImageSize{9, 6, 3}),
                    starbench::ParameterError);
}

TEST_CASE("crop keeps every sample bit for bit, special values included", "[crop]") {
    Image original = starbench::test::varied_image(41, 29, 3, 5);
    starbench::test::add_special_values(original, 5);
    for (unsigned seed = 1; seed <= 4; ++seed) {
        starbench::test::add_special_values(original, seed * 7);
    }
    Image image = original;
    crop().apply(image, rectangle(5, 3, 30, 20));
    CHECK(is_rectangle_of(image, original, 5, 3, 30, 20));
    // Everything but the reference pixel (there is none here) is kept: keywords and profile.
    CHECK(image.metadata() == original.metadata());
}

TEST_CASE("crop moves the reference pixel of the sky coordinates", "[crop]") {
    Image original = numbered(20, 10, 1);
    auto& keywords = original.metadata().keywords;
    keywords.push_back(HeaderKeyword{.name = "CRPIX1", .value = 10.5, .comment = "x"});
    keywords.push_back(
        HeaderKeyword{.name = "CRPIX2", .value = std::int64_t{6}, .comment = "y, an integer"});
    keywords.push_back(HeaderKeyword{.name = "CRVAL1", .value = 10.5, .comment = ""});
    keywords.push_back(
        HeaderKeyword{.name = "OBJECT", .value = std::string("M 31"), .comment = ""});

    Image image = original;
    crop().apply(image, rectangle(4, 3, 10, 5));
    const auto& result = image.metadata().keywords;
    REQUIRE(result.size() == 4);
    CHECK(result[0] == HeaderKeyword{.name = "CRPIX1", .value = 6.5, .comment = "x"});
    CHECK(result[1] ==
          HeaderKeyword{.name = "CRPIX2", .value = std::int64_t{3}, .comment = "y, an integer"});
    CHECK(result[2] == keywords[2]);
    CHECK(result[3] == keywords[3]);

    // Cutting away only from the right and the bottom leaves the reference pixel where it is,
    // and a reference pixel outside the result moves all the same (it may lie outside the image).
    image = original;
    crop().apply(image, rectangle(0, 0, 3, 2));
    CHECK(image.metadata() == original.metadata());
    image = original;
    crop().apply(image, rectangle(15, 8, 0, 0));
    CHECK(std::get<double>(image.metadata().keywords[0].value) == -4.5);
    CHECK(std::get<std::int64_t>(image.metadata().keywords[1].value) == -2);
}

TEST_CASE("crop does not depend on the number of threads", "[crop]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const std::size_t channels : {std::size_t{1}, std::size_t{4}}) {
        CAPTURE(channels);
        const Image original = starbench::test::varied_image(613, 409, channels, 8);
        const ParameterSet set = rectangle(13, 7, 500, 300);
        Image single = original;
        ExecutionContext one_thread;
        one_thread.thread_limit = 1;
        crop().apply(single, set, one_thread);
        CHECK(is_rectangle_of(single, original, 13, 7, 500, 300));
        for (const unsigned threads : {2U, 5U, cores, 0U}) {
            CAPTURE(threads);
            Image multi = original;
            ExecutionContext context;
            context.thread_limit = threads;
            crop().apply(multi, set, context);
            CHECK(starbench::test::identical(single, multi));
        }
    }
}

TEST_CASE("crop stops when cancelled and leaves the image as it was", "[crop]") {
    const Image original = starbench::test::varied_image(512, 512, 3);
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.thread_limit = 1;
    context.cancel = &cancel;
    std::size_t reports = 0;
    context.progress = [&](double) {
        ++reports;
        cancel = true;
    };
    Image image = original;
    CHECK_THROWS_AS(crop().apply(image, rectangle(10, 10, 400, 400), context),
                    starbench::ProcessCancelled);
    CHECK(reports == 1);
    CHECK(starbench::test::identical(image, original));
}
