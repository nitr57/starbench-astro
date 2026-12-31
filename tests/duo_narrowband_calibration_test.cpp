// SPDX-License-Identifier: GPL-3.0-or-later

#include "plate_test_support.h"
#include "test_support.h"

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/document.h>
#include <starbench/dual_band.h>
#include <starbench/history.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/project_file.h>
#include <starbench/spectral_curves.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>

namespace {

using starbench::Image;
using RGB = std::array<double, 3>;

const starbench::Process& duo() {
    return *starbench::find_process(starbench::duo_narrowband_identifier);
}

starbench::ParameterSet response() {
    auto p = duo().default_parameters();
    p.set("colour_sensor", std::string("spcc.sony_imx477"));
    p.set("factors", std::string("response"));
    return p;
}

// Independent of the curve collection. Every channel sees some of both lines.
struct Instrument {
    std::filesystem::path folder;
    RGB ha{0.8, 0.1, 0.05};
    RGB oxygen{0.05, 0.7, 0.4};

    explicit Instrument(const char* name) : folder(starbench::test::fresh_directory(name)) {
        starbench::set_curve_folder(folder / "installed");
        add("osc_red", ha[0], oxygen[0]);
        add("osc_green", ha[1], oxygen[1]);
        add("osc_blue", ha[2], oxygen[2]);
        add("pair", 0.6, 0.8);
        add("single", 0.7, 0);
    }
    ~Instrument() { starbench::set_curve_folder({}); }
    Instrument(const Instrument&) = delete;
    Instrument& operator=(const Instrument&) = delete;
    Instrument(Instrument&&) = delete;
    Instrument& operator=(Instrument&&) = delete;

    void add(const std::string& id, double red, double cyan) const {
        const auto file = folder / (id + ".csv");
        std::ofstream(file) << "wavelength_nm,value\n380,0\n496,0\n498," << cyan << "\n504," << cyan
                            << "\n505,0\n652,0\n653," << red << "\n660," << red
                            << "\n661,0\n720,0\n";
        starbench::CurveImportOptions options;
        options.identifier = id;
        (void)starbench::import_curve_file(file, options);
    }

    RGB white(double red = 1, double cyan = 1) const {
        RGB result{};
        for (std::size_t c = 0; c < 3; ++c) {
            result[c] = 656.28 * ha[c] * red + 500.68 * oxygen[c] * cyan;
        }
        return result;
    }

    static starbench::ParameterSet settings() {
        auto p = response();
        p.set("colour_sensor", std::string("osc"));
        return p;
    }
};

} // namespace

TEST_CASE("duo narrowband: missing curves are identified before choosing the sensor",
          "[duo_narrowband]") {
    for (const char* name : {"glass", "front_filter"}) {
        auto p = duo().default_parameters();
        p.set(name, std::string("missing_duo_curve"));
        const auto problem = duo().check(p);
        REQUIRE(problem);
        CHECK(problem->find(name) != std::string::npos);
        CHECK(problem->find("missing_duo_curve") != std::string::npos);
    }
}

TEST_CASE("duo narrowband: the line reference preserves each channel and its range",
          "[duo_narrowband]") {
    const Instrument camera("duo-reference");
    auto p = Instrument::settings();
    REQUIRE_FALSE(duo().check(p));
    CHECK(duo().check(duo().default_parameters()));
    CHECK(duo().check_for(p, {4, 1, 1}));
    auto wrong = p;
    wrong.set("front_filter", std::string("single"));
    CHECK(duo().check(wrong));
    wrong.set("front_filter", std::string("ideal_luminance"));
    CHECK(duo().check(wrong));
    wrong = p;
    wrong.set("glass", std::string("single"));
    CHECK(duo().check(wrong));
    RGB white = camera.white();
    SECTION("rectangular bands") {}
    SECTION("different peak transmissions") {
        p.set("front_filter", std::string("pair"));
        white = camera.white(0.6, 0.8);
    }
    const double least = *std::min_element(white.begin(), white.end());
    Image image(5, 1, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        auto plane = image.plane(c);
        plane[0] = static_cast<float>(white[c]);
        plane[1] = -0.5F;
        plane[2] = c == 1 ? 0.005F : 0.0001F;
        plane[3] = 0;
        plane[4] = std::numeric_limits<float>::quiet_NaN();
    }
    image.metadata().keywords = {{"CALWHITE", std::string("sun_measured"), ""},
                                 {"CALGLASS", std::string("clear"), ""},
                                 {"OBJECT", std::string("Nebula"), ""}};
    const Image before = image;
    duo().apply(image, p);
    REQUIRE(image.metadata().keywords.size() == 1);
    CHECK(image.metadata().keywords.front().name == "OBJECT");
    for (std::size_t c = 0; c < 3; ++c) {
        const auto plane = image.plane(c);
        CHECK(plane[0] == Catch::Approx(least));
        for (std::size_t i = 1; i < 4; ++i) {
            CHECK(plane[i] == Catch::Approx(before.plane(c)[i] * least / white[c]));
        }
        CHECK(std::isnan(plane[4]));
    }
}

TEST_CASE("duo narrowband: balance responds to extended contrast and preserves green over blue",
          "[duo_narrowband]") {
    const Instrument camera("duo-balance");
    const auto white = camera.white();
    auto p = Instrument::settings();
    Image input(90, 90, 3);
    for (std::size_t i = 0; i < input.plane(0).size(); ++i) {
        const double signal = i / 90 >= 45 ? 0.001 : 0.0;
        input.plane(0)[i] = static_cast<float>(white[0] * signal * 3);
        input.plane(1)[i] = static_cast<float>(white[1] * signal * 1.5);
        input.plane(2)[i] = static_cast<float>(white[2] * signal * 0.5);
        if (i % 23 == 0) {
            input.plane(2)[i] += 12.0F;
        }
    }
    auto physical = input;
    duo().apply(physical, p);
    p.set("mode", std::string("balanced"));
    p.set("strength", 0.0);
    auto zero = input;
    duo().apply(zero, p);
    CHECK(starbench::test::identical(physical, zero));
    for (double strength : {0.5, 1.0}) {
        p.set("strength", strength);
        auto balanced = input;
        duo().apply(balanced, p);
        const auto red = balanced.plane(0).back();
        const auto green = balanced.plane(1).back();
        const auto blue = balanced.plane(2).back();
        CHECK(green / blue == Catch::Approx(3.0));
        CHECK(2 * red / (green + blue) == Catch::Approx(std::pow(3.0, 1 - strength)));
    }

    // With no cyan structure the adjustment must not use a floor in place of a signal.
    std::ranges::fill(input.plane(1), 0.034F);
    std::ranges::fill(input.plane(2), 0.027F);
    auto fallback = input;
    starbench::ExecutionContext context;
    std::string warning;
    context.cautions = [&](std::string_view message) { warning = message; };
    duo().apply(fallback, p, context);
    CHECK_FALSE(warning.empty());
    p.set("mode", std::string("physical"));
    duo().apply(input, p);
    CHECK(starbench::test::identical(fallback, input));
}

TEST_CASE("duo narrowband: a step keeps its imported response curves", "[duo_narrowband]") {
    const Instrument camera("duo-history");
    auto p = Instrument::settings();
    p.set("front_filter", std::string("pair"));
    Image input(60, 60, 3);
    std::ranges::fill(input.samples(), 0.35F);
    starbench::Document document(input);
    document.apply(duo(), p);
    auto kept = document.history().back().process->parameter_set(duo());
    CHECK_FALSE(kept.text("kept_curves").empty());
    starbench::set_curve_folder(camera.folder / "empty");
    CHECK(duo().check(p));
    SECTION("archived factors") { CHECK_FALSE(kept.text("kept_response").empty()); }
    SECTION("older steps with just the imported curves") {
        kept.set("kept_response", std::string{});
    }
    REQUIRE_FALSE(duo().check(kept));
    duo().apply(input, kept);
    CHECK(starbench::test::identical(input, *document.layer_at(0).pixels()));
}

TEST_CASE("duo narrowband: Gaia recovers unequal gains and saves the final factors",
          "[duo_narrowband]") {
    auto p = response();
    p.set("factors", std::string("fit"));
    auto settings = starbench::colour_settings_of(p);
    REQUIRE(settings.options.line_reference);
    auto expected = *settings.options.line_reference;
    starbench::test::ColourFieldSpec spec;
    spec.camera = std::make_shared<starbench::CameraResponse>(settings.camera);
    const auto field = starbench::test::make_colour_field(spec);
    const starbench::test::MemoryCatalogue catalogue(field.sky, field.spectra);
    for (std::size_t c = 0; c < 3; ++c) {
        expected[c] *= spec.gains[c];
    }
    const auto least = *std::min_element(expected.begin(), expected.end());
    const auto fit = starbench::fit_colour_to_catalogue(field.image, p, catalogue);
    INFO(fit.refusal.value_or(""));
    REQUIRE_FALSE(fit.refusal);
    REQUIRE(fit.parameters);
    CHECK(fit.report.fit.used > 30);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(fit.factors[c] == Catch::Approx(least / expected[c]).epsilon(0.01));
    }
    // Add a broad nebular region to the stellar field. The history must store
    // the adjusted factors and replay them exactly once, without the catalogue.
    auto nebula = field.image;
    for (std::size_t c = 0; c < 3; ++c) {
        auto plane = nebula.plane(c);
        const double scale = c == 0 ? 0.06 : 0.02;
        for (auto& sample : plane.last(plane.size() / 2)) {
            sample += static_cast<float>(scale / fit.factors[c]);
        }
    }
    p.set("mode", std::string("balanced"));
    p.set("strength", 1.0);
    starbench::ExecutionContext context;
    context.catalogue = &catalogue;
    starbench::Document document(nebula);
    document.apply(duo(), p, context);
    const auto kept = document.history().back().process->parameter_set(duo());
    CHECK(kept.choice("factors") == "given");
    CHECK(kept.real("red_factor") / kept.real("green_factor") ==
          Catch::Approx(fit.factors[0] / fit.factors[1] / 3).epsilon(0.03));
    Image replay = nebula;
    duo().apply(replay, kept);
    CHECK(std::ranges::equal(replay.samples(), document.layer_at(0).pixels()->samples()));
}

TEST_CASE("duo narrowband: a Gaia step can refit with its original imported curves",
          "[duo_narrowband][kept_curves]") {
    const Instrument camera("duo-gaia-curves");
    auto p = Instrument::settings();
    p.set("factors", std::string("fit"));
    p.set("front_filter", std::string("pair"));
    starbench::test::ColourFieldSpec spec;
    spec.camera =
        std::make_shared<starbench::CameraResponse>(starbench::colour_settings_of(p).camera);
    const auto field = starbench::test::make_colour_field(spec);
    const starbench::test::MemoryCatalogue catalogue(field.sky, field.spectra);
    starbench::ExecutionContext context;
    context.catalogue = &catalogue;
    starbench::Document document(field.image);
    document.apply(duo(), p, context);
    auto kept = document.history().back().process->parameter_set(duo());
    REQUIRE(kept.choice("factors") == "given");
    CHECK(starbench::kept_dual_band_curves(kept).size() == 4);
    CHECK(kept.text("kept_response").empty());
#ifdef STARBENCH_TEST_XISF
    const auto file = camera.folder / "gaia.xisf";
    starbench::save_project(document, document.flattened_image(), file);
#endif
    starbench::set_curve_folder(camera.folder / "empty");
#ifdef STARBENCH_TEST_XISF
    const auto loaded = starbench::read_project(file);
    REQUIRE(loaded.document);
    const auto sequence = starbench::process_sequence(loaded.document->archive().steps);
    REQUIRE(sequence.steps.size() == 1);
    const auto saved = sequence.steps.front().parameter_set(duo());
    CHECK(saved == kept);
    kept = saved;
#endif
    REQUIRE(duo().check(p));
    auto replay = duo().result_for(field.image, kept);
    CHECK(std::ranges::equal(replay.samples(), document.layer_at(0).pixels()->samples()));
    auto refit = kept;
    refit.set("factors", std::string("fit"));
    REQUIRE_FALSE(duo().check(refit));
    const auto fit = starbench::fit_colour_to_catalogue(field.image, refit, catalogue);
    REQUIRE(fit.parameters);
    CHECK(*fit.parameters == kept);
}

TEST_CASE("duo narrowband: leakage in an O III and S II filter is no H-alpha band",
          "[duo_narrowband]") {
    const Instrument camera("duo-leak");
    const auto file = camera.folder / "leaky.csv";
    std::ofstream(file) << "wavelength_nm,value\n380,0\n496,0\n498,0.9\n504,0.9\n505,0\n"
                           "650,0\n653,0.00001\n660,0.00001\n661,0\n668,0\n669,0.9\n"
                           "675,0.9\n676,0\n720,0\n";
    starbench::CurveImportOptions options;
    options.identifier = "leaky";
    (void)starbench::import_curve_file(file, options);
    camera.add("low_peak", 0.03, 0.04);
    camera.add("weak_oxygen", 0.9, 0.001);
    for (const char* factors : {"response", "fit"}) {
        auto p = Instrument::settings();
        p.set("factors", std::string(factors));
        p.set("front_filter", std::string("leaky"));
        const auto problem = duo().check(p);
        REQUIRE(problem);
        CHECK(problem->find("10%") != std::string::npos);
        p.set("front_filter", std::string("weak_oxygen"));
        CHECK(duo().check(p));
        p.set("front_filter", std::string("low_peak"));
        CHECK_FALSE(duo().check(p));
    }
}

TEST_CASE("duo narrowband: balanced colours survive a quarter turn", "[duo_narrowband]") {
    auto p = response();
    p.set("mode", std::string("balanced"));
    p.set("strength", 1.0);
    // Filaments vary along only one axis. Their contrast must not be mistaken for
    // noise. Include a non-square crop with partial patches around its edges.
    for (const std::size_t width : {540U, 547U}) {
        const std::size_t height = 468;
        Image original(width, height, 3);
        Image rotated(height, width, 3);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double level =
                    0.1 + 0.07 * std::cos(2 * std::acos(-1.0) * static_cast<double>(x) / 54.0);
                for (std::size_t c = 0; c < 3; ++c) {
                    const float value = static_cast<float>(c == 0 ? 3 * level : level);
                    original.plane(c)[y * width + x] = value;
                    rotated.plane(c)[x * height + height - 1 - y] = value;
                }
            }
        }
        starbench::ExecutionContext context;
        std::string warning;
        context.cautions = [&](std::string_view text) { warning = text; };
        duo().apply(original, p, context);
        duo().apply(rotated, p, context);
        CHECK(warning.empty());
        for (std::size_t c = 0; c < 3; ++c) {
            const auto a = original.plane(c);
            const auto b = rotated.plane(c);
            bool same = true;
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    same = same && a[y * width + x] == b[x * height + height - 1 - y];
                }
            }
            CHECK(same);
        }
    }
}

#ifdef STARBENCH_TEST_XISF
TEST_CASE("duo narrowband: an archived response replays without the curve collection",
          "[duo_narrowband][project]") {
    const auto folder = starbench::test::fresh_directory("duo-replay");
    const auto file = folder / "result.xisf";
    auto p = response();
    p.set("mode", std::string("balanced"));
    Image input(90, 90, 3);
    std::ranges::fill(input.samples(), 0.1F);
    for (std::size_t c = 0; c < 3; ++c) {
        std::ranges::fill(input.plane(c).last(input.plane_size() / 2), c == 0 ? 0.4F : 0.2F);
    }
    starbench::Document document(input);
    document.apply(duo(), p);
    starbench::save_project(document, document.flattened_image(), file);

    // Replaying on a different nebula should remeasure its contrast.
    Image other = input;
    std::ranges::fill(other.plane(0).last(other.plane_size() / 2), 0.12F);
    const auto expected = duo().result_for(other, p);
    struct Restore {
        ~Restore() { starbench::set_shipped_curve_folder({}); }
    } restore;
    starbench::set_shipped_curve_folder(folder / "empty");
    REQUIRE(duo().check(p));
    const auto loaded = starbench::read_project(file);
    REQUIRE(loaded.document);
    const auto sequence = starbench::process_sequence(loaded.document->archive().steps);
    REQUIRE(sequence.steps.size() == 1);
    auto kept = sequence.steps.front().parameter_set(duo());
    CHECK(kept.text("kept_curves").empty());
    CHECK_FALSE(kept.text("kept_response").empty());
    auto damaged = kept;
    damaged.set("kept_response", kept.text("kept_response") + " 0.5");
    CHECK(duo().check(damaged));
    starbench::Document replay(input);
    replay.replay(sequence);
    CHECK(std::ranges::equal(replay.layer_at(0).pixels()->samples(),
                             document.layer_at(0).pixels()->samples()));
    starbench::Document different(other);
    different.replay(sequence);
    CHECK(std::ranges::equal(different.layer_at(0).pixels()->samples(), expected.samples()));
    kept.set("oiii_width", 12.0);
    CHECK(duo().check(kept));
    kept.set("oiii_width", p.real("oiii_width"));
    kept.set("factors", std::string("fit"));
    CHECK(duo().check(kept));
}
#endif
