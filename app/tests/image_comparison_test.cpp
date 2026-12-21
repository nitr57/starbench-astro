// SPDX-License-Identifier: GPL-3.0-or-later

// Comparing images (image_comparison.h): the images chosen in View › Compare Images or with
// Compare in the menu of their name tab keep one zoom and position, the others do not follow;
// the submenu stays open while its switches are taken; a change of the display stretch moves
// nothing; Next Image and Previous Image go through the
// compared images only while the active image is one of them, and so do the buttons Previous and
// Next Compared Image in the strip of a compared image; a closed window leaves the
// comparison, and Stop Comparing ends it.

#include "app_test_support.h"
#include "image_comparison.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "image_window_strip.h"
#include "main_window.h"
#include "test_support.h"

#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QMdiSubWindow>
#include <QMenu>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>

#include <cmath>
#include <filesystem>
#include <string>

using starbench::Image;
using starbench::app::ImageComparison;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_image_comparison_") + name)),
          settings(QStringLiteral("image-comparison-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    /// Saves an image of the size as name.fits, opens it and places its window.
    ImageWindow& open(const char* name, std::size_t width, std::size_t height, QRect frame) {
        const auto file = directory / (std::string(name) + ".fits");
        starbench::save_image(starbench::app::test::linear_image(width, height, 1), file);
        const std::size_t count = window.image_windows().size();
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] {
            return window.files_opening() == 0 && window.image_windows().size() == count + 1;
        }));
        ImageWindow& opened = *window.image_windows().back();
        REQUIRE(opened.sub_window() != nullptr);
        opened.sub_window()->setGeometry(frame);
        settle();
        return opened;
    }

    static void settle() {
        for (int i = 0; i < 3; ++i) {
            QApplication::processEvents();
        }
    }

    [[nodiscard]] ImageComparison& comparison() const { return window.image_comparison(); }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    mutable MainWindow window{pool, settings.settings};
};

QPointF centre_of(const ImageWindow& window) {
    const ImageView& view = window.view();
    return view.image_point_at(QPointF(view.width() / 2.0, view.height() / 2.0));
}

bool near(QPointF a, QPointF b) {
    return std::abs(a.x() - b.x()) < 1e-6 && std::abs(a.y() - b.y()) < 1e-6;
}

/// The entry of the submenu for the image, as the menu lists it when it is about to show.
QAction* entry_for(QMenu& menu, const ImageWindow& image) {
    for (QAction* action : menu.actions()) {
        if (action->isCheckable() && action->text() == image.session().name()) {
            return action;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("image comparison: compared images keep one zoom and position", "[app][comparison]") {
    Fixture fixture("follow");
    ImageWindow& one = fixture.open("one", 400, 300, QRect(0, 0, 420, 340));
    ImageWindow& two = fixture.open("two", 400, 300, QRect(430, 0, 420, 340));
    ImageWindow& three = fixture.open("three", 400, 300, QRect(860, 0, 420, 340));
    ImageComparison& comparison = fixture.comparison();

    // Chosen in the View menu: one switch per open image.
    QMenu* menu = comparison.menu();
    REQUIRE(menu != nullptr);
    CHECK(menu->menuAction()->isEnabled());
    comparison.fill_menu();
    QAction* first = entry_for(*menu, one);
    REQUIRE(first != nullptr);
    CHECK_FALSE(first->isChecked());
    first->setChecked(true);
    CHECK(comparison.compared(one));
    CHECK(one.compared());
    comparison.fill_menu();
    QAction* second = entry_for(*menu, two);
    REQUIRE(second != nullptr);
    second->setChecked(true);
    CHECK(comparison.windows() == std::vector<ImageWindow*>{&one, &two});

    // Zooming one shows the other alike; the image not compared stays as it was.
    const double three_scale = three.view().scale();
    const QPointF three_centre = centre_of(three);
    one.view().zoom_steps(2, QPointF(100.0, 80.0));
    Fixture::settle();
    CHECK(two.view().scale() == one.view().scale());
    CHECK(near(centre_of(two), centre_of(one)));
    CHECK(three.view().scale() == three_scale);
    CHECK(near(centre_of(three), three_centre));

    // Panning the other one moves the first.
    two.view().center_on(QPointF(250.0, 120.0));
    Fixture::settle();
    CHECK(near(centre_of(one), centre_of(two)));
    CHECK(one.view().scale() == two.view().scale());

    // A change of the display stretch moves nothing.
    const QPointF before = centre_of(one);
    two.view().set_display_stretch(!two.view().display_stretch());
    Fixture::settle();
    CHECK(near(centre_of(one), before));

    // An image joining takes the view of the active compared image.
    fixture.window.activate(&two);
    comparison.set_compared(three, true);
    CHECK(three.view().scale() == two.view().scale());
    CHECK(near(centre_of(three), centre_of(two)));

    // Taken out, it follows no more.
    comparison.set_compared(three, false);
    CHECK_FALSE(three.compared());
    one.view().center_on(QPointF(80.0, 60.0));
    Fixture::settle();
    CHECK(near(centre_of(two), centre_of(one)));
    CHECK_FALSE(near(centre_of(three), centre_of(one)));

    // Stop Comparing ends it.
    comparison.clear();
    CHECK(comparison.windows().empty());
    CHECK_FALSE(one.compared());
    CHECK_FALSE(two.compared());
    const QPointF kept = centre_of(two);
    one.view().center_on(QPointF(300.0, 200.0));
    Fixture::settle();
    CHECK(near(centre_of(two), kept));
}

TEST_CASE("image comparison: Next Image goes through the compared images only",
          "[app][comparison]") {
    Fixture fixture("step");
    ImageWindow& one = fixture.open("one", 64, 48, QRect(0, 0, 300, 260));
    ImageWindow& two = fixture.open("two", 64, 48, QRect(310, 0, 300, 260));
    ImageWindow& three = fixture.open("three", 64, 48, QRect(620, 0, 300, 260));
    ImageComparison& comparison = fixture.comparison();
    auto* next = fixture.window.findChild<QAction*>(QStringLiteral("next_image"));
    REQUIRE(next != nullptr);

    // Compare from the menu of the name tab.
    emit one.compare_requested(true);
    emit three.compare_requested(true);
    CHECK(comparison.windows() == std::vector<ImageWindow*>{&one, &three});

    fixture.window.activate(&one);
    next->trigger();
    CHECK(fixture.window.active_image_window() == &three);
    next->trigger();
    CHECK(fixture.window.active_image_window() == &one);

    // From an image not compared, every image takes its turn.
    fixture.window.activate(&two);
    next->trigger();
    CHECK(fixture.window.active_image_window() == &three);

    // A closed window leaves the comparison; one image left, all images take turns again.
    fixture.window.close_image_window(&three);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 2; }));
    CHECK(comparison.windows() == std::vector<ImageWindow*>{&one});
    fixture.window.activate(&one);
    next->trigger();
    CHECK(fixture.window.active_image_window() == &two);
}

TEST_CASE("image comparison: the strip of a compared image steps between the compared images",
          "[app][comparison]") {
    Fixture fixture("strip");
    ImageWindow& one = fixture.open("one", 64, 48, QRect(0, 0, 300, 400));
    ImageWindow& two = fixture.open("two", 64, 48, QRect(310, 0, 300, 400));
    ImageWindow& three = fixture.open("three", 64, 48, QRect(620, 0, 300, 400));
    ImageComparison& comparison = fixture.comparison();
    QToolButton* previous = one.strip().previous_button();
    QToolButton* next = one.strip().next_button();
    REQUIRE(previous != nullptr);
    REQUIRE(next != nullptr);

    // Hidden and taking no room while the image is not compared.
    const int least = one.strip().minimumSizeHint().height();
    CHECK_FALSE(previous->isVisible());
    CHECK_FALSE(next->isVisible());

    comparison.set_compared(one, true);
    comparison.set_compared(three, true);
    Fixture::settle();
    CHECK(previous->isVisible());
    CHECK(next->isVisible());
    CHECK_FALSE(two.strip().next_button()->isVisible());
    CHECK(one.strip().minimumSizeHint().height() > least);
    // Above the view commands, Previous above Next, clear of the name tab.
    const QToolButton* fit = one.strip().button(starbench::app::ViewCommand::fit_window_to_image);
    CHECK(next->geometry().bottom() < fit->geometry().top());
    CHECK(previous->geometry().bottom() < next->geometry().top());
    CHECK(previous->toolTip().contains(QStringLiteral("Previous Compared Image")));

    // A click in a window that is not the active one steps from that window.
    fixture.window.activate(&two);
    next->click();
    CHECK(fixture.window.active_image_window() == &three);
    three.strip().next_button()->click();
    CHECK(fixture.window.active_image_window() == &one);
    previous->click();
    CHECK(fixture.window.active_image_window() == &three);

    // Out of the comparison, the buttons go.
    comparison.set_compared(one, false);
    Fixture::settle();
    CHECK_FALSE(previous->isVisible());
    CHECK(one.strip().minimumSizeHint().height() == least);
}

TEST_CASE("image comparison: the submenu stays open while images are chosen", "[app][comparison]") {
    Fixture fixture("menu_open");
    ImageWindow& one = fixture.open("one", 64, 48, QRect(0, 0, 300, 260));
    ImageWindow& two = fixture.open("two", 64, 48, QRect(310, 0, 300, 260));
    ImageComparison& comparison = fixture.comparison();
    QMenu* menu = comparison.menu();
    menu->popup(QPoint(100, 100));
    REQUIRE(wait_until([&] { return menu->isVisible(); }));
    QAction* first = entry_for(*menu, one);
    QAction* second = entry_for(*menu, two);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);

    // A click on a switch takes it, and the menu stays open for the next one.
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(first).center());
    CHECK(comparison.compared(one));
    CHECK(first->isChecked());
    CHECK(menu->isVisible());
    // So does Space on the entry under the keyboard.
    menu->setActiveAction(second);
    QTest::keyClick(menu, Qt::Key_Space);
    CHECK(comparison.compared(two));
    CHECK(menu->isVisible());
    // Stop Comparing follows while the menu is open, and closes it.
    auto* stop = menu->findChild<QAction*>(QStringLiteral("stop_comparing"));
    REQUIRE(stop != nullptr);
    CHECK(stop->isEnabled());
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(stop).center());
    CHECK(comparison.windows().empty());
    CHECK(wait_until([&] { return !menu->isVisible(); }));
}
