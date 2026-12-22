// SPDX-License-Identifier: GPL-3.0-or-later

// The area all frames cover (starbench/common_area.h): the rule of a share of the frames, the
// largest rectangle against a search of every rectangle, the footprints of shifted, turned
// (a meridian flip, small turns between nights) and scaled frames, a stray frame, frames left
// out or of weight 0, the record in the header and how geometric processes move it, the crop as
// a step that undo takes back and a replay repeats, the astrometric solution after it, Drizzle
// Integration with its weight map, and the search from the samples alone with its refusals.

#include "drizzle_support.h"
#include "frame_test_support.h"
#include "test_support.h"

#include <starbench/common_area.h>
#include <starbench/document.h>
#include <starbench/drizzle.h>
#include <starbench/image.h>
#include <starbench/integration.h>
#include <starbench/process.h>
#include <starbench/registration.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <variant>
#include <vector>

using starbench::CommonArea;
using starbench::FrameFootprint;
using starbench::FrameTransform;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ImageMetadata;
using starbench::PixelRectangle;

namespace {

constexpr float nan_value = std::numeric_limits<float>::quiet_NaN();

/// A transformation from the reference to a frame: the frame shows the reference's point p at
/// c + scale R(degrees) (p - c) + (dx, dy), c the centre of a reference of width x height.
FrameTransform turned(std::size_t width, std::size_t height, double degrees, double scale,
                      double dx, double dy) {
    const double a = degrees * std::numbers::pi / 180.0;
    const double c = std::cos(a) * scale;
    const double s = std::sin(a) * scale;
    const double cx = static_cast<double>(width) / 2.0;
    const double cy = static_cast<double>(height) / 2.0;
    FrameTransform transform = FrameTransform::identity();
    transform.matrix = {c,   -s, cx - c * cx + s * cy + dx, s, c, cy - s * cx - c * cy + dy, 0.0,
                        0.0, 1.0};
    return transform;
}

/// Whether the frame has data at the pixel centre (x + 0.5, y + 0.5) of the grid, straight
/// through the transformation.
bool inside(const FrameTransform& transform, std::size_t frame_width, std::size_t frame_height,
            std::size_t x, std::size_t y) {
    const auto q = transform.apply(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
    return q[0] >= 0.0 && q[0] <= static_cast<double>(frame_width) && q[1] >= 0.0 &&
           q[1] <= static_cast<double>(frame_height);
}

/// The largest rectangle of the mask by trying every rectangle (with sums over the mask).
std::uint64_t brute_force_area(const std::vector<std::uint8_t>& mask, std::size_t width,
                               std::size_t height) {
    std::vector<std::uint64_t> sums((width + 1) * (height + 1), 0);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            sums[(y + 1) * (width + 1) + x + 1] =
                mask[y * width + x] + sums[y * (width + 1) + x + 1] +
                sums[(y + 1) * (width + 1) + x] - sums[y * (width + 1) + x];
        }
    }
    std::uint64_t best = 0;
    for (std::size_t y0 = 0; y0 < height; ++y0) {
        for (std::size_t y1 = y0 + 1; y1 <= height; ++y1) {
            for (std::size_t x0 = 0; x0 < width; ++x0) {
                for (std::size_t x1 = x0 + 1; x1 <= width; ++x1) {
                    const std::uint64_t area = (x1 - x0) * (y1 - y0);
                    if (area <= best) {
                        continue;
                    }
                    const std::uint64_t set =
                        sums[y1 * (width + 1) + x1] - sums[y0 * (width + 1) + x1] -
                        sums[y1 * (width + 1) + x0] + sums[y0 * (width + 1) + x0];
                    if (set == area) {
                        best = area;
                    }
                }
            }
        }
    }
    return best;
}

/// The pixels with at least required of the frames, straight through the transformations.
std::vector<std::uint8_t> coverage_mask(const std::vector<FrameTransform>& transforms,
                                        std::size_t frame_width, std::size_t frame_height,
                                        std::size_t width, std::size_t height,
                                        std::size_t required) {
    std::vector<std::uint8_t> mask(width * height, 0);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            std::size_t count = 0;
            for (const FrameTransform& t : transforms) {
                count += inside(t, frame_width, frame_height, x, y) ? 1U : 0U;
            }
            mask[y * width + x] = count >= required ? 1U : 0U;
        }
    }
    return mask;
}

/// The area of the frames' footprints by the engine and by the brute force; checks that they
/// agree and that every pixel of the rectangle has data from the frames the rule asks.
CommonArea checked_area(const std::vector<FrameTransform>& transforms, std::size_t width,
                        std::size_t height, double share) {
    std::vector<FrameFootprint> footprints;
    for (const FrameTransform& t : transforms) {
        footprints.push_back(starbench::frame_footprint(t, width, height, width, height));
    }
    // The footprints agree with the transformations pixel by pixel.
    for (std::size_t i = 0; i < transforms.size(); ++i) {
        for (std::size_t y = 0; y < height; ++y) {
            const FrameFootprint::Run run = footprints[i].rows[y];
            for (std::size_t x = 0; x < width; ++x) {
                const bool in_run = x >= run.begin && x < run.end;
                if (in_run != inside(transforms[i], width, height, x, y)) {
                    FAIL("frame " << i << " pixel " << x << ", " << y);
                }
            }
        }
    }
    const CommonArea area = starbench::find_common_area(footprints, width, height, share);
    const std::vector<std::uint8_t> mask =
        coverage_mask(transforms, width, height, width, height, area.required);
    CHECK(static_cast<std::uint64_t>(area.rectangle.width) * area.rectangle.height ==
          brute_force_area(mask, width, height));
    for (std::size_t y = area.rectangle.y; y < area.rectangle.y + area.rectangle.height; ++y) {
        for (std::size_t x = area.rectangle.x; x < area.rectangle.x + area.rectangle.width; ++x) {
            REQUIRE(mask[y * width + x] == 1);
        }
    }
    return area;
}

const starbench::Process& process(const char* identifier) {
    const starbench::Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

/// A frame of width x height with a sky of 0.1, a gentle slope and a little noise of a fixed
/// pattern (seed chooses it).
Image sky_frame(std::size_t width, std::size_t height, unsigned seed = 0) {
    Image frame(width, height, 1);
    auto plane = frame.plane(0);
    std::mt19937 generator(seed + 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const auto noise = static_cast<float>(generator() % 1000) * 1e-5F;
            plane[y * width + x] = 0.1F + 0.0005F * static_cast<float>(x + 2 * y) + noise;
        }
    }
    return frame;
}

std::optional<std::int64_t> integer(const ImageMetadata& metadata, const std::string& name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            if (const auto* value = std::get_if<std::int64_t>(&keyword.value)) {
                return *value;
            }
        }
    }
    return std::nullopt;
}

std::optional<double> real(const ImageMetadata& metadata, const std::string& name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            if (const auto* value = std::get_if<double>(&keyword.value)) {
                return *value;
            }
        }
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("Common area: the share becomes whole frames", "[common_area]") {
    CHECK(starbench::required_frames(0, 0.9) == 0);
    CHECK(starbench::required_frames(1, 0.9) == 1);
    CHECK(starbench::required_frames(2, 0.9) == 2);
    CHECK(starbench::required_frames(5, 0.9) == 5);
    CHECK(starbench::required_frames(8, 0.9) == 7);
    CHECK(starbench::required_frames(10, 0.9) == 9);
    CHECK(starbench::required_frames(11, 0.9) == 10);
    CHECK(starbench::required_frames(100, 0.9) == 90);
    CHECK(starbench::required_frames(10, 1.0) == 10);
    CHECK(starbench::required_frames(10, 0.01) == 1);
    CHECK_THROWS_AS(starbench::find_common_area({}, 4, 4, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(starbench::find_common_area({}, 4, 4, 1.5), std::invalid_argument);
}

TEST_CASE("Common area: the largest rectangle equals a search of every rectangle",
          "[common_area]") {
    std::mt19937 generator(7);
    for (int round = 0; round < 60; ++round) {
        const std::size_t width = 3 + generator() % 14;
        const std::size_t height = 3 + generator() % 11;
        const std::uint64_t density = 50 + generator() % 45;
        std::vector<std::uint8_t> mask(width * height);
        for (auto& value : mask) {
            value = generator() % 100 < density ? 1U : 0U;
        }
        const PixelRectangle r = starbench::largest_rectangle(mask, width, height);
        CAPTURE(round, width, height);
        CHECK(static_cast<std::uint64_t>(r.width) * r.height ==
              brute_force_area(mask, width, height));
        for (std::size_t y = r.y; y < r.y + r.height; ++y) {
            for (std::size_t x = r.x; x < r.x + r.width; ++x) {
                REQUIRE(mask[y * width + x] == 1);
            }
        }
    }
    // Of equal rectangles the topmost, then the leftmost.
    const std::vector<std::uint8_t> two{1, 1, 0, 0, 0, 0, 0, 1, 1};
    CHECK(starbench::largest_rectangle(two, 3, 3) == PixelRectangle{0, 0, 2, 1});
    CHECK(starbench::largest_rectangle(std::vector<std::uint8_t>(6, 0), 3, 2) == PixelRectangle{});
}

TEST_CASE("Common area: shifted frames give the intersection of their rectangles",
          "[common_area]") {
    constexpr std::size_t width = 40;
    constexpr std::size_t height = 30;
    // Dithers by whole and fractional pixels; the frame shows the reference's p at p + shift.
    const std::vector<std::array<double, 2>> shifts{
        {0.0, 0.0}, {2.3, -1.6}, {-3.4, 0.7}, {1.2, 4.1}, {-0.6, -2.8}};
    std::vector<FrameTransform> transforms;
    for (const auto& shift : shifts) {
        transforms.push_back(turned(width, height, 0.0, 1.0, shift[0], shift[1]));
    }
    const CommonArea area = checked_area(transforms, width, height, 1.0);
    // A pixel centre p + shift must lie in the frame for every shift: x + 0.5 + dx >= 0, ...
    CHECK(area.rectangle == PixelRectangle{3, 3, 35, 23});
    CHECK(area.frames == 5);
    CHECK(area.required == 5);
    REQUIRE_FALSE(area.limiting.empty());
    // The frame shifted most to the right ends the area on the right (2.3: column 38 is out).
    bool named_right = false;
    for (const auto& frame : area.limiting) {
        named_right = named_right || (frame.frame == 1 && frame.right);
    }
    CHECK(named_right);
}

TEST_CASE("Common area: a meridian flip, small turns between nights and a scale", "[common_area]") {
    constexpr std::size_t width = 36;
    constexpr std::size_t height = 26;
    SECTION("a meridian flip of 180 degrees with a pointing offset") {
        std::vector<FrameTransform> transforms{turned(width, height, 0.0, 1.0, 0.4, 0.3),
                                               turned(width, height, 180.0, 1.0, 3.2, -2.1),
                                               turned(width, height, 180.0, 1.0, 2.7, -1.6),
                                               turned(width, height, 0.0, 1.0, -0.8, 1.1)};
        const CommonArea area = checked_area(transforms, width, height, 1.0);
        CHECK(area.found());
        CHECK(area.kept_share() > 0.6);
    }
    SECTION("small turns between nights") {
        std::vector<FrameTransform> transforms{turned(width, height, 0.0, 1.0, 0.0, 0.0),
                                               turned(width, height, 1.5, 1.0, 1.0, 0.5),
                                               turned(width, height, -2.0, 1.0, -0.7, 0.9),
                                               turned(width, height, 3.0, 1.0, 0.3, -1.2)};
        const CommonArea area = checked_area(transforms, width, height, 1.0);
        CHECK(area.found());
        CHECK(area.kept_share() < 0.95);
    }
    SECTION("frames of another scale") {
        std::vector<FrameTransform> transforms{turned(width, height, 0.0, 1.0, 0.0, 0.0),
                                               turned(width, height, 0.0, 1.06, 0.5, 0.0),
                                               turned(width, height, 2.0, 0.95, -0.5, 0.8)};
        checked_area(transforms, width, height, 1.0);
    }
    SECTION("with a share of the frames") {
        std::vector<FrameTransform> transforms;
        for (int i = 0; i < 7; ++i) {
            transforms.push_back(turned(width, height, 1.1 * i - 3.0, 1.0, 0.7 * (i % 3) - 0.6,
                                        0.5 * (i % 4) - 0.8));
        }
        const CommonArea all = checked_area(transforms, width, height, 1.0);
        const CommonArea most = checked_area(transforms, width, height, 0.7);
        CHECK(most.required == 5);
        CHECK(most.rectangle.width * most.rectangle.height >=
              all.rectangle.width * all.rectangle.height);
    }
}

TEST_CASE("Common area: a stray frame shrinks the area only where every frame is asked",
          "[common_area]") {
    constexpr std::size_t width = 40;
    constexpr std::size_t height = 30;
    std::vector<FrameTransform> transforms;
    for (int i = 0; i < 10; ++i) {
        transforms.push_back(turned(width, height, 0.0, 1.0, 0.3 * (i % 4), -0.4 * (i % 3)));
    }
    // A frame that registered far off: it covers a quarter of the field.
    transforms.push_back(turned(width, height, 0.0, 1.0, 22.0, 17.0));
    const CommonArea all = checked_area(transforms, width, height, 1.0);
    const CommonArea share = checked_area(transforms, width, height, 0.9);
    CHECK(share.required == 10);
    CHECK(all.kept_share() < 0.3);
    CHECK(share.kept_share() > 0.85);
    REQUIRE_FALSE(all.limiting.empty());
    CHECK(all.limiting.front().frame == 10);
    // A frame with no data at all.
    std::vector<FrameFootprint> footprints;
    for (const FrameTransform& t : transforms) {
        footprints.push_back(starbench::frame_footprint(t, width, height, width, height));
    }
    footprints.push_back(FrameFootprint{std::vector<FrameFootprint::Run>(height)});
    CHECK_FALSE(starbench::find_common_area(footprints, width, height, 1.0).found());
    CHECK(starbench::find_common_area(footprints, width, height, 0.8).found());
}

TEST_CASE("Common area: the record in the header, read and moved by geometric processes",
          "[common_area]") {
    CommonArea area;
    area.width = 50;
    area.height = 40;
    area.rectangle = PixelRectangle{4, 6, 40, 30};
    area.frames = 12;
    area.share = 0.9;
    area.required = 11;
    Image image(50, 40, 1);
    starbench::write_common_area(image.metadata(), area);
    const auto record = starbench::read_common_area(image.metadata(), 50, 40);
    REQUIRE(record);
    CHECK(record->rectangle == area.rectangle);
    CHECK(record->frames == 12);
    CHECK(record->required == 11);
    CHECK(record->share == 0.9);
    CHECK_FALSE(starbench::read_common_area(image.metadata(), 49, 40));
    // Written again, it replaces the record.
    starbench::write_common_area(image.metadata(), area);
    CHECK(std::count_if(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                        [](const HeaderKeyword& k) { return k.name == "CAREAX"; }) == 1);

    SECTION("a crop by hand shifts it and cuts it") {
        Image cropped = image;
        starbench::ParameterSet crop = starbench::crop_parameters(PixelRectangle{10, 2, 30, 30});
        process("crop").apply(cropped, crop);
        const auto moved = starbench::read_common_area(cropped.metadata(), 30, 30);
        REQUIRE(moved);
        CHECK(moved->rectangle == PixelRectangle{0, 4, 30, 26});
    }
    SECTION("a quarter turn turns it") {
        Image turned_image = image;
        starbench::ParameterSet rotate = process("rotate").default_parameters();
        rotate.set("operation", std::string("anticlockwise"));
        process("rotate").apply(turned_image, rotate);
        const auto moved = starbench::read_common_area(turned_image.metadata(),
                                                       turned_image.width(), turned_image.height());
        REQUIRE(moved);
        CHECK(moved->rectangle.width == 30);
        CHECK(moved->rectangle.height == 40);
    }
    SECTION("a turn by another angle removes it") {
        Image turned_image = image;
        starbench::ParameterSet rotate = process("rotate").default_parameters();
        rotate.set("operation", std::string("angle"));
        rotate.set("angle", 10.0);
        process("rotate").apply(turned_image, rotate);
        CHECK(std::none_of(
            turned_image.metadata().keywords.begin(), turned_image.metadata().keywords.end(),
            [](const HeaderKeyword& k) { return starbench::is_common_area_keyword(k.name); }));
    }
    SECTION("a record of another image size is not taken") {
        Image other(60, 40, 1);
        other.metadata() = image.metadata();
        const starbench::CropArea crop = starbench::crop_area(other);
        CHECK(crop.source == starbench::CropAreaSource::samples);
    }
    SECTION("a record of another image size does not become valid by a crop, a turn or a scale") {
        const auto none_left = [](const Image& result) {
            return std::none_of(
                result.metadata().keywords.begin(), result.metadata().keywords.end(),
                [](const HeaderKeyword& k) { return starbench::is_common_area_keyword(k.name); });
        };
        Image other(60, 40, 1);
        other.metadata() = image.metadata();
        Image cropped = other;
        process("crop").apply(cropped, starbench::crop_parameters(PixelRectangle{10, 2, 30, 30}));
        CHECK(none_left(cropped));
        Image turned_image = other;
        starbench::ParameterSet rotate = process("rotate").default_parameters();
        rotate.set("operation", std::string("anticlockwise"));
        process("rotate").apply(turned_image, rotate);
        CHECK(none_left(turned_image));
        Image scaled = other;
        process("resample").apply(scaled, process("resample").default_parameters());
        CHECK(none_left(scaled));
    }
}

TEST_CASE("Common area: the crop is a step that undo takes back and a replay repeats, and the "
          "solution moves with it",
          "[common_area]") {
    Image image = sky_frame(30, 20);
    image.metadata().keywords.push_back({"CRPIX1", 15.5, ""});
    image.metadata().keywords.push_back({"CRPIX2", 10.5, ""});
    CommonArea area;
    area.width = 30;
    area.height = 20;
    area.rectangle = PixelRectangle{3, 2, 24, 15};
    area.frames = 4;
    area.share = 1.0;
    area.required = 4;
    starbench::write_common_area(image.metadata(), area);

    const starbench::CropArea found = starbench::crop_area(image);
    REQUIRE(found.usable());
    CHECK(found.source == starbench::CropAreaSource::record);
    CHECK(found.rectangle == area.rectangle);

    starbench::Document document(image);
    document.apply(process("crop"), starbench::crop_parameters(found.rectangle));
    const Image cropped = document.flattened_image();
    CHECK(cropped.width() == 24);
    CHECK(cropped.height() == 15);
    CHECK(cropped.plane(0)[0] == image.plane(0)[2 * 30 + 3]);
    CHECK(real(document.metadata(), "CRPIX1") == 12.5);
    CHECK(real(document.metadata(), "CRPIX2") == 8.5);
    // The record now covers the whole image: taking it again changes nothing.
    const auto again = starbench::read_common_area(document.metadata(), 24, 15);
    REQUIRE(again);
    CHECK(again->rectangle == PixelRectangle{0, 0, 24, 15});

    const starbench::ProcessSequence sequence = document.process_sequence();
    document.undo();
    const Image back = document.flattened_image();
    CHECK(back.width() == 30);
    CHECK(back.height() == 20);
    CHECK(integer(document.metadata(), "CAREAX") == 3);

    // The replay crops by the rectangle the step keeps, not by a record.
    Image without = sky_frame(30, 20);
    starbench::Document other(without);
    other.replay(sequence);
    const Image replayed = other.flattened_image();
    CHECK(replayed.width() == 24);
    CHECK(replayed.height() == 15);
    CHECK(replayed.plane(0)[0] == without.plane(0)[2 * 30 + 3]);
}

TEST_CASE("Common area: Integration records it from the frames' samples and can crop to it",
          "[common_area]") {
    constexpr std::size_t width = 48;
    constexpr std::size_t height = 36;
    const auto folder = starbench::test::fresh_directory("common_area_integration");
    const std::vector<FrameTransform> transforms{
        turned(width, height, 0.0, 1.0, 0.0, 0.0), turned(width, height, 0.8, 1.0, 2.2, -1.3),
        turned(width, height, -1.1, 1.0, -1.7, 0.9), turned(width, height, 180.0, 1.0, 1.4, 2.6),
        turned(width, height, 179.2, 1.0, 0.6, 1.9)};
    std::vector<std::filesystem::path> paths;
    for (std::size_t i = 0; i < transforms.size(); ++i) {
        Image frame = starbench::resample_frame(sky_frame(width, height, static_cast<unsigned>(i)),
                                                transforms[i], width, height);
        // The reference's solution, as registration writes it into every frame.
        auto& k = frame.metadata().keywords;
        k.push_back({"CTYPE1", std::string("RA---TAN"), ""});
        k.push_back({"CTYPE2", std::string("DEC--TAN"), ""});
        k.push_back({"CRVAL1", 83.8, ""});
        k.push_back({"CRVAL2", -5.4, ""});
        k.push_back({"CRPIX1", 24.5, ""});
        k.push_back({"CRPIX2", 18.5, ""});
        k.push_back({"CD1_1", -0.0005, ""});
        k.push_back({"CD1_2", 0.0, ""});
        k.push_back({"CD2_1", 0.0, ""});
        k.push_back({"CD2_2", 0.0005, ""});
        paths.push_back(
            starbench::test::save_frame(frame, folder / ("frame_" + std::to_string(i) + ".fits")));
    }
    starbench::IntegrationOptions options;
    options.weighting = starbench::IntegrationWeighting::none;
    options.common_area_share = 1.0;
    const starbench::Integration whole = starbench::integrate_frames(paths, options);
    const CommonArea& area = whole.report.common_area;
    REQUIRE(area.found());
    CHECK(area.frames == 5);
    // The samples give what the transformations give.
    std::vector<FrameFootprint> footprints;
    for (const FrameTransform& t : transforms) {
        footprints.push_back(starbench::frame_footprint(t, width, height, width, height));
    }
    CHECK(starbench::find_common_area(footprints, width, height, 1.0).rectangle == area.rectangle);
    // Every pixel inside has a value from every frame, and the record is in the header of the
    // result and of the maps.
    const auto record = starbench::read_common_area(whole.image.metadata(), width, height);
    REQUIRE(record);
    CHECK(record->rectangle == area.rectangle);
    REQUIRE(whole.low_rejection_map);
    CHECK(starbench::read_common_area(whole.low_rejection_map->metadata(), width, height));
    CHECK(whole.report.cropped_to_common_area == false);

    options.crop_to_common_area = true;
    const starbench::Integration cropped = starbench::integrate_frames(paths, options);
    CHECK(cropped.report.cropped_to_common_area);
    const PixelRectangle& r = area.rectangle;
    REQUIRE(cropped.image.width() == r.width);
    REQUIRE(cropped.image.height() == r.height);
    REQUIRE(cropped.low_rejection_map->width() == r.width);
    REQUIRE(cropped.high_rejection_map->height() == r.height);
    bool same = true;
    for (std::size_t y = 0; y < r.height; ++y) {
        for (std::size_t x = 0; x < r.width; ++x) {
            const std::size_t from = (y + r.y) * width + x + r.x;
            const std::size_t to = y * r.width + x;
            same = same && cropped.image.plane(0)[to] == whole.image.plane(0)[from] &&
                   cropped.low_rejection_map->plane(0)[to] ==
                       whole.low_rejection_map->plane(0)[from] &&
                   std::isfinite(cropped.image.plane(0)[to]);
        }
    }
    CHECK(same);
    CHECK(real(cropped.image.metadata(), "CRPIX1") == 24.5 - static_cast<double>(r.x));
    CHECK(real(cropped.image.metadata(), "CRPIX2") == 18.5 - static_cast<double>(r.y));
    const auto cropped_record =
        starbench::read_common_area(cropped.image.metadata(), r.width, r.height);
    REQUIRE(cropped_record);
    CHECK(cropped_record->rectangle == PixelRectangle{0, 0, r.width, r.height});
}

TEST_CASE("Common area: a frame left out by its weight does not limit it", "[common_area]") {
    constexpr std::size_t width = 40;
    constexpr std::size_t height = 30;
    const auto folder = starbench::test::fresh_directory("common_area_weights");
    std::vector<std::filesystem::path> paths;
    for (std::size_t i = 0; i < 4; ++i) {
        const double far = i == 3 ? 15.0 : 0.5 * static_cast<double>(i);
        Image frame = starbench::resample_frame(sky_frame(width, height, static_cast<unsigned>(i)),
                                                turned(width, height, 0.0, 1.0, far, -far / 2),
                                                width, height);
        starbench::test::set_keyword(frame, "QUALITY", i == 3 ? 1e-4 : 1.0);
        paths.push_back(
            starbench::test::save_frame(frame, folder / ("frame_" + std::to_string(i) + ".fits")));
    }
    starbench::IntegrationOptions options;
    options.weighting = starbench::IntegrationWeighting::keyword;
    options.weight_keyword = "QUALITY";
    options.common_area_share = 1.0;
    const starbench::Integration left_out = starbench::integrate_frames(paths, options);
    CHECK(left_out.report.included == 3);
    CHECK(left_out.report.common_area.frames == 3);
    CHECK(left_out.report.common_area.kept_share() > 0.9);
    // Kept with its small weight, it counts like every other frame.
    options.minimum_weight = 0.0;
    const starbench::Integration kept = starbench::integrate_frames(paths, options);
    CHECK(kept.report.included == 4);
    CHECK(kept.report.common_area.frames == 4);
    CHECK(kept.report.common_area.kept_share() < 0.6);
    REQUIRE_FALSE(kept.report.common_area.limiting.empty());
    CHECK(kept.report.common_area.limiting.front().frame == 3);
}

TEST_CASE("Common area: Drizzle Integration finds it from the record and crops the weight map "
          "alike",
          "[common_area]") {
    constexpr std::size_t width = 40;
    constexpr std::size_t height = 32;
    const auto folder = starbench::test::fresh_directory("common_area_drizzle");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    const std::vector<std::array<double, 3>> poses{
        {0.0, 0.0, 0.0}, {0.0, 1.25, -0.5}, {1.0, -1.5, 0.75}, {-0.8, 0.5, 1.5}, {0.4, 2.0, 1.0}};
    for (const auto& pose : poses) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), 0.25F);
        frames.push_back(frame);
        transforms.push_back(turned(width, height, pose[0], 1.0, pose[1], pose[2]));
    }
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    starbench::DrizzleOptions options;
    options.integration.output_normalisation = starbench::IntegrationNormalisation::none;
    options.integration.rejection_normalisation = starbench::IntegrationNormalisation::none;
    options.integration.rejection = starbench::IntegrationRejection::none;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    options.integration.range_low = false;
    options.integration.common_area_share = 1.0;
    const starbench::Drizzle whole = starbench::drizzle_frames(record, options);
    const CommonArea& area = whole.report.common_area;
    REQUIRE(area.found());
    CHECK(area.width == whole.image.width());
    REQUIRE(whole.weight_map);
    CHECK(starbench::read_common_area(whole.weight_map->metadata(), whole.image.width(),
                                      whole.image.height()));
    // Inside the area every output pixel has drops, and a value.
    const PixelRectangle& r = area.rectangle;
    bool filled = true;
    for (std::size_t y = r.y; y < r.y + r.height; ++y) {
        for (std::size_t x = r.x; x < r.x + r.width; ++x) {
            const std::size_t at = y * whole.image.width() + x;
            filled = filled && whole.weight_map->plane(0)[at] > 0.0F &&
                     std::isfinite(whole.image.plane(0)[at]);
        }
    }
    CHECK(filled);

    options.integration.crop_to_common_area = true;
    const starbench::Drizzle cropped = starbench::drizzle_frames(record, options);
    CHECK(cropped.report.cropped_to_common_area);
    CHECK(cropped.image.width() == r.width);
    CHECK(cropped.image.height() == r.height);
    REQUIRE(cropped.weight_map);
    CHECK(cropped.weight_map->width() == r.width);
    CHECK(cropped.weight_map->height() == r.height);
    CHECK(cropped.weight_map->plane(0)[0] ==
          whole.weight_map->plane(0)[r.y * whole.image.width() + r.x]);
}

TEST_CASE("Common area: the search from the samples alone and its refusals", "[common_area]") {
    constexpr std::size_t width = 30;
    constexpr std::size_t height = 24;
    SECTION("an image without an empty border keeps everything") {
        const starbench::SampleArea found =
            starbench::find_area_with_values(sky_frame(width, height));
        CHECK(found.border == starbench::EmptyBorder::none);
        CHECK(found.rectangle == PixelRectangle{0, 0, width, height});
    }
    SECTION("a mosaic of two fields with NaN where neither has data, and a defect inside") {
        Image image = sky_frame(width, height);
        auto plane = image.plane(0);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const bool first = x < 20 && y >= 2 && y < 14;
                const bool second = x >= 8 && x < 29 && y >= 6 && y < 22;
                if (!first && !second) {
                    plane[y * width + x] = nan_value;
                }
            }
        }
        plane[10 * width + 12] = nan_value;
        const starbench::SampleArea found = starbench::find_area_with_values(image);
        CHECK(found.border == starbench::EmptyBorder::not_a_number);
        CHECK(found.kept_empty_pixels == 1);
        // The larger of the two fields' rectangles.
        CHECK(found.rectangle == PixelRectangle{8, 6, 21, 16});
        // A large hole inside lies outside.
        for (std::size_t y = 12; y < 20; ++y) {
            for (std::size_t x = 12; x < 24; ++x) {
                plane[y * width + x] = nan_value;
            }
        }
        const starbench::SampleArea holed = starbench::find_area_with_values(image);
        CHECK(holed.kept_empty_pixels == 1);
        for (std::size_t y = holed.rectangle.y; y < holed.rectangle.y + holed.rectangle.height;
             ++y) {
            for (std::size_t x = holed.rectangle.x; x < holed.rectangle.x + holed.rectangle.width;
                 ++x) {
                CHECK((std::isfinite(plane[y * width + x]) || (x == 12 && y == 10)));
            }
        }
    }
    SECTION("a border of zeros is taken only where the picture has no zeros") {
        Image image = sky_frame(width, height);
        auto plane = image.plane(0);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                if (x < 3 || y > 20) {
                    plane[y * width + x] = 0.0F;
                }
            }
        }
        const starbench::SampleArea found = starbench::find_area_with_values(image);
        CHECK(found.border == starbench::EmptyBorder::zero);
        CHECK(found.refusal.empty());
        CHECK(found.rectangle == PixelRectangle{3, 0, 27, 21});
        plane[10 * width + 10] = 0.0F;
        const starbench::SampleArea refused = starbench::find_area_with_values(image);
        CHECK_FALSE(refused.refusal.empty());
        const starbench::CropArea crop = starbench::crop_area(image);
        CHECK_FALSE(crop.usable());
        CHECK_THAT(crop.refusal, Catch::Matchers::ContainsSubstring("black sky"));
    }
    SECTION("inside a border of zeros, pixels that are not finite hold no value either") {
        Image image = sky_frame(width, height);
        auto plane = image.plane(0);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                if (x < 3 || y > 20) {
                    plane[y * width + x] = 0.0F;
                }
            }
        }
        // A defect stays in the picture.
        plane[5 * width + 20] = nan_value;
        const starbench::SampleArea defect = starbench::find_area_with_values(image);
        CHECK(defect.refusal.empty());
        CHECK(defect.kept_empty_pixels == 1);
        CHECK(defect.rectangle == PixelRectangle{3, 0, 27, 21});
        // A hole of 9 x 9 pixels lies outside.
        for (std::size_t y = 6; y < 15; ++y) {
            for (std::size_t x = 5; x < 14; ++x) {
                plane[y * width + x] = nan_value;
            }
        }
        const starbench::SampleArea holed = starbench::find_area_with_values(image);
        CHECK(holed.border == starbench::EmptyBorder::zero);
        CHECK(holed.refusal.empty());
        CHECK(holed.kept_empty_pixels == 1);
        CHECK(holed.rectangle == PixelRectangle{14, 0, 16, 21});
        // Zeros in the picture are refused as without the hole, also at its edge.
        plane[10 * width + 14] = 0.0F;
        CHECK_FALSE(starbench::find_area_with_values(image).refusal.empty());
    }
    SECTION("an image without any value") {
        Image image(4, 3, 1);
        std::fill(image.plane(0).begin(), image.plane(0).end(), nan_value);
        CHECK_FALSE(starbench::find_area_with_values(image).refusal.empty());
    }
}
