// SPDX-License-Identifier: GPL-3.0-or-later

// The process spectrophotometric_colour_calibration with a catalogue in memory: synthetic fields
// of black-body stars whose spectra the catalogue has (plate_test_support.h), rendered through
// known curves with known channel gains, from which the calibration must give the factors back
// (within 1 %, for several white references, imported curves and narrowband filters); its
// refusals with what to do; solving first; the history, which keeps the factors and recomputes
// the step bit for bit without the catalogue; the curve choices, whose options are the curves
// available when they are asked for; the same result with any number of threads; and, against
// the fake archive, the magnitude limits it asks for (a dense field asked for about the stars it
// uses, fainter steps while too few have a spectrum) and a request without an answer, after
// which the next run asks only for what is missing.

#include "catalogue/service_chain.h"
#include "catalogue_test_support.h"
#include "plate_test_support.h"
#include "test_support.h"

#include <starbench/broadband_star_colour.h>
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/spectral_calibration.h>
#include <starbench/spectral_curves.h>
#include <starbench/synthetic_photometry.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;
using starbench::CatalogueColourCalibration;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::ColourField;
using starbench::test::ColourFieldSpec;
using starbench::test::make_colour_field;
using starbench::test::MemoryCatalogue;

namespace {

const Process& spcc() { return *starbench::find_process(starbench::colour_calibration_identifier); }

MemoryCatalogue catalogue_of(const ColourField& field) {
    return MemoryCatalogue(field.sky, field.spectra);
}

/// Each factor within a relative tolerance of the truth.
void check_factors(const std::array<double, 3>& found, const std::array<double, 3>& truth,
                   double tolerance) {
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c, found[c], truth[c]);
        CHECK(std::abs(found[c] / truth[c] - 1.0) < tolerance);
    }
}

/// A filter curve of a Gaussian profile written as a file, as a user imports one.
std::filesystem::path gaussian_filter_file(const std::filesystem::path& folder,
                                           const std::string& name, double centre, double width) {
    const std::filesystem::path file = folder / (name + ".csv");
    std::ofstream out(file);
    out << "wavelength_nm,transmission\n";
    for (int w = 340; w <= 900; w += 5) {
        const double t = std::exp(-0.5 * (w - centre) * (w - centre) / (width * width));
        out << w << ',' << (t < 1e-4 ? 0.0 : 0.95 * t) << '\n';
    }
    return file;
}

bool identical(const Image& a, const Image& b) { return starbench::test::identical(a, b); }

/// The same size and bit-identical samples; the metadata of a document's layer is its own.
bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::equal(a.samples().begin(), a.samples().end(), b.samples().begin(),
                      [](float x, float y) {
                          return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
                      });
}

} // namespace

TEST_CASE("the calibration gives the channel gains back for each white reference", "[spcc]") {
    const ColourField field = make_colour_field(ColourFieldSpec{});
    const MemoryCatalogue catalogue = catalogue_of(field);
    for (const char* white : {"galaxy_sb", "sun_measured", "black_body_6500", "flat_energy"}) {
        CAPTURE(white);
        ParameterSet settings = spcc().default_parameters();
        settings.set("white_reference", std::string(white));
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
        REQUIRE_FALSE(fit.refusal);
        CHECK(fit.warnings.empty());
        // Some stars of the field are left out as blended, faint or at the edge.
        CHECK(fit.spectrum_stars > 70);
        CHECK(fit.report.fit.used > 35);
        check_factors(fit.factors,
                      starbench::test::true_colour_factors(
                          *field.camera, *starbench::find_curve(white), ColourFieldSpec{}.gains),
                      0.01);
        REQUIRE(fit.parameters);
        CHECK(fit.parameters->choice("factors") == "given");
        CHECK(fit.parameters->real("red_factor") == fit.factors[0]);
        CHECK(fit.parameters->choice("white_reference") == white);
        CHECK_THAT(starbench::colour_calibration_summary(fit), ContainsSubstring("stars ("));
    }
}

TEST_CASE("applying the process fits and gives what the given factors give", "[spcc]") {
    const ColourField field = make_colour_field(ColourFieldSpec{});
    const MemoryCatalogue catalogue = catalogue_of(field);
    const ParameterSet settings = spcc().default_parameters();
    const CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE(fit.parameters);

    std::vector<std::string> messages;
    ExecutionContext context;
    context.catalogue = &catalogue;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    CHECK(spcc().needs_catalogue(settings));
    Image fitted = field.image;
    spcc().apply(fitted, settings, context);
    REQUIRE_FALSE(messages.empty());
    CHECK(messages.back() == starbench::colour_calibration_summary(fit));

    // The given factors need no catalogue.
    CHECK_FALSE(spcc().needs_catalogue(*fit.parameters));
    Image given = field.image;
    spcc().apply(given, *fit.parameters);
    CHECK(same_samples(fitted, given));
    // The fit leaves the settings it used in the header keywords (broadband_star_colour.h).
    CHECK_FALSE(starbench::remembered_calibration(given.metadata()));
    CHECK(starbench::remembered_calibration(fitted.metadata()));

    // Green keeps its level; red and blue change by their factors (before the background is
    // made neutral, which only adds an offset per channel).
    ParameterSet plain = *fit.parameters;
    plain.set("neutralise_background", false);
    Image scaled = field.image;
    spcc().apply(scaled, plain);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(scaled.at(100, 100, c) ==
              static_cast<float>(field.image.at(100, 100, c) * fit.factors[c]));
    }
}

TEST_CASE("SPCC measures the selected sky rectangle and corrects the entire field", "[spcc]") {
    Image image(32, 24, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::fill(image.plane(c).begin(), image.plane(c).end(), 0.5F);
        for (std::size_t y = 4; y < 8; ++y) {
            for (std::size_t x = 7; x < 12; ++x) {
                image.at(x, y, c) = static_cast<float>(c + 1) / 16.0F;
            }
        }
    }
    ParameterSet settings = spcc().default_parameters();
    settings.set_from_text("factors", "given");
    settings.set_from_text("background_area", "rectangle");
    settings.set_from_text("area_left", "7");
    settings.set_from_text("area_top", "4");
    settings.set_from_text("area_width", "5");
    settings.set_from_text("area_height", "4");
    settings.set("red_factor", 2.0);
    Image corrected = image;
    spcc().apply(corrected, settings);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::abs(corrected.at(8, 6, c) - 7.0 / 48.0) < 1e-7);
    }
    CHECK(std::abs(corrected.at(0, 0, 0) - (1.0 + 1.0 / 48.0)) < 1e-7);
    CHECK(std::abs(corrected.at(0, 0, 2) - (0.5 - 2.0 / 48.0)) < 1e-7);

    settings.set_from_text("area_width", "26");
    CHECK_THROWS_AS(spcc().apply(image, settings), starbench::ProcessError);
    settings.set("neutralise_background", false);
    spcc().apply(image, settings);
    CHECK(image.at(0, 0, 0) == 1.0F);
}

TEST_CASE("the calibration works with imported curves and with narrowband filters", "[spcc]") {
    const auto folder = starbench::test::fresh_directory("spcc-curves");
    starbench::set_curve_folder(folder / "store");
    struct Restore {
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;

    // An imported colour camera whose channels overlap.
    const std::array<std::string, 3> names{"my_red", "my_green", "my_blue"};
    const std::array<double, 3> centres{610.0, 535.0, 465.0};
    const std::array<double, 3> widths{45.0, 40.0, 35.0};
    starbench::CameraResponse camera;
    for (std::size_t c = 0; c < 3; ++c) {
        starbench::CurveImportOptions import;
        import.kind = starbench::CurveKind::filter;
        const starbench::Curve curve = starbench::import_curve_file(
            gaussian_filter_file(folder, names[c], centres[c], widths[c]), import);
        CHECK(curve.identifier() == names[c]);
        camera.channels[c] = starbench::ChannelResponse{names[c], {curve}};
    }
    camera.sensor = starbench::flat_quantum_efficiency();

    // The run-time options of the curve choices list the imported curves.
    const auto* red_filter = spcc().declaration().find_parameter("red_filter");
    REQUIRE(red_filter != nullptr);
    const auto options =
        starbench::choice_options(std::get<starbench::ChoiceParameter>(red_filter->kind));
    CHECK(std::any_of(options.begin(), options.end(),
                      [](const auto& option) { return option.identifier == "my_red"; }));
    CHECK(std::none_of(options.begin(), options.end(), [](const auto& option) {
        return option.identifier == "galaxy_sb" || option.identifier == "flat_qe";
    }));

    ColourFieldSpec spec;
    spec.camera = std::make_shared<starbench::CameraResponse>(camera);
    spec.gains = {1.3, 1.0, 0.45};
    const ColourField field = make_colour_field(spec);
    const MemoryCatalogue catalogue = catalogue_of(field);
    ParameterSet settings = spcc().default_parameters();
    settings.set("red_filter", std::string("my_red"));
    settings.set("green_filter", std::string("my_green"));
    settings.set("blue_filter", std::string("my_blue"));
    const CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE_FALSE(fit.refusal);
    check_factors(fit.factors,
                  starbench::test::true_colour_factors(camera, *starbench::find_curve("galaxy_sb"),
                                                       spec.gains),
                  0.01);

    // With a sensor's curve on top: three curves named as a colour sensor's channels are, whose
    // import did not say what they are, bring a caution; imported as channels they are refused,
    // and as filters they are as they should be.
    ParameterSet with_sensor = settings;
    with_sensor.set("sensor", std::string("starbench.sony_imx455_mono"));
    const auto says_twice = [&](const CatalogueColourCalibration& found) {
        return std::any_of(found.warnings.begin(), found.warnings.end(), [](const auto& warning) {
            return warning.find("may be those of a colour sensor's channels") != std::string::npos;
        });
    };
    CHECK_FALSE(says_twice(fit));
    CHECK(spcc().check(with_sensor) == std::nullopt);
    CHECK(says_twice(starbench::fit_colour_to_catalogue(field.image, with_sensor, catalogue)));
    const auto import_as = [&](starbench::CurveResponse response) {
        for (std::size_t c = 0; c < 3; ++c) {
            starbench::CurveImportOptions import;
            import.response = response;
            (void)starbench::import_curve_file(
                gaussian_filter_file(folder, names[c], centres[c], widths[c]), import, true);
        }
    };
    import_as(starbench::CurveResponse::colour_sensor);
    CHECK(spcc().check(settings) == std::nullopt);
    const std::optional<std::string> twice = spcc().check(with_sensor);
    REQUIRE(twice);
    CHECK_THAT(*twice, ContainsSubstring("already include the sensor's efficiency"));
    import_as(starbench::CurveResponse::filter);
    CHECK(spcc().check(with_sensor) == std::nullopt);
    CHECK_FALSE(
        says_twice(starbench::fit_colour_to_catalogue(field.image, with_sensor, catalogue)));

    // A curve that is gone: the choice still takes its name, which a settled step may hold, and
    // the check of a fit, which would read the curve, refuses it with what to do.
    CHECK(starbench::remove_imported_curve("my_red"));
    try {
        static_cast<void>(starbench::fit_colour_to_catalogue(field.image, settings, catalogue));
        FAIL("a fit read a curve that is gone");
    } catch (const starbench::ParameterError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("'my_red' of red_filter is not available"));
        CHECK_THAT(error.what(), ContainsSubstring("import it again"));
    }
    ParameterSet fresh = spcc().default_parameters();
    REQUIRE_NOTHROW(fresh.set("red_filter", std::string("my_red")));
    const std::optional<std::string> refused = spcc().check(fresh);
    REQUIRE(refused);
    CHECK_THAT(*refused, ContainsSubstring("'my_red' of red_filter is not available"));
    CHECK_THAT(*refused, ContainsSubstring("import it again"));
    // A settled step still names the curve its factors came from, and reads and runs without
    // it: given factors read no curve.
    ParameterSet settled = spcc().default_parameters();
    const auto& declared = settled.declaration().parameters;
    for (std::size_t i = 0; i < declared.size(); ++i) {
        REQUIRE_NOTHROW(settled.set(declared[i].identifier, fit.parameters->values()[i]));
    }
    CHECK(settled.choice("factors") == "given");
    CHECK(settled.choice("red_filter") == "my_red");
    CHECK(spcc().check(settled) == std::nullopt);
    starbench::Image balanced = field.image;
    REQUIRE_NOTHROW(spcc().apply(balanced, settled));
    // A name that is not one an imported curve can have is refused by the choice itself.
    CHECK_THROWS_AS(fresh.set("red_filter", std::string("no such curve")),
                    starbench::ParameterError);

    // Narrowband lines with the typical star neutral (red SII, green H-alpha, blue OIII).
    starbench::CameraResponse lines;
    lines.channels = {
        starbench::ChannelResponse{"red", {starbench::narrowband_filter(672.4, 7.0)}},
        starbench::ChannelResponse{"green", {starbench::narrowband_filter(656.28, 7.0)}},
        starbench::ChannelResponse{"blue", {starbench::narrowband_filter(500.68, 7.0)}}};
    lines.sensor = starbench::flat_quantum_efficiency();
    ColourFieldSpec narrow;
    narrow.camera = std::make_shared<starbench::CameraResponse>(lines);
    const ColourField narrow_field = make_colour_field(narrow);
    const MemoryCatalogue narrow_catalogue = catalogue_of(narrow_field);
    ParameterSet narrowband = spcc().default_parameters();
    narrowband.set("filters", std::string("narrowband"));
    const CatalogueColourCalibration reference =
        starbench::fit_colour_to_catalogue(narrow_field.image, narrowband, narrow_catalogue);
    REQUIRE_FALSE(reference.refusal);
    check_factors(reference.factors,
                  starbench::test::true_colour_factors(lines, *starbench::find_curve("galaxy_sb"),
                                                       narrow.gains),
                  0.01);
    narrowband.set("white_point", std::string("typical_star"));
    const CatalogueColourCalibration typical =
        starbench::fit_colour_to_catalogue(narrow_field.image, narrowband, narrow_catalogue);
    REQUIRE_FALSE(typical.refusal);
    CHECK(typical.factors[1] == 1.0);
}

TEST_CASE("the calibration refuses with what to do", "[spcc]") {
    const ParameterSet settings = spcc().default_parameters();

    SECTION("without a solution") {
        ColourFieldSpec spec;
        spec.solved = false;
        const ColourField field = make_colour_field(spec);
        const MemoryCatalogue catalogue = catalogue_of(field);
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
        REQUIRE(fit.refusal);
        CHECK_THAT(*fit.refusal, ContainsSubstring("no astrometric solution"));
        CHECK_THAT(*fit.refusal, ContainsSubstring("Process > Astrometry > Plate Solve"));
        CHECK(catalogue.queries() == 0);
        // Applied, it fails with the same sentence and leaves the image as it was.
        Image image = field.image;
        ExecutionContext context;
        context.catalogue = &catalogue;
        try {
            spcc().apply(image, settings, context);
            FAIL("no refusal");
        } catch (const starbench::ProcessError& error) {
            CHECK_THAT(error.what(),
                       ContainsSubstring("Spectrophotometric Colour Calibration: The image has "
                                         "no astrometric solution"));
        }
        CHECK(identical(image, field.image));
    }

    SECTION("a mono image") {
        const ColourField field = make_colour_field(ColourFieldSpec{});
        const MemoryCatalogue catalogue = catalogue_of(field);
        Image mono(field.image.width(), field.image.height(), 1);
        std::copy(field.image.plane(1).begin(), field.image.plane(1).end(), mono.plane(0).begin());
        mono.metadata() = field.image.metadata();
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(mono, settings, catalogue);
        REQUIRE(fit.refusal);
        CHECK_THAT(*fit.refusal, ContainsSubstring("needs a colour image of three channels"));
        ExecutionContext context;
        context.catalogue = &catalogue;
        CHECK_THROWS_WITH(spcc().apply(mono, settings, context),
                          ContainsSubstring("This image has 1 channel."));
        // Given factors act on any image, as a colour balance does.
        ParameterSet given = settings;
        given.set("factors", std::string("given"));
        CHECK_NOTHROW(spcc().apply(mono, given));
    }

    SECTION("too few stars with a spectrum, without the others") {
        ColourFieldSpec spec;
        spec.spectrum_share = 0.03;
        const ColourField field = make_colour_field(spec);
        const MemoryCatalogue catalogue = catalogue_of(field);
        ParameterSet spectra_only = settings;
        spectra_only.set("colour_index_stars", false);
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, spectra_only, catalogue);
        REQUIRE(fit.refusal);
        CHECK_THAT(*fit.refusal, ContainsSubstring("have a spectrum, and the fit needs at least "
                                                   "10"));
        CHECK(fit.field_stars > 70);
    }

    SECTION("a catalogue that cannot give the field") {
        const ColourField field = make_colour_field(ColourFieldSpec{});
        MemoryCatalogue catalogue = catalogue_of(field);
        catalogue.before_query = [](const starbench::ConeQuery&) {
            throw starbench::CatalogueError("the archive cannot be reached");
        };
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
        REQUIRE(fit.refusal);
        CHECK(*fit.refusal ==
              "The star catalogue cannot give the stars of the field: the archive cannot be "
              "reached");
    }

    SECTION("offline, with a cache that does not have the field") {
        const ColourField field = make_colour_field(ColourFieldSpec{});
        starbench::CatalogueSettings offline;
        offline.cache_folder = starbench::test::fresh_directory("spcc-empty-cache");
        const auto catalogue = starbench::open_star_catalogue(offline);
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, *catalogue);
        REQUIRE(fit.refusal);
        CHECK_THAT(*fit.refusal,
                   ContainsSubstring("The star catalogue cannot give the stars of the field: "));
    }

    SECTION("a stretched image") {
        ColourFieldSpec spec;
        spec.power = 0.4;
        const ColourField field = make_colour_field(spec);
        const MemoryCatalogue catalogue = catalogue_of(field);
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
        // The background is subtracted around each star, so the colours follow the expected
        // ones with a slope of about 0.75 rather than 0.4: within Largest slope, but warned
        // about for both colours.
        REQUIRE(fit.warnings.size() == 2);
        CHECK_THAT(fit.warnings[0], ContainsSubstring("(red over green) follow the expected ones "
                                                      "with a slope of 0.7"));
        CHECK_THAT(fit.warnings[1], ContainsSubstring("the image may be stretched"));
        CHECK(fit.report.fit.lines[1].slope < 0.85);
    }

    SECTION("without a catalogue") {
        const ColourField field = make_colour_field(ColourFieldSpec{});
        Image image = field.image;
        CHECK_THROWS_WITH(spcc().apply(image, settings),
                          ContainsSubstring("none was given. Run it where the catalogue is "
                                            "opened for it"));
    }

    SECTION("cancelled") {
        const ColourField field = make_colour_field(ColourFieldSpec{});
        MemoryCatalogue catalogue = catalogue_of(field);
        std::atomic<bool> cancel{false};
        catalogue.before_query = [&](const starbench::ConeQuery&) { cancel = true; };
        ExecutionContext context;
        context.catalogue = &catalogue;
        context.cancel = &cancel;
        Image image = field.image;
        CHECK_THROWS_AS(spcc().apply(image, settings, context), starbench::ProcessCancelled);
        CHECK(identical(image, field.image));
    }
}

TEST_CASE("channels that cannot be told apart and a sensor counted twice are refused", "[spcc]") {
    ParameterSet settings = spcc().default_parameters();
    CHECK(spcc().check(settings) == std::nullopt);

    // The same filter in all three channels: the mistake of a filter in front of a colour
    // camera chosen for each channel.
    const std::string filter = "spcc.optolong_l-pro_light_pollution";
    for (const char* channel : {"red_filter", "green_filter", "blue_filter"}) {
        settings.set(channel, filter);
    }
    std::optional<std::string> problem = spcc().check(settings);
    REQUIRE(problem);
    CHECK_THAT(*problem, StartsWith("Red, green and blue have the same filter curve"));
    CHECK_THAT(*problem, ContainsSubstring("Filter in front"));
    // Two alike are named.
    settings.set("red_filter", std::string("ideal_red"));
    problem = spcc().check(settings);
    REQUIRE(problem);
    CHECK_THAT(*problem, StartsWith("Green and blue have the same filter curve"));
    settings.set("green_filter", std::string("ideal_green"));
    settings.set("red_filter", filter);
    problem = spcc().check(settings);
    REQUIRE(problem);
    CHECK_THAT(*problem, StartsWith("Red and blue have the same filter curve"));
    // Given factors read no curve: a step of the history with such settings is replayed.
    settings.set("factors", std::string("given"));
    CHECK(spcc().check(settings) == std::nullopt);

    // Narrowband lines alike.
    settings = spcc().default_parameters();
    settings.set("filters", std::string("narrowband"));
    CHECK(spcc().check(settings) == std::nullopt);
    settings.set("green_centre", settings.real("red_centre"));
    settings.set("green_width", settings.real("red_width"));
    problem = spcc().check(settings);
    REQUIRE(problem);
    CHECK_THAT(*problem, StartsWith("Red and green have the same narrowband line"));
    // The same centres under Filter curves do not count: the lines are not used there.
    settings.set("filters", std::string("curves"));
    CHECK(spcc().check(settings) == std::nullopt);

    // The channels of a colour sensor with a sensor's curve on top.
    settings = spcc().default_parameters();
    settings.set("red_filter", std::string("spcc.sony_imx571.red"));
    settings.set("green_filter", std::string("spcc.sony_imx571.green"));
    settings.set("blue_filter", std::string("spcc.sony_imx571.blue"));
    CHECK(spcc().check(settings) == std::nullopt);
    settings.set("front_filter", filter);
    CHECK(spcc().check(settings) == std::nullopt);
    settings.set("sensor", std::string("starbench.sony_imx455_mono"));
    problem = spcc().check(settings);
    REQUIRE(problem);
    CHECK_THAT(*problem, ContainsSubstring("already include the sensor's efficiency"));
    CHECK_THAT(*problem, ContainsSubstring("Kind of camera: Colour camera"));
    // A mono camera's filters with its sensor are as they should be.
    settings.set("red_filter", std::string("ideal_red"));
    settings.set("green_filter", std::string("ideal_green"));
    settings.set("blue_filter", std::string("ideal_blue"));
    CHECK(spcc().check(settings) == std::nullopt);
}

TEST_CASE("an image without a solution is solved first when asked", "[spcc]") {
    ColourFieldSpec spec;
    spec.solved = false;
    spec.stars = 400;
    const ColourField field = make_colour_field(spec);
    const MemoryCatalogue catalogue = catalogue_of(field);
    ParameterSet settings = spcc().default_parameters();
    settings.set("solve_first", true);
    const CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE_FALSE(fit.refusal);
    REQUIRE(fit.solved);
    CHECK(starbench::test::pixel_error(fit.solved->coordinates, field.truth, spec.width,
                                       spec.height) < 0.5);
    check_factors(fit.factors,
                  starbench::test::true_colour_factors(
                      *field.camera, *starbench::find_curve("galaxy_sb"), spec.gains),
                  0.01);

    // Applied, the result carries the solution in its header keywords.
    ExecutionContext context;
    context.catalogue = &catalogue;
    Image image = field.image;
    spcc().apply(image, settings, context);
    const auto reading = starbench::read_world_coordinates(image.metadata());
    REQUIRE(reading.solution);
    CHECK(starbench::test::pixel_error(*reading.solution, field.truth, spec.width, spec.height) <
          0.5);
}

TEST_CASE("the history keeps the factors and recomputes the step without the catalogue",
          "[spcc][document]") {
    const ColourField field = make_colour_field(ColourFieldSpec{});
    const MemoryCatalogue catalogue = catalogue_of(field);
    const CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, spcc().default_parameters(), catalogue);
    REQUIRE(fit.parameters);

    // Room for one image in memory: the original, which cannot be recomputed. The image after
    // the calibration, replaced by a second step, is computed again on undo and redo.
    const std::size_t bytes = field.image.samples().size() * sizeof(float);
    starbench::HistorySettings history;
    history.memory_budget = bytes;
    history.recompute_limit = 1000.0;
    starbench::HistoryStorage storage(history);
    starbench::Document document(field.image, storage);
    document.apply(spcc(), *fit.parameters);
    const Image after = *document.layer_at(0).pixels();
    Image expected = field.image;
    spcc().apply(expected, *fit.parameters);
    CHECK(same_samples(after, expected));
    const ParameterSet invert = starbench::find_process("invert")->default_parameters();
    document.apply(*starbench::find_process("invert"), invert);
    storage.wait_until_idle();
    CHECK(document.state_info(1).location == starbench::StateLocation::recomputed);

    document.undo();
    CHECK(same_samples(*document.layer_at(0).pixels(), after));
    document.undo();
    CHECK(same_samples(*document.layer_at(0).pixels(), field.image));
    document.redo();
    CHECK(same_samples(*document.layer_at(0).pixels(), after));
    document.redo();

    // The recorded step holds the factors; replayed elsewhere it gives the same pixels.
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 2);
    const ParameterSet recorded = sequence.steps[0].parameter_set(spcc());
    CHECK(recorded == *fit.parameters);
    starbench::Document other(field.image);
    other.replay(sequence);
    Image inverted = after;
    starbench::find_process("invert")->apply(inverted, invert);
    CHECK(same_samples(*other.layer_at(0).pixels(), inverted));

    // A step applied with the catalogue is settled first: the history keeps the fitted factors
    // and computes it again without the catalogue. What the fit found reaches the caller.
    starbench::Document asked(field.image, storage);
    ExecutionContext context;
    context.catalogue = &catalogue;
    std::any found;
    context.findings = [&](const std::any& findings) { found = findings; };
    asked.apply(spcc(), spcc().default_parameters(), context);
    CHECK(same_samples(*asked.layer_at(0).pixels(), after));
    CHECK(asked.process_sequence().steps[0].parameter_set(spcc()) == *fit.parameters);
    using Findings = std::shared_ptr<const CatalogueColourCalibration>;
    REQUIRE(std::any_cast<Findings>(&found) != nullptr);
    CHECK(std::any_cast<Findings>(found)->factors == fit.factors);
    asked.apply(*starbench::find_process("invert"), invert);
    storage.wait_until_idle();
    CHECK(asked.state_info(1).location == starbench::StateLocation::recomputed);

    // Without a catalogue the settings that fit are refused, and the document stays.
    CHECK_THROWS_WITH(asked.apply(spcc(), spcc().default_parameters()),
                      ContainsSubstring("none was given"));
    CHECK(asked.history().size() == 2);

    // A solution found on the way becomes the document's.
    ColourFieldSpec unsolved_spec;
    unsolved_spec.solved = false;
    const ColourField unsolved = make_colour_field(unsolved_spec);
    const MemoryCatalogue unsolved_catalogue = catalogue_of(unsolved);
    starbench::Document solving(unsolved.image);
    ParameterSet solve_first = spcc().default_parameters();
    solve_first.set("solve_first", true);
    ExecutionContext solving_context;
    solving_context.catalogue = &unsolved_catalogue;
    solving.apply(spcc(), solve_first, solving_context);
    CHECK(starbench::read_world_coordinates(solving.metadata()).solution.has_value());
    CHECK(solving.process_sequence().steps[0].parameter_set(spcc()).choice("factors") == "given");

    // It cannot be an adjustment layer.
    CHECK_THROWS_WITH(document.add_adjustment_layer(spcc(), *fit.parameters, "SPCC", 1),
                      ContainsSubstring("cannot be an adjustment layer"));
}

TEST_CASE("the calibration does not depend on the number of threads", "[spcc]") {
    const ColourField field = make_colour_field(ColourFieldSpec{});
    const MemoryCatalogue catalogue = catalogue_of(field);
    const ParameterSet settings = spcc().default_parameters();
    ExecutionContext one;
    one.thread_limit = 1;
    const CatalogueColourCalibration serial =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue, one);
    const CatalogueColourCalibration parallel =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE(serial.parameters);
    CHECK(serial.factors == parallel.factors);
    CHECK(serial.report.fit.used == parallel.report.fit.used);
}

namespace {

/// A catalogue that hands the queries to another and records each with its last figures and how
/// many of its stars have a spectrum.
class RecordingCatalogue : public starbench::StarCatalogue {
  public:
    struct Asked {
        starbench::ConeQuery query;
        starbench::CatalogueProgress figures;
        std::size_t stars = 0;
        std::size_t with_spectrum = 0;
    };

    explicit RecordingCatalogue(const starbench::StarCatalogue& inner) : inner_(inner) {}

    [[nodiscard]] starbench::ConeResult
    query(const starbench::ConeQuery& query,
          const starbench::QueryControl& control = {}) const override {
        Asked asked;
        asked.query = query;
        starbench::QueryControl recording = control;
        recording.figures = [&](const starbench::CatalogueProgress& figures) {
            asked.figures = figures;
            if (control.figures) {
                control.figures(figures);
            }
        };
        starbench::ConeResult result = inner_.query(query, recording);
        asked.stars = result.stars.size();
        for (const auto& star : result.stars) {
            asked.with_spectrum += star.source.has_spectrum ? 1 : 0;
        }
        asked_.push_back(std::move(asked));
        return result;
    }

    [[nodiscard]] const std::vector<Asked>& asked() const { return asked_; }

  private:
    const starbench::StarCatalogue& inner_;
    mutable std::vector<Asked> asked_;
};

/// The fake archive with the sky of the field and more, giving the field's spectra.
std::shared_ptr<starbench::test::FakeArchive>
archive_of(const ColourField& field, const std::vector<starbench::CatalogueSource>& more = {}) {
    std::vector<starbench::CatalogueSource> sky = field.sky;
    sky.insert(sky.end(), more.begin(), more.end());
    auto fake = std::make_shared<starbench::test::FakeArchive>(std::move(sky));
    fake->spectrum_of = [spectra = field.spectra](std::int64_t source_id) {
        const auto found = spectra.find(source_id);
        return found != spectra.end() ? found->second : starbench::test::fake_spectrum(source_id);
    };
    return fake;
}

std::unique_ptr<starbench::StarCatalogue>
online(const std::filesystem::path& cache, std::shared_ptr<starbench::test::FakeArchive> fake) {
    starbench::CatalogueSettings settings;
    settings.cache_folder = cache;
    settings.transport = std::move(fake);
    return starbench::open_star_catalogue(settings);
}

ParameterSet with_most_stars(std::int64_t most) {
    ParameterSet settings = spcc().default_parameters();
    settings.set("most_stars", most);
    return settings;
}

} // namespace

TEST_CASE("the calibration asks a dense field for about the stars it uses", "[spcc]") {
    const ColourField field = make_colour_field(ColourFieldSpec{});
    // Behind the field the faint stars of a dense part of the sky, which the image does not show:
    // many times the stars of the field, all fainter than the first limit.
    auto background =
        starbench::test::random_cone(ColourFieldSpec{}.centre, 0.4, 30000, 5, 1'000'000);
    for (std::size_t i = 0; i < background.size(); ++i) {
        auto& source = background[i];
        source.g = 13.6F + 1.4F * static_cast<float>(i % 1000) / 1000.0F;
        source.bp = source.g + 0.3F;
        source.rp = source.g - 0.5F;
        source.has_spectrum = true;
    }
    const auto fake = archive_of(field, background);
    const auto archive_catalogue =
        online(starbench::test::fresh_directory("spcc_dense_field"), fake);
    const RecordingCatalogue catalogue(*archive_catalogue);
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    const CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, with_most_stars(40), catalogue, context);
    REQUIRE_FALSE(fit.refusal);

    // 0.12 square degrees expected to hold twice 40 stars at three times the mean density: down
    // to G = 13.5, where the field has enough stars with a spectrum; no step further down.
    const auto& asked = catalogue.asked();
    REQUIRE(asked.size() == 2);
    CHECK(asked[0].query.magnitude_limit == 13.5);
    CHECK_FALSE(asked[0].query.spectra);
    CHECK(asked[0].with_spectrum >= 40);
    CHECK(asked[1].query.spectra);
    CHECK(asked[1].query.max_sources == 40);
    CHECK(asked[1].query.magnitude_limit == 13.5);
    CHECK(fit.magnitude_limit == 13.5);
    CHECK(fit.spectrum_stars <= 40);
    // The rows received are those of the field's own stars, not the tens of thousands down to
    // the limit of the settings; the spectra are one request.
    const std::size_t rows = asked[0].figures.sources + asked[1].figures.sources;
    CHECK(rows < 300);
    CHECK(starbench::test::expected_ids(fake->sky(), asked[0].query).size() < 300);
    starbench::ConeQuery whole = asked[0].query;
    whole.magnitude_limit = 15.0;
    whole.accept = nullptr;
    CHECK(starbench::test::expected_ids(fake->sky(), whole).size() > 10000);
    CHECK(fake->spectrum_requests() == 1);
    // Only stars in the image.
    for (const auto& star : fit.stars) {
        CHECK(star.position.x >= 0.0);
        CHECK(star.position.y >= 0.0);
        CHECK(star.position.x < static_cast<double>(ColourFieldSpec{}.width));
        CHECK(star.position.y < static_cast<double>(ColourFieldSpec{}.height));
    }
    // The messages say the limit and the requests.
    CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
        return message.find("down to G = 13.5") != std::string::npos;
    }));
    CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
        return message.find("Asking for the stars of") != std::string::npos &&
               message.find("(request 1 of ") != std::string::npos;
    }));
}

TEST_CASE("a field the archive cuts short gives the depth its stars reach", "[spcc]") {
    /// The answers of another catalogue, of the stars down to a G only, as an archive that
    /// limits its rows gives those of a dense field.
    class CutCatalogue : public starbench::StarCatalogue {
      public:
        CutCatalogue(const starbench::StarCatalogue& inner, double depth)
            : inner_(inner), depth_(depth) {}
        [[nodiscard]] starbench::ConeResult
        query(const starbench::ConeQuery& query,
              const starbench::QueryControl& control = {}) const override {
            starbench::ConeResult result = inner_.query(query, control);
            std::erase_if(result.stars, [this](const starbench::CatalogueStar& star) {
                return star.source.g > depth_;
            });
            result.complete_through = std::min(result.complete_through, depth_);
            return result;
        }

      private:
        const starbench::StarCatalogue& inner_;
        double depth_;
    };
    const ColourField field = make_colour_field(ColourFieldSpec{});
    const MemoryCatalogue whole = catalogue_of(field);
    const CutCatalogue catalogue(whole, 12.5);
    const auto says_cut = [](const CatalogueColourCalibration& fit) {
        return std::any_of(
            fit.warnings.begin(), fit.warnings.end(), [](const std::string& warning) {
                return warning.find("only down to G = 12.5, not down to G = ") != warning.npos;
            });
    };

    // Fewer stars than the calibration wants: it says so.
    const CatalogueColourCalibration few =
        starbench::fit_colour_to_catalogue(field.image, spcc().default_parameters(), catalogue);
    REQUIRE_FALSE(few.refusal);
    CHECK(few.magnitude_limit == 12.5);
    CHECK(says_cut(few));

    // As many as it wants, the brightest: nothing is missing.
    const CatalogueColourCalibration enough =
        starbench::fit_colour_to_catalogue(field.image, with_most_stars(40), catalogue);
    REQUIRE_FALSE(enough.refusal);
    CHECK(enough.magnitude_limit == 12.5);
    CHECK_FALSE(says_cut(enough));
}

TEST_CASE("the calibration goes fainter while too few stars have a spectrum", "[spcc]") {
    ColourFieldSpec spec;
    spec.stars = 600;
    spec.faintest = 17.0;
    spec.spectrum_share = 0.3;
    const ColourField field = make_colour_field(spec);
    const auto fake = archive_of(field);
    const auto archive_catalogue = online(starbench::test::fresh_directory("spcc_fainter"), fake);
    const RecordingCatalogue catalogue(*archive_catalogue);
    // Only the stars with a spectrum count; with the others every star of the field would.
    ParameterSet settings = with_most_stars(60);
    settings.set("colour_index_stars", false);
    const CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    const auto& asked = catalogue.asked();
    REQUIRE(asked.size() >= 3);
    // The queries for the stars of the field, then the one for the spectra.
    const std::size_t steps = asked.size() - 1;
    for (std::size_t i = 0; i < steps; ++i) {
        CAPTURE(i, asked[i].query.magnitude_limit, asked[i].with_spectrum);
        CHECK_FALSE(asked[i].query.spectra);
        CHECK(asked[i].query.magnitude_limit <= 15.0);
        // At least half a magnitude further down, or down to the limit of the settings.
        if (i > 0) {
            CHECK((asked[i].query.magnitude_limit >= asked[i - 1].query.magnitude_limit + 0.5 ||
                   (asked[i].query.magnitude_limit == 15.0 &&
                    asked[i - 1].query.magnitude_limit < 15.0)));
        }
        // Each step further down because the one before had too few.
        if (i + 1 < steps) {
            CHECK(asked[i].with_spectrum < 60);
        }
    }
    CHECK(asked.front().query.magnitude_limit < 15.0);
    CHECK(asked.back().query.spectra);
    CHECK(asked.back().query.magnitude_limit == asked[steps - 1].query.magnitude_limit);
    CHECK(fit.magnitude_limit == asked[steps - 1].query.magnitude_limit);
    // A step asks again only for the tiles' fainter stars; nothing is fetched twice for the
    // spectra.
    CHECK(asked.back().figures.requests_sent == fake->spectrum_requests());
}

TEST_CASE("a calibration whose request gets no answer keeps what came and goes on from there",
          "[spcc]") {
    ColourFieldSpec spec;
    spec.stars = 600;
    const ColourField field = make_colour_field(spec);
    // Without the stars without a spectrum, which would calibrate without the spectra (below).
    ParameterSet settings = with_most_stars(120);
    settings.set("colour_index_stars", false);
    const auto fake = archive_of(field);

    // The requests of the whole run, without failures.
    {
        const auto catalogue = online(starbench::test::fresh_directory("spcc_time_out_dry"), fake);
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, *catalogue);
        REQUIRE_FALSE(fit.refusal);
        REQUIRE(fake->spectrum_requests() == 3);
    }
    const std::size_t tile_requests = fake->tile_requests();

    // The second request for spectra gets no answer in time from any service of the chain: the
    // calibration fails at once with each service's reason.
    const auto cache = starbench::test::fresh_directory("spcc_time_out");
    const auto catalogue = online(cache, fake);
    fake->reset_counts();
    fake->time_out(tile_requests + 2, starbench::test::services_without_files());
    const CatalogueColourCalibration failed =
        starbench::fit_colour_to_catalogue(field.image, settings, *catalogue);
    REQUIRE(failed.refusal);
    CHECK_THAT(*failed.refusal,
               ContainsSubstring("The star catalogue cannot give the stars of the field: The "
                                 "request 2 of 3, for the sampled spectra of 50 stars, failed: "
                                 "no online service could answer: the Gaia archive of ESA "
                                 "(gea.esac.esa.int): no answer from gea.esac.esa.int in time "
                                 "(within 20 seconds); VizieR at the CDS in Strasbourg "
                                 "(vizier.cds.unistra.fr): no answer from "
                                 "vizier.cds.unistra.fr in time") &&
                   ContainsSubstring("What the requests before it fetched (the spectra of 50 "
                                     "stars) is kept in the cache"));
    CHECK(fake->spectrum_requests() == 2);
    CHECK(starbench::describe_catalogue(cache).tiles > 0);

    // The next Apply asks only for what is missing.
    fake->reset_counts();
    const CatalogueColourCalibration again =
        starbench::fit_colour_to_catalogue(field.image, settings, *catalogue);
    REQUIRE_FALSE(again.refusal);
    CHECK(fake->tile_requests() == 0);
    CHECK(fake->spectrum_requests() == 2);

    // With the stars without a spectrum, the same failure leaves every star to its colour
    // index: factors with a warning that says why, instead of a refusal.
    fake->reset_counts();
    fake->time_out(tile_requests + 2, starbench::test::services_without_files());
    const auto fresh = online(starbench::test::fresh_directory("spcc_time_out_colours"), fake);
    settings.set("colour_index_stars", true);
    const CatalogueColourCalibration fallen_back =
        starbench::fit_colour_to_catalogue(field.image, settings, *fresh);
    REQUIRE_FALSE(fallen_back.refusal);
    CHECK(fallen_back.spectrum_stars == 0);
    CHECK(fallen_back.colour_index_stars == 120);
    REQUIRE_FALSE(fallen_back.warnings.empty());
    CHECK_THAT(fallen_back.warnings.front(),
               ContainsSubstring("The catalogue could not give the spectra (The request 2 of 3, "
                                 "for the sampled spectra of 50 stars, failed") &&
                   ContainsSubstring("so every star was calibrated through its colour index"));
    check_factors(fallen_back.factors,
                  starbench::test::true_colour_factors(
                      *field.camera, *starbench::find_curve("galaxy_sb"), spec.gains),
                  0.01);
}

// --- Stars without a spectrum -------------------------------------------------------------------

namespace {

/// The factors' largest relative error against the truth of a field.
double factor_error(const std::array<double, 3>& found, const ColourField& field,
                    const ColourFieldSpec& spec) {
    const std::array<double, 3> truth = starbench::test::true_colour_factors(
        *field.camera, *starbench::find_curve("galaxy_sb"), spec.gains);
    double error = 0.0;
    for (std::size_t c = 0; c < 3; ++c) {
        error = std::max(error, std::abs(found[c] / truth[c] - 1.0));
    }
    return error;
}

/// A field of 400 stars of which about 40 % have a spectrum.
ColourFieldSpec mixed_field() {
    ColourFieldSpec spec;
    spec.stars = 400;
    spec.spectrum_share = 0.4;
    spec.seed = 7;
    return spec;
}

/// The stars of a field in its image as calibrate_colour_from_spectra takes them: with their
/// spectra where the catalogue has one, and their magnitudes.
std::vector<starbench::SpectralStar> spectral_stars(const ColourField& field) {
    std::vector<starbench::SpectralStar> stars;
    for (const starbench::CatalogueSource& source : field.sky) {
        const auto pixel = field.truth.sky_to_pixel(source.position);
        if (!pixel || pixel->x < 0.0 || pixel->y < 0.0 ||
            pixel->x >= static_cast<double>(field.image.width()) ||
            pixel->y >= static_cast<double>(field.image.height())) {
            continue;
        }
        starbench::SpectralStar star;
        star.position = {pixel->x, pixel->y};
        if (const auto found = field.spectra.find(source.source_id); found != field.spectra.end()) {
            star.fluxes.assign(found->second.flux.begin(), found->second.flux.end());
        }
        star.g = source.g;
        star.bp = source.bp;
        star.rp = source.rp;
        stars.push_back(std::move(star));
    }
    return stars;
}

} // namespace

TEST_CASE("the option for stars without a spectrum", "[spcc]") {
    const starbench::ParameterDeclaration* declaration = nullptr;
    for (const auto& candidate : spcc().declaration().parameters) {
        if (candidate.identifier == "colour_index_stars") {
            declaration = &candidate;
        }
    }
    REQUIRE(declaration != nullptr);
    CHECK(declaration->label == "Use stars without a spectrum");
    CHECK(declaration->group == "Stars");
    CHECK_FALSE(declaration->help.empty());
    CHECK(spcc().default_parameters().boolean("colour_index_stars"));
    CHECK(starbench::colour_settings_of(spcc().default_parameters()).options.colour_index_stars);
}

TEST_CASE("black-body stars give the same factors from their colour indices as from their "
          "spectra",
          "[spcc]") {
    // The same stars and the same image; once the catalogue has every spectrum, once none.
    ColourFieldSpec spec;
    const ColourField with_spectra = make_colour_field(spec);
    spec.spectrum_share = 0.0;
    const ColourField without = make_colour_field(spec);
    REQUIRE(identical(with_spectra.image, without.image));
    REQUIRE(without.spectra.empty());
    const ParameterSet settings = spcc().default_parameters();
    const MemoryCatalogue all = catalogue_of(with_spectra);
    const MemoryCatalogue none = catalogue_of(without);
    const CatalogueColourCalibration spectra =
        starbench::fit_colour_to_catalogue(with_spectra.image, settings, all);
    const CatalogueColourCalibration colours =
        starbench::fit_colour_to_catalogue(without.image, settings, none);
    REQUIRE_FALSE(spectra.refusal);
    REQUIRE_FALSE(colours.refusal);
    // The black bodies of the colour indices are the stars' own up to the hot end of the
    // relation (10700 K; a few stars are hotter): within 0.5 % of the factors of the spectra,
    // and within 1 % of the truth.
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c, spectra.factors[c], colours.factors[c]);
        CHECK(std::abs(colours.factors[c] / spectra.factors[c] - 1.0) < 0.005);
    }
    CHECK(factor_error(colours.factors, without, spec) < 0.01);

    // No spectrum at all: said in the warnings and the summary.
    CHECK(colours.spectrum_stars == 0);
    CHECK(colours.colour_index_stars == spectra.spectrum_stars);
    CHECK(colours.report.spectrum_used == 0);
    CHECK(colours.report.colour_index_used == colours.report.fit.used);
    CHECK_FALSE(colours.report.colour_index.relation.fitted);
    CHECK_FALSE(colours.report.colour_index.uncertainty_measured);
    CHECK(colours.report.colour_index.uncertainty[0] == 0.05);
    REQUIRE(colours.warnings.size() == 1);
    CHECK_THAT(colours.warnings[0], ContainsSubstring("No star in the image has a spectrum"));
    const std::string summary = starbench::colour_calibration_summary(colours);
    CHECK_THAT(summary, ContainsSubstring("None of them had a spectrum: all were calibrated as "
                                          "black bodies of the temperature of their colour "
                                          "index BP - RP"));
    for (std::size_t i = 0; i < colours.stars.size(); ++i) {
        CHECK_FALSE(colours.stars[i].spectrum);
        CHECK(std::isfinite(colours.stars[i].bp_rp));
        CHECK((colours.report.expected_from[i] == starbench::ExpectedColour::black_body));
    }
    CHECK_THAT(starbench::colour_calibration_summary(spectra),
               ContainsSubstring("All of them had a spectrum."));
}

TEST_CASE("a field of stars with and without a spectrum", "[spcc]") {
    const ColourFieldSpec spec = mixed_field();
    const ColourField field = make_colour_field(spec);
    const MemoryCatalogue catalogue = catalogue_of(field);
    ParameterSet settings = spcc().default_parameters();
    const CatalogueColourCalibration both =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    settings.set("colour_index_stars", false);
    const CatalogueColourCalibration spectra_only =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE_FALSE(both.refusal);
    REQUIRE_FALSE(spectra_only.refusal);
    // The same stars with a spectrum, and more stars besides.
    CHECK(both.spectrum_stars == spectra_only.spectrum_stars);
    CHECK(both.colour_index_stars > 50);
    CHECK(both.report.spectrum_used > 15);
    CHECK(both.report.colour_index_used > 30);
    CHECK(both.report.fit.used == both.report.spectrum_used + both.report.colour_index_used);
    CHECK(both.report.fit.used > spectra_only.report.fit.used);
    CHECK(spectra_only.colour_index_stars == 0);
    CHECK(spectra_only.report.colour_index_used == 0);
    // The stars with a spectrum calibrate the field's relation; the others go through it with
    // the scatter it leaves (at least 0.01).
    const starbench::ColourIndexReport& index = both.report.colour_index;
    REQUIRE(index.relation.fitted);
    CHECK(index.relation.stars >= 20);
    CHECK(index.uncertainty_measured);
    CHECK(index.uncertainty[0] >= 0.01);
    CHECK(index.uncertainty[0] < 0.05);
    // Stars with a spectrum first, in both lists.
    for (std::size_t i = 0; i < both.stars.size(); ++i) {
        const bool spectrum = i < both.spectrum_stars;
        CHECK(both.stars[i].spectrum == spectrum);
        CHECK((both.report.expected_from[i] == (spectrum
                                                    ? starbench::ExpectedColour::spectrum
                                                    : starbench::ExpectedColour::field_relation)));
    }
    CHECK(factor_error(both.factors, field, spec) < 0.01);
    CHECK(factor_error(spectra_only.factors, field, spec) < 0.01);
    const std::string summary = starbench::colour_calibration_summary(both);
    CHECK_THAT(summary, ContainsSubstring(" had a spectrum, "));
    CHECK_THAT(summary, ContainsSubstring("calibrated through their colour index BP - RP and the "
                                          "relation the stars with a spectrum show."));
    CHECK(both.warnings.empty());

    // Too few spectra for a relation: plain black bodies, with the default uncertainty.
    ColourFieldSpec sparse = spec;
    sparse.spectrum_share = 0.05;
    const ColourField sparse_field = make_colour_field(sparse);
    const MemoryCatalogue sparse_catalogue = catalogue_of(sparse_field);
    const CatalogueColourCalibration few = starbench::fit_colour_to_catalogue(
        sparse_field.image, spcc().default_parameters(), sparse_catalogue);
    REQUIRE_FALSE(few.refusal);
    CHECK(few.spectrum_stars > 0);
    CHECK_FALSE(few.report.colour_index.relation.fitted);
    CHECK_FALSE(few.report.colour_index.relation.reason.empty());
    CHECK(few.report.colour_index.uncertainty[1] == 0.05);
    CHECK(factor_error(few.factors, sparse_field, sparse) < 0.01);
    CHECK_THAT(starbench::colour_calibration_summary(few),
               ContainsSubstring("calibrated as black bodies of the temperature of their colour "
                                 "index BP - RP."));
}

TEST_CASE("in a reddened field the field's relation beats plain black bodies", "[spcc]") {
    // Every star dimmed by 1.5 magnitudes at 550 nm, by a law that bends its spectrum unlike a
    // cooler black body; its BP - RP redder to match.
    ColourFieldSpec spec = mixed_field();
    spec.extinction = 1.5;
    const ColourField field = make_colour_field(spec);
    const std::vector<starbench::SpectralStar> stars = spectral_stars(field);
    const starbench::CatalogueColourSettings settings =
        starbench::colour_settings_of(spcc().default_parameters());
    const auto calibrate = [&](bool relation) {
        starbench::SpectralColourOptions options = settings.options;
        options.field_relation = relation;
        return starbench::calibrate_colour_from_spectra(
            field.image, starbench::gaia_xp_wavelengths(), stars, settings.camera,
            settings.white_reference, options);
    };
    const starbench::SpectralColourReport related = calibrate(true);
    const starbench::SpectralColourReport plain = calibrate(false);
    REQUIRE_FALSE(related.fit.refusal);
    REQUIRE_FALSE(plain.fit.refusal);
    REQUIRE(related.colour_index.relation.fitted);
    CHECK_FALSE(plain.colour_index.relation.fitted);
    CHECK(related.colour_index_used > 30);
    // Plain black bodies are measured to lie further from the stars with a spectrum than the
    // relation does, and count for less.
    CHECK(plain.colour_index.uncertainty[1] > 2.0 * related.colour_index.uncertainty[1]);
    const double related_error = factor_error(related.fit.factors, field, spec);
    const double plain_error = factor_error(plain.fit.factors, field, spec);
    CAPTURE(related_error, plain_error);
    CHECK(related_error < 0.01);
    CHECK(related_error < plain_error);

    // The relation does not touch the stars with a spectrum: their expected signals are the
    // same to the bit with or without it.
    for (std::size_t i = 0; i < stars.size(); ++i) {
        if (related.expected_from[i] == starbench::ExpectedColour::spectrum) {
            CHECK(related.expected[i] == plain.expected[i]);
        }
    }
}

TEST_CASE("stars without a spectrum whose BP and RP disagree with G are left out", "[spcc]") {
    const ColourFieldSpec spec = mixed_field();
    ColourField field = make_colour_field(spec);
    // A neighbour in the window of BP and RP of every fifth star without a spectrum: 30 % more
    // light in both.
    std::vector<std::int64_t> blends;
    for (starbench::CatalogueSource& source : field.sky) {
        if (!source.has_spectrum && source.source_id % 5 == 0) {
            source.bp -= 0.285F;
            source.rp -= 0.285F;
            blends.push_back(source.source_id);
        }
    }
    const MemoryCatalogue catalogue = catalogue_of(field);
    const CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, spcc().default_parameters(), catalogue);
    REQUIRE_FALSE(fit.refusal);
    std::size_t blended = 0;
    for (std::size_t i = 0; i < fit.stars.size(); ++i) {
        const bool blend =
            std::find(blends.begin(), blends.end(), fit.stars[i].source_id) != blends.end();
        CAPTURE(fit.stars[i].source_id, fit.stars[i].g);
        CHECK((fit.report.left_out[i] == "unreliable colour index") == blend);
        blended += blend ? 1 : 0;
    }
    CHECK(blended > 5);
    CHECK(fit.report.colour_index.unreliable == blended);
    CHECK(factor_error(fit.factors, field, spec) < 0.01);
}

TEST_CASE("without stars that need their colour index, the calibration is that of the spectra "
          "to the bit",
          "[spcc]") {
    // Every star has a spectrum: the option changes nothing.
    {
        const ColourField field = make_colour_field(ColourFieldSpec{});
        const MemoryCatalogue catalogue = catalogue_of(field);
        ParameterSet settings = spcc().default_parameters();
        const CatalogueColourCalibration on =
            starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
        settings.set("colour_index_stars", false);
        const CatalogueColourCalibration off =
            starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
        REQUIRE_FALSE(on.refusal);
        CHECK(on.factors == off.factors);
        CHECK(on.report.fit.lines[0].intercept == off.report.fit.lines[0].intercept);
        CHECK(on.report.fit.lines[1].slope == off.report.fit.lines[1].slope);
        CHECK(on.report.expected == off.report.expected);
        CHECK(on.colour_index_stars == 0);
    }
    // Off, a mixed field is calibrated with its stars with a spectrum alone, exactly as those
    // stars without their magnitudes are.
    const ColourField field = make_colour_field(mixed_field());
    const MemoryCatalogue catalogue = catalogue_of(field);
    ParameterSet settings = spcc().default_parameters();
    settings.set("colour_index_stars", false);
    const CatalogueColourCalibration off =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE_FALSE(off.refusal);
    CHECK(off.colour_index_stars == 0);
    std::vector<starbench::SpectralStar> stars;
    for (const starbench::CalibrationStar& calibration_star : off.stars) {
        starbench::SpectralStar star;
        star.position = calibration_star.position;
        const auto& spectrum = field.spectra.at(calibration_star.source_id);
        star.fluxes.assign(spectrum.flux.begin(), spectrum.flux.end());
        stars.push_back(std::move(star));
    }
    const starbench::CatalogueColourSettings colour_settings =
        starbench::colour_settings_of(settings);
    const starbench::SpectralColourReport alone = starbench::calibrate_colour_from_spectra(
        field.image, starbench::gaia_xp_wavelengths(), stars, colour_settings.camera,
        colour_settings.white_reference, colour_settings.options);
    CHECK(alone.fit.factors == off.factors);
}

TEST_CASE("stars without a spectrum: the same with any number of threads, and cancelled",
          "[spcc]") {
    const ColourField field = make_colour_field(mixed_field());
    MemoryCatalogue catalogue = catalogue_of(field);
    const ParameterSet settings = spcc().default_parameters();
    ExecutionContext one;
    one.thread_limit = 1;
    const CatalogueColourCalibration serial =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue, one);
    const CatalogueColourCalibration parallel =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE_FALSE(serial.refusal);
    REQUIRE(serial.colour_index_stars > 0);
    CHECK(serial.factors == parallel.factors);
    CHECK(serial.report.expected == parallel.report.expected);
    CHECK(serial.report.colour_index.relation.coefficients ==
          parallel.report.colour_index.relation.coefficients);

    // Cancelled while the spectra are asked for.
    std::atomic<bool> cancel{false};
    catalogue.before_query = [&](const starbench::ConeQuery& query) {
        if (query.spectra) {
            cancel = true;
        }
    };
    ExecutionContext context;
    context.catalogue = &catalogue;
    context.cancel = &cancel;
    Image image = field.image;
    CHECK_THROWS_AS(spcc().apply(image, settings, context), starbench::ProcessCancelled);
    CHECK(identical(image, field.image));
}

TEST_CASE("the automatic limit takes the stars of a catalogue that ends sooner", "[spcc]") {
    // Offline with a cache that holds the field only down to a bright magnitude, as after an
    // earlier calibration with a brighter limit: the automatic limit, which asks for stars down
    // to G = 15, takes the stars that are there and says how deep they went.
    const ColourFieldSpec spec;
    const ColourField field = make_colour_field(spec);
    const auto fake = archive_of(field);
    const auto stored_to = [&](double depth) {
        const auto cache = starbench::test::fresh_directory(
            "spcc_shallow_cache_" + std::to_string(static_cast<int>(depth * 10.0)));
        const auto filling = online(cache, fake);
        starbench::ConeQuery cone;
        cone.centre = field.truth.field_centre(spec.width, spec.height);
        cone.radius = 1.5 * field.truth.field_radius(spec.width, spec.height);
        cone.magnitude_limit = depth;
        cone.spectra = true;
        (void)filling->query(cone);
        starbench::CatalogueSettings offline;
        offline.cache_folder = cache;
        return starbench::open_star_catalogue(offline);
    };
    ParameterSet settings = spcc().default_parameters();
    settings.set("white_reference", std::string("sun_measured"));
    REQUIRE(settings.choice("star_limit") == "automatic");

    SECTION("enough stars: the calibration uses them and says where the catalogue ends") {
        const auto catalogue = stored_to(12.5);
        std::vector<std::string> messages;
        ExecutionContext context;
        context.messages = [&](std::string_view message) { messages.emplace_back(message); };
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, *catalogue, context);
        REQUIRE_FALSE(fit.refusal);
        CHECK(fit.magnitude_limit == 12.5);
        CHECK(fit.spectrum_stars > 30);
        for (const auto& star : fit.stars) {
            CHECK(star.g <= 12.5);
        }
        check_factors(fit.factors,
                      starbench::test::true_colour_factors(
                          *field.camera, *starbench::find_curve("sun_measured"), spec.gains),
                      0.01);
        REQUIRE(fit.warnings.size() == 1);
        CHECK_THAT(fit.warnings.front(),
                   StartsWith("The calibration used the stars down to G = 12.5, where the "
                              "catalogue ends. The catalogue holds the stars of this field only "
                              "down to G = 12.5, not down to G = ") &&
                       ContainsSubstring("online queries are off"));
        CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
            return message.find("only down to G = 12.5") != std::string::npos;
        }));
    }
    SECTION("too few stars: refused, saying where the catalogue ends") {
        const auto catalogue = stored_to(9.6);
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, *catalogue);
        REQUIRE(fit.refusal);
        CHECK_THAT(*fit.refusal, StartsWith("Only ") &&
                                     ContainsSubstring("the fit needs at least 10. The catalogue "
                                                       "holds the stars of this field only down "
                                                       "to G = 9.6, not down to G = "));
        CHECK(fit.magnitude_limit == 9.6);
    }
    SECTION("a magnitude limit the user chose is kept: refused") {
        const auto catalogue = stored_to(12.5);
        ParameterSet chosen = settings;
        chosen.set("star_limit", std::string("magnitude"));
        chosen.set("magnitude_limit", 14.0);
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, chosen, *catalogue);
        REQUIRE(fit.refusal);
        CHECK_THAT(*fit.refusal, ContainsSubstring("has no stars down to G = 14"));
    }
    SECTION("no stored star of the field: refused as before") {
        starbench::CatalogueSettings offline;
        offline.cache_folder = starbench::test::fresh_directory("spcc_empty_cache");
        const auto catalogue = starbench::open_star_catalogue(offline);
        const CatalogueColourCalibration fit =
            starbench::fit_colour_to_catalogue(field.image, settings, *catalogue);
        REQUIRE(fit.refusal);
        CHECK_THAT(*fit.refusal,
                   StartsWith("The star catalogue cannot give the stars of the field: ") &&
                       ContainsSubstring("has no stars down to G = "));
    }
}

TEST_CASE("a fitted step reads no curve when computed again, whatever is imported since",
          "[spcc][document][kept_curves]") {
    // The fit is settled into given factors before the step runs; the history computes the
    // step again from the factors, which read no curve, so a curve imported again changes
    // neither undo nor redo nor a replay.
    const auto folder = starbench::test::fresh_directory("spcc-curves-history");
    starbench::set_curve_folder(folder / "store");
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        Restore(Restore&&) = delete;
        Restore& operator=(Restore&&) = delete;
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;
    const std::array<std::string, 3> names{"my_red", "my_green", "my_blue"};
    const std::array<double, 3> centres{610.0, 535.0, 465.0};
    starbench::CameraResponse camera;
    const auto import = [&](std::size_t c, double centre) {
        starbench::CurveImportOptions options;
        options.kind = starbench::CurveKind::filter;
        return starbench::import_curve_file(gaussian_filter_file(folder, names[c], centre, 40.0),
                                            options, true);
    };
    for (std::size_t c = 0; c < 3; ++c) {
        camera.channels[c] = starbench::ChannelResponse{names[c], {import(c, centres[c])}};
    }
    camera.sensor = starbench::flat_quantum_efficiency();
    ColourFieldSpec spec;
    spec.camera = std::make_shared<starbench::CameraResponse>(camera);
    spec.gains = {1.3, 1.0, 0.45};
    const ColourField field = make_colour_field(spec);
    const MemoryCatalogue catalogue = catalogue_of(field);
    ParameterSet settings = spcc().default_parameters();
    for (std::size_t c = 0; c < 3; ++c) {
        settings.set(std::string(c == 0 ? "red" : c == 1 ? "green" : "blue") + "_filter", names[c]);
    }

    starbench::HistorySettings history;
    history.memory_budget = 0;
    history.recompute_limit = 1000.0;
    history.directory = starbench::test::fresh_directory("spcc-curves-history-store");
    starbench::HistoryStorage storage(history);
    starbench::Document document(field.image, storage);
    ExecutionContext context;
    context.catalogue = &catalogue;
    document.apply(spcc(), settings, context);
    const Image after = *document.layer_at(0).pixels();
    const starbench::ProcessSequence sequence = document.process_sequence();
    const ParameterSet recorded = sequence.steps[0].parameter_set(spcc());
    CHECK(recorded.choice("factors") == "given");
    document.apply(*starbench::find_process("invert"),
                   starbench::find_process("invert")->default_parameters());
    storage.wait_until_idle();
    REQUIRE(document.state_info(1).location == starbench::StateLocation::recomputed);

    // The red channel imported again further to the red: a fit now finds other factors.
    (void)import(0, 650.0);
    const CatalogueColourCalibration refit =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE(refit.parameters);
    REQUIRE(refit.parameters->real("red_factor") != recorded.real("red_factor"));
    document.undo();
    storage.wait_until_idle();
    CHECK(same_samples(*document.layer_at(0).pixels(), after));
    document.undo();
    document.redo();
    storage.wait_until_idle();
    CHECK(same_samples(*document.layer_at(0).pixels(), after));
    starbench::Document other(field.image);
    other.replay(starbench::ProcessSequence{.steps = {sequence.steps[0]}});
    CHECK(same_samples(*other.layer_at(0).pixels(), after));
}

TEST_CASE("SPCC rejects an outside rectangle before fitting", "[spcc]") {
    const auto field = make_colour_field(ColourFieldSpec{});
    auto settings = spcc().default_parameters();
    settings.set("neutralise_background", true);
    settings.set_from_text("background_area", "rectangle");
    settings.set_from_text("area_left", std::to_string(field.image.width()));
    const auto problem = spcc().check_for(settings, {field.image.width(), field.image.height(), 3});
    REQUIRE(problem);
    const auto fit = starbench::fit_colour_to_catalogue(field.image, settings, catalogue_of(field));
    CHECK(fit.refusal == problem);
}
