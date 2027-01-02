// SPDX-License-Identifier: GPL-3.0-or-later

// The colour pattern that the steps on frames record in their results: that of the pixels as they
// lie in the result, also where the file of the frame says it in another way than BAYERPAT alone
// (rows stored from the bottom up, offsets).

#include "frame_test_support.h"
#include "test_support.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <starbench/calibration.h>
#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/defects.h>
#include <starbench/frame_combination.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/line_pattern.h>
#include <starbench/local_normalisation.h>
#include <starbench/superbias.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::WithinAbs;
using starbench::CfaPattern;
using starbench::Image;
using starbench::ImageMetadata;

namespace {

constexpr std::size_t width = 72;
/// What the red, green and blue pixels of the frames hold.
constexpr std::array<double, 3> levels{0.3, 0.2, 0.1};

/// How the file of a frame gives its pattern.
struct Stored {
    const char* name;
    std::size_t height;
    bool bottom_up;
    /// The pattern of the pixels, from the top of the image.
    const char* pattern;
    /// The keywords of the file.
    const char* bayerpat;
    int x_offset;
    int y_offset;
    /// The pattern of the element of an XISF file, which then has no keywords.
    const char* element = nullptr;
};

/// The first as most programs write it; the others say the same pattern in other ways.
constexpr std::array<Stored, 6> all_files{{
    {"plain", 64, false, "RGGB", "RGGB", 0, 0},
    {"bottom_up", 64, true, "RGGB", "GBRG", 0, 0},
    {"bottom_up_odd", 65, true, "GRBG", "GRBG", 0, 0},
    {"offsets", 64, false, "RGGB", "BGGR", 1, 1},
    {"bottom_up_offset", 64, true, "RGGB", "RGGB", 0, 1},
    {"element", 64, false, "RGGB", "", 0, 0, "RGGB"},
}};

/// Those that this build reads.
std::vector<Stored> files() {
    std::vector<Stored> result;
    for (const Stored& stored : all_files) {
        if (stored.element == nullptr || starbench::format_available(starbench::FileFormat::xisf)) {
            result.push_back(stored);
        }
    }
    return result;
}

/// A frame of a colour camera: every pixel has the level of its filter, and a little noise.
std::filesystem::path save_frame_as(const Stored& stored, const std::filesystem::path& path,
                                    unsigned seed) {
    const CfaPattern pattern = *starbench::parse_cfa_pattern(stored.pattern);
    std::mt19937 random(seed);
    Image image(width, stored.height, 1);
    for (std::size_t y = 0; y < stored.height; ++y) {
        const std::size_t row = stored.bottom_up ? stored.height - 1 - y : y;
        for (std::size_t x = 0; x < width; ++x) {
            const double noise = static_cast<double>(random()) / 4294967296.0 - 0.5;
            image.at(x, row) = static_cast<float>(
                levels[pattern.colour_index(CfaPattern::place(x, y))] + 0.002 * noise);
        }
    }
    if (stored.element != nullptr) {
        starbench::test::write_xisf_with_cfa(image, stored.element, path);
        return path;
    }
    auto& keywords = image.metadata().keywords;
    keywords.push_back({"BAYERPAT", std::string(stored.bayerpat), "as the camera says"});
    if (stored.x_offset != 0) {
        keywords.push_back({"XBAYROFF", static_cast<std::int64_t>(stored.x_offset), ""});
    }
    if (stored.y_offset != 0) {
        keywords.push_back({"YBAYROFF", static_cast<std::int64_t>(stored.y_offset), ""});
    }
    starbench::test::save_frame(image, path);
    if (stored.bottom_up) {
        std::string bytes = starbench::test::read_file(path);
        const std::size_t at = bytes.find("ROWORDER= 'TOP-DOWN'");
        REQUIRE(at != std::string::npos);
        std::string card = "ROWORDER= 'BOTTOM-UP'";
        card.resize(80, ' ');
        bytes.replace(at, 80, card);
        starbench::test::write_file(path, bytes);
    }
    return path;
}

/// Four frames of the kind in a new folder.
std::vector<std::filesystem::path> save_frames(const Stored& stored,
                                               const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> frames;
    for (unsigned i = 0; i < 4; ++i) {
        frames.push_back(
            save_frame_as(stored,
                          directory / ("frame" + std::to_string(i) +
                                       (stored.element != nullptr ? ".xisf" : ".fits")),
                          i + 1));
    }
    return frames;
}

/// The pattern that the header names by itself, as every reader of a file written of it takes it.
std::string recorded(const ImageMetadata& metadata, std::size_t height) {
    const auto pattern = starbench::read_cfa_pattern(metadata, 1, height).pattern;
    return pattern ? pattern->text() : std::string("none");
}

std::string recorded(const Image& image) { return recorded(image.metadata(), image.height()); }

/// The pattern that the levels of the pixels show.
std::string seen(const Image& image) {
    std::string letters;
    for (std::size_t place = 0; place < 4; ++place) {
        std::vector<double> values;
        for (std::size_t y = place / 2; y < image.height(); y += 2) {
            for (std::size_t x = place % 2; x < image.width(); x += 2) {
                values.push_back(image.at(x, y));
            }
        }
        const double level = starbench::test::median_of(values);
        letters += level > 0.25 ? 'R' : level > 0.15 ? 'G' : 'B';
    }
    return letters;
}

/// A new folder for the frames of one way to store them.
std::filesystem::path folder_of(const char* what, const Stored& stored) {
    return starbench::test::fresh_directory(std::string("cfa_") + what + "_" + stored.name);
}

} // namespace

TEST_CASE("Masters name the colour pattern of their pixels", "[frame_combination][cfa]") {
    for (const Stored& stored : files()) {
        CAPTURE(stored.name);
        const auto directory = folder_of("masters", stored);
        const auto frames = save_frames(stored, directory);

        starbench::FrameCombinationOptions options;
        const Image bias = starbench::combine_frames(frames, options).image;
        CHECK(seen(bias) == stored.pattern);
        CHECK(recorded(bias) == stored.pattern);
        options.normalisation = starbench::FrameNormalisation::multiplicative;
        CHECK(recorded(starbench::combine_frames(frames, options).image) == stored.pattern);
        options.cfa_sites = false;
        const Image flat = starbench::combine_frames(frames, options).image;
        CHECK(seen(flat) == stored.pattern);
        CHECK(recorded(flat) == stored.pattern);

        // A master stored in this way, modelled from its file.
        const auto model = directory / "superbias.fits";
        starbench::write_superbias(frames[0], model, {}, false);
        CHECK(recorded(starbench::load_image(model)) == stored.pattern);

        // Calibration takes the flat's colours for those of the lights: each keeps its level.
        const auto flat_file = directory / "flat.fits";
        starbench::save_image(flat, flat_file);
        starbench::CalibrationOptions calibration;
        calibration.master_flat = flat_file;
        starbench::CalibrationOutput output;
        output.directory = directory / "calibrated";
        const auto report = starbench::calibrate_frames(frames, calibration, output);
        for (const auto& frame : report.frames) {
            CHECK(std::none_of(frame.calibration.warnings.begin(), frame.calibration.warnings.end(),
                               [](const std::string& warning) {
                                   return warning.find("CFA pattern") != std::string::npos;
                               }));
            const Image calibrated = starbench::load_image(frame.output);
            CHECK(seen(calibrated) == stored.pattern);
            CHECK(recorded(calibrated) == stored.pattern);
        }
    }
}

TEST_CASE("A defect map of a master with offsets names the pattern of its pixels",
          "[defects][cfa]") {
    for (const Stored& stored : files()) {
        CAPTURE(stored.name);
        const auto frames = save_frames(stored, folder_of("defect_map", stored));
        const Image dark = starbench::load_image_with_pattern(frames[0]);
        CHECK(recorded(starbench::make_defect_map(dark).image) == stored.pattern);
        if (!stored.bottom_up && stored.element == nullptr) {
            // The header as it is in the file, which here tells enough by itself.
            CHECK(recorded(starbench::make_defect_map(starbench::load_image(frames[0])).image) ==
                  stored.pattern);
        }
    }
}

TEST_CASE("Corrected lights keep the colours that Debayer makes of them", "[cosmetic][cfa]") {
    for (const Stored& stored : files()) {
        CAPTURE(stored.name);
        const auto directory = folder_of("cosmetic", stored);
        const auto frames = save_frames(stored, directory);
        starbench::CosmeticCorrectionOptions options;
        options.line_pattern = starbench::LinePatternOptions{};
        std::vector<std::string> received(frames.size());
        options.io.receive = [&](std::size_t i, const std::filesystem::path&, const Image& image) {
            received[i] = recorded(image);
        };
        starbench::CosmeticOutput output;
        output.directory = directory / "corrected";
        const auto report = starbench::cosmetic_correct_frames(frames, options, output);
        REQUIRE(report.corrected == frames.size());

        starbench::DebayerOptions method;
        method.method = starbench::DebayerMethod::superpixel;
        starbench::DebayerOutput debayered;
        debayered.directory = directory / "debayered";
        std::vector<std::filesystem::path> corrected;
        for (const auto& frame : report.frames) {
            corrected.push_back(frame.output);
        }
        const auto colours = starbench::debayer_frames(corrected, method, debayered);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            const Image image = starbench::load_image(corrected[i]);
            CHECK(seen(image) == stored.pattern);
            CHECK(recorded(image) == stored.pattern);
            CHECK(received[i] == stored.pattern);
            REQUIRE(colours.frames[i].outputs.size() == 1);
            const Image colour = starbench::load_image(colours.frames[i].outputs[0]);
            for (std::size_t c = 0; c < 3; ++c) {
                CAPTURE(c);
                CHECK_THAT(starbench::test::median_of(starbench::test::plane_of(colour, c)),
                           WithinAbs(levels[c], 0.001));
            }
        }

        // The same of its own results, and of the frames open in the program, whose headers
        // name the pattern already.
        options.io.write_files = false;
        received.assign(frames.size(), {});
        (void)starbench::cosmetic_correct_frames(corrected, options, output);
        CHECK(std::count(received.begin(), received.end(), stored.pattern) == 4);
        for (const auto& path : frames) {
            auto open = std::make_shared<const Image>(starbench::load_image_with_pattern(path));
            options.io.images[path] = {open, open->metadata()};
        }
        received.assign(frames.size(), {});
        (void)starbench::cosmetic_correct_frames(frames, options, output);
        CHECK(std::count(received.begin(), received.end(), stored.pattern) == 4);
    }
}

TEST_CASE("An integration of raw frames names the pattern of its part", "[integration][cfa]") {
    for (const Stored& stored : files()) {
        CAPTURE(stored.name);
        const auto frames = save_frames(stored, folder_of("integration", stored));
        const CfaPattern pattern = *starbench::parse_cfa_pattern(stored.pattern);
        starbench::IntegrationOptions options;
        options.output_normalisation = starbench::IntegrationNormalisation::none;
        CHECK(recorded(starbench::integrate_frames(frames, options).image) == stored.pattern);
        const std::array<std::array<std::size_t, 2>, 5> corners{
            {{0, 0}, {1, 0}, {0, 1}, {3, 5}, {2, 4}}};
        for (const auto& [x, y] : corners) {
            CAPTURE(x, y);
            options.region = starbench::IntegrationRegion{x, y, 20, 18};
            const auto made = starbench::integrate_frames(frames, options);
            const std::string expected = pattern.shifted(x, y).text();
            CHECK(seen(made.image) == expected);
            CHECK(recorded(made.image) == expected);
            REQUIRE(made.low_rejection_map);
            CHECK(recorded(*made.low_rejection_map) == expected);
        }
    }
}

TEST_CASE("An integration of frames with another pattern can be cropped",
          "[integration][xisf][cfa]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("this build has no XISF support");
    }
    // The header does not name the pattern, which the crop could not move.
    const auto directory = starbench::test::fresh_directory("cfa_integration_rgbw");
    std::vector<std::filesystem::path> frames;
    for (unsigned i = 0; i < 4; ++i) {
        Image image(width, 64, 1);
        std::mt19937 random(i + 1);
        for (float& sample : image.samples()) {
            sample = static_cast<float>(0.2 + 0.002 * static_cast<double>(random()) / 4294967296.0);
        }
        for (std::size_t y = 0; y < image.height(); ++y) {
            image.at(0, y) = std::numeric_limits<float>::quiet_NaN();
        }
        frames.push_back(directory / ("frame" + std::to_string(i) + ".xisf"));
        starbench::test::write_xisf_with_cfa(image, "RGBW", frames.back());
    }
    starbench::IntegrationOptions options;
    options.crop_to_common_area = true;
    const auto made = starbench::integrate_frames(frames, options);
    CHECK(made.report.cropped_to_common_area);
    CHECK(made.image.width() == width - 1);
}

TEST_CASE("Local normalisation of raw frames keeps their colours", "[local_normalisation][cfa]") {
    for (const Stored& stored : files()) {
        for (const auto chosen : {starbench::NormalisationReference::best_frame,
                                  starbench::NormalisationReference::best_frames,
                                  starbench::NormalisationReference::file}) {
            CAPTURE(stored.name, starbench::identifier(chosen));
            const auto directory = folder_of("local_normalisation", stored);
            const auto frames = save_frames(stored, directory);
            starbench::LocalNormalisationOptions options;
            options.reference = chosen;
            options.reference_file = frames[1];
            options.scale = 32.0;
            options.match_brightness = false;
            options.reference_output = directory / "reference.fits";
            options.output_directory = directory / "normalised";
            options.write_normalised_frames = true;
            const auto report = starbench::compute_local_normalisation(frames, options);
            CHECK(recorded(starbench::load_image(options.reference_output)) == stored.pattern);
            for (const auto& frame : report.frames) {
                CAPTURE(frame.message);
                REQUIRE_FALSE(frame.normalised_file.empty());
                const Image normalised = starbench::load_image(frame.normalised_file);
                CHECK(seen(normalised) == stored.pattern);
                CHECK(recorded(normalised) == stored.pattern);
            }
        }
    }
}
