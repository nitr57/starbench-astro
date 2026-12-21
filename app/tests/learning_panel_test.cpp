// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "display_stretch_window.h"
#include "export_dialog.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "learning_panel.h"
#include "main_window.h"
#include "panel_dock.h"
#include "pipeline_window.h"
#include "process_catalogue.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "recent_images.h"
#include "selection_menu.h"
#include "settings.h"
#include "small_widgets.h"
#include "steady_text.h"
#include "style.h"
#include "workspace_background.h"

#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>
#include <QToolButton>
#include <QTranslator>
#include <QTreeWidget>
#include <QWheelEvent>

#include <algorithm>

namespace starbench::app {
namespace {

using test::wait_until;

QWidget* marker(QWidget& host) {
    for (auto* child :
         host.findChildren<QWidget*>(QStringLiteral("learning_mark"), Qt::FindDirectChildrenOnly)) {
        if (child->isVisible()) {
            return child;
        }
    }
    return nullptr;
}

void check_mark(QWidget& host, const QRect& area) {
    REQUIRE(wait_until([&] { return marker(host) != nullptr; }));
    CHECK(marker(host)->geometry() == area);
    CHECK(marker(host)->testAttribute(Qt::WA_TransparentForMouseEvents));
    CHECK(marker(host)->focusPolicy() == Qt::NoFocus);

    // Render just the mark, independently of the text or icon underneath it.
    auto* mark = marker(host);
    QImage overlay(mark->size(), QImage::Format_ARGB32_Premultiplied);
    overlay.fill(Qt::transparent);
    mark->render(&overlay, {}, {}, QWidget::RenderFlags{});
    const int x = overlay.width() / 2;
    const auto rim = overlay.pixelColor(x, 0);
    const auto gold = overlay.pixelColor(x, 1);
    CHECK(overlay.pixelColor(x, overlay.height() / 2).alpha() == 0);
    CHECK(rim.alpha() == 255);
    CHECK(gold.alpha() == 255);
    CHECK(contrast_ratio(rim, gold) >= 10.0);
    for (const auto theme : {Theme::dark, Theme::light}) {
        for (const auto scheme : {AccentScheme::teal, AccentScheme::violet}) {
            const auto& tones = accent_tones(scheme, theme);
            for (const auto fill : {tones.accent, tones.hover, tones.pressed,
                                    theme_tones(theme).control, theme_tones(theme).bar}) {
                const QColor background(fill);
                CHECK(std::max(contrast_ratio(gold, background), contrast_ratio(rim, background)) >=
                      3.0);
            }
        }
    }
}

QDialog* picker(MainWindow& window) {
    for (auto* dialog : window.findChildren<QDialog*>(QStringLiteral("tutorial_picker"))) {
        if (dialog->isVisible())
            return dialog;
    }
    FAIL("No tutorial picker");
}

QPushButton* control(QWidget& parent, const char* name) {
    auto* button = parent.findChild<QPushButton*>(QString::fromLatin1(name));
    REQUIRE(button);
    return button;
}

QString status(QDialog& dialog, const char* name) {
    auto* label = dialog.findChild<QLabel*>(QString::fromLatin1(name));
    REQUIRE(label);
    return label->text();
}

TEST_CASE("learning panel: the title bar guides both clicks on Display Stretch",
          "[app][learning]") {
    QThreadPool pool;
    test::TestSettings settings(QStringLiteral("stretch-title"));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* tutorials = window.findChild<QAction*>(QStringLiteral("tutorials"));
    REQUIRE(tutorials);
    tutorials->trigger();
    control(*picker(window), "choose_nebula")->click();
    auto* panel = window.findChild<LearningPanel*>();
    auto* image = window.active_image_window();
    REQUIRE(panel);
    REQUIRE(image);
    auto* sub = window.sub_window_of(image);
    REQUIRE(sub);
    const auto& title = image->title_bar_contents();
    const auto cell = [&]() -> QRect {
        const auto layout = lay_out_title_bar(title, sub->fontMetrics(), image->title_label());
        for (const auto& [index, rect] : layout.cells) {
            if (index == image->stretch_cell())
                return rect;
        }
        return {};
    };
    const auto gold = [&] {
        const auto rect = cell();
        REQUIRE_FALSE(rect.isEmpty());
        CHECK(image->title_cell_at(rect.center()) == image->stretch_cell());
        const auto bar = sub->grab(rect).toImage();
        return bar.pixel(bar.width() / 2, qRound(1.5 * bar.devicePixelRatio()) - 1) ==
               hue_swatch_colour(47.0, 0.82).rgb();
    };
    REQUIRE(title.button_guide == TitleButtonGuide::highlight);
    sub->resize(900, 400);
    CHECK(gold());
    // Simulate a practice image too narrow for both the readout and the button.
    const int frame = sub->width() - image->title_label().width();
    sub->resize(frame + cell().width() + sub->fontMetrics().height() * 2, 300);
    CHECK(gold());
    auto* dock = window.arrangement().dock(QStringLiteral("learning_dock"));
    REQUIRE(dock);
    dock->set_folded(true);
    CHECK(title.button_guide == TitleButtonGuide::none);
    CHECK(cell().isEmpty());
    dock->set_folded(false);
    REQUIRE(gold());
    QTest::mouseClick(sub, Qt::LeftButton, Qt::NoModifier, cell().center());
    REQUIRE(image->view().display_stretch());
    CHECK_FALSE(gold());
    auto* next = control(*panel, "learning_next");
    check_mark(*next, next->rect());
    next->click();
    REQUIRE(gold());
    QTest::mouseClick(sub, Qt::RightButton, Qt::NoModifier, cell().center());
    auto* stretch = window.display_stretch_window();
    REQUIRE(stretch);
    REQUIRE(stretch->target() == image);
    check_mark(*stretch->stronger_button(), stretch->stronger_button()->rect());
    CHECK_FALSE(gold());
    CHECK(image->view().display_stretch());
    CHECK(image->session().document().history().empty());
    control(*panel, "learning_close")->click();
    CHECK(title.button_guide == TitleButtonGuide::none);
}

TEST_CASE("learning panel: discover the nebula, apply, undo, redo and practise on a new field",
          "[app][learning]") {
    QThreadPool pool;
    test::TestSettings settings(QStringLiteral("learning-panel"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.menuBar()->setNativeMenuBar(false);
    auto* tutorials = window.findChild<QAction*>(QStringLiteral("tutorials"));
    REQUIRE(tutorials);
    auto* background = window.findChild<WorkspaceBackgroundPainter*>();
    REQUIRE(background);
    REQUIRE(!background->tutorial_rect().isEmpty());
    auto& layer = window.process_icons().layer();
    QTest::mouseClick(
        &layer, Qt::LeftButton, Qt::NoModifier,
        layer.mapFrom(window.workspace().viewport(), background->tutorial_rect().center()));
    CHECK(window.image_windows().empty());
    auto* choice = picker(window);
    CHECK(status(*choice, "nebula_status") == QStringLiteral("Not completed"));
    CHECK_FALSE(choice->findChild<QPushButton*>(QStringLiteral("choose_snapshots")));
    control(*choice, "choose_nebula")->click();
    auto* panel = window.findChild<LearningPanel*>();
    REQUIRE(panel);
    REQUIRE(panel->isVisible());
    auto* image = window.active_image_window();
    REQUIRE(image);
    REQUIRE(wait_until([&] { return background->tutorial_rect().isEmpty(); }));
    auto* learn = window.arrangement().dock(QStringLiteral("learning_dock"));
    auto* tools = window.arrangement().dock(QStringLiteral("tool_panel_dock"));
    REQUIRE(learn);
    REQUIRE(tools);
    CHECK(learn->geometry().bottom() < tools->geometry().top());
    auto* steps = panel->findChild<QProgressBar*>();
    REQUIRE(steps);
    CHECK(steps->value() == 1);
    auto* toggle = window.findChild<QAction*>(QStringLiteral("toggle_display_stretch"));
    REQUIRE(toggle);
    auto* view = qobject_cast<QMenu*>(toggle->parent());
    REQUIRE(view);
    auto& menus = *window.menuBar();
    check_mark(menus, menus.actionGeometry(view->menuAction()));
    view->popup(window.mapToGlobal(QPoint(0, menus.height())));
    check_mark(*view, view->actionGeometry(toggle));
    view->hide();
    check_mark(menus, menus.actionGeometry(view->menuAction()));
    learn->set_folded(true);
    CHECK_FALSE(marker(menus));
    learn->set_folded(false);
    check_mark(menus, menus.actionGeometry(view->menuAction()));
    auto& session = image->session();
    CHECK(session.file_path().isEmpty());
    CHECK_FALSE(session.modified());
    CHECK(window.recent_images().files().isEmpty());
    CHECK(session.document().history().empty());
    CHECK_FALSE(image->view().display_stretch());

    const auto button = [panel](const char* name) {
        auto* found =
            panel->findChild<QPushButton*>(QStringLiteral("learning_") + QString::fromLatin1(name));
        REQUIRE(found);
        return found;
    };
    auto* next = button("next");
    auto* close = button("close");
    CHECK_FALSE(marker(*close));
    auto* hint = button("hint");
    CHECK_FALSE(next->isEnabled());
    CHECK_FALSE(marker(*next));
    hint->click();
    auto* stretch = window.display_stretch_window();
    REQUIRE(stretch);
    REQUIRE(stretch->target() == image);
    check_mark(*stretch->on_box(), stretch->on_box()->rect());
    stretch->on_box()->click();
    CHECK_FALSE(marker(*stretch->on_box()));
    REQUIRE(next->isEnabled());
    check_mark(*next, next->rect());
    const auto before = image->view().thumbnail(320).render();
    REQUIRE_FALSE(before.isNull());
    // The arc (left of the pair) stands out against the sky in the stretched picture.
    CHECK(qGray(before.pixel(108, 108)) > qGray(before.pixel(40, 108)) + 40);
    next->click();
    CHECK_FALSE(next->isEnabled());
    CHECK_FALSE(marker(*next));
    CHECK(steps->value() == 2);
    check_mark(*stretch->stronger_button(), stretch->stronger_button()->rect());
    stretch->stronger_button()->click();
    CHECK(next->isEnabled());
    check_mark(*stretch->reset_button(), stretch->reset_button()->rect());
    check_mark(*next, next->rect());
    stretch->reset_button()->click();
    REQUIRE(next->isEnabled());
    next->click();
    CHECK_FALSE(next->isEnabled());
    CHECK(session.document().history().empty());
    CHECK(steps->value() == 3);
    check_mark(*stretch->apply_button(), stretch->apply_button()->rect());
    stretch->apply_button()->click();
    REQUIRE(wait_until([&] { return !session.busy() && next->isEnabled(); }));
    check_mark(*next, next->rect());
    REQUIRE(session.document().history_position() == 1);
    CHECK(session.modified());
    CHECK_FALSE(image->view().display_stretch());
    next->click();
    CHECK_FALSE(next->isEnabled());
    auto* undo = window.findChild<QAction*>(QStringLiteral("undo"));
    auto* redo = window.findChild<QAction*>(QStringLiteral("redo"));
    REQUIRE(undo);
    REQUIRE(redo);
    CHECK(steps->value() == 4);
    auto* bar = window.arrangement().tool_bars().front();
    auto* undo_button = bar->widgetForAction(undo);
    auto* redo_button = bar->widgetForAction(redo);
    REQUIRE(undo_button);
    REQUIRE(redo_button);
    check_mark(*undo_button, undo_button->rect());
    undo->trigger();
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history_position() == 0; }));
    CHECK_FALSE(next->isEnabled());
    check_mark(*redo_button, redo_button->rect());
    CHECK_FALSE(marker(*close));
    redo->trigger();
    REQUIRE(wait_until([&] { return !session.busy() && next->isEnabled(); }));
    check_mark(*next, next->rect());
    check_mark(*close, close->rect());
    CHECK(button("next_lesson")->isVisible());
    CHECK(settings.store.value(QStringLiteral("tutorials/nebula/completed")).toBool());
    const bool go_to_next_tutorial = GENERATE(true, false);
    if (go_to_next_tutorial) {
        button("next_lesson")->click();
        REQUIRE(window.active_image_window() != image);
        CHECK(window.image_windows().size() == 2);
        CHECK(steps->value() == 1);
        CHECK_FALSE(button("next_lesson")->isVisible());
        CHECK_FALSE(next->isEnabled());
        REQUIRE(window.process_windows().size() == 1);
        auto* preview = window.process_windows().front()->preview_box();
        check_mark(*preview, preview->rect());
        CHECK(session.document().history_position() == 1);
        CHECK_FALSE(settings.store.value(QStringLiteral("tutorials/preview/completed")).toBool());
        return;
    }
    next->click();
    CHECK_FALSE(marker(*close));
    auto* second = window.active_image_window();
    REQUIRE(second);
    REQUIRE(second != image);
    CHECK_FALSE(next->isEnabled());
    check_mark(*stretch->on_box(), stretch->on_box()->rect());
    second->view().set_display_stretch(true);
    REQUIRE(next->isEnabled());
    next->click();
    check_mark(*next, next->rect());
    check_mark(*close, close->rect());
    auto* share = window.findChild<QAction*>(QStringLiteral("export_image"));
    REQUIRE(share);
    auto* file = qobject_cast<QMenu*>(share->parent());
    REQUIRE(file);
    check_mark(menus, menus.actionGeometry(file->menuAction()));
    {
        ExportDialog dialog(ExportFormat::png, {}, true, QSize(640, 432), &window);
        panel->watch(dialog);
        dialog.show();
        check_mark(*dialog.as_shown_box(), dialog.as_shown_box()->rect());
    }
    check_mark(menus, menus.actionGeometry(file->menuAction()));
    next->click();
    CHECK_FALSE(panel->isVisible());
    CHECK_FALSE(marker(menus));
    CHECK(second->session().document().history().empty());
    CHECK(window.recent_images().files().isEmpty());

    tutorials->trigger();
    CHECK(status(*picker(window), "nebula_status") == QStringLiteral("Completed"));
    control(*picker(window), "choose_nebula")->click();
    CHECK(panel->isVisible());
    CHECK(window.image_windows().size() == 2);
    check_mark(*close, close->rect());
    QTest::mouseClick(close, Qt::LeftButton);
    CHECK_FALSE(panel->isVisible());
    CHECK_FALSE(marker(*close));
    tutorials->trigger();
    control(*picker(window), "choose_nebula")->click();
    button("restart")->click();
    CHECK_FALSE(marker(*close));
    auto* fresh = window.active_image_window();
    REQUIRE(fresh);
    REQUIRE(fresh != second);
    CHECK_FALSE(next->isEnabled());
    check_mark(*stretch->on_box(), stretch->on_box()->rect());
    window.activate(second);
    CHECK_FALSE(marker(*stretch->on_box()));
    CHECK_FALSE(next->isEnabled());
    hint->click();
    CHECK(window.active_image_window() == fresh);
    check_mark(*stretch->on_box(), stretch->on_box()->rect());
    fresh->view().set_display_stretch(true);
    check_mark(*next, next->rect());
    window.activate(second);
    CHECK_FALSE(marker(*next));
    CHECK_FALSE(next->isEnabled());
    hint->click();
    CHECK(window.active_image_window() == fresh);
    check_mark(*next, next->rect());
    fresh->view().set_display_stretch(false);
    check_mark(*stretch->on_box(), stretch->on_box()->rect());
    CHECK_FALSE(next->isEnabled());
    fresh->view().set_display_stretch(true);
    REQUIRE(next->isEnabled());
    next->click();
    button("back")->click();
    CHECK(next->isEnabled());
    // An unrelated process is a real edit but cannot complete the tutorial.
    window.open_entry(test::process("invert"));
    REQUIRE(wait_until([&] {
        return fresh->session().document().history_position() == 1 && !fresh->session().busy();
    }));
    CHECK_FALSE(next->isEnabled());
    undo->trigger();
    REQUIRE(wait_until([&] { return next->isEnabled(); }));
    window.close_image_window(fresh);
    REQUIRE(wait_until([&] { return window.image_windows().size() == 2 && !next->isEnabled(); }));
    CHECK(session.document().history_position() == 1);
    window.arrangement().restore_default();
    CHECK(learn->geometry().bottom() < tools->geometry().top());
}

TEST_CASE("learning panel: the picker counts only current tutorials across restarts",
          "[app][learning]") {
    QThreadPool pool;
    test::TestSettings settings(QStringLiteral("saved-tutorials"));
    settings.store.setValue(QStringLiteral("tutorials/snapshots/completed"), true);
    settings.store.setValue(QStringLiteral("tutorials/preview/completed"), true);
    settings.store.sync();
    QSettings store(settings.store.fileName(), QSettings::IniFormat);
    Settings preferences(store, settings.history_folder);
    MainWindow reopened(pool, preferences);
    reopened.show();
    auto* tutorials = reopened.findChild<QAction*>(QStringLiteral("tutorials"));
    REQUIRE(tutorials);
    tutorials->trigger();
    auto* choice = picker(reopened);
    CHECK(status(*choice, "nebula_status") == QStringLiteral("Not completed"));
    CHECK(status(*choice, "tutorial_count") == QStringLiteral("1 of 8 completed"));
    CHECK(status(*choice, "preview_status") == QStringLiteral("Completed"));
    CHECK(control(*choice, "choose_preview")->text() == QStringLiteral("Repeat"));
    choice->reject();
    CHECK(reopened.image_windows().empty());
    CHECK_FALSE(reopened.findChild<LearningPanel*>());
}

TEST_CASE("learning panel: navigate, use the edge buttons and rename a copy", "[app][learning]") {
    QThreadPool pool;
    test::TestSettings settings(QStringLiteral("navigation-lessons"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* tutorials = window.findChild<QAction*>(QStringLiteral("tutorials"));
    REQUIRE(tutorials);
    tutorials->trigger();
    auto* start = control(*picker(window), "choose_navigation");
    CHECK(start->isDefault());
    start->click();
    auto* panel = window.findChild<LearningPanel*>();
    REQUIRE(panel);
    auto* next = control(*panel, "learning_next");
    auto* following = control(*panel, "learning_next_lesson");
    auto* close = control(*panel, "learning_close");
    auto* field = window.active_image_window();
    REQUIRE(field);
    auto& view = field->view();
    check_mark(view, view.rect());
    CHECK_FALSE(next->isEnabled());
    CHECK_FALSE(control(*panel, "learning_hint")->isVisible());
    const auto wheel = [&view](int steps) {
        const auto centre = view.rect().center();
        QWheelEvent event(centre, view.mapToGlobal(centre), {}, QPoint(0, 120 * steps),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&view, &event);
    };
    wheel(2);
    REQUIRE(next->isEnabled());
    check_mark(*next, next->rect());
    next->click();
    // A zoom also changes the origin. Only dragging counts for this step.
    wheel(-2);
    CHECK_FALSE(next->isEnabled());
    wheel(2);
    CHECK_FALSE(next->isEnabled());
    check_mark(view, view.rect());
    const auto centre = view.rect().center();
    const auto to = centre + QPoint(24, 0);
    const auto origin = view.origin();
    QTest::mousePress(&view, Qt::MiddleButton, Qt::NoModifier, centre);
    QTest::mouseMove(&view, to);
    QTest::mouseRelease(&view, Qt::MiddleButton, Qt::NoModifier, to);
    CHECK(view.origin().x() < origin.x());
    REQUIRE(next->isEnabled());
    next->click();
    CHECK_FALSE(next->isEnabled());
    wheel(-2);
    REQUIRE(following->isVisible());
    check_mark(*close, close->rect());
    CHECK(field->session().document().history().empty());
    following->click();

    auto* image = window.active_image_window();
    REQUIRE(image);
    REQUIRE(image != field);
    auto& strip = image->strip();
    // Both an unrelated button and a matching view obtained outside the strip leave
    // the requested button marked.
    strip.button(ViewCommand::actual_pixels)->click();
    image->zoom_to_fit();
    CHECK_FALSE(next->isEnabled());
    for (auto command : {ViewCommand::zoom_to_fit, ViewCommand::actual_pixels,
                         ViewCommand::fit_window_to_image, ViewCommand::zoom_to_whole_ratio_fit}) {
        auto* button = strip.button(command);
        check_mark(*button, button->rect());
        CHECK_FALSE(next->isEnabled());
        QTest::mouseClick(button, Qt::LeftButton);
        REQUIRE(next->isEnabled());
        check_mark(*next, next->rect());
        next->click();
    }
    CHECK(image->view().fit() == ImageView::Fit::whole_ratio);
    CHECK_FALSE(following->isVisible());
    CHECK_FALSE(next->isEnabled());
    const auto original = image->session().name();
    auto& tab = strip.tab();
    check_mark(tab, tab.rect());
    window.duplicate_image(field);
    CHECK_FALSE(next->isEnabled());
    control(*panel, "learning_hint")->click();
    REQUIRE(window.active_image_window() == image);
    CHECK_FALSE(next->isEnabled());
    check_mark(tab, tab.rect());
    const auto point = tab.rect().center();
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, tab.mapToGlobal(point));
    QApplication::sendEvent(&tab, &event);
    auto* menu = image->findChild<QMenu*>(QStringLiteral("image_name_menu"));
    REQUIRE(menu);
    auto* duplicate = menu->findChild<QAction*>(QStringLiteral("duplicate_image"));
    REQUIRE(duplicate);
    check_mark(*menu, menu->actionGeometry(duplicate));
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                      menu->actionGeometry(duplicate).center());
    auto* copy = window.active_image_window();
    REQUIRE(copy);
    REQUIRE(copy != image);
    REQUIRE(next->isEnabled());
    next->click();
    CHECK_FALSE(next->isEnabled());
    auto& copy_tab = copy->strip().tab();
    check_mark(copy_tab, copy_tab.rect());
    QTest::mouseDClick(&copy_tab, Qt::LeftButton);
    REQUIRE(copy->rename_field());
    check_mark(*copy->rename_field(), copy->rename_field()->rect());
    QTest::keyClick(copy->rename_field(), Qt::Key_Escape);
    CHECK_FALSE(next->isEnabled());
    check_mark(copy_tab, copy_tab.rect());
    QTest::mouseDClick(&copy_tab, Qt::LeftButton);
    REQUIRE(copy->rename_field());
    copy->rename_field()->setText(original);
    QTest::keyClick(copy->rename_field(), Qt::Key_Return);
    CHECK_FALSE(next->isEnabled());
    REQUIRE(copy->rename_field());
    copy->rename_field()->setText(QStringLiteral("Test nebula"));
    QTest::keyClick(copy->rename_field(), Qt::Key_Return);
    CHECK(copy->session().name() == QStringLiteral("Test nebula"));
    CHECK(image->session().name() == original);
    check_mark(*close, close->rect());
    CHECK(copy->session().document().history().empty());
    CHECK(image->session().document().history().empty());
    REQUIRE(following->isVisible());
    following->click();
    REQUIRE(window.active_image_window() != image);
    tutorials->trigger();
    auto* choice = picker(window);
    CHECK(status(*choice, "tutorial_count") == QStringLiteral("2 of 8 completed"));
    CHECK(status(*choice, "navigation_status") == QStringLiteral("Completed"));
    CHECK(status(*choice, "image_strip_status") == QStringLiteral("Completed"));
    CHECK(status(*choice, "nebula_status") == QStringLiteral("In progress"));
    choice->reject();
}

TEST_CASE("learning panel: stack practice frames without changing the saved arrangement",
          "[app][learning]") {
    QThreadPool pool;
    QTranslator translator;
    const bool german = GENERATE(false, true);
    if (german) {
        REQUIRE(translator.load(QStringLiteral(":/translations/starbench_de")));
        REQUIRE(QCoreApplication::installTranslator(&translator));
    }
    test::TestSettings settings(QStringLiteral("stack-lesson"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    const auto key = QStringLiteral("preprocessing/arrangement");
    settings.store.setValue(key, QStringLiteral("sentinel"));
    auto* tutorials = window.findChild<QAction*>(QStringLiteral("tutorials"));
    REQUIRE(tutorials);
    tutorials->trigger();
    control(*picker(window), "choose_stacking")->click();
    auto* panel = window.findChild<LearningPanel*>();
    REQUIRE(panel);
    auto* single = window.active_image_window();
    REQUIRE(single);
    auto* next = control(*panel, "learning_next");
    auto* hint = control(*panel, "learning_hint");
    check_mark(*hint, hint->rect());
    hint->click();
    QPointer<PipelineWindow> tool =
        window.findChild<PipelineWindow*>(QStringLiteral("practice_preprocessing"));
    REQUIRE(tool);
    CHECK_FALSE(window.preprocessing_window());
    REQUIRE(wait_until([&] { return !tool->reading(); }));
    SECTION("Closing without a run leaves the exercise ready for a fresh attempt") {
        control(*tool, "stack_next")->click();
        tool->close();
        REQUIRE(wait_until([&] { return !tool && hint->isVisible(); }));
        CHECK_FALSE(next->isEnabled());
        CHECK_FALSE(settings.store.value(QStringLiteral("tutorials/stacking/completed")).toBool());
        check_mark(*hint, hint->rect());
    }
    SECTION("The guided run calibrates, aligns and integrates") {
        CHECK(tool->folder_field()->isReadOnly());
        REQUIRE(tool->frames().size() == 14);
        auto* frame_next = control(*tool, "stack_next");
        auto* back = control(*tool, "stack_back");
        auto* title = tool->findChild<SteadyText*>(QStringLiteral("stack_title"));
        auto* description = tool->findChild<SteadyText*>(QStringLiteral("stack_instructions"));
        auto* picture = tool->findChild<QLabel*>(QStringLiteral("stack_picture"));
        REQUIRE(title);
        REQUIRE(description);
        REQUIRE(picture);
        CHECK_FALSE(back->isEnabled());
        CHECK(frame_next->text() == (german ? QStringLiteral("Weiter") : QStringLiteral("Next")));
        const auto check_text = [&] {
            QCoreApplication::processEvents();
            INFO(title->text().toStdString());
            CHECK_FALSE(title->cut());
            CHECK_FALSE(description->cut());
        };
        const auto first = title->text();
        frame_next->click();
        back->click();
        CHECK(title->text() == first);
        QImage previous;
        for (const auto& kind : {"Lights", "Darks", "Bias", "Flats"}) {
            check_mark(*frame_next, frame_next->rect());
            CHECK(title->text().contains(QString::fromLatin1(kind)));
            CHECK_FALSE(description->text().isEmpty());
            check_text();
            REQUIRE(picture->isVisible());
            const auto shown = picture->pixmap(Qt::ReturnByValue).toImage();
            CHECK_FALSE(shown.isNull());
            CHECK(shown != previous);
            previous = shown;
            CHECK_FALSE(tool->run_button()->isVisible());
            frame_next->click();
        }
        CHECK_FALSE(picture->isVisible());
        CHECK_FALSE(frame_next->isVisible());
        CHECK_FALSE(next->isEnabled());
        CHECK_FALSE(tool->run_button()->isVisible());
        auto* rail = tool->rail();
        using Page = PipelineWindow::Page;
        for (auto page : {Page::masters, Page::calibration, Page::star_alignment, Page::integration,
                          Page::check}) {
            check_text();
            REQUIRE(wait_until([&] { return marker(*rail->viewport()) != nullptr; }));
            const auto centre = marker(*rail->viewport())->geometry().center();
            QTest::mouseClick(rail->viewport(), Qt::LeftButton, Qt::NoModifier, centre);
            REQUIRE(tool->page() == page);
            if (page == Page::calibration) {
                back->click();
                REQUIRE(tool->page() == Page::masters);
                tool->show_page(page);
            }
        }
        check_text();
        check_mark(*tool->run_button(), tool->run_button()->rect());
        REQUIRE(tool->run_button()->isEnabled());
        tool->run_button()->click();
        REQUIRE(wait_until([&] { return !tool->running(); }, std::chrono::seconds(120)));
        INFO(tool->report().toStdString());
        using Step = ::starbench::preprocessing::StepKind;
        using Kind = ::starbench::preprocessing::FrameKind;
        const auto& steps = tool->run_plan().steps;
        const auto step = [&](Step kind, Kind frames = Kind::light) -> const auto& {
            const auto match = std::ranges::find_if(steps, [=](const auto& part) {
                return part.kind == kind && (kind != Step::master || part.frames_kind == frames);
            });
            REQUIRE(match != steps.end());
            CHECK(match->inputs.size() == (kind == Step::master ? 3U : 5U));
            return *match;
        };
        const auto& bias = step(Step::master, Kind::bias);
        const auto& dark = step(Step::master, Kind::dark);
        const auto& flat = step(Step::master, Kind::flat);
        CHECK(flat.combination.subtract == bias.output);
        CHECK_FALSE(dark.combination.subtract);
        const auto& calibration = step(Step::calibration).calibration;
        CHECK(calibration.master_dark == dark.output);
        CHECK(calibration.master_flat == flat.output);
        CHECK(step(Step::registration).inputs.size() == step(Step::integration).inputs.size());
        const Image response = load_image(flat.output);
        CHECK(response.at(10, 10) < response.at(320, 216));
        CHECK(response.at(467, 112) < response.at(467, 320));
        REQUIRE(tool->results().size() == 1);
        check_text();
        const auto file = tool->results().front();
        auto* open = control(*tool, "open_results");
        check_mark(*open, open->rect());
        CHECK_FALSE(next->isEnabled());
        open->click();
        REQUIRE(wait_until([&] { return !tool; }));
        CHECK_FALSE(QFileInfo::exists(file));
        REQUIRE(window.active_image_window() != single);
        CHECK(window.active_image_window()->session().file_path().isEmpty());
        CHECK(window.active_image_window()->view().display_stretch());
        CHECK(window.recent_images().files().isEmpty());
        CHECK(settings.store.value(key).toString() == QStringLiteral("sentinel"));
        CHECK(settings.store.value(QStringLiteral("tutorials/stacking/completed")).toBool());
        CHECK(next->isEnabled());
        CHECK_FALSE(control(*panel, "learning_next_lesson")->isVisible());
    }
}

TEST_CASE("learning panel: preview, layers, masks and histogram use the actual controls",
          "[app][learning]") {
    QThreadPool pool;
    test::TestSettings settings(QStringLiteral("basic-lessons"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    window.menuBar()->setNativeMenuBar(false);
    auto* tutorials = window.findChild<QAction*>(QStringLiteral("tutorials"));
    REQUIRE(tutorials);
    tutorials->trigger();
    auto* choice = picker(window);
    CHECK(status(*choice, "tutorial_count") == QStringLiteral("0 of 8 completed"));
    control(*choice, "choose_preview")->click();
    auto* panel = window.findChild<LearningPanel*>();
    REQUIRE(panel);
    auto* next = control(*panel, "learning_next");
    auto* close = control(*panel, "learning_close");
    auto* following = control(*panel, "learning_next_lesson");
    const auto proceed = [&] {
        REQUIRE(wait_until([&] { return next->isEnabled(); }));
        check_mark(*next, next->rect());
        next->click();
    };
    const auto next_lesson = [&] {
        REQUIRE(wait_until([&] { return following->isVisible(); }));
        check_mark(*close, close->rect());
        auto* before = window.active_image_window();
        following->click();
        REQUIRE(window.active_image_window() != before);
        CHECK_FALSE(following->isVisible());
        CHECK_FALSE(next->isEnabled());
    };
    REQUIRE(window.process_windows().size() == 1);
    auto* tool = window.process_windows().front();
    auto& preview = window.active_image_window()->session();
    REQUIRE(tool->target() == &preview);
    CHECK(tool->pinned());
    auto* box = tool->preview_box();
    check_mark(*box, box->rect());
    box->click();
    proceed();
    auto* field = tool->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"));
    REQUIRE(field);
    check_mark(*field, field->rect());
    field->setValue(0.7);
    CHECK_FALSE(next->isEnabled());
    field->setValue(0.35);
    proceed();
    box->click();
    proceed();
    CHECK(preview.document().history().empty());
    box->click();
    REQUIRE(wait_until([&] { return preview.shown().preview_result && !preview.preview_busy(); }));
    check_mark(*tool->apply_button(), tool->apply_button()->rect());
    tool->apply_button()->click();
    next_lesson();
    CHECK(preview.document().history_position() == 1);

    auto& layers = window.layers_panel();
    auto& stack = window.active_image_window()->session();
    const auto trigger = [&](const char* command) {
        auto* action = layers.actions().action(QString::fromLatin1(command));
        REQUIRE(action);
        REQUIRE(action->isEnabled());
        action->trigger();
        REQUIRE(wait_until([&] { return !window.active_image_window()->session().busy(); }));
    };
    auto* menu = window.layer_menu();
    check_mark(*window.menuBar(), window.menuBar()->actionGeometry(menu->menuAction()));
    menu->popup(window.mapToGlobal(QPoint(0, window.menuBar()->height())));
    check_mark(*menu,
               menu->actionGeometry(layers.actions().action(QStringLiteral("duplicate_layer"))));
    menu->hide();
    trigger("duplicate_layer");
    proceed();
    auto* blend = layers.blend_box();
    check_mark(*blend, blend->rect());
    const int screen = blend->findData(static_cast<int>(BlendMode::screen));
    REQUIRE(screen >= 0);
    blend->setCurrentIndex(screen);
    blend->activated(screen);
    proceed();
    check_mark(*layers.opacity_box(), layers.opacity_box()->rect());
    layers.opacity_box()->setValue(50);
    proceed();
    trigger("hide_layer");
    CHECK_FALSE(stack.document().layer_at(1).visible());
    proceed();
    trigger("hide_layer");
    REQUIRE(stack.document().layer_at(1).visible());
    CHECK(stack.document().layer_at(1).opacity() == 0.5);
    next_lesson();

    auto* mask_image = window.active_image_window();
    auto& masks = mask_image->session();
    CHECK(masks.document().history().empty());
    REQUIRE(masks.document().selection());
    CHECK(masks.document().selection()->enabled());
    auto* progress = panel->findChild<QProgressBar*>();
    REQUIRE(progress);
    CHECK(progress->maximum() == 10);
    auto& selection = window.selection_menu();
    const auto select_command = [&](const char* name) {
        auto* action = selection.action(QString::fromLatin1(name));
        REQUIRE(action);
        REQUIRE(action->isEnabled());
        auto* popup = selection.menu();
        check_mark(*window.menuBar(), window.menuBar()->actionGeometry(popup->menuAction()));
        control(*panel, "learning_hint")->click();
        REQUIRE(popup->isVisible());
        check_mark(*popup, popup->actionGeometry(action));
        QTest::mouseClick(popup, Qt::LeftButton, Qt::NoModifier,
                          popup->actionGeometry(action).center());
        REQUIRE(wait_until([&] { return !masks.busy(); }));
    };
    CHECK(mask_image->view().overlay_in_use() == SelectionOverlay::tint);
    CHECK(mask_image->view().selection_tint() == QColor::fromRgb(selection_tint_choices[0].colour));
    CHECK(window.selection_menu().action(QStringLiteral("overlay_tint"))->isChecked());
    // The tint first shows the prepared selection and later the independent layer mask.
    const auto tinted = [mask_image](QPointF pixel) {
        auto& view = mask_image->view();
        const auto point = ((pixel - view.origin()) * view.scale()).toPoint();
        const auto frame = view.converted();
        REQUIRE(frame.rect().contains(point));
        const auto colour = frame.pixelColor(point);
        return colour.red() > colour.green();
    };
    CHECK(tinted({32, 32}));
    CHECK_FALSE(tinted({232, 216}));
    REQUIRE(masks.document().layer_count() == 1);
    const auto sky = masks.image();
    selection.set_overlay(SelectionOverlay::hidden);
    select_command("overlay_tint");
    CHECK_FALSE(next->isEnabled());
    trigger("duplicate_layer");
    REQUIRE(masks.document().layer_count() == 2);
    proceed();
    REQUIRE(masks.set_active_layer(panel, masks.document().layer_at(0).id()));
    check_mark(*layers.list(), layers.list()->rect());
    CHECK_FALSE(next->isEnabled());
    REQUIRE(masks.set_active_layer(panel, masks.document().layer_at(1).id()));
    trigger("add_mask_showing_all");
    CHECK_FALSE(next->isEnabled());
    REQUIRE(masks.document().selection());
    const auto before_mask = masks.document().history_position();
    trigger("add_mask_from_selection");
    CHECK(masks.document().history_position() == before_mask + 1);
    CHECK_FALSE(masks.document().selection());
    CHECK_FALSE(selection.action(QStringLiteral("clear_selection"))->isEnabled());
    CHECK_FALSE(layers.actions().action(QStringLiteral("add_mask_from_selection"))->isEnabled());
    CHECK(masks.image()->at(0, 0) == sky->at(0, 0));
    CHECK_FALSE(masks.document().layer_at(0).mask());
    CHECK(masks.image()->at(232, 216) == sky->at(232, 216));
    CHECK_FALSE(masks.document().mask_selected());
    CHECK(mask_image->view().selection_mark_text().contains(QStringLiteral("Mask of")));
    CHECK(tinted({32, 32}));
    CHECK_FALSE(tinted({232, 216}));
    REQUIRE(next->isEnabled());
    window.undo_action()->trigger();
    REQUIRE(wait_until([&] { return !masks.busy() && masks.document().selection(); }));
    CHECK(masks.document().history_position() == before_mask);
    REQUIRE(masks.document().layer_at(1).mask());
    CHECK(masks.document().layer_at(1).mask()->at(0, 0) == 1.0F);
    CHECK(tinted({32, 32}));
    CHECK_FALSE(next->isEnabled());
    window.redo_action()->trigger();
    REQUIRE(wait_until([&] { return !masks.busy() && !masks.document().selection(); }));
    CHECK(tinted({32, 32}));
    CHECK_FALSE(masks.document().mask_selected());
    proceed();
    REQUIRE(wait_until([&] { return window.process_windows().size() == 1; }));
    auto* stretch_copy = window.process_windows().front();
    REQUIRE(stretch_copy->target() == &masks);
    REQUIRE_FALSE(stretch_copy->all_layers());
    auto* preview_copy = stretch_copy->preview_box();
    check_mark(*preview_copy, preview_copy->rect());
    // Neither the mask itself nor the original layer should be the process target.
    trigger("act_on_mask");
    check_mark(*layers.list(), layers.list()->rect());
    CHECK_FALSE(next->isEnabled());
    trigger("act_on_mask");
    check_mark(*preview_copy, preview_copy->rect());
    preview_copy->click();
    REQUIRE(wait_until([&] { return next->isEnabled(); }));
    CHECK(masks.document().history_position() == before_mask + 1);
    CHECK(masks.shown().image->at(232, 216) > sky->at(232, 216));
    CHECK(masks.shown().image->at(0, 0) == sky->at(0, 0));
    CHECK(tinted({32, 32}));
    CHECK_FALSE(tinted({232, 216}));
    proceed();
    check_mark(*stretch_copy->apply_button(), stretch_copy->apply_button()->rect());
    stretch_copy->apply_button()->click();
    REQUIRE(wait_until([&] { return !masks.busy() && next->isEnabled(); }));
    CHECK(masks.document().history_position() == before_mask + 2);
    const auto bright = masks.document().layer_at(1).pixels();
    REQUIRE(bright);
    CHECK(bright->at(0, 0) > sky->at(0, 0));
    CHECK(masks.document().layer_at(0).pixels()->at(0, 0) == sky->at(0, 0));
    CHECK(masks.image()->at(0, 0) == sky->at(0, 0));
    CHECK(masks.image()->at(232, 216) == bright->at(232, 216));
    proceed();
    REQUIRE(wait_until([&] { return window.process_windows().empty(); }));
    CHECK(tinted({32, 32}));
    CHECK_FALSE(masks.document().mask_selected());
    const auto history_size = masks.document().history_position();
    trigger("hide_mask");
    CHECK(selection.overlay() == SelectionOverlay::tint);
    CHECK_FALSE(tinted({32, 32}));
    CHECK(masks.document().layer_at(1).mask_enabled());
    CHECK(masks.image()->at(0, 0) == sky->at(0, 0));
    proceed();
    trigger("disable_mask");
    CHECK_FALSE(masks.document().layer_at(1).mask_enabled());
    CHECK(masks.image()->at(0, 0) == bright->at(0, 0));
    proceed();
    trigger("disable_mask");
    CHECK(masks.image()->at(0, 0) == sky->at(0, 0));
    CHECK_FALSE(tinted({32, 32}));
    proceed();
    CHECK_FALSE(next->isEnabled());
    trigger("hide_mask");
    CHECK(tinted({32, 32}));
    CHECK_FALSE(masks.document().mask_selected());
    CHECK_FALSE(masks.document().selection());
    CHECK(masks.document().history_position() == history_size);
    proceed();
    CHECK_FALSE(next->isEnabled());
    trigger("act_on_mask");
    REQUIRE(masks.document().mask_selected());
    CHECK(mask_image->view().overlay_in_use() == SelectionOverlay::tint);
    CHECK(tinted({32, 32}));
    proceed();
    CHECK_FALSE(following->isVisible());
    trigger("invert_mask");
    CHECK(masks.shown().mask == masks.document().layer_at(1).mask());
    CHECK_FALSE(tinted({32, 32}));
    CHECK(tinted({232, 216}));
    CHECK(masks.image()->at(0, 0) == bright->at(0, 0));
    CHECK(masks.image()->at(232, 216) < bright->at(232, 216));
    next_lesson();

    auto* histogram_image = window.active_image_window();
    auto& histogram = histogram_image->session();
    const auto original = histogram.image();
    auto* stretch = window.display_stretch_window();
    REQUIRE(stretch);
    auto* black = stretch->findChild<QDoubleSpinBox*>(QStringLiteral("display_stretch_black"));
    auto* middle = stretch->findChild<QDoubleSpinBox*>(QStringLiteral("display_stretch_midtone"));
    REQUIRE(black);
    REQUIRE(middle);
    check_mark(*black, black->rect());
    window.activate(mask_image);
    CHECK_FALSE(marker(*black));
    control(*panel, "learning_hint")->click();
    REQUIRE(window.active_image_window() == histogram_image);
    check_mark(*black, black->rect());
    auto* feedback = panel->findChild<QLabel*>(QStringLiteral("learning_feedback"));
    REQUIRE(feedback);
    black->setValue(0.3);
    proceed();
    const auto clipped = feedback->text();
    CHECK(clipped.contains(QStringLiteral("%")));
    black->setValue(0.05);
    CHECK(feedback->text() != clipped);
    proceed();
    check_mark(*middle, middle->rect());
    middle->setValue(0.35);
    proceed();
    check_mark(*stretch->on_box(), stretch->on_box()->rect());
    stretch->on_box()->click();
    check_mark(*close, close->rect());
    CHECK(following->isVisible());
    proceed();
    CHECK_FALSE(panel->isVisible());
    CHECK(histogram.image() == original);
    CHECK_FALSE(histogram.modified());
    tutorials->trigger();
    choice = picker(window);
    CHECK(status(*choice, "tutorial_count") == QStringLiteral("4 of 8 completed"));
    for (const auto* name : {"preview_status", "layers_status", "masks_status", "histogram_status"})
        CHECK(status(*choice, name) == QStringLiteral("Completed"));
    CHECK(status(*choice, "nebula_status") == QStringLiteral("Not completed"));
    choice->reject();
}

} // namespace
} // namespace starbench::app
