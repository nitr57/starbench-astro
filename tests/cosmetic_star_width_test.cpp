// SPDX-License-Identifier: GPL-3.0-or-later

// The sharpest stars that the correction of defective pixels keeps (choose_star_width,
// starbench/defects.h), on synthetic truth: star fields of a FWHM of 1.2, 1.5, 2 and 3 pixels with
// Gaussian and Moffat profiles integrated over the pixels, monochrome and raw colour, with planted
// hot and cold pixels. The automatic choice keeps the light of every star and finds the hot
// pixels; few stars fall back to 1 pixel; a value set by hand wins and gets a warning above the
// stars' width; hot pixels do not move the measured width; the result does not depend on the
// threads.

#include "multiscale_reference.h"

#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/defects.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CosmeticCorrectionOptions;
using starbench::Image;
using starbench::StarWidthSource;

namespace {

using Pixel = std::pair<std::size_t, std::size_t>; // x, y

constexpr double noise = 0.002;

struct FieldStar {
    double x;
    double y;
    double flux;
};

/// A field of stars on a grid with some jitter, peaks of 10 to 400 noise units, the light of
/// each integrated over the pixels, and planted hot pixels of 8 to 208 noise units and cold ones
/// in the background. beta 0 gives Gaussian stars, otherwise Moffat stars of that beta; fwhm is
/// that of the profile before the pixels. A raw colour field (RGGB, BAYERPAT) has colours of 1,
/// 0.8 and 0.6 and backgrounds 10 noise units apart.
struct Field {
    std::size_t size = 256;
    std::vector<FieldStar> stars;
    /// The light of the stars in each pixel, and the star whose aperture the pixel lies in.
    std::vector<double> light;
    std::vector<int> owner;
    Image defective;
    /// The planted hot pixels with their height in noise units, and the cold ones.
    std::map<Pixel, double> hot;
    std::set<Pixel> cold;

    Field(double fwhm, double beta, bool cfa, unsigned seed, std::size_t star_count = 64,
          bool with_defects = true) {
        unsigned state = seed * 2654435761U + 12345U;
        const auto next = [&] {
            state = state * 1664525U + 1013904223U;
            return static_cast<double>(state >> 8U) / static_cast<double>(1U << 24U);
        };
        constexpr std::size_t spacing = 32;
        for (std::size_t gy = spacing / 2; gy + spacing / 2 <= size; gy += spacing) {
            for (std::size_t gx = spacing / 2; gx + spacing / 2 <= size; gx += spacing) {
                const double x = static_cast<double>(gx) + 4.0 * (next() - 0.5);
                const double y = static_cast<double>(gy) + 4.0 * (next() - 0.5);
                const double peak = 10.0 * std::pow(40.0, next());
                if (stars.size() < star_count) {
                    stars.push_back({x, y, peak});
                }
            }
        }
        const std::array<double, 3> colour{1.0, 0.8, 0.6};
        const starbench::CfaPattern pattern = *starbench::parse_cfa_pattern("RGGB");
        const auto colour_of = [&](std::size_t x, std::size_t y) {
            return pattern.colour_index(starbench::CfaPattern::place(x, y));
        };
        light.assign(size * size, 0.0);
        owner.assign(size * size, -1);
        const double sigma = fwhm / (2.0 * std::sqrt(2.0 * std::numbers::ln2));
        const double alpha =
            beta > 0.0 ? fwhm / (2.0 * std::sqrt(std::exp2(1.0 / beta) - 1.0)) : 0.0;
        const auto gauss_share = [&](double a, double centre) {
            return 0.5 * (std::erf((a + 1.0 - centre) / (std::numbers::sqrt2 * sigma)) -
                          std::erf((a - centre) / (std::numbers::sqrt2 * sigma)));
        };
        const int reach = static_cast<int>(std::ceil(6.0 * fwhm)) + 4;
        const int last = static_cast<int>(size) - 1;
        for (std::size_t s = 0; s < stars.size(); ++s) {
            FieldStar& star = stars[s];
            // The share of the star's light in the pixel (px, py).
            const auto share = [&](int px, int py) {
                if (beta == 0.0) {
                    return gauss_share(px, star.x) * gauss_share(py, star.y);
                }
                constexpr int sub = 8;
                double sum = 0.0;
                for (int j = 0; j < sub; ++j) {
                    for (int i = 0; i < sub; ++i) {
                        const double dx = px + (i + 0.5) / sub - star.x;
                        const double dy = py + (j + 0.5) / sub - star.y;
                        sum += (beta - 1.0) / (std::numbers::pi * alpha * alpha) *
                               std::pow(1.0 + (dx * dx + dy * dy) / (alpha * alpha), -beta);
                    }
                }
                return sum / (sub * sub);
            };
            const int cx = static_cast<int>(std::floor(star.x));
            const int cy = static_cast<int>(std::floor(star.y));
            star.flux *= noise / share(cx, cy);
            const double aperture = 3.0 * fwhm + 3.0;
            for (int py = std::max(0, cy - reach); py <= std::min(last, cy + reach); ++py) {
                for (int px = std::max(0, cx - reach); px <= std::min(last, cx + reach); ++px) {
                    const auto ux = static_cast<std::size_t>(px);
                    const auto uy = static_cast<std::size_t>(py);
                    const std::size_t i = uy * size + ux;
                    light[i] += star.flux * share(px, py) * (cfa ? colour[colour_of(ux, uy)] : 1.0);
                    const double dx = px + 0.5 - star.x;
                    const double dy = py + 0.5 - star.y;
                    if (dx * dx + dy * dy <= aperture * aperture) {
                        owner[i] = static_cast<int>(s);
                    }
                }
            }
        }
        const std::vector<float> noise_values =
            starbench::test::with_noise(std::vector<double>(size * size, 0.0), 1.0, seed);
        defective = Image(size, size, 1);
        for (std::size_t y = 0; y < size; ++y) {
            for (std::size_t x = 0; x < size; ++x) {
                const std::size_t i = y * size + x;
                const double background =
                    cfa ? 0.1 + 0.02 * static_cast<double>(colour_of(x, y)) : 0.1;
                defective.at(x, y) = static_cast<float>(
                    background + light[i] + noise * static_cast<double>(noise_values[i]));
            }
        }
        if (cfa) {
            defective.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        }
        if (!with_defects) {
            return;
        }
        std::size_t k = 0;
        while (hot.size() + cold.size() < 52) {
            const auto x = 3 + static_cast<std::size_t>(next() * static_cast<double>(size - 6));
            const auto y = 3 + static_cast<std::size_t>(next() * static_cast<double>(size - 6));
            if (owner[y * size + x] >= 0 || hot.contains({x, y}) || cold.contains({x, y})) {
                continue;
            }
            if (k % 4 == 3) {
                cold.insert({x, y});
                defective.at(x, y) -= 0.03F;
            } else {
                const double units = 8.0 + 5.0 * static_cast<double>(k * 41 / 52);
                hot[{x, y}] = units;
                defective.at(x, y) += static_cast<float>(noise * units);
            }
            ++k;
        }
    }
};

struct Judged {
    std::size_t hot_found = 0;
    std::size_t cold_found = 0;
    /// Planted hot pixels of at least 30 noise units, and those of them found.
    std::size_t strong_hot = 0;
    std::size_t strong_found = 0;
    /// The share of the light of all stars that the correction took, and of the star that lost
    /// the largest share.
    double light_lost = 0.0;
    double worst_star = 0.0;
};

Judged judge(const Field& field, const Image& corrected) {
    Judged judged;
    std::vector<double> lost(field.stars.size(), 0.0);
    std::vector<double> light(field.stars.size(), 0.0);
    for (std::size_t y = 0; y < field.size; ++y) {
        for (std::size_t x = 0; x < field.size; ++x) {
            const std::size_t i = y * field.size + x;
            const bool changed = corrected.at(x, y) != field.defective.at(x, y);
            const auto hot = field.hot.find({x, y});
            const bool planted = hot != field.hot.end() || field.cold.contains({x, y});
            if (hot != field.hot.end() && hot->second >= 30.0) {
                ++judged.strong_hot;
                judged.strong_found += changed ? 1U : 0U;
            }
            if (changed) {
                judged.hot_found += hot != field.hot.end() ? 1U : 0U;
                judged.cold_found += field.cold.contains({x, y}) ? 1U : 0U;
            }
            if (const int s = field.owner[i]; s >= 0) {
                const auto star = static_cast<std::size_t>(s);
                light[star] += field.light[i];
                if (changed && !planted) {
                    lost[star] += field.defective.at(x, y) - corrected.at(x, y);
                }
            }
        }
    }
    double all_lost = 0.0;
    double all_light = 0.0;
    for (std::size_t s = 0; s < field.stars.size(); ++s) {
        all_lost += lost[s];
        all_light += light[s];
        judged.worst_star = std::max(judged.worst_star, lost[s] / light[s]);
    }
    judged.light_lost = all_lost / all_light;
    return judged;
}

struct Run {
    Image image;
    starbench::CosmeticCorrection correction;
};

Run correct(const Image& image, const CosmeticCorrectionOptions& options,
            const starbench::ExecutionContext& context = {}) {
    Run run{image, {}};
    run.correction =
        starbench::cosmetic_correct_image(run.image, nullptr, options, nullptr, context);
    return run;
}

CosmeticCorrectionOptions with_star_fwhm(double fwhm) {
    CosmeticCorrectionOptions options;
    options.detection.star_fwhm = fwhm;
    return options;
}

bool has_history(const Image& image, const std::string& part) {
    return std::any_of(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                       [&](const starbench::HeaderKeyword& keyword) {
                           return keyword.name == "HISTORY" &&
                                  keyword.comment.find(part) != std::string::npos;
                       });
}

std::string bytes_of(const Image& image) {
    const auto plane = image.plane(0);
    return {reinterpret_cast<const char*>(plane.data()), plane.size() * sizeof(float)};
}

} // namespace

TEST_CASE("The automatic sharpest stars keep the light of every star of a monochrome frame and "
          "find the hot pixels",
          "[cosmetic][defects]") {
    // Gaussian stars and Moffat stars of beta 2.5 and 4, whose wings widen the measured width.
    for (const double beta : {0.0, 2.5, 4.0}) {
        for (const double fwhm : {1.2, 1.5, 2.0, 3.0}) {
            INFO("beta " << beta << ", stars of FWHM " << fwhm);
            const Field field(fwhm, beta, false, 1);
            const Run automatic = correct(field.defective, CosmeticCorrectionOptions{});
            const starbench::StarWidth& width = automatic.correction.defects.star_width;
            REQUIRE(width.source == StarWidthSource::measured);
            CHECK(width.stars >= 50);
            CHECK(width.measured > fwhm);
            // 0.8 x the measured width, both to 0.01 pixel.
            CHECK(std::abs(width.fwhm - std::min(2.0, 0.8 * width.measured)) <= 0.01);
            CHECK(width.warning.empty());
            const Judged judged = judge(field, automatic.image);
            CHECK(judged.light_lost <= 0.001);
            CHECK(judged.worst_star <= 0.01);
            CHECK(judged.cold_found == field.cold.size());
            CHECK(judged.strong_found == judged.strong_hot);
            CHECK(judged.hot_found + 6 >= field.hot.size());
            // As many as the 1 pixel that Preprocessing and Calibration took before, or more.
            const Judged before = judge(field, correct(field.defective, with_star_fwhm(1.0)).image);
            CHECK(judged.hot_found >= before.hot_found);
            CHECK(has_history(automatic.image, "sharpest stars kept: "));
            CHECK(has_history(automatic.image, "measured on"));
            // The 2 pixels that Cosmetic Correction took before eat the cores of sharp stars.
            if (beta == 0.0 && fwhm <= 1.5) {
                const Judged fixed =
                    judge(field, correct(field.defective, with_star_fwhm(2.0)).image);
                CHECK(fixed.light_lost > 0.01);
            }
        }
    }
}

TEST_CASE("The automatic sharpest stars of raw colour frames stay 2 pixels with the test across "
          "the colours",
          "[cosmetic][defects]") {
    for (const double fwhm : {1.2, 1.5, 2.0, 3.0}) {
        INFO("stars of FWHM " << fwhm);
        const Field field(fwhm, 0.0, true, 2);
        const Run automatic = correct(field.defective, CosmeticCorrectionOptions{});
        const starbench::StarWidth& width = automatic.correction.defects.star_width;
        CHECK(width.source == StarWidthSource::raw_colour);
        CHECK(width.fwhm == starbench::raw_colour_star_fwhm);
        CHECK(std::isnan(width.measured));
        CHECK(has_history(automatic.image, "for raw colour data, not measured"));
        // The same as the 2 pixels set before.
        CHECK(bytes_of(automatic.image) ==
              bytes_of(correct(field.defective, with_star_fwhm(2.0)).image));
        const Judged judged = judge(field, automatic.image);
        CHECK(judged.cold_found == field.cold.size());
        CHECK(judged.hot_found + 2 >= field.hot.size());
        if (fwhm >= 2.0) {
            CHECK(judged.light_lost <= 0.001);
        }
        // Without the test across the colours: 1 pixel, which keeps the stars.
        CosmeticCorrectionOptions plain;
        plain.detection.cfa_star_test = false;
        const Run same_colour = correct(field.defective, plain);
        CHECK(same_colour.correction.defects.star_width.fwhm == starbench::fallback_star_fwhm);
        CHECK(judge(field, same_colour.image).light_lost <= 0.001);
    }
}

TEST_CASE("The automatic sharpest stars of raw colour frames are 1 pixel for a map alone",
          "[cosmetic][defects]") {
    // The test across the colours runs with detection only: the hot pixels of a map alone are
    // judged without it, so with cfa_star_test set the automatic width is that without the test.
    const Field field(1.5, 0.0, true, 2);
    starbench::Image map(field.defective.width(), field.defective.height(), 1);
    map.plane(0)[10 * map.width() + 12] = starbench::defect_map_hot;
    starbench::DefectCorrectionOptions options;
    options.detection.cfa_star_test = true;
    for (const bool detect : {false, true}) {
        INFO("detection " << detect);
        options.detect = detect;
        starbench::Image image = field.defective;
        const starbench::DefectCorrection result = starbench::correct_defects(image, &map, options);
        CHECK(result.star_width.source == StarWidthSource::raw_colour);
        CHECK(result.star_width.fwhm ==
              (detect ? starbench::raw_colour_star_fwhm : starbench::fallback_star_fwhm));
        CHECK(starbench::choose_star_width(field.defective, options).fwhm ==
              result.star_width.fwhm);
    }
}

TEST_CASE("The automatic sharpest stars fall back to 1 pixel with too few stars",
          "[cosmetic][defects]") {
    const Field field(1.5, 0.0, false, 3, 4);
    const Run automatic = correct(field.defective, CosmeticCorrectionOptions{});
    const starbench::StarWidth& width = automatic.correction.defects.star_width;
    CHECK(width.source == StarWidthSource::too_few_stars);
    CHECK(width.fwhm == starbench::fallback_star_fwhm);
    CHECK(width.stars < starbench::fewest_width_stars);
    CHECK(std::isnan(width.measured));
    CHECK(has_history(automatic.image, "too few stars to measure"));
    CHECK_THAT(starbench::star_width_text(width), ContainsSubstring("1 px, too few stars"));
    // The same as 1 pixel set by hand, but for the HISTORY.
    CHECK(bytes_of(automatic.image) ==
          bytes_of(correct(field.defective, with_star_fwhm(1.0)).image));
    // No stars at all.
    const Field empty(1.5, 0.0, false, 3, 0);
    const starbench::StarWidth none = correct(empty.defective, {}).correction.defects.star_width;
    CHECK(none.source == StarWidthSource::too_few_stars);
    CHECK(none.stars == 0);
}

TEST_CASE("A sharpest star width set by hand wins, with a warning above the stars' width",
          "[cosmetic][defects]") {
    const Field field(1.2, 0.0, false, 4);
    // Below the measured width: used, and no warning.
    const Run below = correct(field.defective, with_star_fwhm(1.1));
    const starbench::StarWidth& kept = below.correction.defects.star_width;
    CHECK(kept.source == StarWidthSource::given);
    CHECK(kept.fwhm == 1.1);
    CHECK(kept.measured > 1.3);
    CHECK(kept.warning.empty());
    CHECK(has_history(below.image, "1.1 px, set by hand; stars measure"));
    // Above it: used as well, with the warning, and the stars lose light.
    const Run above = correct(field.defective, with_star_fwhm(2.0));
    const starbench::StarWidth& warned = above.correction.defects.star_width;
    CHECK(warned.source == StarWidthSource::given);
    CHECK(warned.fwhm == 2.0);
    CHECK_THAT(warned.warning, ContainsSubstring("wider than the stars measure"));
    CHECK(judge(field, above.image).light_lost > 0.01);
    // Raw colour data is not measured: no warning.
    const Field colour(1.2, 0.0, true, 4);
    const Run raw = correct(colour.defective, with_star_fwhm(3.0));
    CHECK(raw.correction.defects.star_width.warning.empty());
    CHECK(std::isnan(raw.correction.defects.star_width.measured));
    // A value below 0.5 that is not 0 is refused.
    CHECK_THROWS_AS(correct(field.defective, with_star_fwhm(0.3)), starbench::ParameterError);
}

TEST_CASE("Hot pixels do not move the measured width of the stars", "[cosmetic][defects]") {
    const Field clean(1.5, 0.0, false, 5, 64, false);
    Field many(1.5, 0.0, false, 5, 64, false);
    // A thousand hot pixels of 10 to 500 noise units in the background, more than the stars.
    unsigned state = 7;
    std::size_t planted = 0;
    while (planted < 1000) {
        state = state * 1664525U + 1013904223U;
        const std::size_t x = 2 + (state >> 8U) % (many.size - 4);
        state = state * 1664525U + 1013904223U;
        const std::size_t y = 2 + (state >> 8U) % (many.size - 4);
        if (many.owner[y * many.size + x] >= 0) {
            continue;
        }
        many.defective.at(x, y) += static_cast<float>(noise * (10.0 + (state >> 8U) % 490));
        ++planted;
    }
    starbench::DefectCorrectionOptions options;
    options.detect = true;
    const starbench::StarWidth without = starbench::choose_star_width(clean.defective, options);
    const starbench::StarWidth with = starbench::choose_star_width(many.defective, options);
    REQUIRE(without.source == StarWidthSource::measured);
    REQUIRE(with.source == StarWidthSource::measured);
    CHECK(std::abs(with.measured - without.measured) <= 0.02);
    CHECK(with.stars <= without.stars + 2);
}

TEST_CASE("The automatic sharpest stars do not depend on the threads", "[cosmetic][defects]") {
    const Field field(1.5, 2.5, false, 6);
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    const Run alone = correct(field.defective, {}, one);
    const Run many = correct(field.defective, {});
    CHECK(alone.correction.defects.star_width.fwhm == many.correction.defects.star_width.fwhm);
    CHECK(alone.correction.defects.star_width.measured ==
          many.correction.defects.star_width.measured);
    CHECK(bytes_of(alone.image) == bytes_of(many.image));
}

TEST_CASE("The text of the sharpest stars kept says how they were chosen", "[cosmetic][defects]") {
    // The texts of the HISTORY, the console and the reports.
    starbench::StarWidth width;
    width.fwhm = 1.21;
    width.source = StarWidthSource::measured;
    width.measured = 1.51;
    width.stars = 143;
    CHECK(starbench::star_width_text(width) == "1.21 px, 0.8 x 1.51 px measured on 143 stars");
    width.source = StarWidthSource::given;
    width.fwhm = 1.5;
    CHECK(starbench::star_width_text(width) == "1.5 px, set by hand; stars measure 1.51 px");
    width.measured = std::numeric_limits<double>::quiet_NaN();
    CHECK(starbench::star_width_text(width) == "1.5 px, set by hand");
    width.source = StarWidthSource::raw_colour;
    width.fwhm = 2.0;
    CHECK(starbench::star_width_text(width) == "2 px for raw colour data, not measured");
    CHECK(starbench::star_width_source_identifier(StarWidthSource::too_few_stars) ==
          "too_few_stars");
}
