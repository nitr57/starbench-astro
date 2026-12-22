// SPDX-License-Identifier: GPL-3.0-or-later

// The processes applied at once (direct_processes.h), with Invert: its one action in the Process
// menu with Ctrl+I, the step it makes on the active image (pixels or mask), undo, the states in
// which it is disabled and why, the tool panel and a drop from it, its process icons and its
// adjustment layer. Every file is in the test output directory.

#include "app_test_support.h"
#include "direct_processes.h"
#include "image_session.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "main_window.h"
#include "process_catalogue.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "status_line.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QDropEvent>
#include <QHelpEvent>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMimeData>
#include <QStatusBar>
#include <QTest>
#include <QThreadPool>
#include <QToolTip>

#include <filesystem>
#include <memory>
#include <string>

using starbench::Image;
using starbench::LayerId;
using starbench::app::DirectProcesses;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// A main window that opens images from files in the test's directory.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_direct_") + name)),
          settings(QString::fromLatin1(name)) {
        window = std::make_unique<MainWindow>(pool, settings.settings);
        window->set_confirm_discard(false);
        window->resize(1366, 768);
        window->show();
    }

    ~Fixture() {
        window->close();
        window.reset();
        pool.waitForDone();
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    ImageWindow& open(const char* file = "image.fits") {
        const std::filesystem::path path = directory / file;
        starbench::save_image(starbench::app::test::linear_image(48, 32, 3), path);
        const auto before = window->image_windows().size();
        window->open_files({QString::fromStdString(path.string())});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        REQUIRE(window->image_windows().size() == before + 1);
        return *window->image_windows().back();
    }

    [[nodiscard]] QAction& invert() const {
        QAction* action = window->direct_processes().action(process("invert"));
        REQUIRE(action != nullptr);
        return *action;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    std::unique_ptr<MainWindow> window;
};

/// Waits until the session has no step running.
void settle(const ImageSession& session) {
    REQUIRE(wait_until([&] { return !session.busy(); }));
}

/// The process of the last step of the session's history, or an empty text.
std::string last_process(const ImageSession& session) {
    const auto history = session.document().history();
    if (history.empty() || !history.back().process) {
        return {};
    }
    return history.back().process->process;
}

/// The pixels of the bottom layer of the session's image.
Image pixels(const ImageSession& session) { return *session.document().layer_at(0).pixels(); }

Image inverted(const Image& image) {
    return starbench::app::test::applied(image, process("invert"),
                                         process("invert").default_parameters());
}

/// The actions of a submenu of the menu with the given title.
QMenu* submenu(const QMenu& menu, const QString& title) {
    for (QAction* action : menu.actions()) {
        if (action->menu() != nullptr && action->text() == title) {
            return action->menu();
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("direct processes: only processes without parameters are applied at once",
          "[app][direct_processes]") {
    std::vector<std::string> at_once;
    for (const starbench::Process* listed : starbench::all_processes()) {
        if (starbench::app::applies_at_once(listed->declaration())) {
            at_once.push_back(listed->declaration().identifier);
            CHECK(listed->declaration().parameters.empty());
            CHECK(listed->declaration().external_tool.empty());
        }
    }
    CHECK(at_once == std::vector<std::string>{"invert"});
    CHECK(starbench::app::direct_process_shortcut("invert") == QKeySequence(Qt::CTRL | Qt::Key_I));
    CHECK(starbench::app::direct_process_shortcut("curves").isEmpty());
    // An adjustment layer of Invert is allowed by the rule for adjustment layers.
    CHECK(starbench::app::suits_adjustment_layer(process("invert").declaration()));
}

TEST_CASE("direct processes: Invert is one action in the Process menu with Ctrl+I",
          "[app][direct_processes][main_window]") {
    Fixture fixture("menu");
    MainWindow& window = *fixture.window;
    QAction& invert = fixture.invert();
    CHECK(invert.objectName() == QStringLiteral("invert"));
    CHECK(invert.text() == QStringLiteral("Invert"));
    CHECK(invert.shortcut() == QKeySequence(Qt::CTRL | Qt::Key_I));
    CHECK(invert.statusTip().startsWith(
        QString::fromStdString(process("invert").declaration().summary)));
    CHECK(invert.statusTip().contains(QStringLiteral("Edit Mask")));

    // Listed under Tone, after the curves, and in All Processes: the same action both times.
    QMenu* tone = submenu(*window.process_menu(), QStringLiteral("Tone"));
    REQUIRE(tone != nullptr);
    REQUIRE_FALSE(tone->actions().isEmpty());
    CHECK(tone->actions().back() == &invert);
    QMenu* all = window.process_menu()->findChild<QMenu*>(QStringLiteral("all_processes"));
    REQUIRE(all != nullptr);
    CHECK(all->actions().contains(&invert));

    // Ctrl+I belongs to this action alone; Ctrl+Shift+I is View › Process Icons in Front, and
    // Selection › Invert Selection is another action with no shortcut.
    int with_shortcut = 0;
    for (const QAction* action : window.findChildren<QAction*>()) {
        if (action->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_I))) {
            ++with_shortcut;
            CHECK(action == &invert);
        }
    }
    CHECK(with_shortcut == 1);
    const QAction* invert_selection =
        window.findChild<QAction*>(QStringLiteral("invert_selection"));
    REQUIRE(invert_selection != nullptr);
    CHECK(invert_selection != &invert);
    CHECK(invert_selection->shortcut().isEmpty());
    CHECK(invert_selection->text() == QStringLiteral("&Invert Selection"));

    // Without an image: disabled, and the tip says why.
    CHECK_FALSE(invert.isEnabled());
    CHECK(invert.toolTip() == QStringLiteral("No image is open. Open an image first."));
    // Choosing it in the tool panel without an image applies nothing and says why.
    window.open_entry(process("invert"));
    CHECK(window.process_windows().empty());
    CHECK(window.statusBar()->currentMessage() ==
          QStringLiteral("There is no image to apply Invert to. Open an image first."));

    // With an image: enabled, its tip the status tip.
    fixture.open();
    CHECK(invert.isEnabled());
    CHECK(invert.toolTip() == invert.statusTip());
}

TEST_CASE("direct processes: every menu that lists Invert shows the reason it is greyed",
          "[app][direct_processes][main_window]") {
    Fixture fixture("menu_tip");
    MainWindow& window = *fixture.window;
    QAction& invert = fixture.invert();
    REQUIRE_FALSE(invert.isEnabled());
    window.tool_panel().note_used(process("invert"));
    QMenu* recent = window.process_menu()->findChild<QMenu*>(QStringLiteral("recent_processes"));
    REQUIRE(recent != nullptr);
    emit recent->aboutToShow();
    for (QMenu* menu :
         {submenu(*window.process_menu(), QStringLiteral("Tone")), recent,
          window.process_menu()->findChild<QMenu*>(QStringLiteral("all_processes"))}) {
        REQUIRE(menu != nullptr);
        INFO(menu->title().toStdString());
        REQUIRE(menu->actions().contains(&invert));
        // What the pointer resting on the entry brings up.
        menu->popup(QPoint(0, 0));
        const QPoint at = menu->actionGeometry(&invert).center();
        QToolTip::hideText();
        QHelpEvent rest(QEvent::ToolTip, at, menu->mapToGlobal(at));
        QApplication::sendEvent(menu, &rest);
        CHECK(QToolTip::text() == QStringLiteral("No image is open. Open an image first."));
        QToolTip::hideText();
        menu->close();
    }
}

TEST_CASE("direct processes: Ctrl+I inverts the active image as one step that undo takes back",
          "[app][direct_processes][main_window]") {
    Fixture fixture("shortcut");
    MainWindow& window = *fixture.window;
    ImageWindow& image = fixture.open();
    ImageSession& session = image.session();
    const Image before = pixels(session);
    const std::size_t entries = window.log().entries().size();

    window.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&window));
    QTest::keyClick(&window, Qt::Key_I, Qt::ControlModifier);
    REQUIRE(wait_until([&] { return session.document().history_position() == 1; }));
    settle(session);
    CHECK(last_process(session) == "invert");
    CHECK(starbench::test::identical(pixels(session), inverted(before)));
    // No process window: there is nothing to set.
    CHECK(window.process_windows().empty());
    // The step is in the console and the status line, and Invert is among those used last.
    bool logged = false;
    for (std::size_t i = entries; i < window.log().entries().size(); ++i) {
        logged = logged || window.log().entries()[i].text.contains(QStringLiteral("Invert"));
    }
    CHECK(logged);
    CHECK(window.statusBar()->currentMessage().contains(QStringLiteral("Invert")));
    REQUIRE_FALSE(window.tool_panel().recent().empty());
    CHECK(window.tool_panel().recent().front() ==
          starbench::app::CatalogueEntry(process("invert")));
    // Process › Recently Used lists the same action, with its shortcut.
    QMenu* recent = window.process_menu()->findChild<QMenu*>(QStringLiteral("recent_processes"));
    REQUIRE(recent != nullptr);
    emit recent->aboutToShow();
    REQUIRE_FALSE(recent->actions().isEmpty());
    CHECK(recent->actions().front() == &fixture.invert());
    // Filled again, it keeps the action, which the menu does not own.
    emit recent->aboutToShow();
    CHECK(recent->actions().front() == &fixture.invert());
    // Edit › Undo takes the one step back.
    REQUIRE(window.undo_action()->isEnabled());
    window.undo_action()->trigger();
    REQUIRE(wait_until([&] { return session.document().history_position() == 0; }));
    settle(session);
    CHECK(starbench::test::identical(pixels(session), before));

    // The menu entry does the same; inverting twice gives back the values from 0.5 to 2 and
    // the others within 2^-25, as the engine says.
    fixture.invert().trigger();
    REQUIRE(wait_until([&] { return session.document().history_position() == 1; }));
    settle(session);
    fixture.invert().trigger();
    REQUIRE(wait_until([&] { return session.document().history_position() == 2; }));
    settle(session);
    CHECK(starbench::test::identical(pixels(session), inverted(inverted(before))));
}

TEST_CASE("direct processes: disabled while a step runs and without a target",
          "[app][direct_processes][main_window]") {
    Fixture fixture("disabled");
    ImageSession& session = fixture.open().session();
    QAction& invert = fixture.invert();
    REQUIRE(invert.isEnabled());

    // While a step runs on the active image: disabled, the tip naming the step.
    REQUIRE(fixture.window->direct_processes().apply(process("invert"), session));
    CHECK(session.busy());
    CHECK_FALSE(invert.isEnabled());
    CHECK(invert.toolTip().contains(QStringLiteral("is busy")));
    settle(session);
    CHECK(invert.isEnabled());

    // An adjustment layer at the bottom has no pixel layer below it to act on.
    QObject owner;
    REQUIRE(session.add_adjustment_layer(&owner, process("curves"),
                                         process("curves").default_parameters()));
    settle(session);
    const LayerId adjustment = session.document().active_layer();
    REQUIRE(session.document().layer(adjustment).kind() == starbench::LayerKind::adjustment);
    REQUIRE(session.move_layer(&owner, adjustment, LayerId{}, 0));
    settle(session);
    CHECK_FALSE(invert.isEnabled());
    CHECK(invert.toolTip().contains(QStringLiteral("no pixel layer below it")));
    // Choosing it there is refused by the session, which says why.
    const std::size_t position = session.document().history_position();
    fixture.window->open_entry(process("invert"));
    settle(session);
    CHECK(session.document().history_position() == position);
}

TEST_CASE("direct processes: with Edit Mask, Invert inverts the mask of the active layer",
          "[app][direct_processes][main_window]") {
    Fixture fixture("mask");
    ImageSession& session = fixture.open().session();
    const LayerId layer = session.document().layer_at(0).id();
    QObject owner;
    REQUIRE(session.add_layer_mask(&owner, layer, false));
    settle(session);
    REQUIRE(session.set_active_layer(&owner, layer, true));
    const Image before = pixels(session);
    const std::size_t position = session.document().history_position();

    fixture.invert().trigger();
    REQUIRE(wait_until([&] { return session.document().history_position() == position + 1; }));
    settle(session);
    CHECK(last_process(session) == "invert");
    const auto& step = session.document().history().back();
    REQUIRE(step.target.has_value());
    CHECK(step.target->part == starbench::TargetPart::mask);
    // The white mask became black; the pixels stay.
    const Image& mask = *session.document().layer(layer).mask();
    for (const float weight : mask.samples()) {
        REQUIRE(weight == 0.0F);
    }
    CHECK(starbench::test::identical(pixels(session), before));
}

TEST_CASE("direct processes: the tool panel and a drop from it apply Invert at once",
          "[app][direct_processes][tool_panel][main_window]") {
    Fixture fixture("panel");
    MainWindow& window = *fixture.window;
    ImageWindow& first = fixture.open("first.fits");
    ImageWindow& second = fixture.open("second.fits");
    REQUIRE(window.active_image_window() == &second);

    // Chosen in the tool panel: applied to the active image, no window.
    window.open_entry(process("invert"));
    REQUIRE(wait_until([&] { return second.session().document().history_position() == 1; }));
    settle(second.session());
    CHECK(window.process_windows().empty());
    CHECK(first.session().document().history_position() == 0);

    // Dragged from the tool panel onto the other image: applied to that image.
    QMimeData data;
    data.setData(QString::fromLatin1(starbench::app::process_mime_type), "invert");
    auto* sub = qobject_cast<QMdiSubWindow*>(first.parentWidget());
    REQUIRE(sub != nullptr);
    const QPoint point(10, 10);
    QDragEnterEvent enter(point, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(sub, &enter);
    REQUIRE(enter.isAccepted());
    QDropEvent drop(QPointF(point), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(sub, &drop);
    CHECK(drop.isAccepted());
    REQUIRE(wait_until([&] { return first.session().document().history_position() == 1; }));
    settle(first.session());
    CHECK(last_process(first.session()) == "invert");
    CHECK(window.process_windows().empty());
}

TEST_CASE("direct processes: an icon of Invert is applied, and Invert is an adjustment layer",
          "[app][direct_processes][process_icons][main_window]") {
    Fixture fixture("icon");
    MainWindow& window = *fixture.window;
    ImageSession& session = fixture.open().session();
    const auto id =
        window.add_process_icon(process("invert"), process("invert").default_parameters());

    // The context menu offers Apply, as its default action, and no window to open.
    const std::unique_ptr<QMenu> menu(window.process_icons().context_menu({id}));
    CHECK(menu->findChild<QAction*>(QStringLiteral("open_icon")) == nullptr);
    QAction* apply = menu->findChild<QAction*>(QStringLiteral("apply_icons"));
    REQUIRE(apply != nullptr);
    CHECK(menu->defaultAction() == apply);

    // Opening it (a double-click) applies it to the active image.
    emit window.process_icons().layer().open_requested(id);
    REQUIRE(wait_until([&] { return session.document().history_position() == 1; }));
    settle(session);
    CHECK(last_process(session) == "invert");
    CHECK(window.process_windows().empty());

    // The menu of adjustment layers lists Invert; as a layer it shows the inverse of what lies
    // below it.
    CHECK(window.layers_panel().actions().adjustment_menu()->findChild<QAction*>(
              QStringLiteral("adjustment_invert")) != nullptr);
    const Image below = pixels(session);
    QObject owner;
    REQUIRE(session.add_adjustment_layer(&owner, process("invert"),
                                         process("invert").default_parameters()));
    settle(session);
    CHECK(starbench::test::identical(
        [&] {
            starbench::Document copy = session.document();
            Image composite = copy.flattened_image();
            composite.metadata() = below.metadata();
            return composite;
        }(),
        inverted(below)));
}
