// SPDX-License-Identifier: GPL-3.0-or-later

// The description of a camera that Spectrophotometric Colour Calibration, Broadband Star Colour
// and Dual-Band Separation share (processes/camera_description.h, processes/curve_choices.h):
// the kind of camera that the settings of earlier versions imply, in calls, as text and in
// stored steps; the conditions along their chain; the lists of curves, each with what belongs in
// it, the other curves on request, copies hidden but valid, makers in one spelling; a colour
// sensor as one choice, also for imported curves; the same factors bit for bit for the same
// physical description, and a bound where only the order of the factors differs; the refusals;
// the glass in the header keywords, and keywords of earlier versions without it; Dual-Band
// Separation's matrix with and without glass.

#include "plate_test_support.h"
#include "test_support.h"

#include <starbench/broadband_star_colour.h>
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/dual_band.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/spectral_calibration.h>
#include <starbench/spectral_curves.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CatalogueColourCalibration;
using starbench::ChoiceOption;
using starbench::ChoiceParameter;
using starbench::OptionOffer;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::ColourField;
using starbench::test::ColourFieldSpec;
using starbench::test::MemoryCatalogue;

namespace {

const Process& spcc() { return *starbench::find_process(starbench::colour_calibration_identifier); }
const Process& star_colour() { return *starbench::find_process("broadband_star_colour"); }
const Process& dual_band() { return *starbench::find_process("dual_band_separation"); }

std::vector<ChoiceOption> options_of(const Process& process, std::string_view parameter) {
    const auto* declaration = process.declaration().find_parameter(parameter);
    REQUIRE(declaration != nullptr);
    return starbench::choice_options(std::get<ChoiceParameter>(declaration->kind));
}

std::optional<ChoiceOption> option_of(const std::vector<ChoiceOption>& options,
                                      std::string_view identifier) {
    const auto found =
        std::find_if(options.begin(), options.end(),
                     [&](const ChoiceOption& option) { return option.identifier == identifier; });
    return found == options.end() ? std::nullopt : std::optional(*found);
}

std::optional<OptionOffer> offer_of(const std::vector<ChoiceOption>& options,
                                    std::string_view identifier) {
    const auto option = option_of(options, identifier);
    return option ? std::optional(option->offer) : std::nullopt;
}

const std::array<std::string, 3> imx571{"spcc.sony_imx571.red", "spcc.sony_imx571.green",
                                        "spcc.sony_imx571.blue"};
const std::string l_pro = "spcc.optolong_l-pro_light_pollution";

/// The camera of a colour sensor's curves, flat, for the synthetic field.
starbench::CameraResponse colour_camera(const std::array<std::string, 3>& channels) {
    starbench::CameraResponse camera;
    const std::array<const char*, 3> names{"red", "green", "blue"};
    for (std::size_t c = 0; c < 3; ++c) {
        camera.channels[c] =
            starbench::ChannelResponse{names[c], {*starbench::find_curve(channels[c])}};
    }
    camera.sensor = starbench::flat_quantum_efficiency();
    return camera;
}

const ColourField& imx571_field() {
    static const ColourField field = [] {
        ColourFieldSpec spec;
        spec.camera = std::make_shared<starbench::CameraResponse>(colour_camera(imx571));
        spec.gains = {1.2, 1.0, 0.7};
        return starbench::test::make_colour_field(spec);
    }();
    return field;
}

std::array<double, 3> factors_of(const ParameterSet& settings) {
    const ColourField& field = imx571_field();
    const MemoryCatalogue catalogue(field.sky, field.spectra);
    const CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    INFO((fit.refusal ? *fit.refusal : std::string()));
    REQUIRE_FALSE(fit.refusal);
    return fit.factors;
}

/// A filter curve of a Gaussian profile written as a file, as a user imports one.
std::filesystem::path gaussian_filter_file(const std::filesystem::path& folder,
                                           const std::string& name, double centre, double width) {
    std::filesystem::create_directories(folder);
    const std::filesystem::path file = folder / (name + ".csv");
    std::ofstream out(file);
    out << "wavelength_nm,transmission\n";
    for (int w = 340; w <= 900; w += 5) {
        const double t = std::exp(-0.5 * (w - centre) * (w - centre) / (width * width));
        out << w << ',' << (t < 1e-4 ? 0.0 : 0.95 * t) << '\n';
    }
    return file;
}

} // namespace

TEST_CASE("camera: the settings of earlier versions imply the camera they described", "[camera]") {
    ParameterSet set = spcc().default_parameters();
    CHECK(set.choice("camera") == "not_known");
    set.set("red_filter", std::string("ideal_red"));
    CHECK(set.choice("camera") == "mono");
    // A kind given, before or after, wins.
    ParameterSet before = spcc().default_parameters();
    before.set("camera", std::string("colour"));
    before.set("sensor", std::string("flat_qe"));
    CHECK(before.choice("camera") == "colour");
    ParameterSet after = spcc().default_parameters();
    after.set("filters", std::string("narrowband"));
    CHECK(after.choice("camera") == "mono");
    after.set("camera", std::string("colour"));
    after.set("red_centre", 660.0);
    CHECK(after.choice("camera") == "colour");
    // As text, as the command line gives it; settings of every camera imply nothing.
    ParameterSet text = spcc().default_parameters();
    text.set_from_text("front_filter", "none");
    CHECK(text.choice("camera") == "not_known");
    text.set_from_text("sensor", "flat_qe");
    CHECK(text.choice("camera") == "mono");

    // A step stored by an earlier version holds every parameter it had, none of the camera's.
    starbench::ProcessStep earlier =
        starbench::ProcessStep::from_parameters(spcc().default_parameters(), "earlier");
    std::erase_if(earlier.parameters, [](const starbench::ParameterAssignment& assignment) {
        return assignment.parameter == "camera" || assignment.parameter == "colour_sensor" ||
               assignment.parameter == "glass";
    });
    CHECK(earlier.parameter_set(spcc()).choice("camera") == "mono");
    // One of this version keeps its kind, declared before the curves.
    const starbench::ProcessStep now = starbench::ProcessStep::from_parameters(before, "now");
    CHECK(now.parameter_set(spcc()).choice("camera") == "colour");

    // The same in the other processes.
    ParameterSet target = star_colour().default_parameters();
    CHECK(target.choice("target_camera") == "not_known");
    target.set("target_sensor", std::string("flat_qe"));
    CHECK(target.choice("target_camera") == "mono");
    ParameterSet separation = dual_band().default_parameters();
    CHECK(separation.choice("camera") == "not_known");
    separation.set("blue_filter", std::string("ideal_blue"));
    CHECK(separation.choice("camera") == "curves");
}

TEST_CASE("camera: a setting is used only where the choices above it are", "[camera]") {
    const auto used = [](const Process& process, const ParameterSet& set, const char* name) {
        return starbench::parameter_used(*process.declaration().find_parameter(name), set);
    };
    ParameterSet set = spcc().default_parameters();
    for (const char* name :
         {"colour_sensor", "sensor", "glass", "filters", "red_filter", "red_centre"}) {
        CHECK_FALSE(used(spcc(), set, name));
    }
    CHECK(used(spcc(), set, "front_filter"));
    set.set("camera", std::string("colour"));
    set.set("filters", std::string("narrowband"));
    CHECK(used(spcc(), set, "colour_sensor"));
    CHECK(used(spcc(), set, "glass"));
    // The lines are the mono camera's, whatever filters says.
    CHECK_FALSE(used(spcc(), set, "red_centre"));
    set.set("camera", std::string("mono"));
    CHECK(used(spcc(), set, "red_centre"));
    CHECK_FALSE(used(spcc(), set, "red_filter"));

    // Dual-Band Separation: the camera only for a matrix of curves.
    ParameterSet separation = dual_band().default_parameters();
    separation.set("camera", std::string("colour"));
    CHECK_FALSE(used(dual_band(), separation, "colour_sensor"));
    separation.set("matrix", std::string("filter_bands"));
    CHECK(used(dual_band(), separation, "colour_sensor"));
    CHECK_FALSE(used(dual_band(), separation, "red_filter"));

    // Broadband Star Colour: the image's channels and the camera of the target colours.
    ParameterSet colours = star_colour().default_parameters();
    CHECK_FALSE(used(star_colour(), colours, "channel_colour_sensor"));
    CHECK_FALSE(used(star_colour(), colours, "target_sensor"));
    CHECK(used(star_colour(), colours, "red_centre"));
    colours.set("channels", std::string("colour"));
    colours.set("target_camera", std::string("colour"));
    for (const char* name : {"channel_colour_sensor", "channel_glass", "channel_front_filter",
                             "target_colour_sensor", "target_glass"}) {
        CHECK(used(star_colour(), colours, name));
    }
    for (const char* name :
         {"channel_sensor", "red_channel", "red_centre", "target_sensor", "red_band"}) {
        CHECK_FALSE(used(star_colour(), colours, name));
    }
}

TEST_CASE("camera: each list holds what belongs in it, and offers the rest", "[camera]") {
    // A channel: the ideal band and the mono filters of its colour; a colour sensor's channel
    // and a filter for the whole camera on request.
    const auto red = options_of(spcc(), "red_filter");
    CHECK(red.front().identifier == "ideal_red");
    CHECK(offer_of(red, "ideal_red") == OptionOffer::listed);
    CHECK(offer_of(red, "spcc.astronomik_deepsky_rgb.astronomik_deep_sky_rgb_red") ==
          OptionOffer::listed);
    CHECK(offer_of(red, "spcc.astronomik_deepsky_rgb.astronomik_deep_sky_rgb_green") ==
          OptionOffer::on_request);
    CHECK(offer_of(red, "spcc.sony_imx571.red") == OptionOffer::on_request);
    CHECK(offer_of(red, l_pro) == OptionOffer::on_request);
    CHECK_THAT(option_of(red, l_pro)->label, ContainsSubstring("filter"));
    // A set's short names carry the set: "LRGB Filters R".
    CHECK(option_of(red, "spcc.baader_lrgb.baader_r")->label == "LRGB Filters R");
    // Those on request after all listed ones.
    const auto first_on_request =
        std::find_if(red.begin(), red.end(), [](const ChoiceOption& option) {
            return option.offer == OptionOffer::on_request;
        });
    CHECK(std::all_of(first_on_request, red.end(), [](const ChoiceOption& option) {
        return option.offer != OptionOffer::listed;
    }));

    // The filter in front: None, the UV/IR cut, filters for the whole camera.
    const auto front = options_of(spcc(), "front_filter");
    CHECK(front.front().identifier == "none");
    CHECK(offer_of(front, "ideal_luminance") == OptionOffer::listed);
    CHECK(option_of(front, "ideal_luminance")->group.empty());
    CHECK(offer_of(front, l_pro) == OptionOffer::listed);
    CHECK(option_of(front, l_pro)->group == "Optolong");
    CHECK(option_of(front, l_pro)->label == "L-Pro");
    // "No filter" is None; it stays valid for settings that name it.
    CHECK(offer_of(front, "spcc.no_filter") == OptionOffer::hidden);
    ParameterSet set = spcc().default_parameters();
    set.set("front_filter", std::string("spcc.no_filter"));

    // The glass: clear, the UV/IR cut, built-in filters.
    const auto glass = options_of(spcc(), "glass");
    CHECK(glass.front().identifier == "none");
    CHECK(glass.front().label == "Clear (anti-reflection only)");
    CHECK(offer_of(glass, "ideal_luminance") == OptionOffer::listed);
    CHECK(offer_of(glass, "spcc.canon_lpf") == OptionOffer::listed);
    CHECK(offer_of(glass, "spcc.full_spectrum_lpf") == OptionOffer::hidden);
    CHECK(offer_of(glass, l_pro) == OptionOffer::on_request);
    // A maker written as N/A takes the maker its model names.
    CHECK(option_of(glass, "spcc.baader_bcf")->group == "Baader");

    // The mono sensor: Not known, the sensors; the family curve that copies another hidden.
    const auto sensor = options_of(spcc(), "sensor");
    CHECK(sensor.front().identifier == "flat_qe");
    CHECK(sensor.front().group.empty());
    CHECK(offer_of(sensor, "starbench.sony_imx571_mono") == OptionOffer::listed);
    CHECK(offer_of(sensor, "spcc.sony_imx") == OptionOffer::hidden);
    set.set("sensor", std::string("spcc.sony_imx"));

    // Every list: makers in one spelling each.
    for (const char* parameter : {"red_filter", "green_filter", "blue_filter", "front_filter",
                                  "glass", "sensor", "white_reference"}) {
        INFO(parameter);
        std::map<std::string, std::set<std::string>> spellings;
        for (const ChoiceOption& option : options_of(spcc(), parameter)) {
            std::string folded = option.group;
            std::transform(folded.begin(), folded.end(), folded.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            spellings[folded].insert(option.group);
            CHECK(option.group != "N/A");
        }
        for (const auto& [folded, written] : spellings) {
            CAPTURE(folded);
            CHECK(written.size() == 1);
        }
        CHECK_FALSE(spellings.contains("antlia pro series"));
        CHECK_FALSE(spellings.contains("hutech"));
    }

    // White references: built in, galaxies, stars by class from hot to cool.
    const auto white = options_of(spcc(), "white_reference");
    std::vector<std::string> groups;
    for (const ChoiceOption& option : white) {
        if (groups.empty() || groups.back() != option.group) {
            groups.push_back(option.group);
        }
    }
    const auto at = [&](const std::string& group) {
        return std::find(groups.begin(), groups.end(), group) - groups.begin();
    };
    CHECK(groups.front() == "Built in");
    CHECK(at("Galaxies (SWIRE templates)") < at("Stars, class O"));
    CHECK(at("Stars, class O") < at("Stars, class B"));
    CHECK(at("Stars, class K") < at("Stars, class M"));
    CHECK(at("Stars, class M") < static_cast<std::ptrdiff_t>(groups.size()));
    // Broadband Star Colour's own first option stands on its own.
    const auto target_white = options_of(star_colour(), "white_reference");
    CHECK(target_white.front().identifier == "calibration");
    CHECK(target_white.front().group.empty());
}

TEST_CASE("camera: a colour sensor is one choice for its three channels", "[camera]") {
    const auto sensors = options_of(spcc(), "colour_sensor");
    CHECK(sensors.front().identifier == "ideal");
    const auto sony = option_of(sensors, "spcc.sony_imx571");
    REQUIRE(sony);
    CHECK(sony->group == "Sony");
    CHECK(sony->label == "IMX571");
    CHECK_THAT(sony->help, ContainsSubstring("Its curves cover 401 to 699 nm."));
    CHECK(std::none_of(sensors.begin(), sensors.end(), [](const ChoiceOption& option) {
        return option.identifier.ends_with(".red");
    }));
    CHECK(starbench::colour_sensor_of_curves("flat_qe", imx571) == "spcc.sony_imx571");
    CHECK(starbench::colour_sensor_of_curves("starbench.sony_imx571_mono", imx571) == std::nullopt);
    CHECK(starbench::colour_sensor_of_curves(
              "flat_qe", {"ideal_red", "ideal_green", "ideal_blue"}) == "ideal");
    const auto coverage = starbench::colour_sensor_coverage("spcc.sony_imx571");
    REQUIRE(coverage);
    CHECK(coverage->name == "Sony IMX571");
    CHECK(std::lround(coverage->last_wavelength) == 699);

    // Three imported curves NAME_red, NAME_green and NAME_blue are the colour sensor NAME.
    const auto folder = starbench::test::fresh_directory("camera-imported");
    starbench::set_curve_folder(folder / "store");
    struct Restore {
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;
    const std::array<std::string, 3> names{"mycam_red", "mycam_green", "mycam_blue"};
    const std::array<double, 3> centres{610.0, 535.0, 465.0};
    for (std::size_t c = 0; c < 3; ++c) {
        starbench::CurveImportOptions import;
        import.kind = starbench::CurveKind::filter;
        starbench::import_curve_file(
            gaussian_filter_file(folder / "files", names[c], centres[c], 40.0), import);
    }
    const auto imported = option_of(options_of(spcc(), "colour_sensor"), "mycam");
    REQUIRE(imported);
    CHECK(imported->group == "Imported");
    CHECK(starbench::colour_sensor_of_curves("flat_qe", names) == "mycam");
    // The channels themselves are listed for a mono camera's filters too.
    CHECK(offer_of(options_of(spcc(), "red_filter"), "mycam_red") == OptionOffer::listed);

    // Imported as channels they stay that sensor; as filters, which lack the sensor's efficiency,
    // they are none, one of them is enough, and they are filters still.
    const auto import_as = [&](std::size_t c, starbench::CurveResponse response) {
        starbench::CurveImportOptions import;
        import.response = response;
        starbench::import_curve_file(
            gaussian_filter_file(folder / "files", names[c], centres[c], 40.0), import, true);
    };
    for (std::size_t c = 0; c < 3; ++c) {
        import_as(c, starbench::CurveResponse::colour_sensor);
    }
    CHECK(option_of(options_of(spcc(), "colour_sensor"), "mycam"));
    for (std::size_t c = 0; c < 3; ++c) {
        import_as(c, starbench::CurveResponse::filter);
        CAPTURE(c);
        CHECK_FALSE(option_of(options_of(spcc(), "colour_sensor"), "mycam"));
    }
    CHECK(starbench::colour_sensor_of_curves("flat_qe", names) != "mycam");
    CHECK(offer_of(options_of(spcc(), "red_filter"), "mycam_red") == OptionOffer::listed);
}

TEST_CASE("camera: the same camera gives the same factors bit for bit", "[camera][spcc]") {
    // As an earlier version described a colour camera: its channels' curves, the flat sensor,
    // a filter in front.
    ParameterSet earlier = spcc().default_parameters();
    earlier.set("red_filter", imx571[0]);
    earlier.set("green_filter", imx571[1]);
    earlier.set("blue_filter", imx571[2]);
    earlier.set("front_filter", l_pro);
    REQUIRE(earlier.choice("camera") == "mono");
    ParameterSet colour = spcc().default_parameters();
    colour.set("camera", std::string("colour"));
    colour.set("colour_sensor", std::string("spcc.sony_imx571"));
    colour.set("front_filter", l_pro);
    const std::array<double, 3> by_curves = factors_of(earlier);
    CHECK(factors_of(colour) == by_curves);

    // A filter as the glass or in front is the same one factor.
    ParameterSet as_glass = colour;
    as_glass.set("front_filter", std::string("none"));
    as_glass.set("glass", l_pro);
    CHECK(factors_of(as_glass) == by_curves);

    // Not known is the ideal bands, flat, as the settings of earlier versions name them.
    ParameterSet ideal = spcc().default_parameters();
    ideal.set("red_filter", std::string("ideal_red"));
    REQUIRE(ideal.choice("camera") == "mono");
    CHECK(factors_of(spcc().default_parameters()) == factors_of(ideal));

    // Glass and a filter in front: each channel is channel x front x glass, then the sensor. The
    // two swapped differ only in the order of the factors, by rounding.
    ParameterSet both = colour;
    both.set("glass", std::string("ideal_luminance"));
    ParameterSet swapped = colour;
    swapped.set("front_filter", std::string("ideal_luminance"));
    swapped.set("glass", l_pro);
    const std::array<double, 3> a = factors_of(both);
    const std::array<double, 3> b = factors_of(swapped);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c, a[c], b[c]);
        CHECK(std::abs(a[c] / b[c] - 1.0) < 1e-12);
    }
}

TEST_CASE("camera: settings that do not fit the camera are refused with what to do",
          "[camera][spcc]") {
    ParameterSet set = spcc().default_parameters();
    set.set("camera", std::string("colour"));
    // The choice takes the name of a sensor that is not available, which a settled step may
    // still hold; the check of a fit, which would read its curves, refuses it. A text that no
    // sensor could be named is refused by the choice.
    {
        ParameterSet gone = set;
        REQUIRE_NOTHROW(gone.set("colour_sensor", std::string("spcc.no_such_sensor")));
        const std::optional<std::string> refused = spcc().check(gone);
        REQUIRE(refused);
        CHECK_THAT(*refused, ContainsSubstring("The colour sensor 'spcc.no_such_sensor' of "
                                               "colour_sensor is not available"));
        gone.set("factors", std::string("given"));
        CHECK(spcc().check(gone) == std::nullopt);
        CHECK_THROWS_AS(gone.set("colour_sensor", std::string("no such sensor")),
                        starbench::ParameterError);
    }
    // The channels of a mono camera are not those of a colour camera: alike, they do not count.
    for (const char* channel : {"red_filter", "green_filter", "blue_filter"}) {
        set.set(channel, l_pro);
    }
    CHECK(spcc().check(set) == std::nullopt);
    // For a mono camera they do, with the way to a colour camera.
    set.set("camera", std::string("mono"));
    std::optional<std::string> problem = spcc().check(set);
    REQUIRE(problem);
    CHECK_THAT(*problem, ContainsSubstring("Filter in front"));
    CHECK_THAT(*problem, ContainsSubstring("Colour camera"));
    // A colour sensor's channels behind a mono sensor's curve count its efficiency twice.
    for (std::size_t c = 0; c < 3; ++c) {
        set.set(std::array<const char*, 3>{"red_filter", "green_filter", "blue_filter"}[c],
                imx571[c]);
    }
    set.set("sensor", std::string("starbench.sony_imx455_mono"));
    problem = spcc().check(set);
    REQUIRE(problem);
    CHECK_THAT(*problem, ContainsSubstring("already include the sensor's efficiency"));
    CHECK_THAT(*problem, ContainsSubstring("Kind of camera: Colour camera"));
}

TEST_CASE("camera: the header keywords keep the glass and read files without it", "[camera]") {
    // A calibration of a colour camera writes its curves, the flat sensor and the glass.
    const ColourField& field = imx571_field();
    const MemoryCatalogue catalogue(field.sky, field.spectra);
    ParameterSet colour = spcc().default_parameters();
    colour.set("camera", std::string("colour"));
    colour.set("colour_sensor", std::string("spcc.sony_imx571"));
    colour.set("glass", std::string("ideal_luminance"));
    starbench::ExecutionContext context;
    context.catalogue = &catalogue;
    starbench::Image image = field.image;
    spcc().apply(image, colour, context);
    const auto remembered = starbench::remembered_calibration(image.metadata());
    REQUIRE(remembered);
    CHECK(remembered->sensor == "flat_qe");
    CHECK(remembered->channels == imx571);
    CHECK(remembered->glass == "ideal_luminance");
    CHECK(remembered->front_filter == "none");
    const starbench::CameraResponse camera = starbench::remembered_camera(*remembered);
    CHECK(camera.channels[0].filters.size() == 2);

    // A file of an earlier version has no CALGLASS: clear glass.
    starbench::ImageMetadata earlier = image.metadata();
    std::erase_if(earlier.keywords, [](const starbench::HeaderKeyword& keyword) {
        return keyword.name == starbench::calibration_glass_keyword;
    });
    const auto read = starbench::remembered_calibration(earlier);
    REQUIRE(read);
    CHECK(read->glass == "none");
    CHECK(starbench::remembered_camera(*read).channels[0].filters.size() == 1);
}

TEST_CASE("camera: Dual-Band Separation's matrix of a colour camera and its glass",
          "[camera][dual_band]") {
    ParameterSet by_curves = dual_band().default_parameters();
    by_curves.set("matrix", std::string("filter_bands"));
    by_curves.set("red_filter", imx571[0]);
    by_curves.set("green_filter", imx571[1]);
    by_curves.set("blue_filter", imx571[2]);
    REQUIRE(by_curves.choice("camera") == "curves");
    ParameterSet colour = dual_band().default_parameters();
    colour.set("matrix", std::string("filter_bands"));
    colour.set("camera", std::string("colour"));
    colour.set("colour_sensor", std::string("spcc.sony_imx571"));
    const starbench::DualBandMatrix a = starbench::dual_band_matrix_of(by_curves);
    const starbench::DualBandMatrix b = starbench::dual_band_matrix_of(colour);
    CHECK(a.response == b.response);
    CHECK(a.continuum == b.continuum);

    // A glass that passes the lines alike changes no entry beyond rounding; one that cuts O III
    // leaves the lines nothing to be told apart by.
    colour.set("glass", std::string("ideal_luminance"));
    const starbench::DualBandMatrix glass = starbench::dual_band_matrix_of(colour);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t k = 0; k < 2; ++k) {
            CHECK(std::abs(glass.response[c][k] - a.response[c][k]) < 1e-12);
        }
    }
    colour.set("glass", std::string("ideal_red"));
    CHECK_THROWS(starbench::dual_band_matrix_of(colour));
}
