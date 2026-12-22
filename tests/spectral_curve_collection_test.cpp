// SPDX-License-Identifier: GPL-3.0-or-later

// The collections of camera and filter curves (starbench/spectral_curves.h): the reader of their
// JSON format (units, ranges, every type, channels, identifiers, malformed files), a folder in
// which one bad file hides nothing else, the collections that come with Starbench (every file
// of data/curves read, the counts, the descriptions), the choices of the colour calibration with
// them, and calibrations on the synthetic colour field with a colour sensor of the Siril SPCC
// database, with a filter in front of it, and with a mono sensor of Starbench's collection
// behind a set of RGB filters.

#include "plate_test_support.h"
#include "test_support.h"

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/process.h>
#include <starbench/spcc_database.h>
#include <starbench/spectral_calibration.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_catalogue.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;
using starbench::CollectionCurveType;
using starbench::Curve;
using starbench::CurveCollection;
using starbench::CurveError;
using starbench::CurveKind;

namespace {

const CurveCollection& spcc_collection() { return starbench::curve_collections()[0]; }

/// One curve of the format, with the members that vary; the others as a file has them.
std::string entry(const std::string& type, const std::string& channel, const std::string& name,
                  const std::string& wavelengths, const std::string& units,
                  const std::string& values, const std::string& range,
                  const std::string& model = "Test model") {
    std::string text = R"({"model": ")" + model + R"(", "name": ")" + name + R"(", "type": ")" +
                       type + R"(", "dataQualityMarker": 2, "dataSource": "a test", )" +
                       R"("manufacturer": "Testmaker", "version": 1, )";
    if (!channel.empty()) {
        text += R"("channel": ")" + channel + R"(", )";
    }
    text += R"("wavelength": {"value": [)" + wavelengths + R"(], "units": ")" + units +
            R"("}, "values": {"value": [)" + values + R"(], "range": )" + range + "}}";
    return text;
}

std::string mono_sensor(const std::string& wavelengths, const std::string& units,
                        const std::string& values, const std::string& range) {
    return "[" + entry("MONO_SENSOR", "", "Sensor", wavelengths, units, values, range) + "]";
}

std::vector<Curve> read(const std::string& text, const std::string& file = "f/Test File.json") {
    return starbench::read_collection_file(text, file, spcc_collection());
}

/// The message of the CurveError that reading the text throws; empty if it reads.
std::string problem_of(const std::string& text) {
    try {
        (void)read(text, "bad.json");
    } catch (const CurveError& error) {
        return error.what();
    }
    return {};
}

/// The curves of the shipped collections with the model, by channel.
std::map<std::string, Curve> by_channel(const std::string& model, CollectionCurveType type) {
    std::map<std::string, Curve> found;
    for (const Curve& curve : starbench::collection_curves()) {
        const auto& entry = curve.info().collection;
        if (entry && entry->model == model && entry->type == type) {
            found.emplace(entry->channel, curve);
        }
    }
    return found;
}

const starbench::Process& spcc() {
    return *starbench::find_process(starbench::colour_calibration_identifier);
}

void check_factors(const std::array<double, 3>& found, const std::array<double, 3>& truth,
                   double tolerance) {
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c, found[c], truth[c]);
        CHECK(std::abs(found[c] / truth[c] - 1.0) < tolerance);
    }
}

} // namespace

TEST_CASE("A collection's file gives its wavelengths in nanometres from every unit",
          "[spectral_curves][collection]") {
    const auto first = [](const std::string& text) { return read(text).front(); };
    for (const auto& [units, wavelengths] :
         std::vector<std::pair<std::string, std::string>>{{"nm", "400, 500, 600"},
                                                          {"micrometer", "0.4, 0.5, 0.6"},
                                                          {"micrometres", "0.4, 0.5, 0.6"},
                                                          {"angstrom", "4000, 5000, 6000"},
                                                          {"angstroms", "4000, 5000, 6000"},
                                                          {"m", "4e-7, 5e-7, 6e-7"}}) {
        CAPTURE(units);
        const Curve curve = first(mono_sensor(wavelengths, units, "0.2, 0.5, 0.3", "1"));
        const auto points = curve.points();
        REQUIRE(points.size() == 3);
        CHECK(points[0].wavelength == Catch::Approx(400.0).epsilon(1e-12));
        CHECK(points[1].wavelength == Catch::Approx(500.0).epsilon(1e-12));
        CHECK(points[2].wavelength == Catch::Approx(600.0).epsilon(1e-12));
        CHECK(points[1].value == 0.5);
    }
    CHECK_THAT(problem_of(mono_sensor("400, 500", "furlong", "0.2, 0.5", "1")),
               ContainsSubstring("the unit of wavelength \"furlong\" is none of"));
}

TEST_CASE("A collection's file gives its values by their range", "[spectral_curves][collection]") {
    // Percent and fractions.
    CHECK(read(mono_sensor("400, 500", "nm", "20, 80", "100")).front().points()[1].value ==
          Catch::Approx(0.8));
    CHECK(read(mono_sensor("400, 500", "nm", "0.2, 0.8", "1")).front().points()[1].value == 0.8);
    CHECK(read(mono_sensor("400, 500", "nm", "51, 204", "255")).front().points()[1].value ==
          Catch::Approx(0.8));

    // A range the values contradict is read as they show, and the source note says so.
    const Curve percent = read(mono_sensor("400, 500", "nm", "20, 90.8", "1")).front();
    CHECK(percent.points()[1].value == Catch::Approx(0.908));
    CHECK_THAT(percent.source(), ContainsSubstring("they are read as percent"));
    const Curve fractions = read(mono_sensor("400, 500", "nm", "0.2, 0.97", "100")).front();
    CHECK(fractions.points()[1].value == 0.97);
    CHECK_THAT(fractions.source(), ContainsSubstring("they are read as fractions"));

    // Up to 1 % above the range is 1; more is refused.
    const Curve capped = read(mono_sensor("400, 500", "nm", "50, 100.3", "100")).front();
    CHECK(capped.points()[1].value == 1.0);
    CHECK_THAT(capped.source(), ContainsSubstring("taken as 1"));
    CHECK_THAT(problem_of(mono_sensor("400, 500", "nm", "50, 103", "100")),
               ContainsSubstring("the value 103 is above the range 100"));
    CHECK_THAT(problem_of(mono_sensor("400, 500", "nm", "0.5, 0.6", "0")),
               ContainsSubstring("the range 0 is not above 0"));

    // White references are spectra: their values are taken as they are.
    const Curve white =
        read("[" + entry("WB_REF", "", "Star", "300, 500, 700", "nm", "3, 150, 40", "1") + "]")
            .front();
    CHECK(white.kind() == CurveKind::white_reference);
    CHECK(white.points()[1].value == 150.0);
}

TEST_CASE("Every type of a collection's curve has its kind, channel and description",
          "[spectral_curves][collection]") {
    // A colour sensor: three channels that belong together, as kind filter.
    const std::string colour =
        "[" + entry("OSC_SENSOR", "RED", "Cam R", "400, 700", "nm", "0.1, 0.9", "1", "Cam") + "," +
        entry("OSC_SENSOR", "GREEN", "Cam G", "400, 700", "nm", "0.5, 0.4", "1", "Cam") + "," +
        entry("OSC_SENSOR", "BLUE", "Cam B", "400, 700", "nm", "0.9, 0.1", "1", "Cam") + "]";
    const std::vector<Curve> channels = read(colour, "osc_sensors/Maker_Cam.json");
    REQUIRE(channels.size() == 3);
    const std::array<std::string, 3> words{"red", "green", "blue"};
    for (std::size_t c = 0; c < 3; ++c) {
        const Curve& curve = channels[c];
        CHECK(curve.kind() == CurveKind::filter);
        CHECK(curve.identifier() == "spcc.maker_cam." + words[c]);
        CHECK(curve.name() == "Cam " + words[c]);
        REQUIRE(curve.info().collection);
        const starbench::CollectionEntry& described = *curve.info().collection;
        CHECK(described.type == CollectionCurveType::colour_sensor);
        CHECK(described.channel == words[c]);
        CHECK(described.model == "Cam");
        CHECK(described.maker == "Testmaker");
        CHECK(described.quality == 2);
        CHECK(described.data_source == "a test");
        CHECK(described.collection == "Siril SPCC database");
        CHECK(described.file == "osc_sensors/Maker_Cam.json");
        CHECK_THAT(curve.source(), StartsWith("From the Siril SPCC database "
                                              "(osc_sensors/Maker_Cam.json): Testmaker Cam, "
                                              "colour sensor, " +
                                              words[c] +
                                              " channel. Data source: a test. "
                                              "Quality 2: scanned from a plot"));
    }

    struct Case {
        std::string type;
        std::string channel;
        CurveKind kind;
        CollectionCurveType collection_type;
        std::string words;
    };
    for (const Case& item : std::vector<Case>{
             {"MONO_SENSOR", "", CurveKind::sensor, CollectionCurveType::mono_sensor, ""},
             {"MONO_FILTER", "LUM", CurveKind::filter, CollectionCurveType::mono_filter,
              "luminance"},
             {"MONO_FILTER", "BLUE GREEN", CurveKind::filter, CollectionCurveType::mono_filter,
              "blue and green"},
             {"MONO_FILTER", "UV", CurveKind::filter, CollectionCurveType::mono_filter,
              "ultraviolet"},
             {"OSC_FILTER", "", CurveKind::filter, CollectionCurveType::camera_filter, ""},
             {"OSC_LPF", "", CurveKind::filter, CollectionCurveType::built_in_filter, ""},
             {"WB_REF", "", CurveKind::white_reference, CollectionCurveType::white_reference,
              ""}}) {
        CAPTURE(item.type, item.channel);
        const std::vector<Curve> curves = read(
            "[" + entry(item.type, item.channel, "One", "400, 700", "nm", "0.5, 0.5", "1") + "]",
            "x/One_Thing.json");
        REQUIRE(curves.size() == 1);
        CHECK(curves[0].identifier() == "spcc.one_thing");
        CHECK(curves[0].kind() == item.kind);
        CHECK(curves[0].info().collection->type == item.collection_type);
        CHECK(curves[0].info().collection->channel == item.words);
    }
    for (const CollectionCurveType type :
         {CollectionCurveType::mono_sensor, CollectionCurveType::colour_sensor,
          CollectionCurveType::mono_filter, CollectionCurveType::camera_filter,
          CollectionCurveType::built_in_filter, CollectionCurveType::white_reference}) {
        CHECK_FALSE(starbench::collection_curve_type_text(type).empty());
    }
    for (int quality = 1; quality <= 5; ++quality) {
        CHECK_FALSE(starbench::curve_quality_text(quality).empty());
    }
    CHECK(starbench::curve_quality_text(0).empty());

    // One object instead of a list; a maker "N/A" is generic; the comment joins the source.
    const std::string single = R"({"model": "M", "name": "N", "type": "OSC_FILTER",
        "dataQualityMarker": 3, "dataSource": "s", "manufacturer": "N/A", "version": 1,
        "comment": "Said about it.", "wavelength": {"value": [400, 500], "units": "nm"},
        "values": {"value": [0.5, 0.5], "range": 1}})";
    const std::vector<Curve> one = read(single, "No_Filter.json");
    REQUIRE(one.size() == 1);
    CHECK(one[0].info().collection->maker == "Generic");
    CHECK_THAT(one[0].source(), ContainsSubstring("Said about it."));

    // Curves of a set are told apart by their names, and the same name twice by a number.
    const std::string set =
        "[" + entry("MONO_FILTER", "RED", "Red (E series)", "400, 700", "nm", "0.5, 0.5", "1") +
        "," + entry("MONO_FILTER", "RED", "Red (I series)", "400, 700", "nm", "0.5, 0.5", "1") +
        "," + entry("MONO_FILTER", "RED", "Red (I series)", "400, 700", "nm", "0.4, 0.4", "1") +
        "]";
    const std::vector<Curve> filters = read(set, "mono_filters/Gen2 RGB.json");
    REQUIRE(filters.size() == 3);
    CHECK(filters[0].identifier() == "spcc.gen2_rgb.red_e_series");
    CHECK(filters[1].identifier() == "spcc.gen2_rgb.red_i_series");
    CHECK(filters[2].identifier() == "spcc.gen2_rgb.red_i_series-2");
}

TEST_CASE("A collection's points are sorted and points at one wavelength averaged",
          "[spectral_curves][collection]") {
    const Curve curve =
        read(mono_sensor("500, 400, 600, 600", "nm", "0.5, 0.4, 0.2, 0.4", "1")).front();
    const auto points = curve.points();
    REQUIRE(points.size() == 3);
    CHECK(points[0].wavelength == 400.0);
    CHECK(points[1].wavelength == 500.0);
    CHECK(points[2].wavelength == 600.0);
    CHECK(points[2].value == Catch::Approx(0.3));
    CHECK_THAT(curve.source(), ContainsSubstring("sorted by wavelength"));
    CHECK_THAT(curve.source(), ContainsSubstring("averaged"));
}

TEST_CASE("A malformed collection file is refused with the file and what is wrong",
          "[spectral_curves][collection]") {
    const auto refused = [](const std::string& text, const std::string& what) {
        CAPTURE(text);
        const std::string problem = problem_of(text);
        CHECK_THAT(problem, StartsWith("bad.json: "));
        CHECK_THAT(problem, ContainsSubstring(what));
    };
    refused("[{\"model\": ", "not valid JSON");
    refused("42", "neither a list of curves nor one curve");
    refused("[]", "no curves");
    refused("[3]", "curve 1: it is not a JSON object");
    refused(R"([{"name": "x"}])", "\"type\" is missing");
    refused("[" + entry("MONO", "", "S", "400, 500", "nm", "0.1, 0.2", "1") + "]",
            "the type \"MONO\" is none of");
    refused("[" + entry("OSC_SENSOR", "", "S", "400, 500", "nm", "0.1, 0.2", "1") + "]",
            "has no channel");
    refused("[" + entry("OSC_SENSOR", "LUM", "S", "400, 500", "nm", "0.1, 0.2", "1") + "]",
            "is not RED, GREEN or BLUE");
    refused("[" + entry("MONO_FILTER", "", "S", "400, 500", "nm", "0.1, 0.2", "1") + "]",
            "a mono filter's curve has no channel");
    refused(mono_sensor("400, 500, 600", "nm", "0.1, 0.2", "1"), "3 wavelengths but 2 values");
    refused(mono_sensor("400", "nm", "0.1", "1"), "fewer than two points");
    refused(mono_sensor("400, 500", "nm", "0.1, -0.2", "1"), "the value -0.2 is below 0");
    refused(mono_sensor("400, 5000", "nm", "0.1, 0.2", "1"), "the wavelength 5000 nm is outside");
    refused(mono_sensor("400, \"x\"", "nm", "0.1, 0.2", "1"),
            "item 2 of \"wavelength.value\" is not a number");
    refused(mono_sensor("400, 500", "nm", "0.1, 0.2", "\"one\""),
            "\"values.range\" is not a number");
    refused(mono_sensor("400, 400", "nm", "0.1, 0.2", "1"), "its points lie at one wavelength");
    // In a file of several curves the message names the curve.
    refused("[" + entry("MONO_SENSOR", "", "Good", "400, 500", "nm", "0.1, 0.2", "1") + "," +
                entry("MONO_SENSOR", "", "Bad one", "400, 500", "nm", "0.1, 1.2", "1") + "]",
            "curve 2 (Bad one): the value 1.2 is above the range 1");
}

TEST_CASE("A folder of collections reads every good file, whatever the bad ones",
          "[spectral_curves][collection]") {
    const std::filesystem::path folder = starbench::test::fresh_directory("curve_collections");
    const std::filesystem::path spcc = folder / "siril-spcc-database";
    for (const char* part : {"mono_sensors", "osc_filters", "wb_refs"}) {
        std::filesystem::create_directories(spcc / part);
    }
    std::filesystem::create_directories(folder / "starbench");
    starbench::test::write_file(spcc / "mono_sensors" / "A.json",
                                mono_sensor("400, 500", "nm", "0.1, 0.2", "1"));
    starbench::test::write_file(spcc / "mono_sensors" / "B broken.json", "[{\"model\": ");
    starbench::test::write_file(
        spcc / "osc_filters" / "C.json",
        "[" + entry("OSC_FILTER", "", "C", "400, 500", "nm", "50, 60", "100") + "]");
    // The same identifier as A.json, and a schema, which is not a curve.
    starbench::test::write_file(spcc / "wb_refs" / "a.json",
                                "[" + entry("WB_REF", "", "A", "400, 500", "nm", "1, 2", "1") +
                                    "]");
    starbench::test::write_file(spcc / "spcc-database-schema.json", "{\"title\": \"schema\"}");
    starbench::test::write_file(folder / "starbench" / "Mine.json",
                                mono_sensor("400, 500", "nm", "0.3, 0.2", "1"));

    std::vector<std::string> problems;
    const std::vector<Curve> curves = starbench::read_curve_collections(folder, &problems);
    REQUIRE(curves.size() == 3);
    CHECK(curves[0].identifier() == "spcc.a");
    CHECK(curves[1].identifier() == "spcc.c");
    CHECK(curves[1].points()[1].value == Catch::Approx(0.6));
    CHECK(curves[2].identifier() == "starbench.mine");
    CHECK(curves[2].info().collection->collection == "Starbench curve collection");
    REQUIRE(problems.size() == 2);
    CHECK_THAT(problems[0], ContainsSubstring("B broken.json: it is not valid JSON"));
    CHECK_THAT(problems[1], ContainsSubstring("a.json: the identifier 'spcc.a' is taken"));
    CHECK(starbench::read_curve_collections(folder / "nothing").empty());
}

TEST_CASE("Only Starbench mono profiles can name proxy models", "[spectral_curves][collection]") {
    const auto& own = starbench::curve_collections()[1];
    const auto profile = [](const std::string& models) {
        return R"({"proxyFor":)" + models + "," +
               entry("MONO_SENSOR", "", "Sensor", "400,500", "nm", "0.5,0.6", "1").substr(1);
    };
    const auto load = [&](const std::string& text) {
        return starbench::read_collection_file(text, "Sensor.json", own);
    };
    const std::string valid = profile(R"(["Test Model B"])");
    CHECK(read(valid).size() == 1); // Upstream fields cannot create Starbench identifiers.
    CHECK(load(valid).size() == 2);
    CHECK_THROWS_AS(load("[" + valid + "," + valid + "]"), CurveError);
    CHECK_THROWS_AS(load(profile(R"(["Sensor"])")), CurveError);
    CHECK_THROWS_AS(load(profile(R"(["B", "b"])")), CurveError);
    CHECK_THROWS_AS(load(profile(R"([" "])")), CurveError);
    CHECK_THROWS_AS(load(profile("[5]")), CurveError);
    CHECK_THROWS_AS(load(profile("false")), CurveError);
    std::string filter = valid;
    filter.replace(filter.find("MONO_SENSOR"), 11, "OSC_FILTER");
    CHECK_THROWS_AS(load(filter), CurveError);
}

TEST_CASE("Every file of the shipped collections is read", "[spectral_curves][collection]") {
    const std::filesystem::path folder = starbench::shipped_curve_folder();
    REQUIRE_FALSE(folder.empty());
    // Every file by itself.
    std::size_t files = 0;
    for (const CurveCollection& collection : starbench::curve_collections()) {
        const std::filesystem::path root = folder / std::string(collection.folder);
        REQUIRE(std::filesystem::is_directory(root));
        for (const auto& item : std::filesystem::recursive_directory_iterator(root)) {
            const std::string name = item.path().filename().string();
            if (!item.is_regular_file() || !name.ends_with(".json") ||
                name.ends_with("schema.json")) {
                continue;
            }
            ++files;
            CAPTURE(item.path());
            std::ifstream stream(item.path(), std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(stream)),
                                   std::istreambuf_iterator<char>());
            std::vector<Curve> curves;
            REQUIRE_NOTHROW(
                curves = starbench::read_collection_file(
                    text, item.path().lexically_relative(root).generic_string(), collection));
            CHECK_FALSE(curves.empty());
        }
    }
    CHECK(files == 8);

    // All together: no problems, unique identifiers, every curve described.
    std::vector<std::string> problems;
    const auto curves = starbench::read_curve_collections(folder, &problems);
    CHECK(problems.empty());
    for (const std::string& problem : problems) {
        UNSCOPED_INFO(problem);
    }
    CHECK(curves.size() == 14);
    std::set<std::string> identifiers;
    std::map<CollectionCurveType, std::size_t> counts;
    std::map<std::string, std::set<std::string>> colour_channels;
    for (const Curve& curve : curves) {
        CAPTURE(curve.identifier());
        CHECK(identifiers.insert(curve.identifier()).second);
        REQUIRE(curve.info().collection);
        const starbench::CollectionEntry& described = *curve.info().collection;
        ++counts[described.type];
        CHECK_FALSE(described.maker.empty());
        CHECK_FALSE(described.model.empty());
        CHECK_FALSE(described.data_source.empty());
        CHECK(described.quality >= 1);
        CHECK(described.quality <= 5);
        CHECK_THAT(curve.source(), StartsWith("From the " + described.collection));
        if (described.type == CollectionCurveType::colour_sensor) {
            colour_channels[described.file].insert(described.channel);
        }
    }
    CHECK(counts[CollectionCurveType::mono_sensor] == 5);
    CHECK(counts[CollectionCurveType::colour_sensor] == 3);
    CHECK(counts[CollectionCurveType::mono_filter] == 0);
    CHECK(counts[CollectionCurveType::camera_filter] == 2);
    CHECK(counts[CollectionCurveType::built_in_filter] == 1);
    CHECK(counts[CollectionCurveType::white_reference] == 3);
    CHECK(colour_channels.size() == 1);
    for (const auto& [file, channels] : colour_channels) {
        CAPTURE(file);
        CHECK(channels == std::set<std::string>{"red", "green", "blue"});
    }

    // One published measurement, five stable profile identifiers.
    const auto reference = starbench::find_curve("starbench.sony_imx455_mono");
    REQUIRE(reference);
    REQUIRE(reference->points().size() == 31);
    CHECK(reference->first_wavelength() == 350.0);
    CHECK(reference->last_wavelength() == 1100.0);
    CHECK(reference->peak() == 0.8);
    CHECK(reference->value_at(475.0) == 0.8);
    CHECK(reference->value_at(700.0) == 0.3654);
    CHECK(reference->name() == "Sony IMX455 (mono)");
    for (const char* chip : {"411", "455", "461", "533", "571"}) {
        const std::string model = std::string("Sony IMX") + chip + " (mono)";
        CAPTURE(model);
        const auto curve =
            starbench::find_curve(std::string("starbench.sony_imx") + chip + "_mono");
        REQUIRE(curve);
        REQUIRE(curve->info().collection);
        CHECK(curve->kind() == CurveKind::sensor);
        const auto& entry = *curve->info().collection;
        CHECK(entry.quality == 2);
        CHECK(entry.maker == "Sony");
        CHECK(entry.model == model);
        CHECK(entry.file == "Sony_IMX455_mono.json");
        CHECK(entry.data_source == "https://arxiv.org/abs/2302.03700v2");
        CHECK_THAT(curve->source(), ContainsSubstring("CC BY 4.0"));
        CHECK(std::ranges::equal(curve->points(), reference->points()));
        if (curve->identifier() != reference->identifier()) {
            CHECK_THAT(curve->name(), StartsWith(model));
            CHECK_THAT(curve->name(), ContainsSubstring("approximation from Sony IMX455"));
        }
    }
    CHECK_FALSE(identifiers.contains("starbench.sony_imx174_mono"));
    CHECK_FALSE(identifiers.contains("starbench.sony_imx462_mono"));
    CHECK(identifiers.contains("spcc.sony_imx477.green"));
    CHECK_FALSE(identifiers.contains("spcc.canon_eos20d.green"));
    CHECK_FALSE(identifiers.contains("spcc.nikon_d90.blue"));
}

TEST_CASE("SPCC needs consent for every request and rejects invalid responses",
          "[spectral_curves][spcc]") {
    struct Transport final : starbench::HttpTransport {
        int requests = 0;
        int status = 200;
        starbench::HttpResponse post(const starbench::HttpRequest&,
                                     const std::atomic<bool>*) override {
            FAIL("SPCC must never post data");
        }
        starbench::HttpPartResponse
        get_part(const starbench::HttpPartRequest& request, const std::atomic<bool>*,
                 const std::function<void(const starbench::TransferProgress&)>&) override {
            ++requests;
            CHECK_THAT(request.url,
                       StartsWith("https://gitlab.com/free-astro/siril-spcc-database/"));
            CHECK(request.url.find(starbench::spcc_revision) != std::string::npos);
            CHECK(request.first == 0);
            CHECK(request.length == 4 * 1024 * 1024);
            starbench::HttpPartResponse response;
            response.status = status;
            response.body = "not an archive";
            return response;
        }
    } transport;
    const bool before = starbench::spcc_database_installed();
    std::atomic<bool> cancel{true};
    CHECK_THROWS_AS(starbench::download_spcc_database(transport, false), CurveError);
    CHECK_THROWS_AS(starbench::download_spcc_database(transport, true, &cancel),
                    starbench::CatalogueCancelled);
    CHECK(transport.requests == 0);
    for (int status : {200, 206, 404}) {
        transport.status = status;
        CHECK_THROWS_AS(starbench::download_spcc_database(transport, true), CurveError);
        CHECK_THROWS_AS(starbench::download_spcc_database(transport, false), CurveError);
    }
    CHECK(transport.requests == 3);
    CHECK(starbench::spcc_database_installed() == before);
}

TEST_CASE("The calibration's choices list the collections by maker",
          "[spectral_curves][collection][spcc]") {
    const auto options_of = [](const char* parameter) {
        const auto* declared = spcc().declaration().find_parameter(parameter);
        REQUIRE(declared != nullptr);
        return starbench::choice_options(std::get<starbench::ChoiceParameter>(declared->kind));
    };
    const auto red = options_of("red_filter");
    REQUIRE(red.size() > 70);
    CHECK(red.front().identifier == "ideal_red");
    CHECK(red.front().group.empty());
    // Groups follow each other: each group appears in one run among the listed options, and
    // in one among those offered on request.
    std::set<std::pair<bool, std::string>> seen;
    std::pair<bool, std::string> group;
    for (const auto& option : red) {
        const std::pair<bool, std::string> here{option.offer == starbench::OptionOffer::on_request,
                                                option.group};
        if (here != group) {
            CHECK(seen.insert(here).second);
            group = here;
        }
    }
    CHECK(seen.contains({true, "Sony"}));
    CHECK(seen.contains({false, "Astronomik"}));
    const auto imx571 = std::find_if(red.begin(), red.end(), [](const auto& option) {
        return option.identifier == "spcc.sony_imx571.red";
    });
    REQUIRE(imx571 != red.end());
    CHECK(imx571->label == "IMX571 red, colour sensor");
    CHECK(imx571->group == "Sony");
    CHECK_THAT(imx571->help, ContainsSubstring("Siril SPCC database"));
    // Red, green and blue of one sensor follow each other in that order.
    CHECK((imx571 + 1)->identifier == "spcc.sony_imx571.green");
    CHECK((imx571 + 2)->identifier == "spcc.sony_imx571.blue");

    const auto sensors = options_of("sensor");
    CHECK(std::any_of(sensors.begin(), sensors.end(), [](const auto& option) {
        return option.identifier == "starbench.sony_imx455_mono" && option.group == "Sony" &&
               option.label == "IMX455 (mono)";
    }));
    const auto front = options_of("front_filter");
    REQUIRE_FALSE(front.empty());
    CHECK(front.front().identifier == "none");
    CHECK(std::any_of(front.begin(), front.end(), [](const auto& option) {
        return option.group == "Optolong" && option.label == "L-Pro";
    }));
    const auto whites = options_of("white_reference");
    CHECK(std::any_of(whites.begin(), whites.end(), [](const auto& option) {
        return option.identifier == "spcc.average_spiral_galaxy";
    }));

    // A value that is not among so many options, and no name an imported curve could have,
    // gives a message of reasonable length.
    starbench::ParameterSet settings = spcc().default_parameters();
    try {
        settings.set("red_filter", std::string("no such curve"));
        FAIL("a missing curve was taken");
    } catch (const starbench::ParameterError& error) {
        CHECK_THAT(error.problem(), ContainsSubstring(" more"));
        CHECK(error.problem().size() < 1200);
    }
}

TEST_CASE("The calibration works with a synthetic colour sensor and a filter in front of it",
          "[spectral_curves][collection][spcc]") {
    const auto channels = by_channel("Sony IMX571", CollectionCurveType::colour_sensor);
    REQUIRE(channels.size() == 3);
    const std::array<std::string, 3> words{"red", "green", "blue"};
    starbench::CameraResponse camera;
    for (std::size_t c = 0; c < 3; ++c) {
        camera.channels[c] = starbench::ChannelResponse{words[c], {channels.at(words[c])}};
    }
    camera.sensor = starbench::flat_quantum_efficiency();

    starbench::test::ColourFieldSpec spec;
    spec.camera = std::make_shared<starbench::CameraResponse>(camera);
    spec.gains = {0.8, 1.0, 1.2};
    const starbench::test::ColourField field = starbench::test::make_colour_field(spec);
    const starbench::test::MemoryCatalogue catalogue(field.sky, field.spectra);
    starbench::ParameterSet settings = spcc().default_parameters();
    for (std::size_t c = 0; c < 3; ++c) {
        settings.set(words[c] + "_filter", channels.at(words[c]).identifier());
    }
    const starbench::CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE_FALSE(fit.refusal);
    const Curve white = *starbench::find_curve("galaxy_sb");
    check_factors(fit.factors, starbench::test::true_colour_factors(camera, white, spec.gains),
                  0.01);

    // A light pollution filter in front of the same camera.
    const auto lpro =
        std::find_if(starbench::collection_curves().begin(), starbench::collection_curves().end(),
                     [](const Curve& curve) { return curve.name() == "Optolong L-Pro"; });
    REQUIRE(lpro != starbench::collection_curves().end());
    starbench::CameraResponse filtered = camera;
    for (starbench::ChannelResponse& channel : filtered.channels) {
        channel.filters.push_back(*lpro);
    }
    starbench::test::ColourFieldSpec behind = spec;
    behind.camera = std::make_shared<starbench::CameraResponse>(filtered);
    const starbench::test::ColourField filtered_field = starbench::test::make_colour_field(behind);
    const starbench::test::MemoryCatalogue filtered_catalogue(filtered_field.sky,
                                                              filtered_field.spectra);
    settings.set("front_filter", lpro->identifier());
    const starbench::CatalogueColourCalibration with_filter =
        starbench::fit_colour_to_catalogue(filtered_field.image, settings, filtered_catalogue);
    REQUIRE_FALSE(with_filter.refusal);
    const std::array<double, 3> truth =
        starbench::test::true_colour_factors(filtered, white, behind.gains);
    check_factors(with_filter.factors, truth, 0.01);
    // Without the filter the expected colours are those of another camera.
    const std::array<double, 3> unfiltered =
        starbench::test::true_colour_factors(camera, white, behind.gains);
    CAPTURE(truth, unfiltered);
    CHECK(std::max(std::abs(truth[0] / unfiltered[0] - 1.0),
                   std::abs(truth[2] / unfiltered[2] - 1.0)) > 0.005);
}

TEST_CASE("The calibration works with a shipped mono sensor behind synthetic RGB filters",
          "[spectral_curves][collection][spcc]") {
    const auto sensor = starbench::find_curve("starbench.sony_imx571_mono");
    REQUIRE(sensor);
    const auto filters = by_channel("Astronomik Deep Sky RGB", CollectionCurveType::mono_filter);
    REQUIRE(filters.size() == 3);
    const std::array<std::string, 3> words{"red", "green", "blue"};
    starbench::CameraResponse camera;
    for (std::size_t c = 0; c < 3; ++c) {
        camera.channels[c] = starbench::ChannelResponse{words[c], {filters.at(words[c])}};
    }
    camera.sensor = *sensor;

    starbench::test::ColourFieldSpec spec;
    spec.camera = std::make_shared<starbench::CameraResponse>(camera);
    spec.gains = {1.1, 1.0, 0.6};
    const starbench::test::ColourField field = starbench::test::make_colour_field(spec);
    const starbench::test::MemoryCatalogue catalogue(field.sky, field.spectra);
    starbench::ParameterSet settings = spcc().default_parameters();
    settings.set("sensor", sensor->identifier());
    for (std::size_t c = 0; c < 3; ++c) {
        settings.set(words[c] + "_filter", filters.at(words[c]).identifier());
    }
    settings.set("white_reference", std::string("sun_measured"));
    const starbench::CatalogueColourCalibration fit =
        starbench::fit_colour_to_catalogue(field.image, settings, catalogue);
    REQUIRE_FALSE(fit.refusal);
    check_factors(fit.factors,
                  starbench::test::true_colour_factors(
                      camera, *starbench::find_curve("sun_measured"), spec.gains),
                  0.01);
    // The sensor matters: a flat one gives other factors.
    starbench::CameraResponse flat = camera;
    flat.sensor = starbench::flat_quantum_efficiency();
    const auto with_flat = starbench::test::true_colour_factors(
        flat, *starbench::find_curve("sun_measured"), spec.gains);
    const auto with_sensor = starbench::test::true_colour_factors(
        camera, *starbench::find_curve("sun_measured"), spec.gains);
    CHECK(std::abs(with_flat[2] / with_sensor[2] - 1.0) > 0.01);
}
