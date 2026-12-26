// SPDX-License-Identifier: GPL-3.0-or-later

// The line of Line Profile without its window (profile_line.h): its ends to a tenth of a pixel and
// near the image, what a press takes, what a drag makes of the line, and the profile as a table
// and as a CSV file whose numbers read back as the same doubles. The plot (line_profile_plot.h):
// curves broken at missing values, axes that such values and constant ones leave usable, the
// sample under a point and the marker the keys move.

#include "app_test_support.h"
#include "line_profile_plot.h"
#include "profile_line.h"
#include "style.h"

#include <starbench/image.h>
#include <starbench/line_profile.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QImage>
#include <QKeyEvent>
#include <QSignalSpy>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using starbench::Image;
using starbench::LineProfile;
using starbench::LineProfileOptions;
using starbench::app::dragged_profile_line;
using starbench::app::LineProfilePlot;
using starbench::app::profile_csv;
using starbench::app::profile_grip_at;
using starbench::app::profile_line_point;
using starbench::app::profile_table;
using starbench::app::ProfileDrag;
using starbench::app::ProfileGrip;
using starbench::app::ProfileLine;
using starbench::app::ProfileSource;

namespace {

constexpr double missing = std::numeric_limits<double>::quiet_NaN();
constexpr float nan_sample = std::numeric_limits<float>::quiet_NaN();

LineProfile profile_of(const Image& image, const ProfileLine& line, double width = 1.0) {
    LineProfileOptions options;
    options.width = width;
    options.most_samples = starbench::profile_samples_maximum;
    return starbench::line_profile(image, line.path(), options);
}

/// An image whose samples tell their place and channel.
Image marked_image(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = 0.1F * static_cast<float>(c + 1) +
                                    0.001F * static_cast<float>(x) +
                                    0.0003F * static_cast<float>(y);
            }
        }
    }
    return image;
}

/// A profile of one channel with these values, one sample a pixel; NaN is a missing value.
std::shared_ptr<const LineProfile> made_up(const std::vector<double>& values) {
    auto profile = std::make_shared<LineProfile>();
    profile->length = static_cast<double>(values.size() - 1);
    profile->spacing = 1.0;
    profile->across = 1;
    for (std::size_t k = 0; k < values.size(); ++k) {
        starbench::ProfileSample sample;
        sample.distance = static_cast<double>(k);
        sample.point = {static_cast<double>(k) + 0.5, 0.5};
        sample.values = {values[k]};
        sample.count = std::isnan(values[k]) ? 0 : 1;
        profile->samples.push_back(std::move(sample));
    }
    return profile;
}

void press_key(QWidget& widget, int key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
}

} // namespace

TEST_CASE("profile line: ends to a tenth of a pixel, near the image", "[app][profile_line]") {
    const QSize size(100, 60);
    CHECK(profile_line_point({10.04, 20.06}, size) == QPointF(10.0, 20.1));
    CHECK(profile_line_point({-100.4, 500.0}, size) == QPointF(-100.0, 120.0));
    CHECK(profile_line_point({250.0, -61.0}, size) == QPointF(200.0, -60.0));
    // Never the negative zero, which would be written as such.
    CHECK_FALSE(std::signbit(profile_line_point({-0.01, 0.0}, size).x()));
}

TEST_CASE("profile line: what a press takes", "[app][profile_line]") {
    const ProfileLine line{{10.0, 10.0}, {60.0, 10.0}};
    // The image at twice its size.
    const auto twice = [](QPointF point) { return point * 2.0; };
    const auto grip = [&](QPointF widget) { return profile_grip_at(line, widget, twice, 7.0); };
    CHECK(grip({20.0, 20.0}) == ProfileGrip::start);
    CHECK(grip({120.0, 26.9}) == ProfileGrip::end);
    CHECK(grip({70.0, 26.9}) == ProfileGrip::whole);
    CHECK(grip({70.0, 27.1}) == ProfileGrip::none);
    CHECK(grip({127.1, 20.0}) == ProfileGrip::none);
    // Both ends in reach: the nearer one.
    const ProfileLine small{{10.0, 10.0}, {12.0, 10.0}};
    CHECK(profile_grip_at(small, {21.0, 20.0}, twice, 7.0) == ProfileGrip::start);
    CHECK(profile_grip_at(small, {23.0, 20.0}, twice, 7.0) == ProfileGrip::end);
}

TEST_CASE("profile line: what a drag makes of it", "[app][profile_line]") {
    const QSize size(100, 60);
    const ProfileLine line{{10.3, 20.0}, {60.0, 40.7}};
    const auto dragged = [&](ProfileGrip grip, QPointF from, QPointF to) {
        return dragged_profile_line(ProfileDrag{grip, line, from}, to, size);
    };
    // An end keeps its place under the pointer, however far beside it the press was.
    CHECK(dragged(ProfileGrip::start, {11.0, 21.0}, {16.0, 24.0}) ==
          ProfileLine{{15.3, 23.0}, {60.0, 40.7}});
    CHECK(dragged(ProfileGrip::end, {60.0, 40.0}, {50.04, 41.0}) ==
          ProfileLine{{10.3, 20.0}, {50.0, 41.7}});
    // The whole line keeps its length and direction, also where it reaches the limit.
    const ProfileLine moved = dragged(ProfileGrip::whole, {30.0, 30.0}, {35.27, 28.0});
    CHECK(moved == ProfileLine{{15.6, 18.0}, {65.3, 38.7}});
    const ProfileLine far = dragged(ProfileGrip::whole, {30.0, 30.0}, {900.0, 900.0});
    CHECK(far.end == QPointF(200.0, 120.0));
    CHECK(far.length() == Catch::Approx(line.length()));
    CHECK(dragged(ProfileGrip::none, {0.0, 0.0}, {9.0, 9.0}) == line);
    // The ends never come together.
    const ProfileLine shortest = dragged(ProfileGrip::end, line.end, line.start);
    CHECK(shortest.length() == Catch::Approx(0.1));
    const ProfileLine corner{{200.0, 120.0}, {100.0, 50.0}};
    CHECK(
        dragged_profile_line({ProfileGrip::end, corner, corner.end}, corner.start, size).length() ==
        Catch::Approx(0.1));
}

TEST_CASE("profile line: the CSV file", "[app][profile_line]") {
    Image image = marked_image(40, 30, 3);
    image.at(12, 10, 1) = nan_sample;
    const ProfileLine line{{5.5, 10.5}, {20.0, 10.5}};
    const LineProfile profile = profile_of(image, line, 1.0);
    ProfileSource source;
    source.image = QStringLiteral("M 31\nsecond\r line");
    source.file = QStringLiteral("m31.xisf");
    source.line = line;
    source.width = 1.0;
    const QString plain = QString::fromUtf8(profile_csv(profile, 3, source));
    CHECK(plain.startsWith(QStringLiteral("# Starbench line profile\n"
                                          "# Image: M 31 second  line\n"
                                          "# File: m31.xisf\n"
                                          "# Line: 5.5, 10.5 to 20, 10.5\n"
                                          "# Width: 1 px\n"
                                          "# Spacing: 1 px\n"
                                          "# Length: 14.5 px\n"
                                          "distance_px,x,y,count,red,green,blue\n"
                                          "0,5.5,10.5,1,")));
    CHECK_FALSE(plain.contains(QLatin1Char('\r')));

    // With an astrometric solution a line and a column more; without a file a line less.
    source.pixel_scale = 1.25;
    source.file.clear();
    const QByteArray solved = profile_csv(profile, 3, source);
    CHECK(solved.contains("# Length: 14.5 px\n# Pixel scale: 1.25 arcsec/px\n"
                          "distance_px,distance_arcsec,x,y,count,red,green,blue\n"
                          "0,0,5.5,10.5,1,"));
    CHECK_FALSE(solved.contains("# File"));

    // Every number reads back as the same double.
    QByteArrayList rows = solved.trimmed().split('\n');
    while (rows.front().startsWith('#')) {
        rows.pop_front();
    }
    rows.pop_front();
    REQUIRE(rows.size() == static_cast<qsizetype>(profile.samples.size()));
    bool gap = false;
    for (std::size_t k = 0; k < profile.samples.size(); ++k) {
        const starbench::ProfileSample& sample = profile.samples[k];
        const QByteArrayList fields = rows[static_cast<qsizetype>(k)].split(',');
        REQUIRE(fields.size() == 8);
        CHECK(fields[0].toDouble() == sample.distance);
        CHECK(fields[1].toDouble() == sample.distance * 1.25);
        CHECK(fields[2].toDouble() == sample.point.x);
        CHECK(fields[3].toDouble() == sample.point.y);
        CHECK(fields[4].toULongLong() == sample.count);
        for (qsizetype c = 0; c < 3; ++c) {
            const double value = sample.values[static_cast<std::size_t>(c)];
            if (std::isnan(value)) {
                gap = true;
                CHECK(fields[5 + c] == "nan");
                CHECK(fields[4] == "0");
            } else {
                CHECK(fields[5 + c].toDouble() == value);
            }
        }
    }
    CHECK(gap);

    // The other names of channels, and tabs for the clipboard.
    const LineProfile grey = profile_of(marked_image(40, 30, 1), line);
    CHECK(
        profile_table(grey, 1, std::nullopt, '\t').startsWith("distance_px\tx\ty\tcount\tgrey\n"));
    const LineProfile two = profile_of(marked_image(40, 30, 2), line);
    CHECK(profile_table(two, 2, std::nullopt, ',')
              .startsWith("distance_px,x,y,count,channel_1,channel_2\n"));
}

TEST_CASE("line profile plot: gaps and axes", "[app][line_profile_plot]") {
    using Runs = std::vector<std::pair<std::size_t, std::size_t>>;
    LineProfilePlot plot;
    plot.resize(500, 300);
    plot.set_note(QStringLiteral("nothing yet"));
    CHECK_FALSE(plot.area().isValid());

    // A missing value breaks the curve, and one value between two gaps is a part of its own.
    plot.set_profile(made_up({missing, 0.2, 0.3, missing, 0.5, missing, 0.4, 0.4}), 1);
    CHECK(plot.runs(0) == Runs{{1, 2}, {4, 4}, {6, 7}});
    // The axis spans the values there are, not the 0 of a gap.
    CHECK(plot.value_range().first > 0.15);
    CHECK(plot.value_range().first < 0.2);
    CHECK(plot.value_range().second > 0.5);
    CHECK(plot.value_range().second < 0.55);
    // The curve leaves the gap white: no pixel of its colour between samples 2 and 4.
    const auto ink_between = [&](double from, double to) {
        const QImage picture = plot.grab().toImage();
        const double ratio = picture.devicePixelRatio();
        int found = 0;
        for (int x = static_cast<int>(plot.x_of(from) * ratio);
             x < static_cast<int>(plot.x_of(to) * ratio); ++x) {
            for (int y = static_cast<int>(plot.area().top() * ratio) + 1;
                 y < static_cast<int>(plot.area().bottom() * ratio) - 1; ++y) {
                const QColor seen = picture.pixelColor(x, y);
                const QColor ink = starbench::app::text_colour();
                found += std::abs(seen.lightness() - ink.lightness()) < 40 ? 1 : 0;
            }
        }
        return found;
    };
    CHECK(ink_between(1.2, 1.8) > 0);
    CHECK(ink_between(2.2, 3.8) == 0);
    CHECK(ink_between(3.8, 4.2) > 0);

    // An infinite value is as good as none, and does not disturb the axis.
    auto endless = std::make_shared<LineProfile>(*made_up({0.1, 0.2, 0.3}));
    endless->samples[1].values[0] = std::numeric_limits<double>::infinity();
    plot.set_profile(endless, 1);
    CHECK(plot.runs(0) == Runs{{0, 0}, {2, 2}});
    CHECK(plot.value_range().second < 0.35);

    // Without a point averaged there is no value, whatever number stands there.
    auto uncounted = std::make_shared<LineProfile>(*made_up({0.1, 0.2, 0.3}));
    uncounted->samples[1].count = 0;
    plot.set_profile(uncounted, 1);
    CHECK(plot.runs(0) == Runs{{0, 0}, {2, 2}});

    // Equal values lie in the middle of an axis with an extent.
    plot.set_profile(made_up({0.5, 0.5, 0.5}), 1);
    CHECK(plot.value_range().first == Catch::Approx(0.45));
    CHECK(plot.value_range().second == Catch::Approx(0.55));
    CHECK(plot.y_of(0.5) == Catch::Approx(plot.area().center().y()));
    plot.set_profile(made_up({0.0, 0.0}), 1);
    CHECK(plot.value_range().second > plot.value_range().first);
    plot.set_profile(made_up({missing, missing}), 1);
    CHECK(plot.value_range().second > plot.value_range().first);
    CHECK(plot.runs(0).empty());
    plot.grab();

    CHECK(plot.distance_title().contains(QStringLiteral("(px)")));
    plot.set_scale(2.0);
    CHECK(plot.distance_title().contains(QStringLiteral("(arcsec)")));
    // The unit changes the numbers of the axis, not the place of a sample.
    CHECK(plot.x_of(1.0) == Catch::Approx(plot.area().right()));
}

TEST_CASE("line profile plot: letters tell the channels apart without colours",
          "[app][line_profile_plot]") {
    LineProfilePlot plot;
    plot.resize(500, 300);
    // Three curves on top of each other, whose letters stand below each other all the same.
    auto colour = std::make_shared<LineProfile>(*made_up({0.1, 0.2, 0.3}));
    for (starbench::ProfileSample& sample : colour->samples) {
        sample.values.assign(3, sample.values[0]);
    }
    plot.set_profile(colour, 3);
    const auto rows_with = [&](const QColor& ink) {
        const QImage picture = plot.grab().toImage();
        int first = picture.height();
        int last = -1;
        const int from = static_cast<int>(plot.area().right() * picture.devicePixelRatio()) + 3;
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = from; x < picture.width() - 2; ++x) {
                const QColor seen = picture.pixelColor(x, y);
                if (std::abs(seen.red() - ink.red()) + std::abs(seen.green() - ink.green()) +
                        std::abs(seen.blue() - ink.blue()) <
                    60) {
                    first = std::min(first, y);
                    last = std::max(last, y);
                }
            }
        }
        return std::pair{first, last};
    };
    const auto red = rows_with(starbench::app::channel_colour(0));
    const auto green = rows_with(starbench::app::channel_colour(1));
    const auto blue = rows_with(starbench::app::channel_colour(2));
    CHECK(red.first < red.second);
    CHECK(red.second < green.first);
    CHECK(green.second < blue.first);
    CHECK(blue.first < blue.second);
}

TEST_CASE("line profile plot: the marker by pointer and keys", "[app][line_profile_plot]") {
    LineProfilePlot plot;
    plot.resize(500, 300);
    plot.set_profile(made_up({0.1, 0.2, missing, 0.4, 0.5}), 1);
    plot.show();
    REQUIRE(QTest::qWaitForWindowExposed(&plot));
    plot.clearFocus();
    QApplication::processEvents();
    QSignalSpy changed(&plot, &LineProfilePlot::marker_changed);
    CHECK_FALSE(plot.marker());

    const auto over = [&](double distance) {
        return QPointF(plot.x_of(distance), plot.area().center().y());
    };
    CHECK(plot.sample_at(over(2.4)) == 2);
    CHECK(plot.sample_at(over(2.6)) == 3);
    CHECK_FALSE(plot.sample_at(QPointF(1.0, 1.0)));
    QTest::mouseMove(&plot, over(3.1).toPoint());
    CHECK(plot.marker() == 3);
    CHECK(changed.count() > 0);

    plot.setFocus();
    REQUIRE(plot.hasFocus());
    // From the sample under the pointer.
    press_key(plot, Qt::Key_Left);
    CHECK(plot.marker() == 2);
    press_key(plot, Qt::Key_Home);
    CHECK(plot.marker() == 0);
    press_key(plot, Qt::Key_Left);
    CHECK(plot.marker() == 0);
    press_key(plot, Qt::Key_Right);
    CHECK(plot.marker() == 1);
    press_key(plot, Qt::Key_End);
    press_key(plot, Qt::Key_Right);
    CHECK(plot.marker() == 4);
    // A shorter profile keeps it within.
    plot.set_profile(made_up({0.1, 0.2, 0.3}), 1);
    CHECK(plot.marker() == 2);
    plot.clearFocus();
    CHECK_FALSE(plot.marker());
}
