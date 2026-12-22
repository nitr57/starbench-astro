// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/image.h>

#include "image_with_metadata.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

using starbench::HeaderKeyword;
using starbench::Image;

TEST_CASE("a default image is empty", "[image]") {
    const Image image;
    CHECK(image.empty());
    CHECK(image.width() == 0);
    CHECK(image.height() == 0);
    CHECK(image.channels() == 0);
    CHECK(image.sample_count() == 0);
    CHECK(image.samples().empty());
    CHECK(image.metadata().keywords.empty());
    CHECK(image.metadata().icc_profile.empty());
}

TEST_CASE("a new image has the requested size and zero samples", "[image]") {
    const Image image(5, 4, 3);
    CHECK_FALSE(image.empty());
    CHECK(image.width() == 5);
    CHECK(image.height() == 4);
    CHECK(image.channels() == 3);
    CHECK(image.plane_size() == 20);
    CHECK(image.sample_count() == 60);
    for (const float sample : image.samples()) {
        CHECK(sample == 0.0F);
    }
}

TEST_CASE("samples are planar, top row first", "[image]") {
    Image image(3, 2, 2);
    const auto samples = image.samples();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(i);
    }
    // index = (channel * height + y) * width + x
    CHECK(image.at(0, 0, 0) == 0.0F);
    CHECK(image.at(2, 0, 0) == 2.0F);
    CHECK(image.at(0, 1, 0) == 3.0F);
    CHECK(image.at(0, 0, 1) == 6.0F);
    CHECK(image.at(2, 1, 1) == 11.0F);

    const auto plane = image.plane(1);
    REQUIRE(plane.size() == 6);
    CHECK(plane.data() == samples.data() + 6);
    CHECK(plane[0] == 6.0F);

    image.at(1, 1, 0) = 42.0F;
    CHECK(samples[4] == 42.0F);
    const Image& constant = image;
    CHECK(constant.at(1, 1) == 42.0F);
    CHECK(constant.plane(0)[4] == 42.0F);
}

TEST_CASE("out-of-range samples and NaN are kept", "[image]") {
    Image image(2, 1, 1);
    image.at(0, 0) = -0.5F;
    image.at(1, 0) = std::numeric_limits<float>::quiet_NaN();
    CHECK(image.at(0, 0) == -0.5F);
    CHECK(std::isnan(image.at(1, 0)));
}

TEST_CASE("invalid sizes and coordinates are rejected", "[image]") {
    CHECK_THROWS_AS(Image(0, 1, 1), std::invalid_argument);
    CHECK_THROWS_AS(Image(1, 0, 1), std::invalid_argument);
    CHECK_THROWS_AS(Image(1, 1, 0), std::invalid_argument);
    constexpr auto huge = std::numeric_limits<std::size_t>::max() / 2;
    CHECK_THROWS_AS(Image(huge, 3, 1), std::length_error);
    CHECK_THROWS_AS(Image(1, huge, 3), std::length_error);
    CHECK_THROWS_AS(Image(65536, 65536, std::size_t{1} << 40U), std::length_error);

    Image image(2, 2, 1);
    CHECK_THROWS_AS(image.at(2, 0), std::out_of_range);
    CHECK_THROWS_AS(image.at(0, 2), std::out_of_range);
    CHECK_THROWS_AS(image.at(0, 0, 1), std::out_of_range);
    CHECK_THROWS_AS(image.plane(1), std::out_of_range);
    const Image empty;
    CHECK_THROWS_AS(empty.plane(0), std::out_of_range);
}

TEST_CASE("images are values", "[image]") {
    Image original(2, 2, 1);
    original.at(1, 1) = 0.25F;
    original.metadata().keywords.push_back(HeaderKeyword{"OBJECT", std::string("M 31"), "target"});
    original.metadata().icc_profile = {std::byte{1}, std::byte{2}};

    SECTION("copy") {
        Image copy = original;
        copy.at(1, 1) = 0.5F;
        copy.metadata().keywords.clear();
        CHECK(original.at(1, 1) == 0.25F);
        CHECK(original.metadata().keywords.size() == 1);

        Image assigned;
        assigned = original;
        CHECK(assigned.width() == 2);
        CHECK(assigned.at(1, 1) == 0.25F);
        CHECK(assigned.metadata() == original.metadata());
    }

    SECTION("move") {
        const float* data = original.samples().data();
        Image moved = std::move(original);
        CHECK(moved.samples().data() == data);
        CHECK(moved.width() == 2);
        CHECK(moved.metadata().keywords.size() == 1);
        CHECK(original.empty()); // NOLINT(bugprone-use-after-move): moved-from state is defined
        CHECK(original.width() == 0);
        CHECK(original.channels() == 0);
        CHECK(original.metadata().keywords.empty());

        Image assigned(1, 1, 1);
        assigned = std::move(moved);
        CHECK(assigned.width() == 2);
        CHECK(assigned.at(1, 1) == 0.25F);
        CHECK(moved.empty()); // NOLINT(bugprone-use-after-move)
    }
}

TEST_CASE("header keywords compare by name, value and comment", "[image]") {
    const HeaderKeyword a{"EXPTIME", 300.0, "seconds"};
    CHECK(a == HeaderKeyword{"EXPTIME", 300.0, "seconds"});
    CHECK_FALSE(a == HeaderKeyword{"EXPTIME", std::int64_t{300}, "seconds"});
    CHECK_FALSE(a == HeaderKeyword{"EXPTIME", 300.0, ""});
}

TEST_CASE("an uninitialised image has the requested size and can be filled", "[image]") {
    starbench::Image image = starbench::Image::uninitialized(5, 3, 2);
    CHECK(image.width() == 5);
    CHECK(image.height() == 3);
    CHECK(image.channels() == 2);
    REQUIRE(image.sample_count() == 30);
    for (float& sample : image.samples()) {
        sample = 0.25F;
    }
    CHECK(image.at(4, 2, 1) == 0.25F);

    const starbench::Image copy = image;
    CHECK(copy.sample_count() == 30);
    CHECK(copy.at(0, 0, 0) == 0.25F);

    CHECK_THROWS_AS(starbench::Image::uninitialized(0, 3, 1), std::invalid_argument);
}

TEST_CASE("an image with other metadata reads the samples of its source", "[image]") {
    Image source(5, 4, 3);
    source.at(2, 3, 1) = 0.5F;
    source.metadata().keywords.push_back({"OBJECT", std::string("source"), ""});
    starbench::ImageMetadata other;
    other.keywords.push_back({"OBJECT", std::string("other"), ""});
    const starbench::detail::ImageWithMetadata view(source, other);
    const Image& image = view.image();
    CHECK(image.width() == 5);
    CHECK(image.height() == 4);
    CHECK(image.channels() == 3);
    CHECK(image.sample_count() == 60);
    CHECK_FALSE(image.empty());
    CHECK(image.samples().data() == source.samples().data());
    CHECK(image.plane(1).data() == std::as_const(source).plane(1).data());
    CHECK(image.at(2, 3, 1) == 0.5F);
    CHECK(image.metadata() == other);

    // A copy has samples of its own, and changing it changes nothing else.
    Image copy = image;
    CHECK(copy.sample_count() == 60);
    CHECK(copy.samples().data() != source.samples().data());
    CHECK(copy.metadata() == other);
    copy.at(2, 3, 1) = 0.25F;
    CHECK(std::as_const(copy).at(2, 3, 1) == 0.25F);
    CHECK(source.at(2, 3, 1) == 0.5F);
    const Image moved = std::move(copy);
    CHECK(moved.at(2, 3, 1) == 0.25F);
    Image assigned(2, 2, 1);
    assigned = image;
    CHECK(assigned.samples().data() != source.samples().data());
    CHECK(assigned.at(2, 3, 1) == 0.5F);
    CHECK(source.metadata().keywords.front().value ==
          starbench::HeaderValue{std::string("source")});

    const Image none;
    const starbench::detail::ImageWithMetadata empty(none, other);
    CHECK(empty.image().empty());
    CHECK(empty.image().samples().empty());
}
