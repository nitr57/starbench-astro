// SPDX-License-Identifier: GPL-3.0-or-later

// The header of an image made from other images (starbench/result_metadata.h): the rule for the
// astrometric solution (sources that agree, only some with a solution, solutions that differ,
// sizes that differ) and for the other keywords; and the producers of the engine that follow it:
// combining channels, replacing the lightness, splitting, extracting the luminance, the part a
// star removal takes out, and a stack of frames. Every header is invented.

#include "test_support.h"

#include <starbench/channels.h>
#include <starbench/frame_combination.h>
#include <starbench/image_io.h>
#include <starbench/removed_part.h>
#include <starbench/result_metadata.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ImageMetadata;
using starbench::MetadataSource;
using starbench::SipPolynomial;
using starbench::WorldCoordinates;

namespace {

constexpr std::size_t width = 300;
constexpr std::size_t height = 200;

/// A solution of a field of width x height pixels at 1.5 arcseconds per pixel, turned by 20
/// degrees, with a small distortion, moved by the given pixels.
WorldCoordinates solution(double shift_x = 0.0, double shift_y = 0.0) {
    WorldCoordinates wcs =
        WorldCoordinates::from_pointing({150.0, 30.0}, width, height, 1.5, 20.0, false);
    SipPolynomial a(2);
    a.set_coefficient(2, 0, 1.0e-6);
    SipPolynomial b(2);
    b.set_coefficient(0, 2, -1.5e-6);
    wcs.distortion.a = a;
    wcs.distortion.b = b;
    wcs.reference_pixel.x += shift_x;
    wcs.reference_pixel.y += shift_y;
    return wcs;
}

/// A header of a stack through a filter, with the usual acquisition keywords, and the solution
/// if given.
ImageMetadata header(const std::string& filter, const std::string& date,
                     const std::optional<WorldCoordinates>& wcs) {
    ImageMetadata metadata;
    metadata.keywords = {{"OBJECT", std::string("NGC 2903"), ""},
                         {"TELESCOP", std::string("Refractor 80"), ""},
                         {"FOCALLEN", 480.0, "mm"},
                         {"XPIXSZ", std::int64_t{4}, "um"},
                         {"EXPTIME", 300.0, "s"},
                         {"DATE-OBS", date, ""},
                         {"FILTER", filter, ""},
                         {"NCOMBINE", std::int64_t{20}, ""},
                         {"OBJCTRA", std::string("09 32 10"), ""},
                         {"OBJCTDEC", std::string("+21 30 03"), ""},
                         {"HISTORY", std::monostate{}, "Calibrated with master frames"},
                         {"HISTORY", std::monostate{}, "Stacked through " + filter}};
    if (wcs) {
        starbench::write_world_coordinates(metadata, *wcs);
    }
    return metadata;
}

const HeaderKeyword* find(const ImageMetadata& metadata, std::string_view name) {
    const auto found =
        std::find_if(metadata.keywords.begin(), metadata.keywords.end(),
                     [&](const HeaderKeyword& keyword) { return keyword.name == name; });
    return found == metadata.keywords.end() ? nullptr : &*found;
}

std::vector<std::string> history(const ImageMetadata& metadata) {
    std::vector<std::string> entries;
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == "HISTORY") {
            entries.push_back(keyword.comment);
        }
    }
    return entries;
}

std::optional<WorldCoordinates> solution_of(const ImageMetadata& metadata) {
    return starbench::read_world_coordinates(metadata).solution;
}

/// A one-channel image of the size with the header.
Image channel(const ImageMetadata& metadata, float value, std::size_t w = width,
              std::size_t h = height) {
    Image image(w, h, 1);
    std::fill(image.samples().begin(), image.samples().end(), value);
    image.metadata() = metadata;
    return image;
}

} // namespace

TEST_CASE("result metadata: sources that agree keep their solution and their common keywords",
          "[result_metadata]") {
    // Solved independently, the channels' solutions differ by a few hundredths of a pixel.
    const ImageMetadata red = header("R", "2026-02-01T21:00:00", solution());
    const ImageMetadata green = header("G", "2026-02-02T21:00:00", solution(0.03, -0.02));
    const ImageMetadata blue = header("B", "2026-02-03T21:00:00", solution(-0.04, 0.05));
    const std::vector<MetadataSource> sources{
        {&red, "R", width, height}, {&green, "G", width, height}, {&blue, "B", width, height}};
    CHECK(starbench::solution_difference(*solution_of(red), *solution_of(green), width, height) <
          0.1);
    const starbench::ResultMetadata made = starbench::result_metadata(sources, width, height, true);
    CHECK(made.notes.empty());
    REQUIRE(made.solution_source == std::size_t{0});
    // The first source's solution, keyword for keyword.
    CHECK(solution_of(made.metadata) == solution_of(red));
    CHECK(std::get<double>(find(made.metadata, "CRPIX1")->value) ==
          std::get<double>(find(red, "CRPIX1")->value));
    // What they agree on stays, what differs goes; FILTER and NCOMBINE describe a channel.
    CHECK(find(made.metadata, "OBJECT") != nullptr);
    CHECK(find(made.metadata, "TELESCOP") != nullptr);
    CHECK(find(made.metadata, "FOCALLEN") != nullptr);
    CHECK(find(made.metadata, "XPIXSZ") != nullptr);
    CHECK(find(made.metadata, "EXPTIME") != nullptr);
    CHECK(find(made.metadata, "DATE-OBS") == nullptr);
    CHECK(find(made.metadata, "FILTER") == nullptr);
    CHECK(find(made.metadata, "NCOMBINE") == nullptr);
    // The approximate pointing of the first source.
    CHECK(find(made.metadata, "OBJCTRA") != nullptr);
    CHECK(history(made.metadata) == std::vector<std::string>{"Calibrated with master frames"});
    CHECK(made.metadata.icc_profile.empty());

    // Not a colour image from channels (frames of one filter): FILTER and NCOMBINE stay where
    // they agree.
    const ImageMetadata red_again = header("R", "2026-02-04T21:00:00", solution());
    const std::vector<MetadataSource> frames{{&red, "a", width, height},
                                             {&red_again, "b", width, height}};
    const starbench::ResultMetadata stacked = starbench::result_metadata(frames, width, height);
    CHECK(find(stacked.metadata, "FILTER") != nullptr);
    CHECK(find(stacked.metadata, "NCOMBINE") != nullptr);
    CHECK(history(stacked.metadata).size() == 2);

    // Numbers agree as numbers; texts without trailing blanks.
    ImageMetadata other = red_again;
    for (HeaderKeyword& keyword : other.keywords) {
        if (keyword.name == "XPIXSZ") {
            keyword.value = 4.0;
        } else if (keyword.name == "OBJECT") {
            keyword.value = std::string("NGC 2903   ");
        } else if (keyword.name == "EXPTIME") {
            keyword.value = 180.0;
        }
    }
    const std::vector<MetadataSource> mixed{{&red, "a", width, height},
                                            {&other, "b", width, height}};
    const ImageMetadata compared = starbench::result_metadata(mixed, width, height).metadata;
    CHECK(find(compared, "XPIXSZ") != nullptr);
    CHECK(find(compared, "OBJECT") != nullptr);
    CHECK(find(compared, "EXPTIME") == nullptr);
}

TEST_CASE("result metadata: registered sources of which only some are solved",
          "[result_metadata]") {
    const ImageMetadata luminance = header("L", "2026-02-01T21:00:00", std::nullopt);
    const ImageMetadata red = header("R", "2026-02-02T21:00:00", solution());
    const ImageMetadata green = header("G", "2026-02-03T21:00:00", std::nullopt);
    const std::vector<MetadataSource> sources{
        {&luminance, "L", width, height}, {&red, "R", width, height}, {&green, "G", width, height}};
    const starbench::ResultMetadata made = starbench::result_metadata(sources, width, height, true);
    CHECK(made.notes.empty());
    REQUIRE(made.solution_source == std::size_t{1});
    CHECK(solution_of(made.metadata) == solution_of(red));
    CHECK(find(made.metadata, "OBJECT") != nullptr);

    // One of them of another size: it was not registered onto the others, and nothing says
    // where the solved one's sky lies in it.
    const std::vector<MetadataSource> unregistered{{&luminance, "L", width + 10, height},
                                                   {&red, "R", width, height}};
    const starbench::ResultMetadata refused =
        starbench::result_metadata(unregistered, width, height, true);
    CHECK_FALSE(refused.solution_source);
    CHECK_FALSE(solution_of(refused.metadata));
    REQUIRE(refused.notes.size() == 1);
    CHECK_THAT(refused.notes.front(), ContainsSubstring("'L' is 310 x 200 pixels"));
    CHECK_THAT(refused.notes.front(), ContainsSubstring("'R'"));
}

TEST_CASE("result metadata: solutions that differ are not carried over, and the notes say so",
          "[result_metadata]") {
    const ImageMetadata red = header("R", "2026-02-01T21:00:00", solution());
    const ImageMetadata green = header("G", "2026-02-02T21:00:00", solution(0.1, 0.0));
    // Not registered: dithered by 12 pixels.
    const ImageMetadata blue = header("B", "2026-02-03T21:00:00", solution(12.0, 0.0));
    const std::vector<MetadataSource> sources{{&red, "M81_R", width, height},
                                              {&green, "M81_G", width, height},
                                              {&blue, "M81_B", width, height}};
    const starbench::ResultMetadata made = starbench::result_metadata(sources, width, height, true);
    CHECK_FALSE(made.solution_source);
    CHECK_FALSE(solution_of(made.metadata));
    CHECK(std::none_of(made.metadata.keywords.begin(), made.metadata.keywords.end(),
                       [](const HeaderKeyword& keyword) {
                           return starbench::is_world_coordinate_keyword(keyword.name);
                       }));
    // The other keywords follow their own rule.
    CHECK(find(made.metadata, "OBJECT") != nullptr);
    REQUIRE(made.notes.size() == 1);
    const std::string& note = made.notes.front();
    CHECK_THAT(note, ContainsSubstring("'M81_B' from 'M81_R' by up to 12.0 pixels (18.0 "
                                       "arcseconds)"));
    // Green agrees with red within the tolerance, so it is not named.
    CHECK_THAT(note, !ContainsSubstring("'M81_G'"));
    CHECK_THAT(note, ContainsSubstring("Plate Solve"));
    // The difference is the largest over the image: a turn of the solution counts at the
    // corners.
    WorldCoordinates turned = solution();
    const double angle = 0.5 * std::acos(-1.0) / 180.0;
    const auto m = turned.matrix;
    turned.matrix = {m[0] * std::cos(angle) - m[1] * std::sin(angle),
                     m[0] * std::sin(angle) + m[1] * std::cos(angle),
                     m[2] * std::cos(angle) - m[3] * std::sin(angle),
                     m[2] * std::sin(angle) + m[3] * std::cos(angle)};
    const double difference = starbench::solution_difference(solution(), turned, width, height);
    CHECK(difference > 1.0);
    CHECK(difference < 2.0);
}

TEST_CASE("result metadata: the same solution is carried where its distortion has no inverse",
          "[result_metadata]") {
    // The distortion folds the plane over inside the image: the corners do not come back from the
    // sky to where they were.
    WorldCoordinates folded = solution();
    SipPolynomial a(2);
    a.set_coefficient(2, 0, 5.0e-3);
    folded.distortion.a = a;
    CHECK(starbench::solution_difference(folded, folded, width, height) > 5.0);
    const ImageMetadata red = header("R", "2026-02-01T21:00:00", folded);
    const ImageMetadata green = header("G", "2026-02-02T21:00:00", folded);
    const std::vector<MetadataSource> sources{{&red, "M81_R", width, height},
                                              {&green, "M81_G", width, height}};
    const starbench::ResultMetadata made = starbench::result_metadata(sources, width, height, true);
    CHECK(made.solution_source == std::optional<std::size_t>(0));
    CHECK(made.notes.empty());
    CHECK(solution_of(made.metadata) == solution_of(red));
}

TEST_CASE("result metadata: channels solved one by one carry the first solution",
          "[result_metadata]") {
    // Registered channels, each solved on its own: the solutions differ by a pixel or two.
    const ImageMetadata red = header("R", "2026-02-01T21:00:00", solution());
    const ImageMetadata green = header("G", "2026-02-02T21:00:00", solution(1.5, -1.0));
    const ImageMetadata blue = header("B", "2026-02-03T21:00:00", solution(0.2, 0.1));
    const std::vector<MetadataSource> sources{{&red, "M81_R", width, height},
                                              {&green, "M81_G", width, height},
                                              {&blue, "M81_B", width, height}};
    const starbench::ResultMetadata made = starbench::result_metadata(sources, width, height, true);
    REQUIRE(made.solution_source);
    CHECK(*made.solution_source == 0);
    const auto carried = solution_of(made.metadata);
    REQUIRE(carried);
    CHECK(starbench::solution_difference(*carried, solution(), width, height) < 1e-6);
    REQUIRE(made.notes.size() == 1);
    CHECK_THAT(made.notes.front(), ContainsSubstring("differ a little"));
    CHECK_THAT(made.notes.front(), ContainsSubstring("'M81_G' from 'M81_R' by up to 1.80 pixels"));
    CHECK_THAT(made.notes.front(), !ContainsSubstring("'M81_B'"));
    CHECK_THAT(made.notes.front(), ContainsSubstring("the result has that of 'M81_R'"));
}

TEST_CASE("result metadata: a solved source of another size than the result", "[result_metadata]") {
    const ImageMetadata red = header("R", "2026-02-01T21:00:00", solution());
    const std::vector<MetadataSource> sources{{&red, "R", width, height}};
    const starbench::ResultMetadata made = starbench::result_metadata(sources, 150, 100);
    CHECK_FALSE(solution_of(made.metadata));
    REQUIRE(made.notes.size() == 1);
    CHECK_THAT(made.notes.front(), ContainsSubstring("the result 150 x 100 pixels"));
    CHECK(find(made.metadata, "OBJECT") != nullptr);
}

TEST_CASE("result metadata: a single source of the same size keeps every keyword",
          "[result_metadata]") {
    Image image = channel(header("Ha", "2026-02-01T21:00:00", solution()), 0.5F);
    image.metadata().icc_profile = {std::byte{7}};
    const ImageMetadata kept = starbench::result_metadata(image);
    CHECK(kept.keywords == image.metadata().keywords);
    CHECK(kept.icc_profile.empty());
    // World coordinates that read_world_coordinates cannot read are kept as they are, too.
    image.metadata().keywords = {{"CTYPE1", std::string("RA---SIN"), ""},
                                 {"CTYPE2", std::string("DEC--SIN"), ""},
                                 {"CRPIX1", 10.0, ""},
                                 {"OBJECT", std::string("M 31"), ""}};
    CHECK(starbench::result_metadata(image).keywords == image.metadata().keywords);
    // Of two sources that differ in them, they go.
    ImageMetadata moved = image.metadata();
    moved.keywords[2].value = 12.0;
    const std::vector<MetadataSource> two{{&image.metadata(), "a", width, height},
                                          {&moved, "b", width, height}};
    const ImageMetadata made = starbench::result_metadata(two, width, height).metadata;
    CHECK(find(made, "CTYPE1") == nullptr);
    CHECK(find(made, "OBJECT") != nullptr);
    CHECK_THROWS_AS(starbench::result_metadata(std::span<const MetadataSource>{}, 1, 1),
                    std::invalid_argument);
}

TEST_CASE("result metadata: combined channels carry the solution of solved channels",
          "[result_metadata][channels]") {
    const Image red = channel(header("R", "2026-02-01T21:00:00", solution()), 0.2F);
    const Image green = channel(header("G", "2026-02-02T21:00:00", solution(0.05, 0.0)), 0.4F);
    const Image blue = channel(header("B", "2026-02-03T21:00:00", std::nullopt), 0.6F);
    std::vector<starbench::ChannelSource> sources{{&red, "R"}, {&green, "G"}, {&blue, "B"}};
    std::vector<std::string> said;
    starbench::ExecutionContext context;
    context.messages = [&](std::string_view note) { said.emplace_back(note); };
    const Image rgb = starbench::combine_channels(sources, starbench::plain_channel_mix(),
                                                  starbench::ColourSpace::rgb, context);
    CHECK(said.empty());
    CHECK(solution_of(rgb.metadata()) == solution_of(red.metadata()));
    CHECK(find(rgb.metadata(), "FILTER") == nullptr);
    CHECK(find(rgb.metadata(), "OBJECT") != nullptr);
    CHECK(history(rgb.metadata()).back() == "blue = 1 x B");

    // The order of the channels decides: with blue first in the mix, its header comes first,
    // and the solution comes from the first solved source in that order, green.
    starbench::ChannelMix reversed;
    reversed.weights = {std::vector<double>{0.0, 0.0, 1.0}, std::vector<double>{0.0, 1.0, 0.0},
                        std::vector<double>{1.0, 0.0, 0.0}};
    const Image bgr = starbench::combine_channels(sources, reversed);
    CHECK(solution_of(bgr.metadata()) == solution_of(green.metadata()));

    // A header given apart from the image, as the composite of a document has none.
    const Image bare_red = channel({}, 0.2F);
    sources[0] = {&bare_red, "R", starbench::ChannelFilter::other, &red.metadata()};
    CHECK(solution_of(
              starbench::combine_channels(sources, starbench::plain_channel_mix()).metadata()) ==
          solution_of(red.metadata()));

    // Channels that were not registered: no solution, and the messages say why.
    const Image shifted = channel(header("B", "2026-02-03T21:00:00", solution(25.0, 3.0)), 0.6F);
    sources = {{&red, "R"}, {&green, "G"}, {&shifted, "B"}};
    said.clear();
    const Image unregistered = starbench::combine_channels(sources, starbench::plain_channel_mix(),
                                                           starbench::ColourSpace::hsv, context);
    CHECK_FALSE(solution_of(unregistered.metadata()));
    REQUIRE(said.size() == 1);
    CHECK_THAT(said.front(), ContainsSubstring("'B' from 'R'"));

    // The lightness: the luminance image comes first, and its solution agrees.
    const Image luminance = channel(header("L", "2026-02-04T21:00:00", solution(0.0, -0.05)), 0.5F);
    Image coloured = rgb;
    coloured.metadata().icc_profile = {std::byte{3}};
    const Image lrgb = starbench::replace_lightness(coloured, "RGB", luminance, "L", 1.0);
    CHECK(solution_of(lrgb.metadata()) == solution_of(luminance.metadata()));
    CHECK(lrgb.metadata().icc_profile == coloured.metadata().icc_profile);
    CHECK(find(lrgb.metadata(), "OBJECT") != nullptr);
    CHECK(history(lrgb.metadata()).back() == "Starbench replace_lightness: CIE L* from L, "
                                             "strength 1");
    // A luminance image whose header is given apart, without a solution: the colour image's.
    const Image bare = channel({}, 0.5F);
    const ImageMetadata unsolved = header("L", "2026-02-04T21:00:00", std::nullopt);
    const Image with_header =
        starbench::replace_lightness(rgb, "RGB", bare, "L", 1.0, {}, &unsolved);
    CHECK(solution_of(with_header.metadata()) == solution_of(rgb.metadata()));
    CHECK(find(with_header.metadata(), "OBJECT") != nullptr);
}

TEST_CASE("result metadata: split channels, the luminance and a removed part keep the header",
          "[result_metadata][channels]") {
    Image colour(width, height, 3);
    colour.metadata() = header("RGB", "2026-02-01T21:00:00", solution());
    for (const Image& part : starbench::split_channels(colour, "M1")) {
        CHECK(solution_of(part.metadata()) == solution_of(colour.metadata()));
        CHECK(find(part.metadata(), "DATE-OBS") != nullptr);
    }
    for (const Image& part : starbench::split_channels(colour, "M1", starbench::ColourSpace::lab)) {
        CHECK(solution_of(part.metadata()) == solution_of(colour.metadata()));
    }
    CHECK(solution_of(starbench::extract_luminance(colour, "M1").metadata()) ==
          solution_of(colour.metadata()));
    const Image before = channel(header("Ha", "2026-02-01T21:00:00", solution()), 0.5F);
    const Image after = channel(before.metadata(), 0.25F);
    const Image stars = starbench::removed_part(before, after, starbench::RemovedPartForm::added);
    CHECK(solution_of(stars.metadata()) == solution_of(before.metadata()));
}

TEST_CASE("result metadata: a stack keeps the solution its frames agree on",
          "[result_metadata][frames]") {
    const auto directory = starbench::test::fresh_directory("result_metadata_stack");
    std::vector<std::filesystem::path> registered;
    std::vector<std::filesystem::path> dithered;
    for (int i = 0; i < 3; ++i) {
        const std::string date = "2026-02-01T21:0" + std::to_string(i) + ":00";
        Image frame =
            channel(header("Ha", date, solution()), 0.25F + 0.01F * static_cast<float>(i));
        registered.push_back(directory / ("registered_" + std::to_string(i) + ".fits"));
        starbench::save_image(frame, registered.back());
        frame.metadata() = header("Ha", date, solution(4.0 * i, -3.0 * i));
        dithered.push_back(directory / ("dithered_" + std::to_string(i) + ".fits"));
        starbench::save_image(frame, dithered.back());
    }
    const starbench::FrameCombination stack = starbench::combine_frames(registered);
    const auto solved = solution_of(stack.image.metadata());
    REQUIRE(solved);
    CHECK(starbench::solution_difference(*solved, solution(), width, height) < 1e-9);
    // The first frame's other keywords, as before.
    CHECK(find(stack.image.metadata(), "DATE-OBS") != nullptr);
    CHECK(find(stack.image.metadata(), "FILTER") != nullptr);
    CHECK(std::none_of(stack.report.warnings.begin(), stack.report.warnings.end(),
                       [](const std::string& warning) {
                           return warning.find("astrometric") != std::string::npos;
                       }));

    const starbench::FrameCombination unregistered = starbench::combine_frames(dithered);
    CHECK_FALSE(solution_of(unregistered.image.metadata()));
    CHECK(find(unregistered.image.metadata(), "OBJECT") != nullptr);
    CHECK(std::any_of(unregistered.report.warnings.begin(), unregistered.report.warnings.end(),
                      [](const std::string& warning) {
                          return warning.find("'dithered_1.fits' from 'dithered_0.fits'") !=
                                 std::string::npos;
                      }));
}
