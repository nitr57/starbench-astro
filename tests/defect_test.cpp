// SPDX-License-Identifier: GPL-3.0-or-later

// Defective pixels (starbench/defects.h) and their correction during calibration, on synthetic
// frames: a defect map from a master dark with planted hot and cold pixels, clusters and
// columns, amplifier glow and row and column patterns; detection in frames with noise, with
// stars of small width that must keep every sample, with colour filter array data, NaN
// neighbours, edges and corners; saving and loading a map; the counts, keywords and warnings of
// the calibration; and the same bits for any number of threads and memory budget.

#include "frame_test_support.h"
#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/defects.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CalibrationMasters;
using starbench::CalibrationOptions;
using starbench::DefectCorrectionOptions;
using starbench::DefectDetectionOptions;
using starbench::DefectMapOptions;
using starbench::DefectNeighbours;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterError;
using starbench::ProcessError;

namespace {

using Pixel = std::pair<std::size_t, std::size_t>; // x, y
using Pixels = std::set<Pixel>;

// Gaussian noise of standard deviation 1 for n samples, the same on every system.
std::vector<float> unit_noise(std::size_t n, unsigned seed) {
    return starbench::test::with_noise(std::vector<double>(n, 0.0), 1.0, seed);
}

// The pixels of channel 0 whose samples differ between two images (NaN equal to NaN).
Pixels changed_pixels(const Image& a, const Image& b) {
    Pixels pixels;
    for (std::size_t y = 0; y < a.height(); ++y) {
        for (std::size_t x = 0; x < a.width(); ++x) {
            const float u = a.at(x, y);
            const float v = b.at(x, y);
            if (u != v && !(std::isnan(u) && std::isnan(v))) {
                pixels.insert({x, y});
            }
        }
    }
    return pixels;
}

// The pixels a map marks with a kind (1 hot, 0.5 cold) in channel 0.
Pixels marked(const Image& map, float kind) {
    Pixels pixels;
    for (std::size_t y = 0; y < map.height(); ++y) {
        for (std::size_t x = 0; x < map.width(); ++x) {
            if (map.at(x, y) == kind) {
                pixels.insert({x, y});
            }
        }
    }
    return pixels;
}

// The median of the finite samples at the given offsets around (x, y) that are inside the image
// and not in excluded, as correct_defects computes it; NaN if there is none.
float neighbour_median(const Image& image, std::size_t x, std::size_t y, std::ptrdiff_t step,
                       const Pixels& excluded = {}) {
    std::vector<float> values;
    for (std::ptrdiff_t dy = -1; dy <= 1; ++dy) {
        for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
            const auto nx = static_cast<std::ptrdiff_t>(x) + dx * step;
            const auto ny = static_cast<std::ptrdiff_t>(y) + dy * step;
            if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 ||
                nx >= static_cast<std::ptrdiff_t>(image.width()) ||
                ny >= static_cast<std::ptrdiff_t>(image.height())) {
                continue;
            }
            const Pixel pixel{static_cast<std::size_t>(nx), static_cast<std::size_t>(ny)};
            const float value = image.at(pixel.first, pixel.second);
            if (std::isfinite(value) && !excluded.contains(pixel)) {
                values.push_back(value);
            }
        }
    }
    if (values.empty()) {
        return std::numeric_limits<float>::quiet_NaN();
    }
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2]
                      : static_cast<float>((static_cast<double>(values[n / 2 - 1]) +
                                            static_cast<double>(values[n / 2])) /
                                           2.0);
}

// A master dark of width x height: a level of 0.02, amplifier glow rising to 0.002 in the top
// left corner, rows that alternate by 5 noise units, a column pattern of up to 0.3 noise units,
// and noise of sigma (a master dark's noise is small).
constexpr double dark_sigma = 1e-4;
Image synthetic_dark(std::size_t width, std::size_t height, unsigned seed) {
    Image dark(width, height, 1);
    const std::vector<float> noise = unit_noise(width * height, seed);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double distance = std::hypot(static_cast<double>(x), static_cast<double>(y));
            const double glow = 0.002 * std::exp(-distance / 12.0);
            const double row = (y % 2 == 1 ? 5.0 : 0.0) * dark_sigma;
            const double column = 0.3 * dark_sigma * std::sin(static_cast<double>(x * 7));
            dark.at(x, y) =
                static_cast<float>(0.02 + glow + row + column + dark_sigma * noise[y * width + x]);
        }
    }
    starbench::test::set_keyword(dark, "EXPTIME", 120.0);
    return dark;
}

// Adds a star: a Gaussian of the FWHM integrated over the pixels, with the total flux given.
void add_star(std::vector<double>& plane, std::size_t width, std::size_t height, double cx,
              double cy, double fwhm, double flux) {
    const double scale = fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0))) * std::sqrt(2.0);
    const auto share = [&](double i, double centre) {
        return 0.5 * (std::erf((i + 0.5 - centre) / scale) - std::erf((i - 0.5 - centre) / scale));
    };
    const auto x0 = static_cast<std::size_t>(std::max(0.0, std::floor(cx) - 8));
    const auto y0 = static_cast<std::size_t>(std::max(0.0, std::floor(cy) - 8));
    for (std::size_t y = y0; y < std::min(height, y0 + 18); ++y) {
        for (std::size_t x = x0; x < std::min(width, x0 + 18); ++x) {
            plane[y * width + x] +=
                flux * share(static_cast<double>(x), cx) * share(static_cast<double>(y), cy);
        }
    }
}

// A frame of sky (0.05 with a gentle slope) and noise of sigma, plus shot noise of the signal
// above the sky (variance 1e-4 times the signal), from plane (the signal above the sky).
constexpr double sky_sigma = 5e-4;
Image noisy_frame(const std::vector<double>& signal, std::size_t width, std::size_t height,
                  unsigned seed) {
    Image image(width, height, 1);
    const std::vector<float> noise = unit_noise(width * height, seed);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t i = y * width + x;
            const double sky = 0.05 + 0.02 * static_cast<double>(x) / static_cast<double>(width);
            const double sigma = std::sqrt(sky_sigma * sky_sigma + 1e-4 * signal[i]);
            image.at(x, y) = static_cast<float>(sky + signal[i] + sigma * noise[i]);
        }
    }
    return image;
}

// The options of correct_defects: only the map's pixels, or detection as well.
DefectCorrectionOptions map_only(DefectNeighbours neighbours,
                                 const DefectDetectionOptions& stars = {}) {
    return {false, stars, neighbours};
}
DefectCorrectionOptions detecting(const DefectDetectionOptions& detection,
                                  DefectNeighbours neighbours) {
    return {true, detection, neighbours};
}

ExecutionContext threads(unsigned count) {
    ExecutionContext context;
    context.thread_limit = count;
    return context;
}

std::size_t history_count(const Image& image, const std::string& text) {
    return static_cast<std::size_t>(std::count_if(
        image.metadata().keywords.begin(), image.metadata().keywords.end(),
        [&](const starbench::HeaderKeyword& keyword) {
            return keyword.name == "HISTORY" && keyword.comment.find(text) != std::string::npos;
        }));
}

std::optional<std::int64_t> integer_keyword(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            if (const auto* value = std::get_if<std::int64_t>(&keyword.value)) {
                return *value;
            }
        }
    }
    return std::nullopt;
}

} // namespace

template <> struct Catch::StringMaker<Pixel> {
    static std::string convert(const Pixel& pixel) {
        return "(" + std::to_string(pixel.first) + ", " + std::to_string(pixel.second) + ")";
    }
};

// --- The defect map ---------------------------------------------------------------------------

TEST_CASE("A defect map marks the planted defects of a dark and nothing else", "[defects]") {
    constexpr std::size_t width = 96;
    constexpr std::size_t height = 80;
    Image dark = synthetic_dark(width, height, 11);
    const auto plant = [&](std::size_t x, std::size_t y, double sigmas) {
        dark.at(x, y) += static_cast<float>(sigmas * dark_sigma);
    };
    // Hot pixels of several strengths, one of them in the glow, clusters of two and three.
    const Pixels hot{{40, 20}, {60, 30}, {70, 50}, {5, 4},  {30, 60}, {31, 60},
                     {80, 10}, {81, 10}, {80, 11}, {0, 79}, {95, 0}};
    plant(40, 20, 30.0);
    plant(60, 30, 100.0);
    plant(70, 50, 1000.0);
    plant(5, 4, 200.0); // where the glow is steep
    for (const Pixel& p :
         {Pixel{30, 60}, Pixel{31, 60}, Pixel{80, 10}, Pixel{81, 10}, Pixel{80, 11}}) {
        plant(p.first, p.second, 60.0);
    }
    plant(0, 79, 100.0); // corners
    plant(95, 0, 100.0);
    // Cold pixels: one far below its neighbours and a dead one.
    const Pixels cold{{20, 40}, {50, 70}};
    plant(20, 40, -40.0);
    dark.at(50, 70) = 0.0F;
    // A weak hot pixel, below the default limit of 20.
    plant(10, 70, 10.0);

    const auto map = starbench::make_defect_map(dark, {}, "dark.fits");
    CHECK(map.report.neighbours == DefectNeighbours::adjacent);
    CHECK(marked(map.image, starbench::defect_map_hot) == hot);
    CHECK(marked(map.image, starbench::defect_map_cold) == cold);
    REQUIRE(map.report.hot.size() == 1);
    CHECK(map.report.hot[0] == hot.size());
    CHECK(map.report.cold[0] == cold.size());
    CHECK(map.report.hot_columns[0] == 0);
    CHECK(map.report.pixels == width * height);
    // The noise of a difference from the median of eight neighbours is about 1.09 times that of
    // a pixel; the rows that alternate do not count.
    CHECK(map.report.noise[0] > 1.0 * dark_sigma);
    CHECK(map.report.noise[0] < 1.25 * dark_sigma);
    CHECK(map.report.warnings.empty());
    CHECK(integer_keyword(map.image, "DEFHOT") == static_cast<std::int64_t>(hot.size()));
    CHECK(integer_keyword(map.image, "DEFCOLD") == static_cast<std::int64_t>(cold.size()));
    CHECK(history_count(map.image, "Starbench defect map:") == 1);
    CHECK(history_count(map.image, "of master dark dark.fits") == 1);
    CHECK(history_count(map.image, "11 hot and 2 cold pixels") == 1);

    SECTION("a lower limit marks the weak pixel as well") {
        DefectMapOptions options;
        options.hot_sigma = 5.0;
        const auto lower = starbench::make_defect_map(dark, options);
        Pixels expected = hot;
        expected.insert({10, 70});
        CHECK(marked(lower.image, starbench::defect_map_hot) == expected);
    }
    SECTION("the worst share alone") {
        DefectMapOptions options;
        options.hot_sigma = 0.0;
        options.cold_sigma = 0.0;
        options.hot_share = 2.5 / static_cast<double>(width * height); // two pixels
        options.cold_share = 1.0 / static_cast<double>(width * height);
        const auto worst = starbench::make_defect_map(dark, options);
        CHECK(marked(worst.image, starbench::defect_map_hot) == Pixels{{70, 50}, {5, 4}});
        CHECK(marked(worst.image, starbench::defect_map_cold) == Pixels{{50, 70}});
    }
    SECTION("the same with any number of threads") {
        for (const unsigned count : {1U, 3U, 0U}) {
            const auto again = starbench::make_defect_map(dark, {}, "dark.fits", threads(count));
            CHECK(starbench::test::identical(again.image, map.image));
        }
    }
}

TEST_CASE("A defect map finds defective columns, or counts them as pattern", "[defects]") {
    constexpr std::size_t width = 64;
    constexpr std::size_t height = 96;
    Image dark = synthetic_dark(width, height, 12);
    // Whole columns 3 noise units above and below the others: no single pixel of them stands
    // out by the pixel limit, but their medians lie far outside those of the other columns.
    for (std::size_t y = 0; y < height; ++y) {
        dark.at(25, y) += static_cast<float>(3.0 * dark_sigma);
        dark.at(44, y) -= static_cast<float>(3.0 * dark_sigma);
    }
    dark.at(10, 10) += static_cast<float>(100.0 * dark_sigma);

    const auto map = starbench::make_defect_map(dark);
    Pixels hot{{10, 10}};
    Pixels cold;
    for (std::size_t y = 0; y < height; ++y) {
        hot.insert({25, y});
        cold.insert({44, y});
    }
    CHECK(marked(map.image, starbench::defect_map_hot) == hot);
    CHECK(marked(map.image, starbench::defect_map_cold) == cold);
    CHECK(map.report.hot_columns[0] == 1);
    CHECK(map.report.cold_columns[0] == 1);

    DefectMapOptions no_columns;
    no_columns.column_sigma = 0.0;
    const auto without = starbench::make_defect_map(dark, no_columns);
    CHECK(marked(without.image, starbench::defect_map_hot) == Pixels{{10, 10}});
    CHECK(marked(without.image, starbench::defect_map_cold).empty());
}

TEST_CASE("A smooth column pattern makes no column defective", "[defects]") {
    // A column pattern of 2 noise units, sin(x / 7), as banding of CMOS sensors gives. Its slope
    // across the neighbours of an edge column, which lie on one side only, used to make the
    // columns at the edges look cold, and a warm column used to make its neighbours look cold.
    constexpr std::size_t width = 512;
    constexpr std::size_t height = 512;
    const std::vector<float> noise = unit_noise(width * height, 31);
    const auto dark_with = [&](const std::vector<std::pair<std::size_t, double>>& columns) {
        Image dark(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double pattern = 2.0 * std::sin(static_cast<double>(x) / 7.0);
                dark.at(x, y) = static_cast<float>(
                    0.02 + dark_sigma * (pattern + static_cast<double>(noise[y * width + x])));
            }
        }
        for (const auto& [x, sigmas] : columns) {
            for (std::size_t y = 0; y < height; ++y) {
                dark.at(x, y) += static_cast<float>(sigmas * dark_sigma);
            }
        }
        return dark;
    };
    const auto columns_of = [&](const Pixels& pixels) {
        std::set<std::size_t> columns;
        for (const auto& pixel : pixels) {
            columns.insert(pixel.first);
        }
        return columns;
    };

    SECTION("the pattern alone") {
        const auto map = starbench::make_defect_map(dark_with({}));
        CHECK(marked(map.image, starbench::defect_map_hot).empty());
        CHECK(marked(map.image, starbench::defect_map_cold).empty());
        CHECK(map.report.cold_columns[0] == 0);
    }
    SECTION("a warm column does not make its neighbours cold") {
        const auto map = starbench::make_defect_map(dark_with({{301, 10.0}}));
        CHECK(columns_of(marked(map.image, starbench::defect_map_hot)) ==
              std::set<std::size_t>{301});
        CHECK(marked(map.image, starbench::defect_map_hot).size() == height);
        CHECK(marked(map.image, starbench::defect_map_cold).empty());
    }
    SECTION("defective columns at the edges and side by side are still found") {
        const auto map = starbench::make_defect_map(dark_with(
            {{0, 1.0}, {1, -1.0}, {300, 1.0}, {301, -1.0}, {width - 2, 1.0}, {width - 1, 1.0}}));
        const Pixels hot = marked(map.image, starbench::defect_map_hot);
        const Pixels cold = marked(map.image, starbench::defect_map_cold);
        CHECK(columns_of(hot) == std::set<std::size_t>{0, 300, width - 2, width - 1});
        CHECK(columns_of(cold) == std::set<std::size_t>{1, 301});
        CHECK(hot.size() == 4 * height);
        CHECK(cold.size() == 2 * height);
        CHECK(map.report.hot_columns[0] == 4);
        CHECK(map.report.cold_columns[0] == 2);
    }
}

TEST_CASE("A defect map of raw CFA data compares pixels of the same colour", "[defects]") {
    constexpr std::size_t width = 64;
    constexpr std::size_t height = 48;
    Image dark = synthetic_dark(width, height, 13);
    // Each place of the 2 x 2 cell has its own offset, as with gains per colour; the pattern
    // differs from cell to cell in a way rows and columns do not take out.
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double offsets[4] = {0.0, 40.0, 25.0, -30.0};
            dark.at(x, y) += static_cast<float>(offsets[(y % 2) * 2 + x % 2] * dark_sigma);
        }
    }
    dark.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    dark.at(21, 14) += static_cast<float>(60.0 * dark_sigma);
    dark.at(22, 14) += static_cast<float>(60.0 * dark_sigma); // a cluster of two colours
    dark.at(40, 31) -= static_cast<float>(60.0 * dark_sigma);

    const auto map = starbench::make_defect_map(dark);
    CHECK(map.report.neighbours == DefectNeighbours::cfa);
    CHECK(marked(map.image, starbench::defect_map_hot) == Pixels{{21, 14}, {22, 14}});
    CHECK(marked(map.image, starbench::defect_map_cold) == Pixels{{40, 31}});
    CHECK(map.report.noise.size() == 1);
    const auto pattern = [](const starbench::HeaderKeyword& keyword) {
        return keyword.name == "BAYERPAT";
    };
    CHECK(std::any_of(map.image.metadata().keywords.begin(), map.image.metadata().keywords.end(),
                      pattern));
}

TEST_CASE("Automatic neighbours are of the same colour only where the header names a pattern",
          "[defects]") {
    const auto automatic = [](const starbench::HeaderValue& bayerpat) {
        Image image(8, 8, 1);
        image.metadata().keywords.push_back({"BAYERPAT", bayerpat, ""});
        return starbench::resolve_defect_neighbours(DefectNeighbours::automatic, image);
    };
    for (const char* pattern : {"RGGB", "BGGR", "GRBG", "GBRG", " rggb ", "GMCY", "RGBE"}) {
        CAPTURE(pattern);
        CHECK(automatic(std::string(pattern)) == DefectNeighbours::cfa);
    }
    // No pattern, as for a monochrome camera, and a cell of 6 x 6 filters, where the pixel two away
    // can have another colour.
    for (const char* pattern :
         {"", "NONE", "None", "MONO", "N/A", "GGRGGBGGBGGRBRGRBGGGBGGRGGRGGBRBGBRG"}) {
        CAPTURE(pattern);
        CHECK(automatic(std::string(pattern)) == DefectNeighbours::adjacent);
    }
    CHECK(automatic(std::int64_t{0}) == DefectNeighbours::adjacent);
    CHECK(automatic(std::monostate{}) == DefectNeighbours::adjacent);

    // A hot pixel of a monochrome frame gets the median of the pixels next to it.
    Image mono(16, 16, 1);
    for (std::size_t y = 0; y < 16; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            mono.at(x, y) = x % 2 == 0 ? 0.1F : 0.2F;
        }
    }
    mono.metadata().keywords.push_back({"BAYERPAT", std::string("NONE"), ""});
    Image map(16, 16, 1);
    map.at(8, 8) = starbench::defect_map_hot;
    mono.at(8, 8) = 0.9F;
    starbench::DefectCorrectionOptions options;
    options.detection.star_fwhm = 1.0;
    starbench::correct_defects(mono, &map, options);
    CHECK(mono.at(8, 8) == 0.2F);
}

TEST_CASE("make_defect_map checks its options", "[defects]") {
    const Image dark = synthetic_dark(16, 16, 14);
    DefectMapOptions options;
    options.hot_sigma = -1.0;
    CHECK_THROWS_AS(starbench::make_defect_map(dark, options), ParameterError);
    options = {};
    options.cold_share = 1.0;
    CHECK_THROWS_AS(starbench::make_defect_map(dark, options), ParameterError);
    options = {};
    options.column_sigma = std::numeric_limits<double>::quiet_NaN();
    CHECK_THROWS_AS(starbench::make_defect_map(dark, options), ParameterError);
    options = {};
    options.neighbours = DefectNeighbours::cfa;
    CHECK_THROWS_AS(starbench::make_defect_map(Image(16, 16, 3), options), ProcessError);
    CHECK_THROWS_AS(starbench::make_defect_map(Image()), ProcessError);
    CHECK(starbench::defect_neighbours_from_identifier("cfa") == DefectNeighbours::cfa);
    CHECK(starbench::defect_neighbours_identifier(DefectNeighbours::adjacent) == "adjacent");
    CHECK_FALSE(starbench::defect_neighbours_from_identifier("bayer"));
}

TEST_CASE("A defect map read back from a file corrects as the one in memory", "[defects]") {
    const auto directory = starbench::test::fresh_directory("defects_saved_map");
    Image dark = synthetic_dark(48, 40, 15);
    dark.at(12, 13) += 0.05F;
    dark.at(30, 20) = 0.0F;
    const auto map = starbench::make_defect_map(dark);
    std::vector<std::filesystem::path> paths{directory / "map.fits"};
    if (starbench::format_available(starbench::FileFormat::xisf)) {
        paths.push_back(directory / "map.xisf");
    }
    Image frame = noisy_frame(std::vector<double>(48 * 40, 0.0), 48, 40, 3);
    Image reference = frame;
    const auto counts =
        starbench::correct_defects(reference, &map.image, map_only(DefectNeighbours::automatic));
    CHECK(counts.hot == 1);
    CHECK(counts.cold == 1);
    CHECK(counts.from_map == 2);
    CHECK(counts.replaced == 2);
    for (const auto& path : paths) {
        starbench::save_image(map.image, path);
        const Image loaded = starbench::load_image(path);
        CHECK(marked(loaded, starbench::defect_map_hot) == Pixels{{12, 13}});
        CHECK(marked(loaded, starbench::defect_map_cold) == Pixels{{30, 20}});
        CHECK(integer_keyword(loaded, "DEFHOT") == 1);
        Image corrected = frame;
        static_cast<void>(
            starbench::correct_defects(corrected, &loaded, map_only(DefectNeighbours::automatic)));
        CHECK(starbench::test::identical(corrected, reference));
    }
}

// --- Detection in a frame and replacement -----------------------------------------------------

TEST_CASE("Detection finds hot and cold pixels and clusters, also at edges and corners",
          "[defects]") {
    constexpr std::size_t width = 120;
    constexpr std::size_t height = 100;
    const Image clean = noisy_frame(std::vector<double>(width * height, 0.0), width, height, 21);
    Image frame = clean;
    const auto plant = [&](std::size_t x, std::size_t y, double sigmas) {
        frame.at(x, y) += static_cast<float>(sigmas * sky_sigma);
    };
    Pixels hot{{30, 30}, {60, 20}, {90, 70}, {0, 0}, {119, 99}, {0, 50}, {70, 0}};
    plant(30, 30, 50.0);
    plant(60, 20, 200.0);
    plant(90, 70, 5000.0);
    plant(0, 0, 300.0);
    plant(119, 99, 300.0);
    plant(0, 50, 300.0);
    plant(70, 0, 300.0);
    // Clusters of two and three (a line and an L), which a star of one pixel's FWHM cannot make.
    for (const Pixel& p : {Pixel{20, 80}, Pixel{21, 80}, Pixel{50, 50}, Pixel{51, 50},
                           Pixel{52, 50}, Pixel{100, 30}, Pixel{100, 31}, Pixel{101, 31}}) {
        plant(p.first, p.second, 300.0);
        hot.insert(p);
    }
    const Pixels cold{{40, 60}, {80, 40}, {119, 10}};
    plant(40, 60, -12.0);
    frame.at(80, 40) = 0.0F; // dead
    frame.at(119, 10) = 0.0F;
    // Too weak for the third brightest neighbour to tell from a star of FWHM 1 ((0.4 + 2) / 0.069
    // is about 35 noise units), but its four direct neighbours lie at the sky, where a star of
    // FWHM 1 would put 0.157 of its light: the finer test finds it.
    plant(10, 15, 20.0);
    hot.insert({10, 15});
    // Weak enough to pass as a star of FWHM 1 for both tests (its direct neighbours would carry
    // 0.8 x 0.157 x 6 = 0.75 noise units of a star's light), not of FWHM 2 (2.6 units).
    plant(110, 85, 6.0);

    Image corrected = frame;
    const auto counts = starbench::correct_defects(
        corrected, nullptr, detecting(DefectDetectionOptions{}, DefectNeighbours::automatic));
    Pixels defects = hot;
    defects.insert(cold.begin(), cold.end());
    CHECK(changed_pixels(frame, corrected) == defects);
    CHECK(counts.hot == hot.size());
    CHECK(counts.cold == cold.size());
    CHECK(counts.found == defects.size());
    CHECK(counts.from_map == 0);
    CHECK(counts.replaced == defects.size());
    CHECK(counts.without_neighbours == 0);
    // Each replacement is the median of the neighbours that are not defects.
    for (const Pixel& p : defects) {
        CHECK(corrected.at(p.first, p.second) ==
              neighbour_median(frame, p.first, p.second, 1, defects));
    }

    SECTION("a larger star FWHM lets weaker defects be found") {
        DefectDetectionOptions options;
        options.star_fwhm = 2.0;
        Image again = frame;
        static_cast<void>(starbench::correct_defects(
            again, nullptr, detecting(options, DefectNeighbours::automatic)));
        CHECK(changed_pixels(frame, again).contains(Pixel{110, 85}));
    }
    SECTION("the same with any number of threads") {
        for (const unsigned count : {1U, 2U, 7U}) {
            Image again = frame;
            static_cast<void>(starbench::correct_defects(
                again, nullptr, detecting(DefectDetectionOptions{}, DefectNeighbours::automatic),
                threads(count)));
            CHECK(starbench::test::identical(again, corrected));
        }
    }
}

TEST_CASE("Detection keeps every sample of stars as sharp as it is told", "[defects]") {
    constexpr std::size_t width = 380;
    constexpr std::size_t height = 380;
    constexpr std::size_t spacing = 20;
    // For each FWHM: stars on a grid with their centres anywhere within a pixel and peaks from
    // about 10 to 1800 noise units, hot pixels of 5000 and 20000 units between them, and the
    // detection told the stars' FWHM.
    for (const double fwhm : {0.7, 1.0, 1.5, 2.5}) {
        CAPTURE(fwhm);
        std::vector<double> signal(width * height, 0.0);
        std::vector<std::pair<double, double>> centres;
        std::size_t k = 0;
        for (std::size_t gy = 1; gy * spacing < height; ++gy) {
            for (std::size_t gx = 1; gx * spacing < width; ++gx, ++k) {
                const double cx = static_cast<double>(gx * spacing) +
                                  std::fmod(0.618 * static_cast<double>(k), 1.0) - 0.5;
                const double cy = static_cast<double>(gy * spacing) +
                                  std::fmod(0.382 * static_cast<double>(k * 7), 1.0) - 0.5;
                // Peaks from 0.005 to 0.9: the flux of a Gaussian of this FWHM with that peak,
                // roughly (its peak pixel holds less than the whole).
                const double peak = 0.005 * std::pow(180.0, static_cast<double>(k % 17) / 16.0);
                const double flux = peak * 1.1331 * fwhm * fwhm * (fwhm < 1.5 ? 2.0 : 1.0);
                add_star(signal, width, height, cx, cy, fwhm, flux);
                centres.emplace_back(cx, cy);
            }
        }
        const Image clean = noisy_frame(signal, width, height, 31 + static_cast<unsigned>(k));
        Image frame = clean;
        Pixels planted;
        for (std::size_t gy = 1; gy * spacing < height; gy += 3) {
            for (std::size_t gx = 1; gx * spacing < width; gx += 2) {
                const Pixel p{gx * spacing + spacing / 2, gy * spacing + spacing / 2};
                frame.at(p.first, p.second) +=
                    static_cast<float>((gx % 4 == 1 ? 5000.0 : 20000.0) * sky_sigma);
                planted.insert(p);
            }
        }
        DefectDetectionOptions options;
        options.star_fwhm = fwhm;
        Image corrected = frame;
        const auto counts = starbench::correct_defects(
            corrected, nullptr, detecting(options, DefectNeighbours::adjacent));
        // Every hot pixel and nothing else: the stars lose no flux at all.
        CHECK(changed_pixels(frame, corrected) == planted);
        CHECK(counts.found == planted.size());
        double flux_change = 0.0;
        for (const auto& [cx, cy] : centres) {
            for (std::size_t y = static_cast<std::size_t>(cy) - 5;
                 y <= static_cast<std::size_t>(cy) + 5; ++y) {
                for (std::size_t x = static_cast<std::size_t>(cx) - 5;
                     x <= static_cast<std::size_t>(cx) + 5; ++x) {
                    flux_change += std::abs(static_cast<double>(corrected.at(x, y)) -
                                            static_cast<double>(frame.at(x, y)));
                }
            }
        }
        CHECK(flux_change == 0.0);

        // Told a larger FWHM than the stars have, the detection takes the cores of the bright
        // ones for defects: the limit is what keeps them.
        if (fwhm <= 1.0) {
            DefectDetectionOptions wrong;
            wrong.star_fwhm = 2.5;
            Image eaten = frame;
            const auto too_many = starbench::correct_defects(
                eaten, nullptr, detecting(wrong, DefectNeighbours::adjacent));
            CHECK(too_many.found > planted.size() + 20);
        }
    }
}

namespace {

// What detection with the default options (automatic star width, adjacent neighbours) did to a
// frame of stars of one FWHM and weak hot pixels between them.
struct WeakDetection {
    std::size_t planted = 0;
    std::size_t removed = 0;
    std::size_t stars = 0;
    std::size_t lost5 = 0;  // stars whose core lost more than 5 % of its peak
    std::size_t lost10 = 0; // more than 10 %
    double flux_taken = 0.0;
    std::size_t other = 0; // samples replaced that are neither planted nor near a star
    double star_fwhm = 0.0;
};

// A frame of 512 x 512 pixels: round Gaussian stars of the FWHM (each 0.9 to 1.1 times it) on a
// grid 16 pixels apart with their centres anywhere within a pixel, peaks from 3 to 1000 noise
// units of the sky (two of three below 40), and between them isolated hot pixels of 4 to 10
// noise units. The noise is that of a sky of 2.5 electrons, the shot noise of the stars' light
// included, as in a dark narrowband frame.
WeakDetection detect_weak(double fwhm, unsigned seed) {
    constexpr std::size_t size = 512;
    constexpr std::size_t spacing = 16;
    constexpr double sigma = 5e-4;
    constexpr double electron = sigma / 2.5;
    std::vector<double> signal(size * size, 0.0);
    struct Star {
        std::size_t x;
        std::size_t y;
        double peak;
        double flux;
    };
    std::vector<Star> stars;
    const auto share = [](double i, double centre, double scale) {
        return 0.5 * (std::erf((i + 0.5 - centre) / scale) - std::erf((i - 0.5 - centre) / scale));
    };
    std::size_t k = 0;
    for (std::size_t gy = 1; gy * spacing < size; ++gy) {
        for (std::size_t gx = 1; gx * spacing < size; ++gx, ++k) {
            const double kd = static_cast<double>(k);
            const double cx = static_cast<double>(gx * spacing) + std::fmod(0.618034 * kd, 1.0);
            const double cy = static_cast<double>(gy * spacing) + std::fmod(0.754878 * kd, 1.0);
            const double width = fwhm * (0.9 + 0.2 * std::fmod(0.569840 * kd, 1.0));
            const double u = std::fmod(0.414214 * kd, 1.0);
            const double peak =
                sigma * (k % 3 == 0 ? 40.0 * std::pow(25.0, u) : 3.0 * std::pow(40.0 / 3.0, u));
            const double scale = width / (2.0 * std::sqrt(2.0 * std::log(2.0))) * std::sqrt(2.0);
            const auto px = static_cast<std::size_t>(std::floor(cx + 0.5));
            const auto py = static_cast<std::size_t>(std::floor(cy + 0.5));
            const double top = share(static_cast<double>(px), cx, scale) *
                               share(static_cast<double>(py), cy, scale);
            const double flux = peak / top;
            for (std::size_t y = py - 7; y <= py + 7; ++y) {
                for (std::size_t x = px - 7; x <= px + 7; ++x) {
                    signal[y * size + x] += flux * share(static_cast<double>(x), cx, scale) *
                                            share(static_cast<double>(y), cy, scale);
                }
            }
            stars.push_back({px, py, peak, flux});
        }
    }
    Pixels planted;
    std::vector<double> strengths;
    k = 0;
    for (std::size_t gy = 1; gy * spacing + spacing / 2 < size - 4; ++gy) {
        for (std::size_t gx = 1; gx * spacing + spacing / 2 < size - 4; ++gx, ++k) {
            planted.insert({gx * spacing + spacing / 2, gy * spacing + spacing / 2});
            strengths.push_back(4.0 + 6.0 * std::fmod(0.381966 * static_cast<double>(k), 1.0));
        }
    }
    const std::vector<float> noise = unit_noise(size * size, seed);
    Image frame(size, size, 1);
    for (std::size_t i = 0; i < size * size; ++i) {
        frame.plane(0)[i] = static_cast<float>(
            0.05 + signal[i] + std::sqrt(sigma * sigma + electron * signal[i]) * noise[i]);
    }
    k = 0;
    for (const Pixel& p : planted) {
        frame.at(p.first, p.second) += static_cast<float>(strengths[k++] * sigma);
    }
    Image corrected = frame;
    const auto counts = starbench::correct_defects(
        corrected, nullptr, detecting(DefectDetectionOptions{}, DefectNeighbours::adjacent));
    WeakDetection result;
    result.star_fwhm = counts.star_width.fwhm;
    result.planted = planted.size();
    const Pixels changed = changed_pixels(frame, corrected);
    Pixels near_star;
    double taken = 0.0;
    double flux = 0.0;
    for (const Star& star : stars) {
        double lost = 0.0;
        for (std::size_t y = star.y - 5; y <= star.y + 5; ++y) {
            for (std::size_t x = star.x - 5; x <= star.x + 5; ++x) {
                near_star.insert({x, y});
                const double change =
                    static_cast<double>(frame.at(x, y)) - static_cast<double>(corrected.at(x, y));
                taken += std::max(change, 0.0);
                if (x + 1 >= star.x && x <= star.x + 1 && y + 1 >= star.y && y <= star.y + 1) {
                    lost = std::max(lost, change);
                }
            }
        }
        flux += star.flux;
        result.lost5 += lost > 0.05 * star.peak ? 1U : 0U;
        result.lost10 += lost > 0.10 * star.peak ? 1U : 0U;
    }
    result.stars = stars.size();
    result.flux_taken = taken / flux;
    for (const Pixel& p : changed) {
        if (planted.contains(p)) {
            ++result.removed;
        } else if (!near_star.contains(p)) {
            ++result.other;
        }
    }
    return result;
}

} // namespace

TEST_CASE("Detection finds weak isolated hot pixels and keeps the stars of every width",
          "[defects]") {
    // The test of the third brightest neighbour alone found almost none of these hot pixels
    // below FWHM 2 (docs/developer/recorded-figures.md, "Calibration and cosmetic correction", has
    // the measurements); the finer test of the four direct neighbours finds the share below at
    // least, and takes no star's light.
    struct Case {
        double fwhm;
        double least_share;
    };
    for (const Case c : {Case{1.2, 0.15}, Case{1.5, 0.30}, Case{2.0, 0.45}, Case{3.0, 0.55}}) {
        CAPTURE(c.fwhm);
        const WeakDetection result = detect_weak(c.fwhm, 61);
        CAPTURE(result.star_fwhm, result.removed, result.planted, result.lost5, result.lost10,
                result.flux_taken, result.other);
        CHECK(static_cast<double>(result.removed) >=
              c.least_share * static_cast<double>(result.planted));
        CHECK(result.lost10 == 0);
        CHECK(result.lost5 <= 1);
        CHECK(result.flux_taken < 1e-4);
        CHECK(result.other <= 2);
    }
}

TEST_CASE("The finer test leaves a star beside a dead or cold pixel alone", "[defects]") {
    // A dead or cold pixel next to the peak of a star would pull the mean of the peak's direct
    // neighbours down: the finer test is left out there, and the third brightest neighbour keeps
    // the star as before.
    constexpr std::size_t width = 160;
    constexpr std::size_t height = 160;
    std::vector<double> signal(width * height, 0.0);
    const std::vector<Pixel> peaks{{40, 40}, {80, 40}, {120, 40}, {40, 80}, {80, 80}, {120, 80}};
    const std::vector<double> heights{0.005, 0.01, 0.02, 0.05, 0.1, 0.3};
    for (std::size_t i = 0; i < peaks.size(); ++i) {
        // Centred on the pixel, FWHM 2: the peak pixel holds 0.29 of the flux.
        add_star(signal, width, height, static_cast<double>(peaks[i].first),
                 static_cast<double>(peaks[i].second), 2.0, heights[i] / 0.29);
    }
    const Image clean = noisy_frame(signal, width, height, 71);
    Image frame = clean;
    for (std::size_t i = 0; i < peaks.size(); ++i) {
        // Dead right of the peak, or 8 noise units low below it.
        if (i % 2 == 0) {
            frame.at(peaks[i].first + 1, peaks[i].second) = 0.0F;
        } else {
            frame.at(peaks[i].first, peaks[i].second + 1) -= static_cast<float>(8.0 * sky_sigma);
        }
    }
    DefectDetectionOptions options;
    options.star_fwhm = 2.0;
    Image corrected = frame;
    static_cast<void>(starbench::correct_defects(corrected, nullptr,
                                                 detecting(options, DefectNeighbours::adjacent)));
    for (const Pixel& p : peaks) {
        CAPTURE(p.first, p.second);
        CHECK(corrected.at(p.first, p.second) == frame.at(p.first, p.second));
    }
}

TEST_CASE("Detection and replacement in raw CFA data use the same colour", "[defects]") {
    constexpr std::size_t width = 80;
    constexpr std::size_t height = 64;
    // Levels of the four places of the cell (R, G, G, B), a star of FWHM 2.4 raw pixels whose
    // light each place sees in its own share, and noise.
    const double levels[4] = {0.05, 0.12, 0.12, 0.03};
    std::vector<double> signal(width * height, 0.0);
    add_star(signal, width, height, 50.3, 40.6, 2.4, 0.8);
    Image frame(width, height, 1);
    const std::vector<float> noise = unit_noise(width * height, 41);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t site = (y % 2) * 2 + x % 2;
            const std::size_t i = y * width + x;
            frame.at(x, y) = static_cast<float>(levels[site] + signal[i] * levels[site] * 5.0 +
                                                sky_sigma * noise[i]);
        }
    }
    frame.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    Image defective = frame;
    defective.at(20, 10) += 0.5F; // R
    defective.at(33, 20) += 0.5F; // G of the second kind
    defective.at(61, 7) = 0.0F;   // G, dead
    defective.at(0, 0) += 0.5F;   // corner
    defective.at(79, 63) += 0.5F; // B, corner
    const Pixels defects{{20, 10}, {33, 20}, {61, 7}, {0, 0}, {79, 63}};

    DefectDetectionOptions options;
    options.star_fwhm = 2.4; // 1.2 pixels of each colour
    Image corrected = defective;
    const auto counts = starbench::correct_defects(corrected, nullptr,
                                                   detecting(options, DefectNeighbours::automatic));
    CHECK(changed_pixels(defective, corrected) == defects);
    CHECK(counts.hot == 4);
    CHECK(counts.cold == 1);
    for (const Pixel& p : defects) {
        CHECK(corrected.at(p.first, p.second) == neighbour_median(defective, p.first, p.second, 2));
        // Close to the level of its colour, which the adjacent neighbours do not have.
        const double level = levels[(p.second % 2) * 2 + p.first % 2];
        CHECK(std::abs(corrected.at(p.first, p.second) - level) < 5.0 * sky_sigma);
    }

    // Raw data without BAYERPAT get the adjacent neighbours, unless told.
    Image unmarked = defective;
    unmarked.metadata().keywords.clear();
    CHECK(starbench::resolve_defect_neighbours(DefectNeighbours::automatic, unmarked) ==
          DefectNeighbours::adjacent);
    Image told = unmarked;
    static_cast<void>(
        starbench::correct_defects(told, nullptr, detecting(options, DefectNeighbours::cfa)));
    CHECK(changed_pixels(told, corrected).empty());
    // Same-colour neighbours need a single channel.
    Image colour(8, 8, 3);
    CHECK_THROWS_AS(
        starbench::correct_defects(colour, nullptr, detecting(options, DefectNeighbours::cfa)),
        ProcessError);
}

TEST_CASE("Replacement leaves out NaN and other defects, and gives NaN without neighbours",
          "[defects]") {
    Image frame(6, 5, 1);
    for (std::size_t y = 0; y < 5; ++y) {
        for (std::size_t x = 0; x < 6; ++x) {
            frame.at(x, y) = 0.1F * static_cast<float>(x) + 0.01F * static_cast<float>(y);
        }
    }
    const float nan = std::numeric_limits<float>::quiet_NaN();
    frame.at(4, 0) = nan;
    frame.at(5, 1) = nan;
    Image map(6, 5, 1);
    // A 3 x 3 block (whose centre has no valid neighbour), a corner pixel next to NaN and a
    // cold pixel.
    for (std::size_t y = 1; y <= 3; ++y) {
        for (std::size_t x = 0; x <= 2; ++x) {
            map.at(x, y) = starbench::defect_map_hot;
        }
    }
    map.at(5, 0) = starbench::defect_map_hot;
    map.at(4, 4) = starbench::defect_map_cold;
    Pixels defects;
    for (std::size_t y = 0; y < 5; ++y) {
        for (std::size_t x = 0; x < 6; ++x) {
            if (map.at(x, y) > 0.0F) {
                defects.insert({x, y});
            }
        }
    }
    Image corrected = frame;
    const auto counts =
        starbench::correct_defects(corrected, &map, map_only(DefectNeighbours::adjacent));
    CHECK(counts.hot == 10);
    CHECK(counts.cold == 1);
    CHECK(counts.from_map == 11);
    // The corner (5, 0) has the neighbours (4, 0) and (5, 1), both NaN, and (4, 1).
    CHECK(corrected.at(5, 0) == frame.at(4, 1));
    // The centre of the block, (1, 2), has none, nor (0, 2) at the edge.
    CHECK(std::isnan(corrected.at(1, 2)));
    CHECK(counts.without_neighbours == 2);
    CHECK(counts.replaced == 9);
    for (const Pixel& p : defects) {
        const float expected = neighbour_median(frame, p.first, p.second, 1, defects);
        if (std::isnan(expected)) {
            CHECK(std::isnan(corrected.at(p.first, p.second)));
        } else {
            CHECK(corrected.at(p.first, p.second) == expected);
        }
    }

    SECTION("a map of another size or channel count") {
        const Image two_channels(6, 5, 2);
        Image image(6, 5, 3);
        CHECK_THROWS_WITH(
            starbench::correct_defects(image, &two_channels, map_only(DefectNeighbours::automatic)),
            ContainsSubstring("the defect map"));
        Image wide(7, 5, 1);
        CHECK_THROWS_AS(
            starbench::correct_defects(wide, &map, map_only(DefectNeighbours::automatic)),
            ProcessError);
        // One channel serves every channel of the image.
        Image colour(6, 5, 3);
        const auto colour_counts =
            starbench::correct_defects(colour, &map, map_only(DefectNeighbours::automatic));
        CHECK(colour_counts.hot == 30);
    }
    SECTION("cancelled, the image stays as it was") {
        std::atomic<bool> cancel{true};
        ExecutionContext context;
        context.cancel = &cancel;
        Image image = frame;
        CHECK_THROWS_AS(starbench::correct_defects(
                            image, &map,
                            detecting(DefectDetectionOptions{}, DefectNeighbours::automatic),
                            context),
                        starbench::ProcessCancelled);
        CHECK(starbench::test::identical(image, frame));
    }
    SECTION("invalid detection limits") {
        DefectDetectionOptions options;
        options.hot_sigma = 0.0;
        CHECK_THROWS_AS(starbench::correct_defects(corrected, nullptr,
                                                   detecting(options, DefectNeighbours::automatic)),
                        ParameterError);
        options = {};
        options.star_fwhm = 0.2;
        CHECK_THROWS_AS(
            starbench::check_defect_correction(map_only(DefectNeighbours::automatic, options)),
            ParameterError);
        // Without detection its limits are not used and not checked.
        options = {};
        options.hot_sigma = 0.0;
        CHECK_NOTHROW(
            starbench::check_defect_correction(map_only(DefectNeighbours::automatic, options)));
    }
}

TEST_CASE("Hot pixels of a map in a star keep their value unless too sharp for it", "[defects]") {
    constexpr std::size_t width = 96;
    constexpr std::size_t height = 64;
    std::vector<double> signal(width * height, 0.0);
    // Stars with the map's hot pixel in their peak: A and B of FWHM 2, D of FWHM 1, and C with
    // a dead pixel of the map in its peak.
    add_star(signal, width, height, 20.3, 20.6, 2.0, 0.5);
    add_star(signal, width, height, 60.2, 20.3, 2.0, 0.5);
    add_star(signal, width, height, 20.4, 45.3, 2.0, 0.5);
    add_star(signal, width, height, 60.3, 45.2, 1.0, 0.2);
    const Pixel a{20, 21};
    const Pixel b{60, 20};
    const Pixel c{20, 45};
    const Pixel d{60, 45};
    const Pixel background{85, 10};
    Image frame = noisy_frame(signal, width, height, 41);
    // The dark took out the hot pixels of A and D (their values are the stars'), but left 5000
    // noise units in B and 10 in the background; C's pixel does not respond.
    frame.at(b.first, b.second) += static_cast<float>(5000.0 * sky_sigma);
    frame.at(background.first, background.second) += static_cast<float>(10.0 * sky_sigma);
    frame.at(c.first, c.second) = 0.05F;
    Image map(width, height, 1);
    for (const Pixel& p : {a, b, d, background}) {
        map.at(p.first, p.second) = starbench::defect_map_hot;
    }
    map.at(c.first, c.second) = starbench::defect_map_cold;

    Image corrected = frame;
    const auto counts =
        starbench::correct_defects(corrected, &map, map_only(DefectNeighbours::adjacent));
    CHECK(counts.kept_in_stars == 2);
    CHECK(counts.from_map == 3);
    CHECK(counts.hot == 2);
    CHECK(counts.cold == 1);
    CHECK(counts.replaced == 3);
    CHECK(changed_pixels(frame, corrected) == Pixels{b, c, background});
    for (const Pixel& p : {b, c, background}) {
        CHECK(corrected.at(p.first, p.second) == neighbour_median(frame, p.first, p.second, 1));
    }

    // Told that the sharpest stars have a FWHM of 3 pixels, D is too sharp for that and its
    // pixel is replaced; A of FWHM 2 is kept still, as its peak lies within what the safety
    // margins allow.
    DefectDetectionOptions wider;
    wider.star_fwhm = 3.0;
    Image told = frame;
    const auto told_counts =
        starbench::correct_defects(told, &map, map_only(DefectNeighbours::adjacent, wider));
    CHECK(changed_pixels(frame, told).contains(d));
    CHECK(told_counts.kept_in_stars < 2);

    // With detection as well the kept pixels stay, and the result does not depend on threads.
    Image both = frame;
    const auto both_counts = starbench::correct_defects(
        both, &map, detecting(DefectDetectionOptions{}, DefectNeighbours::adjacent), threads(1));
    CHECK(both_counts.kept_in_stars == 2);
    CHECK(both.at(a.first, a.second) == frame.at(a.first, a.second));
    CHECK(both.at(d.first, d.second) == frame.at(d.first, d.second));
    for (const unsigned count : {2U, 5U}) {
        Image again = frame;
        static_cast<void>(starbench::correct_defects(
            again, &map, detecting(DefectDetectionOptions{}, DefectNeighbours::adjacent),
            threads(count)));
        CHECK(starbench::test::identical(again, both));
    }
}

// --- In the calibration -----------------------------------------------------------------------

TEST_CASE("Calibration replaces the defects of a map and of the frame after dark and flat",
          "[defects][calibration]") {
    const auto directory = starbench::test::fresh_directory("defects_calibration");
    starbench::test::SyntheticSensor sensor{.width = 64, .height = 48};
    std::vector<std::filesystem::path> darks;
    for (unsigned k = 0; k < 8; ++k) {
        darks.push_back(starbench::test::save_frame(
            starbench::test::synthetic_frame(sensor, 120.0, 0.0, 100 + k),
            directory / ("dark_" + std::to_string(k) + ".fits")));
    }
    const Image master_dark = starbench::combine_frames(darks).image;
    const auto dark_path = starbench::test::save_frame(master_dark, directory / "dark.fits");
    const auto flat_path = starbench::test::save_frame(
        starbench::test::synthetic_frame(sensor, 0.0, 0.5, 200), directory / "flat.fits");

    // The map holds exactly the sensor's hot pixels, whose dark current is 40 times the others'.
    const auto map = starbench::make_defect_map(master_dark, {}, "dark.fits");
    Pixels hot;
    for (const std::size_t i : sensor.hot_pixels()) {
        hot.insert({i % sensor.width, i / sensor.width});
    }
    CHECK(marked(map.image, starbench::defect_map_hot) == hot);
    CHECK(marked(map.image, starbench::defect_map_cold).empty());
    const auto map_path = starbench::test::save_frame(map.image, directory / "map.fits");

    Image light = starbench::test::synthetic_frame(sensor, 120.0, 0.3, 300);
    // A cosmic-ray hit, not in the map, of about 180 noise units (with a star FWHM of 1 the
    // detection needs some 35 to 60).
    light.at(33, 17) += 1.0F;
    CalibrationOptions plain;
    plain.master_dark = dark_path;
    plain.master_flat = flat_path;
    plain.output_pedestal = 655.35; // data numbers: 0.01
    Image reference = light;
    const auto plain_report = CalibrationMasters(plain).calibrate(reference, "light");
    CHECK(plain_report.defects.hot == 0);
    CHECK_FALSE(integer_keyword(reference, "DEFHOT"));

    SECTION("with the correction off the options change nothing") {
        CalibrationOptions off = plain;
        off.defect_detection.hot_sigma = 3.0;
        off.defect_neighbours = DefectNeighbours::cfa;
        Image image = light;
        static_cast<void>(CalibrationMasters(off).calibrate(image, "light"));
        CHECK(starbench::test::identical(image, reference));
        CHECK(image.metadata() == reference.metadata());
    }
    SECTION("map and detection") {
        CalibrationOptions options = plain;
        options.defect_map = map_path;
        options.detect_defects = true;
        const CalibrationMasters masters(options);
        CHECK(masters.warnings().empty());
        REQUIRE(masters.defect_map() != nullptr);
        Image image = light;
        const auto report = masters.calibrate(image, "light");
        Pixels defects = hot;
        defects.insert({33, 17});
        // Replaced by the median of the calibrated values of their neighbours, which the dark
        // and the flat do not change again.
        CHECK(changed_pixels(reference, image) == defects);
        for (const Pixel& p : defects) {
            CHECK(image.at(p.first, p.second) ==
                  neighbour_median(reference, p.first, p.second, 1, defects));
        }
        CHECK(report.defects.hot == defects.size());
        CHECK(report.defects.from_map == hot.size());
        CHECK(report.defects.found == 1);
        CHECK(report.defects.replaced == defects.size());
        CHECK(report.defects.without_neighbours == 0);
        CHECK(integer_keyword(image, "DEFHOT") == static_cast<std::int64_t>(defects.size()));
        CHECK(integer_keyword(image, "DEFCOLD") == 0);
        CHECK(integer_keyword(image, "DEFNAN") == 0);
        CHECK(history_count(image, "replaced 13 defective pixels (13 hot, 0 cold) by the median "
                                   "of their neighbours:") == 1);
        CHECK(history_count(image, "12 from defect map map.fits") == 1);
        CHECK(history_count(image, "1 found in the frame: hot 5 sigma, cold 5 sigma") == 1);
        // A frame without stars: the automatic sharpest stars fall back to 1 pixel.
        CHECK(report.defects.star_width.source == starbench::StarWidthSource::too_few_stars);
        CHECK(history_count(image, "sharpest stars kept: 1 px, too few stars to measure") == 1);
        CHECK(history_count(image, "hot pixels of the map in stars") == 0);
        // Calibrating the result again replaces its DEF keywords.
        Image twice = image;
        static_cast<void>(masters.calibrate(twice, "light"));
        CHECK(std::count_if(twice.metadata().keywords.begin(), twice.metadata().keywords.end(),
                            [](const auto& keyword) { return keyword.name == "DEFHOT"; }) == 1);
    }
    SECTION("clipping comes after the replacement") {
        CalibrationOptions options = plain;
        options.defect_map = map_path;
        options.clip = true;
        options.output_pedestal = 52428.0; // 0.8: most results above 1
        Image image = light;
        static_cast<void>(CalibrationMasters(options).calibrate(image, "light"));
        for (const float sample : image.samples()) {
            CHECK((std::isnan(sample) || (sample >= 0.0F && sample <= 1.0F)));
        }
    }
    SECTION("a map of another size and an implausible map") {
        CalibrationOptions options = plain;
        options.defect_map =
            starbench::test::save_frame(Image(32, 48, 1), directory / "small.fits");
        CHECK_THROWS_WITH(CalibrationMasters(options), ContainsSubstring("the defect map is"));
        Image busy(64, 48, 1);
        for (std::size_t i = 0; i < busy.plane_size(); i += 50) {
            busy.samples()[i] = 1.0F;
        }
        options.defect_map = starbench::test::save_frame(busy, directory / "busy.fits");
        const CalibrationMasters masters(options);
        REQUIRE(masters.warnings().size() == 1);
        CHECK_THAT(masters.warnings()[0], ContainsSubstring("marks 2.01823 % of the pixels"));
        // Without other masters the map's size is checked against the light.
        CalibrationOptions alone;
        alone.defect_map = options.defect_map;
        Image wrong(10, 10, 1);
        CHECK_THROWS_WITH(CalibrationMasters(alone).calibrate(wrong, "wrong.fits"),
                          ContainsSubstring("wrong.fits is 10 x 10"));
    }
    SECTION("a frame in which detection finds too much") {
        CalibrationOptions options = plain;
        options.detect_defects = true;
        Image busy = light;
        for (std::size_t y = 1; y < busy.height(); y += 3) {
            for (std::size_t x = 1; x < busy.width(); x += 3) {
                busy.at(x, y) += 0.5F;
            }
        }
        const auto report = CalibrationMasters(options).calibrate(busy, "busy");
        CHECK(report.defects.found > busy.plane_size() / 100);
        REQUIRE_FALSE(report.warnings.empty());
        CHECK_THAT(report.warnings.back(), ContainsSubstring("more than 1 % of its samples"));
    }
    SECTION("invalid detection limits stop before any frame") {
        CalibrationOptions options = plain;
        options.detect_defects = true;
        options.defect_detection.cold_sigma = -1.0;
        CHECK_THROWS_AS(CalibrationMasters(options), ParameterError);
    }
}

TEST_CASE("Calibrating a batch with defect correction gives the same files for any threads "
          "and budget",
          "[defects][calibration]") {
    const auto directory = starbench::test::fresh_directory("defects_batch");
    starbench::test::SyntheticSensor sensor{.width = 70, .height = 45};
    Image dark = starbench::test::synthetic_frame(sensor, 120.0, 0.0, 1);
    const auto dark_path = starbench::test::save_frame(dark, directory / "dark.fits");
    const auto map_path =
        starbench::test::save_frame(starbench::make_defect_map(dark).image, directory / "map.fits");
    std::vector<std::filesystem::path> lights;
    for (unsigned k = 0; k < 4; ++k) {
        Image light = starbench::test::synthetic_frame(sensor, 120.0, 0.2, 10 + k);
        light.at(5 + k, 7) += 0.3F;
        lights.push_back(starbench::test::save_frame(
            light, directory / ("light_" + std::to_string(k) + ".fits")));
    }
    CalibrationOptions options;
    options.master_dark = dark_path;
    options.defect_map = map_path;
    options.detect_defects = true;

    std::vector<Image> reference;
    for (const auto& [budget, count] :
         std::vector<std::pair<std::size_t, unsigned>>{{std::size_t{1} << 30U, 1U},
                                                       {1, 0},
                                                       {std::size_t{1} << 30U, 3},
                                                       {70 * 45 * 4 * 5, 0}}) {
        starbench::CalibrationOutput output;
        output.directory =
            directory / ("out_" + std::to_string(budget) + "_" + std::to_string(count));
        output.memory_budget = budget;
        const auto report = starbench::calibrate_frames(lights, options, output, threads(count));
        REQUIRE(report.calibrated == lights.size());
        for (std::size_t i = 0; i < lights.size(); ++i) {
            CHECK(report.frames[i].calibration.defects.found >= 1);
            const Image result = starbench::load_image(report.frames[i].output);
            if (reference.size() < lights.size()) {
                reference.push_back(result);
            } else {
                CHECK(starbench::test::identical(result, reference[i]));
            }
        }
    }
}
