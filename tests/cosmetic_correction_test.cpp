// SPDX-License-Identifier: GPL-3.0-or-later

// Cosmetic correction (starbench/cosmetic_correction.h) on synthetic truth: raw colour frames with
// stars and noise, and planted hot and cold pixels, clusters, columns and defects next to stars;
// the share found and replaced, the stars kept, the replaced values against the truth, with and
// without the test across the colours; the sources (master dark by limit, level and share, defect
// map, defect list) and the list format; the batch with its refusals, cancellation and the same
// files for any number of threads.

#include "frame_test_support.h"
#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/defects.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CosmeticCorrectionOptions;
using starbench::DefectListEntry;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterError;
using starbench::ProcessError;

namespace {

using Pixel = std::pair<std::size_t, std::size_t>; // x, y

ExecutionContext threads(unsigned count) {
    ExecutionContext context;
    context.thread_limit = count;
    return context;
}

void set_text(Image& image, const std::string& name, const std::string& value) {
    std::erase_if(image.metadata().keywords,
                  [&](const starbench::HeaderKeyword& keyword) { return keyword.name == name; });
    image.metadata().keywords.push_back({name, value, ""});
}

struct Star {
    double x;
    double y;
    double peak;
};

/// A raw colour frame (RGGB) of a sky with stars of a FWHM of 2.2 pixels, sharp for a colour
/// sensor, and noise of 0.002, without defects (the truth), and the same with planted defects.
struct Frame {
    static constexpr std::size_t width = 160;
    static constexpr std::size_t height = 120;
    static constexpr double noise = 0.002;
    double star_sigma = 2.2 / 2.354820045;
    std::vector<Star> stars;
    Image truth;
    Image defective;
    std::set<Pixel> hot;
    std::set<Pixel> cold;
    std::set<Pixel> column;
    /// The pixels of the stars' cores: within 2 pixels of a centre.
    std::set<Pixel> cores;

    explicit Frame(unsigned seed, double star_fwhm = 2.2) : star_sigma(star_fwhm / 2.354820045) {
        const starbench::CfaPattern pattern = *starbench::parse_cfa_pattern("RGGB");
        const std::array<double, 3> colour{1.0, 0.8, 0.6};
        for (std::size_t k = 0; k < 12; ++k) {
            // Bright and faint stars at whole, half and odd positions.
            stars.push_back(
                {15.0 + 12.0 * static_cast<double>(k % 6) + 0.37 * static_cast<double>(k),
                 20.0 + 40.0 * static_cast<double>(k / 6) + 0.5 * static_cast<double>(k % 3),
                 k % 2 == 0 ? 0.6 : 0.05});
        }
        const std::vector<float> noise_values =
            starbench::test::with_noise(std::vector<double>(width * height, 0.0), 1.0, seed);
        truth = Image(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const std::size_t c = pattern.colour_index(starbench::CfaPattern::place(x, y));
                double v = 0.1 + 0.02 * static_cast<double>(c);
                for (const Star& star : stars) {
                    const double dx = static_cast<double>(x) - star.x;
                    const double dy = static_cast<double>(y) - star.y;
                    v += star.peak * colour[c] *
                         std::exp(-(dx * dx + dy * dy) / (2.0 * star_sigma * star_sigma));
                    if (dx * dx + dy * dy <= 4.0) {
                        cores.insert({x, y});
                    }
                }
                truth.at(x, y) = static_cast<float>(
                    v + noise * static_cast<double>(noise_values[y * width + x]));
            }
        }
        set_text(truth, "BAYERPAT", "RGGB");
        defective = truth;
        // Isolated hot pixels of 5 to 200 times the noise and cold ones, in the background.
        for (std::size_t k = 0; k < 40; ++k) {
            const std::size_t x = 7 + (k * 37) % 146;
            const std::size_t y = 100 + (k * 13) % 16;
            if (k % 4 == 3) {
                cold.insert({x, y});
                defective.at(x, y) -= static_cast<float>(0.03);
            } else {
                hot.insert({x, y});
                defective.at(x, y) +=
                    static_cast<float>(noise * (8.0 + 5.0 * static_cast<double>(k)));
            }
        }
        // Clusters of two and three.
        for (const Pixel& pixel :
             std::vector<Pixel>{{30, 5}, {31, 5}, {60, 8}, {61, 9}, {62, 8}, {90, 6}, {90, 7}}) {
            hot.insert(pixel);
            defective.at(pixel.first, pixel.second) += 0.1F;
        }
        // Hot pixels next to stars: 2 to 3 pixels from a centre, on the flank.
        for (std::size_t k = 0; k < stars.size(); k += 3) {
            const auto x = static_cast<std::size_t>(std::lround(stars[k].x + 3.0));
            const auto y = static_cast<std::size_t>(std::lround(stars[k].y));
            if (cores.contains({x, y})) {
                continue;
            }
            hot.insert({x, y});
            defective.at(x, y) += 0.3F;
        }
        // A hot column in the lower half.
        for (std::size_t y = 60; y < height; ++y) {
            column.insert({141, y});
            defective.at(141, y) += static_cast<float>(10.0 * noise);
        }
    }
};

struct Outcome {
    std::size_t hot_found = 0;
    std::size_t cold_found = 0;
    std::size_t column_found = 0;
    std::size_t cores_changed = 0;
    std::size_t others_changed = 0;
    double repair_rms = 0.0; // over the planted defects outside the stars' cores
};

Outcome judge(const Frame& frame, const Image& corrected) {
    Outcome outcome;
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t y = 0; y < Frame::height; ++y) {
        for (std::size_t x = 0; x < Frame::width; ++x) {
            const bool changed = corrected.at(x, y) != frame.defective.at(x, y);
            const Pixel pixel{x, y};
            const bool planted = frame.hot.contains(pixel) || frame.cold.contains(pixel) ||
                                 frame.column.contains(pixel);
            if (changed) {
                outcome.hot_found += frame.hot.contains(pixel) ? 1U : 0U;
                outcome.cold_found += frame.cold.contains(pixel) ? 1U : 0U;
                outcome.column_found += frame.column.contains(pixel) ? 1U : 0U;
                if (!planted) {
                    outcome.cores_changed += frame.cores.contains(pixel) ? 1U : 0U;
                    outcome.others_changed += frame.cores.contains(pixel) ? 0U : 1U;
                }
            }
            if (planted && !frame.cores.contains(pixel)) {
                const double d = corrected.at(x, y) - frame.truth.at(x, y);
                sum += d * d;
                ++count;
            }
        }
    }
    outcome.repair_rms = std::sqrt(sum / static_cast<double>(count));
    return outcome;
}

/// A master dark of the frames' sensor (RGGB): a level of 0.01 with noise of 0.0005, the planted
/// hot pixels of the frame, a few more, and the hot column.
Image dark_of(const Frame& frame) {
    const std::vector<float> noise_values = starbench::test::with_noise(
        std::vector<double>(Frame::width * Frame::height, 0.0), 1.0, 99);
    Image dark(Frame::width, Frame::height, 1);
    for (std::size_t i = 0; i < noise_values.size(); ++i) {
        dark.plane(0)[i] = 0.01F + 0.0005F * noise_values[i];
    }
    for (const Pixel& pixel : frame.hot) {
        dark.at(pixel.first, pixel.second) += 0.05F;
    }
    for (const Pixel& pixel : frame.column) {
        dark.at(pixel.first, pixel.second) += 0.005F;
    }
    set_text(dark, "BAYERPAT", "RGGB");
    return dark;
}

std::string bytes_of(const Image& image) {
    std::string bytes;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const auto plane = image.plane(c);
        bytes.append(reinterpret_cast<const char*>(plane.data()), plane.size() * sizeof(float));
    }
    return bytes;
}

starbench::CosmeticOutput output_in(const std::filesystem::path& directory) {
    starbench::CosmeticOutput output;
    output.directory = directory;
    return output;
}

} // namespace

TEST_CASE("Cosmetic correction finds the planted defects of raw colour frames and keeps stars",
          "[cosmetic]") {
    // Stars of a FWHM of 2.2 and 1.6 pixels, bright (300 noise units) and faint (25 units).
    for (const unsigned seed : {1U, 2U, 3U}) {
        for (const double fwhm : {2.2, 1.6}) {
            INFO("seed " << seed << ", stars of FWHM " << fwhm);
            const Frame frame(seed, fwhm);
            // The defaults: detection with the test across the colours, for stars of 2 pixels.
            Image corrected = frame.defective;
            const auto result =
                starbench::cosmetic_correct_image(corrected, nullptr, CosmeticCorrectionOptions{});
            CHECK(result.neighbours == starbench::DefectNeighbours::cfa);
            const Outcome with = judge(frame, corrected);
            CHECK(with.hot_found >= frame.hot.size() - 1);
            CHECK(with.cold_found == frame.cold.size());
            CHECK(with.others_changed == 0);
            CHECK(with.cores_changed <= 2);
            CHECK(result.defects.found >= with.hot_found + with.cold_found);

            // Without that test, defects are judged by their neighbours of the same colour alone,
            // two pixels away: stars sharper than star_fwhm lose their cores, and for stars of
            // that width fewer hot pixels are found; to find as many, star_fwhm must be wider
            // than the stars, which cuts their cores. (Automatic, star_fwhm is 1 pixel there.)
            CosmeticCorrectionOptions plain;
            plain.detection.cfa_star_test = false;
            plain.detection.star_fwhm = 2.0;
            Image same_colour = frame.defective;
            static_cast<void>(starbench::cosmetic_correct_image(same_colour, nullptr, plain));
            const Outcome without = judge(frame, same_colour);
            if (fwhm < 2.0) {
                CHECK(without.cores_changed >= 10);
                continue;
            }
            CHECK(without.hot_found + 5 <= with.hot_found);
            CHECK(without.cores_changed == 0);
            plain.detection.star_fwhm = 3.0;
            Image wider = frame.defective;
            static_cast<void>(starbench::cosmetic_correct_image(wider, nullptr, plain));
            CHECK(judge(frame, wider).cores_changed >= 10);
        }
    }
}

TEST_CASE("Cosmetic correction replaces with the same colour and repairs close to the truth",
          "[cosmetic]") {
    const Frame frame(4);
    const auto directory = starbench::test::fresh_directory("cosmetic_repair");
    // The column is listed, the rest found.
    starbench::test::write_file(directory / "defects.txt", "# the column\ncolumn 141 60 119\n");
    CosmeticCorrectionOptions options;
    options.defect_list = directory / "defects.txt";
    const auto sources = starbench::cosmetic_defects(options, Frame::width, Frame::height, 1);
    CHECK(sources.listed == 60);
    Image corrected = frame.defective;
    static_cast<void>(starbench::cosmetic_correct_image(corrected, &sources.map, options));
    const Outcome outcome = judge(frame, corrected);
    CHECK(outcome.column_found == frame.column.size());
    // Replaced by the median of eight neighbours of the same colour: about the noise of a
    // sample from the truth, where the colours differ by ten noise units.
    CHECK(outcome.repair_rms < 3.0 * Frame::noise);

    // The same frame without BAYERPAT, with neighbours of the same colour chosen, gives the same
    // result; with adjacent neighbours (the default for data without a pattern) the colours mix.
    Image unnamed = frame.defective;
    std::erase_if(unnamed.metadata().keywords, [](const starbench::HeaderKeyword& keyword) {
        return keyword.name == "BAYERPAT";
    });
    CosmeticCorrectionOptions chosen = options;
    chosen.neighbours = starbench::DefectNeighbours::cfa;
    Image by_choice = unnamed;
    static_cast<void>(starbench::cosmetic_correct_image(by_choice, &sources.map, chosen));
    CHECK(bytes_of(by_choice) == bytes_of(corrected));
    Image adjacent = unnamed;
    const auto mixed = starbench::cosmetic_correct_image(adjacent, &sources.map, options);
    CHECK(mixed.neighbours == starbench::DefectNeighbours::adjacent);
    CHECK(judge(frame, adjacent).repair_rms > 2.0 * outcome.repair_rms);
}

TEST_CASE("Cosmetic correction of a monochrome frame leaves the test across colours out",
          "[cosmetic]") {
    const Frame frame(5);
    Image mono = frame.defective;
    std::erase_if(mono.metadata().keywords, [](const starbench::HeaderKeyword& keyword) {
        return keyword.name == "BAYERPAT";
    });
    CosmeticCorrectionOptions options;
    Image with = mono;
    const auto result = starbench::cosmetic_correct_image(with, nullptr, options);
    CHECK(result.neighbours == starbench::DefectNeighbours::adjacent);
    options.detection.cfa_star_test = false;
    Image without = mono;
    static_cast<void>(starbench::cosmetic_correct_image(without, nullptr, options));
    CHECK(bytes_of(with) == bytes_of(without));
}

TEST_CASE("Cosmetic correction marks the replaced samples and records the counts", "[cosmetic]") {
    const Frame frame(6);
    Image corrected = frame.defective;
    Image replaced;
    const auto result = starbench::cosmetic_correct_image(corrected, nullptr, {}, &replaced);
    REQUIRE(replaced.width() == Frame::width);
    REQUIRE(replaced.channels() == 1);
    std::size_t hot = 0;
    std::size_t cold = 0;
    for (std::size_t y = 0; y < Frame::height; ++y) {
        for (std::size_t x = 0; x < Frame::width; ++x) {
            const float mark = replaced.at(x, y);
            const bool changed = corrected.at(x, y) != frame.defective.at(x, y);
            CHECK((mark != 0.0F) == changed);
            hot += mark == starbench::defect_map_hot ? 1U : 0U;
            cold += mark == starbench::defect_map_cold ? 1U : 0U;
            if (mark == starbench::defect_map_cold) {
                CHECK(frame.cold.contains({x, y}));
            }
        }
    }
    CHECK(hot == result.defects.hot);
    CHECK(cold == result.defects.cold);
    CHECK(cold == frame.cold.size());
    bool history = false;
    for (const auto& keyword : corrected.metadata().keywords) {
        history =
            history ||
            (keyword.name == "HISTORY" &&
             keyword.comment.find("Starbench cosmetic correction: " + std::to_string(hot + cold) +
                                  " samples replaced") != std::string::npos);
    }
    CHECK(history);
}

TEST_CASE("The keywords of the defects are those of the last correction", "[cosmetic]") {
    const auto count = [](const Image& image, const std::string& name) {
        std::vector<std::int64_t> values;
        for (const auto& keyword : image.metadata().keywords) {
            if (keyword.name == name) {
                values.push_back(std::get<std::int64_t>(keyword.value));
            }
        }
        return values;
    };
    using Counts = std::vector<std::int64_t>;
    Image image = Frame(6).defective;
    for (const char* name : {"DEFHOT", "DEFCOLD", "DEFNAN"}) {
        image.metadata().keywords.push_back({name, std::int64_t{9999}, ""});
    }
    // The line pattern alone replaces no defect.
    Image lines = image;
    CosmeticCorrectionOptions options;
    options.detect = false;
    options.line_pattern.emplace();
    starbench::cosmetic_correct_image(lines, nullptr, options);
    CHECK(count(lines, "DEFHOT") == Counts{9999});

    const auto result = starbench::cosmetic_correct_image(image, nullptr, {});
    CHECK(result.defects.hot > 0);
    CHECK(count(image, "DEFHOT") == Counts{static_cast<std::int64_t>(result.defects.hot)});
    CHECK(count(image, "DEFCOLD") == Counts{static_cast<std::int64_t>(result.defects.cold)});
    CHECK(count(image, "DEFNAN") == Counts{0});
}

TEST_CASE("A cold pixel above the dark hot level counts only as hot", "[cosmetic]") {
    const Frame frame(7);
    Image dark = dark_of(frame);
    dark.at(10, 10) = 0.002F;
    CosmeticCorrectionOptions options;
    options.master_dark = "dark.fits";
    options.dark.cold_sigma = 6.0;
    const auto measure = [&] {
        return starbench::cosmetic_defects(options, Frame::width, Frame::height, 3, {}, &dark);
    };
    const auto before = measure();
    REQUIRE(before.map.at(10, 10) == starbench::defect_map_cold);
    options.dark_hot_level = 0.001;
    const auto after = measure();
    CHECK(after.dark_hot == dark.plane_size());
    CHECK(after.dark_cold == 0);
    CHECK(after.map.at(10, 10) == starbench::defect_map_hot);
}

TEST_CASE("The defects of a master dark, a defect map and a defect list make one map",
          "[cosmetic]") {
    const Frame frame(7);
    const auto directory = starbench::test::fresh_directory("cosmetic_sources");
    const Image dark = dark_of(frame);
    const auto dark_path = starbench::test::save_frame(dark, directory / "dark.fits");
    CosmeticCorrectionOptions options;
    options.detect = false;
    options.master_dark = dark_path;
    const auto from_dark = starbench::cosmetic_defects(options, Frame::width, Frame::height, 1);
    // The planted hot pixels, and the column in its whole height: one column of the frame,
    // which holds two places of the pattern.
    CHECK(from_dark.dark_hot == frame.hot.size() + Frame::height);
    CHECK(from_dark.dark_columns == 2);
    std::size_t marked = 0;
    for (const Pixel& pixel : frame.hot) {
        marked +=
            from_dark.map.at(pixel.first, pixel.second) == starbench::defect_map_hot ? 1U : 0U;
    }
    CHECK(marked == frame.hot.size());

    // By level: every sample of the dark above 0.03 is hot as well.
    options.dark.hot_sigma = 0.0;
    options.dark.column_sigma = 0.0;
    options.dark_hot_level = 0.03;
    const auto by_level = starbench::cosmetic_defects(options, Frame::width, Frame::height, 1);
    CHECK(by_level.dark_hot == frame.hot.size());
    CHECK(by_level.dark_columns == 0);
    // By share: the worst 0.1 % of the pixels.
    options.dark_hot_level.reset();
    options.dark.hot_share = 0.001;
    const auto by_share = starbench::cosmetic_defects(options, Frame::width, Frame::height, 1);
    CHECK(by_share.dark_hot == 19); // 0.1 % of 19200
    for (std::size_t y = 0; y < Frame::height; ++y) {
        for (std::size_t x = 0; x < Frame::width; ++x) {
            if (by_share.map.at(x, y) != 0.0F) {
                CHECK(frame.hot.contains({x, y}));
            }
        }
    }

    // A defect map file and a list on top: the list wins and is always replaced.
    Image map(Frame::width, Frame::height, 1);
    map.at(3, 3) = 1.0F;
    map.at(4, 3) = 0.5F;
    const auto map_path = starbench::test::save_frame(map, directory / "map.fits");
    starbench::test::write_file(directory / "list.txt",
                                "pixel 3 3\nrow 2 10 19 # a short row\nCOLUMN 150\n");
    CosmeticCorrectionOptions all;
    all.detect = false;
    all.defect_map = map_path;
    all.defect_list = directory / "list.txt";
    const auto combined = starbench::cosmetic_defects(all, Frame::width, Frame::height, 1);
    CHECK(combined.from_map == 2);
    CHECK(combined.listed == 1 + 10 + Frame::height);
    CHECK(combined.map.at(3, 3) == starbench::defect_map_cold);
    CHECK(combined.map.at(4, 3) == starbench::defect_map_cold);
    CHECK(combined.map.at(10, 2) == starbench::defect_map_cold);
    CHECK(combined.map.at(20, 2) == 0.0F);
    CHECK(combined.map.at(150, 77) == starbench::defect_map_cold);
    // For colour frames of three channels, every channel.
    const auto colour = starbench::cosmetic_defects(all, Frame::width, Frame::height, 3);
    CHECK(colour.map.channels() == 3);
    CHECK(colour.map.at(150, 77, 2) == starbench::defect_map_cold);

    // A listed pixel in the core of a star is replaced; a hot pixel of the dark there is kept.
    const Star& star = frame.stars.front();
    const auto sx = static_cast<std::size_t>(std::lround(star.x));
    const auto sy = static_cast<std::size_t>(std::lround(star.y));
    starbench::test::write_file(directory / "star.txt",
                                "pixel " + std::to_string(sx) + " " + std::to_string(sy) + "\n");
    CosmeticCorrectionOptions listed;
    listed.detect = false;
    listed.defect_list = directory / "star.txt";
    const auto in_star = starbench::cosmetic_defects(listed, Frame::width, Frame::height, 1);
    Image image = frame.truth;
    const auto result = starbench::cosmetic_correct_image(image, &in_star.map, listed);
    CHECK(result.defects.replaced == 1);
    CHECK(image.at(sx, sy) != frame.truth.at(sx, sy));
    Image dark_map(Frame::width, Frame::height, 1);
    dark_map.at(sx, sy) = starbench::defect_map_hot;
    Image kept = frame.truth;
    const auto kept_result = starbench::cosmetic_correct_image(kept, &dark_map, listed);
    CHECK(kept_result.defects.kept_in_stars == 1);
    CHECK(kept.at(sx, sy) == frame.truth.at(sx, sy));
}

TEST_CASE("A defect list is read line by line, with clear messages", "[cosmetic]") {
    const auto entries = starbench::parse_defect_list(
        "# defects of the camera\n\npixel 12 7\n  Column 5   # whole\nrow 9 0 99\r\ncolumn 3 4 8");
    REQUIRE(entries.size() == 4);
    CHECK(entries[0] == DefectListEntry{DefectListEntry::Kind::pixel, 12, 7, std::nullopt});
    CHECK(entries[1] == DefectListEntry{DefectListEntry::Kind::column, 5, 0, std::nullopt});
    CHECK(entries[2] == DefectListEntry{DefectListEntry::Kind::row, 9, 0,
                                        std::pair<std::size_t, std::size_t>{0, 99}});
    CHECK(entries[3] == DefectListEntry{DefectListEntry::Kind::column, 3, 0,
                                        std::pair<std::size_t, std::size_t>{4, 8}});
    CHECK(starbench::parse_defect_list(starbench::defect_list_text(entries)) == entries);
    CHECK(starbench::parse_defect_list("").empty());

    CHECK_THROWS_WITH(starbench::parse_defect_list("pixel 1 2\nspot 3 4\n"),
                      ContainsSubstring("line 2: \"spot\" is not pixel, column or row"));
    CHECK_THROWS_WITH(starbench::parse_defect_list("pixel 1\n"),
                      ContainsSubstring("line 1: a pixel needs its column and row"));
    CHECK_THROWS_WITH(starbench::parse_defect_list("\n\ncolumn -3\n"),
                      ContainsSubstring("line 3: \"-3\" is not a whole number"));
    CHECK_THROWS_WITH(starbench::parse_defect_list("row 4 9 2\n"),
                      ContainsSubstring("line 1: the first column lies after the last"));
    CHECK_THROWS_AS(starbench::parse_defect_list("column 1 2\n"), ParameterError);
}

TEST_CASE("Cosmetic correction refuses sources that do not fit, with a message", "[cosmetic]") {
    const auto directory = starbench::test::fresh_directory("cosmetic_refusals");
    CosmeticCorrectionOptions options;
    options.detect = false;
    options.master_dark = directory / "missing.fits";
    CHECK_THROWS_WITH(starbench::cosmetic_defects(options, 10, 10, 1),
                      ContainsSubstring("cannot read the master dark"));
    options.master_dark = starbench::test::save_frame(Image(8, 10, 1), directory / "dark.fits");
    CHECK_THROWS_WITH(starbench::cosmetic_defects(options, 10, 10, 1),
                      ContainsSubstring("is 8 x 10 pixels with 1 channels, but the frames are 10 "
                                        "x 10"));
    options.master_dark.reset();
    starbench::test::write_file(directory / "list.txt", "pixel 3 3\ncolumn 10\n");
    options.defect_list = directory / "list.txt";
    CHECK_THROWS_WITH(starbench::cosmetic_defects(options, 10, 10, 1),
                      ContainsSubstring("names column 10, outside the frames of 10 x 10"));
    starbench::test::write_file(directory / "list.txt", "row 3 2 12\n");
    CHECK_THROWS_WITH(starbench::cosmetic_defects(options, 10, 10, 1),
                      ContainsSubstring("names row 3 2 12, reaching beyond"));
    options.defect_list = directory / "none.txt";
    CHECK_THROWS_WITH(starbench::cosmetic_defects(options, 10, 10, 1),
                      ContainsSubstring("cannot read the defect list"));
    options.defect_list.reset();
    options.dark_hot_level = -1.0;
    CHECK_THROWS_AS(starbench::cosmetic_defects(options, 10, 10, 1), ParameterError);
    CosmeticCorrectionOptions sharp;
    sharp.detection.star_fwhm = 0.2;
    Image image(10, 10, 1);
    CHECK_THROWS_AS(starbench::cosmetic_correct_image(image, nullptr, sharp), ParameterError);
}

TEST_CASE("A cosmetic batch writes corrected frames, the same for any threads and budget",
          "[cosmetic]") {
    const auto directory = starbench::test::fresh_directory("cosmetic_batch");
    std::vector<std::filesystem::path> frames;
    for (unsigned k = 0; k < 4; ++k) {
        frames.push_back(starbench::test::save_frame(
            Frame(10 + k).defective, directory / ("light_" + std::to_string(k) + ".fits")));
    }
    const auto dark_path = starbench::test::save_frame(dark_of(Frame(10)), directory / "dark.fits");
    CosmeticCorrectionOptions options;
    options.master_dark = dark_path;
    std::vector<Image> reference;
    for (const auto& [budget, count] :
         std::vector<std::pair<std::size_t, unsigned>>{{std::size_t{1} << 30U, 1U},
                                                       {1, 0},
                                                       {std::size_t{1} << 30U, 3},
                                                       {Frame::width * Frame::height * 4 * 5, 0}}) {
        auto output =
            output_in(directory / ("out_" + std::to_string(budget) + "_" + std::to_string(count)));
        output.memory_budget = budget;
        const auto report =
            starbench::cosmetic_correct_frames(frames, options, output, threads(count));
        REQUIRE(report.corrected == frames.size());
        CHECK(report.sources.dark_hot > 0);
        CHECK(report.sources.map.empty());
        for (std::size_t i = 0; i < frames.size(); ++i) {
            CHECK(report.frames[i].output.filename() == "light_" + std::to_string(i) + "_cc.fits");
            CHECK(report.frames[i].correction.defects.replaced > 0);
            const Image result = starbench::load_image(report.frames[i].output);
            if (reference.size() < frames.size()) {
                reference.push_back(result);
            } else {
                CHECK(starbench::test::identical(result, reference[i]));
            }
        }
    }
    // An existing result is not replaced unless allowed; a frame of another size fails alone.
    const auto odd = starbench::test::save_frame(Image(30, 20, 1), directory / "odd.fits");
    std::vector<std::filesystem::path> with_odd = frames;
    with_odd.push_back(odd);
    auto output = output_in(directory / "out_1_0");
    const auto again = starbench::cosmetic_correct_frames(with_odd, options, output);
    CHECK(again.failed == with_odd.size());
    CHECK_THAT(again.frames[0].error, ContainsSubstring("exists already"));
    CHECK_THAT(again.frames.back().error,
               ContainsSubstring("odd.fits is 30 x 20 pixels, but the defect sources are 160 x "
                                 "120"));
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        return;
    }
    output.overwrite = true;
    output.format = starbench::FileFormat::xisf;
    const auto xisf = starbench::cosmetic_correct_frames(frames, options, output);
    CHECK(xisf.corrected == frames.size());
    CHECK(xisf.frames[0].output.filename() == "light_0_cc.xisf");
}

TEST_CASE("A cosmetic batch refuses before it reads a frame", "[cosmetic]") {
    const auto directory = starbench::test::fresh_directory("cosmetic_batch_refusals");
    const auto frame = starbench::test::save_frame(Frame(1).defective, directory / "a.fits");
    const std::vector<std::filesystem::path> frames{frame};
    CosmeticCorrectionOptions options;
    CHECK_THROWS_WITH(starbench::cosmetic_correct_frames({}, options, output_in(directory / "o")),
                      ContainsSubstring("empty"));
    auto output = output_in(directory);
    output.suffix = "a/b";
    CHECK_THROWS_WITH(starbench::cosmetic_correct_frames(frames, options, output),
                      ContainsSubstring("suffix"));
    output.suffix = "";
    CHECK_THROWS_WITH(starbench::cosmetic_correct_frames(frames, options, output),
                      ContainsSubstring("suffix"));
    // The result would replace the input: an empty suffix is refused, so a second frame whose
    // result has the name of the first.
    output.suffix = "_cc";
    const auto twin = starbench::test::save_frame(Frame(1).defective, directory / "a_cc.fits");
    const std::vector<std::filesystem::path> clash{twin, frame};
    CHECK_THROWS_WITH(starbench::cosmetic_correct_frames(clash, options, output),
                      ContainsSubstring("would be written over the input"));
    CosmeticCorrectionOptions nothing;
    nothing.detect = false;
    CHECK_THROWS_WITH(
        starbench::cosmetic_correct_frames(frames, nothing, output_in(directory / "o")),
        ContainsSubstring("nothing to correct"));
    CHECK(!std::filesystem::exists(directory / "o"));
}

TEST_CASE("A cancelled cosmetic batch leaves no partial results", "[cosmetic]") {
    const auto directory = starbench::test::fresh_directory("cosmetic_cancel");
    std::vector<std::filesystem::path> frames;
    for (unsigned k = 0; k < 8; ++k) {
        frames.push_back(starbench::test::save_frame(
            Frame(20 + k).defective, directory / ("light_" + std::to_string(k) + ".fits")));
    }
    const auto output = output_in(directory / "out");
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::cosmetic_correct_frames(frames, {}, output, context),
                    starbench::ProcessCancelled);
    CHECK((!std::filesystem::exists(output.directory) ||
           starbench::test::directory_entries(output.directory).empty()));
    cancel = false;
    context.thread_limit = 1;
    // The first 40 % of the progress read the frames for the defects that recur in them; the
    // correction writes its results after it.
    context.progress = [&](double fraction) {
        if (fraction > 0.6) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(starbench::cosmetic_correct_frames(frames, {}, output, context),
                    starbench::ProcessCancelled);
    const auto written = starbench::test::directory_entries(output.directory);
    CHECK(!written.empty());
    CHECK(written.size() < frames.size());
    for (const std::string& name : written) {
        CAPTURE(name);
        CHECK(name.ends_with("_cc.fits"));
        CHECK(starbench::load_image(output.directory / name).width() == Frame::width);
    }
}

TEST_CASE("Cosmetic correction gives the same image for any number of threads", "[cosmetic]") {
    const Frame frame(8);
    Image one = frame.defective;
    static_cast<void>(starbench::cosmetic_correct_image(one, nullptr, {}, nullptr, threads(1)));
    for (const unsigned count : {2U, 5U, 0U}) {
        Image many = frame.defective;
        static_cast<void>(
            starbench::cosmetic_correct_image(many, nullptr, {}, nullptr, threads(count)));
        CHECK(starbench::test::identical(many, one));
    }
}

TEST_CASE("Cosmetic correction protects a late destination", "[cosmetic]") {
    const auto root = starbench::test::fresh_directory("cosmetic_late");
    const auto input = starbench::test::save_frame(Frame(10).defective, root / "input.fits");
    CosmeticCorrectionOptions options;
    options.master_dark = starbench::test::save_frame(dark_of(Frame(10)), root / "dark.fits");
    auto output = output_in(root / "out");
    output.before_publish = [](const auto&, const auto& file) {
        starbench::test::write_file(file, "other");
    };
    CHECK(starbench::cosmetic_correct_frames(std::span(&input, 1), options, output).failed == 1);
    REQUIRE(starbench::test::read_file(output.directory / "input_cc.fits") == "other");
}
