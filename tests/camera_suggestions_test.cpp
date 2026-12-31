// SPDX-License-Identifier: GPL-3.0-or-later

// What a header suggests for the camera of the colour calibration (starbench/camera_suggestions.h):
// the names of cameras as capture programs and drivers write them, matched against a small table
// of the test's own and against the table that comes with Starbench; names that fit cameras with
// different sensors, and names nobody knows; a colour camera from its mosaic pattern, and a
// pattern that contradicts the camera; the filter in front of a colour camera and the filters of
// the channels that Combine Channels records; the settings taken into the parameters of the
// calibration and of Dual-Band Separation; the reader of the table; and the table that comes
// with Starbench against the collections of curves. All headers are made up.

#include "test_support.h"

#include <starbench/camera_suggestions.h>
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/channels.h>
#include <starbench/dual_band.h>
#include <starbench/flux_scale.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/spectral_curves.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CameraSuggestion;
using starbench::CameraSuggestions;
using starbench::CameraTableEntry;
using starbench::Curve;
using starbench::ImageMetadata;
using starbench::ParameterSet;
using starbench::SuggestionStatus;
using starbench::SuggestionTopic;

namespace {

/// The available curves, without any imported ones of the user.
const std::vector<Curve>& curves() {
    static const std::vector<Curve> all = [] {
        const auto folder = starbench::test::fresh_directory("camera_suggestions_curves");
        return starbench::available_curves(folder);
    }();
    return all;
}

/// A table of the test's own: two cameras of one sensor under similar names, a mono one, and
/// two of one name with different sensors.
std::vector<CameraTableEntry> small_table() {
    return starbench::read_camera_table("maker\tcamera\tsensor\tkind\tsource\n"
                                        "ZWO\tASI2600MC Pro\tSony IMX571\tcolour\ta\n"
                                        "ZWO\tASI2600MC Air\tSony IMX571\tcolour\ta\n"
                                        "ZWO\tASI2600MM Pro\tSony IMX571 (mono)\tmono\ta\n"
                                        "QHYCCD\tQHY268C\tSony IMX571\tcolour\ta\n"
                                        "Player One\tPoseidon-C Pro\tSony IMX571\tcolour\ta\n"
                                        "Maker A\tTwin 1\tSony IMX571\tcolour\ta\n"
                                        "Maker B\tTwin 1\tSony IMX585\tcolour\ta\n",
                                        "small.tsv");
}

ImageMetadata header(std::vector<std::pair<std::string, std::string>> keywords) {
    ImageMetadata metadata;
    for (auto& [name, value] : keywords) {
        metadata.keywords.push_back({std::move(name), std::move(value), ""});
    }
    return metadata;
}

CameraSuggestions suggest(const ImageMetadata& metadata, std::size_t channels = 3,
                          std::string_view cfa_element = {}) {
    const std::vector<CameraTableEntry> table = small_table();
    return starbench::suggest_camera(metadata, channels, curves(), table, cfa_element);
}

CameraSuggestion finding(const CameraSuggestions& suggestions, SuggestionTopic topic) {
    const CameraSuggestion* found = suggestions.find(topic);
    REQUIRE(found != nullptr);
    return *found;
}

std::string setting(const CameraSuggestion& finding, const std::string& identifier) {
    for (const auto& [name, value] : finding.settings) {
        if (name == identifier) {
            const auto* text = std::get_if<std::string>(&value);
            return text != nullptr ? *text : std::string("(number)");
        }
    }
    return {};
}

ParameterSet calibration_parameters() {
    return ParameterSet(
        starbench::find_process(starbench::colour_calibration_identifier)->declaration());
}

} // namespace

TEST_CASE("Camera suggestions: names are compared without case, spaces, signs and drivers",
          "[camera_suggestions]") {
    CHECK(starbench::normalised_camera_name("ZWO ASI2600MC Pro") == "zwoasi2600mcpro");
    CHECK(starbench::normalised_camera_name("ASI2600MC-Pro") == "asi2600mcpro");
    CHECK(starbench::normalised_camera_name("ZWO CCD ASI2600MC Pro") == "zwoasi2600mcpro");
    CHECK(starbench::normalised_camera_name("ZWO ASI6200MM Pro(AS") == "zwoasi6200mmpro");
    CHECK(starbench::normalised_camera_name("Camera (1)") == "");
    CHECK(starbench::normalised_camera_name("  ") == "");
}

TEST_CASE("Camera suggestions: the spellings of capture programs and drivers find the camera",
          "[camera_suggestions]") {
    for (const char* name :
         {"ZWO ASI2600MC Pro", "ASI2600MC-Pro", "ZWO CCD ASI2600MC Pro", "zwo asi2600mc pro",
          "ZWO ASI2600MC Pro (ASCOM)", "ZWO ASI2600MC Pro 2", "Player One Poseidon-C Pro",
          "Poseidon-C PRO", "QHY268C-1a2b3c4d5e", "INDI: ZWO CCD ASI2600MC Pro"}) {
        INFO(name);
        const CameraSuggestions found = suggest(header({{"INSTRUME", name}}));
        const CameraSuggestion sensor = finding(found, SuggestionTopic::sensor);
        CHECK(sensor.status == SuggestionStatus::suggested);
        CHECK(setting(sensor, "camera") == "colour");
        CHECK(setting(sensor, "colour_sensor") == "spcc.sony_imx571");
        CHECK(sensor.suggestion == "Sony IMX571");
        CHECK_FALSE(sensor.certain);
        const CameraSuggestion kind = finding(found, SuggestionTopic::camera_kind);
        CHECK(setting(kind, "camera") == "colour");
        CHECK_FALSE(kind.certain);
    }
    // A shorter name whose variants share the sensor.
    const CameraSuggestion short_name =
        finding(suggest(header({{"INSTRUME", "ZWO ASI2600MC"}})), SuggestionTopic::sensor);
    CHECK(short_name.status == SuggestionStatus::suggested);
    // A mono camera gives the collection's mono sensor.
    const CameraSuggestion mono =
        finding(suggest(header({{"INSTRUME", "ZWO ASI2600MM Pro"}})), SuggestionTopic::sensor);
    CHECK(mono.status == SuggestionStatus::suggested);
    CHECK(setting(mono, "camera") == "mono");
    CHECK(setting(mono, "sensor") == "starbench.sony_imx571_mono");
}

TEST_CASE("Camera suggestions: ambiguous and unknown names suggest nothing and say why",
          "[camera_suggestions]") {
    const CameraSuggestion twins =
        finding(suggest(header({{"INSTRUME", "Twin 1"}})), SuggestionTopic::sensor);
    CHECK(twins.status == SuggestionStatus::ambiguous);
    CHECK(twins.settings.empty());
    CHECK(twins.candidates.size() == 2);
    CHECK_THAT(twins.text, ContainsSubstring("different sensors"));
    // A digit alone does not make a camera: "ASI2600" fits colour and mono ones.
    const CameraSuggestion family =
        finding(suggest(header({{"INSTRUME", "ZWO ASI2600"}})), SuggestionTopic::sensor);
    CHECK(family.status != SuggestionStatus::suggested);
    for (const char* name : {"ASI Camera (1)", "Moravian USB Camera 2 (64 bit)", "notAvailable",
                             "ZWO ASI2600MC Pro Ultra", "ASI2600"}) {
        INFO(name);
        const CameraSuggestions found = suggest(header({{"INSTRUME", name}}));
        const CameraSuggestion sensor = finding(found, SuggestionTopic::sensor);
        CHECK(sensor.settings.empty());
        CHECK(found.find(SuggestionTopic::camera_kind) == nullptr);
    }
    const CameraSuggestion unknown =
        finding(suggest(header({{"INSTRUME", "Nobody's Camera 9"}})), SuggestionTopic::sensor);
    CHECK(unknown.status == SuggestionStatus::unknown);
    CHECK_THAT(unknown.text, ContainsSubstring("neither the camera table nor the collections"));
    const CameraSuggestion none = finding(suggest(header({})), SuggestionTopic::sensor);
    CHECK(none.status == SuggestionStatus::unknown);
    CHECK(none.header_text.empty());
    CHECK_FALSE(suggest(header({})).suggests());
}

TEST_CASE("Camera suggestions: a camera of the collections is found without the table",
          "[camera_suggestions]") {
    const CameraSuggestions found = suggest(header({{"INSTRUME", "Seestar S50"}}));
    const CameraSuggestion sensor = finding(found, SuggestionTopic::sensor);
    CHECK(sensor.status == SuggestionStatus::suggested);
    CHECK(setting(sensor, "colour_sensor") == "spcc.zwo_seestar_s50");
    CHECK(setting(finding(found, SuggestionTopic::camera_kind), "camera") == "colour");
    // The one with "Pro" is another curve.
    CHECK(setting(finding(suggest(header({{"INSTRUME", "ZWO Seestar S50 Pro"}})),
                          SuggestionTopic::sensor),
                  "colour_sensor") == "spcc.zwo_seestar_s50_pro");
}

TEST_CASE("Camera suggestions: a mosaic pattern makes a colour camera certain",
          "[camera_suggestions]") {
    const CameraSuggestion pattern =
        finding(suggest(header({{"BAYERPAT", "RGGB"}}), 1), SuggestionTopic::camera_kind);
    CHECK(pattern.certain);
    CHECK(pattern.status == SuggestionStatus::suggested);
    CHECK(setting(pattern, "camera") == "colour");
    CHECK(pattern.keywords == std::vector<std::string>{"BAYERPAT"});
    CHECK(
        finding(suggest(header({{"COLORTYP", "GRBG"}}), 1), SuggestionTopic::camera_kind).certain);
    // A COLORTYP without a pattern makes nothing certain.
    CHECK(suggest(header({{"COLORTYP", "0"}}), 1).find(SuggestionTopic::camera_kind) == nullptr);
    // The pattern of an XISF ColorFilterArray element.
    CHECK(finding(suggest(header({}), 1, "BGGR"), SuggestionTopic::camera_kind).certain);
    // Starbench's debayer removes BAYERPAT and records itself in HISTORY.
    ImageMetadata debayered;
    debayered.keywords.push_back({"HISTORY", std::monostate{}, "Starbench debayer: RGGB, VNG"});
    CHECK(finding(suggest(debayered), SuggestionTopic::camera_kind).certain);
    // With a colour camera's name both agree.
    const CameraSuggestions both =
        suggest(header({{"BAYERPAT", "RGGB"}, {"INSTRUME", "ZWO ASI2600MC Pro"}}));
    CHECK(finding(both, SuggestionTopic::camera_kind).certain);
    CHECK(finding(both, SuggestionTopic::sensor).status == SuggestionStatus::suggested);
    CHECK(both.suggests(true));
}

TEST_CASE("Camera suggestions: a pattern on a mono camera's header suggests neither",
          "[camera_suggestions]") {
    const CameraSuggestions found =
        suggest(header({{"BAYERPAT", "RGGB"}, {"INSTRUME", "ZWO ASI2600MM Pro"}}));
    const CameraSuggestion kind = finding(found, SuggestionTopic::camera_kind);
    CHECK(kind.status == SuggestionStatus::ambiguous);
    CHECK_FALSE(kind.certain);
    CHECK(kind.settings.empty());
    const CameraSuggestion sensor = finding(found, SuggestionTopic::sensor);
    CHECK(sensor.status == SuggestionStatus::ambiguous);
    CHECK(sensor.settings.empty());
    CHECK_FALSE(found.suggests());
}

TEST_CASE("Camera suggestions: the filter in front of a colour camera", "[camera_suggestions]") {
    const auto front = [](const std::string& filter) {
        return finding(suggest(header({{"BAYERPAT", "RGGB"}, {"FILTER", filter}})),
                       SuggestionTopic::front_filter);
    };
    CHECK(setting(front("Optolong L-Pro"), "front_filter") ==
          "spcc.optolong_l-pro_light_pollution");
    CHECK(setting(front("L-Pro"), "front_filter") == "spcc.optolong_l-pro_light_pollution");
    CHECK(setting(front("ZWO Duo-Band"), "front_filter") == "spcc.zwo_duo-band_cleaned");
    CHECK(setting(front("NoFilter"), "front_filter") == "none");
    CHECK(setting(front("None"), "front_filter") == "none");
    const CameraSuggestion unknown = front("Position 5");
    CHECK(unknown.status == SuggestionStatus::unknown);
    CHECK(unknown.settings.empty());
    // FILTER of a mono camera's frame is a channel's filter, never a filter in front.
    CHECK(suggest(header({{"INSTRUME", "ZWO ASI2600MM Pro"}, {"FILTER", "L-Pro"}}), 1)
              .find(SuggestionTopic::front_filter) == nullptr);
}

TEST_CASE("Camera suggestions: the filters of the channels of a combined image",
          "[camera_suggestions]") {
    const auto channels = [](const std::string& r, const std::string& g, const std::string& b) {
        return finding(suggest(header({{"FILTER_R", r}, {"FILTER_G", g}, {"FILTER_B", b}})),
                       SuggestionTopic::channel_filters);
    };
    const CameraSuggestion narrowband = channels("SII", "Ha", "OIII");
    CHECK(narrowband.status == SuggestionStatus::suggested);
    CHECK(setting(narrowband, "filters") == "narrowband");
    REQUIRE(narrowband.settings.size() == 4);
    CHECK(std::get<double>(narrowband.settings[1].second) == 672.4);
    CHECK(std::get<double>(narrowband.settings[2].second) == 656.28);
    CHECK(std::get<double>(narrowband.settings[3].second) == 500.68);
    CHECK(channels("S-II", "H-alpha", "O-III").status == SuggestionStatus::suggested);
    // Two channels of one line cannot be told apart.
    CHECK(channels("Ha", "OIII", "OIII").status == SuggestionStatus::unusable);
    CHECK(channels("Ha", "G", "B").status == SuggestionStatus::unusable);
    // Curves by their names; a bare letter fits several makers' filters.
    const CameraSuggestion named = channels("Baader R", "Baader G", "Baader B");
    CHECK(named.status == SuggestionStatus::suggested);
    CHECK(setting(named, "filters") == "curves");
    CHECK(setting(named, "red_filter") == "spcc.baader_lrgb.baader_r");
    CHECK(setting(named, "blue_filter") == "spcc.baader_lrgb.baader_b");
    CHECK(channels("R", "G", "B").status == SuggestionStatus::ambiguous);
    CHECK(channels("Baader G", "Baader R", "Baader B").status != SuggestionStatus::suggested);
    // The channels' filters make the camera a mono one.
    const CameraSuggestions mono =
        suggest(header({{"FILTER_R", "Ha"}, {"FILTER_G", "OIII"}, {"FILTER_B", "SII"}}));
    CHECK(setting(finding(mono, SuggestionTopic::camera_kind), "camera") == "mono");
    // Some channels only.
    CHECK(finding(suggest(header({{"FILTER_R", "Ha"}})), SuggestionTopic::channel_filters).status ==
          SuggestionStatus::unusable);
    // One FILTER for a mono camera's colour image says nothing of its channels.
    const CameraSuggestion one =
        finding(suggest(header({{"INSTRUME", "ZWO ASI2600MM Pro"}, {"FILTER", "Ha"}})),
                SuggestionTopic::channel_filters);
    CHECK(one.status == SuggestionStatus::unusable);
    CHECK(one.settings.empty());
}

TEST_CASE("Camera suggestions: Combine Channels records the filter of each channel",
          "[camera_suggestions]") {
    std::vector<starbench::Image> planes;
    const std::array<const char*, 3> filters{"SII", "Ha", "OIII"};
    for (const char* filter : filters) {
        starbench::Image plane(4, 3, 1);
        plane.metadata().keywords.push_back({"FILTER", std::string(filter), ""});
        planes.push_back(std::move(plane));
    }
    const std::vector<starbench::ChannelSource> sources{
        {&planes[0], "s.fits", starbench::ChannelFilter::s_ii},
        {&planes[1], "h.fits", starbench::ChannelFilter::h_alpha},
        {&planes[2], "o.fits", starbench::ChannelFilter::o_iii}};
    const starbench::Image combined =
        starbench::combine_channels(sources, starbench::plain_channel_mix());
    const auto value = [&](const char* name) {
        for (const auto& keyword : combined.metadata().keywords) {
            if (keyword.name == name) {
                return std::get<std::string>(keyword.value);
            }
        }
        return std::string();
    };
    CHECK(value("FILTER_R") == "SII");
    CHECK(value("FILTER_G") == "Ha");
    CHECK(value("FILTER_B") == "OIII");
    CHECK(value("FILTER").empty());
    CHECK(setting(finding(suggest(combined.metadata()), SuggestionTopic::channel_filters),
                  "filters") == "narrowband");

    // A channel mixed from two sources has no single filter.
    starbench::ChannelMix mix = starbench::plain_channel_mix();
    mix.weights[1] = {0.5, 0.5, 0.0};
    const starbench::Image mixed = starbench::combine_channels(sources, mix);
    const auto& keywords = mixed.metadata().keywords;
    CHECK(std::none_of(keywords.begin(), keywords.end(),
                       [](const auto& keyword) { return keyword.name == "FILTER_G"; }));
    CHECK(std::any_of(keywords.begin(), keywords.end(),
                      [](const auto& keyword) { return keyword.name == "FILTER_R"; }));
}

TEST_CASE("Camera suggestions: the settings go into the calibration and Dual-Band Separation",
          "[camera_suggestions]") {
    const CameraSuggestions found = suggest(header(
        {{"BAYERPAT", "RGGB"}, {"INSTRUME", "ZWO ASI2600MC Pro"}, {"FILTER", "ZWO Duo-Band"}}));
    ParameterSet certain = calibration_parameters();
    CHECK(starbench::take_camera_suggestions(certain, found, true) ==
          std::vector<std::string>{"camera"});
    CHECK(certain.choice("camera") == "colour");
    CHECK(certain.choice("colour_sensor") ==
          ParameterSet(certain.declaration()).choice("colour_sensor"));

    ParameterSet all = calibration_parameters();
    const std::vector<std::string> taken = starbench::take_camera_suggestions(all, found);
    CHECK(taken == std::vector<std::string>{"camera", "colour_sensor", "front_filter"});
    CHECK(all.choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(all.choice("front_filter") == "spcc.zwo_duo-band_cleaned");

    auto duo = starbench::find_process(starbench::duo_narrowband_identifier)->default_parameters();
    CHECK(starbench::take_camera_suggestions(duo, found) ==
          std::vector<std::string>{"colour_sensor", "front_filter"});
    CHECK(duo.choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(duo.choice("front_filter") == "spcc.zwo_duo-band_cleaned");

    ParameterSet dual(starbench::find_process(starbench::dual_band_identifier)->declaration());
    starbench::take_camera_suggestions(dual, found);
    CHECK(dual.choice("camera") == "colour");
    CHECK(dual.choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(dual.choice("filter_curve") == "spcc.zwo_duo-band_cleaned");
    CHECK(dual.choice("matrix") == "filter_curve");

    // A mono camera's channels.
    ParameterSet mono = calibration_parameters();
    starbench::take_camera_suggestions(mono, suggest(header({{"INSTRUME", "ZWO ASI2600MM Pro"},
                                                             {"FILTER_R", "SII"},
                                                             {"FILTER_G", "Ha"},
                                                             {"FILTER_B", "OIII"}})));
    CHECK(mono.choice("camera") == "mono");
    CHECK(mono.choice("sensor") == "starbench.sony_imx571_mono");
    CHECK(mono.choice("filters") == "narrowband");
    CHECK(mono.real("red_centre") == 672.4);
    CHECK(mono.real("green_centre") == 656.28);

    // Flux Calibration describes the camera with the same settings.
    ParameterSet flux(
        starbench::find_process(starbench::flux_calibration_identifier)->declaration());
    CHECK(starbench::take_camera_suggestions(flux, found) ==
          std::vector<std::string>{"camera", "colour_sensor", "front_filter"});
    CHECK(flux.choice("camera") == "colour");
    CHECK(flux.choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(flux.choice("front_filter") == "spcc.zwo_duo-band_cleaned");

    // Another process is left alone.
    ParameterSet other(starbench::find_process("invert")->declaration());
    const ParameterSet before = other;
    CHECK(starbench::take_camera_suggestions(other, found).empty());
    CHECK(other == before);
}

TEST_CASE("Camera suggestions: the reader of the table says what is wrong and where",
          "[camera_suggestions]") {
    const auto entries = starbench::read_camera_table(
        "\xEF\xBB\xBF# a comment\r\nmaker\tcamera\tsensor\tkind\tsource\r\n\r\n"
        "Me\tCam 1\tSony IMX571\tmono\t\r\n",
        "mine.tsv");
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].camera == "Cam 1");
    CHECK_FALSE(entries[0].colour);
    CHECK(entries[0].origin == "mine.tsv line 4");
    CHECK_THROWS_WITH(starbench::read_camera_table("Me\tCam\tSony\tcolour\n", "a.tsv"),
                      ContainsSubstring("a.tsv line 1: 4 fields"));
    CHECK_THROWS_WITH(starbench::read_camera_table("Me\tCam\tSony\tgrey\tx\n", "a.tsv"),
                      ContainsSubstring("colour or mono"));
    CHECK_THROWS_WITH(starbench::read_camera_table("Me\t\tSony\tmono\tx\n", "a.tsv"),
                      ContainsSubstring("are needed"));

    // The user's own table comes first, and a broken one is reported, not fatal.
    const auto folder = starbench::test::fresh_directory("camera_suggestions_own_table");
    {
        std::ofstream own(folder / "cameras.tsv");
        own << "Me\tMy Cam\tSony IMX571\tcolour\tmeasured myself\n";
    }
    std::vector<std::string> problems;
    const auto table = starbench::camera_table(&problems, folder);
    CHECK(problems.empty());
    REQUIRE(table.size() > 1);
    CHECK(table.front().camera == "My Cam");
    {
        std::ofstream own(folder / "cameras.tsv");
        own << "Me\tMy Cam\n";
    }
    problems.clear();
    CHECK_FALSE(starbench::camera_table(&problems, folder).empty());
    REQUIRE(problems.size() == 1);
    CHECK_THAT(problems[0], ContainsSubstring("cameras.tsv line 1"));

    // The suggestions made from the tables on disk name the table that was left out.
    starbench::set_curve_folder(folder);
    const CameraSuggestions suggestions =
        starbench::suggest_camera(header({{"INSTRUME", "ZWO ASI2600MC Pro"}}), 3);
    starbench::set_curve_folder({});
    CHECK(suggestions.suggests());
    CHECK(suggestions.table_problems == problems);
}

TEST_CASE("Camera suggestions: the user's own entry of a camera replaces the shipped one",
          "[camera_suggestions]") {
    const auto folder = starbench::test::fresh_directory("camera_suggestions_replaced");
    const auto shipped = starbench::camera_table(nullptr, folder);
    {
        // The maker and camera are written in another way than the shipped table does.
        std::ofstream own(folder / "cameras.tsv");
        own << "zwo\tASI-2600MC PRO\tSony IMX585\tcolour\tmeasured myself\n"
               "Me\tASI2600MM Pro\tSony IMX585\tcolour\tmeasured myself\n";
    }
    std::vector<std::string> problems;
    const auto table = starbench::camera_table(&problems, folder);
    CHECK(problems.empty());
    // One entry of the shipped table gives way. A camera of the same name by another maker is
    // another camera.
    CHECK(table.size() == shipped.size() + 1);
    const auto suggested = [&](const char* name) {
        return finding(starbench::suggest_camera(header({{"INSTRUME", name}}), 3, curves(), table),
                       SuggestionTopic::sensor);
    };
    const CameraSuggestion own = suggested("ZWO ASI2600MC Pro");
    CHECK(own.status == SuggestionStatus::suggested);
    CHECK(setting(own, "colour_sensor") == "spcc.sony_imx585");
    CHECK(suggested("ASI2600MM Pro").status == SuggestionStatus::ambiguous);
    // The others of the shipped table are found as before.
    CHECK(setting(suggested("ZWO ASI2600MC Air"), "colour_sensor") == "spcc.sony_imx571");
}

TEST_CASE("Camera suggestions: every camera of the shipped table has its sensor's curves",
          "[camera_suggestions]") {
    REQUIRE(std::filesystem::is_regular_file(starbench::shipped_camera_table()));
    std::vector<std::string> problems;
    const auto folder = starbench::test::fresh_directory("camera_suggestions_shipped");
    const std::vector<CameraTableEntry> table = starbench::camera_table(&problems, folder);
    CHECK(problems.empty());
    CHECK(table.size() >= 150);
    std::set<std::string> names;
    for (const CameraTableEntry& entry : table) {
        INFO(entry.origin << ": " << entry.maker << " " << entry.camera);
        CHECK(entry.source.starts_with("https://"));
        // No camera twice, by its name with or without the maker's.
        CHECK(names.insert(starbench::normalised_camera_name(entry.maker + " " + entry.camera))
                  .second);
        // Its own name finds it, with the sensor and kind the table gives.
        const CameraSuggestions found =
            starbench::suggest_camera(header({{"INSTRUME", entry.maker + " " + entry.camera}}),
                                      entry.colour ? 3 : 1, curves(), table);
        const CameraSuggestion sensor = finding(found, SuggestionTopic::sensor);
        CHECK(sensor.status == SuggestionStatus::suggested);
        CHECK(setting(sensor, "camera") == (entry.colour ? "colour" : "mono"));
        CHECK_FALSE(setting(sensor, entry.colour ? "colour_sensor" : "sensor").empty());
    }
}
