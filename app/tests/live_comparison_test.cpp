// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "frame_review_view.h"
#include "image_view.h"
#include "image_window.h"
#include "live_comparison.h"

#include <catch2/catch_test_macros.hpp>

#include <QComboBox>
#include <QPushButton>
#include <QTest>
#include <QWheelEvent>

#include <algorithm>
#include <memory>

using starbench::Image;
using starbench::app::FrameReviewView;
using starbench::app::ImageWindow;
using starbench::app::LiveComparison;
using starbench::app::test::SessionEnvironment;

namespace {

std::unique_ptr<ImageWindow> image(SessionEnvironment& environment, const QString& name,
                                   float value, std::size_t width = 512) {
    Image pixels(width, 384, 1);
    std::ranges::fill(pixels.samples(), value);
    auto window =
        std::make_unique<ImageWindow>(environment.session(std::move(pixels), name).release());
    window->view().set_display_stretch(false);
    return window;
}

int grey(FrameReviewView& view, int offset) {
    const auto frame = view.grab().toImage();
    return qGray(frame.pixel(frame.width() / 2 + offset, frame.height() / 2));
}

} // namespace

TEST_CASE("live comparison: wipe, zoom, pan and difference follow the two displays",
          "[app][live_comparison]") {
    SessionEnvironment environment;
    auto a = image(environment, QStringLiteral("a"), 0.125F);
    auto b = image(environment, QStringLiteral("b"), 0.875F);
    const auto original = a->session().shown().image;
    // Give the hidden source its own manual zoom. A fitted view recomputes its fit
    // when the session switches between the preview and the document.
    a->view().set_scale_at_centre(3.0);
    const auto scale = a->view().scale();
    LiveComparison comparison;
    comparison.set_windows({a.get(), b.get()}, a.get());
    comparison.resize(760, 540);
    comparison.show();
    REQUIRE(QTest::qWaitForWindowExposed(&comparison));
    auto* view = comparison.findChild<FrameReviewView*>();
    auto* mode = comparison.findChild<QComboBox*>(QStringLiteral("comparison_mode"));
    auto* actual = comparison.findChild<QPushButton*>(QStringLiteral("actual_pixels"));
    REQUIRE(view);
    REQUIRE(mode);
    REQUIRE(actual);
    CHECK(grey(*view, -20) == 32);
    CHECK(grey(*view, 20) == 223);

    const QPoint centre = view->rect().center();
    const QPoint end = centre + QPoint(60, 0);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, centre);
    QTest::mouseMove(view, end);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, end);
    CHECK(grey(*view, 20) == 32);
    CHECK(view->fits());

    actual->click();
    QWheelEvent wheel(centre, view->mapToGlobal(centre), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(view, &wheel);
    CHECK(view->scale() == 2.0);
    const auto before = view->centre();
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, centre);
    QTest::mouseMove(view, centre - QPoint(30, 0));
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, centre - QPoint(30, 0));
    CHECK(view->centre().x() > before.x());

    mode->setCurrentIndex(1);
    CHECK(grey(*view, 0) == 191);

    QObject owner;
    const auto& process = starbench::app::test::process("midtone_stretch");
    auto parameters = process.default_parameters();
    parameters.set("midtone", 0.125);
    a->session().show_preview(&owner, process, parameters, starbench::app::ComputeDevices::cpu());
    REQUIRE(starbench::app::test::wait_until([&] { return a->session().shown().preview_result; }));
    CHECK(grey(*view, 0) == 95);
    a->session().end_preview(&owner);
    CHECK(grey(*view, 0) == 191);

    auto stretch = a->view().display_stretch_choice();
    stretch.on = true;
    stretch.kind = starbench::app::DisplayStretchKind::by_hand;
    stretch.by_hand.front().midtone = 0.125;
    a->view().set_display_stretch_choice(stretch);
    CHECK(grey(*view, 0) == 95);
    CHECK(view->scale() == 2.0);
    CHECK(a->view().scale() == scale);
    CHECK(a->session().shown().image == original);
    CHECK(original->at(0, 0) == 0.125F);
    CHECK(a->session().document().history_position() == 0);
}

TEST_CASE("live comparison: choose, rename, incompatible sizes and closing a source",
          "[app][live_comparison]") {
    SessionEnvironment environment;
    auto a = image(environment, QStringLiteral("a"), 0.125F);
    auto b = image(environment, QStringLiteral("b"), 0.875F);
    auto c = image(environment, QStringLiteral("c"), 0.0F, 128);
    LiveComparison comparison;
    comparison.set_windows({c.get(), a.get(), b.get()}, b.get());
    REQUIRE(comparison.left() == b.get());
    REQUIRE(comparison.right() == a.get());
    auto* view = comparison.findChild<FrameReviewView*>();
    auto* left = comparison.findChild<QComboBox*>(QStringLiteral("left_image"));
    REQUIRE(view);
    REQUIRE(left);
    left->setCurrentIndex(0);
    CHECK_FALSE(view->isEnabled());
    CHECK(view->picture().empty());
    left->setCurrentIndex(1);
    CHECK(comparison.right() == c.get());
    comparison.set_windows({a.get(), b.get()}, b.get());
    CHECK(comparison.left() == a.get());
    CHECK(comparison.right() == b.get());
    CHECK(view->isEnabled());

    a->session().set_name(QStringLiteral("changed"), true);
    comparison.set_windows({b.get(), a.get()}, b.get());
    CHECK(left->currentText() == QStringLiteral("changed"));
    b.reset();
    CHECK(comparison.right() == nullptr);
    CHECK(view->picture().empty());
    comparison.set_windows({a.get()}, a.get());
    CHECK_FALSE(view->isEnabled());
}
