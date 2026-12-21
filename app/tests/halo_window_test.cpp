// SPDX-License-Identifier: GPL-3.0-or-later

// The process window of Halo Removal (halo_panel.h) in a real main window, driven with synthetic
// mouse and key events: Pick on Image sets the star's position by a click and lets the image's
// clicks through while it is off, Escape ends it; the preview measures without changing the image
// or its history, the circles on the image follow the measurement and the zoom, the plot shows
// the findings' series, a change of the settings leaves the measurement grey, and Apply shows
// what its step measured. A measurement names its layer and samples, a late step of another image
// and an earlier preview generation are not shown, another window's preview suspends the marks
// and picking, one window picks on an image at a time, Space pans with the focus on the button,
// and the marks are checked in the rendered pixels at two zooms and a pan, the plot's axes from
// numbers worked out by hand. With Reflection disc the circle it is sought in, the disc found
// and its part of the profile, and what the window says where none is found. Several stars: Add on
// Image, the list, its choice for the plot and the marks, Remove and Find Stars. In German as well.

#include "app_test_support.h"
#include "compute_devices.h"
#include "halo_panel.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "small_widgets.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/halo_findings.h>
#include <starbench/halo_stars.h>
#include <starbench/image_io.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPushButton>
#include <QTest>
#include <QThreadPool>
#include <QTranslator>

#include <any>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::HaloFit;
using starbench::HaloRemovalFindings;
using starbench::HaloRing;
using starbench::ParameterSet;
using starbench::app::HaloMarks;
using starbench::app::HaloPanel;
using starbench::app::HaloProfilePlot;
using starbench::app::HaloProfileSeries;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t image_width = 256;
constexpr std::size_t image_height = 200;
const QPointF star_at(128.5, 100.5);

/// The reflection disc of disc_image: its centre, outer radius and hole.
const QPointF disc_at(140.5, 94.5);
constexpr double disc_outer = 36.0;
constexpr double disc_hole = 12.0;

/// A second star of the same form, fainter, for several stars.
const QPointF second_at(56.5, 50.5);

/// A sky of 0.02 with a little deterministic noise and a star at star_at: a narrow core and a
/// power-law halo, fainter in the second and third channel; with disc, a reflection disc of 0.006
/// about disc_at with its hole, its edges 1.5 pixels soft, brighter in the third channel; with
/// second, a second star at second_at with two thirds of the first's core and a fainter, wider
/// halo, which Find Stars proposes (the first's halo is too faint for it).
starbench::Image halo_image(bool disc = false, bool second = false) {
    starbench::Image image(image_width, image_height, 3);
    std::uint32_t state = 4321U;
    const auto random = [&state] {
        state = state * 1664525U + 1013904223U;
        return static_cast<double>(state >> 8U) / static_cast<double>(1U << 24U);
    };
    for (std::size_t y = 0; y < image_height; ++y) {
        for (std::size_t x = 0; x < image_width; ++x) {
            const double dx = static_cast<double>(x) + 0.5 - star_at.x();
            const double dy = static_cast<double>(y) + 0.5 - star_at.y();
            const double r2 = dx * dx + dy * dy;
            double core = 0.6 * std::exp(-r2 / (2.0 * 1.5 * 1.5));
            double halo = 0.3 * std::pow(1.0 + r2 / 16.0, -1.25);
            if (second) {
                const double sx = static_cast<double>(x) + 0.5 - second_at.x();
                const double sy = static_cast<double>(y) + 0.5 - second_at.y();
                const double s2 = sx * sx + sy * sy;
                core += 0.4 * std::exp(-s2 / (2.0 * 1.5 * 1.5));
                halo += 0.1 * std::pow(1.0 + s2 / 400.0, -1.25);
            }
            const double q = std::hypot(static_cast<double>(x) + 0.5 - disc_at.x(),
                                        static_cast<double>(y) + 0.5 - disc_at.y());
            const double shape =
                disc ? 0.5 * (std::tanh((q - disc_hole) / 1.5) - std::tanh((q - disc_outer) / 1.5))
                     : 0.0;
            for (std::size_t c = 0; c < 3; ++c) {
                const double share = 1.0 - 0.2 * static_cast<double>(c);
                image.at(x, y, c) = static_cast<float>(0.02 + share * (core + halo) +
                                                       0.002 * static_cast<double>(c + 2) * shape +
                                                       0.002 * (random() - 0.5) * 3.4);
            }
        }
    }
    return image;
}

/// A main window with the image open at 100 %, and the window of Halo Removal open on it.
struct Fixture {
    explicit Fixture(const char* name, bool disc = false, bool second = false)
        : directory(starbench::test::fresh_directory(std::string("app_halo_") + name)),
          settings(QStringLiteral("halo-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 900);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(halo_image(disc, second), directory / "star.fits");
        window.open_files({QString::fromStdString((directory / "star.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        image = window.image_windows().front();
        image->view().zoom_actual_pixels();
        processes = window.open_process_window(starbench::app::test::process("halo_removal"));
        REQUIRE(processes != nullptr);
        REQUIRE(wait_until([&] { return processes->isVisible(); }));
        panel = processes->halo_panel();
        REQUIRE(panel != nullptr);
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }
    [[nodiscard]] ParameterSet parameters() const { return processes->form().parameters(); }
    void set(const char* identifier, const starbench::ParameterValue& value) const {
        ParameterSet changed = parameters();
        changed.set(identifier, value);
        processes->form().set_parameters(changed);
        QApplication::processEvents();
    }
    [[nodiscard]] QPointF at(QPointF image_point) const {
        return view().widget_point_of(image_point);
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    ImageWindow* image = nullptr;
    ProcessWindow* processes = nullptr;
    HaloPanel* panel = nullptr;
};

void send(QWidget& widget, QEvent::Type type, QPointF position, Qt::MouseButton button,
          Qt::MouseButtons buttons) {
    QMouseEvent event(type, position, widget.mapToGlobal(position), button, buttons,
                      Qt::NoModifier);
    QApplication::sendEvent(&widget, &event);
}

/// Sends a key as the focus widget gets it: first as a possible shortcut, then pressed; returns
/// whether the shortcut was taken.
bool key(QWidget& widget, int code) {
    QKeyEvent override(QEvent::ShortcutOverride, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &override);
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
    return override.isAccepted();
}

/// Findings made by hand: one ring per radius, the values of each channel given by value(ring,
/// channel), the model at half the median.
HaloRemovalFindings handmade(std::size_t channels, double core, double reach,
                             const std::vector<double>& radii,
                             const std::function<double(std::size_t, std::size_t)>& value) {
    HaloRemovalFindings findings;
    findings.measured = true;
    findings.core_radius = core;
    findings.reach = reach;
    findings.blend_radius = reach;
    findings.channels.assign(channels, std::string("channel"));
    findings.background_noise.assign(channels, 1.0);
    for (std::size_t i = 0; i < radii.size(); ++i) {
        HaloRing ring;
        ring.radius = radii[i];
        for (std::size_t c = 0; c < channels; ++c) {
            ring.median.push_back(value(i, c));
            ring.fit.push_back(value(i, c));
            ring.cap.push_back(std::numeric_limits<double>::infinity());
            ring.model.push_back(value(i, c) / 2.0);
        }
        findings.rings.push_back(ring);
    }
    return findings;
}

/// The circle of a kind among the circles on the view.
std::optional<HaloMarks::Circle> circle_of(const HaloPanel& panel, HaloMarks::Kind kind) {
    for (const HaloMarks::Circle& circle : panel.circles_on_view()) {
        if (circle.kind == kind) {
            return circle;
        }
    }
    return std::nullopt;
}

/// Whether the pixel of an image drawn of the marks holds anything (the overlay is transparent
/// where it draws nothing).
bool inked(const QImage& image, QPointF point) {
    const QPoint at = point.toPoint();
    // A line is 3 device pixels wide at most: look one pixel about the point.
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const QPoint pixel = at + QPoint(dx, dy);
            if (image.rect().contains(pixel) && image.pixelColor(pixel).alpha() > 0) {
                return true;
            }
        }
    }
    return false;
}

/// The overlay as drawn, in widget pixels (device ratio 1).
QImage rendered(QWidget& overlay) {
    QImage image(overlay.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    overlay.render(&image, QPoint(), QRegion(), QWidget::RenderFlags());
    return image;
}

/// A key as the program delivers it: to the focus widget of the window.
void key_to_window(QWidget& window, Qt::Key code, bool press) {
    if (press) {
        QTest::keyPress(window.windowHandle(), code);
    } else {
        QTest::keyRelease(window.windowHandle(), code);
    }
    QApplication::processEvents();
}

/// A click of the left button as the program delivers it: to the widget under the point of the
/// view (an overlay over it, or the view).
void click_through_window(ImageView& view, QPointF point) {
    QWidget* top = view.window();
    const QPoint at = view.mapTo(top, point.toPoint());
    QTest::mouseMove(top->windowHandle(), at);
    QTest::mousePress(top->windowHandle(), Qt::LeftButton, Qt::NoModifier, at);
    QTest::mouseRelease(top->windowHandle(), Qt::LeftButton, Qt::NoModifier, at);
    QApplication::processEvents();
}

/// A drag of the left button from one point of the view to another, as the program delivers it.
void drag_through_window(ImageView& view, QPointF from, QPointF to) {
    QWidget* top = view.window();
    const QPoint start = view.mapTo(top, from.toPoint());
    const QPoint end = view.mapTo(top, to.toPoint());
    QTest::mouseMove(top->windowHandle(), start);
    QTest::mousePress(top->windowHandle(), Qt::LeftButton, Qt::NoModifier, start);
    for (int i = 1; i <= 4; ++i) {
        QTest::mouseMove(top->windowHandle(), start + (end - start) * i / 4);
    }
    QTest::mouseRelease(top->windowHandle(), Qt::LeftButton, Qt::NoModifier, end);
    QApplication::processEvents();
}

/// The position a click at a point of the view sets: the window delivers it at a whole pixel of
/// the widget, which the view maps to the image; to a tenth of a pixel, rounded down.
QPointF picked(const Fixture& fixture, QPointF point) {
    const QPointF image = fixture.view().image_point_at(QPointF(point.toPoint()));
    return {std::floor(image.x() * 10.0) / 10.0, std::floor(image.y() * 10.0) / 10.0};
}

/// Lets the preview measure, and waits for its findings.
std::shared_ptr<const HaloRemovalFindings> previewed(const Fixture& fixture) {
    fixture.processes->set_preview(true);
    REQUIRE(wait_until([&] {
        return fixture.panel->findings() != nullptr && !fixture.session().preview_busy() &&
               fixture.panel->current();
    }));
    return fixture.panel->findings();
}

} // namespace

TEST_CASE("halo window: Pick on Image sets the star's position, and only while it is on",
          "[app][halo_window]") {
    Fixture fixture("pick");
    QWidget* overlay = fixture.panel->overlay();
    REQUIRE(overlay != nullptr);
    CHECK(fixture.panel->marks().circles.empty());
    const QPointF star = fixture.at({128.57, 100.57});

    // Off: every click goes through to the image and its tool.
    CHECK_FALSE(fixture.panel->picking());
    CHECK(overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
    CHECK(fixture.view().childAt(star.toPoint()) != overlay);

    // On: the pointer is a cross, a click on the image sets the position and ends the state.
    fixture.panel->pick_button()->click();
    REQUIRE(fixture.panel->picking());
    CHECK(fixture.panel->pick_button()->isChecked());
    CHECK_FALSE(overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
    CHECK(fixture.view().childAt(star.toPoint()) == overlay);
    CHECK(overlay->cursor().shape() == Qt::CrossCursor);
    CHECK(fixture.processes->image_hint().startsWith(QStringLiteral("Pick on Image")));
    // Outside the image nothing is picked.
    CHECK_FALSE(fixture.panel->pick_at(fixture.at({-5.0, -5.0})));
    CHECK(fixture.panel->picking());
    send(*overlay, QEvent::MouseButtonPress, star, Qt::LeftButton, Qt::LeftButton);
    send(*overlay, QEvent::MouseButtonRelease, star, Qt::LeftButton, Qt::NoButton);
    CHECK(fixture.parameters().real("x") == Catch::Approx(128.5));
    CHECK(fixture.parameters().real("y") == Catch::Approx(100.5));
    CHECK_FALSE(fixture.panel->picking());
    CHECK_FALSE(fixture.panel->pick_button()->isChecked());
    CHECK(overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
    CHECK(fixture.processes->apply_button()->isEnabled());

    // Before a measurement: the position with the circle the process looks for the star in.
    const HaloMarks marks = fixture.panel->marks();
    REQUIRE(marks.given.has_value());
    CHECK(marks.given->x() == Catch::Approx(128.5));
    REQUIRE(marks.circles.size() == 1);
    CHECK(marks.circles.front().kind == HaloMarks::Kind::search);
    CHECK(marks.circles.front().radius == 16.0);
    // A reach typed shows with the ring of the background beyond it.
    fixture.set("reach", 50.0);
    REQUIRE(fixture.panel->marks().circles.size() == 3);
    CHECK(fixture.panel->marks().circles[2].radius == Catch::Approx(62.5));

    // Escape over the image ends the state without a pick; then it is the image's again.
    fixture.panel->set_picking(true);
    REQUIRE(fixture.panel->picking());
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK_FALSE(fixture.panel->picking());
    CHECK(fixture.parameters().real("x") == Catch::Approx(128.5));
    CHECK_FALSE(key(fixture.view(), Qt::Key_Escape));
    // The button again ends it too.
    fixture.panel->pick_button()->click();
    REQUIRE(fixture.panel->picking());
    fixture.panel->pick_button()->click();
    CHECK_FALSE(fixture.panel->picking());

    // The window hidden: no marks and no picking.
    fixture.panel->set_picking(true);
    fixture.processes->hide();
    QApplication::processEvents();
    CHECK(fixture.panel->overlay() == nullptr);
    CHECK_FALSE(fixture.panel->picking());
}

TEST_CASE("halo window: the preview measures, the marks and the plot follow, settings leave it "
          "grey",
          "[app][halo_window]") {
    Fixture fixture("measure");
    ImageSession& session = fixture.session();
    fixture.set("x", star_at.x());
    fixture.set("y", star_at.y());
    fixture.set("reach", 60.0);
    CHECK(fixture.panel->findings() == nullptr);
    CHECK_FALSE(fixture.panel->plot()->note().isEmpty());
    const std::size_t steps = session.document().history().size();
    const std::shared_ptr<const starbench::Image> before = session.image();

    // The preview measures; the image and its history stay as they were.
    fixture.processes->set_preview(true);
    REQUIRE(wait_until(
        [&] { return fixture.panel->findings() != nullptr && !session.preview_busy(); }));
    const std::shared_ptr<const HaloRemovalFindings> findings = fixture.panel->findings();
    CHECK(fixture.panel->current());
    REQUIRE(findings->measured);
    CHECK(findings->star_found);
    CHECK(findings->star_x == Catch::Approx(star_at.x()).margin(0.3));
    CHECK(findings->reach == 60.0);
    CHECK(session.document().history().size() == steps);
    CHECK_FALSE(session.modified());
    CHECK(session.image() == before);

    // The plot: one channel, or all together, against the rings of the findings.
    QComboBox* channels = fixture.panel->channel_box();
    REQUIRE(channels->count() == 4);
    CHECK(channels->itemText(2) == QStringLiteral("Green"));
    channels->setCurrentIndex(2);
    const starbench::app::HaloProfileSeries& green = fixture.panel->plot()->series();
    REQUIRE(green.radius.size() == findings->rings.size());
    REQUIRE_FALSE(findings->rings.empty());
    for (std::size_t i = 0; i < findings->rings.size(); ++i) {
        const starbench::HaloRing& ring = findings->rings[i];
        CHECK(green.radius[i] == ring.radius);
        CHECK(green.median[i] == ring.median[1]);
        CHECK(green.model[i] == ring.model[1]);
        CHECK((std::isnan(ring.fit[1]) ? std::isnan(green.fit[i]) : green.fit[i] == ring.fit[1]));
    }
    CHECK(green.reach == 60.0);
    CHECK(green.core == findings->core_radius);
    channels->setCurrentIndex(0);
    const starbench::app::HaloProfileSeries& all = fixture.panel->plot()->series();
    const starbench::HaloRing& first = findings->rings.front();
    // Shared: the rings of the summed channels the shape was measured from.
    REQUIRE(std::isfinite(first.shared_median));
    CHECK(all.median.front() == first.shared_median);
    CHECK(all.model.front() == Catch::Approx(first.model[0] + first.model[1] + first.model[2]));
    CHECK(fixture.panel->plot()->current());
    CHECK(fixture.panel->readout()->text().startsWith(QStringLiteral("Centre ")));
    // The ring under the pointer, read below the plot.
    const QRectF area = fixture.panel->plot()->area();
    REQUIRE(area.isValid());
    const std::optional<double> x = fixture.panel->plot()->x_of(first.radius);
    REQUIRE(x.has_value());
    send(*fixture.panel->plot(), QEvent::MouseMove, QPointF(*x, area.center().y()), Qt::NoButton,
         Qt::NoButton);
    CHECK(fixture.panel->readout()->text().startsWith(QString::number(first.radius, 'f', 1) +
                                                      QStringLiteral(" px: median ")));

    // The marks of the measurement, at two zooms.
    const HaloMarks marks = fixture.panel->marks();
    CHECK_FALSE(marks.given.has_value());
    REQUIRE(marks.star.has_value());
    CHECK(marks.star->x() == findings->star_x);
    const QPointF halo(findings->halo_x, findings->halo_y);
    const auto reach_one = circle_of(*fixture.panel, HaloMarks::Kind::reach);
    REQUIRE(reach_one.has_value());
    const double device = fixture.view().devicePixelRatioF();
    CHECK(reach_one->radius == Catch::Approx(60.0 * fixture.view().scale() / device));
    CHECK(reach_one->centre == fixture.view().widget_point_of(halo));
    REQUIRE(circle_of(*fixture.panel, HaloMarks::Kind::core).has_value());
    REQUIRE(circle_of(*fixture.panel, HaloMarks::Kind::background).has_value());
    fixture.view().zoom_in();
    QApplication::processEvents();
    const auto reach_two = circle_of(*fixture.panel, HaloMarks::Kind::reach);
    REQUIRE(reach_two.has_value());
    CHECK(reach_two->radius == Catch::Approx(2.0 * reach_one->radius));
    CHECK(reach_two->centre == fixture.view().widget_point_of(halo));
    CHECK(fixture.view().widget_point_of(halo) != reach_one->centre);

    // Result and Strength leave the measurement as it is; another reach does not.
    fixture.processes->set_preview(false);
    QApplication::processEvents();
    CHECK(fixture.panel->findings() == findings);
    fixture.set("strength", 0.5);
    fixture.set("result", std::string("model"));
    CHECK(fixture.panel->current());
    fixture.set("reach", 70.0);
    CHECK_FALSE(fixture.panel->current());
    CHECK_FALSE(fixture.panel->plot()->current());
    CHECK(fixture.panel->findings() == findings);
    CHECK(fixture.panel->readout()->text().startsWith(
        QStringLiteral("Measured with other settings")));
    // The marks go back to the settings.
    REQUIRE(fixture.panel->marks().given.has_value());
    REQUIRE(circle_of(*fixture.panel, HaloMarks::Kind::reach).has_value());
    CHECK(circle_of(*fixture.panel, HaloMarks::Kind::reach)->radius ==
          Catch::Approx(70.0 * fixture.view().scale() / device));
    fixture.set("reach", 60.0);
    CHECK(fixture.panel->current());

    // The preview of Result: Halo model measures as well.
    fixture.processes->set_preview(true);
    REQUIRE(wait_until(
        [&] { return fixture.panel->findings() != findings && !session.preview_busy(); }));
    CHECK(fixture.panel->current());
    CHECK(fixture.panel->findings()->reach == 60.0);
    CHECK(session.document().history().size() == steps);

    // Apply shows what its step measured.
    fixture.processes->set_preview(false);
    fixture.set("result", std::string("corrected"));
    const std::shared_ptr<const HaloRemovalFindings> previewed = fixture.panel->findings();
    REQUIRE(fixture.processes->apply());
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().history().size() == steps + 1);
    CHECK(fixture.panel->findings() != previewed);
    CHECK(fixture.panel->current());
}

TEST_CASE("halo window: Reflection disc draws where it looks, the disc found, and its part of "
          "the profile",
          "[app][halo_window]") {
    Fixture fixture("disc", true);
    fixture.set("x", star_at.x());
    fixture.set("y", star_at.y());
    fixture.set("reach", 80.0);
    const double device = fixture.view().devicePixelRatioF();
    const double scale = fixture.view().scale() / device;
    // Off by default: no circle of the disc.
    CHECK_FALSE(fixture.parameters().boolean("disc"));
    CHECK_FALSE(circle_of(*fixture.panel, HaloMarks::Kind::disc_search).has_value());
    // On: the circle of Disc bound about the star's position, then about Disc x and Disc y.
    fixture.set("disc", true);
    auto search = circle_of(*fixture.panel, HaloMarks::Kind::disc_search);
    REQUIRE(search.has_value());
    CHECK(search->centre == fixture.at(star_at));
    CHECK(search->radius == Catch::Approx(32.0 * scale));
    fixture.set("disc_x", 141.0);
    fixture.set("disc_y", 95.0);
    fixture.set("disc_bound", 6.0);
    search = circle_of(*fixture.panel, HaloMarks::Kind::disc_search);
    REQUIRE(search.has_value());
    CHECK(search->centre == fixture.at(QPointF(141.0, 95.0)));
    CHECK(search->radius == Catch::Approx(6.0 * scale));
    // Its Pick on Image sets Disc x and Disc y, not the star's position; enabled with the option.
    QPushButton* pick_disc = fixture.panel->pick_disc_button();
    REQUIRE(pick_disc != nullptr);
    CHECK(pick_disc->isEnabled());
    pick_disc->click();
    CHECK(fixture.panel->picking_disc());
    CHECK_FALSE(fixture.panel->pick_button()->isChecked());
    const QPointF click = fixture.at(QPointF(142.3, 93.6));
    click_through_window(fixture.view(), click);
    CHECK_FALSE(fixture.panel->picking());
    CHECK_FALSE(pick_disc->isChecked());
    CHECK(fixture.parameters().real("disc_x") == picked(fixture, click).x());
    CHECK(fixture.parameters().real("disc_y") == picked(fixture, click).y());
    CHECK(fixture.parameters().real("x") == star_at.x());
    // The star's Pick on Image ends the disc's.
    pick_disc->click();
    fixture.panel->pick_button()->click();
    CHECK(fixture.panel->picking());
    CHECK_FALSE(fixture.panel->picking_disc());
    CHECK_FALSE(pick_disc->isChecked());
    fixture.panel->set_picking(false);
    fixture.set("disc", false);
    CHECK_FALSE(pick_disc->isEnabled());
    fixture.set("disc", true);
    fixture.set("disc_x", 141.0);
    fixture.set("disc_y", 95.0);

    // The preview measures: the disc found, its edge and its hole on the image, a cross at its
    // centre, and the circle of the search gone.
    const std::shared_ptr<const HaloRemovalFindings> findings = previewed(fixture);
    const starbench::HaloDisc& disc = findings->disc;
    REQUIRE(disc.found);
    CHECK(disc.x == Catch::Approx(disc_at.x()).margin(0.5));
    CHECK(disc.y == Catch::Approx(disc_at.y()).margin(0.5));
    CHECK(disc.outer == Catch::Approx(disc_outer).margin(1.0));
    CHECK(disc.inner == Catch::Approx(disc_hole).margin(1.5));
    const HaloMarks marks = fixture.panel->marks();
    REQUIRE(marks.disc.has_value());
    CHECK(*marks.disc == QPointF(disc.x, disc.y));
    std::vector<double> radii;
    for (const HaloMarks::Circle& circle : fixture.panel->circles_on_view()) {
        if (circle.kind == HaloMarks::Kind::disc) {
            CHECK(circle.centre == fixture.at(QPointF(disc.x, disc.y)));
            radii.push_back(circle.radius);
        }
        CHECK(circle.kind != HaloMarks::Kind::disc_search);
    }
    REQUIRE(radii.size() == 2);
    CHECK(radii[0] == Catch::Approx(disc.outer * scale));
    CHECK(radii[1] == Catch::Approx(disc.inner * scale));
    // Drawn: on the outer edge to the left of the centre, and not halfway to the hole.
    QWidget* overlay = fixture.panel->overlay();
    REQUIRE(overlay != nullptr);
    const QImage drawn = rendered(*overlay);
    const QPointF centre = fixture.at(QPointF(disc.x, disc.y));
    CHECK(inked(drawn, centre - QPointF(radii[0], 0.0)));
    CHECK_FALSE(inked(drawn, centre - QPointF((radii[0] + radii[1]) / 2.0, 0.0)));

    // The plot holds the disc's part of the rings; the summary and the ring under the pointer
    // say it.
    const HaloProfileSeries& series = fixture.panel->plot()->series();
    REQUIRE(series.disc.size() == findings->rings.size());
    std::size_t inside = series.disc.size();
    for (std::size_t i = 0; i < series.disc.size(); ++i) {
        const HaloRing& ring = findings->rings[i];
        CHECK(series.disc[i] == Catch::Approx(ring.disc[0] + ring.disc[1] + ring.disc[2]));
        if (inside == series.disc.size() && series.disc[i] > 0.0 && ring.radius > 15.0) {
            inside = i;
        }
    }
    REQUIRE(inside < series.disc.size());
    CHECK(fixture.panel->readout()->text().contains(
        QStringLiteral(" · disc at %1, %2, radius ")
            .arg(QString::number(disc.x, 'f', 1), QString::number(disc.y, 'f', 1))));
    const QRectF area = fixture.panel->plot()->area();
    const std::optional<double> x = fixture.panel->plot()->x_of(series.radius[inside]);
    REQUIRE(x.has_value());
    send(*fixture.panel->plot(), QEvent::MouseMove, QPointF(*x, area.center().y()), Qt::NoButton,
         Qt::NoButton);
    CHECK(fixture.panel->readout()->text().contains(QStringLiteral(" · disc 0.0")));

    // Another bound makes the measurement stale: the disc found goes, the search comes back.
    fixture.processes->set_preview(false);
    fixture.set("disc_bound", 8.0);
    CHECK_FALSE(fixture.panel->current());
    CHECK_FALSE(fixture.panel->marks().disc.has_value());
    CHECK_FALSE(circle_of(*fixture.panel, HaloMarks::Kind::disc).has_value());
    REQUIRE(circle_of(*fixture.panel, HaloMarks::Kind::disc_search).has_value());
}

TEST_CASE("halo window: says when Reflection disc finds no disc", "[app][halo_window]") {
    Fixture fixture("no_disc");
    fixture.set("x", star_at.x());
    fixture.set("y", star_at.y());
    fixture.set("reach", 80.0);
    fixture.set("disc", true);
    const std::shared_ptr<const HaloRemovalFindings> findings = previewed(fixture);
    CHECK(findings->disc.sought);
    CHECK_FALSE(findings->disc.found);
    CHECK_FALSE(fixture.panel->marks().disc.has_value());
    CHECK_FALSE(circle_of(*fixture.panel, HaloMarks::Kind::disc).has_value());
    CHECK(fixture.panel->readout()->text().contains(QStringLiteral(" · no reflection disc found")));
    REQUIRE(wait_until([&] {
        return fixture.processes->message_label()->text().contains(
            QStringLiteral("No reflection disc stands out near where it was sought"));
    }));
}

TEST_CASE("halo window: a channel shows its own fit, all channels what the engine measured",
          "[app][halo_window]") {
    const std::vector<double> radii{4.0, 6.0, 9.0, 13.0, 20.0, 30.0};
    // Independent channels: the red one without a fit, the green one with its own.
    HaloRemovalFindings independent =
        handmade(3, 3.0, 40.0, radii, [](std::size_t i, std::size_t c) {
            return static_cast<double>(c + 1) / static_cast<double>(i + 1);
        });
    independent.shared = false;
    independent.fits = {HaloFit{.blend_radius = 40.0},
                        HaloFit{.fitted = true, .alpha = 2.5, .r0 = 4.0, .blend_radius = 12.0},
                        HaloFit{.fitted = true, .alpha = 3.1, .r0 = 5.0, .blend_radius = 15.0}};
    // The summary is the first channel's.
    independent.fitted = false;
    independent.blend_radius = 40.0;
    for (HaloRing& ring : independent.rings) {
        ring.fit[0] = std::numeric_limits<double>::quiet_NaN();
    }
    const HaloProfileSeries green = starbench::app::halo_profile_series(independent, 1);
    for (std::size_t i = 0; i < radii.size(); ++i) {
        CHECK(green.fit[i] == independent.rings[i].fit[1]);
    }
    CHECK(green.blend == 12.0);
    CHECK(starbench::app::halo_channel_fit(independent, 2).alpha == 3.1);
    const HaloProfileSeries red = starbench::app::halo_profile_series(independent, 0);
    CHECK(std::isnan(red.fit.front()));
    CHECK(red.blend == 40.0);
    // All channels of independent ones: the sums, without a blend of their own.
    const HaloProfileSeries sums = starbench::app::halo_profile_series(independent, std::nullopt);
    CHECK(sums.median.front() == Catch::Approx(1.0 + 2.0 + 3.0));
    CHECK(std::isnan(sums.blend));

    // Shared: in each ring a third of the pixels lie in one channel only, so every channel's
    // median is 0 and so is their sum, while the median of the summed image is 1. All channels
    // shows the latter, the profile the shape was measured from.
    HaloRemovalFindings shared =
        handmade(3, 3.0, 40.0, radii, [](std::size_t /*i*/, std::size_t /*c*/) { return 0.0; });
    shared.shared = true;
    shared.fitted = true;
    shared.blend_radius = 9.0;
    for (HaloRing& ring : shared.rings) {
        ring.shared_median = 1.0;
        ring.shared_fit = 0.9;
    }
    const HaloProfileSeries all = starbench::app::halo_profile_series(shared, std::nullopt);
    CHECK(all.median.front() == 1.0);
    CHECK(all.fit.front() == 0.9);
    CHECK(all.blend == 9.0);
}

TEST_CASE("halo window: the plot's logarithmic axes and its floor, from numbers worked out by hand",
          "[app][halo_window]") {
    HaloProfilePlot plot;
    plot.resize(480, 320);
    // Core 10, reach 100: across from log10(8) to log10(110). The noise 1 puts the floor at 0.1;
    // the highest value, 0.2, lies less than a decade above it, so the top is raised to 1.
    const std::vector<double> radii{15.0, 25.0, 40.0, 60.0, 90.0};
    auto findings = std::make_shared<HaloRemovalFindings>(
        handmade(1, 10.0, 100.0, radii, [](std::size_t i, std::size_t /*c*/) {
            return 0.2 / static_cast<double>(i + 1);
        }));
    plot.set_findings(findings, 0, true);
    const QRectF area = plot.area();
    REQUIRE(area.isValid());
    const auto x = [&](double radius) { return plot.x_of(radius).value_or(-1.0); };
    const auto y = [&](double value) { return plot.y_of(value).value_or(-1.0); };
    CHECK(x(8.0) == Catch::Approx(area.left()));
    CHECK(x(110.0) == Catch::Approx(area.right()));
    // The geometric mean of the ends lies in the middle (a linear axis would put it at a fifth).
    CHECK(x(std::sqrt(8.0 * 110.0)) == Catch::Approx(area.center().x()));
    CHECK(y(1.0) == Catch::Approx(area.top()));
    CHECK(y(std::sqrt(0.1)) == Catch::Approx(area.center().y()));
    // The floor at a tenth of the noise, and everything below it on it.
    CHECK(y(0.1) == Catch::Approx(area.bottom()));
    CHECK(y(0.05) == Catch::Approx(area.bottom()));
    CHECK(y(0.0) == Catch::Approx(area.bottom()));
}

TEST_CASE("halo window: the ring under the pointer is taken again when a new measurement comes",
          "[app][halo_window]") {
    HaloProfilePlot plot;
    plot.resize(480, 320);
    std::vector<double> near;
    for (int i = 0; i < 20; ++i) {
        near.push_back(3.0 * std::pow(20.0, i / 19.0));
    }
    const auto value = [](std::size_t i, std::size_t /*c*/) {
        return 1.0 / static_cast<double>(i + 1);
    };
    plot.set_findings(std::make_shared<HaloRemovalFindings>(handmade(1, 2.0, 60.0, near, value)), 0,
                      true);
    const QPointF pointer(*plot.x_of(near[15]), plot.area().center().y());
    QMouseEvent move(QEvent::MouseMove, pointer, plot.mapToGlobal(pointer), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&plot, &move);
    REQUIRE(plot.hovered() == std::optional<std::size_t>(15));
    // A reach of 200 with 30 rings: another ring lies under the pointer now.
    std::vector<double> far;
    for (int i = 0; i < 30; ++i) {
        far.push_back(3.0 * std::pow(200.0 / 3.0, i / 29.0));
    }
    plot.set_findings(std::make_shared<HaloRemovalFindings>(handmade(1, 2.0, 200.0, far, value)), 0,
                      true);
    const std::optional<std::size_t> under = plot.ring_at(pointer);
    REQUIRE(under.has_value());
    REQUIRE(*under != 15);
    CHECK(plot.hovered() == under);
}

TEST_CASE("halo window: a measurement names its layer and samples, a late step of another image "
          "and an earlier preview generation are not shown",
          "[app][halo_window]") {
    Fixture fixture("source");
    ImageSession& session = fixture.session();
    fixture.set("x", star_at.x());
    fixture.set("y", star_at.y());
    fixture.set("reach", 60.0);
    const std::shared_ptr<const HaloRemovalFindings> first = previewed(fixture);

    // Another preview resolution asks again: the findings of the earlier generation are gone at
    // once, and the new ones come.
    const starbench::app::PreviewResolution resolution = session.preview_resolution();
    session.set_preview_resolution(resolution == starbench::app::PreviewResolution::full
                                       ? starbench::app::PreviewResolution::half
                                       : starbench::app::PreviewResolution::full);
    CHECK_FALSE(session.preview_findings().has_value());
    REQUIRE(wait_until([&] { return session.preview_findings().has_value(); }));
    session.set_preview_resolution(resolution);
    REQUIRE(wait_until(
        [&] { return session.preview_findings().has_value() && !session.preview_busy(); }));
    fixture.processes->set_preview(false);
    QApplication::processEvents();
    REQUIRE(fixture.panel->current());

    // Another layer: the measurement is not of it, and the marks go back to the settings.
    const starbench::LayerId layer = session.document().active_layer();
    QObject owner;
    REQUIRE(session.duplicate_layer(&owner, layer));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const starbench::LayerId copy = session.document().layer_at(1).id();
    REQUIRE(copy != layer);
    REQUIRE(session.set_active_layer(&owner, copy));
    QApplication::processEvents();
    CHECK_FALSE(fixture.panel->current());
    CHECK_FALSE(fixture.panel->plot()->current());
    CHECK(fixture.panel->readout()->text().startsWith(QStringLiteral("Measured on another layer")));
    CHECK(fixture.panel->marks().given.has_value());
    CHECK_FALSE(fixture.panel->marks().star.has_value());
    REQUIRE(session.set_active_layer(&owner, layer));
    QApplication::processEvents();
    CHECK(fixture.panel->current());

    // Apply: the step's own measurement stays current after it; undo makes it stale.
    REQUIRE(fixture.processes->apply());
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const std::shared_ptr<const HaloRemovalFindings> applied = fixture.panel->findings();
    CHECK(applied != first);
    CHECK(fixture.panel->current());
    REQUIRE(session.undo(&owner));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    QApplication::processEvents();
    CHECK(fixture.panel->findings() == applied);
    CHECK_FALSE(fixture.panel->current());

    // A second image: the window follows it and measures there; then a step of the first image
    // that ends late does not replace that measurement.
    starbench::save_image(halo_image(), fixture.directory / "second.fits");
    fixture.window.open_files(
        {QString::fromStdString((fixture.directory / "second.fits").string())});
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    REQUIRE(fixture.processes->target() != &session);
    QApplication::processEvents();
    CHECK(fixture.panel->findings() == nullptr);
    fixture.processes->set_preview(true);
    REQUIRE(wait_until([&] {
        return fixture.panel->findings() != nullptr && fixture.panel->current() &&
               !fixture.processes->target()->preview_busy();
    }));
    const std::shared_ptr<const HaloRemovalFindings> second = fixture.panel->findings();
    fixture.panel->show_step_findings(std::any(applied), fixture.parameters(), &session);
    CHECK(fixture.panel->findings() == second);
    CHECK(fixture.panel->current());
}

TEST_CASE("halo window: another window's preview suspends the marks and picking",
          "[app][halo_window]") {
    Fixture fixture("suspended");
    ImageSession& session = fixture.session();
    fixture.set("x", star_at.x());
    fixture.set("y", star_at.y());
    REQUIRE_FALSE(fixture.panel->circles_on_view().empty());

    // A crop of 100 pixels at the left, previewed by another window: the view shows the star 100
    // pixels farther left, in the crop's coordinates.
    const starbench::Process& crop = starbench::app::test::process("crop");
    ParameterSet margins = crop.default_parameters();
    margins.set("mode", std::string("margins"));
    margins.set("margin_left", std::int64_t{100});
    QObject other;
    session.show_preview(&other, crop, margins, starbench::app::ComputeDevices::cpu());
    QApplication::processEvents();
    CHECK(fixture.panel->suspended());
    CHECK(fixture.panel->circles_on_view().empty());
    CHECK(fixture.processes->image_hint().startsWith(QStringLiteral("Another window's preview")));
    fixture.panel->pick_button()->click();
    CHECK_FALSE(fixture.panel->picking());
    CHECK_FALSE(fixture.panel->pick_button()->isChecked());
    CHECK_FALSE(fixture.panel->pick_at(fixture.at({28.5, 100.5})));
    CHECK(fixture.parameters().real("x") == Catch::Approx(star_at.x()));
    QWidget* overlay = fixture.panel->overlay();
    REQUIRE(overlay != nullptr);
    const QImage nothing = rendered(*overlay);
    CHECK_FALSE(inked(nothing, fixture.at(star_at)));

    // It ends: the marks and picking come back.
    session.end_preview(&other);
    QApplication::processEvents();
    CHECK_FALSE(fixture.panel->suspended());
    CHECK_FALSE(fixture.panel->circles_on_view().empty());
    fixture.panel->pick_button()->click();
    CHECK(fixture.panel->picking());
}

TEST_CASE("halo window: one window picks on an image at a time", "[app][halo_window]") {
    Fixture fixture("two");
    ProcessWindow* second_window =
        fixture.window.open_process_window(starbench::app::test::process("halo_removal"));
    REQUIRE(second_window != nullptr);
    REQUIRE(wait_until([&] { return second_window->isVisible(); }));
    HaloPanel* second = second_window->halo_panel();
    REQUIRE(second != nullptr);
    QApplication::processEvents();
    REQUIRE(second->marks_view() == fixture.panel->marks_view());

    fixture.panel->set_picking(true);
    REQUIRE(fixture.panel->picking());
    second->set_picking(true);
    REQUIRE(second->picking());
    CHECK_FALSE(fixture.panel->picking());
    CHECK(fixture.panel->overlay()->testAttribute(Qt::WA_TransparentForMouseEvents));
    // The click is the second window's, and then no window picks.
    const QPointF point = fixture.at({100.5, 80.5});
    click_through_window(fixture.view(), point);
    CHECK(second_window->form().parameters().real("x") ==
          Catch::Approx(picked(fixture, point).x()));
    CHECK(fixture.parameters().real("x") < 0.0);
    CHECK_FALSE(second->picking());
    CHECK_FALSE(fixture.panel->picking());
}

TEST_CASE("halo window: with the focus on the button, Space pans and a selection tool keeps its "
          "clicks while picking is off",
          "[app][halo_window]") {
    Fixture fixture("focus");
    ImageSession& session = fixture.session();
    fixture.window.selection_menu().tools().set_tool(starbench::app::SelectionTool::rectangle);
    QApplication::processEvents();

    // Off: a drag on the image is the tool's: it selects.
    const std::size_t steps = session.document().history().size();
    drag_through_window(fixture.view(), fixture.at({40.5, 40.5}), fixture.at({80.5, 70.5}));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().history().size() == steps + 1);
    CHECK(fixture.parameters().real("x") < 0.0);

    // On, with the focus on the button as a click on it leaves it.
    QWidget* top = fixture.panel->pick_button()->window();
    top->activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(top));
    fixture.panel->pick_button()->setFocus(Qt::MouseFocusReason);
    fixture.panel->pick_button()->click();
    REQUIRE(fixture.panel->picking());
    REQUIRE(QApplication::focusWidget() == fixture.panel->pick_button());
    // Space held: the button is not pressed, and the left button is the view's (it pans).
    key_to_window(*top, Qt::Key_Space, true);
    CHECK(fixture.panel->picking());
    CHECK(fixture.panel->pick_button()->isChecked());
    CHECK(fixture.panel->overlay()->testAttribute(Qt::WA_TransparentForMouseEvents));
    key_to_window(*top, Qt::Key_Space, false);
    CHECK(fixture.panel->picking());
    CHECK(fixture.panel->pick_button()->isChecked());
    CHECK_FALSE(fixture.panel->overlay()->testAttribute(Qt::WA_TransparentForMouseEvents));
    // Released: the click picks, and the tool does not see it.
    const std::size_t selected = session.document().history().size();
    const QPointF point = fixture.at({128.57, 100.57});
    click_through_window(fixture.view(), point);
    CHECK(fixture.parameters().real("x") == Catch::Approx(picked(fixture, point).x()));
    CHECK(fixture.parameters().real("y") == Catch::Approx(picked(fixture, point).y()));
    CHECK(std::abs(fixture.parameters().real("x") - 128.5) <= 1.0);
    CHECK_FALSE(fixture.panel->picking());
    QApplication::processEvents();
    CHECK_FALSE(session.busy());
    CHECK(session.document().history().size() == selected);
}

TEST_CASE("halo window: the marks in the rendered pixels at two zooms and a pan, the masked "
          "pixels and the cautions of the preview",
          "[app][halo_window]") {
    Fixture fixture("pixels");
    fixture.set("x", star_at.x());
    fixture.set("y", star_at.y());
    fixture.set("reach", 60.0);
    const std::shared_ptr<const HaloRemovalFindings> findings = previewed(fixture);
    fixture.processes->set_preview(false);
    QApplication::processEvents();
    REQUIRE(fixture.panel->current());
    QWidget* overlay = fixture.panel->overlay();
    REQUIRE(overlay != nullptr);
    const QPointF halo(findings->halo_x, findings->halo_y);
    const QPointF star(findings->star_x, findings->star_y);
    // Room for the circles at three times the size.
    fixture.image->parentWidget()->resize(900, 700);
    QApplication::processEvents();
    REQUIRE(fixture.view().width() >= 760);
    REQUIRE(fixture.view().height() >= 560);
    const auto check_marks = [&] {
        CAPTURE(fixture.view().scale(), fixture.view().size());
        REQUIRE(overlay->geometry() == fixture.view().rect());
        const QImage image = rendered(*overlay);
        // Image pixels to widget pixels, from the view's own scale.
        const double per_pixel = fixture.view().scale() / fixture.view().devicePixelRatioF();
        const QPointF centre = fixture.view().widget_point_of(halo);
        CAPTURE(centre, per_pixel);
        // The reach and the ring of the background beyond it, at three places, and nothing
        // between the core and the reach.
        for (const QPointF direction : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, -1)}) {
            CAPTURE(direction);
            CHECK(inked(image, centre + direction * 60.0 * per_pixel));
            CHECK(inked(image, centre + direction * 75.0 * per_pixel));
            CHECK_FALSE(inked(image, centre + direction * 40.0 * per_pixel));
        }
        // The cross at the star's centre.
        CHECK(inked(image, fixture.view().widget_point_of(star)));
    };
    check_marks();
    fixture.view().set_scale_at_centre(0.5);
    QApplication::processEvents();
    check_marks();
    fixture.view().set_scale_at_centre(3.0);
    fixture.view().center_on(halo + QPointF(8.0, -6.0));
    QApplication::processEvents();
    check_marks();

    // The masked pixels: none tinted while the box is off; a mask the findings could not hold
    // whole is said.
    CHECK_FALSE(fixture.panel->masked_box()->isChecked());
    auto cut = std::make_shared<HaloRemovalFindings>(*findings);
    cut->overlay_complete = false;
    fixture.panel->show_step_findings(std::any(std::shared_ptr<const HaloRemovalFindings>(cut)),
                                      fixture.parameters(), &fixture.session());
    REQUIRE(fixture.panel->current());
    CHECK_FALSE(fixture.panel->readout()->text().contains(QStringLiteral("too many pieces")));
    fixture.panel->masked_box()->setChecked(true);
    CHECK(fixture.panel->readout()->text().contains(QStringLiteral("too many pieces")));

    // A preview without a star at the position: its caution in the message line, until the
    // preview ends.
    fixture.set("x", 40.5);
    fixture.set("y", 40.5);
    fixture.set("reach", 20.0);
    fixture.processes->set_preview(true);
    REQUIRE(wait_until([&] {
        return fixture.panel->findings() != cut && fixture.panel->current() &&
               !fixture.session().preview_busy();
    }));
    CHECK_FALSE(fixture.panel->findings()->star_found);
    CHECK(fixture.processes->message_label()->text().contains(
        QStringLiteral("No star stands out near the position")));
    fixture.processes->set_preview(false);
    QApplication::processEvents();
    CHECK_FALSE(
        fixture.processes->message_label()->text().contains(QStringLiteral("No star stands out")));
    // Also when the window of another process takes the preview of the image over.
    fixture.processes->set_preview(true);
    REQUIRE(wait_until([&] {
        return fixture.processes->message_label()->text().contains(
                   QStringLiteral("No star stands out")) &&
               !fixture.session().preview_busy();
    }));
    ProcessWindow* crop = fixture.window.open_process_window(starbench::app::test::process("crop"));
    REQUIRE(crop != nullptr);
    REQUIRE(crop->target() == &fixture.session());
    crop->set_preview(true);
    REQUIRE(wait_until([&] { return fixture.session().preview_owner() == crop; }));
    QApplication::processEvents();
    CHECK_FALSE(fixture.processes->preview_on());
    CHECK_FALSE(
        fixture.processes->message_label()->text().contains(QStringLiteral("No star stands out")));
}

#ifdef STARBENCH_WITH_TRANSLATIONS

TEST_CASE("halo window: its parts in German", "[app][language][halo_window]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    REQUIRE(QCoreApplication::installTranslator(&german));
    {
        starbench::app::ComputeDevices devices;
        ProcessWindow window(starbench::app::test::process("halo_removal"), devices);
        HaloPanel* panel = window.halo_panel();
        REQUIRE(panel != nullptr);
        CHECK(panel->pick_button()->text() == QStringLiteral("Im Bild wählen"));
        CHECK(panel->channel_box()->itemText(0) == QStringLiteral("Alle Kanäle"));
        CHECK(panel->plot()->note().startsWith(QStringLiteral("Noch nicht gemessen.")));
    }
    CHECK(german.translate("starbench::app::HaloPanel", "Show masked pixels") ==
          QStringLiteral("Maskierte Pixel zeigen"));
    CHECK(german.translate("starbench::app::HaloPanel", " · no reflection disc found") ==
          QStringLiteral(" · keine Reflexionsscheibe gefunden"));
    CHECK(german
              .translate("starbench::app::ProcessWindow",
                         "No reflection disc stands out near where it was sought: none is "
                         "subtracted. Give Disc x and Disc y near its centre where one is "
                         "seen.")
              .startsWith(QStringLiteral("Keine Reflexionsscheibe")));
    QCoreApplication::removeTranslator(&german);
}

#endif

TEST_CASE("halo window: several stars, added on the image, found, chosen and removed",
          "[app][halo_window]") {
    Fixture fixture("several", false, true);
    HaloPanel& panel = *fixture.panel;
    QComboBox* stars = panel.star_box();
    REQUIRE(stars != nullptr);
    // The row of More stars gives way to the list, which holds the one star, not set yet.
    CHECK(stars->count() == 1);
    CHECK_FALSE(stars->isEnabled());
    CHECK_FALSE(panel.remove_button()->isEnabled());
    CHECK(panel.add_button()->isEnabled());

    // Add on Image: the first click sets the first star, the next adds one, and it stays on.
    panel.add_button()->click();
    REQUIRE(panel.adding());
    CHECK(panel.picking());
    CHECK_FALSE(panel.pick_button()->isChecked());
    click_through_window(fixture.view(), fixture.at(star_at));
    CHECK(panel.adding());
    click_through_window(fixture.view(), fixture.at(second_at));
    CHECK(panel.adding());
    const QPointF first = picked(fixture, fixture.at(star_at));
    const QPointF second = picked(fixture, fixture.at(second_at));
    CHECK(fixture.parameters().real("x") == first.x());
    CHECK(fixture.parameters().text("more_stars") ==
          starbench::halo_stars_text(
              std::vector{starbench::HaloStarPosition{second.x(), second.y()}}));
    REQUIRE(stars->count() == 2);
    CHECK(stars->isEnabled());
    CHECK(panel.remove_button()->isEnabled());
    // The star added is chosen: its marks are full, the other's a cross with its search.
    CHECK(panel.chosen_star() == 1);
    HaloMarks marks = panel.marks();
    REQUIRE(marks.given.has_value());
    CHECK(*marks.given == second);
    REQUIRE(marks.others.size() == 1);
    CHECK(marks.others[0] == first);
    key(fixture.view(), Qt::Key_Escape);
    CHECK_FALSE(panel.picking());

    // The preview measures both; the plot and the readout show the star chosen.
    const auto findings = previewed(fixture);
    REQUIRE(findings->stars.size() == 2);
    CHECK(findings->stars[1].measured);
    REQUIRE(panel.star_findings() != nullptr);
    CHECK(panel.star_findings()->index == 1);
    CHECK(panel.plot()->findings()->index == 1);
    CHECK(panel.readout()->text().contains(
        QStringLiteral("Centre %1").arg(findings->stars[1].star_x, 0, 'f', 1)));
    marks = panel.marks();
    REQUIRE(marks.star.has_value());
    CHECK(std::abs(marks.star->x() - findings->stars[1].star_x) < 1e-9);
    REQUIRE(marks.others.size() == 1);
    bool other_reach = false;
    for (const HaloMarks::Circle& circle : marks.circles) {
        other_reach = other_reach || circle.kind == HaloMarks::Kind::other;
    }
    CHECK(other_reach);
    panel.choose_star(0);
    QApplication::processEvents();
    CHECK(panel.plot()->findings()->index == 0);
    CHECK(panel.current());

    // Pick on Image moves the star chosen; the measurement is then of other settings.
    panel.choose_star(1);
    panel.set_picking(true);
    const QPointF moved = picked(fixture, fixture.at(second_at + QPointF(1.0, 1.0)));
    click_through_window(fixture.view(), fixture.at(second_at + QPointF(1.0, 1.0)));
    CHECK_FALSE(panel.picking());
    CHECK(fixture.parameters().real("x") == first.x());
    CHECK(starbench::read_halo_stars(fixture.parameters().text("more_stars")).positions ==
          std::vector{starbench::HaloStarPosition{moved.x(), moved.y()}});
    CHECK_FALSE(panel.current());

    // Remove: the first goes, the second takes its place.
    fixture.processes->set_preview(false);
    panel.choose_star(0);
    panel.remove_button()->click();
    QApplication::processEvents();
    CHECK(fixture.parameters().real("x") == moved.x());
    CHECK(fixture.parameters().text("more_stars").empty());
    CHECK(stars->count() == 1);
    CHECK_FALSE(panel.remove_button()->isEnabled());

    // Find Stars proposes the second star, whose halo is wide, and not the first, whose halo is
    // too faint to be worth removing: listed already, it is not added again.
    panel.find_button()->click();
    CHECK(panel.finding());
    CHECK_FALSE(panel.find_button()->isEnabled());
    REQUIRE(wait_until([&] { return !panel.finding(); }));
    CHECK(panel.find_button()->isEnabled());
    CHECK(starbench::app::halo_star_positions(fixture.parameters()).size() == 1);
    CHECK(fixture.processes->message_label()->text().contains(QStringLiteral("0 of them added")));
    // With the first star alone in the list, it adds the second.
    ParameterSet only_first = fixture.parameters();
    only_first.set("x", first.x());
    only_first.set("y", first.y());
    fixture.processes->form().set_parameters(only_first);
    QApplication::processEvents();
    panel.find_button()->click();
    REQUIRE(wait_until([&] { return !panel.finding(); }));
    const std::vector<starbench::HaloStarPosition> found =
        starbench::app::halo_star_positions(fixture.parameters());
    REQUIRE(found.size() == 2);
    CHECK(found[0] == starbench::HaloStarPosition{first.x(), first.y()});
    CHECK(std::abs(found[1].x - second_at.x()) < 1.0);
    CHECK(std::abs(found[1].y - second_at.y()) < 1.0);
    CHECK(fixture.processes->message_label()->text().contains(QStringLiteral("1 of them added")));
    // A star within the search radius of one listed is not added.
    CHECK(panel.add_proposed_stars({{.x = found[1].x + 3.0, .y = found[1].y}}) == 0);

    // A full list adds no more.
    std::vector<starbench::HaloStarPosition> full(starbench::halo_most_stars, {10.0, 10.0});
    ParameterSet many = fixture.parameters();
    starbench::app::set_halo_star_positions(many, full);
    fixture.processes->form().set_parameters(many);
    QApplication::processEvents();
    CHECK(stars->count() == static_cast<int>(starbench::halo_most_stars));
    CHECK_FALSE(panel.add_button()->isEnabled());
    CHECK_FALSE(panel.find_button()->isEnabled());
    CHECK(panel.add_proposed_stars({{.x = 200.0, .y = 150.0}}) == 0);
}
