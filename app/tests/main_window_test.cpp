// SPDX-License-Identifier: GPL-3.0-or-later

// The main window: menus generated from the engine, opening and saving through the program's
// code paths, the target of process windows, and the console with the further lines of a
// message under its first.

#include "app_test_support.h"
#include "compute_devices.h"
#include "direct_processes.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "panel_dock.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_window.h"
#include "small_widgets.h"
#include "stretch_editor.h"
#include "target_line.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/gpu.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/project_file.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QFile>
#include <QGuiApplication>
#include <QLabel>
#include <QLayout>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStatusBar>
#include <QStyle>
#include <QTest>
#include <QTextBlock>
#include <QTextEdit>
#include <QTextLayout>
#include <QThreadPool>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <string>

using starbench::Image;
using starbench::app::FloatingProcessWindow;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::to_qstring;
using starbench::app::test::bottom_on_desktop;
using starbench::app::test::fitted_height;
using starbench::app::test::ScreenRoom;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// In Qt's form, with '/' also on Windows, as the program gives paths.
QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.generic_string());
}

/// Opens the files and waits until all are open or have failed.
void open_and_wait(MainWindow& window, const QStringList& files) {
    window.open_files(files);
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
}

/// A low screen, on which the hyperbolic stretch window with its Points open does not fit and
/// the settings of a window with every section open scroll.
const QRect small_screen(0, 0, 1366, 564);

/// The floating window of a process window; fails the test while it is minimised.
FloatingProcessWindow& floating_of(MainWindow& window, const QWidget* contents) {
    FloatingProcessWindow* floating = window.floating_window_of(contents);
    REQUIRE(floating != nullptr);
    return *floating;
}

/// Gives the floating window an event of the pointer at a point of the desktop, as the system
/// gives it to the window before its widgets get it; whether the window took it.
bool window_mouse(FloatingProcessWindow& floating, QEvent::Type type, QPoint global,
                  Qt::MouseButton button, Qt::MouseButtons buttons) {
    QWindow* handle = floating.windowHandle();
    REQUIRE(handle != nullptr);
    QMouseEvent event(type, QPointF(global - floating.pos()), QPointF(global), button, buttons,
                      Qt::NoModifier);
    return QApplication::sendEvent(handle, &event);
}

QStringList action_texts(const QMenu& menu) {
    QStringList texts;
    for (const QAction* action : menu.actions()) {
        if (!action->isSeparator()) {
            texts << action->text();
        }
    }
    return texts;
}

} // namespace

TEST_CASE("main window: the Process menu lists all processes by name and those used last",
          "[app][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("menu-lists"));
    MainWindow window(pool, settings.settings);
    const QList<QAction*> process_actions = window.process_menu()->actions();
    REQUIRE(process_actions.size() > 4);
    QMenu* recent = process_actions[1]->menu();
    QMenu* all = process_actions[2]->menu();
    REQUIRE(recent != nullptr);
    REQUIRE(all != nullptr);
    // An entry of the list opens its process, which is then the one used last.
    QAction* crop_by_name = all->findChild<QAction*>(QStringLiteral("all_crop"));
    REQUIRE(crop_by_name != nullptr);
    crop_by_name->trigger();
    QApplication::processEvents();
    emit recent->aboutToShow();
    REQUIRE(recent->actions().size() == 1);
    CHECK(recent->actions()[0]->objectName() == QStringLiteral("recent_crop"));
    CHECK(recent->actions()[0]->isEnabled());
    REQUIRE(window.process_windows().size() == 1);
}

TEST_CASE("main window: the Process and Device menus are generated", "[app][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("menus"));
    MainWindow window(pool, settings.settings);
    // The processes and the commands on channels in the groups of the tool panel, in its order
    // and under its names, each group a submenu, also a group of one process; the entries are
    // labelled and explained as the processes and commands are, and are all enabled.
    QStringList groups;
    std::vector<starbench::app::CatalogueEntry> in_menu;
    // The menu starts with the search of the tool panel, the same action as in the View menu.
    const QList<QAction*> process_actions = window.process_menu()->actions();
    REQUIRE(process_actions.size() > 2);
    CHECK(process_actions[0]->objectName() == QStringLiteral("find_process"));
    CHECK(process_actions[0]->shortcut() == QKeySequence(QKeySequence::Find));
    CHECK(process_actions[0] == window.findChild<QAction*>(QStringLiteral("find_process")));
    // Then those used last, none yet, and all of them in one list by name.
    REQUIRE(process_actions.size() > 4);
    QMenu* recent = process_actions[1]->menu();
    REQUIRE(recent != nullptr);
    CHECK(recent->objectName() == QStringLiteral("recent_processes"));
    emit recent->aboutToShow();
    REQUIRE(recent->actions().size() == 1);
    CHECK_FALSE(recent->actions()[0]->isEnabled());
    QMenu* all = process_actions[2]->menu();
    REQUIRE(all != nullptr);
    CHECK(all->objectName() == QStringLiteral("all_processes"));
    // A process served by another's window (Gradient Removal by Reference) is listed as that.
    const auto served = static_cast<std::size_t>(std::count_if(
        starbench::all_processes().begin(), starbench::all_processes().end(),
        [](const starbench::Process* process) {
            return starbench::app::window_process(process->declaration().identifier) !=
                   process->declaration().identifier;
        }));
    CHECK(served == 1);
    CHECK(static_cast<std::size_t>(all->actions().size()) ==
          starbench::all_processes().size() + starbench::app::catalogue_commands().size() - served);
    for (qsizetype i = 1; i < all->actions().size(); ++i) {
        CHECK(all->actions()[i - 1]->text().compare(all->actions()[i]->text(),
                                                    Qt::CaseInsensitive) <= 0);
    }
    // Then the groups. The user's scripts have a menu of their own (script_processes.h), not
    // one inside this menu.
    CHECK(process_actions[3]->isSeparator());
    CHECK(window.process_menu()->findChild<QMenu*>(QStringLiteral("script_menu")) == nullptr);
    const QList<QAction*> bar = window.menuBar()->actions();
    const qsizetype process_place = bar.indexOf(window.process_menu()->menuAction());
    REQUIRE(process_place >= 0);
    REQUIRE(process_place + 1 < bar.size());
    REQUIRE(bar[process_place + 1]->menu() != nullptr);
    CHECK(bar[process_place + 1]->menu()->objectName() == QStringLiteral("script_menu"));
    CHECK(bar[process_place + 1]->menu()->findChild<QAction*>(
              QStringLiteral("open_script_folder")) != nullptr);
    for (const QAction* group : process_actions.mid(4)) {
        REQUIRE(group->menu() != nullptr);
        groups << group->text();
        for (const QAction* action : group->menu()->actions()) {
            const QByteArray identifier = action->objectName().toUtf8();
            const starbench::app::CatalogueEntry entry =
                starbench::app::find_entry(std::string_view(
                    identifier.constData(), static_cast<std::size_t>(identifier.size())));
            REQUIRE(entry);
            CHECK(action->text() == entry.label());
            // A process applied at once needs an image (direct_processes.h); its tip also says
            // what it acts on.
            const bool at_once = entry.process() != nullptr &&
                                 starbench::app::applies_at_once(entry.process()->declaration());
            CHECK(action->statusTip().startsWith(entry.summary()));
            CHECK((action->statusTip() == entry.summary()) == !at_once);
            CHECK(action->isEnabled() == !at_once);
            in_menu.push_back(entry);
        }
    }
    // Without entries used last, the tool panel lists only the groups.
    CHECK(groups == window.tool_panel().group_titles());
    CHECK(in_menu == window.tool_panel().listed());
    CHECK(in_menu.size() ==
          starbench::all_processes().size() + starbench::app::catalogue_commands().size() - served);
    CHECK(groups.indexOf(QStringLiteral("Channels")) ==
          groups.indexOf(QStringLiteral("Background")) + 1);
    // Choosing an entry opens the process.
    QAction* crop = window.process_menu()->findChild<QAction*>(QStringLiteral("crop"));
    REQUIRE(crop != nullptr);
    crop->trigger();
    REQUIRE(window.process_windows().size() == 1);
    CHECK(window.process_windows().front()->process().declaration().identifier == "crop");

    const QStringList devices = action_texts(*window.device_menu());
    REQUIRE_FALSE(devices.isEmpty());
    CHECK(devices.front().startsWith(QStringLiteral("CPU (")));
    const starbench::GpuDeviceList& list = window.devices().devices();
    const bool offered =
        std::any_of(list.devices.begin(), list.devices.end(), starbench::app::offered_device);
    if (list.devices.empty()) {
        CHECK(devices.contains(QStringLiteral("No GPU device: ") + to_qstring(list.problem)));
    } else {
        // With only a software driver the menu looks as without a GPU device.
        CHECK(std::any_of(devices.begin(), devices.end(), [](const QString& text) {
                  return text.startsWith(QStringLiteral("No GPU device: "));
              }) == !offered);
        for (const auto& device : list.devices) {
            INFO("device " << device.name);
            bool listed = false;
            for (const QString& text : devices) {
                if (text.startsWith(to_qstring(device.name))) {
                    listed = true;
                    CHECK(text.contains(QStringLiteral("automatic choice")) ==
                          (list.automatic_choice == device.index));
                }
            }
            // A software driver is not offered: no entry names it.
            CHECK(listed == starbench::app::offered_device(device));
        }
    }

    // Choosing a device in the menu changes where steps run.
    if (!list.devices.empty() && starbench::app::offered_device(list.devices.front())) {
        auto* gpu = window.device_menu()->findChild<QAction*>(QStringLiteral("device_gpu_0"));
        REQUIRE(gpu != nullptr);
        gpu->trigger();
        CHECK(window.devices().current().gpu_index == std::size_t{0});
        window.device_menu()->findChild<QAction*>(QStringLiteral("device_cpu"))->trigger();
        CHECK_FALSE(window.devices().current().gpu_index.has_value());
    }
}

TEST_CASE("main window: concurrent opens share one progress bar", "[app][main_window]") {
    const auto directory = starbench::test::fresh_directory("app_open_progress");
    const auto path = directory / "input.fits";
    starbench::save_image(starbench::app::test::linear_image(12, 8, 3), path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("open-progress"));
    MainWindow window(pool, settings.settings);
    window.open_files({file_name(path), file_name(path)});
    window.open_files({file_name(directory / "missing.fits")});
    const auto bars = window.findChildren<QProgressBar*>(QStringLiteral("open_progress"));
    REQUIRE(bars.size() == 1);
    const QPointer<QProgressBar> bar(bars.front());
    CHECK(bar->maximum() == 3);
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    CHECK((!bar || bar->isHidden()));
}

TEST_CASE("main window: open, show, save and open again", "[app][main_window]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_open_save");
    const Image image = starbench::app::test::linear_image(90, 60, 3);
    starbench::save_image(image, directory / "input.fits");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("open-save"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    QSignalSpy opened(&window, &MainWindow::image_opened);
    open_and_wait(window, {file_name(directory / "input.fits")});
    REQUIRE(opened.count() == 1);
    ImageWindow* image_window = window.active_image_window();
    REQUIRE(image_window != nullptr);
    CHECK(image_window->windowTitle() == QStringLiteral("input[*]"));
    CHECK(starbench::test::identical(*image_window->session().image(),
                                     starbench::load_image(directory / "input.fits")));
    // Smaller than the workspace: whole, at 1:1, the largest whole ratio, which the view keeps
    // as after Zoom to Whole-Ratio Fit.
    CHECK(image_window->view().scale() == 1.0);
    CHECK(image_window->view().fit() == starbench::app::ImageView::Fit::whole_ratio);
    CHECK(image_window->view().image_point_at(QPointF(0, 0)).x() <= 0.0);
    CHECK(window.log().entries().back().text.startsWith(QStringLiteral("Opened ")));

    // Save As through the program's path: the session writes on a worker thread.
    const auto formats = starbench::app::save_formats();
    const auto xisf = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
        return format.format == starbench::FileFormat::xisf &&
               format.samples == starbench::SampleFormat::float32;
    });
    if (xisf != formats.end()) {
        window.save_active_image(file_name(directory / "saved.xisf"), *xisf);
        REQUIRE(wait_until([&] { return !image_window->session().busy(); }));
        CHECK(image_window->session().name() == QStringLiteral("saved"));
        open_and_wait(window, {file_name(directory / "saved.xisf")});
        REQUIRE(window.image_windows().size() == 2);
        const Image reread = *window.image_windows().back()->session().image();
        CHECK(reread.width() == image.width());
        CHECK(
            std::equal(reread.samples().begin(), reread.samples().end(), image.samples().begin()));
    }

    // A file that cannot be read: an error in the console and a message, no window.
    const auto windows = window.image_windows().size();
    QSignalSpy failed(&window, &MainWindow::open_failed);
    open_and_wait(window, {file_name(directory / "missing.fits")});
    CHECK(failed.count() == 1);
    CHECK(window.image_windows().size() == windows);
    CHECK(window.log().entries().back().level == starbench::app::LogLevel::error);
    CHECK(window.console().text().contains(QStringLiteral("error: ")));
    CHECK(window.findChild<QMessageBox*>(QStringLiteral("open_failed")) != nullptr);
}

TEST_CASE("main window: Save protects the original and remembers a successful Save As",
          "[app][main_window]") {
    const auto directory = starbench::test::fresh_directory("app_save_command");
    const auto original = directory / "input.fits";
    const auto copy = directory / "copy.fits";
    starbench::save_image(starbench::app::test::linear_image(32, 24, 1), original);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("save-command"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    starbench::app::test::FileRequests files;
    auto* save = window.findChild<QAction*>(QStringLiteral("save_image"));
    REQUIRE(save != nullptr);
    CHECK(save->shortcut() == QKeySequence(QKeySequence::Save));
    CHECK_FALSE(save->isEnabled());
    open_and_wait(window, {file_name(original)});
    REQUIRE(save->isEnabled());
    auto& session = window.active_image_window()->session();
    save->trigger();
    REQUIRE(files.requests.size() == 1);
    CHECK(files.requests.back().mode == starbench::app::file_dialogs::Mode::save_file);
    CHECK_FALSE(session.busy());
    CHECK(session.file_path() == file_name(original));

    const auto formats = starbench::app::save_formats();
    const auto integer = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
        return format.format == starbench::FileFormat::fits &&
               format.samples == starbench::SampleFormat::uint16;
    });
    REQUIRE(integer != formats.end());
    files.answer = {{file_name(copy)}, integer->filter};
    save->trigger();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(files.requests.size() == 2);
    REQUIRE(session.file_path() == file_name(copy));
    REQUIRE(std::filesystem::remove(copy));
    files.answer = {};
    save->trigger();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(files.requests.size() == 2);
    CHECK(starbench::inspect_image(copy).sample_format == starbench::SampleFormat::uint16);
    CHECK(starbench::inspect_image(original).sample_format == starbench::SampleFormat::float32);

    open_and_wait(window, {file_name(original)});
    save->trigger();
    CHECK(files.requests.size() == 3);
}

TEST_CASE("main window: Save writes an opened project directly", "[app][main_window][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto path = starbench::test::fresh_directory("app_direct_project") / "work.xisf";
    const auto image = starbench::app::test::linear_image(32, 24, 1);
    starbench::save_project(starbench::Document(image), image, path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("save-project"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    starbench::app::test::FileRequests files;
    auto* save = window.findChild<QAction*>(QStringLiteral("save_image"));
    REQUIRE(save != nullptr);
    auto& session = window.active_image_window()->session();
    session.save_snapshot(QStringLiteral("Saved view"));
    REQUIRE(session.saved_digest().has_value());
#ifndef _WIN32
    std::filesystem::permissions(path, std::filesystem::perms::owner_exec,
                                 std::filesystem::perm_options::add);
#endif
    bool conflict = false;
    QTimer answer;
    QObject::connect(&answer, &QTimer::timeout, &answer, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            conflict = true;
            box->reject();
        }
    });
    answer.start(10);
    save->trigger();
    REQUIRE(wait_until([&] { return conflict || (!session.modified() && !session.busy()); }));
    answer.stop();
    REQUIRE_FALSE(conflict);
    CHECK(files.requests.empty());
    const auto saved = starbench::read_project(path);
    REQUIRE(saved.document.has_value());
    CHECK(saved.document->archive().snapshots.size() == 1);
}

TEST_CASE("main window: image files dropped on the window open", "[app][main_window]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_drop");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 1), directory / "one.fits");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 3), directory / "two.xisf");
    {
        QFile notes(file_name(directory / "notes.txt"));
        REQUIRE(notes.open(QIODevice::WriteOnly));
        notes.write("not an image");
    }
    QThreadPool pool;
    TestSettings settings(QStringLiteral("drop"));
    MainWindow window(pool, settings.settings);
    window.resize(1000, 700);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));

    const auto url = [&](const char* name) {
        return QUrl::fromLocalFile(file_name(directory / name));
    };
    // Only image files count, in the order given; folders and other files are left out.
    QMimeData mixed;
    mixed.setUrls({url("one.fits"), url("notes.txt"), QUrl::fromLocalFile(file_name(directory)),
                   url("two.xisf"), QUrl(QStringLiteral("https://example.org/three.fits"))});
    CHECK(MainWindow::dropped_image_files(mixed) ==
          QStringList{file_name(directory / "one.fits"), file_name(directory / "two.xisf")});

    // The drag enters the widget under the pointer, as the platform sends it: where that widget
    // does not take the data, the window does. Over the empty workspace, the menu bar and the
    // status line alike.
    const auto enters = [&](QWidget* target, const QMimeData& data) {
        QDragEnterEvent event(target->rect().center(), Qt::CopyAction | Qt::MoveAction, &data,
                              Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &event);
        return event.isAccepted();
    };
    // A drop follows a drag that entered and was taken; it goes to the widget that took it.
    const auto drops = [&](const QMimeData& data) {
        if (!enters(window.workspace().viewport(), data)) {
            return false;
        }
        QDropEvent event(QPointF(window.rect().center()), Qt::CopyAction | Qt::MoveAction, &data,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &event);
        return event.isAccepted();
    };
    QMimeData other;
    other.setUrls({url("notes.txt")});
    QMimeData text;
    text.setText(QStringLiteral("one.fits"));
    for (QWidget* target :
         {static_cast<QWidget*>(window.workspace().viewport()),
          static_cast<QWidget*>(window.menuBar()), static_cast<QWidget*>(window.statusBar())}) {
        CHECK(enters(target, mixed));
        CHECK_FALSE(enters(target, other));
        CHECK_FALSE(enters(target, text));
    }
    CHECK_FALSE(drops(other));
    CHECK(window.image_windows().empty());

    REQUIRE(drops(mixed));
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    QStringList names;
    for (const ImageWindow* image : window.image_windows()) {
        names << image->session().name();
    }
    names.sort();
    CHECK(names == QStringList{QStringLiteral("one"), QStringLiteral("two")});
}

TEST_CASE("main window: process windows act on the active image, or the pinned one",
          "[app][main_window]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_target");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 1), directory / "one.fits");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 3), directory / "two.fits");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-windows"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    const auto& process = starbench::app::test::process("midtone_stretch");
    ProcessWindow* process_window = window.open_process_window(process);
    CHECK(process_window->target() == nullptr);
    CHECK_FALSE(process_window->apply_button()->isEnabled());

    open_and_wait(window, {file_name(directory / "one.fits")});
    ImageWindow* one = window.active_image_window();
    REQUIRE(one != nullptr);
    open_and_wait(window, {file_name(directory / "two.fits")});
    ImageWindow* two = window.active_image_window();
    REQUIRE(two != one);
    CHECK(process_window->target() == &two->session());
    CHECK(process_window->target_line()->text() == QStringLiteral("Target: two"));
    CHECK(process_window->apply_button()->text() == QStringLiteral("Apply"));

    // Activating the process window, held by the workspace or floating, does not change the
    // target.
    window.floating_window_of(process_window)->activate();
    QApplication::processEvents();
    CHECK(process_window->target() == &two->session());

    window.activate(one);
    CHECK(process_window->target() == &one->session());
    process_window->set_pinned(true);
    window.activate(two);
    CHECK(process_window->target() == &one->session());
    CHECK(process_window->target_line()->text() == QStringLiteral("Target: one · pinned"));

    // Closing the pinned image: the window follows the active image again.
    const QPointer<ImageWindow> one_open(one);
    window.close_image_window(one);
    REQUIRE(wait_until([&] { return one_open.isNull(); }));
    CHECK_FALSE(process_window->pinned());
    CHECK(process_window->target() == &two->session());

    // Closing the last image: nothing to act on.
    const QPointer<ImageWindow> two_open(two);
    window.close_image_window(two);
    REQUIRE(wait_until([&] { return two_open.isNull(); }));
    CHECK(process_window->target() == nullptr);
    CHECK(process_window->target_line()->text() == QStringLiteral("Target: no image is open"));
    CHECK_FALSE(process_window->apply_button()->isEnabled());
}

TEST_CASE("main window: a process window that grows stays above the lower edge of its screen",
          "[app][main_window][process_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-window-grows-up"));
    const ScreenRoom screen(QRect(0, 0, 1366, 900));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 900);
    window.show();
    ProcessWindow* process_window =
        window.open_process_window(starbench::app::test::process("arcsinh_stretch"));
    FloatingProcessWindow& floating = floating_of(window, process_window);
    // Floating, its room is its screen (held by the workspace, the workspace:
    // floating_windows_test.cpp).
    floating.float_free();
    REQUIRE_FALSE(floating.held());
    emit process_window->size_hint_changed();
    REQUIRE(wait_until([&] { return floating.height() == fitted_height(floating); }));
    const QRect room = FloatingProcessWindow::available_room(floating.geometry(), nullptr);
    REQUIRE(floating.height() < room.height() - 40);
    // With its lower edge on the screen's, the window has no room to grow downwards.
    floating.move(floating.x(), room.bottom() + 1 - floating.height());
    QApplication::processEvents();
    const int before = floating.height();
    const QPoint corner = floating.pos();
    process_window->form().fold_all_sections(false);
    REQUIRE(wait_until([&] {
        QApplication::processEvents();
        return floating.heightForWidth(floating.width()) > before &&
               floating.height() == fitted_height(floating);
    }));
    // It stays where it is and its settings scroll: it is no higher than before, or than its
    // contents need at the least, and moved up only by that.
    CHECK(floating.height() == std::max(before, floating.minimumSizeHint().height()));
    CHECK(floating.height() < floating.heightForWidth(floating.width()));
    CHECK(process_window->form().rows_scroll());
    CHECK(floating.geometry().bottom() == room.bottom());
    CHECK(floating.x() == corner.x());
    CHECK(floating.y() == corner.y() - (floating.height() - before));
    // A window the user left reaching below the edge is not moved.
    process_window->form().fold_all_sections(true);
    // Folded again, it has the height it had.
    REQUIRE(wait_until([&] { return floating.height() == before; }));
    const int folded = floating.height();
    floating.move(floating.x(), room.bottom() + 1 - folded + 30);
    QApplication::processEvents();
    const int low = floating.y();
    process_window->form().fold_all_sections(false);
    REQUIRE(wait_until([&] { return floating.height() > folded; }));
    CHECK(floating.y() == low);
}

TEST_CASE("main window: a long process window is no taller than its screen",
          "[app][main_window][process_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-window-long"));
    const ScreenRoom screen(small_screen);
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    ProcessWindow* process_window =
        window.open_process_window(starbench::app::test::process("generalised_hyperbolic_stretch"));
    FloatingProcessWindow& floating = floating_of(window, process_window);
    const QRect room = FloatingProcessWindow::available_room(floating.geometry(), nullptr);
    const int top = floating.y();
    process_window->form().fold_all_sections(false);
    REQUIRE(wait_until([&] { return floating.heightForWidth(floating.width()) > room.height(); }));
    // The plot gives way and then the settings scroll: the window stays where it is and reaches
    // down to the lower edge of the screen's room.
    const int least = floating.minimumSizeHint().height();
    CHECK(least < room.height());
    CHECK(wait_until([&] {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        return floating.geometry().bottom() == room.bottom() &&
               floating.height() == fitted_height(floating) && process_window->form().rows_scroll();
    }));
    CHECK(floating.y() == std::min(top, room.bottom() + 1 - least));
    CHECK(floating.y() >= room.top());
}

TEST_CASE("main window: the settings of a window that does not fit scroll below its plot",
          "[app][main_window][process_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-window-scroll"));
    const ScreenRoom screen(small_screen);
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    ProcessWindow* process_window =
        window.open_process_window(starbench::app::test::process("generalised_hyperbolic_stretch"));
    FloatingProcessWindow& floating = floating_of(window, process_window);
    starbench::app::ParameterForm& form = process_window->form();
    QWidget* plot = form.stretch_editor();
    REQUIRE(plot != nullptr);
    auto* area = form.findChild<QScrollArea*>(QStringLiteral("rows_area"));
    REQUIRE(area != nullptr);
    const QRect room = FloatingProcessWindow::available_room(floating.geometry(), nullptr);
    const auto settle = [] {
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        }
    };
    // Whether a part lies wholly inside a widget.
    const auto in_view = [&](QWidget* part, QWidget* frame) {
        const QRect shown(part->mapTo(frame, QPoint(0, 0)), part->size());
        return frame->rect().contains(shown);
    };
    const auto command_row_in_sight = [&] {
        return bottom_on_desktop(*process_window->apply_button()) <= room.bottom() + 1;
    };
    // As it opens on the low screen, everything fits, Points folded for the room: no scroll
    // bar.
    REQUIRE(form.section_folded(QStringLiteral("Points")));
    emit process_window->size_hint_changed();
    settle();
    REQUIRE(wait_until([&] { return floating.geometry().bottom() <= room.bottom(); }));
    const int as_opened = floating.height();
    const int plot_height = plot->height();
    CHECK_FALSE(form.rows_scroll());
    CHECK_FALSE(area->verticalScrollBar()->isVisible());

    // The user opens Points: the window reaches down to the lower edge of the screen's room,
    // the plot at its least height, the settings scroll below it with a scroll bar, and the
    // section is in view.
    form.section_header(QStringLiteral("Points"))->click();
    CHECK(wait_until([&] {
        settle();
        return floating.geometry().bottom() == room.bottom() &&
               floating.height() == fitted_height(floating) && form.rows_scroll();
    }));
    CHECK(floating.y() >= room.top());
    CHECK(area->verticalScrollBar()->isVisible());
    CHECK(plot->height() == plot->minimumSizeHint().height());
    CHECK(in_view(plot, &floating));
    CHECK(command_row_in_sight());
    // With the help in tooltips, the section may already be in sight at scroll position zero.
    auto* point = form.findChild<QDoubleSpinBox*>(QStringLiteral("symmetry_point"));
    REQUIRE(point != nullptr);
    CHECK(wait_until([&] {
        settle();
        return in_view(form.section_header(QStringLiteral("Points")), area->viewport()) &&
               point->isVisible() && in_view(point, area->viewport());
    }));
    // The window keeps the rule of its kind and its width.
    CHECK(process_window->resizable());
    // Folded again: as it was, without a scroll bar.
    form.section_header(QStringLiteral("Points"))->click();
    CHECK(wait_until([&] {
        settle();
        return floating.height() == as_opened && !form.rows_scroll();
    }));
    CHECK(plot->height() == plot_height);
    CHECK_FALSE(area->verticalScrollBar()->isVisible());

    // A window without a plot keeps its fixed size and scrolls only where the screen is too low
    // for it.
    // Room for the window with its sections folded (the Result row and the combination
    // included), not for all of it.
    const QRect low_room(0, 0, 1366, 400);
    FloatingProcessWindow::set_room_for_tests(low_room);
    ProcessWindow* stars =
        window.open_process_window(starbench::app::test::process("star_selection"));
    FloatingProcessWindow& stars_floating = floating_of(window, stars);
    CHECK_FALSE(stars->resizable());
    CHECK(stars_floating.minimumSize() == stars_floating.maximumSize());
    stars->form().fold_all_sections(true);
    CHECK(wait_until([&] {
        settle();
        return stars_floating.height() == fitted_height(stars_floating) &&
               !stars->form().rows_scroll();
    }));
    stars->form().fold_all_sections(false);
    REQUIRE(wait_until([&] {
        settle();
        return stars_floating.heightForWidth(stars_floating.width()) > low_room.height();
    }));
    CHECK(wait_until([&] {
        settle();
        return stars_floating.y() >= low_room.top() &&
               stars_floating.geometry().bottom() == low_room.bottom() &&
               stars_floating.height() == fitted_height(stars_floating) &&
               stars->form().rows_scroll();
    }));
    CHECK(bottom_on_desktop(*stars->apply_button()) <= low_room.bottom() + 1);
}

TEST_CASE("main window: the hyperbolic stretch window fits a small screen",
          "[app][main_window][process_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-window-small-screen"));
    const ScreenRoom screen(small_screen);
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    ProcessWindow* process_window =
        window.open_process_window(starbench::app::test::process("generalised_hyperbolic_stretch"));
    FloatingProcessWindow& floating = floating_of(window, process_window);
    const QRect room = FloatingProcessWindow::available_room(floating.geometry(), nullptr);
    const auto command_row_bottom = [&] {
        return bottom_on_desktop(*process_window->apply_button());
    };
    // The sections that start open, the plot smaller as far as needed: the whole window.
    emit process_window->size_hint_changed();
    QApplication::processEvents();
    CAPTURE(room, floating.geometry(), floating.minimumSizeHint().height(),
            floating.heightForWidth(floating.width()));
    CHECK(wait_until([&] {
        return floating.y() >= room.top() && floating.geometry().bottom() <= room.bottom() &&
               floating.height() >= 300;
    }));
    CHECK(command_row_bottom() <= room.bottom() + 1);
    // The linear curve adds the line of the clipping; the command row stays in sight.
    auto* curve = process_window->findChild<QComboBox*>(QStringLiteral("curve"));
    REQUIRE(curve != nullptr);
    curve->setCurrentIndex(curve->findData(QStringLiteral("linear")));
    CHECK(wait_until(
        [&] { return floating.y() >= room.top() && command_row_bottom() <= room.bottom() + 1; }));
    // Every section folded: the plot takes the room the rows gave up, as far as its full height
    // wants, and the window is lower where the plot wants less; it fits the screen.
    const int as_opened = floating.height();
    QWidget* plot = process_window->form().stretch_editor();
    REQUIRE(plot != nullptr);
    const int plot_opened = plot->height();
    process_window->form().fold_all_sections(true);
    CHECK(wait_until([&] {
        return (floating.height() < as_opened || plot->height() > plot_opened) &&
               floating.geometry().bottom() <= room.bottom() &&
               floating.height() == fitted_height(floating);
    }));
}

TEST_CASE("main window: a process window opens with the sections the user left",
          "[app][main_window][process_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-window-sections"));
    // Low enough that Points starts folded for the room.
    const ScreenRoom screen(small_screen);
    const auto& process = starbench::app::test::process("generalised_hyperbolic_stretch");
    {
        MainWindow window(pool, settings.settings);
        window.resize(1366, 768);
        window.show();
        ProcessWindow* first = window.open_process_window(process);
        REQUIRE(first->form().section_folded(QStringLiteral("Points")));
        first->form().section_header(QStringLiteral("Points"))->click();
        first->form().section_header(QStringLiteral("Stretch"))->click();
        CHECK_FALSE(first->form().section_folded(QStringLiteral("Points")));
        CHECK(first->form().section_folded(QStringLiteral("Stretch")));
        // Reset sets the values and leaves the sections.
        first->reset_button()->click();
        CHECK_FALSE(first->form().section_folded(QStringLiteral("Points")));
        CHECK(first->form().section_folded(QStringLiteral("Stretch")));
        floating_of(window, first).close();
        QApplication::processEvents();
        // Opened again in the same session.
        ProcessWindow* again = window.open_process_window(process);
        CHECK_FALSE(again->form().section_folded(QStringLiteral("Points")));
        CHECK(again->form().section_folded(QStringLiteral("Stretch")));
        CHECK(again->form().section_folded(QStringLiteral("Colour and inverse")));
        // Another process keeps its own.
        ProcessWindow* other =
            window.open_process_window(starbench::app::test::process("star_selection"));
        CHECK_FALSE(other->form().section_folded(QStringLiteral("Stars")));
        CHECK(other->form().section_folded(QStringLiteral("Fine tuning")));
    }
    // And at the next start.
    MainWindow window(pool, settings.settings);
    ProcessWindow* next_start = window.open_process_window(process);
    CHECK_FALSE(next_start->form().section_folded(QStringLiteral("Points")));
    CHECK(next_start->form().section_folded(QStringLiteral("Stretch")));
    CHECK(next_start->form().section_folded(QStringLiteral("Colour and inverse")));
}

TEST_CASE("main window: a process window keeps its size as problems and messages come and go",
          "[app][main_window][process_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-window-height"));
    const ScreenRoom screen(QRect(0, 0, 1366, 1100));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 1100);
    window.show();
    ProcessWindow* process_window =
        window.open_process_window(starbench::app::test::process("midtone_stretch"));
    process_window->form().fold_all_sections(false);
    FloatingProcessWindow& floating = floating_of(window, process_window);
    // The window has the height its contents need at its width.
    const auto fits = [&] {
        return wait_until([&] { return floating.height() == fitted_height(floating); });
    };
    const auto settle = [] {
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
        }
    };
    emit process_window->size_hint_changed();
    settle();
    REQUIRE(fits());
    const QRect plain = floating.geometry();
    const QRect apply = process_window->apply_button()->geometry();
    // The window and its buttons stay where they are: the lines share one place of a fixed
    // height below the buttons (steady_text.h).
    const auto unmoved = [&] {
        settle();
        CHECK(floating.geometry() == plain);
        CHECK(process_window->apply_button()->geometry() == apply);
    };

    process_window->findChild<QDoubleSpinBox*>(QStringLiteral("black_point"))->setValue(0.5);
    process_window->findChild<QDoubleSpinBox*>(QStringLiteral("white_point"))->setValue(0.4);
    REQUIRE(process_window->problem_label()->isVisible());
    unmoved();

    CHECK_FALSE(process_window->apply());
    REQUIRE(process_window->message_label()->isVisible());
    unmoved();

    process_window->reset_button()->click();
    REQUIRE(process_window->problem_label()->isHidden());
    unmoved();
}

TEST_CASE("main window: fits a screen of 1366 by 768", "[app][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("window-minimum"));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    QApplication::processEvents();
    CHECK(window.minimumSizeHint().width() <= 1366);
    CHECK(window.minimumSizeHint().height() <= 768);
    CHECK(window.height() == 768);
    // With a process window open, too.
    window.open_process_window(starbench::app::test::process("curves"));
    QApplication::processEvents();
    CHECK(window.height() == 768);
}

TEST_CASE("main window: the Edit menu undoes and redoes steps of the active image",
          "[app][main_window]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_edit_menu");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 3), directory / "one.fits");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 1), directory / "two.fits");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("edit-menu"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();

    // File, Edit, View, Astronomy, Process, Scripts, Selection, Layer, Device, Help.
    QStringList menus;
    for (const QAction* action : window.menuBar()->actions()) {
        menus << action->text();
    }
    CHECK(menus == QStringList{QStringLiteral("&File"), QStringLiteral("&Edit"),
                               QStringLiteral("&View"), QStringLiteral("&Astronomy"),
                               QStringLiteral("&Process"), QStringLiteral("S&cripts"),
                               QStringLiteral("&Selection"), QStringLiteral("&Layer"),
                               QStringLiteral("&Device"), QStringLiteral("&Help")});
    QAction* undo = window.undo_action();
    QAction* redo = window.redo_action();
    CHECK(undo->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_Z));
    CHECK(redo->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
    CHECK(action_texts(*window.edit_menu()) == QStringList{QStringLiteral("&Undo"),
                                                           QStringLiteral("&Redo"),
                                                           QStringLiteral("Se&ttings...")});
    // No image.
    CHECK_FALSE(undo->isEnabled());
    CHECK_FALSE(redo->isEnabled());

    open_and_wait(window, {file_name(directory / "one.fits")});
    ImageWindow* one = window.active_image_window();
    REQUIRE(one != nullptr);
    starbench::app::ImageSession& session = one->session();
    const auto opened = session.image();
    // Nothing to undo yet.
    CHECK(undo->text() == QStringLiteral("&Undo"));
    CHECK_FALSE(undo->isEnabled());
    CHECK_FALSE(redo->isEnabled());

    // While the step runs, both are disabled with plain labels; afterwards undo names it.
    const auto& process = starbench::app::test::process("midtone_stretch");
    QObject owner;
    REQUIRE(session.apply(&owner, process, process.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    CHECK_FALSE(undo->isEnabled());
    CHECK(undo->text() == QStringLiteral("&Undo"));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(undo->isEnabled());
    CHECK(undo->text() == QStringLiteral("&Undo Histogram Stretch"));
    CHECK_FALSE(redo->isEnabled());
    CHECK(redo->text() == QStringLiteral("&Redo"));
    CHECK(one->windowTitle() == QStringLiteral("one[*]"));
    CHECK(one->isWindowModified());

    // Undo through the menu: the session runs it, the console logs it.
    undo->trigger();
    CHECK(session.busy());
    CHECK_FALSE(undo->isEnabled());
    CHECK_FALSE(redo->isEnabled());
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.image() == opened);
    CHECK_FALSE(one->isWindowModified());
    CHECK_FALSE(undo->isEnabled());
    CHECK(undo->text() == QStringLiteral("&Undo"));
    CHECK(redo->isEnabled());
    CHECK(redo->text() == QStringLiteral("&Redo Histogram Stretch"));
    CHECK(window.log().entries().back().text ==
          QStringLiteral("Histogram Stretch was undone in one."));
    CHECK(window.console().text().contains(QStringLiteral("was undone in one.")));

    // The menu acts on the active image: another image has nothing to undo or redo.
    open_and_wait(window, {file_name(directory / "two.fits")});
    REQUIRE(window.active_image_window() != one);
    CHECK_FALSE(undo->isEnabled());
    CHECK_FALSE(redo->isEnabled());
    CHECK(redo->text() == QStringLiteral("&Redo"));
    window.activate(one);
    CHECK(redo->isEnabled());

    redo->trigger();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(one->isWindowModified());
    CHECK(undo->text() == QStringLiteral("&Undo Histogram Stretch"));
    CHECK_FALSE(redo->isEnabled());
    CHECK(window.log().entries().back().text ==
          QStringLiteral("Histogram Stretch was redone in one."));
}

TEST_CASE("main window: a process window with a plot is resized from the band at its edges",
          "[app][main_window][window_edges]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("window-edges"));
    const ScreenRoom screen(QRect(0, 0, 1366, 900));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 900);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    // A window with a plot, which can be resized.
    ProcessWindow* process =
        window.open_process_window(starbench::app::test::process("midtone_stretch"));
    REQUIRE(process->resizable());
    FloatingProcessWindow& floating = floating_of(window, process);
    // Floating over the menus, a window of its own (the band of a window the workspace holds is
    // the workspace's: floating_windows_test.cpp).
    floating.float_free();
    floating.move(30, 30);
    REQUIRE_FALSE(floating.held());
    QApplication::processEvents();
    const QRect frame = floating.geometry();

    // The band inside its edge: the pointer shows that it resizes there, and a drag resizes it.
    const QPoint start(frame.right() - 1, frame.center().y());
    REQUIRE(QGuiApplication::overrideCursor() == nullptr);
    window_mouse(floating, QEvent::MouseMove, start, Qt::NoButton, Qt::NoButton);
    REQUIRE(QGuiApplication::overrideCursor() != nullptr);
    CHECK(QGuiApplication::overrideCursor()->shape() == Qt::SizeHorCursor);
    CHECK(window_mouse(floating, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton));
    window_mouse(floating, QEvent::MouseMove, start + QPoint(40, 0), Qt::NoButton, Qt::LeftButton);
    CHECK(window_mouse(floating, QEvent::MouseButtonRelease, start + QPoint(40, 0), Qt::LeftButton,
                       Qt::NoButton));
    CHECK(floating.geometry().left() == frame.left());
    CHECK(floating.geometry().width() == frame.width() + 40);
    // Inside, away from the band, the pointer is as the contents show it.
    window_mouse(floating, QEvent::MouseMove, floating.geometry().center(), Qt::NoButton,
                 Qt::NoButton);
    CHECK(QGuiApplication::overrideCursor() == nullptr);

    // It cannot be maximised: no button on its bar.
    CHECK_FALSE(floating.windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
    CHECK(floating.bar_part(QStyle::SC_TitleBarMaxButton).isNull());
}

TEST_CASE("main window: a process window without a plot has the size of its contents",
          "[app][main_window][window_edges]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("window-fixed"));
    const ScreenRoom screen(small_screen);
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    ProcessWindow* process =
        window.open_process_window(starbench::app::test::process("star_selection"));
    CHECK_FALSE(process->resizable());
    FloatingProcessWindow& floating = floating_of(window, process);
    // Floating over the menus, a window of its own (the band of a window the workspace holds is
    // the workspace's: floating_windows_test.cpp).
    floating.float_free();
    floating.move(30, 30);
    REQUIRE_FALSE(floating.held());
    emit process->size_hint_changed();
    REQUIRE(wait_until([&] { return floating.height() == fitted_height(floating); }));
    const QRect frame = floating.geometry();

    // A fixed size and no maximising, as for every process window.
    CHECK(floating.minimumSize() == floating.maximumSize());
    CHECK_FALSE(floating.windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
    CHECK(floating.bar_part(QStyle::SC_TitleBarMaxButton).isNull());

    // The band at its edge neither resizes it nor shows a resize cursor.
    const QPoint start(frame.right() - 1, frame.center().y());
    window_mouse(floating, QEvent::MouseMove, start, Qt::NoButton, Qt::NoButton);
    CHECK(QGuiApplication::overrideCursor() == nullptr);
    window_mouse(floating, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    window_mouse(floating, QEvent::MouseMove, start + QPoint(40, 0), Qt::NoButton, Qt::LeftButton);
    window_mouse(floating, QEvent::MouseButtonRelease, start + QPoint(40, 0), Qt::LeftButton,
                 Qt::NoButton);
    CHECK(floating.geometry() == frame);

    // Folding still changes its height, as its contents need.
    process->form().fold_all_sections(true);
    REQUIRE(wait_until([&] { return floating.height() < frame.height(); }));
    CHECK(floating.height() == fitted_height(floating));
    CHECK(floating.width() == frame.width());
    process->form().fold_all_sections(false);
    REQUIRE(wait_until([&] { return floating.height() > frame.height(); }));
    CHECK(floating.height() == fitted_height(floating));
}

TEST_CASE("main window: Next Image and Previous Image go through the images in opening order",
          "[app][main_window]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_step_image");
    for (const char* name : {"one.fits", "two.fits", "three.fits"}) {
        starbench::save_image(starbench::app::test::linear_image(64, 48, 1), directory / name);
    }
    QThreadPool pool;
    TestSettings settings(QStringLiteral("window-step-image"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    auto* next = window.findChild<QAction*>(QStringLiteral("next_image"));
    auto* previous = window.findChild<QAction*>(QStringLiteral("previous_image"));
    REQUIRE(next != nullptr);
    REQUIRE(previous != nullptr);
    CHECK(next->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_PageDown)));
    CHECK(previous->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_PageUp)));
    // Without an image, and with one, nothing happens.
    next->trigger();
    CHECK(window.active_image_window() == nullptr);
    for (const char* name : {"one.fits", "two.fits", "three.fits"}) {
        open_and_wait(window, {file_name(directory / name)});
    }
    const std::vector<ImageWindow*> images = window.image_windows();
    REQUIRE(images.size() == 3);
    window.activate(images[0]);
    next->trigger();
    CHECK(window.active_image_window() == images[1]);
    next->trigger();
    CHECK(window.active_image_window() == images[2]);
    // Around the ends.
    next->trigger();
    CHECK(window.active_image_window() == images[0]);
    previous->trigger();
    CHECK(window.active_image_window() == images[2]);
    // A minimised image is passed over.
    auto* middle = qobject_cast<QMdiSubWindow*>(images[1]->parentWidget());
    REQUIRE(middle != nullptr);
    middle->showMinimized();
    window.activate(images[2]);
    previous->trigger();
    CHECK(window.active_image_window() == images[0]);
    middle->showNormal();
    // A maximised image hands its state on.
    window.activate(images[0]);
    auto* first = qobject_cast<QMdiSubWindow*>(images[0]->parentWidget());
    auto* second = qobject_cast<QMdiSubWindow*>(images[1]->parentWidget());
    REQUIRE(first != nullptr);
    first->showMaximized();
    next->trigger();
    QApplication::processEvents();
    CHECK(window.active_image_window() == images[1]);
    CHECK(second->isMaximized());
    // With a floating process window open, the keys still change the image it acts on.
    ProcessWindow* process = window.open_process_window(starbench::app::test::process("curves"));
    QApplication::processEvents();
    next->trigger();
    CHECK(window.active_image_window() == images[2]);
    CHECK(process->target() == &images[2]->session());
}

TEST_CASE("main window: Arrange Windows puts the images that are not minimised side by side",
          "[app][main_window][window_arrangement]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_arrange");
    for (const char* name : {"one.fits", "two.fits", "three.fits"}) {
        starbench::save_image(starbench::app::test::linear_image(64, 48, 1), directory / name);
    }
    QThreadPool pool;
    TestSettings settings(QStringLiteral("window-arrange"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    auto* menu = window.findChild<QMenu*>(QStringLiteral("arrange_windows"));
    auto* side_by_side = window.findChild<QAction*>(QStringLiteral("arrange_side_by_side"));
    auto* grid = window.findChild<QAction*>(QStringLiteral("arrange_grid"));
    auto* cascade = window.findChild<QAction*>(QStringLiteral("arrange_cascade"));
    REQUIRE(menu != nullptr);
    REQUIRE(side_by_side != nullptr);
    REQUIRE(grid != nullptr);
    REQUIRE(cascade != nullptr);
    CHECK(menu->actions().contains(side_by_side));
    // Without an image a message says so.
    side_by_side->trigger();
    CHECK_FALSE(window.statusBar()->currentMessage().isEmpty());
    for (const char* name : {"one.fits", "two.fits", "three.fits"}) {
        open_and_wait(window, {file_name(directory / name)});
    }
    const std::vector<ImageWindow*> images = window.image_windows();
    REQUIRE(images.size() == 3);
    std::vector<QMdiSubWindow*> subs;
    for (ImageWindow* image : images) {
        subs.push_back(qobject_cast<QMdiSubWindow*>(image->parentWidget()));
        REQUIRE(subs.back() != nullptr);
    }
    // The minimised one keeps its place; the other two share the width.
    subs[1]->showMinimized();
    QApplication::processEvents();
    const QRect minimised = subs[1]->geometry();
    subs[0]->showMaximized();
    QApplication::processEvents();
    side_by_side->trigger();
    QApplication::processEvents();
    const QRect viewport = window.workspace().viewport()->rect();
    CHECK_FALSE(subs[0]->isMaximized());
    CHECK(subs[1]->isMinimized());
    CHECK(subs[1]->geometry() == minimised);
    CHECK(subs[0]->geometry().left() == viewport.left());
    CHECK(subs[2]->geometry().right() == viewport.right());
    CHECK(subs[0]->geometry().right() + 1 == subs[2]->geometry().left());
    CHECK(subs[0]->height() == viewport.height());
    // Each image is fitted into its window and keeps fitting.
    CHECK(images[0]->view().fit() == starbench::app::ImageView::Fit::whole);
    CHECK(images[2]->view().fit() == starbench::app::ImageView::Fit::whole);

    subs[1]->showNormal();
    QApplication::processEvents();
    grid->trigger();
    QApplication::processEvents();
    // Three images: two above, the third below across the whole width.
    CHECK(subs[0]->geometry().top() == viewport.top());
    CHECK(subs[1]->geometry().top() == viewport.top());
    CHECK(subs[2]->geometry().bottom() == viewport.bottom());
    CHECK(subs[2]->width() == viewport.width());

    cascade->trigger();
    QApplication::processEvents();
    CHECK(window.active_image_window() == images[2]);
    CHECK(subs[0]->size() == subs[2]->size());
    CHECK(subs[0]->geometry().topLeft() == viewport.topLeft());
}

TEST_CASE("main window: a process window floats in front of a maximised image",
          "[app][main_window][window_edges]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_maximised");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 1), directory / "one.fits");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 1), directory / "two.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("window-maximised-image"));
    const ScreenRoom screen(small_screen);
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    open_and_wait(window, {file_name(directory / "one.fits")});
    ImageWindow* image = window.active_image_window();
    REQUIRE(image != nullptr);
    auto* image_sub = qobject_cast<QMdiSubWindow*>(image->parentWidget());
    REQUIRE(image_sub != nullptr);
    image_sub->showMaximized();
    REQUIRE(image_sub->isMaximized());
    for (const char* identifier : {"auto_stretch", "curves"}) {
        INFO(identifier);
        ProcessWindow* process =
            window.open_process_window(starbench::app::test::process(identifier));
        FloatingProcessWindow& floating = floating_of(window, process);
        QApplication::processEvents();
        // A window of its own, not one of the workspace, never maximised.
        CHECK(window.sub_window_of(process) == nullptr);
        CHECK_FALSE(floating.isMaximized());
        // As tall as its screen's room at most, which a window with a plot may fill.
        const QRect room = FloatingProcessWindow::available_room(floating.geometry(), nullptr);
        CHECK(floating.height() <= room.height());
        CHECK(floating.width() < room.width());
        // The image stays maximised and the active image.
        CHECK(image_sub->isMaximized());
        CHECK(window.active_image_window() == image);
    }
    // An image activated after the maximised one takes its place, maximised.
    open_and_wait(window, {file_name(directory / "two.fits")});
    ImageWindow* two = window.active_image_window();
    REQUIRE(two != image);
    CHECK(qobject_cast<QMdiSubWindow*>(two->parentWidget())->isMaximized());
    CHECK_FALSE(image_sub->isMaximized());
}

TEST_CASE("main window: a section folded for room is open where there is room",
          "[app][main_window][process_window]") {
    const auto points_folded = [](int height) {
        QThreadPool pool;
        TestSettings settings(QStringLiteral("window-room-%1").arg(height));
        const ScreenRoom screen(QRect(0, 0, 1920, height));
        MainWindow window(pool, settings.settings);
        window.resize(1366, 768);
        window.show();
        QApplication::processEvents();
        ProcessWindow* process = window.open_process_window(
            starbench::app::test::process("generalised_hyperbolic_stretch"));
        FloatingProcessWindow& floating = floating_of(window, process);
        QApplication::processEvents();
        CHECK(floating.height() <= height);
        // The section of the settings that are seldom changed stays folded either way.
        CHECK(process->form().section_folded(QStringLiteral("Colour and inverse")));
        return process->form().section_folded(QStringLiteral("Points"));
    };
    CHECK_FALSE(points_folded(1080));
    CHECK(points_folded(small_screen.height()));
}

TEST_CASE("main window: every process window fits a small screen, open and folded",
          "[app][main_window][process_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-window-every"));
    const ScreenRoom screen(small_screen);
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    // Stretch tools and windows whose plot, expression field or header table gains from room
    // can be resized.
    const std::set<std::string> resizable = {"arcsinh_stretch",
                                             "curves",
                                             "midtone_stretch",
                                             "generalised_hyperbolic_stretch",
                                             "pixel_math",
                                             "brightness_selection",
                                             "image_header",
                                             "auto_stretch",
                                             "statistical_stretch",
                                             "balanced_stretch",
                                             "detail_preserving_stretch",
                                             "masked_stretch",
                                             "star_stretch",
                                             "faint_stars"};
    for (const starbench::Process* process : starbench::all_processes()) {
        const std::string& identifier = process->declaration().identifier;
        INFO("process " << identifier);
        ProcessWindow* opened = window.open_process_window(*process);
        FloatingProcessWindow& floating = floating_of(window, opened);
        // Its room: the workspace where it holds the window, else the screen.
        const QRect room = floating.room();
        CAPTURE(floating.held());
        CHECK(opened->resizable() == resizable.contains(identifier));
        CHECK((floating.minimumSize() == floating.maximumSize()) == !opened->resizable());
        CHECK(floating.bar_part(QStyle::SC_TitleBarMaxButton).isNull());
        // As it opens: in its room, the command row in sight.
        emit opened->size_hint_changed();
        QApplication::processEvents();
        const auto inside = [&] {
            return floating.frame().top() >= room.top() &&
                   floating.frame().bottom() <= room.bottom() &&
                   bottom_on_desktop(*opened->apply_button()) <= room.bottom() + 1;
        };
        // The height the window follows: what its contents need, no more than its room as far
        // as a plot gives way.
        const auto settled = [&] {
            // Rows shown or hidden count once the layouts have been told, and the resize the
            // window asks for is queued.
            QApplication::processEvents();
            return floating.height() == fitted_height(floating);
        };
        CHECK(wait_until([&] { return settled() && inside(); }));
        const int as_opened = floating.height();
        const QStringList sections = opened->form().sections();
        const bool any_open = std::any_of(sections.begin(), sections.end(), [&](const QString& s) {
            return !opened->form().section_folded(s);
        });
        // Every section folded: lower where one was open, and still inside.
        opened->form().fold_all_sections(true);
        CHECK(wait_until([&] { return settled() && inside(); }));
        const int folded = floating.height();
        CHECK(folded <= as_opened);
        // A window that needs more than the room below it, its sections open or folded, reaches
        // down to the room's lower edge either way.
        const bool at_room = as_opened == folded && floating.frame().bottom() == room.bottom();
        if (any_open && !at_room) {
            CHECK(folded < as_opened);
        }
        // Every section open: as high as its contents need, or as the room where a plot gives
        // way; the window starts at the upper edge where it is higher than the room.
        opened->form().fold_all_sections(false);
        CHECK(wait_until([&] {
            const QRect frame = floating.frame();
            return settled() && frame.top() >= room.top() &&
                   (frame.bottom() <= room.bottom() || frame.top() == room.top());
        }));
        CAPTURE(as_opened, folded, floating.height(), room);
        if (!opened->form().sections().isEmpty() && !opened->resizable() && !at_room) {
            CHECK(floating.height() > folded);
        } else if (opened->form().sections().isEmpty()) {
            CHECK(floating.height() == folded);
            CHECK(folded == as_opened);
        }
        floating.close();
        QApplication::processEvents();
    }
}

TEST_CASE("main window: the device menu without GPU support says why", "[app][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("device-menu"));
    MainWindow window(pool, settings.settings);
    const starbench::GpuDeviceList& list = window.devices().devices();
    if (std::any_of(list.devices.begin(), list.devices.end(), starbench::app::offered_device)) {
        SKIP("this machine has a GPU device the menu offers");
    }
    auto* none = window.device_menu()->findChild<QAction*>(QStringLiteral("device_none"));
    REQUIRE(none != nullptr);
    CHECK_FALSE(none->isEnabled());
    CHECK(none->text().startsWith(QStringLiteral("No GPU device: ")));
    CHECK(none->text().contains(to_qstring(list.problem)));
}

TEST_CASE("main window: the further lines of a console message start under its first",
          "[app][main_window]") {
    starbench::app::Log log;
    starbench::app::ConsolePanel console(log);
    console.resize(320, 200);
    console.show();
    REQUIRE(QTest::qWaitForWindowExposed(&console));
    auto* text = console.findChild<QTextEdit*>(QStringLiteral("console_text"));
    REQUIRE(text != nullptr);
    log.info(QStringLiteral("One"));
    // A message of two lines of its own, the second long enough to wrap.
    log.warning(QStringLiteral("Two lines\n") + QString(120, QLatin1Char('x')));
    QApplication::processEvents();
    // One block per message; the whole text as the messages were written.
    CHECK(text->document()->blockCount() == 2);
    CHECK(console.text().endsWith(QStringLiteral("warning: Two lines\n") +
                                  QString(120, QLatin1Char('x'))));
    const QTextBlock block = text->document()->lastBlock();
    const QTextLayout* layout = block.layout();
    REQUIRE(layout != nullptr);
    REQUIRE(layout->lineCount() >= 3);
    // The message begins after the time and its two spaces; every further line begins there.
    const qsizetype time = block.text().indexOf(QStringLiteral("warning: "));
    REQUIRE(time > 0);
    const double start = layout->lineAt(0).cursorToX(static_cast<int>(time));
    CHECK(start > 0.0);
    for (int line = 1; line < layout->lineCount(); ++line) {
        INFO("line " << line);
        CHECK(std::abs(layout->lineAt(line).x() - start) < 1.0);
    }

    // Scrolled to the last message, the top line of the view is whole, at every height.
    for (int i = 0; i < 40; ++i) {
        log.info(QStringLiteral("Message %1").arg(i));
    }
    const double height = layout->lineAt(0).height();
    const double margin = text->document()->documentMargin();
    for (const int panel_height : {200, 173, 241}) {
        INFO("height " << panel_height);
        console.resize(320, panel_height);
        log.info(QStringLiteral("Last"));
        QApplication::processEvents();
        const int top = text->verticalScrollBar()->value();
        REQUIRE(top > 0);
        CHECK(top == text->verticalScrollBar()->maximum());
        const double cut = std::fmod(top - margin, height);
        INFO("cut " << cut << " of " << height);
        CHECK((cut < 1.0 || cut > height - 1.0));
    }
}
