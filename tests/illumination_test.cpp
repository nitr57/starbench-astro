// SPDX-License-Identifier: GPL-3.0-or-later

// Field Illumination (starbench/illumination.h) on synthetic frames whose illumination is known:
// a falloff of the cos^4 kind about a centre off the image centre, rings of dust, a slope of the
// sky, an offset of the camera, an object over the centre, a glow in one corner, an uneven light
// panel, the places of a colour filter array with falloffs of their own, and flat-corrected
// frames that were corrected right, too much, too little, with a flat of the wrong shape or size,
// or with a flat that cannot tell an error. The figures must come out within their stated errors,
// and a right correction must give no finding of an error.

#include "illumination/illumination_fit.h"
#include "processes/flexible_surface.h"
#include "test_random.h"

#include <starbench/illumination.h>
#include <starbench/statistics.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <numbers>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace {

using starbench::IlluminationFindingKind;
using starbench::IlluminationReport;
using starbench::IlluminationSituation;
using starbench::Image;

constexpr std::size_t width = 720;
constexpr std::size_t height = 480;
// The centre of the falloff, off the image centre by (-30, +12) pixels.
constexpr double falloff_x = 330.0;
constexpr double falloff_y = 252.0;
constexpr double falloff_strength = 0.3;

double half_diagonal() {
    return 0.5 * std::hypot(static_cast<double>(width), static_cast<double>(height));
}

/// The falloff: cos^4 of the angle off the axis, the radius scaled to the half diagonal.
double falloff(double x, double y, double strength = falloff_strength) {
    const double r = std::hypot(x - falloff_x, y - falloff_y) / half_diagonal();
    return std::pow(std::cos(std::atan(r * strength)), 4.0);
}

struct Ring {
    double x;
    double y;
    double radius;
    double depth;
};

const std::array<Ring, 2> rings{{{200.0, 150.0, 22.0, 0.03}, {520.0, 330.0, 30.0, 0.02}}};

double dust(double x, double y) {
    double factor = 1.0;
    for (const Ring& ring : rings) {
        const double d = std::hypot(x - ring.x, y - ring.y);
        if (d < ring.radius && d > 0.45 * ring.radius) {
            factor *= 1.0 - ring.depth;
        }
    }
    return factor;
}

/// The mean of the four corners' falloff from the image centre, as the report gives it.
double corner_falloff(double strength = falloff_strength) {
    const double centre = falloff(0.5 * width, 0.5 * height, strength);
    double sum = 0.0;
    for (const double x : {0.0, static_cast<double>(width)}) {
        for (const double y : {0.0, static_cast<double>(height)}) {
            sum += 1.0 - falloff(x, y, strength) / centre;
        }
    }
    return 0.25 * sum;
}

struct Star {
    double x;
    double y;
    double flux;
};

std::vector<Star> stars(unsigned seed) {
    starbench::test::TestRandom random(seed);
    std::vector<Star> list;
    for (int k = 0; k < 250; ++k) {
        list.push_back({random.unit() * width, random.unit() * height,
                        std::exp(-4.0 + random.normal())});
    }
    return list;
}

/// An image of one channel from a function of the pixel centre, with Gaussian noise.
Image make_image(const std::function<double(double, double)>& value, double noise,
                 unsigned seed = 7, std::size_t w = width, std::size_t h = height) {
    Image image(w, h, 1);
    starbench::test::TestRandom random(seed);
    auto samples = image.plane(0);
    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            samples[y * w + x] = static_cast<float>(
                value(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5) +
                noise * random.normal());
        }
    }
    return image;
}

/// Adds stars of a Gaussian profile, multiplied by the illumination.
void add_stars(Image& image, unsigned seed, const std::function<double(double, double)>& gain) {
    auto samples = image.plane(0);
    for (const Star& star : stars(seed)) {
        const auto cx = static_cast<std::ptrdiff_t>(star.x);
        const auto cy = static_cast<std::ptrdiff_t>(star.y);
        for (std::ptrdiff_t y = cy - 6; y <= cy + 6; ++y) {
            for (std::ptrdiff_t x = cx - 6; x <= cx + 6; ++x) {
                if (x < 0 || y < 0 || x >= static_cast<std::ptrdiff_t>(image.width()) ||
                    y >= static_cast<std::ptrdiff_t>(image.height())) {
                    continue;
                }
                const double px = static_cast<double>(x) + 0.5;
                const double py = static_cast<double>(y) + 0.5;
                const double d2 = (px - star.x) * (px - star.x) + (py - star.y) * (py - star.y);
                samples[static_cast<std::size_t>(y) * image.width() +
                        static_cast<std::size_t>(x)] +=
                    static_cast<float>(star.flux * std::exp(-d2 / 4.0) * gain(px, py));
            }
        }
    }
}

void add_history(Image& image, const std::string& text) {
    image.metadata().keywords.push_back({"HISTORY", std::monostate{}, text});
}

void set_type(Image& image, const std::string& type) {
    image.metadata().keywords.push_back({"IMAGETYP", type, ""});
}

constexpr double sky = 0.02;
constexpr double bias = 0.0076;
constexpr double light_noise = 0.0006;

/// A light: sky (with an optional slope to the right) times falloff and dust, stars, plus extra.
Image light(double slope = 0.0, double offset = 0.0, bool with_dust = true,
            const std::function<double(double, double)>& extra = {}) {
    const auto gain = [=](double x, double y) {
        return falloff(x, y) * (with_dust ? dust(x, y) : 1.0);
    };
    Image image = make_image(
        [&](double x, double y) {
            return offset + gain(x, y) * sky * (1.0 + slope * (x / width - 0.5)) +
                   (extra ? extra(x, y) : 0.0);
        },
        light_noise);
    add_stars(image, 11, gain);
    return image;
}

Image master_flat(double level = 0.5, double offset = 0.0) {
    Image flat = make_image(
        [&](double x, double y) { return offset + level * falloff(x, y) * dust(x, y); }, 0.0005, 3);
    set_type(flat, "Master Flat");
    add_history(flat, "subtracted from every frame: flat_dark.fits");
    return flat;
}

/// The image divided by the flat normalised to its median.
Image divided(const Image& image, const Image& flat) {
    std::vector<float> values(flat.plane(0).begin(), flat.plane(0).end());
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double median = *middle;
    Image result = image;
    auto out = result.plane(0);
    auto in = flat.plane(0);
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<float>(out[i] / (in[i] / median));
    }
    add_history(result, "Starbench calibrate:");
    add_history(result, "subtracted master bias bias.fits");
    add_history(result, "divided by master flat flat.fits normalised channel by the mean");
    set_type(result, "Light Frame");
    return result;
}

IlluminationReport inspect(const Image& image, starbench::IlluminationOptions options = {}) {
    return starbench::inspect_illumination(image, image.metadata(), options);
}

const starbench::IlluminationFinding* finding(const IlluminationReport& report,
                                              IlluminationFindingKind kind) {
    for (const auto& item : report.findings) {
        if (item.kind == kind) {
            return &item;
        }
    }
    return nullptr;
}

bool within(double measured, double truth, double error, double floor) {
    return std::abs(measured - truth) <= std::max(3.0 * error, floor);
}

/// Every measured number of the report, in one order: figures of the parts, the fits, dust,
/// patches, the correction test and the findings.
std::vector<double> figures(const IlluminationReport& report) {
    std::vector<double> all;
    const auto add = [&](const auto&... values) {
        (all.push_back(static_cast<double>(values)), ...);
    };
    const auto list = [&](const auto& values) {
        add(values.size());
        all.insert(all.end(), values.begin(), values.end());
    };
    const auto shadows = [&](const std::vector<starbench::DustShadow>& found) {
        add(found.size());
        for (const starbench::DustShadow& shadow : found) {
            add(shadow.x, shadow.y, shadow.diameter, shadow.depth);
        }
    };
    const auto part = [&](const starbench::IlluminationPart& p) {
        add(p.level);
        for (const auto* values : {&p.cells, &p.background, &p.radial.positions, &p.radial.values,
                                   &p.diagonal_down.values, &p.diagonal_up.values}) {
            list(*values);
        }
        list(p.objects);
        list(p.tiles);
        const starbench::FalloffFit& fit = p.fit;
        list(fit.corners);
        list(fit.corner_errors);
        add(fit.fitted, fit.level, fit.centre_x, fit.centre_y, fit.centre_x_error,
            fit.centre_y_error, fit.centre_known, fit.centre_confounded, fit.curve2, fit.curve4,
            fit.slope_x, fit.slope_y, fit.falloff, fit.falloff_error, fit.tilt, fit.tilt_error,
            fit.tilt_direction, fit.scatter, fit.cells_used, fit.cells);
    };
    part(report.overall);
    add(report.parts.size());
    for (const starbench::IlluminationPart& p : report.parts) {
        part(p);
    }
    add(report.judged, report.centre_covered, report.dust_searched, report.dust_limit);
    shadows(report.dust);
    for (const starbench::LocalExcess& patch : report.excess) {
        add(patch.tile, patch.size, patch.error);
    }
    if (report.correction) {
        const starbench::CorrectionTest& test = *report.correction;
        add(test.tested, test.judged, test.flat_falloff, test.error, test.error_error, test.offset,
            test.offset_error, test.sky_tilt, test.sky_direction, test.correlation, test.outer_only,
            test.cells_used);
        shadows(test.remaining_dust);
        shadows(test.bright_dust);
    }
    for (const auto& item : report.findings) {
        add(static_cast<int>(item.kind), item.size, item.error, item.direction, item.detail);
    }
    return all;
}

/// Whether two lists of numbers are the same bit for bit, NaN included.
template <typename Values> bool same_bits(const Values& a, const Values& b) {
    using Value = std::remove_cv_t<typename Values::value_type>;
    using Bits = std::conditional_t<sizeof(Value) == 4, std::uint32_t, std::uint64_t>;
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](Value x, Value y) {
        return std::bit_cast<Bits>(x) == std::bit_cast<Bits>(y);
    });
}

} // namespace

TEST_CASE("the header tells the situation", "[illumination]") {
    starbench::ImageMetadata header;
    CHECK(starbench::read_illumination_header(header).situation == IlluminationSituation::light);
    CHECK(starbench::read_illumination_header(header).evidence.empty());

    header.keywords.push_back({"IMAGETYP", std::string("Flat Field"), ""});
    CHECK(starbench::read_illumination_header(header).situation == IlluminationSituation::flat);
    header.keywords.back().value = std::string("Dark Flat");
    CHECK(starbench::read_illumination_header(header).situation == IlluminationSituation::light);

    starbench::ImageMetadata calibrated;
    calibrated.keywords.push_back({"IMAGETYP", std::string("Light Frame"), ""});
    calibrated.keywords.push_back({"HISTORY", std::monostate{}, "Starbench calibrate:"});
    calibrated.keywords.push_back({"HISTORY", std::monostate{}, "subtracted master dark d.fits"});
    starbench::IlluminationHeader read = starbench::read_illumination_header(calibrated);
    CHECK(read.situation == IlluminationSituation::light);
    CHECK(read.offset_removed);
    calibrated.keywords.push_back({"HISTORY", std::monostate{},
                                   "divided by master flat my flat.xisf normalised by the mean"});
    read = starbench::read_illumination_header(calibrated);
    CHECK(read.situation == IlluminationSituation::corrected);
    CHECK(read.flat_file == "my flat.xisf");
    CHECK_FALSE(read.stack);

    starbench::ImageMetadata stack;
    stack.keywords.push_back({"NCOMBINE", std::int64_t{40}, ""});
    read = starbench::read_illumination_header(stack);
    CHECK(read.stack);
    // A stack is a situation of its own (tests/illumination_stack_test.cpp).
    CHECK(read.situation == IlluminationSituation::stack);

    CHECK(starbench::illumination_situation_from_identifier("flat") == IlluminationSituation::flat);
    CHECK_FALSE(starbench::illumination_situation_from_identifier("dark"));
}

TEST_CASE("a master flat gives its falloff, centre and dust", "[illumination]") {
    const Image flat = master_flat();
    const IlluminationReport report = inspect(flat);
    REQUIRE(report.situation == IlluminationSituation::flat);
    REQUIRE(report.judged);
    const starbench::FalloffFit& fit = report.overall.fit;
    REQUIRE(fit.fitted);
    CHECK(within(fit.falloff, corner_falloff(), fit.falloff_error, 0.003));
    CHECK(fit.centre_known);
    CHECK(within(fit.centre_x, falloff_x, fit.centre_x_error, 3.0));
    CHECK(within(fit.centre_y, falloff_y, fit.centre_y_error, 3.0));
    CHECK(fit.tilt < 0.01);
    CHECK(starbench::illumination_strength(fit.falloff) == starbench::IlluminationStrength::marked);

    REQUIRE(report.dust_searched);
    REQUIRE(report.dust.size() == rings.size());
    for (const Ring& ring : rings) {
        const bool found = std::any_of(report.dust.begin(), report.dust.end(), [&](const auto& s) {
            return std::hypot(s.x - ring.x, s.y - ring.y) < 0.5 * ring.radius &&
                   std::abs(s.diameter - 2.0 * ring.radius) < ring.radius &&
                   std::abs(s.depth - ring.depth) < 0.5 * ring.depth;
        });
        CHECK(found);
    }
    CHECK(finding(report, IlluminationFindingKind::flat_level) != nullptr);
    CHECK(finding(report, IlluminationFindingKind::offset_unknown) == nullptr);
    CHECK(finding(report, IlluminationFindingKind::tilt) == nullptr);
    CHECK(report.verdict.find("falloff in the flat") != std::string::npos);

    // The map is per cent of the centre, 100 there and lower towards the corners.
    REQUIRE(report.map.columns == report.grid.columns);
    CHECK(report.map.value_at(0.5 * width, 0.5 * height, width, height) ==
          Catch::Approx(100.0).margin(0.5));
    CHECK(report.map.value_at(1.0, 1.0, width, height) < 90.0);

    // The tiles and profiles are shares of the centre.
    CHECK(report.overall.tiles[4] == Catch::Approx(1.0));
    CHECK(report.overall.tiles[0] < 0.97);
    REQUIRE_FALSE(report.overall.radial.values.empty());
    CHECK(report.overall.radial.values.front() > report.overall.radial.values.back());
    CHECK(report.overall.diagonal_down.values.size() == report.overall.diagonal_up.values.size());
}

TEST_CASE("an uneven light panel shows as a slope of the flat", "[illumination]") {
    Image flat = make_image(
        [](double x, double y) { return 0.5 * falloff(x, y) * (1.0 + 0.04 * (x / width - 0.5)); },
        0.0005, 3);
    set_type(flat, "FLAT");
    const IlluminationReport report = inspect(flat);
    const auto* tilt = finding(report, IlluminationFindingKind::tilt);
    REQUIRE(tilt != nullptr);
    CHECK(tilt->size == Catch::Approx(0.04).margin(0.01));
    CHECK(std::abs(tilt->direction) < 10.0); // towards the right
    // The header does not say that an offset was taken out of this flat.
    CHECK(finding(report, IlluminationFindingKind::offset_unknown) != nullptr);
}

TEST_CASE("the places of a colour filter array fall off on their own", "[illumination]") {
    constexpr std::array<double, 4> strengths{0.22, 0.3, 0.3, 0.38};
    constexpr std::array<double, 4> levels{0.35, 0.5, 0.5, 0.3};
    Image flat = make_image(
        [&](double x, double y) {
            const auto place = static_cast<std::size_t>(static_cast<std::size_t>(y) % 2 * 2 +
                                                        static_cast<std::size_t>(x) % 2);
            return levels[place] * falloff(x, y, strengths[place]);
        },
        0.0005, 5);
    set_type(flat, "Flat Field");
    flat.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    const IlluminationReport report = inspect(flat);
    CHECK(report.layout.find("RGGB") != std::string::npos);
    REQUIRE(report.parts.size() == 4);
    CHECK(report.parts[0].name == "red");
    CHECK(report.parts[3].name == "blue");
    for (std::size_t p = 0; p < 4; ++p) {
        const starbench::FalloffFit& fit = report.parts[p].fit;
        REQUIRE(fit.fitted);
        CHECK(within(fit.falloff, corner_falloff(strengths[p]), fit.falloff_error, 0.004));
        CHECK(report.parts[p].level == Catch::Approx(levels[p] * 0.9).epsilon(0.1));
    }
    const auto* colour = finding(report, IlluminationFindingKind::colour);
    REQUIRE(colour != nullptr);
    CHECK(colour->size > 0.08);

    starbench::IlluminationOptions together;
    together.cfa_places = false;
    CHECK(inspect(flat, together).parts.empty());
}

TEST_CASE("an even light needs no flat for its falloff", "[illumination]") {
    Image image = make_image([](double, double) { return sky; }, light_noise);
    add_stars(image, 11, [](double, double) { return 1.0; });
    add_history(image, "subtracted master dark d.fits");
    const IlluminationReport report = inspect(image);
    REQUIRE(report.judged);
    CHECK(starbench::illumination_strength(report.overall.fit.falloff) ==
          starbench::IlluminationStrength::even);
    CHECK(report.dust.empty());
    CHECK(finding(report, IlluminationFindingKind::tilt) == nullptr);
    CHECK(finding(report, IlluminationFindingKind::centre) == nullptr);
    CHECK(finding(report, IlluminationFindingKind::local_excess) == nullptr);
}

TEST_CASE("corners brighter than the centre are called brighter, by a positive figure",
          "[illumination]") {
    Image image = make_image(
        [](double x, double y) {
            const double r = std::hypot(x - 0.5 * width, y - 0.5 * height) /
                             (0.5 * std::hypot(1.0 * width, 1.0 * height));
            return sky * (1.0 + 0.06 * r * r);
        },
        light_noise);
    add_history(image, "subtracted master dark d.fits");
    starbench::IlluminationOptions options;
    for (const auto situation :
         {starbench::IlluminationSituation::light, starbench::IlluminationSituation::flat}) {
        options.situation = situation;
        const IlluminationReport report = inspect(image, options);
        REQUIRE(report.judged);
        CHECK(report.overall.fit.falloff == Catch::Approx(-0.06).margin(0.01));
        const auto* falloff_finding = finding(report, IlluminationFindingKind::falloff);
        REQUIRE(falloff_finding != nullptr);
        const std::string& sentence = falloff_finding->sentence;
        INFO(sentence);
        CHECK(sentence.find("% brighter than the centre") != std::string::npos);
        CHECK(sentence.find("darker") == std::string::npos);
        CHECK(sentence.find('-') == std::string::npos);
        CHECK(sentence.find("falloff") == std::string::npos);
    }
}

TEST_CASE("a light with a sky gradient: falloff, slope and dust", "[illumination]") {
    Image image = light(0.2);
    add_history(image, "subtracted master dark d.fits");
    const IlluminationReport report = inspect(image);
    REQUIRE(report.judged);
    REQUIRE(report.offset_known);
    const starbench::FalloffFit& fit = report.overall.fit;
    CHECK(within(fit.falloff, corner_falloff(), fit.falloff_error, 0.01));
    // The slope of the sky and a shift of the falloff's centre look alike in a light.
    CHECK(fit.centre_confounded);
    const auto* centre = finding(report, IlluminationFindingKind::centre);
    REQUIRE(centre != nullptr);
    CHECK(centre->detail == 3);
    const auto* tilt = finding(report, IlluminationFindingKind::tilt);
    REQUIRE(tilt != nullptr);
    CHECK(tilt->size == Catch::Approx(0.2).margin(0.04));
    CHECK(std::abs(tilt->direction) < 15.0);
    CHECK(report.dust.size() == rings.size());
}

TEST_CASE("the camera's offset makes the falloff a lower bound", "[illumination]") {
    Image image = light(0.0, bias);
    set_type(image, "Light Frame");
    const IlluminationReport unknown = inspect(image);
    CHECK_FALSE(unknown.offset_known);
    CHECK(finding(unknown, IlluminationFindingKind::offset_unknown) != nullptr);
    CHECK(unknown.overall.fit.falloff < corner_falloff() - 0.02);

    // A master bias given takes it out.
    const Image master_bias = make_image([](double, double) { return bias; }, 0.0, 1);
    starbench::IlluminationOptions options;
    options.offset = &master_bias;
    const IlluminationReport known = inspect(image, options);
    CHECK(known.offset_known);
    CHECK(finding(known, IlluminationFindingKind::offset_unknown) == nullptr);
    const starbench::FalloffFit& fit = known.overall.fit;
    CHECK(within(fit.falloff, corner_falloff(), fit.falloff_error, 0.01));
}

TEST_CASE("an object over the centre keeps the falloff from being judged", "[illumination]") {
    Image image = light(0.0, 0.0, false, [](double x, double y) {
        const double dx = x - 0.5 * width;
        const double dy = y - 0.5 * height;
        return 0.012 * falloff(x, y) * std::exp(-(dx * dx + dy * dy) / (2.0 * 110.0 * 110.0));
    });
    add_history(image, "subtracted master dark d.fits");
    const IlluminationReport report = inspect(image);
    CHECK_FALSE(report.judged);
    CHECK(report.reason == starbench::IlluminationProblem::centre_covered);
    const auto* cannot = finding(report, IlluminationFindingKind::cannot_judge);
    REQUIRE(cannot != nullptr);
    CHECK(cannot->detail == 0);
    CHECK(finding(report, IlluminationFindingKind::falloff) == nullptr);
    CHECK(report.verdict.find("cannot be judged") != std::string::npos);
}

TEST_CASE("a glow in one corner is a brighter patch, not falloff", "[illumination]") {
    Image image = light(0.0, 0.0, false, [](double x, double y) {
        return 0.003 * std::exp(-std::hypot(x - static_cast<double>(width), y) / 60.0);
    });
    add_history(image, "subtracted master dark d.fits");
    const IlluminationReport report = inspect(image);
    REQUIRE(report.judged);
    const auto* excess = finding(report, IlluminationFindingKind::local_excess);
    REQUIRE(excess != nullptr);
    CHECK(excess->detail == 2); // the top right tile
    const starbench::FalloffFit& fit = report.overall.fit;
    CHECK(within(fit.falloff, corner_falloff(), fit.falloff_error, 0.01));
}

TEST_CASE("a right correction gives no finding of an error", "[illumination]") {
    const Image flat = master_flat();
    const Image corrected = divided(light(0.2), flat);
    starbench::IlluminationOptions options;
    options.flat = &flat;
    const IlluminationReport report = inspect(corrected, options);
    REQUIRE(report.situation == IlluminationSituation::corrected);
    REQUIRE(report.correction);
    const starbench::CorrectionTest& test = *report.correction;
    REQUIRE(test.tested);
    REQUIRE(test.judged);
    CHECK(std::abs(test.error) <= std::max(3.0 * test.error_error, 0.002));
    CHECK(finding(report, IlluminationFindingKind::correct) != nullptr);
    CHECK(finding(report, IlluminationFindingKind::over_corrected) == nullptr);
    CHECK(finding(report, IlluminationFindingKind::under_corrected) == nullptr);
    CHECK(finding(report, IlluminationFindingKind::remaining_dust) == nullptr);
    CHECK(starbench::illumination_strength(std::abs(report.overall.fit.falloff)) ==
          starbench::IlluminationStrength::even);
    // The slope of the sky is not an error of the flat.
    CHECK(test.sky_tilt == Catch::Approx(0.2).margin(0.03));
}

TEST_CASE("an offset left in the lights over-corrects them", "[illumination]") {
    const Image flat = master_flat();
    constexpr double left = 0.0015;
    const Image corrected = divided(light(0.0, left), flat);
    starbench::IlluminationOptions options;
    options.flat = &flat;
    const IlluminationReport report = inspect(corrected, options);
    REQUIRE(report.correction);
    const starbench::CorrectionTest& test = *report.correction;
    REQUIRE(test.judged);
    CHECK(test.error > 0.0);
    CHECK(test.offset == Catch::Approx(left).epsilon(0.15));
    const auto* over = finding(report, IlluminationFindingKind::over_corrected);
    REQUIRE(over != nullptr);
    CHECK(over->size >= starbench::illumination_correction_error);
    CHECK(finding(report, IlluminationFindingKind::correct) == nullptr);
}

TEST_CASE("an offset left in the flat under-corrects", "[illumination]") {
    const Image with_offset = master_flat(0.5, 0.03);
    const Image corrected = divided(light(), with_offset);
    starbench::IlluminationOptions options;
    options.flat = &with_offset;
    const IlluminationReport report = inspect(corrected, options);
    REQUIRE(report.correction);
    const starbench::CorrectionTest& test = *report.correction;
    REQUIRE(test.judged);
    // Fitted against the flat it was divided by, the image follows the true falloff: the flat's
    // offset made it too shallow, so the dim parts stay too dark.
    CHECK(test.error < 0.0);
    CHECK(finding(report, IlluminationFindingKind::under_corrected) != nullptr);
}

TEST_CASE("a flat of the wrong shape under-corrects", "[illumination]") {
    Image shallow = make_image(
        [](double x, double y) { return 0.5 * std::pow(falloff(x, y), 0.85) * dust(x, y); }, 0.0005,
        3);
    const Image corrected = divided(light(), shallow);
    starbench::IlluminationOptions options;
    options.flat = &shallow;
    const IlluminationReport report = inspect(corrected, options);
    REQUIRE(report.correction);
    REQUIRE(report.correction->judged);
    CHECK(report.correction->error < -0.01);
    CHECK(finding(report, IlluminationFindingKind::under_corrected) != nullptr);
}

TEST_CASE("dust that moved shows bright where the flat had it", "[illumination]") {
    const Image flat = master_flat();
    const Image clean = divided(light(0.0, 0.0, false), flat);
    starbench::IlluminationOptions options;
    options.flat = &flat;
    const IlluminationReport report = inspect(clean, options);
    REQUIRE(report.correction);
    CHECK(report.correction->bright_dust.size() == rings.size());
    CHECK(finding(report, IlluminationFindingKind::remaining_dust) != nullptr);
}

TEST_CASE("the correction test says when it cannot judge", "[illumination]") {
    const Image flat = master_flat();
    const Image corrected = divided(light(), flat);
    starbench::IlluminationOptions options;

    SECTION("no flat") {
        const IlluminationReport report = inspect(corrected, options);
        CHECK_FALSE(report.correction);
        // The header names the flat: the verdict asks for it.
        CHECK(report.verdict.find("flat.fits") != std::string::npos);
    }
    SECTION("a flat of another size") {
        const Image other = make_image([](double, double) { return 0.5; }, 0.0, 1, 700, 480);
        options.flat = &other;
        const IlluminationReport report = inspect(corrected, options);
        REQUIRE(report.correction);
        CHECK_FALSE(report.correction->tested);
        CHECK(report.correction->reason == starbench::CorrectionProblem::size);
        const auto* cannot = finding(report, IlluminationFindingKind::cannot_judge);
        REQUIRE(cannot != nullptr);
        CHECK(cannot->detail == 1);
        // The figures that do not need the flat are still there.
        CHECK(finding(report, IlluminationFindingKind::falloff) != nullptr);
    }
    SECTION("a flat without falloff") {
        const Image even = make_image([](double, double) { return 0.5; }, 0.0005, 1);
        options.flat = &even;
        const IlluminationReport report = inspect(corrected, options);
        REQUIRE(report.correction);
        CHECK_FALSE(report.correction->judged);
        CHECK(report.correction->reason == starbench::CorrectionProblem::weak_flat);
        CHECK(finding(report, IlluminationFindingKind::over_corrected) == nullptr);
        CHECK(finding(report, IlluminationFindingKind::under_corrected) == nullptr);
    }
    SECTION("a flat shaped like a slope") {
        const Image ramp =
            make_image([](double x, double) { return 0.5 * (0.85 + 0.3 * x / width); }, 0.0005, 1);
        options.flat = &ramp;
        const IlluminationReport report = inspect(corrected, options);
        REQUIRE(report.correction);
        CHECK_FALSE(report.correction->judged);
        CHECK(report.correction->reason == starbench::CorrectionProblem::degenerate);
    }
}

TEST_CASE("The map estimates the error with and without a measured centre cell", "[illumination]") {
    const bool missing = GENERATE(false, true);
    for (const auto& [across, side] : {std::pair{16U, 272U}, {17U, 272U}, {17U, 273U}}) {
        CAPTURE(across, side, missing);
        const Image image = make_image(
            [&](double x, double y) {
                if (missing && std::abs(x - 136) < 24 && std::abs(y - 136) < 24) {
                    return std::numeric_limits<double>::quiet_NaN();
                }
                return 0.5 + x * 0.0001;
            },
            0.005, 7, side, side);
        starbench::IlluminationOptions options;
        options.cells = across;
        options.tolerance = 10.0;
        options.dust = false;
        const auto report = inspect(image, options);
        REQUIRE(report.map.columns == across);
        REQUIRE(report.map.rows == across);
        const std::size_t index = (across / 2) * across + across / 2;
        REQUIRE(std::isfinite(report.overall.cells[index]) == !missing);
        CHECK(report.map.scatter > 0.0);
        CHECK(report.map.scatter < (report.map.maximum - report.map.minimum) / 10.0);

        // Independent check by fitting one unit impulse per measurement in the forward
        // direction. The even grid has four equally weighted nodes at the centre.
        const auto& part = report.overall;
        starbench::detail::SurfaceGrid grid;
        for (double x : report.grid.x) {
            grid.x.push_back(x / (static_cast<double>(side) / across));
        }
        grid.y = grid.x;
        const double root = 0.25 * static_cast<double>(across) / (2 * std::numbers::pi);
        const double lambda = root * root * root * root;
        const auto centre = [across, side](const auto& values) {
            if (side == 273) {
                // The image centre is half a pixel past the middle node on both axes.
                constexpr double t = 0.5 / 16.0;
                return (1.0 - t) * ((1.0 - t) * values[144] + t * values[145]) +
                       t * ((1.0 - t) * values[161] + t * values[162]);
            }
            if (across == 17) {
                return values[144];
            }
            return 0.25 * ((values[119] + values[120]) + (values[135] + values[136]));
        };
        std::vector<double> weights(part.cells.size());
        std::vector<double> residuals;
        for (std::size_t i = 0; i < weights.size(); ++i) {
            if (std::isfinite(part.cells[i])) {
                weights[i] = part.objects[i] ? 0.001 : 1.0;
                if (!part.objects[i]) {
                    residuals.push_back(part.cells[i] - part.background[i]);
                }
            }
        }
        const double middle = starbench::detail::median_value(residuals);
        for (double& value : residuals) {
            value = std::abs(value - middle);
        }
        const double scatter =
            starbench::mad_to_standard_deviation * starbench::detail::median_value(residuals);
        std::vector<double> impulse(weights.size());
        if (!missing) {
            // The original estimate (fb20857) uses the selected cell's own response.
            impulse[index] = 1.0;
            const auto response = starbench::detail::smooth_surface(impulse, weights, grid, lambda);
            REQUIRE(response);
            const double weight = std::clamp((*response)[index] * weights[index], 0.0, 1.0);
            CHECK(report.map.scatter ==
                  100.0 * scatter / centre(part.background) * std::sqrt(weight));
            continue;
        }
        double variance = 0;
        for (std::size_t i = 0; i < weights.size(); ++i) {
            impulse[i] = 1.0;
            const auto response = starbench::detail::smooth_surface(impulse, weights, grid, lambda);
            REQUIRE(response);
            variance += std::pow(centre(*response), 2);
            impulse[i] = 0.0;
        }
        CHECK(report.map.scatter ==
              Catch::Approx(100.0 * scatter * std::sqrt(variance) / centre(part.background))
                  .epsilon(1e-10));
    }
}

TEST_CASE("Flattening needs a positive finite background at the centre", "[illumination]") {
    const Image image(3, 3, 1);
    IlluminationReport report;
    report.width = report.height = 3;
    report.grid.columns = report.grid.rows = 3;
    report.grid.x = report.grid.y = {0.5, 1.5, 2.5};
    for (const double value : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN()}) {
        CAPTURE(value);
        report.overall.background.assign(9, value);
        CHECK_THROWS_AS(starbench::illumination_flattened(image, report), starbench::ProcessError);
        report.overall.background.assign(9, 1.0);
        report.overall.background.front() = value;
        std::string warning;
        starbench::ExecutionContext context;
        context.cautions = [&](std::string_view text) { warning = text; };
        const auto result = starbench::illumination_flattened(image, report, nullptr, context);
        CHECK(std::isnan(result.plane(0).front()));
        CHECK_FALSE(warning.empty());
        CHECK_NOTHROW(starbench::illumination_background(report));
    }
}

TEST_CASE("Flattening counts affected pixels once across channels", "[illumination]") {
    Image image(4, 4, 3);
    std::fill(image.samples().begin(), image.samples().end(), 2.0F);
    IlluminationReport report;
    report.width = report.height = 4;
    report.grid.columns = report.grid.rows = 4;
    report.grid.x = report.grid.y = {0.5, 1.5, 2.5, 3.5};
    report.parts.resize(3);
    for (auto& part : report.parts) {
        part.background.assign(16, 1.0);
    }
    report.parts[0].background[0] = report.parts[1].background[0] = -1.0;
    report.parts[0].background[1] = report.parts[1].background[4] = -1.0;
    std::string warning;
    starbench::ExecutionContext context;
    context.cautions = [&](std::string_view text) { warning = text; };
    const auto result = starbench::illumination_flattened(image, report, nullptr, context);
    CHECK(warning.find("3 pixels") != std::string::npos);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < 16; ++i) {
            if (report.parts[c].background[i] < 0) {
                CHECK(std::isnan(result.plane(c)[i]));
            } else {
                CHECK(result.plane(c)[i] == 2.0F);
            }
        }
    }
}

TEST_CASE("the smooth background and the flattened image", "[illumination]") {
    const Image flat = master_flat();
    starbench::IlluminationOptions options;
    options.dust = false;
    const IlluminationReport report = inspect(flat, options);
    CHECK_FALSE(report.dust_searched);
    const Image background = starbench::illumination_background(report);
    REQUIRE(background.width() == width);
    REQUIRE(background.height() == height);
    const Image flattened = starbench::illumination_flattened(flat, report, nullptr);
    REQUIRE(flattened.width() == width);
    // The flattened flat is level: its corners and its centre agree within a per cent.
    const auto samples = flattened.plane(0);
    const auto at = [&](std::size_t x, std::size_t y) {
        double sum = 0.0;
        for (std::size_t dy = 0; dy < 10; ++dy) {
            for (std::size_t dx = 0; dx < 10; ++dx) {
                sum += samples[(y + dy) * width + x + dx];
            }
        }
        return sum / 100.0;
    };
    const double centre = at(width / 2 - 5, height / 2 - 5);
    CHECK(at(5, 5) == Catch::Approx(centre).epsilon(0.01));
    CHECK(at(width - 15, height - 15) == Catch::Approx(centre).epsilon(0.01));
}

TEST_CASE("the report and its images do not depend on the number of threads", "[illumination]") {
    // Both ways to measure: a light with stars, a slope and dust, divided by its flat and tested
    // against it, and the four places of a colour filter array.
    const Image flat = master_flat();
    const Image corrected = divided(light(0.2, 0.002), flat);
    Image mosaic = light(0.1);
    mosaic.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    for (const bool against_flat : {true, false}) {
        CAPTURE(against_flat);
        const Image& image = against_flat ? corrected : mosaic;
        starbench::IlluminationOptions options;
        options.flat = against_flat ? &flat : nullptr;
        const auto measure = [&](unsigned threads) {
            starbench::ExecutionContext context;
            context.thread_limit = threads;
            IlluminationReport report =
                starbench::inspect_illumination(image, image.metadata(), options, context);
            Image background = starbench::illumination_background(report, context);
            Image flattened = starbench::illumination_flattened(image, report, nullptr, context);
            return std::tuple{std::move(report), std::move(background), std::move(flattened)};
        };
        const auto [one, one_background, one_flattened] = measure(1);
        CHECK(one.judged);
        CHECK(one.correction.has_value() == against_flat);
        CHECK(one.parts.empty() == against_flat);
        // 0: every processor of the computer.
        for (const unsigned threads : {2U, 5U, 0U}) {
            CAPTURE(threads);
            const auto [many, many_background, many_flattened] = measure(threads);
            CHECK(same_bits(figures(one), figures(many)));
            CHECK(one.verdict == many.verdict);
            CHECK(same_bits(one_background.samples(), many_background.samples()));
            CHECK(same_bits(one_flattened.samples(), many_flattened.samples()));
        }
    }
}

TEST_CASE("a small image and a cancelled measurement", "[illumination]") {
    const Image tiny = make_image([](double, double) { return 0.1; }, 0.001, 1, 20, 12);
    const IlluminationReport report = inspect(tiny);
    CHECK_FALSE(report.judged);
    CHECK(report.reason == starbench::IlluminationProblem::too_small);
    CHECK_FALSE(report.verdict.empty());

    const Image flat = master_flat();
    std::atomic<bool> cancel{true};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::inspect_illumination(flat, flat.metadata(), {}, context),
                    starbench::ProcessCancelled);
}
