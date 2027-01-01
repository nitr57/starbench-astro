// SPDX-License-Identifier: GPL-3.0-or-later

// The options of the Calibration process (starbench/calibration.h) on synthetic raw frames of
// known truth: a bias with a column pattern, dark current with hot pixels, a flat with
// vignetting and, for a colour sensor, unequal greens, and a sky of known level. The truth is
// recovered for each option; pedestals of inputs and results, data numbers, empty frames, the
// bias subtracted twice, the noise keywords, the CFA pattern from each source, the output sample
// formats and the independence of the batch size and threads are checked.

#include "frame_test_support.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/colour_filter_array.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/psf_signal.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::CalibratedFrame;
using starbench::CalibrationMasters;
using starbench::CalibrationOptions;
using starbench::CalibrationOutput;
using starbench::CfaPattern;
using starbench::CfaSource;
using starbench::FlatNormalisation;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ImageFileInfo;
using starbench::InputPedestal;
using starbench::OutputPedestal;
using starbench::ProcessError;
using starbench::RowOrder;
using starbench::SampleFormat;

namespace {

constexpr std::size_t width = 64;
constexpr std::size_t height = 48;

// The sensor and the sky. Colours of a CFA sensor follow RGGB from the top left pixel.
struct Scene {
    bool cfa = false;

    [[nodiscard]] static std::size_t place(std::size_t x, std::size_t y) {
        return (y % 2) * 2 + x % 2;
    }
    [[nodiscard]] static double bias(std::size_t x, std::size_t y) {
        return 0.03 + 0.0004 * static_cast<double>(x % 7) + 0.0002 * static_cast<double>(y % 3);
    }
    [[nodiscard]] static bool hot(std::size_t x, std::size_t y) {
        return (x * 7 + y * 13) % 97 == 0;
    }
    // Dark current per second.
    [[nodiscard]] static double dark_rate(std::size_t x, std::size_t y) {
        return hot(x, y) ? 2e-3 : 2e-5;
    }
    [[nodiscard]] double flat(std::size_t x, std::size_t y) const {
        const double dx = (static_cast<double>(x) - 31.5) / 32.0;
        const double dy = (static_cast<double>(y) - 23.5) / 32.0;
        const double vignetting = 1.0 - 0.3 * (dx * dx + dy * dy);
        if (!cfa) {
            return vignetting;
        }
        // Red, the two greens unequal, blue.
        constexpr std::array<double, 4> response{0.5, 0.84, 0.80, 0.6};
        return vignetting * response.at(place(x, y));
    }
    [[nodiscard]] double sky(std::size_t x, std::size_t y) const {
        if (!cfa) {
            return 0.1;
        }
        constexpr std::array<double, 4> level{0.08, 0.1, 0.1, 0.06};
        return level.at(place(x, y));
    }
    // A raw frame of exposure t with the sky times light, and Gaussian noise.
    [[nodiscard]] Image raw(double t, double light, double noise, unsigned seed) const {
        std::mt19937 random(seed);
        std::normal_distribution<double> gauss(0.0, 1.0);
        Image image(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double value = bias(x, y) + dark_rate(x, y) * t +
                                     light * sky(x, y) * flat(x, y) + noise * gauss(random);
                image.at(x, y) = static_cast<float>(value);
            }
        }
        starbench::test::set_keyword(image, "EXPTIME", t);
        if (cfa) {
            image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        }
        return image;
    }
    [[nodiscard]] Image of(const std::function<double(std::size_t, std::size_t)>& value) const {
        Image image(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y) = static_cast<float>(value(x, y));
            }
        }
        if (cfa) {
            image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        }
        return image;
    }
};

struct Masters {
    std::filesystem::path bias;
    std::filesystem::path dark;      // 120 s, with the bias
    std::filesystem::path dark_long; // 240 s, with the bias
    std::filesystem::path flat;      // free of bias and dark: 0.5 x flat
    std::filesystem::path flat_raw;  // 0.5 x flat plus the flat-dark
    std::filesystem::path flat_dark; // bias plus 1 s of dark current
};

Masters write_masters(const Scene& scene, const std::filesystem::path& directory) {
    Masters masters;
    masters.bias = starbench::test::save_frame(scene.of(&Scene::bias), directory / "bias.fits");
    Image dark = scene.of([](std::size_t x, std::size_t y) {
        return Scene::bias(x, y) + Scene::dark_rate(x, y) * 120.0;
    });
    starbench::test::set_keyword(dark, "EXPTIME", 120.0);
    masters.dark = starbench::test::save_frame(dark, directory / "dark.fits");
    Image dark_long = scene.of([](std::size_t x, std::size_t y) {
        return Scene::bias(x, y) + Scene::dark_rate(x, y) * 240.0;
    });
    starbench::test::set_keyword(dark_long, "EXPTIME", 240.0);
    masters.dark_long = starbench::test::save_frame(dark_long, directory / "dark_long.fits");
    masters.flat = starbench::test::save_frame(
        scene.of([&](std::size_t x, std::size_t y) { return 0.5 * scene.flat(x, y); }),
        directory / "flat.fits");
    const auto flat_dark_level = [](std::size_t x, std::size_t y) {
        return Scene::bias(x, y) + Scene::dark_rate(x, y);
    };
    masters.flat_raw = starbench::test::save_frame(scene.of([&](std::size_t x, std::size_t y) {
        return 0.5 * scene.flat(x, y) + flat_dark_level(x, y);
    }),
                                                   directory / "flat_raw.fits");
    masters.flat_dark =
        starbench::test::save_frame(scene.of(flat_dark_level), directory / "flat_dark.fits");
    return masters;
}

// The group of the flat's means a pixel belongs to.
std::size_t group_of(FlatNormalisation normalisation, std::size_t x, std::size_t y) {
    const std::size_t place = Scene::place(x, y);
    if (normalisation == FlatNormalisation::per_cfa_site) {
        return place;
    }
    if (normalisation == FlatNormalisation::per_cfa_colour) {
        return place == 0 ? 0 : place == 3 ? 2 : 1;
    }
    return 0;
}

// Checks that a calibrated noiseless light is the sky times the flat's mean of its group (the
// master flat being half the flat): bias, dark current, hot pixels and vignetting are gone.
void check_truth(const Image& result, const Scene& scene, const CalibrationMasters& masters,
                 double light, double tolerance) {
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double mean =
                masters.flat_means().at(group_of(masters.flat_normalisation(), x, y)) / 0.5;
            const double truth = light * scene.sky(x, y) * mean;
            CHECK_THAT(result.at(x, y), WithinAbs(truth, tolerance));
        }
    }
}

const HeaderKeyword* find_keyword(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

bool has_history(const Image& image, const std::string& text) {
    return std::any_of(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                       [&](const HeaderKeyword& keyword) {
                           return keyword.name == "HISTORY" &&
                                  keyword.comment.find(text) != std::string::npos;
                       });
}

bool any_contains(const std::vector<std::string>& texts, const std::string& part) {
    return std::any_of(texts.begin(), texts.end(), [&](const std::string& text) {
        return text.find(part) != std::string::npos;
    });
}

void add_keyword(Image& image, const std::string& name, starbench::HeaderValue value,
                 const std::string& comment = {}) {
    image.metadata().keywords.push_back({name, std::move(value), comment});
}

// Adds a value to every sample.
Image shifted(Image image, double value) {
    for (float& sample : image.samples()) {
        sample = static_cast<float>(static_cast<double>(sample) + value);
    }
    return image;
}

Image scaled(Image image, double factor) {
    for (float& sample : image.samples()) {
        sample = static_cast<float>(static_cast<double>(sample) * factor);
    }
    return image;
}

double largest_difference(const Image& a, const Image& b) {
    double largest = 0.0;
    for (std::size_t i = 0; i < a.samples().size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(a.samples()[i]) -
                                             static_cast<double>(b.samples()[i])));
    }
    return largest;
}

} // namespace

// --- The truth for each option ----------------------------------------------------------------

TEST_CASE("Calibration recovers the truth with each combination of masters", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_truth_mono");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    const Image light = scene.raw(120.0, 1.0, 0.0, 1);

    CalibrationOptions options;
    options.master_flat = paths.flat;
    options.measure_noise = false;
    // The formulas with the dark as it is or scaled by the exposures; the optimised factor of the
    // noiseless scene is tested in "Dark optimisation recovers a known factor".
    options.dark_scaling = starbench::DarkScaling::none;
    const auto calibrate = [&](const CalibrationOptions& chosen) {
        const CalibrationMasters masters(chosen);
        Image image = light;
        const auto report = masters.calibrate(image, "light");
        check_truth(image, scene, masters, 1.0, 2e-6);
        return report;
    };
    SECTION("a dark that contains the bias") {
        options.master_dark = paths.dark;
        CHECK(calibrate(options).dark_scale == 1.0);
    }
    SECTION("bias and a dark of twice the exposure, scaled") {
        options.master_bias = paths.bias;
        options.master_dark = paths.dark_long;
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        CHECK(calibrate(options).dark_scale == 0.5);
    }
    SECTION("DARKTIME comes before EXPTIME") {
        options.master_bias = paths.bias;
        options.master_dark = paths.dark;
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        Image dark = starbench::load_image(paths.dark_long);
        starbench::test::set_keyword(dark, "EXPTIME", 60.0);
        starbench::test::set_keyword(dark, "DARKTIME", 240.0);
        options.master_dark = starbench::test::save_frame(dark, directory / "darktime.fits");
        const CalibrationMasters masters(options);
        Image image = light;
        const auto report = masters.calibrate(image, "light");
        CHECK(report.dark_scale == 0.5);
        check_truth(image, scene, masters, 1.0, 2e-6);
        CHECK(has_history(image, "scaled by 0.5 (dark times)"));
    }
    SECTION("a dark of the dark current only, and the bias") {
        options.master_bias = paths.bias;
        const Image dark = starbench::load_image(paths.dark);
        const Image bias = starbench::load_image(paths.bias);
        Image current = dark;
        for (std::size_t i = 0; i < current.samples().size(); ++i) {
            current.samples()[i] = static_cast<float>(static_cast<double>(dark.samples()[i]) -
                                                      static_cast<double>(bias.samples()[i]));
        }
        options.master_dark = starbench::test::save_frame(current, directory / "current.fits");
        options.dark_includes_bias = false;
        const CalibrationMasters masters(options);
        CHECK(masters.warnings().empty());
        Image image = light;
        static_cast<void>(masters.calibrate(image, "light"));
        check_truth(image, scene, masters, 1.0, 3e-6);
    }
    SECTION("a raw flat with its flat-dark") {
        options.master_dark = paths.dark;
        options.master_flat = paths.flat_raw;
        options.master_flat_dark = paths.flat_dark;
        const CalibrationMasters masters(options);
        Image image = light;
        static_cast<void>(masters.calibrate(image, "light"));
        check_truth(image, scene, masters, 1.0, 2e-6);
        CHECK(has_history(image, "master flat-dark flat_dark.fits subtracted"));
        // The same means as the flat that was calibrated when it was made.
        CalibrationOptions calibrated = options;
        calibrated.master_flat = paths.flat;
        calibrated.master_flat_dark.reset();
        CHECK_THAT(masters.flat_means()[0],
                   WithinRel(CalibrationMasters(calibrated).flat_means()[0], 1e-5));
    }
    SECTION("a flat-dark needs a flat") {
        options.master_flat.reset();
        options.master_dark = paths.dark;
        options.master_flat_dark = paths.flat_dark;
        CHECK_THROWS_AS(CalibrationMasters(options), starbench::ParameterError);
    }
}

TEST_CASE("Calibration of a CFA sensor with unequal greens, per colour, site and channel",
          "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_truth_cfa");
    Scene scene;
    scene.cfa = true;
    const Masters paths = write_masters(scene, directory);
    const Image light = scene.raw(120.0, 1.0, 0.0, 2);
    CalibrationOptions options;
    options.master_dark = paths.dark;
    options.master_flat = paths.flat;
    options.measure_noise = false;

    SECTION("automatic: per CFA colour, the greens pooled") {
        const CalibrationMasters masters(options);
        REQUIRE(masters.flat_normalisation() == FlatNormalisation::per_cfa_colour);
        REQUIRE(masters.flat_means().size() == 3);
        REQUIRE(masters.flat_cfa_pattern());
        CHECK(masters.flat_cfa_pattern()->text() == "RGGB");
        Image image = light;
        const auto report = masters.calibrate(image, "light");
        REQUIRE(report.cfa_pattern);
        CHECK(report.cfa_pattern->text() == "RGGB");
        check_truth(image, scene, masters, 1.0, 2e-6);
        // The difference of sensitivity of the greens that the flat recorded is gone: both
        // greens of a cell give the green sky times one mean.
        for (std::size_t y = 0; y < height; y += 2) {
            for (std::size_t x = 0; x < width; x += 2) {
                CHECK_THAT(image.at(x + 1, y), WithinRel(double{image.at(x, y + 1)}, 1e-5));
            }
        }
        CHECK(has_history(image, "normalised per_cfa_colour"));
        CHECK(has_history(image, "flat means: red"));
    }
    SECTION("per CFA site: the greens keep their difference") {
        options.flat_normalisation = FlatNormalisation::per_cfa_site;
        const CalibrationMasters masters(options);
        REQUIRE(masters.flat_means().size() == 4);
        Image image = light;
        static_cast<void>(masters.calibrate(image, "light"));
        check_truth(image, scene, masters, 1.0, 2e-6);
        CHECK_THAT(masters.flat_means()[1] / masters.flat_means()[2], WithinRel(0.84 / 0.80, 1e-3));
        CHECK_THAT(double{image.at(1, 0)} / double{image.at(0, 1)}, WithinRel(0.84 / 0.80, 1e-3));
    }
    SECTION("per channel: one mean for every colour") {
        options.flat_normalisation = FlatNormalisation::per_channel;
        const CalibrationMasters masters(options);
        REQUIRE(masters.flat_means().size() == 1);
        Image image = light;
        static_cast<void>(masters.calibrate(image, "light"));
        check_truth(image, scene, masters, 1.0, 2e-6);
    }
    SECTION("without a pattern automatic is per channel; per colour needs one") {
        Image flat = starbench::load_image(paths.flat);
        std::erase_if(flat.metadata().keywords,
                      [](const HeaderKeyword& keyword) { return keyword.name == "BAYERPAT"; });
        options.master_flat = starbench::test::save_frame(flat, directory / "plain.fits");
        CHECK(CalibrationMasters(options).flat_normalisation() == FlatNormalisation::per_channel);
        options.flat_normalisation = FlatNormalisation::per_cfa_colour;
        CHECK_THROWS_WITH(CalibrationMasters(options), ContainsSubstring("Bayer pattern"));
        // A BAYERPAT that is not a Bayer pattern of 2 x 2 gives the four sites.
        add_keyword(flat, "BAYERPAT", std::string("CYGM"));
        options.master_flat = starbench::test::save_frame(flat, directory / "cygm.fits");
        options.flat_normalisation = FlatNormalisation::automatic;
        CHECK(CalibrationMasters(options).flat_normalisation() == FlatNormalisation::per_cfa_site);
    }
    SECTION("a light of another pattern is a warning") {
        Image other = light;
        add_keyword(other, "XBAYROFF", std::int64_t{1});
        const auto report = CalibrationMasters(options).calibrate(other, "light");
        CHECK(any_contains(report.warnings, "its CFA pattern (GRBG) differs from that of the "
                                            "master flat (RGGB)"));
        // The result records the pattern from its top left pixel.
        const auto* bayer = find_keyword(other, "BAYERPAT");
        REQUIRE(bayer != nullptr);
        CHECK(bayer->value == starbench::HeaderValue{std::string("GRBG")});
        CHECK(find_keyword(other, "XBAYROFF") == nullptr);
    }
}

TEST_CASE("The flat is scaled by its trimmed mean", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_trimmed_mean");
    // 100 samples: 1 to 99 and one of 1000, shuffled; the trimmed mean leaves out 5 at each end.
    std::vector<float> values;
    for (int v = 1; v <= 99; ++v) {
        values.push_back(static_cast<float>(v) / 1000.0F);
    }
    values.push_back(1.0F);
    std::mt19937 random(3);
    std::shuffle(values.begin(), values.end(), random);
    Image flat(10, 10, 1);
    std::copy(values.begin(), values.end(), flat.samples().begin());
    CalibrationOptions options;
    options.master_flat = starbench::test::save_frame(flat, directory / "flat.fits");
    CHECK_THAT(CalibrationMasters(options).flat_means()[0], WithinRel(0.0505, 1e-6));
    options.flat_trim = 0.0;
    CHECK_THAT(CalibrationMasters(options).flat_means()[0], WithinRel(0.0595, 1e-6));
    options.flat_trim = 0.25;
    CHECK_THAT(CalibrationMasters(options).flat_means()[0], WithinRel(0.0505, 1e-6));
    options.flat_trim = 0.5;
    CHECK_THROWS_AS(CalibrationMasters(options), starbench::ParameterError);
}

// --- Pedestals --------------------------------------------------------------------------------

TEST_CASE("Input pedestals are taken off every input, masters included", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_input_pedestal");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    const Image light = scene.raw(120.0, 1.0, 0.0, 4);
    CalibrationOptions options;
    options.master_bias = paths.bias;
    options.master_dark = paths.dark_long;
    options.dark_scaling = starbench::DarkScaling::exposure_time;
    options.master_flat = paths.flat;
    options.measure_noise = false;
    Image reference = light;
    static_cast<void>(CalibrationMasters(options).calibrate(reference, "light"));

    // Every input stored with a pedestal of 100 data numbers, written with either sign.
    const double dn = 100.0 / 65535.0;
    const auto with_pedestal = [&](const std::filesystem::path& path, const std::string& name,
                                   starbench::HeaderValue value, const std::string& keyword) {
        Image image = shifted(starbench::load_image(path), dn);
        add_keyword(image, keyword, std::move(value));
        return starbench::test::save_frame(image, directory / name);
    };
    SECTION("from PEDESTAL, absolute values in data numbers") {
        options.master_bias = with_pedestal(paths.bias, "pb.fits", std::int64_t{100}, "PEDESTAL");
        options.master_dark = with_pedestal(paths.dark_long, "pd.fits", -100.0, "PEDESTAL");
        options.master_flat = with_pedestal(paths.flat, "pf.fits", std::string("100"), "PEDESTAL");
        Image image = shifted(light, dn);
        add_keyword(image, "PEDESTAL", std::int64_t{-100});
        const auto report = CalibrationMasters(options).calibrate(image, "light");
        CHECK(report.input_pedestal == 100.0);
        CHECK(largest_difference(image, reference) < 2e-6);
        CHECK(find_keyword(image, "PEDESTAL") == nullptr);
        CHECK(has_history(image, "subtracted input pedestal 100 DN (PEDESTAL)"));
        CHECK(has_history(image, "master bias pb.fits: input pedestal 100 DN (PEDESTAL) "
                                 "subtracted"));
    }
    SECTION("from another keyword") {
        options.input_pedestal_keyword = "BLKLEVEL";
        options.master_bias = with_pedestal(paths.bias, "kb.fits", 100.0, "BLKLEVEL");
        options.master_dark = with_pedestal(paths.dark_long, "kd.fits", 100.0, "BLKLEVEL");
        options.master_flat = with_pedestal(paths.flat, "kf.fits", 100.0, "BLKLEVEL");
        Image image = shifted(light, dn);
        add_keyword(image, "BLKLEVEL", 100.0);
        add_keyword(image, "PEDESTAL", 5000.0); // not the one asked for
        static_cast<void>(CalibrationMasters(options).calibrate(image, "light"));
        CHECK(largest_difference(image, reference) < 2e-6);
    }
    SECTION("a literal value from every input") {
        options.input_pedestal = InputPedestal::literal;
        options.input_pedestal_value = 100.0;
        options.master_bias = starbench::test::save_frame(
            shifted(starbench::load_image(paths.bias), dn), directory / "lb.fits");
        options.master_dark = starbench::test::save_frame(
            shifted(starbench::load_image(paths.dark_long), dn), directory / "ld.fits");
        options.master_flat = starbench::test::save_frame(
            shifted(starbench::load_image(paths.flat), dn), directory / "lf.fits");
        Image image = shifted(light, dn);
        static_cast<void>(CalibrationMasters(options).calibrate(image, "light"));
        CHECK(largest_difference(image, reference) < 2e-6);
    }
    SECTION("none") {
        options.input_pedestal = InputPedestal::none;
        Image image = light;
        add_keyword(image, "PEDESTAL", 100.0);
        static_cast<void>(CalibrationMasters(options).calibrate(image, "light"));
        CHECK(largest_difference(image, reference) == 0.0);
    }
}

TEST_CASE("Output pedestals in data numbers make a round trip, old files too", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_pedestal_round_trip");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    const Image light = scene.raw(120.0, 0.05, 0.003, 5);
    CalibrationOptions options;
    options.clip = false;
    options.master_dark = paths.dark;
    options.measure_noise = false;
    Image plain = light;
    static_cast<void>(CalibrationMasters(options).calibrate(plain, "light"));

    options.output_pedestal = 500.0;
    Image with = light;
    const auto report = CalibrationMasters(options).calibrate(with, "light");
    CHECK(report.output_pedestal == 500.0);
    const auto* pedestal = find_keyword(with, "PEDESTAL");
    REQUIRE(pedestal != nullptr);
    CHECK(pedestal->value == starbench::HeaderValue{std::int64_t{500}});
    CHECK(largest_difference(with, shifted(plain, 500.0 / 65535.0)) < 1e-7);

    // Read back as an input, the pedestal comes off again (a calibration without masters).
    const auto saved = starbench::test::save_frame(with, directory / "with.fits");
    CalibrationOptions again;
    again.clip = false;
    again.measure_noise = false;
    Image back = starbench::load_image(saved);
    const auto back_report = CalibrationMasters(again).calibrate(back, "with");
    CHECK(back_report.input_pedestal == 500.0);
    CHECK(largest_difference(back, plain) < 1e-7);
    CHECK(find_keyword(back, "PEDESTAL") == nullptr);

    // A file of an earlier version: PEDESTAL in units of the samples, which its comment says.
    Image old = shifted(plain, 0.0076);
    add_keyword(old, "PEDESTAL", 0.0076,
                "added after calibration, in units of the samples (0 to 1)");
    const auto old_report = CalibrationMasters(again).calibrate(old, "old");
    CHECK_THAT(old_report.input_pedestal, WithinRel(0.0076 * 65535.0, 1e-9));
    CHECK(largest_difference(old, plain) < 1e-7);
    CHECK(has_history(old, "recorded in units of the samples"));

    // Without that comment a PEDESTAL is in data numbers, also below 1.
    Image fraction = shifted(plain, 0.5 / 65535.0);
    add_keyword(fraction, "PEDESTAL", 0.5, "");
    const auto fraction_report = CalibrationMasters(again).calibrate(fraction, "fraction");
    CHECK(fraction_report.input_pedestal == 0.5);
    CHECK(largest_difference(fraction, plain) < 1e-7);
    CHECK_FALSE(has_history(fraction, "recorded in units of the samples"));

    // With the keyword twice, the first without a number: the unit is that of the one whose
    // value counts, whatever the comment of the other says.
    const std::string old_comment = "added after calibration, in units of the samples (0 to 1)";
    Image numbers = shifted(plain, 100.0 / 65535.0);
    add_keyword(numbers, "PEDESTAL", std::string(), old_comment);
    add_keyword(numbers, "PEDESTAL", std::int64_t{100}, "in data numbers");
    const auto numbers_report = CalibrationMasters(again).calibrate(numbers, "numbers");
    CHECK(numbers_report.input_pedestal == 100.0);
    CHECK(largest_difference(numbers, plain) < 1e-7);
    Image samples = shifted(plain, 0.0076);
    add_keyword(samples, "PEDESTAL", std::string(), "in data numbers");
    add_keyword(samples, "PEDESTAL", 0.0076, old_comment);
    const auto samples_report = CalibrationMasters(again).calibrate(samples, "samples");
    CHECK_THAT(samples_report.input_pedestal, WithinRel(0.0076 * 65535.0, 1e-9));
    CHECK(largest_difference(samples, plain) < 1e-7);
}

TEST_CASE("The automatic pedestal leaves at most the limit's share below 0", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_pedestal_automatic");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    CalibrationOptions options;
    options.clip = false;
    options.master_dark = paths.dark;
    options.measure_noise = false;
    options.output_pedestal_mode = OutputPedestal::automatic;
    const CalibrationMasters masters(options);
    const auto below = [](const Image& image, double offset) {
        return std::count_if(image.samples().begin(), image.samples().end(), [&](float sample) {
            return static_cast<double>(sample) + offset < 0.0;
        });
    };
    for (const double limit : {0.0, 1e-4, 0.01}) {
        options.automatic_pedestal_limit = limit;
        const CalibrationMasters chosen(options);
        // A background near 0: half of it below 0.
        Image image = scene.raw(120.0, 0.0, 0.002, 6);
        const auto report = chosen.calibrate(image, "light");
        const auto allowed =
            static_cast<std::ptrdiff_t>(std::floor(limit * static_cast<double>(width * height)));
        REQUIRE(report.output_pedestal > 0.0);
        CHECK(report.output_pedestal == std::floor(report.output_pedestal));
        CHECK(below(image, 0.0) <= allowed);
        CHECK(static_cast<std::ptrdiff_t>(report.samples_below_zero) == below(image, 0.0));
        // One data number less would leave more below 0: it is the smallest.
        CHECK(below(image, -1.0 / 65535.0) > allowed);
        CHECK(has_history(image, "added automatic pedestal"));
    }
    // A frame well above 0 needs none.
    Image bright = scene.raw(120.0, 1.0, 0.002, 7);
    CHECK(masters.calibrate(bright, "bright").output_pedestal == 0.0);
    CHECK(find_keyword(bright, "PEDESTAL") == nullptr);
    // One far below 0 gets at most 1000 data numbers, and a warning.
    Image dark = shifted(scene.raw(120.0, 0.0, 0.002, 8), -0.05);
    const auto capped = masters.calibrate(dark, "deep");
    CHECK(capped.output_pedestal == starbench::maximum_automatic_pedestal);
    CHECK(any_contains(capped.warnings, "the automatic pedestal is limited to 1000 DN"));
}

TEST_CASE("Infinite samples become NaN, with and without the limit to 0 to 1", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_infinite");
    constexpr float infinite = std::numeric_limits<float>::infinity();
    const Scene scene;
    // At 5 and 6 of the light, at 107 of the bias, at 208 of the dark.
    Image light = scene.raw(120.0, 1.0, 0.0, 3);
    light.samples()[5] = infinite;
    light.samples()[6] = -infinite;
    Image bias = scene.of(&Scene::bias);
    bias.samples()[107] = infinite;
    Image dark =
        scene.of([](std::size_t x, std::size_t y) { return Scene::dark_rate(x, y) * 120.0; });
    dark.samples()[208] = -infinite;
    CalibrationOptions options;
    options.measure_noise = false;
    options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
    options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
    options.dark_includes_bias = false;
    options.dark_scaling = starbench::DarkScaling::none;
    for (const bool clip : {true, false}) {
        // The results are limited as they are computed, or at the end.
        for (const bool automatic : {false, true}) {
            CAPTURE(clip, automatic);
            options.clip = clip;
            options.output_pedestal_mode =
                automatic ? OutputPedestal::automatic : OutputPedestal::literal;
            Image result = light;
            static_cast<void>(CalibrationMasters(options).calibrate(result, "light"));
            std::vector<std::size_t> without_value;
            for (std::size_t i = 0; i < result.samples().size(); ++i) {
                if (!std::isfinite(result.samples()[i])) {
                    without_value.push_back(i);
                    CHECK(std::isnan(result.samples()[i]));
                }
            }
            CHECK(without_value == std::vector<std::size_t>{5, 6, 107, 208});
        }
    }
}

// --- Checks -----------------------------------------------------------------------------------

TEST_CASE("Inputs in data numbers are taken back to 0 to 1", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_data_numbers");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    const Image light = scene.raw(120.0, 1.0, 0.0, 9);
    CalibrationOptions options;
    options.clip = false;
    options.master_dark = paths.dark;
    options.master_flat = paths.flat;
    options.measure_noise = false;
    Image reference = light;
    static_cast<void>(CalibrationMasters(options).calibrate(reference, "light"));

    SECTION("a floating-point master in data numbers") {
        options.master_dark = starbench::test::save_frame(
            scaled(starbench::load_image(paths.dark), 65535.0), directory / "dn.fits");
        const CalibrationMasters masters(options);
        CHECK(any_contains(masters.warnings(), "was in data numbers"));
        Image image = light;
        static_cast<void>(masters.calibrate(image, "light"));
        CHECK(largest_difference(image, reference) < 2e-6);
        CHECK(has_history(image, "in data numbers, multiplied by"));

        options.detect_data_numbers = false;
        Image unchecked = light;
        static_cast<void>(CalibrationMasters(options).calibrate(unchecked, "light"));
        CHECK(largest_difference(unchecked, reference) > 1.0);
    }
    SECTION("a 32-bit integer master holding data numbers") {
        Image dark = scaled(starbench::load_image(paths.dark), 65535.0 / 4294967295.0);
        // Whole data numbers, as a camera writes them.
        for (float& sample : dark.samples()) {
            sample = static_cast<float>(std::round(static_cast<double>(sample) * 4294967295.0) /
                                        4294967295.0);
        }
        starbench::SaveOptions save;
        save.sample_format = SampleFormat::uint32;
        starbench::save_image(dark, directory / "u32.fits", save);
        options.master_dark = directory / "u32.fits";
        const CalibrationMasters masters(options);
        CHECK(any_contains(masters.warnings(), "was in data numbers"));
        Image image = light;
        static_cast<void>(masters.calibrate(image, "light"));
        CHECK(largest_difference(image, reference) < 1e-4); // whole data numbers
    }
    SECTION("a master dark in data numbers without its bias, which lies around 0") {
        // The dark current less its own typical level: more than half of the samples are at or
        // below 0 in either unit, and only the hot pixels lie above 1 data number.
        const Image bias = starbench::load_image(paths.bias);
        Image current = starbench::load_image(paths.dark);
        std::uint64_t above = 0;
        for (std::size_t i = 0; i < current.sample_count(); ++i) {
            current.samples()[i] -= bias.samples()[i] + static_cast<float>(2e-5 * 120.0);
            above += current.samples()[i] > 1.0F / 65535.0F ? 1U : 0U;
        }
        REQUIRE(above > 0);
        REQUIRE(2 * above < current.sample_count());
        options.dark_includes_bias = false;
        options.master_dark = starbench::test::save_frame(current, directory / "current.fits");
        const CalibrationMasters plain(options);
        CHECK_FALSE(any_contains(plain.warnings(), "in data numbers"));
        Image expected = light;
        static_cast<void>(plain.calibrate(expected, "light"));

        options.master_dark =
            starbench::test::save_frame(scaled(current, 65535.0), directory / "current_dn.fits");
        const CalibrationMasters masters(options);
        CHECK(any_contains(masters.warnings(), "current_dn.fits was in data numbers"));
        CHECK_FALSE(any_contains(masters.warnings(), "seems to contain the bias"));
        Image image = light;
        static_cast<void>(masters.calibrate(image, "light"));
        CHECK(largest_difference(image, expected) < 2e-6);

        options.detect_data_numbers = false;
        CHECK_FALSE(any_contains(CalibrationMasters(options).warnings(), "in data numbers"));
    }
    SECTION("a master dark of 0 to 1 whose hot pixels are clipped is not in data numbers") {
        Image dark = starbench::load_image(paths.dark);
        for (std::size_t i = 0; i < dark.sample_count(); i += 97) {
            dark.samples()[i] = 1.0F;
        }
        options.master_dark = starbench::test::save_frame(dark, directory / "clipped.fits");
        CHECK_FALSE(any_contains(CalibrationMasters(options).warnings(), "in data numbers"));
    }
    SECTION("a light in data numbers") {
        Image image = scaled(light, 65535.0);
        const auto report = CalibrationMasters(options).calibrate(image, "light");
        CHECK_THAT(report.data_number_scale, WithinRel(1.0 / 65535.0, 1e-12));
        CHECK(any_contains(report.warnings, "the frame was in data numbers"));
        CHECK(largest_difference(image, reference) < 2e-6);
    }
    SECTION("an input above the range even in data numbers") {
        options.master_dark = starbench::test::save_frame(
            scaled(starbench::load_image(paths.dark), 1e7), directory / "huge.fits");
        CHECK_THROWS_WITH(CalibrationMasters(options), ContainsSubstring("above the range"));
    }
}

TEST_CASE("A bias subtracted twice is found", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_double_bias");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    // A dark from which the bias was taken already.
    const Image bias = starbench::load_image(paths.bias);
    Image current = starbench::load_image(paths.dark_long);
    for (std::size_t i = 0; i < current.samples().size(); ++i) {
        current.samples()[i] -= bias.samples()[i];
    }
    const auto current_path = starbench::test::save_frame(current, directory / "current.fits");
    CalibrationOptions options;
    options.dark_scaling = starbench::DarkScaling::none; // the dark as the options take it
    options.master_bias = paths.bias;
    options.measure_noise = false;
    const Image light = scene.raw(120.0, 0.05, 0.0, 10);

    SECTION("a dark without bias taken as one with it") {
        options.master_dark = current_path;
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        const CalibrationMasters masters(options);
        CHECK(any_contains(masters.warnings(), "the master dark seems to hold no bias"));
        CHECK(any_contains(masters.warnings(), "part of the bias stays in the results"));
        // Half the bias comes back with the dark of twice the exposure.
        Image image = light;
        static_cast<void>(masters.calibrate(image, "light"));
        CHECK_THAT(
            image.at(0, 0),
            WithinAbs(0.05 * scene.sky(0, 0) * scene.flat(0, 0) + 0.5 * Scene::bias(0, 0), 1e-6));
        options.dark_scaling = starbench::DarkScaling::none;
        CHECK(
            any_contains(CalibrationMasters(options).warnings(), "the bias stays in the results"));
    }
    SECTION("a dark with the bias taken as dark current only") {
        options.master_dark = paths.dark;
        options.dark_includes_bias = false;
        const CalibrationMasters masters(options);
        CHECK(any_contains(masters.warnings(), "the master dark seems to contain the bias"));
        Image image = light;
        const auto report = masters.calibrate(image, "light");
        CHECK(any_contains(report.warnings, "was the bias subtracted twice?"));
    }
    SECTION("the right choices give no such warning") {
        options.master_dark = paths.dark_long;
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        const CalibrationMasters masters(options);
        CHECK_FALSE(any_contains(masters.warnings(), "bias"));
        Image image = light;
        const auto report = masters.calibrate(image, "light");
        CHECK_FALSE(any_contains(report.warnings, "twice"));
        // A light calibrated already says so when it comes again.
        const auto again = masters.calibrate(image, "light");
        CHECK(any_contains(again.warnings, "calibrated already"));
    }
}

TEST_CASE("Empty frames are left out and missing keywords reported", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_empty");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    CalibrationOptions options;
    options.master_dark = paths.dark;
    Image empty(width, height, 1);
    empty.samples()[3] = std::numeric_limits<float>::quiet_NaN();
    const std::vector<std::filesystem::path> lights{
        starbench::test::save_frame(empty, directory / "empty.fits"),
        starbench::test::save_frame(scene.raw(120.0, 1.0, 0.002, 11), directory / "light.fits")};
    CalibrationOutput output;
    output.directory = directory / "out";
    const auto report = starbench::calibrate_frames(lights, options, output);
    CHECK(report.calibrated == 1);
    CHECK(report.skipped == 1);
    CHECK(report.failed == 0);
    CHECK(report.frames[0].status == CalibratedFrame::Status::skipped);
    CHECK_THAT(report.frames[0].error, ContainsSubstring("the frame is empty"));
    CHECK(report.frames[0].calibration.empty);
    CHECK_FALSE(std::filesystem::exists(report.frames[0].output));
    CHECK(std::filesystem::exists(report.frames[1].output));

    options.skip_empty_frames = false;
    output.existing = starbench::ExistingResults::replace;
    CHECK(starbench::calibrate_frames(lights, options, output).calibrated == 2);

    // A light without an exposure time cannot be compared with the dark.
    Image light = scene.raw(120.0, 1.0, 0.0, 12);
    std::erase_if(light.metadata().keywords,
                  [](const HeaderKeyword& keyword) { return keyword.name == "EXPTIME"; });
    const auto frame = CalibrationMasters(options).calibrate(light, "light");
    CHECK(any_contains(frame.warnings, "it has no exposure time"));
}

// --- Keywords, formats, patterns, determinism -------------------------------------------------

TEST_CASE("The noise of each channel is written as NOISEnn", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_noise");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    CalibrationOptions options;
    options.clip = false; // the noise of a background near 0
    options.master_dark = paths.dark;
    // Without a flat the calibrated noise is that of the light.
    Image light = scene.raw(120.0, 0.0, 0.002, 13);
    const auto report = CalibrationMasters(options).calibrate(light, "light");
    REQUIRE(report.noise.size() == 1);
    CHECK_THAT(report.noise[0], WithinRel(0.002, 0.12));
    const auto* noise = find_keyword(light, "NOISE00");
    REQUIRE(noise != nullptr);
    CHECK(noise->value == starbench::HeaderValue{report.noise[0]});
    CHECK(has_history(light, "noise NOISEnn"));

    // A CFA frame is measured on the four planes of the cell: the colours do not count as noise.
    Scene colour;
    colour.cfa = true;
    const Masters colour_paths =
        write_masters(colour, starbench::test::fresh_directory("calibration_noise_colour"));
    options.master_dark = colour_paths.dark;
    Image raw = colour.raw(120.0, 3.0, 0.002, 14);
    const auto cfa_report = CalibrationMasters(options).calibrate(raw, "raw");
    REQUIRE(cfa_report.noise.size() == 1);
    CHECK_THAT(cfa_report.noise[0], WithinRel(0.002, 0.2));

    options.measure_noise = false;
    Image quiet = scene.raw(120.0, 0.0, 0.002, 13);
    CHECK(CalibrationMasters(options).calibrate(quiet, "light").noise.empty());
    CHECK(find_keyword(quiet, "NOISE00") == nullptr);
}

TEST_CASE("The noise is measured before the limit to 0 to 1", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_noise_limit");
    const Scene scene;
    CalibrationOptions options;
    options.master_dark = write_masters(scene, directory).dark;
    // A background at 0: the limit cuts half of its noise. With a fixed pedestal, an automatic
    // one and defects corrected.
    const Image light = scene.raw(120.0, 0.0, 0.002, 13);
    for (const int kind : {0, 1, 2}) {
        CAPTURE(kind);
        options.output_pedestal_mode =
            kind == 1 ? OutputPedestal::automatic : OutputPedestal::literal;
        options.detect_defects = kind == 2;
        options.clip = false;
        Image kept = light;
        const auto whole = CalibrationMasters(options).calibrate(kept, "light");
        options.clip = true;
        Image limited = light;
        const auto report = CalibrationMasters(options).calibrate(limited, "light");
        REQUIRE(report.noise.size() == 1);
        CHECK(report.noise == whole.noise);
        CHECK(report.samples_below_zero == whole.samples_below_zero);
        const auto* noise = find_keyword(limited, "NOISE00");
        REQUIRE(noise != nullptr);
        CHECK(noise->value == starbench::HeaderValue{whole.noise[0]});
        // The samples are limited all the same, and as without the measurement.
        for (float& sample : kept.samples()) {
            sample = std::clamp(sample, 0.0F, 1.0F);
        }
        CHECK(largest_difference(limited, kept) == 0.0);
        options.measure_noise = false;
        Image quiet = light;
        static_cast<void>(CalibrationMasters(options).calibrate(quiet, "light"));
        CHECK(largest_difference(limited, quiet) == 0.0);
        options.measure_noise = true;
    }
}

TEST_CASE("The PSF signal is measured before the limit to 0 to 1", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_psf_signal_limit");
    constexpr std::size_t size = 256;
    constexpr double level = 0.03;
    Image bias(size, size, 1);
    std::fill(bias.samples().begin(), bias.samples().end(), static_cast<float>(level));
    // Stars on a background at 0, whose noise the limit cuts in half.
    std::mt19937 random(19);
    std::normal_distribution<double> gauss(0.0, 0.002);
    Image light(size, size, 1);
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            double value = level + gauss(random);
            for (std::size_t star = 0; star < 49; ++star) {
                const double dx =
                    static_cast<double>(x) - (20.3 + 36.0 * static_cast<double>(star % 7));
                const double dy =
                    static_cast<double>(y) - (20.6 + 36.0 * static_cast<double>(star / 7));
                value += (0.05 + 0.01 * static_cast<double>(star)) *
                         std::exp(-0.5 * (dx * dx + dy * dy) / (1.7 * 1.7));
            }
            light.at(x, y) = static_cast<float>(value);
        }
    }
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
    const auto signal = [&](bool clip) {
        options.clip = clip;
        Image image = light;
        static_cast<void>(CalibrationMasters(options).calibrate(image, "light"));
        std::vector<std::pair<std::string, starbench::HeaderValue>> found;
        for (const HeaderKeyword& keyword : image.metadata().keywords) {
            if (starbench::is_psf_signal_keyword(keyword.name)) {
                found.emplace_back(keyword.name, keyword.value);
            }
        }
        return found;
    };
    const auto limited = signal(true);
    REQUIRE_FALSE(limited.empty());
    CHECK((limited == signal(false)));
}

TEST_CASE("Integer outputs cut what floating point keeps", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_sample_formats");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    CalibrationOptions options;
    options.clip = false; // values below 0 kept in floating point
    options.master_dark = paths.dark;
    const std::vector<std::filesystem::path> lights{
        starbench::test::save_frame(scene.raw(120.0, 0.0, 0.002, 15), directory / "light.fits")};
    CalibrationOutput output;
    output.directory = directory / "float";
    const auto floating = starbench::calibrate_frames(lights, options, output);
    REQUIRE(floating.calibrated == 1);
    const Image kept = starbench::load_image(floating.frames[0].output);
    CHECK(*std::min_element(kept.samples().begin(), kept.samples().end()) < 0.0F);
    CHECK(has_history(kept, "stored as 32-bit floating point: values below 0 kept"));
    CHECK(floating.frames[0].calibration.samples_below_zero > 0);
    // Floating point limits nothing.
    CHECK(floating.frames[0].limited.empty());

    for (const SampleFormat format : {SampleFormat::uint16, SampleFormat::uint32}) {
        output.directory = directory / std::string(starbench::sample_format_name(format));
        output.sample_format = format;
        const auto integer = starbench::calibrate_frames(lights, options, output);
        REQUIRE(integer.calibrated == 1);
        CHECK(starbench::inspect_image(integer.frames[0].output).sample_format == format);
        const Image cut = starbench::load_image(integer.frames[0].output);
        CHECK(*std::min_element(cut.samples().begin(), cut.samples().end()) == 0.0F);
        CHECK(has_history(cut, "unsigned integers: values limited to 0 to 1"));
        // The frame counts what its result limited: the samples below 0, the lowest of them.
        const starbench::SampleRangeCount& limited = integer.frames[0].limited;
        CHECK(limited.below == integer.frames[0].calibration.samples_below_zero);
        CHECK(limited.lowest == *std::min_element(kept.samples().begin(), kept.samples().end()));
        CHECK(limited.above ==
              static_cast<std::size_t>(std::count_if(kept.samples().begin(), kept.samples().end(),
                                                     [](float sample) { return sample > 1.0F; })));
        // Above 0 the values are those of floating point, to the integer step.
        for (std::size_t i = 0; i < cut.samples().size(); ++i) {
            if (kept.samples()[i] > 0.0F) {
                CHECK_THAT(cut.samples()[i], WithinAbs(kept.samples()[i], 1e-5));
            }
        }
    }
    output.sample_format = SampleFormat::float64;
    CHECK_THROWS_AS(starbench::calibrate_frames(lights, options, output), ProcessError);
}

TEST_CASE("The CFA pattern is read from each source", "[calibration]") {
    const auto pattern = [](const starbench::ImageMetadata& metadata, std::size_t rows,
                            const ImageFileInfo* file) {
        const auto reading = starbench::read_cfa_pattern(metadata, 1, rows, file);
        return reading.pattern ? reading.pattern->text() : std::string("none");
    };
    starbench::ImageMetadata metadata;
    CHECK(pattern(metadata, 48, nullptr) == "none");
    metadata.keywords.push_back({"BAYERPAT", std::string(" rggb "), ""});
    CHECK(pattern(metadata, 48, nullptr) == "RGGB");
    CHECK(starbench::read_cfa_pattern(metadata, 3, 48).pattern == std::nullopt);
    metadata.keywords.push_back({"XBAYROFF", std::int64_t{1}, ""});
    CHECK(pattern(metadata, 48, nullptr) == "GRBG");
    metadata.keywords.push_back({"YBAYROFF", std::int64_t{1}, ""});
    CHECK(pattern(metadata, 48, nullptr) == "BGGR");
    std::erase_if(metadata.keywords,
                  [](const HeaderKeyword& keyword) { return keyword.name == "XBAYROFF"; });
    CHECK(pattern(metadata, 48, nullptr) == "GBRG");
    std::erase_if(metadata.keywords,
                  [](const HeaderKeyword& keyword) { return keyword.name == "YBAYROFF"; });

    // A FITS file stored bottom up: its first row is the bottom row of the loaded image.
    ImageFileInfo bottom_up;
    bottom_up.row_order = RowOrder::bottom_up;
    CHECK(pattern(metadata, 48, &bottom_up) == "GBRG");
    CHECK(pattern(metadata, 47, &bottom_up) == "RGGB");
    ImageFileInfo top_down;
    top_down.row_order = RowOrder::top_down;
    CHECK(pattern(metadata, 48, &top_down) == "RGGB");

    // The XISF element comes first.
    ImageFileInfo xisf;
    xisf.cfa_pattern = "GRBG";
    const auto reading = starbench::read_cfa_pattern(metadata, 1, 48, &xisf);
    CHECK(reading.source == CfaSource::xisf);
    CHECK(reading.pattern->text() == "GRBG");
    xisf.cfa_pattern = "CMYG";
    CHECK(starbench::read_cfa_pattern(metadata, 1, 48, &xisf).unrecognised);

    // Unknown BAYERPAT values.
    starbench::ImageMetadata other;
    other.keywords.push_back({"BAYERPAT", std::string("TRUE"), ""});
    const auto unknown = starbench::read_cfa_pattern(other, 1, 48);
    CHECK_FALSE(unknown.pattern);
    CHECK(unknown.unrecognised);
    CHECK(CfaPattern{}.colour_index(3) == 2);
}

TEST_CASE("The colour filter array of an XISF file is read and used", "[calibration][xisf]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("this build has no XISF support");
    }
    const auto directory = starbench::test::fresh_directory("calibration_xisf_cfa");
    // A 4 x 2 flat of 16-bit samples, embedded in the header, with a GRBG pattern.
    const std::string xml =
        R"(<?xml version="1.0" encoding="UTF-8"?><xisf version="1.0">)"
        R"(<Image geometry="4:2:1" sampleFormat="UInt16" colorSpace="Gray" location="embedded">)"
        R"(<Data encoding="base64">AIAAkACAAJAAcABgAHAAYA==</Data>)"
        R"(<ColorFilterArray pattern="GRBG" width="2" height="2"/></Image></xisf>)";
    std::string bytes = "XISF0100";
    for (std::size_t i = 0; i < 4; ++i) {
        bytes.push_back(static_cast<char>((xml.size() >> (8 * i)) & 0xFFU));
    }
    bytes.append(4, '\0');
    bytes += xml;
    const auto path = directory / "flat.xisf";
    starbench::test::write_file(path, bytes);
    const ImageFileInfo info = starbench::inspect_image(path);
    CHECK(info.cfa_pattern == "GRBG");
    CHECK(info.row_order == RowOrder::top_down);

    CalibrationOptions options;
    options.master_flat = path;
    const CalibrationMasters masters(options);
    REQUIRE(masters.flat_cfa_pattern());
    CHECK(masters.flat_cfa_pattern()->text() == "GRBG");
    CHECK(masters.flat_normalisation() == FlatNormalisation::per_cfa_colour);
    // Greens at the top left and bottom right (0x8000 and 0x6000, mean 0x7000), red 0x9000,
    // blue 0x7000.
    REQUIRE(masters.flat_means().size() == 3);
    CHECK_THAT(masters.flat_means()[0], WithinRel(0x9000 / 65535.0, 1e-6));
    CHECK_THAT(masters.flat_means()[1], WithinRel(0x7000 / 65535.0, 1e-6));
    CHECK_THAT(masters.flat_means()[2], WithinRel(0x7000 / 65535.0, 1e-6));

    // A FITS file records the pattern as BAYERPAT.
    const ImageFileInfo fits_info = starbench::inspect_image(
        starbench::test::save_frame(starbench::load_image(path), directory / "flat.fits"));
    CHECK(fits_info.cfa_pattern.empty());
    CHECK(fits_info.row_order == RowOrder::top_down);
}

TEST_CASE("Calibration with every option does not depend on the batch or the threads",
          "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_options_determinism");
    Scene scene;
    scene.cfa = true;
    const Masters paths = write_masters(scene, directory);
    std::vector<std::filesystem::path> lights;
    for (unsigned i = 0; i < 5; ++i) {
        lights.push_back(
            starbench::test::save_frame(scene.raw(120.0, 0.2, 0.002, 20 + i),
                                        directory / ("light" + std::to_string(i) + ".fits")));
    }
    CalibrationOptions options;
    options.master_bias = paths.bias;
    options.master_dark = paths.dark_long;
    options.dark_optimisation_window = 40;
    options.dark_optimisation_threshold = 2.0;
    options.master_flat = paths.flat_raw;
    options.master_flat_dark = paths.flat_dark;
    options.output_pedestal_mode = OutputPedestal::automatic;
    options.detect_defects = true;
    // One overscan column, cut off at an odd column so that the pattern moves as well.
    options.overscan = starbench::parse_overscan("1,0,63,48; 0,0,1,48 > 1,0,63,48");
    // Repeated runs with all threads, and runs with other thread counts and memory budgets: the
    // same samples and keywords (calibration writes no dates).
    std::vector<std::vector<Image>> runs;
    std::vector<std::vector<double>> scales;
    for (const auto& [budget, threads] :
         std::vector<std::pair<std::size_t, unsigned>>{{std::size_t{1} << 30U, 0},
                                                       {1, 1},
                                                       {std::size_t{1} << 30U, 4},
                                                       {std::size_t{1} << 20U, 3},
                                                       {std::size_t{1} << 30U, 0},
                                                       {std::size_t{1} << 30U, 0}}) {
        CalibrationOutput output;
        output.directory = directory / ("run" + std::to_string(runs.size()));
        output.memory_budget = budget;
        starbench::ExecutionContext context;
        context.thread_limit = threads;
        const auto report = starbench::calibrate_frames(lights, options, output, context);
        REQUIRE(report.calibrated == lights.size());
        std::vector<Image> images;
        std::vector<double> scale;
        for (const auto& frame : report.frames) {
            images.push_back(starbench::load_image(frame.output));
            scale.push_back(frame.calibration.dark_scale);
            CHECK(frame.calibration.dark_scaling == starbench::DarkScaling::optimise);
        }
        runs.push_back(std::move(images));
        scales.push_back(std::move(scale));
    }
    CHECK(runs[0][0].width() == 63);
    CHECK(has_history(runs[0][0], "optimised over"));
    CHECK(has_history(runs[0][0], "subtracted overscan"));
    for (std::size_t run = 1; run < runs.size(); ++run) {
        CHECK(scales[run] == scales[0]);
        for (std::size_t i = 0; i < lights.size(); ++i) {
            CHECK(starbench::test::identical(runs[run][i], runs[0][i]));
            CHECK(runs[run][i].metadata() == runs[0][i].metadata());
        }
    }
    // The single-frame API gives the files' samples.
    Image single = starbench::load_image(lights[0]);
    const ImageFileInfo info = starbench::inspect_image(lights[0]);
    static_cast<void>(CalibrationMasters(options).calibrate(single, "light", {}, &info));
    CHECK(largest_difference(single, runs[0][0]) == 0.0);
}

TEST_CASE("Identifiers of the calibration choices", "[calibration]") {
    for (const auto value : {FlatNormalisation::automatic, FlatNormalisation::per_channel,
                             FlatNormalisation::per_cfa_site, FlatNormalisation::per_cfa_colour}) {
        CHECK(starbench::flat_normalisation_from_identifier(
                  starbench::flat_normalisation_identifier(value)) == value);
    }
    for (const auto value : {InputPedestal::none, InputPedestal::keyword, InputPedestal::literal}) {
        CHECK(starbench::input_pedestal_from_identifier(
                  starbench::input_pedestal_identifier(value)) == value);
    }
    for (const auto value : {OutputPedestal::literal, OutputPedestal::automatic}) {
        CHECK(starbench::output_pedestal_from_identifier(
                  starbench::output_pedestal_identifier(value)) == value);
    }
    CHECK_FALSE(starbench::input_pedestal_from_identifier("PEDESTAL"));
    CalibrationOptions options;
    options.output_pedestal = -1.0;
    CHECK_THROWS_AS(CalibrationMasters(options), starbench::ParameterError);
    options.output_pedestal = 0.0;
    options.automatic_pedestal_limit = 0.1;
    CHECK_THROWS_AS(CalibrationMasters(options), starbench::ParameterError);
    options.automatic_pedestal_limit = 1e-4;
    options.input_pedestal_keyword.clear();
    CHECK_THROWS_AS(CalibrationMasters(options), starbench::ParameterError);
}

TEST_CASE("The masters decide whether the dark contains the bias, where asked to",
          "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_dark_bias");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    // The dark current alone, as a dark made with the bias subtracted is.
    const Image bias = starbench::load_image(paths.bias);
    Image current = starbench::load_image(paths.dark);
    for (std::size_t i = 0; i < current.samples().size(); ++i) {
        current.samples()[i] -= bias.samples()[i];
    }
    const auto current_path = starbench::test::save_frame(current, directory / "current.fits");
    Image said = current;
    add_keyword(said, "HISTORY", std::monostate{}, "Starbench combine: subtracted master bias");
    const auto said_path = starbench::test::save_frame(said, directory / "said.fits");

    // What the header alone tells.
    CHECK(starbench::dark_bias_from_header(said.metadata()) == std::optional<bool>(false));
    CHECK_FALSE(starbench::dark_bias_from_header(current.metadata()));

    CalibrationOptions options;
    options.master_bias = paths.bias;
    options.dark_scaling = starbench::DarkScaling::none;
    options.measure_noise = false;
    options.detect_dark_bias = true;
    const auto decided = [&](const std::filesystem::path& dark) {
        options.master_dark = dark;
        const CalibrationMasters masters(options);
        return std::pair{masters.dark_includes_bias(), masters.dark_bias_evidence()};
    };
    // A dark of the bias and the dark current, by the medians; the dark current alone, by the
    // medians; one whose HISTORY says so, by its header, with or without a master bias.
    CHECK(decided(paths.dark) == std::pair{true, starbench::DarkBiasEvidence::medians});
    CHECK(decided(current_path) == std::pair{false, starbench::DarkBiasEvidence::medians});
    CHECK(decided(said_path) == std::pair{false, starbench::DarkBiasEvidence::header});
    options.master_bias.reset();
    CHECK(decided(said_path) == std::pair{false, starbench::DarkBiasEvidence::header});
    // Without a master bias and without a word in the header, the option as given.
    options.dark_includes_bias = true;
    CHECK(decided(current_path) == std::pair{true, starbench::DarkBiasEvidence::given});
    // Not asked to, the option is taken as it is.
    options.master_bias = paths.bias;
    options.detect_dark_bias = false;
    CHECK(decided(current_path) == std::pair{true, starbench::DarkBiasEvidence::given});

    // A run reports it, and the dark current alone gives the truth without a word of warning.
    options.detect_dark_bias = true;
    options.master_dark = current_path;
    options.master_flat = paths.flat;
    CalibrationOutput output;
    output.directory = directory / "out";
    const auto light =
        starbench::test::save_frame(scene.raw(120.0, 1.0, 0.0, 13), directory / "light.fits");
    const std::vector<std::filesystem::path> lights{light};
    const auto report = starbench::calibrate_frames(lights, options, output);
    CHECK_FALSE(report.dark_includes_bias);
    CHECK(report.dark_bias_evidence == starbench::DarkBiasEvidence::medians);
    CHECK_FALSE(any_contains(report.warnings, "bias"));
    REQUIRE(report.calibrated == 1);
    check_truth(starbench::load_image(report.frames[0].output), scene, CalibrationMasters(options),
                1.0, 1e-5);
}

namespace {

/// Whether a message has one of the forms the engine publishes, after the frame's subject.
bool has_form(const std::string& message, const std::string& subject = {}) {
    std::string text = message;
    if (!subject.empty() && text.starts_with(subject + ": ")) {
        text = text.substr(subject.size() + 2);
    } else if (!subject.empty() && text.starts_with(subject + " ")) {
        text = text.substr(subject.size() + 1);
    }
    for (const std::string_view form : starbench::calibration_message_forms()) {
        std::string pattern;
        for (std::size_t i = 0; i < form.size(); ++i) {
            if (form[i] == '{') {
                pattern += "(.+)";
                i = form.find('}', i);
                continue;
            }
            if (std::string_view("\\^$.|?*+()[]{}").find(form[i]) != std::string_view::npos) {
                pattern += '\\';
            }
            pattern += form[i];
        }
        if (std::regex_match(text, std::regex(pattern))) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("Every remark and failure of a calibration has a published form", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_forms");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    // The forms are unique, and each has its values numbered from 1.
    const auto forms = starbench::calibration_message_forms();
    CHECK(std::set<std::string_view>(forms.begin(), forms.end()).size() == forms.size());

    std::vector<std::string> masters_messages;
    std::vector<std::pair<std::string, std::string>> frame_messages; // subject, message
    const auto masters_of = [&](const CalibrationOptions& options) {
        const CalibrationMasters masters(options);
        masters_messages.insert(masters_messages.end(), masters.warnings().begin(),
                                masters.warnings().end());
        return masters;
    };
    const auto calibrate = [&](const CalibrationMasters& masters, Image light) {
        for (const std::string& warning : masters.calibrate(light, "light.fits").warnings) {
            frame_messages.emplace_back("light.fits", warning);
        }
    };

    // Settings of the light that differ from those of the masters, and CFA patterns.
    Image dark = starbench::load_image(paths.dark);
    Image bias = starbench::load_image(paths.bias);
    Image flat = starbench::load_image(paths.flat);
    for (Image* master : {&dark, &bias, &flat}) {
        add_keyword(*master, "GAIN", 100.0);
        add_keyword(*master, "OFFSET", 50.0);
        add_keyword(*master, "XBINNING", 1.0);
        add_keyword(*master, "YBINNING", 1.0);
        add_keyword(*master, "CCD-TEMP", -10.0);
        add_keyword(*master, "BAYERPAT", std::string("GBRG"));
    }
    add_keyword(flat, "BAYERPAT", std::string("RGGB"));
    std::erase_if(flat.metadata().keywords, [](const HeaderKeyword& keyword) {
        return keyword.name == "BAYERPAT" && std::get<std::string>(keyword.value) == "GBRG";
    });
    CalibrationOptions options;
    options.measure_noise = false;
    options.master_dark = starbench::test::save_frame(dark, directory / "dark_set.fits");
    options.master_bias = starbench::test::save_frame(bias, directory / "bias_set.fits");
    options.master_flat = starbench::test::save_frame(flat, directory / "flat_set.fits");
    options.dark_scaling = starbench::DarkScaling::none;
    {
        const CalibrationMasters masters = masters_of(options);
        Image light = scene.raw(60.0, 1.0, 0.0, 14);
        add_keyword(light, "GAIN", 200.0);
        add_keyword(light, "OFFSET", 60.0);
        add_keyword(light, "XBINNING", 2.0);
        add_keyword(light, "YBINNING", 2.0);
        add_keyword(light, "CCD-TEMP", -5.0);
        add_keyword(light, "BAYERPAT", std::string("BGGR"));
        add_keyword(light, "HISTORY", std::monostate{}, "Starbench calibrate: master bias");
        calibrate(masters, light);
        Image timeless = scene.raw(60.0, 1.0, 0.0, 15);
        std::erase_if(timeless.metadata().keywords,
                      [](const HeaderKeyword& keyword) { return keyword.name == "EXPTIME"; });
        calibrate(masters, timeless);
        calibrate(masters, scaled(scene.raw(60.0, 1.0, 0.0, 16), 65535.0));
    }
    // The bias with the dark, the dark without its bias, and neither.
    options = CalibrationOptions{};
    options.measure_noise = false;
    options.dark_scaling = starbench::DarkScaling::none;
    options.master_bias = paths.bias;
    options.master_dark = paths.dark;
    static_cast<void>(masters_of(options));
    options.dark_includes_bias = false;
    {
        const CalibrationMasters masters = masters_of(options);
        calibrate(masters, scene.raw(120.0, 0.05, 0.0, 17));
    }
    options.master_bias.reset();
    static_cast<void>(masters_of(options));
    // A factor of the dark optimisation too uncertain to use, for lights of another exposure, of
    // the dark's and without one.
    options = CalibrationOptions{};
    options.measure_noise = false;
    options.dark_scaling = starbench::DarkScaling::optimise;
    options.master_bias = paths.bias;
    options.master_dark = paths.dark;
    {
        const CalibrationMasters masters = masters_of(options);
        calibrate(masters, scene.raw(60.0, 1.0, 0.5, 21));
        calibrate(masters, scene.raw(120.0, 1.0, 0.5, 22));
        Image without_exposure = scene.raw(120.0, 1.0, 0.5, 23);
        std::erase_if(without_exposure.metadata().keywords,
                      [](const HeaderKeyword& keyword) { return keyword.name == "EXPTIME"; });
        calibrate(masters, without_exposure);
        const auto uncertain =
            std::count_if(frame_messages.begin(), frame_messages.end(), [](const auto& entry) {
                return entry.second.find("too uncertain") != std::string::npos;
            });
        CHECK(uncertain == 3);
    }
    options = CalibrationOptions{};
    options.master_flat = paths.flat;
    options.master_dark = starbench::test::save_frame(
        scaled(starbench::load_image(paths.dark), 65535.0), directory / "dark_dn.fits");
    options.dark_scaling = starbench::DarkScaling::none;
    static_cast<void>(masters_of(options));
    options.master_dark.reset();
    static_cast<void>(masters_of(options));

    // A batch: an empty light, a light of another size, an existing result, a light without an
    // exposure time to scale.
    options = CalibrationOptions{};
    options.measure_noise = false;
    options.master_bias = paths.bias;
    options.master_dark = paths.dark;
    options.dark_scaling = starbench::DarkScaling::exposure_time;
    Image empty(width, height, 1);
    Image timeless = scene.raw(120.0, 1.0, 0.0, 18);
    std::erase_if(timeless.metadata().keywords,
                  [](const HeaderKeyword& keyword) { return keyword.name == "EXPTIME"; });
    const std::vector<std::filesystem::path> lights{
        starbench::test::save_frame(empty, directory / "empty.fits"),
        starbench::test::save_frame(Image(8, 8, 1), directory / "small.fits"),
        starbench::test::save_frame(scene.raw(120.0, 1.0, 0.0, 19), directory / "done.fits"),
        starbench::test::save_frame(timeless, directory / "timeless.fits")};
    CalibrationOutput output;
    output.directory = directory / "out";
    std::filesystem::create_directories(output.directory);
    starbench::test::write_file(output.directory / "done_calibrated.fits", "kept");
    const auto report = starbench::calibrate_frames(lights, options, output);
    CHECK(report.failed == 3);
    CHECK(report.skipped == 1);
    for (const CalibratedFrame& frame : report.frames) {
        const std::u8string path = frame.input.u8string();
        const std::string subject(path.begin(), path.end());
        if (!frame.error.empty()) {
            frame_messages.emplace_back(subject, frame.error);
        }
        for (const std::string& warning : frame.calibration.warnings) {
            frame_messages.emplace_back(subject, warning);
        }
    }

    CHECK(masters_messages.size() >= 6);
    CHECK(frame_messages.size() >= 14);
    for (const std::string& message : masters_messages) {
        INFO(message);
        CHECK(has_form(message));
    }
    for (const auto& [subject, message] : frame_messages) {
        INFO(message);
        CHECK(has_form(message, subject));
    }
    // A message of another form is not taken for one.
    CHECK_FALSE(has_form("light.fits: something else entirely", "light.fits"));
}

TEST_CASE("A master flat that still holds its bias by its HISTORY gives a warning",
          "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_flat_with_bias");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    // Two flat frames with bias and dark signal, combined as they are and less the flat-dark.
    const Image frame = starbench::load_image(paths.flat_raw);
    const std::vector<std::filesystem::path> frames{
        starbench::test::save_frame(frame, directory / "flat_1.fits"),
        starbench::test::save_frame(frame, directory / "flat_2.fits")};
    starbench::FrameCombinationOptions combination;
    combination.normalisation = starbench::FrameNormalisation::multiplicative;
    const Image with_bias = starbench::combine_frames(frames, combination).image;
    combination.subtract = paths.flat_dark;
    const Image without_bias = starbench::combine_frames(frames, combination).image;

    CalibrationOptions options;
    options.measure_noise = false;
    options.master_bias = paths.bias;
    const auto warned = [&](const Image& flat) {
        options.master_flat = starbench::test::save_frame(flat, directory / "master_flat.fits");
        const CalibrationMasters masters(options);
        for (const std::string& warning : masters.warnings()) {
            INFO(warning);
            CHECK(has_form(warning));
        }
        return any_contains(masters.warnings(), "nothing was subtracted from its frames");
    };
    CHECK(warned(with_bias));
    CHECK_FALSE(warned(without_bias));
    // A flat that does not say how it was made.
    CHECK_FALSE(warned(frame));
    // Frames that were calibrated before they were combined, by their overscan alone too.
    for (const char* entry : {"subtracted master bias bias.fits", "subtracted master dark d.fits",
                              "subtracted overscan (median), cropped to 1:64,1:64"}) {
        Image calibrated = with_bias;
        add_keyword(calibrated, "HISTORY", std::monostate{}, "Starbench calibrate:");
        add_keyword(calibrated, "HISTORY", std::monostate{}, entry);
        CHECK_FALSE(warned(calibrated));
    }
    // Frames corrected by their overscan.
    Image corrected = with_bias;
    add_keyword(corrected, "HISTORY", std::monostate{},
                "overscan correction before combination (SBOV fields)");
    CHECK_FALSE(warned(corrected));
    // With a flat-dark the bias leaves the flat.
    options.master_flat_dark = paths.flat_dark;
    CHECK_FALSE(warned(with_bias));
    options.master_flat_dark.reset();
    // A pedestal given for every input is taken off the flat as well.
    options.input_pedestal = InputPedestal::literal;
    options.input_pedestal_value = 100.0;
    CHECK_FALSE(warned(with_bias));
    options.input_pedestal = InputPedestal::keyword;
    options.input_pedestal_value = 0.0;
    // A dark that holds the bias takes it off the lights too.
    options.master_bias.reset();
    options.master_dark = paths.dark;
    CHECK(warned(with_bias));
    // Where the bias stays in the lights, the warnings about that say what is wrong.
    options.dark_includes_bias = false;
    CHECK_FALSE(warned(with_bias));
    options.master_dark.reset();
    CHECK_FALSE(warned(with_bias));
}

TEST_CASE("Calibration says once of a master or a light whose samples cannot be what its file "
          "declares",
          "[calibration][xisf]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("this build has no XISF support");
    }
    const auto directory = starbench::test::fresh_directory("calibration_implausible");
    const Scene scene;
    const Masters paths = write_masters(scene, directory);
    const float infinite = std::numeric_limits<float>::infinity();
    // An XISF master dark and light (Float32 with the bounds 0 to 1) with infinite samples.
    Image dark = starbench::load_image(paths.dark);
    dark.samples()[5] = infinite;
    const auto dark_path = directory / "dark.xisf";
    starbench::save_image(dark, dark_path);
    Image light = scene.raw(120.0, 1.0, 0.002, 21);
    light.samples()[7] = -infinite;
    light.samples()[8] = infinite;
    // With enough lights for the series of defects, which reads each light once more.
    std::vector<std::filesystem::path> lights{
        starbench::test::save_frame(light, directory / "light.xisf")};
    for (unsigned i = 1; i < starbench::fewest_series_frames; ++i) {
        lights.push_back(
            starbench::test::save_frame(scene.raw(120.0, 1.0, 0.002, 22 + i),
                                        directory / ("fine_" + std::to_string(i) + ".xisf")));
    }
    CalibrationOptions options;
    options.master_dark = dark_path;
    options.series_defects = true;
    CalibrationOutput output;
    output.directory = directory / "out";
    const auto text = [](const std::filesystem::path& path) {
        const std::u8string name = path.u8string();
        return std::string(name.begin(), name.end());
    };
    const auto report = starbench::calibrate_frames(lights, options, output);
    REQUIRE(report.calibrated == lights.size());
    REQUIRE(report.series.has_value());
    // The master's caution among the remarks of the masters, once.
    std::vector<std::string> said;
    for (const std::string& warning : report.warnings) {
        if (warning.find("may be damaged") != std::string::npos) {
            said.push_back(warning);
        }
    }
    REQUIRE(said.size() == 1);
    CHECK(said.front().starts_with("the master dark " + text(dark_path) + ": 1 of " +
                                   std::to_string(width * height) + " samples ("));
    CHECK_THAT(said.front(), ContainsSubstring("are infinite or lie far outside the bounds of the "
                                               "file (0 to 1), and the samples range from"));
    CHECK(has_form(said.front()));
    // The light's as its first remark, once although the series read it twice; none for the
    // other light.
    const std::vector<std::string>& first = report.frames[0].calibration.warnings;
    REQUIRE_FALSE(first.empty());
    CHECK_THAT(first.front(), ContainsSubstring(text(lights[0]) + ": 2 of "));
    CHECK(std::count_if(first.begin(), first.end(), [](const std::string& warning) {
              return warning.find("may be damaged") != std::string::npos;
          }) == 1);
    CHECK(has_form(first.front(), text(lights[0])));
    for (const std::string& warning : report.frames[1].calibration.warnings) {
        CHECK(warning.find("may be damaged") == std::string::npos);
    }
}
