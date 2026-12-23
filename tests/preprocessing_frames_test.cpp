// SPDX-License-Identifier: GPL-3.0-or-later

// The frames of preprocessing (starbench/preprocessing_frames.h): kinds from IMAGETYP, folder and
// file names; values from the header, XISF properties and the path, each with its source; nights;
// groups with the keywords kept apart and the tolerances; targets and stacks. Synthetic headers
// only.

#include <starbench/image_io.h>
#include <starbench/preprocessing_frames.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <tuple>
#include <vector>

using namespace starbench;
using namespace starbench::preprocessing;

namespace {

ImageMetadata metadata(std::initializer_list<HeaderKeyword> keywords) {
    ImageMetadata result;
    result.keywords = keywords;
    return result;
}

/// A description of a monochrome file of 24 x 16 integer samples with the keywords.
ImageFileInfo info(std::initializer_list<HeaderKeyword> keywords) {
    ImageFileInfo result;
    result.width = 24;
    result.height = 16;
    result.channels = 1;
    result.sample_format = SampleFormat::uint16;
    result.metadata = metadata(keywords);
    return result;
}

const CalendarDate night1{2026, 11, 13};
const CalendarDate night2{2026, 11, 14};

/// Facts of a monochrome frame of 24 x 16 pixels, as the tests of the rules set them.
FrameFacts facts(const char* filter, std::optional<double> exposure,
                 std::optional<CalendarDate> night, std::optional<double> temperature = -10.0) {
    FrameFacts result;
    result.width = 24;
    result.height = 16;
    result.channels = 1;
    result.sample_format = SampleFormat::uint16;
    if (filter != nullptr) {
        result.filter = {std::string(filter), ValueSource::header};
    }
    result.exposure = {exposure, exposure ? ValueSource::header : ValueSource::none};
    result.night = night;
    result.temperature = {temperature, temperature ? ValueSource::header : ValueSource::none};
    result.gain = {100.0, ValueSource::header};
    result.offset = {500.0, ValueSource::header};
    result.x_binning = {1.0, ValueSource::header};
    result.y_binning = {1.0, ValueSource::header};
    result.readout_mode = "Low Conversion Gain";
    return result;
}

Frame frame(const std::string& path, std::optional<FrameKind> kind, FrameFacts frame_facts) {
    Frame result;
    result.path = path;
    result.kind_choice = kind;
    result.facts = std::move(frame_facts);
    return result;
}

FrameFacts master(FrameFacts base) {
    base.sample_format = SampleFormat::float32;
    return base;
}

/// Each group as "kind:title:frames".
std::string summary(const std::vector<Group>& groups, const std::vector<Frame>& frames) {
    std::string text;
    for (const Group& group : groups) {
        if (!text.empty()) {
            text += ",";
        }
        text += std::string(group.kind ? frame_kind_identifier(*group.kind) : "unknown") + ":" +
                group_title(group, frames) + ":" + std::to_string(group.frames.size());
    }
    return text;
}

} // namespace

TEST_CASE("preprocessing frames: kinds from IMAGETYP, folders and file names", "[preprocessing]") {
    CHECK(kind_from_image_type("LIGHT") == FrameKind::light);
    CHECK(kind_from_image_type("Light Frame") == FrameKind::light);
    CHECK(kind_from_image_type("Flat Field") == FrameKind::flat);
    CHECK(kind_from_image_type("Dark") == FrameKind::dark);
    CHECK(kind_from_image_type("DARKFLAT") == FrameKind::dark);
    CHECK(image_type_names_flat_dark("Master Flat Dark"));
    CHECK_FALSE(image_type_names_flat_dark("Master Dark"));
    CHECK(kind_from_image_type("Master Dark") == FrameKind::dark);
    CHECK(kind_from_image_type("Bias Frame") == FrameKind::bias);
    CHECK(kind_from_image_type("zero") == FrameKind::bias);
    CHECK(kind_from_image_type("object") == FrameKind::light);
    CHECK_FALSE(kind_from_image_type("Focus").has_value());
    CHECK_FALSE(kind_from_image_type("").has_value());

    // The words of names, with or without an "s", "master" in front, in any case.
    const auto named = [](const char* name) {
        const auto kind = kind_from_name(name);
        return kind ? std::string(frame_kind_identifier(kind->kind)) +
                          (kind->flat_dark ? "/flat dark" : "")
                    : std::string("none");
    };
    CHECK(named("Darks") == "dark");
    CHECK(named("dark_300s_0001") == "dark");
    CHECK(named("FLATS") == "flat");
    CHECK(named("Light_M31_180s_0001") == "light");
    CHECK(named("lights") == "light");
    CHECK(named("bias") == "bias");
    CHECK(named("Biases") == "bias");
    CHECK(named("MasterDark_1x1_180s") == "dark");
    CHECK(named("masterflat_L") == "flat");
    CHECK(named("flatdarks") == "dark/flat dark");
    CHECK(named("DarkFlat_2s") == "dark/flat dark");
    CHECK(named("flat darks") == "dark/flat dark");
    CHECK(named("Flat-Dark") == "dark/flat dark");
    CHECK(named("M31_L_0001") == "none");
    CHECK(named("darkness") == "none");
    CHECK(named("2026-11-13") == "none");
    // Two kinds in one name name none.
    CHECK(named("lights and darks") == "none");

    // Recognised in this order: IMAGETYP, the folders (nearest first), the file name.
    const auto kind_of = [](std::initializer_list<HeaderKeyword> keywords, const char* path) {
        const FrameFacts found = recognise(info(keywords), path);
        return found.kind ? std::string(frame_kind_identifier(*found.kind)) + "/" +
                                std::string(value_source_identifier(found.kind.source))
                          : std::string("none");
    };
    CHECK(kind_of({{"IMAGETYP", std::string("Flat"), ""}}, "/n/darks/light_1.fits") ==
          "flat/header");
    CHECK(kind_of({}, "/n/darks/light_1.fits") == "dark/folder_name");
    CHECK(kind_of({}, "/n/lights/2026-11-13/darks/300s/f_1.fits") == "dark/folder_name");
    CHECK(kind_of({}, "/n/M31/2026-11-13/flat_L_001.fits") == "flat/file_name");
    CHECK(kind_of({}, "/n/M31/2026-11-13/L_001.fits") == "none");
    CHECK(kind_of({{"IMAGETYP", std::string("Focus"), ""}}, "C:\\n\\Bias\\b_1.fits") ==
          "bias/folder_name");
    RecognitionOptions header_only;
    header_only.kind_from_path = false;
    CHECK_FALSE(recognise(info({}), "/n/darks/1.fits", header_only).kind.has_value());
    const FrameFacts flat_dark = recognise(info({}), "/n/flatdarks/fd_1.fits");
    CHECK(flat_dark.kind == Recognised<FrameKind>{FrameKind::dark, ValueSource::folder_name});
    CHECK(flat_dark.flat_dark);

    // The kind of a frame: the user's, else the recognised one.
    Frame raw = frame("/n/darks/1.fits", std::nullopt, recognise(info({}), "/n/darks/1.fits"));
    CHECK(raw.kind() == FrameKind::dark);
    CHECK(raw.kind_source() == ValueSource::folder_name);
    raw.kind_choice = FrameKind::flat;
    CHECK(raw.kind() == FrameKind::flat);
    CHECK(raw.kind_source() == ValueSource::user);
}

TEST_CASE("preprocessing frames: exposures from names and the natural order", "[preprocessing]") {
    CHECK(exposure_from_file_name("MasterDark_1x1_180s_-10C_G100.xisf") == 180.0);
    CHECK(exposure_from_file_name("2026-11-13_L_-9.90_0.50s_0000.fits") == 0.5);
    CHECK(exposure_from_file_name("dark 300 s.fit") == 300.0);
    CHECK(exposure_from_file_name("/a/b/dark_120sec.fits") == 120.0);
    CHECK(exposure_from_file_name("300S") == 300.0);
    CHECK_FALSE(exposure_from_file_name("MasterBias_-10C_G100_USB2.xisf"));
    CHECK_FALSE(exposure_from_file_name("frames2s.fits"));
    CHECK_FALSE(exposure_from_file_name("dark_300sx.fits"));

    std::vector<std::string> files{"light_10.fits", "light_9.fits",    "light_009b.fits",
                                   "dark_2.fits",   "light_0010.fits", "light_1.fits"};
    std::sort(files.begin(), files.end(),
              [](const std::string& a, const std::string& b) { return natural_less(a, b); });
    std::string joined;
    for (const std::string& file : files) {
        joined += file + " ";
    }
    CHECK(joined ==
          "dark_2.fits light_1.fits light_9.fits light_009b.fits light_0010.fits light_10.fits ");
}

TEST_CASE("preprocessing frames: a night runs from noon to noon local time", "[preprocessing]") {
    // DATE-LOC, local time.
    CHECK(night_of(metadata({{"DATE-LOC", std::string("2026-11-13T19:32:35.4801057"), ""}})) ==
          night1);
    CHECK(night_of(metadata({{"DATE-LOC", std::string("2026-11-14T03:10:00"), ""}})) == night1);
    CHECK(night_of(metadata({{"DATE-LOC", std::string("2026-11-14T11:59:59"), ""}})) == night1);
    CHECK(night_of(metadata({{"DATE-LOC", std::string("2026-11-14T12:00:00"), ""}})) == night2);
    // DATE-OBS in UTC, moved by the longitude: 10:00 UTC at 150 degrees east is 20:00 there.
    CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-13T10:00:00"), ""},
                             {"SITELONG", 150.0, ""}})) == night1);
    CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-13T10:00:00"), ""}})) ==
          CalendarDate{2026, 11, 12});
    // West of Greenwich: 03:00 UTC at 120 degrees west is 19:00 the day before.
    CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-14T03:00:00"), ""},
                             {"OBSGEO-L", -120.0, ""}})) == night1);
    // A longitude as text, and one beyond 180 degrees that is not used.
    CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-14T03:00:00"), ""},
                             {"LONG-OBS", std::string("-120"), ""}})) == night1);
    CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-13T10:00:00"), ""},
                             {"SITELONG", 250.0, ""}})) == CalendarDate{2026, 11, 12});
    // Across the end of a year and a month.
    CHECK(night_of(metadata({{"DATE-LOC", std::string("2027-01-01T02:00:00"), ""}})) ==
          CalendarDate{2026, 12, 31});
    CHECK(night_of(metadata({{"DATE-LOC", std::string("2028-03-01T02:00:00"), ""}})) ==
          CalendarDate{2028, 2, 29});
    // A date alone counts as noon of that day.
    CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-13"), ""}})) == night1);
    CHECK(night_of(metadata({{"DATE-LOC", std::string("2026-11-13"), ""}})) == night1);
    // Noon local time: the longitude moves no date without a time, whichever way it lies.
    for (const double longitude : {-120.0, -0.5, 0.0, 15.0, 180.0}) {
        INFO(longitude);
        CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-13"), ""},
                                 {"SITELONG", longitude, ""}})) == night1);
    }
    CHECK_FALSE(night_of(metadata({{"DATE-OBS", std::string("yesterday"), ""}})).has_value());
    CHECK_FALSE(night_of(metadata({{"DATE-OBS", std::string("2026-02-30"), ""}})).has_value());
    CHECK_FALSE(night_of(metadata({{"DATE-OBS", std::string("2026-11-13T25:00:00"), ""}})));
    CHECK_FALSE(night_of(metadata({})).has_value());

    CHECK(night1.text() == "2026-11-13");
    CHECK(CalendarDate::from_days(night1.days()) == night1);
    CHECK(CalendarDate{1970, 1, 1}.days() == 0);
    CHECK(CalendarDate{1969, 12, 31}.days() == -1);
    CHECK(night2.days() - night1.days() == 1);
}

TEST_CASE("preprocessing frames: values from the header, XISF properties and the path",
          "[preprocessing]") {
    ImageFileInfo light = info({{"IMAGETYP", std::string("LIGHT"), ""},
                                {"EXPOSURE", 180.0, ""},
                                {"FILTER", std::string("R "), ""},
                                {"GAIN", std::string("100"), ""},
                                {"OFFSET", std::int64_t{500}, ""},
                                {"SET-TEMP", -10.0, ""},
                                {"XBINNING", std::int64_t{1}, ""},
                                {"YBINNING", std::int64_t{1}, ""},
                                {"READOUTM", std::string("Low Conversion Gain"), ""},
                                {"OBJECT", std::string(" M 31 "), ""},
                                {"PANEL", std::int64_t{2}, ""},
                                {"DATE-LOC", std::string("2026-11-13T19:32:35"), ""}});
    RecognitionOptions options;
    options.keywords = {"panel", "PIERSIDE"};
    const FrameFacts read = recognise(light, "/a/L_180.00s_0001.fits", options);
    CHECK(read.image_type == "LIGHT");
    CHECK(read.kind == Recognised<FrameKind>{FrameKind::light, ValueSource::header});
    CHECK(read.filter == Recognised<std::string>{"R", ValueSource::header});
    CHECK(read.exposure == Recognised<double>{180.0, ValueSource::header});
    CHECK(read.gain == Recognised<double>{100.0, ValueSource::header});
    CHECK(*read.offset == 500.0);
    CHECK(*read.temperature == -10.0);
    CHECK(read.night == night1);
    CHECK(read.readout_mode == "Low Conversion Gain");
    CHECK(*read.object == "M 31");
    REQUIRE(read.keywords.count("PANEL") == 1);
    CHECK(*read.keywords.at("PANEL") == "2");
    CHECK(read.keywords.count("PIERSIDE") == 0);
    CHECK(read.path_conflicts.empty());
    CHECK_FALSE(read.says_master());

    // An integration that gives its total only has no exposure, also not from the name.
    const FrameFacts total =
        recognise(info({{"EXPTIME", 3600.0, ""}, {"TEXPTIME", 3600.0, ""}}), "/a/stack_300s.fits");
    CHECK_FALSE(total.exposure.has_value());
    // DIT before EXPTIME.
    CHECK(*recognise(info({{"EXPTIME", 3600.0, ""}, {"DIT", 300.0, ""}}), "a.fits").exposure ==
          300.0);

    // A master as other programs write it: the values in XISF properties and the name.
    ImageFileInfo xisf = info({{"IMAGETYP", std::string("Master Dark"), ""}});
    xisf.format = FileFormat::xisf;
    xisf.sample_format = SampleFormat::float32;
    xisf.properties = {{"Instrument:Filter:Name", "String", "Ha", ""},
                       {"Instrument:Camera:Gain", "Float32", "120", ""},
                       {"Instrument:Camera:XBinning", "UInt8", "2", ""},
                       {"Instrument:Camera:YBinning", "UInt8", "2", ""},
                       {"Instrument:Sensor:TargetTemperature", "Float32", "-15", ""},
                       {"Observation:Object:Name", "String", "NGC 7000", ""}};
    // The reader gives the property of the exposure of one frame as EXPTIME and says so.
    xisf.properties.push_back({"Instrument:FrameExposureTime", "Float64", "300", ""});
    xisf.metadata.keywords.push_back(
        {"EXPTIME", 300.0, "from the property Instrument:FrameExposureTime"});
    const FrameFacts given = recognise(xisf, "/m/MasterDark_300s.xisf");
    CHECK(given.says_master());
    CHECK(given.exposure == Recognised<double>{300.0, ValueSource::xisf_property});
    CHECK(given.dark_time == std::optional<double>(300.0));
    CHECK(given.filter == Recognised<std::string>{"Ha", ValueSource::xisf_property});
    CHECK(given.gain == Recognised<double>{120.0, ValueSource::xisf_property});
    CHECK(*given.x_binning == 2.0);
    CHECK(*given.y_binning == 2.0);
    CHECK(given.temperature == Recognised<double>{-15.0, ValueSource::xisf_property});
    CHECK(*given.object == "NGC 7000");
    // Without them no value of a property counts, also not the exposure the reader gives as
    // EXPTIME; an exposure in the file's own name counts whatever the switches.
    RecognitionOptions plain;
    plain.xisf_properties = false;
    plain.path_values = false;
    plain.keywords = {"EXPTIME"};
    const FrameFacts header_only = recognise(xisf, "/m/MasterDark.xisf", plain);
    CHECK_FALSE(header_only.exposure.has_value());
    // Neither the time a dark is scaled by nor a keyword asked for takes it.
    CHECK_FALSE(header_only.dark_time.has_value());
    CHECK(header_only.keywords.count("EXPTIME") == 0);
    CHECK_FALSE(header_only.filter.has_value());
    CHECK_FALSE(header_only.gain.has_value());
    CHECK(recognise(xisf, "/m/MasterDark_300s.xisf", plain).exposure ==
          Recognised<double>{300.0, ValueSource::file_name});
    CHECK(recognise(xisf, "/m/MasterDark_120s.xisf").exposure ==
          Recognised<double>{300.0, ValueSource::xisf_property});

    // A master that gives only its total as Instrument:ExposureTime, which the reader gives as
    // TEXPTIME: no exposure of one frame, also not from the name, as with a TEXPTIME of the
    // file; without the properties the total does not count either, and the name gives it.
    ImageFileInfo total_master = info({{"IMAGETYP", std::string("Master Dark"), ""}});
    total_master.format = FileFormat::xisf;
    total_master.properties = {{"Instrument:ExposureTime", "Float32", "6000", ""}};
    total_master.metadata.keywords.push_back(
        {"TEXPTIME", 6000.0, "from the property Instrument:ExposureTime"});
    CHECK_FALSE(recognise(total_master, "/m/MasterDark_300s.xisf").exposure.has_value());
    CHECK_FALSE(recognise(total_master, "/m/MasterDark.xisf").dark_time.has_value());
    const FrameFacts total_plain = recognise(total_master, "/m/MasterDark_300s.xisf", plain);
    CHECK(total_plain.exposure == Recognised<double>{300.0, ValueSource::file_name});
    // A TEXPTIME of the file's own, with the same comment by chance beside an EXPTIME, stays.
    ImageFileInfo own_total =
        info({{"EXPTIME", 6000.0, ""}, {"TEXPTIME", 6000.0, "from the property Instrument:x"}});
    CHECK_FALSE(recognise(own_total, "/m/stack.fits", plain).exposure.has_value());
    // The properties as the reader takes them where it made no keyword (a description made
    // elsewhere): the exposure of one frame first; the total of a single frame, but not of an
    // integration.
    ImageFileInfo properties_only = info({});
    properties_only.format = FileFormat::xisf;
    properties_only.properties = {{"Instrument:ExposureTime", "Float32", "6000", ""},
                                  {"Instrument:FrameExposureTime", "Float64", "300", ""}};
    CHECK(recognise(properties_only, "/m/a.xisf").exposure ==
          Recognised<double>{300.0, ValueSource::xisf_property});
    properties_only.properties.pop_back();
    CHECK(recognise(properties_only, "/m/a.xisf").exposure ==
          Recognised<double>{6000.0, ValueSource::xisf_property});
    properties_only.metadata = metadata({{"NCOMBINE", std::int64_t{20}, ""}});
    CHECK_FALSE(recognise(properties_only, "/m/a.xisf").exposure.has_value());

    // An integration with a TEXPTIME of the file and the exposure of one frame as a property,
    // which the reader gives as DIT: the property is the exposure, a value of a property; without
    // the properties the file has its total only.
    ImageFileInfo frame_and_total = info({{"IMAGETYP", std::string("Master Dark"), ""},
                                          {"EXPTIME", 6000.0, ""},
                                          {"TEXPTIME", 6000.0, ""}});
    frame_and_total.format = FileFormat::xisf;
    frame_and_total.properties = {{"Instrument:FrameExposureTime", "Float64", "300", ""}};
    frame_and_total.metadata.keywords.push_back(
        {"DIT", 300.0, "from the property Instrument:FrameExposureTime"});
    CHECK(recognise(frame_and_total, "/m/MasterDark.xisf").exposure ==
          Recognised<double>{300.0, ValueSource::xisf_property});
    CHECK(recognise(frame_and_total, "/m/MasterDark.xisf").dark_time ==
          std::optional<double>(300.0));
    CHECK_FALSE(recognise(frame_and_total, "/m/MasterDark.xisf", plain).exposure.has_value());
    // Described elsewhere, without the keyword the reader makes: the property still counts.
    frame_and_total.metadata.keywords.pop_back();
    CHECK(recognise(frame_and_total, "/m/MasterDark.xisf").dark_time == 300.0);
    CHECK(recognise(frame_and_total, "/m/MasterDark.xisf").exposure ==
          Recognised<double>{300.0, ValueSource::xisf_property});

    // A negative exposure property is no exposure, as for the reader.
    ImageFileInfo negative = info({});
    negative.format = FileFormat::xisf;
    negative.properties = {{"Instrument:FrameExposureTime", "Float64", "-300", ""},
                           {"Instrument:ExposureTime", "Float32", "-6000", ""}};
    CHECK_FALSE(recognise(negative, "/m/a.xisf").exposure.has_value());
    negative.properties.push_back({"Instrument:Camera:Gain", "Float32", "-2", ""});
    CHECK_FALSE(recognise(negative, "/m/a.xisf").exposure.has_value());
    negative.properties.front().value = "120";
    CHECK(recognise(negative, "/m/a.xisf").exposure ==
          Recognised<double>{120.0, ValueSource::xisf_property});

    // A keyword without a usable number hides none after it.
    CHECK(recognise(info({{"EXPTIME", std::string(""), ""}, {"EXPTIME", 120.0, ""}}), "a.fits")
              .exposure == Recognised<double>{120.0, ValueSource::header});
    CHECK(recognise(
              info({{"DIT", std::string("n/a"), ""}, {"DIT", 30.0, ""}, {"TEXPTIME", 600.0, ""}}),
              "a.fits")
              .exposure == Recognised<double>{30.0, ValueSource::header});
    CHECK(recognise(info({{"EXPTIME", std::string("inf"), ""}, {"EXPOSURE", 60.0, ""}}), "a.fits")
              .exposure == Recognised<double>{60.0, ValueSource::header});

    // Values of the path fill what the header lacks: the file name first, then the folders.
    const ImageFileInfo bare = info({});
    options.keywords = {"PANEL"};
    const FrameFacts from_path = recognise(
        bare,
        "/data/FILTER_OIII/EXPOSURE-600s/GAIN_200/PANEL_3/BIN_2x2/TEMP_-10C/Light_PANEL_4_0001.fit",
        options);
    CHECK(from_path.filter == Recognised<std::string>{"OIII", ValueSource::folder_name});
    CHECK(from_path.exposure == Recognised<double>{600.0, ValueSource::folder_name});
    CHECK(from_path.gain == Recognised<double>{200.0, ValueSource::folder_name});
    CHECK(*from_path.x_binning == 2.0);
    CHECK(*from_path.y_binning == 2.0);
    CHECK(from_path.temperature == Recognised<double>{-10.0, ValueSource::folder_name});
    CHECK(from_path.keywords.at("PANEL") == Recognised<std::string>{"4", ValueSource::file_name});
    CHECK(from_path.kind == Recognised<FrameKind>{FrameKind::light, ValueSource::file_name});
    // An exposure as "300s" in a folder name, with path values only.
    CHECK(recognise(bare, "/data/300s/f_1.fits").exposure ==
          Recognised<double>{300.0, ValueSource::folder_name});
    CHECK_FALSE(recognise(bare, "/data/300s/f_1.fits", plain).exposure.has_value());
    CHECK(recognise(bare, "/data/f_300s_1.fits", plain).exposure ==
          Recognised<double>{300.0, ValueSource::file_name});
    // A value that does not read as one is no value.
    CHECK_FALSE(recognise(bare, "/data/GAIN_high/f.fits").gain.has_value());

    // Where the header and the path differ, the header wins and the difference is noted; or the
    // path, when it comes first.
    const char* conflicting = "/data/FILTER_Ha/GAIN_200/f_0001.fits";
    const FrameFacts header_first = recognise(light, conflicting, options);
    CHECK(*header_first.filter == "R");
    CHECK(*header_first.gain == 100.0);
    REQUIRE(header_first.path_conflicts.size() == 2);
    CHECK(header_first.path_conflicts[0] == PathConflict{"FILTER", "R", "Ha", false});
    CHECK(header_first.path_conflicts[1] == PathConflict{"GAIN", "100", "200", false});
    options.path_before_header = true;
    const FrameFacts path_first = recognise(light, conflicting, options);
    CHECK(path_first.filter == Recognised<std::string>{"Ha", ValueSource::folder_name});
    CHECK(*path_first.gain == 200.0);
    CHECK(path_first.path_conflicts.size() == 2);
    CHECK(path_first.path_conflicts[0].path_taken);
    // The same value in both is no conflict, the letter case of texts aside.
    CHECK(recognise(light, "/data/filter_r/GAIN_100/f.fits", options).path_conflicts.empty());
}

TEST_CASE("preprocessing frames: groups by what decides the calibration", "[preprocessing]") {
    std::vector<Frame> frames;
    // Bias frames: the filter and exposure do not matter.
    frames.push_back(frame("/b/1.fits", FrameKind::bias, facts("L", 0.001, night1)));
    frames.push_back(frame("/b/2.fits", FrameKind::bias, facts("R", 0.002, night2)));
    // Darks of two exposures, one of them with another IMAGETYP.
    frames.push_back(frame("/d/1.fits", FrameKind::dark, facts(nullptr, 180.0, night1)));
    FrameFacts odd = facts(nullptr, 180.0, night1, -4.0);
    odd.image_type = "Light";
    frames.push_back(frame("/d/2.fits", FrameKind::dark, odd));
    frames.push_back(frame("/d/3.fits", FrameKind::dark, facts(nullptr, 300.0, night1)));
    // A master dark: a group of its own.
    frames.push_back(frame("/m/dark.xisf", FrameKind::dark, master(facts(nullptr, 180.0, {}))));
    // Flats of two filters and two nights.
    for (const auto& [name, filter, night] :
         {std::tuple{"/f/L1.fits", "L", night1}, std::tuple{"/f/L2.fits", "L", night1},
          std::tuple{"/f/L3.fits", "L", night2}, std::tuple{"/f/R1.fits", "R", night1}}) {
        frames.push_back(frame(name, FrameKind::flat, facts(filter, 1.0, night)));
    }
    // Lights, one of another size, and a file that cannot be read.
    frames.push_back(frame("/l/2.fits", FrameKind::light, facts("L", 180.0, night1)));
    frames.push_back(frame("/l/1.fits", FrameKind::light, facts("L", 180.0, night1)));
    FrameFacts wide = facts("L", 180.0, night1);
    wide.width = 48;
    frames.push_back(frame("/l/wide.fits", FrameKind::light, wide));
    Frame broken;
    broken.path = "/l/broken.fits";
    broken.kind_choice = FrameKind::light;
    broken.problem = "not a FITS file";
    frames.push_back(broken);
    // A file not read yet is left out; one of unknown kind comes first.
    Frame waiting;
    waiting.path = "/l/waiting.fits";
    frames.push_back(waiting);
    frames.push_back(frame("/x/focus.fits", std::nullopt, facts(nullptr, 2.0, night1)));

    const std::vector<Group> groups = group_frames(frames);
    CHECK(summary(groups, frames) == "unknown:Kind unknown:1,"
                                     "bias:Bias frames:2,"
                                     "dark:180 s:2,dark:300 s:1,dark:dark.xisf:1,"
                                     "flat:L · 1 s · 2026-11-13:2,flat:L · 1 s · 2026-11-14:1,"
                                     "flat:R · 1 s · 2026-11-13:1,"
                                     "light:L · 180 s · 2026-11-13:2,"
                                     "light:L · 180 s · 2026-11-13:1,"
                                     "light:Files that cannot be read:1");
    const Group& lights = groups[8];
    REQUIRE(lights.frames.size() == 2);
    CHECK(frames[lights.frames[0]].path == "/l/1.fits");
    CHECK(lights.key == "light|L|180|1x1|100|500|Low Conversion Gain|24x16x1|2026-11-13");
    CHECK(groups[1].key == "bias|||1x1|100|500|Low Conversion Gain|24x16x1|");
    CHECK(groups[4].key == "dark|master|/m/dark.xisf");
    CHECK(groups[0].key == "unknown");
    // The second dark of 180 s says it is a light, and is 6 degrees warmer.
    const Group& darks = groups[2];
    CHECK(darks.other_image_type == 1);
    CHECK(darks.other_image_type_text == "Light");
    CHECK(darks.temperature == -7.0);
    CHECK(darks.lowest_temperature == -10.0);
    CHECK(darks.highest_temperature == -4.0);
    CHECK(groups[4].master);
    CHECK_FALSE(groups.back().readable);
}

TEST_CASE("preprocessing frames: keywords kept apart and exposure tolerances", "[preprocessing]") {
    const auto light = [](const char* path, double exposure, const char* panel, const char* side) {
        FrameFacts own = facts("L", exposure, night1);
        if (panel != nullptr) {
            own.keywords["PANEL"] = {std::string(panel), ValueSource::header};
        }
        if (side != nullptr) {
            own.keywords["PIERSIDE"] = {std::string(side), ValueSource::header};
        }
        own.object = {std::string("M 31"), ValueSource::header};
        return frame(path, FrameKind::light, own);
    };
    std::vector<Frame> frames{
        light("/l/1.fits", 180.0, "1", "EAST"), light("/l/2.fits", 180.0, "2", "WEST"),
        light("/l/3.fits", 180.0, "2", "EAST"), light("/l/4.fits", 180.0, nullptr, nullptr),
        light("/l/5.fits", 179.5, "1", "EAST")};

    // Without keywords: one group per exposure.
    CHECK(group_frames(frames).size() == 2);
    // A tolerance of 1 % takes 179.5 s and 180 s as one, as the shorter.
    GroupingOptions options;
    options.group_exposure = {Tolerance::Kind::relative, 0.01};
    std::vector<Group> groups = group_frames(frames, options);
    REQUIRE(groups.size() == 1);
    CHECK(groups[0].frames.size() == 5);
    CHECK(*groups[0].facts.exposure == 179.5);
    options.group_exposure = {Tolerance::Kind::seconds, 0.2};
    CHECK(group_frames(frames, options).size() == 2);
    options.group_exposure = {Tolerance::Kind::any, 0.0};
    CHECK(group_frames(frames, options).size() == 1);
    CHECK(Tolerance{Tolerance::Kind::relative, 0.01}.within(100.0, 101.0));
    CHECK_FALSE(Tolerance{Tolerance::Kind::relative, 0.01}.within(100.0, 101.5));
    CHECK(Tolerance{Tolerance::Kind::seconds, 2.0}.within(10.0, 12.0));

    // PANEL kept apart in groups: two values; the light without one stays apart from both.
    options = {};
    options.keep_apart = {{"panel", KeepApartScope::groups}};
    groups = group_frames(frames, options);
    std::vector<std::string> keys;
    for (const Group& group : groups) {
        keys.push_back(group.key);
    }
    std::sort(keys.begin(), keys.end());
    const std::string base = "light|L|180|1x1|100|500|Low Conversion Gain|24x16x1|2026-11-13";
    CHECK(keys == std::vector<std::string>{"light|L|179.5|1x1|100|500|Low Conversion "
                                           "Gain|24x16x1|2026-11-13|PANEL=1",
                                           base, base + "|PANEL=1", base + "|PANEL=2"});
    for (const Group& group : groups) {
        if (group.key == base + "|PANEL=2") {
            CHECK(group.frames.size() == 2);
            CHECK(group.kept_apart.at("PANEL") == "2");
            CHECK(group_title(group, frames) == "L · 180 s · 2026-11-13 · PANEL 2");
        }
    }
    // A keyword that only one value has: the frame without it joins them.
    std::vector<Frame> one_panel{light("/l/1.fits", 180.0, "1", nullptr),
                                 light("/l/2.fits", 180.0, nullptr, nullptr)};
    groups = group_frames(one_panel, options);
    REQUIRE(groups.size() == 1);
    CHECK(groups[0].key == base + "|PANEL=1");
    CHECK(groups[0].frames.size() == 2);
    // A keyword kept apart in stacks only does not split the groups.
    options.keep_apart = {{"PANEL", KeepApartScope::stacks}, {"PIERSIDE", KeepApartScope::both}};
    CHECK(kept_apart_in(options, KeepApartScope::groups) == std::vector<std::string>{"PIERSIDE"});
    CHECK(kept_apart_in(options, KeepApartScope::stacks) ==
          std::vector<std::string>{"PANEL", "PIERSIDE"});
    groups = group_frames(frames, options);
    CHECK(groups.size() == 4);

    // Stacks: of the target, by filter and exposure within 1 %, then by the keywords kept apart
    // in stacks.
    groups = group_frames(frames);
    const std::vector<Target> targets = find_targets(groups, frames, {});
    REQUIRE(targets.size() == 1);
    CHECK(targets[0].key == "m31");
    CHECK(targets[0].frames.size() == 5);
    std::vector<Stack> stacks = find_stacks(targets[0], frames);
    REQUIRE(stacks.size() == 1);
    CHECK(stacks[0].frames.size() == 5);
    // The stack's exposure is its first light's: the groups come by exposure.
    CHECK(stacks[0].key == "m31|L|179.5");
    CHECK(stacks[0].nights == std::vector<CalendarDate>{night1});
    options.keep_apart = {{"PANEL", KeepApartScope::stacks}};
    options.stack_exposure = {Tolerance::Kind::relative, 0.001};
    stacks = find_stacks(targets[0], frames, options);
    std::vector<std::string> stack_keys;
    for (const Stack& stack : stacks) {
        stack_keys.push_back(stack.key + ":" + std::to_string(stack.frames.size()));
    }
    std::sort(stack_keys.begin(), stack_keys.end());
    CHECK(stack_keys == std::vector<std::string>{"m31|L|179.5|PANEL=1:1", "m31|L|180:1",
                                                 "m31|L|180|PANEL=1:1", "m31|L|180|PANEL=2:2"});
}

TEST_CASE("preprocessing frames: stacks of different colour filters", "[preprocessing]") {
    const auto light = [](const char* path, const char* pattern, std::size_t channels) {
        FrameFacts own = facts("L", 180.0, night1);
        own.object = {std::string("M 31"), ValueSource::header};
        own.channels = channels;
        (std::string(pattern).size() == 4 ? own.cfa_pattern : own.unknown_cfa_pattern) = pattern;
        return frame(path, FrameKind::light, own);
    };
    const auto stacked = [](const std::vector<Frame>& frames) {
        const std::vector<Target> targets = find_targets(group_frames(frames), frames, {});
        REQUIRE(targets.size() == 1);
        std::vector<std::string> keys;
        for (const Stack& stack : find_stacks(targets[0], frames)) {
            keys.push_back(stack.key + ":" + std::to_string(stack.frames.size()));
        }
        std::sort(keys.begin(), keys.end());
        return keys;
    };
    // Bayer lights, once debayered, fit those that were debayered before.
    std::vector<Frame> frames{light("/l/1.fits", "RGGB", 1), light("/l/2.fits", "BGGR", 1),
                              light("/l/3.fits", "", 3)};
    CHECK(stacked(frames) == std::vector<std::string>{"m31|L|180:3"});
    // Those without filters and of a pattern Debayer does not know fit neither.
    frames.push_back(light("/l/4.fits", "", 1));
    frames.push_back(light("/l/5.fits", "RGBG/GBRG", 1));
    CHECK(stacked(frames) == std::vector<std::string>{"m31|L|180|CFA=Bayer:3",
                                                      "m31|L|180|CFA=RGBG/GBRG:1",
                                                      "m31|L|180|CFA=mono:1"});
}

TEST_CASE("preprocessing frames: targets and stacks", "[preprocessing]") {
    const auto light = [](const char* path, const char* filter, double exposure, const char* object,
                          CalendarDate night) {
        FrameFacts own = facts(filter, exposure, night);
        if (object != nullptr) {
            own.object = {std::string(object), ValueSource::header};
        }
        return frame(path, FrameKind::light, own);
    };
    std::vector<Frame> frames{light("/l/1.fits", "L", 180.0, "NGC 281", night1),
                              light("/l/2.fits", "L", 180.0, "ngc281", night2),
                              light("/l/3.fits", "R", 120.0, "NGC 281", night1),
                              light("/l/4.fits", "R", 60.0, "NGC 281", night1),
                              light("/l/5.fits", "r", 120.5, "NGC 281", night1),
                              light("/l/6.fits", "L", 180.0, "M 31", night1),
                              light("/l/7.fits", "L", 180.0, nullptr, night1)};
    const std::vector<Group> groups = group_frames(frames);
    std::vector<Target> targets = find_targets(groups, frames, {});
    REQUIRE(targets.size() == 3);
    CHECK(targets[0].name == "M 31");
    CHECK(targets[1].key == "ngc281");
    CHECK(targets[1].frames.size() == 5);
    CHECK(targets[2].key.empty());

    const std::vector<Stack> stacks = find_stacks(targets[1], frames);
    std::vector<std::string> made;
    for (const Stack& stack : stacks) {
        made.push_back(stack.key + ":" + std::to_string(stack.frames.size()) + ":" +
                       std::to_string(stack.nights.size()));
    }
    CHECK(made ==
          std::vector<std::string>{"ngc281|L|180:2:2", "ngc281|R|60:1:1", "ngc281|R|120:2:1"});
    GroupingOptions any;
    any.stack_exposure = {Tolerance::Kind::any, 0.0};
    CHECK(find_stacks(targets[1], frames, any).size() == 2);

    // The user's name of a group of lights replaces the OBJECT of all its lights: the lights of
    // L, 180 s and night 1 become one target.
    TargetNames names;
    std::size_t named = groups.size();
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const auto& members = groups[g].frames;
        if (std::find(members.begin(), members.end(), std::size_t{6}) != members.end()) {
            named = g;
            names[groups[g].key] = "  M31 ";
        }
    }
    REQUIRE(named < groups.size());
    CHECK(target_name_of(frames[6], groups[named], {}).empty());
    CHECK(target_name_of(frames[6], groups[named], names) == "M31");
    targets = find_targets(groups, frames, names);
    REQUIRE(targets.size() == 2);
    CHECK(targets[0].name == "M31");
    CHECK(targets[0].frames.size() == 3);
    CHECK(targets[1].frames.size() == 4);
    // A name without letters or digits is no name.
    names[groups[named].key] = " · ";
    CHECK(find_targets(groups, frames, names).size() == 3);

    // Target names compared by their letters and digits, the case folded.
    CHECK(target_key("NGC 281") == "ngc281");
    CHECK(target_key("M 31 · Andromeda – Galaxy!") == "m31andromedagalaxy");
    CHECK(target_key("Ö Ärger É") == "öärgeré");
    CHECK(target_key("ΣΑΡ Дом") == "σαρдом");
    CHECK(target_key(" - ").empty());
}
