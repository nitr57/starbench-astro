// SPDX-License-Identifier: GPL-3.0-or-later

// The frames as the windows of frames and Calibration read them, without widgets: reading
// headers, nights, grouping and the assignment of masters that the calibration check uses.

#include "app_test_support.h"
#include "calibration_check.h"
#include "file_io.h"
#include "master_assignment.h"
#include "preprocessing_frames.h"
#include "preprocessing_test_frames.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <map>

using namespace starbench;
using namespace starbench::app::preprocessing;
using starbench::app::test::SyntheticFrame;
using starbench::app::test::write_synthetic_frame;

namespace {

ImageMetadata metadata(std::initializer_list<HeaderKeyword> keywords) {
    ImageMetadata result;
    result.keywords = keywords;
    return result;
}

/// A header of a monochrome frame of 24 x 16 pixels, with what the tests set.
FrameHeader header(const char* filter, std::optional<double> exposure, std::optional<QDate> night,
                   std::optional<double> temperature = -10.0) {
    FrameHeader result;
    result.width = 24;
    result.height = 16;
    result.channels = 1;
    result.sample_format = SampleFormat::uint16;
    result.filter = filter != nullptr ? QString::fromLatin1(filter) : QString();
    result.exposure = exposure;
    result.night = night;
    result.temperature = temperature;
    result.gain = 100.0;
    result.offset = 500.0;
    result.x_binning = 1.0;
    result.y_binning = 1.0;
    result.readout_mode = QStringLiteral("Low Conversion Gain");
    return result;
}

Frame frame(const QString& path, FrameKind kind, FrameHeader frame_header) {
    Frame result;
    result.path = path;
    result.kind = kind;
    result.header = std::move(frame_header);
    return result;
}

FrameHeader master_header(FrameHeader base) {
    base.sample_format = SampleFormat::float32;
    return base;
}

const QDate night1(2026, 11, 13);
const QDate night2(2026, 11, 14);
const QDate night3(2026, 12, 5);

/// The index of the group with the kind whose title is title (a master's file name).
std::size_t group_named(const std::vector<Group>& groups, const std::vector<Frame>& frames,
                        FrameKind kind, const QString& title) {
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (groups[i].kind == kind && group_title(groups[i], frames) == title) {
            return i;
        }
    }
    FAIL("no group " << title.toStdString());
    return 0;
}

const Assignment& role(const std::vector<std::vector<Assignment>>& all, std::size_t group,
                       Role which) {
    for (const Assignment& assignment : all[group]) {
        if (assignment.role == which) {
            return assignment;
        }
    }
    FAIL("no such role");
    return all[group].front();
}

bool mentions(const QStringList& remarks, const char* words) {
    for (const QString& remark : remarks) {
        if (remark.contains(QString::fromUtf8(words))) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("preprocessing: kinds from IMAGETYP and exposures from file names",
          "[app][preprocessing]") {
    CHECK(kind_from_image_type(QStringLiteral("LIGHT")) == FrameKind::light);
    CHECK(kind_from_image_type(QStringLiteral("Light Frame")) == FrameKind::light);
    CHECK(kind_from_image_type(QStringLiteral("Flat Field")) == FrameKind::flat);
    CHECK(kind_from_image_type(QStringLiteral("Dark")) == FrameKind::dark);
    CHECK(kind_from_image_type(QStringLiteral("DARKFLAT")) == FrameKind::dark);
    CHECK(kind_from_image_type(QStringLiteral("Master Dark")) == FrameKind::dark);
    CHECK(kind_from_image_type(QStringLiteral("Bias Frame")) == FrameKind::bias);
    CHECK(kind_from_image_type(QStringLiteral("zero")) == FrameKind::bias);
    CHECK_FALSE(kind_from_image_type(QStringLiteral("Focus")).has_value());
    CHECK_FALSE(kind_from_image_type(QString()).has_value());

    CHECK(exposure_from_file_name(QStringLiteral("MasterDark_1x1_180s_-10C_G100.xisf")) == 180.0);
    CHECK(exposure_from_file_name(QStringLiteral("2026-11-13_L_-9.90_0.50s_0000.fits")) == 0.5);
    CHECK(exposure_from_file_name(QStringLiteral("dark 300 s.fit")) == 300.0);
    CHECK_FALSE(exposure_from_file_name(QStringLiteral("MasterBias_-10C_G100_USB2.xisf")));
    CHECK_FALSE(exposure_from_file_name(QStringLiteral("frames2s.fits")));

    // Files are listed with numbers in the order of the numbers.
    QStringList files{QStringLiteral("light_10.fits"),   QStringLiteral("light_9.fits"),
                      QStringLiteral("light_009b.fits"), QStringLiteral("dark_2.fits"),
                      QStringLiteral("light_0010.fits"), QStringLiteral("light_1.fits")};
    std::sort(files.begin(), files.end(), natural_less);
    CHECK(files.join(QLatin1Char(' ')) ==
          QStringLiteral("dark_2.fits light_1.fits light_9.fits light_009b.fits light_0010.fits "
                         "light_10.fits"));
}

TEST_CASE("preprocessing: a night runs from noon to noon local time", "[app][preprocessing]") {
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
          QDate(2026, 11, 12));
    // West of Greenwich: 03:00 UTC at 120 degrees west is 19:00 the day before.
    CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-14T03:00:00"), ""},
                             {"OBSGEO-L", -120.0, ""}})) == night1);
    // A date alone counts as noon of that day.
    CHECK(night_of(metadata({{"DATE-OBS", std::string("2026-11-13"), ""}})) == night1);
    CHECK_FALSE(night_of(metadata({{"DATE-OBS", std::string("yesterday"), ""}})).has_value());
    CHECK_FALSE(night_of(metadata({})).has_value());
}

TEST_CASE("preprocessing: what the window reads from a header", "[app][preprocessing]") {
    ImageFileInfo info;
    info.width = 3840;
    info.height = 2160;
    info.channels = 1;
    info.sample_format = SampleFormat::uint16;
    info.metadata = metadata({{"IMAGETYP", std::string("LIGHT"), ""},
                              {"EXPOSURE", 180.0, ""},
                              {"FILTER", std::string("R "), ""},
                              {"GAIN", std::string("100"), ""},
                              {"OFFSET", std::int64_t{500}, ""},
                              {"SET-TEMP", -10.0, ""},
                              {"XBINNING", std::int64_t{1}, ""},
                              {"YBINNING", std::int64_t{1}, ""},
                              {"READOUTM", std::string("Low Conversion Gain"), ""},
                              {"DATE-LOC", std::string("2026-11-13T19:32:35"), ""}});
    const FrameHeader light = frame_header(info, QStringLiteral("/a/L_180.00s_0001.fits"));
    CHECK(light.image_type == QStringLiteral("LIGHT"));
    CHECK(light.filter == QStringLiteral("R"));
    CHECK(light.exposure == 180.0);
    CHECK_FALSE(light.exposure_from_name);
    CHECK(light.gain == 100.0);
    CHECK(light.offset == 500.0);
    CHECK(light.temperature == -10.0);
    CHECK(light.night == night1);
    CHECK(light.readout_mode == QStringLiteral("Low Conversion Gain"));
    CHECK_FALSE(light.says_master());

    // A master as other programs write it: floating point, no exposure in the header.
    info.sample_format = SampleFormat::float32;
    info.metadata = metadata({{"IMAGETYP", std::string("Dark"), ""}});
    const FrameHeader dark = frame_header(info, QStringLiteral("/m/MasterDark_180s_G100.xisf"));
    CHECK(dark.exposure == 180.0);
    CHECK(dark.exposure_from_name);
    CHECK(dark.says_master());
    // NCOMBINE or the word "master" make a master of integer samples too.
    info.sample_format = SampleFormat::uint16;
    info.metadata = metadata({{"NCOMBINE", std::int64_t{30}, ""}});
    CHECK(frame_header(info, QStringLiteral("a.fits")).says_master());
    info.metadata = metadata({{"IMAGETYP", std::string("Master Bias"), ""}});
    CHECK(frame_header(info, QStringLiteral("a.fits")).says_master());
    info.metadata = metadata({{"NCOMBINE", std::int64_t{1}, ""}});
    CHECK_FALSE(frame_header(info, QStringLiteral("a.fits")).says_master());

    // The user decides otherwise; lights are never masters.
    Frame raw =
        frame(QStringLiteral("/f.fits"), FrameKind::dark, master_header(header(nullptr, 1.0, {})));
    CHECK(raw.master());
    raw.master_choice = false;
    CHECK_FALSE(raw.master());
    raw.kind = FrameKind::light;
    raw.master_choice = true;
    CHECK_FALSE(raw.master());
}

TEST_CASE("preprocessing: kinds from folder and file names, as the window and Calibration read "
          "them",
          "[app][preprocessing]") {
    ImageFileInfo info;
    info.width = 24;
    info.height = 16;
    info.channels = 1;
    info.sample_format = SampleFormat::float32;
    // A master without IMAGETYP: its folder says what it is, the nearest folder first.
    FrameHeader header = frame_header(info, QStringLiteral("/m/lights/FlatDarks/master_2s.xisf"));
    CHECK(header.recognised_kind == FrameKind::dark);
    CHECK(header.flat_dark);
    CHECK(starbench::app::calibration::dropped_master(header) ==
          starbench::app::calibration::Master::flat_dark);
    header = frame_header(info, QStringLiteral("/m/session/MasterFlat_L.xisf"));
    CHECK(header.recognised_kind == FrameKind::flat);
    CHECK(starbench::app::calibration::dropped_master(header) ==
          starbench::app::calibration::Master::flat);
    header = frame_header(info, QStringLiteral("/m/session/M31_L.xisf"));
    CHECK_FALSE(header.recognised_kind.has_value());
    CHECK_FALSE(starbench::app::calibration::dropped_master(header).has_value());
    // IMAGETYP comes first.
    info.metadata = metadata({{"IMAGETYP", std::string("Light"), ""}});
    header = frame_header(info, QStringLiteral("/m/darks/a.fits"));
    CHECK(header.recognised_kind == FrameKind::light);
    CHECK_FALSE(starbench::app::calibration::dropped_master(header).has_value());

    // The window reads no values of the path and no XISF properties: as before.
    info.metadata = metadata({});
    info.format = FileFormat::xisf;
    info.properties = {{"Instrument:Filter:Name", "String", "Ha", ""},
                       {"Instrument:Camera:Gain", "Float32", "120", ""}};
    header = frame_header(info, QStringLiteral("/d/FILTER_OIII/GAIN_200/darks/x.xisf"));
    CHECK(header.filter.isEmpty());
    CHECK_FALSE(header.gain.has_value());
    CHECK_FALSE(header.exposure.has_value());
}

TEST_CASE("preprocessing: frames are grouped by what decides their calibration",
          "[app][preprocessing]") {
    std::vector<Frame> frames;
    // Bias frames: the filter and exposure do not matter.
    frames.push_back(
        frame(QStringLiteral("/b/1.fits"), FrameKind::bias, header("L", 0.001, night1)));
    frames.push_back(
        frame(QStringLiteral("/b/2.fits"), FrameKind::bias, header("R", 0.002, night2)));
    // Darks of two exposures, one of them listed with another IMAGETYP.
    frames.push_back(
        frame(QStringLiteral("/d/1.fits"), FrameKind::dark, header(nullptr, 180.0, night1)));
    FrameHeader odd = header(nullptr, 180.0, night1, -4.0);
    odd.image_type = QStringLiteral("Light");
    frames.push_back(frame(QStringLiteral("/d/2.fits"), FrameKind::dark, odd));
    frames.push_back(
        frame(QStringLiteral("/d/3.fits"), FrameKind::dark, header(nullptr, 300.0, night1)));
    // A master dark: a group of its own.
    frames.push_back(frame(QStringLiteral("/m/dark.xisf"), FrameKind::dark,
                           master_header(header(nullptr, 180.0, {}))));
    // Flats of two filters and two nights.
    for (const auto& [name, filter, night] :
         {std::tuple{"/f/L1.fits", "L", night1}, std::tuple{"/f/L2.fits", "L", night1},
          std::tuple{"/f/L3.fits", "L", night2}, std::tuple{"/f/R1.fits", "R", night1}}) {
        frames.push_back(
            frame(QString::fromLatin1(name), FrameKind::flat, header(filter, 1.0, night)));
    }
    // Lights, one of another size, and a file that cannot be read.
    frames.push_back(
        frame(QStringLiteral("/l/2.fits"), FrameKind::light, header("L", 180.0, night1)));
    frames.push_back(
        frame(QStringLiteral("/l/1.fits"), FrameKind::light, header("L", 180.0, night1)));
    FrameHeader wide = header("L", 180.0, night1);
    wide.width = 48;
    frames.push_back(frame(QStringLiteral("/l/wide.fits"), FrameKind::light, wide));
    Frame broken;
    broken.path = QStringLiteral("/l/broken.fits");
    broken.kind = FrameKind::light;
    broken.problem = QStringLiteral("not a FITS file");
    frames.push_back(broken);
    // A file not read yet is left out.
    Frame waiting;
    waiting.path = QStringLiteral("/l/waiting.fits");
    frames.push_back(waiting);

    const std::vector<Group> groups = group_frames(frames);
    QStringList titles;
    for (const Group& group : groups) {
        titles << kind_identifier(group.kind) + QLatin1Char(':') + group_title(group, frames) +
                      QLatin1Char(':') + QString::number(group.frames.size());
    }
    CHECK(titles.join(QLatin1Char(',')).toStdString() ==
          "bias:Bias frames:2,"
          "dark:180 s:2,dark:300 s:1,dark:dark.xisf:1,"
          "flat:L · 1 s · 2026-11-13:2,flat:L · 1 s · 2026-11-14:1,flat:R · 1 s · 2026-11-13:1,"
          "light:L · 180 s · 2026-11-13 · 24 × 16:2,light:L · 180 s · 2026-11-13 · 48 × 16:1,"
          "light:Files that cannot be read:1");
    // Frames of a group by path.
    const Group& lights = groups[7];
    REQUIRE(lights.frames.size() == 2);
    CHECK(frames[lights.frames[0]].path == QStringLiteral("/l/1.fits"));
    CHECK(lights.key ==
          QStringLiteral("light|L|180|1x1|100|500|Low Conversion Gain|24x16x1|2026-11-13"));
    // The second dark of 180 s says it is a light, and is 6 degrees warmer.
    const Group& darks = groups[1];
    CHECK(mentions(darks.remarks, "1 frame(s) say IMAGETYP 'Light'"));
    CHECK(mentions(darks.remarks, "temperatures from -10.0 °C to -4.0 °C"));
    CHECK(darks.temperature == -7.0);
    CHECK(groups[3].master);
    CHECK_FALSE(groups.back().readable);
}

TEST_CASE("preprocessing: light groups of one title show their colour patterns",
          "[app][preprocessing][camera_raw]") {
    const FrameHeader mono = header("L", 180.0, night1);
    FrameHeader bayer = mono;
    bayer.cfa_pattern = QStringLiteral("RGGB");
    FrameHeader other = mono;
    other.unknown_cfa_pattern = QStringLiteral("RGGB (1x4)");
    const std::vector<Frame> frames{frame(QStringLiteral("mono.dng"), FrameKind::light, mono),
                                    frame(QStringLiteral("bayer.dng"), FrameKind::light, bayer),
                                    frame(QStringLiteral("other.dng"), FrameKind::light, other)};
    const auto groups = group_frames(frames);
    REQUIRE(groups.size() == 3);
    const QString title = QStringLiteral("L · 180 s · 2026-11-13 · ");
    const std::vector<QString> patterns{QStringLiteral("no colour filters"), bayer.cfa_pattern,
                                        other.unknown_cfa_pattern};
    for (const Group& group : groups) {
        REQUIRE(group.frames.size() == 1);
        CHECK(group_title(group, frames) == title + patterns.at(group.frames.front()));
    }
}

TEST_CASE("preprocessing: masters are assigned by few visible rules", "[app][preprocessing]") {
    std::vector<Frame> frames;
    frames.push_back(
        frame(QStringLiteral("/b/1.fits"), FrameKind::bias, header(nullptr, 0.001, {})));
    // Darks of 180 s: raw frames, and a master of another readout mode.
    frames.push_back(
        frame(QStringLiteral("/d/1.fits"), FrameKind::dark, header(nullptr, 180.0, {})));
    FrameHeader other_mode = master_header(header(nullptr, 180.0, {}));
    other_mode.readout_mode = QStringLiteral("High Conversion Gain");
    frames.push_back(frame(QStringLiteral("/m/hcg.fits"), FrameKind::dark, other_mode));
    // A master dark of 120 s without a readout mode, and one of the flats' exposure.
    FrameHeader short_dark = master_header(header(nullptr, 120.0, {}));
    short_dark.readout_mode.clear();
    frames.push_back(frame(QStringLiteral("/m/dark120.fits"), FrameKind::dark, short_dark));
    frames.push_back(frame(QStringLiteral("/m/darkflat.fits"), FrameKind::dark,
                           master_header(header(nullptr, 2.0, {}))));
    // Flats: L in nights 1 and 3, R of 2 s (a dark of that exposure exists) in night 1, R of 3 s
    // in night 3.
    frames.push_back(
        frame(QStringLiteral("/f/L1.fits"), FrameKind::flat, header("L", 1.0, night1)));
    frames.push_back(
        frame(QStringLiteral("/f/L3.fits"), FrameKind::flat, header("L", 1.0, night3)));
    frames.push_back(
        frame(QStringLiteral("/f/R1.fits"), FrameKind::flat, header("R", 2.0, night1)));
    frames.push_back(
        frame(QStringLiteral("/f/R3.fits"), FrameKind::flat, header("R", 3.0, night3)));
    // Lights: L of nights 1 and 2, G (no flat), R at another temperature, L of 120 s, and L of
    // another size.
    frames.push_back(
        frame(QStringLiteral("/l/L1.fits"), FrameKind::light, header("L", 180.0, night1)));
    frames.push_back(
        frame(QStringLiteral("/l/L2.fits"), FrameKind::light, header("L", 180.0, night2)));
    frames.push_back(
        frame(QStringLiteral("/l/G1.fits"), FrameKind::light, header("G", 180.0, night1)));
    frames.push_back(
        frame(QStringLiteral("/l/R1.fits"), FrameKind::light, header("R", 180.0, night1, -3.0)));
    frames.push_back(
        frame(QStringLiteral("/l/S1.fits"), FrameKind::light, header("L", 60.0, night1)));
    FrameHeader wide = header("L", 180.0, night1);
    wide.width = 48;
    frames.push_back(frame(QStringLiteral("/l/W1.fits"), FrameKind::light, wide));

    const std::vector<Group> groups = group_frames(frames);
    const auto id = [&](FrameKind kind, const char* title) {
        return master_id(groups[group_named(groups, frames, kind, QString::fromUtf8(title))],
                         frames);
    };
    const QString raw_dark = id(FrameKind::dark, "180 s");
    const QString bias = id(FrameKind::bias, "Bias frames");
    const QString flat_l1 = id(FrameKind::flat, "L · 1 s · 2026-11-13");
    const QString flat_l3 = id(FrameKind::flat, "L · 1 s · 2026-12-05");
    const QString flat_r1 = id(FrameKind::flat, "R · 2 s · 2026-11-13");
    CHECK(raw_dark.startsWith(QStringLiteral("group:dark|")));
    CHECK(id(FrameKind::dark, "darkflat.fits") == QStringLiteral("file:/m/darkflat.fits"));
    const auto lights = [&](const char* title) {
        return group_named(groups, frames, FrameKind::light, QString::fromUtf8(title));
    };

    Rules rules;
    auto all = assign_masters(groups, frames, rules);

    // Flats: a dark of their exposure where there is one, else the bias.
    const std::size_t flats_r1 =
        group_named(groups, frames, FrameKind::flat, QStringLiteral("R · 2 s · 2026-11-13"));
    CHECK(role(all, flats_r1, Role::subtract).master == QStringLiteral("file:/m/darkflat.fits"));
    CHECK(role(all,
               group_named(groups, frames, FrameKind::flat, QStringLiteral("L · 1 s · 2026-11-13")),
               Role::subtract)
              .master == bias);

    // Lights of night 1: the dark of their exposure and readout mode, the flat of their night,
    // no bias.
    // Groups that would have the same title are told apart by what differs.
    const std::size_t l1 = lights("L · 180 s · 2026-11-13 · 24 × 16");
    CHECK(role(all, l1, Role::dark).master == raw_dark);
    CHECK(role(all, l1, Role::dark).fit == Fit::fits);
    CHECK(role(all, l1, Role::flat).master == flat_l1);
    CHECK(role(all, l1, Role::flat).fit == Fit::fits);
    CHECK(role(all, l1, Role::bias).fit == Fit::unused);
    CHECK(role(all, l1, Role::bias).master.isEmpty());

    // Night 2 has no flat: nights 1 and 3 are one and 21 nights away; the nearer is taken, with
    // a doubt.
    const std::size_t l2 = lights("L · 180 s · 2026-11-14");
    CHECK(role(all, l2, Role::flat).master == flat_l1);
    CHECK(role(all, l2, Role::flat).fit == Fit::doubtful);
    CHECK(mentions(role(all, l2, Role::flat).remarks, "from another night (2026-11-13)"));
    (void)flat_l3;

    // No flat of filter G.
    const std::size_t g1 = lights("G · 180 s · 2026-11-13");
    CHECK(role(all, g1, Role::flat).fit == Fit::missing);
    CHECK(role(all, g1, Role::flat).master.isEmpty());
    CHECK(mentions(role(all, g1, Role::flat).remarks, "no flat of filter G fits"));

    // Another temperature is a doubt; the flat of 2 s in night 1 fits.
    const std::size_t r1 = lights("R · 180 s · 2026-11-13");
    CHECK(role(all, r1, Role::dark).fit == Fit::doubtful);
    CHECK(mentions(role(all, r1, Role::dark).remarks,
                   "another temperature (-10.0 °C against -3.0 °C)"));
    CHECK(role(all, r1, Role::flat).master == flat_r1);

    // No dark of 60 s: missing, and the darks of other exposures are named.
    const std::size_t s1 = lights("L · 60 s · 2026-11-13");
    CHECK(role(all, s1, Role::dark).fit == Fit::missing);
    CHECK(mentions(role(all, s1, Role::dark).remarks, "no dark of 60 s fits"));
    CHECK(mentions(role(all, s1, Role::dark).remarks, "there are darks of"));
    // Without a dark, the bias is used.
    CHECK(role(all, s1, Role::bias).master == bias);
    CHECK(role(all, s1, Role::bias).fit == Fit::fits);

    // Another size fits nothing.
    std::size_t w1 = groups.size();
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (groups[i].kind == FrameKind::light && groups[i].header.width == 48) {
            w1 = i;
        }
    }
    REQUIRE(w1 < groups.size());
    CHECK(role(all, w1, Role::dark).fit == Fit::missing);
    CHECK(role(all, w1, Role::flat).fit == Fit::missing);
    CHECK(role(all, w1, Role::bias).fit == Fit::missing);

    // Scaling: a dark of another exposure fits, and the bias is needed.
    rules.scale_dark = true;
    all = assign_masters(groups, frames, rules);
    CHECK(role(all, s1, Role::dark).fit != Fit::missing);
    CHECK(mentions(role(all, s1, Role::dark).remarks, "scaled from"));
    CHECK(role(all, s1, Role::bias).master == bias);
    CHECK(role(all, l1, Role::bias).master == bias);
    rules = {};

    // The user's choices: none, a master that does not fit, and one that is gone.
    Choices choices;
    choices[{groups[l1].key, Role::flat}] = QString();
    choices[{groups[l2].key, Role::dark}] = QStringLiteral("file:/m/hcg.fits");
    choices[{groups[g1].key, Role::flat}] = QStringLiteral("file:/gone.fits");
    all = assign_masters(groups, frames, rules, choices);
    CHECK(role(all, l1, Role::flat).chosen);
    CHECK(role(all, l1, Role::flat).master.isEmpty());
    CHECK(role(all, l1, Role::flat).fit == Fit::unused);
    CHECK(role(all, l2, Role::dark).master == QStringLiteral("file:/m/hcg.fits"));
    CHECK(role(all, l2, Role::dark).fit == Fit::doubtful);
    CHECK(
        mentions(role(all, l2, Role::dark).remarks, "another readout mode (High Conversion Gain)"));
    CHECK(mentions(role(all, g1, Role::flat).remarks, "no longer in the list"));

    // What is offered for a cell: the fitting masters first.
    const std::vector<Offer> offers = offered_masters(groups, frames, l1, Role::dark, rules);
    REQUIRE(offers.size() == 4);
    CHECK(offers.front().master == raw_dark);
    CHECK(offers.front().conflicts.isEmpty());
    CHECK_FALSE(offers.back().conflicts.isEmpty());
}
