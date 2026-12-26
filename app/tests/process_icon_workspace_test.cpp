// SPDX-License-Identifier: GPL-3.0-or-later

// Process icons in the main window: keeping a process window's settings, opening an icon,
// applying icons to an image through the API and by drag and drop (the drops are simulated with
// the drag events Qt delivers), sequences that stop at a failing step, loading parameters into a
// process window, the context menu, the keyboard, files dropped on the workspace, and the icons
// restored after the window is made again. Every file is in the test output directory.

#include "app_test_support.h"
#include "command_icons.h"
#include "compute_devices.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_window.h"
#include "layers_panel.h"
#include "line_profile_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_icon_handle.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "settings.h"
#include "statistics_window.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/external_tools.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QDropEvent>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPixmap>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStatusBar>
#include <QStringList>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::LayerList;
using starbench::app::LayersPanel;
using starbench::app::MainWindow;
using starbench::app::ProcessIcon;
using starbench::app::ProcessIconHandle;
using starbench::app::ProcessIconLayer;
using starbench::app::ProcessIcons;
using starbench::app::ProcessIconWorkspace;
using starbench::app::ProcessWindow;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString path_text(const std::filesystem::path& path) {
    return QString::fromStdString(path.string());
}

/// A main window with an image of its own, opened from a file in the test's directory.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_icons_") + name)),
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
        starbench::save_image(starbench::app::test::linear_image(64, 48, 3), path);
        const auto before = window->image_windows().size();
        window->open_files({path_text(path)});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        REQUIRE(window->image_windows().size() == before + 1);
        return *window->image_windows().back();
    }

    ProcessIconWorkspace& icons() const { return window->process_icons(); }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    std::unique_ptr<MainWindow> window;
};

QMdiSubWindow* sub_window(QWidget* widget) {
    return qobject_cast<QMdiSubWindow*>(widget->parentWidget());
}

/// Drags the data over the widget and drops it there, as Qt delivers a drag and drop; returns
/// whether the drop was accepted.
bool drag_and_drop(QWidget& target, const QMimeData& data, QPoint point = {10, 10}) {
    QDragEnterEvent enter(point, Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(&target, &enter);
    if (!enter.isAccepted()) {
        return false;
    }
    QDragMoveEvent move(point, Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton,
                        Qt::NoModifier);
    QApplication::sendEvent(&target, &move);
    if (!move.isAccepted()) {
        return false;
    }
    QDropEvent drop(QPointF(point), Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(&target, &drop);
    return drop.isAccepted();
}

/// Sets the runner of drags of Keep as Icon while it lives.
struct HandleDrags {
    explicit HandleDrags(ProcessIconHandle::DragRunner runner) {
        ProcessIconHandle::set_drag_runner(std::move(runner));
    }
    ~HandleDrags() { ProcessIconHandle::set_drag_runner({}); }
    HandleDrags(const HandleDrags&) = delete;
    HandleDrags& operator=(const HandleDrags&) = delete;
    HandleDrags(HandleDrags&&) = delete;
    HandleDrags& operator=(HandleDrags&&) = delete;
};

/// Presses the left button on the widget, moves the pointer by by with the button held and
/// releases it there, as the mouse does.
void press_move_release(QWidget& widget, QPoint by) {
    const QPoint start(6, 6);
    const QPoint end = start + by;
    QMouseEvent press(QEvent::MouseButtonPress, start, widget.mapToGlobal(start), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    if (by != QPoint()) {
        QMouseEvent move(QEvent::MouseMove, end, widget.mapToGlobal(end), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&widget, &move);
    }
    QMouseEvent release(QEvent::MouseButtonRelease, end, widget.mapToGlobal(end), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
}

std::size_t steps(const ImageWindow& image) {
    return image.session().document().history_position();
}

std::string step_process(const ImageWindow& image, std::size_t index) {
    const auto history = image.session().document().history();
    REQUIRE(index < history.size());
    REQUIRE(history[index].process.has_value());
    return history[index].process->process;
}

void send_key(QWidget& widget, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
              const QString& text = {}) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers, text);
    QApplication::sendEvent(&widget, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers, text);
    QApplication::sendEvent(&widget, &release);
}

/// While it holds, every thread of the pool waits: a step that starts cannot run its work, so
/// that it is still running when the test acts.
class PoolGate {
  public:
    explicit PoolGate(QThreadPool& pool) : threads_(pool.maxThreadCount()) {
        for (int i = 0; i < threads_; ++i) {
            pool.start([this] {
                ++waiting_;
                gate_.acquire();
                ++left_;
            });
        }
        while (waiting_.load() < threads_) {
            QThread::yieldCurrentThread();
        }
    }
    PoolGate(const PoolGate&) = delete;
    PoolGate& operator=(const PoolGate&) = delete;
    PoolGate(PoolGate&&) = delete;
    PoolGate& operator=(PoolGate&&) = delete;
    /// Waits until every worker has left the gate: they use its members until then.
    ~PoolGate() {
        gate_.release(threads_);
        while (left_.load() < threads_) {
            QThread::yieldCurrentThread();
        }
    }

  private:
    int threads_;
    QSemaphore gate_;
    std::atomic<int> waiting_{0};
    std::atomic<int> left_{0};
};

} // namespace

TEST_CASE("process icons: kept from a process window and opened again",
          "[app][process_icons][main_window]") {
    Fixture fixture("keep");
    ProcessWindow* window = fixture.window->open_process_window(process("auto_stretch"));
    window->form().fold_section(QStringLiteral("Fine tuning"), false);
    auto* clipping = window->findChild<QDoubleSpinBox*>(QStringLiteral("shadow_clipping"));
    REQUIRE(clipping != nullptr);
    clipping->setValue(clipping->value() + clipping->singleStep() * 3);
    const starbench::ParameterSet parameters = window->form().parameters();

    // "Keep as Icon" in the window.
    REQUIRE(window->keep_button() != nullptr);
    window->keep_button()->click();
    ProcessIcons& icons = fixture.icons().icons();
    REQUIRE(icons.size() == 1);
    const ProcessIcons::Id kept = icons.entries().front().id;
    const ProcessIcons::Entry& entry = icons.entries().front();
    CHECK(entry.icon.name == QStringLiteral("Auto Stretch"));
    CHECK(entry.icon.parameters == parameters);
    CHECK(icons.selected(entry.id));
    CHECK(fixture.window->statusBar()->currentMessage().contains(QStringLiteral("Kept as")));
    // A second one gets a name of its own.
    window->keep_button()->click();
    CHECK(icons.entries().back().icon.name == QStringLiteral("Auto Stretch 2"));

    // The handle's drag carries the icon.
    const std::unique_ptr<QMimeData> dragged(window->keep_button()->mime_data());
    const auto reading = starbench::app::read_process_icons(
        dragged->data(QString::fromLatin1(starbench::app::process_icon_mime_type)));
    REQUIRE(reading.icons.size() == 1);
    CHECK(reading.icons.front().parameters == parameters);

    // Opened again: a new window with the parameters, the section of the changed advanced
    // parameter unfolded.
    ProcessWindow* opened = fixture.icons().open(kept);
    REQUIRE(opened != nullptr);
    CHECK(opened != window);
    CHECK(opened->form().parameters() == parameters);
    CHECK_FALSE(opened->form().section_folded(QStringLiteral("Fine tuning")));

    // Through the main window's interface, as the history panel uses it.
    starbench::ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.125);
    const ProcessIcons::Id id = fixture.window->add_process_icon(
        process("midtone_stretch"), midtone, QStringLiteral("From the history"));
    CHECK(icons.find(id)->icon.name == QStringLiteral("From the history"));
    CHECK(icons.find(id)->icon.parameters == midtone);
}

TEST_CASE("process icons: applied to an image through the interface and by dropping",
          "[app][process_icons][main_window]") {
    Fixture fixture("apply");
    ImageWindow& image = fixture.open();
    ProcessIconWorkspace& workspace = fixture.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);

    starbench::ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.3);
    const ProcessIcons::Id id =
        fixture.window->add_process_icon(process("midtone_stretch"), midtone, QStringLiteral("M"));

    // Through the interface (the context menu's "Apply to").
    CHECK(workspace.apply_to_active({id}));
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK(finished.at(0).at(0).toBool());
    CHECK(steps(image) == 1);
    CHECK(step_process(image, 0) == "midtone_stretch");
    REQUIRE(image.session().document().history()[0].process.has_value());
    CHECK(image.session().document().history()[0].process->parameter_set(
              process("midtone_stretch")) == midtone);

    // By dropping the icon onto the image window.
    const std::unique_ptr<QMimeData> data(workspace.layer().mime_data({id}));
    CHECK(drag_and_drop(*sub_window(&image), *data));
    REQUIRE(wait_until([&] { return finished.size() == 2; }));
    CHECK(finished.at(1).at(0).toBool());
    CHECK(steps(image) == 2);
    // Each applied icon is a step that undo takes back.
    CHECK(image.session().undo_description().has_value());

    // A busy image refuses, with the session's words.
    const ProcessIcons::Id crop =
        fixture.window->add_process_icon(process("crop"), process("crop").default_parameters());
    CHECK(workspace.apply_to_active({id}));
    CHECK_FALSE(workspace.apply_to_active({crop}));
    REQUIRE(wait_until([&] { return finished.size() == 4; }));
    bool refused_busy = false;
    for (const auto& arguments : finished) {
        if (!arguments.at(0).toBool()) {
            refused_busy = arguments.at(1).toString().contains(QStringLiteral("busy"));
        }
    }
    CHECK(refused_busy);
    CHECK(wait_until([&] { return !image.session().busy(); }));
    CHECK(steps(image) == 3);

    // Without an image the interface says so.
    fixture.window->close_image_window(&image);
    REQUIRE(wait_until([&] { return fixture.window->active_image_window() == nullptr; }));
    CHECK_FALSE(workspace.apply_to_active({id}));
    CHECK(workspace.last_message().contains(QStringLiteral("Open an image first")));
}

TEST_CASE("process icons: a sequence stops at the first step that fails",
          "[app][process_icons][main_window]") {
    Fixture fixture("sequence");
    ImageWindow& image = fixture.open();
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);

    // In reading order: gradient removal, then a crop beyond the image, then a stretch.
    starbench::ParameterSet beyond = process("crop").default_parameters();
    beyond.set("left", std::int64_t{5000});
    const auto first = icons.add(ProcessIcon{&process("gradient_removal"),
                                             process("gradient_removal").default_parameters(),
                                             QStringLiteral("Flatten"), QPoint(10, 10)});
    const auto second = icons.add(
        ProcessIcon{&process("crop"), beyond, QStringLiteral("Too far"), QPoint(200, 12)});
    const auto third = icons.add(ProcessIcon{&process("auto_stretch"),
                                             process("auto_stretch").default_parameters(),
                                             QStringLiteral("Stretch"), QPoint(10, 120)});
    const std::vector<ProcessIcons::Id> selection{third, second, first};
    icons.set_selection(selection);

    // The context menu offers them in order.
    std::unique_ptr<QMenu> menu(workspace.context_menu(icons.in_reading_order(selection)));
    auto* apply = menu->findChild<QAction*>(QStringLiteral("apply_icons"));
    REQUIRE(apply != nullptr);
    CHECK(apply->text().contains(QStringLiteral("3 Selected in Order")));
    apply->trigger();
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK_FALSE(finished.at(0).at(0).toBool());
    const QString message = finished.at(0).at(1).toString();
    INFO(message.toStdString());
    CHECK(message.contains(QStringLiteral("Step 2 of 3, the icon \"Too far\" (Crop)")));
    CHECK(message.contains(QStringLiteral("Applied before it")));
    CHECK(message.contains(QStringLiteral("\"Flatten\"")));
    CHECK(message.contains(QStringLiteral("Not applied after it: \"Stretch\".")));
    // The first step stays, the rest did not happen.
    CHECK(steps(image) == 1);
    CHECK(step_process(image, 0) == "gradient_removal");
    CHECK_FALSE(workspace.running());

    // Without the failing icon the sequence runs through, each icon a step, in reading order.
    const std::vector<ProcessIcons::Id> good{third, first};
    CHECK(workspace.apply_to_active(good));
    REQUIRE(wait_until([&] { return finished.size() == 2; }));
    CHECK(finished.at(1).at(0).toBool());
    CHECK(finished.at(1).at(1).toString().contains(QStringLiteral("\"Flatten\", \"Stretch\"")));
    CHECK(steps(image) == 3);
    CHECK(step_process(image, 1) == "gradient_removal");
    CHECK(step_process(image, 2) == "auto_stretch");

    // Dropped together onto the image, they run in the order of the drag.
    const std::unique_ptr<QMimeData> data(
        workspace.layer().mime_data(icons.in_reading_order(good)));
    CHECK(drag_and_drop(*sub_window(&image), *data));
    REQUIRE(wait_until([&] { return finished.size() == 3; }));
    CHECK(steps(image) == 5);

    // Closing the image during a sequence ends it with a message.
    CHECK(workspace.apply_to_active(good));
    fixture.window->close_image_window(&image);
    // The window goes at once, as on returning to the event loop, while the first step runs;
    // waiting in the test would let steps this small end first.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    REQUIRE(wait_until([&] { return finished.size() == 4; }));
    CHECK_FALSE(finished.at(3).at(0).toBool());
    CHECK_FALSE(workspace.running());
}

TEST_CASE("process icons: dropped onto process windows and the workspace",
          "[app][process_icons][main_window]") {
    Fixture fixture("drops");
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    ProcessIconLayer& layer = workspace.layer();

    // An icon dropped onto a window of its process loads its parameters there.
    starbench::ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.0625);
    midtone.set("black_point", 0.01);
    const auto id =
        fixture.window->add_process_icon(process("midtone_stretch"), midtone, QStringLiteral("M"));
    ProcessWindow* same = fixture.window->open_process_window(process("midtone_stretch"));
    ProcessWindow* other = fixture.window->open_process_window(process("crop"));
    const std::unique_ptr<QMimeData> data(layer.mime_data({id}));
    CHECK(drag_and_drop(*same->parentWidget(), *data));
    CHECK(same->form().parameters() == midtone);
    // The black point is no advanced setting: the white point's section stays folded.
    CHECK_FALSE(process("midtone_stretch").declaration().find_parameter("black_point")->advanced);
    CHECK(same->form().section_folded(QStringLiteral("Fine tuning")));
    // A window of another process does not take it.
    CHECK_FALSE(drag_and_drop(*other->parentWidget(), *data));
    CHECK(other->form().parameters() == process("crop").default_parameters());

    // Dropped onto the workspace from outside the layer (the handle of a process window): a new
    // icon where it lands.
    const std::unique_ptr<QMimeData> handle(same->keep_button()->mime_data());
    const std::size_t before = icons.size();
    CHECK(drag_and_drop(layer, *handle, QPoint(400, 300)));
    REQUIRE(icons.size() == before + 1);
    CHECK(icons.entries().back().icon.parameters == midtone);
    CHECK(icons.shown_rect(icons.entries().back()).contains(QPoint(400, 300)));

    // A process from the tool panel: an icon with the defaults.
    auto* from_panel = new QMimeData;
    from_panel->setData(QString::fromLatin1(starbench::app::process_mime_type), "crop");
    const std::unique_ptr<QMimeData> panel_data(from_panel);
    CHECK(drag_and_drop(layer, *panel_data, QPoint(600, 200)));
    CHECK(icons.entries().back().icon.process == &process("crop"));
    CHECK(icons.entries().back().icon.parameters == process("crop").default_parameters());

    // An unknown process and foreign data are not taken.
    QMimeData unknown;
    unknown.setData(QString::fromLatin1(starbench::app::process_mime_type), "no_such_process");
    const std::size_t count = icons.size();
    CHECK_FALSE(layer.drop(unknown, QPoint(5, 5), false));
    QMimeData text;
    text.setText(QStringLiteral("hello"));
    CHECK_FALSE(drag_and_drop(layer, text));
    CHECK(icons.size() == count);

    // A file of icons dropped onto the workspace is loaded.
    const QString file = path_text(fixture.directory / "shared.sbicons");
    const std::vector<ProcessIcons::Id> two{icons.entries().front().id, icons.entries().back().id};
    REQUIRE(icons.save(file, two).isEmpty());
    QMimeData files;
    files.setUrls({QUrl::fromLocalFile(file)});
    CHECK(drag_and_drop(layer, files));
    CHECK(icons.size() == count + 2);
    CHECK(icons.selection().size() == 2);

    // A broken file says what was not read and keeps what was.
    starbench::test::write_file(fixture.directory / "broken.sbicons", "{\"format\": 1}");
    workspace.load_files({path_text(fixture.directory / "broken.sbicons")});
    CHECK(workspace.last_message().contains(QStringLiteral("not a file of process icons")));
    CHECK(icons.size() == count + 2);
}

TEST_CASE("process icons: a process dragged from the tool panel onto an image",
          "[app][process_icons][tool_panel][main_window]") {
    Fixture fixture("panel_drop");
    ImageWindow& first = fixture.open("first.fits");
    ImageWindow& second = fixture.open("second.fits");
    CHECK(fixture.window->active_image_window() == &second);
    QMimeData data;
    data.setData(QString::fromLatin1(starbench::app::process_mime_type), "colour_balance");
    CHECK(drag_and_drop(*sub_window(&first), data));
    const auto windows = fixture.window->process_windows();
    REQUIRE(windows.size() == 1);
    CHECK(&windows.front()->process() == &process("colour_balance"));
    // Opened for that image, and fixed on it.
    CHECK(windows.front()->target() == &first.session());
    CHECK(windows.front()->pinned());
    fixture.window->activate(&second);
    CHECK(windows.front()->target() == &first.session());
    // Nothing was applied.
    CHECK(steps(first) == 0);
}

TEST_CASE("process icons: a command dragged from the tool panel",
          "[app][process_icons][tool_panel][main_window]") {
    Fixture fixture("panel_command_drop");
    ImageWindow& first = fixture.open("first.fits");
    ImageWindow& second = fixture.open("second.fits");
    const auto named = [](std::string_view identifier) {
        auto data = std::make_unique<QMimeData>();
        data->setData(QString::fromLatin1(starbench::app::process_mime_type),
                      QByteArray::fromStdString(std::string(identifier)));
        return data;
    };

    // An image takes a command that acts on the active image, the workspace one that keeps its
    // settings as icons; every other drop of a command is refused.
    std::size_t on_image = 0;
    std::size_t as_icon = 0;
    for (const auto& command : starbench::app::catalogue_commands()) {
        CAPTURE(std::string(command.identifier));
        const auto data = named(command.identifier);
        const bool icon = starbench::app::find_icon_command(command.identifier) != nullptr;
        CHECK(ProcessIconWorkspace::accepts(&first, *data) == command.on_image);
        CHECK(ProcessIconLayer::accepts(*data) == icon);
        on_image += command.on_image ? 1 : 0;
        as_icon += icon ? 1 : 0;
    }
    // Eight, and Display Stretch, which sets how the image is shown.
    CHECK(on_image == 9);
    CHECK(as_icon >= 7);
    const std::size_t count = fixture.icons().icons().size();
    CHECK_FALSE(drag_and_drop(*sub_window(&first), *named("integration")));
    CHECK_FALSE(drag_and_drop(*sub_window(&first), *named("combine_channels")));
    CHECK_FALSE(fixture.icons().layer().drop(*named("statistics"), QPoint(40, 40), false));
    CHECK_FALSE(fixture.icons().layer().drop(*named("no_such_entry"), QPoint(40, 40), false));
    CHECK(fixture.icons().icons().size() == count);

    // Plate Solve dropped on an image that is not the active one: that image becomes the active
    // one and the window opens for it, as choosing the entry would open it.
    REQUIRE(fixture.window->active_image_window() == &second);
    CHECK(fixture.window->command_window("plate_solve") == nullptr);
    CHECK(drag_and_drop(*sub_window(&first), *named("plate_solve")));
    CHECK(fixture.window->active_image_window() == &first);
    CHECK(fixture.window->command_window("plate_solve") != nullptr);
    CHECK(steps(first) == 0);
    CHECK(fixture.window->process_windows().empty());

    // Statistics follows the image it is dropped on, also when it was pinned to another.
    CHECK(drag_and_drop(*sub_window(&second), *named("statistics")));
    starbench::app::StatisticsWindow* statistics = fixture.window->statistics_window();
    REQUIRE(statistics != nullptr);
    CHECK(fixture.window->active_image_window() == &second);
    CHECK(statistics->session() == &second.session());
    statistics->pin(&second.session());
    CHECK(drag_and_drop(*sub_window(&first), *named("statistics")));
    CHECK(fixture.window->active_image_window() == &first);
    CHECK(statistics->pinned() == &first.session());
    CHECK(statistics->session() == &first.session());

    // Line Profile does the same, and leaves no icon on the workspace.
    CHECK(drag_and_drop(*sub_window(&second), *named("line_profile")));
    starbench::app::LineProfileWindow* profile = fixture.window->line_profile_window();
    REQUIRE(profile != nullptr);
    CHECK(profile->session() == &second.session());
    profile->pin(&second.session());
    CHECK(drag_and_drop(*sub_window(&first), *named("line_profile")));
    CHECK(profile->pinned() == &first.session());
    CHECK_FALSE(fixture.icons().layer().drop(*named("line_profile"), QPoint(40, 40), false));
    CHECK(fixture.icons().icons().size() == count);
    CHECK(steps(first) == 0);
    CHECK(steps(second) == 0);

    // On the workspace a command with icons becomes an icon with its defaults, as its window's
    // Keep as Icon makes one from a new window.
    for (const std::string_view identifier : {"plate_solve", "integration"}) {
        CAPTURE(std::string(identifier));
        const std::size_t before = fixture.icons().icons().size();
        CHECK(fixture.icons().layer().drop(*named(identifier), QPoint(60, 60), false));
        REQUIRE(fixture.icons().icons().size() == before + 1);
        const ProcessIcon& icon = fixture.icons().icons().entries().back().icon;
        CHECK(icon.process == nullptr);
        REQUIRE(icon.command != nullptr);
        CHECK(icon.command->identifier == identifier);
        const ProcessIcon standard =
            ProcessIcon::with_defaults(*starbench::app::find_icon_command(identifier));
        CHECK(icon.name == standard.name);
        CHECK(icon.fields == standard.fields);
    }
}

TEST_CASE("process icons: the context menu and the keyboard", "[app][process_icons][main_window]") {
    Fixture fixture("keyboard");
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    ProcessIconLayer& layer = workspace.layer();
    const auto a = icons.add(ProcessIcon::with_defaults(process("crop")));
    const auto b = icons.add(ProcessIcon::with_defaults(process("auto_stretch")));

    // The background menu, and the icon menu without an image.
    std::unique_ptr<QMenu> background(workspace.context_menu({}));
    CHECK(background->findChild<QAction*>(QStringLiteral("select_all_icons")) != nullptr);
    std::unique_ptr<QMenu> menu(workspace.context_menu({a}));
    auto* apply = menu->findChild<QAction*>(QStringLiteral("apply_icons"));
    REQUIRE(apply != nullptr);
    CHECK_FALSE(apply->isEnabled());
    CHECK(apply->text() == QStringLiteral("Apply: no image is open"));
    menu->findChild<QAction*>(QStringLiteral("duplicate_icons"))->trigger();
    CHECK(icons.size() == 3);
    const auto copy = icons.entries().back().id;
    CHECK(icons.selection() == std::vector<ProcessIcons::Id>{copy});
    std::unique_ptr<QMenu> copy_menu(workspace.context_menu({copy}));
    copy_menu->findChild<QAction*>(QStringLiteral("delete_icons"))->trigger();
    CHECK(icons.size() == 2);
    std::unique_ptr<QMenu> open_menu(workspace.context_menu({a}));
    open_menu->findChild<QAction*>(QStringLiteral("open_icon"))->trigger();
    CHECK(fixture.window->process_windows().size() == 1);

    // Keyboard: the arrow keys go from icon to icon, F2 renames, Delete deletes.
    layer.setFocus();
    layer.set_current(a);
    send_key(layer, Qt::Key_Right);
    CHECK(layer.current() == b);
    CHECK(icons.selection() == std::vector<ProcessIcons::Id>{b});
    send_key(layer, Qt::Key_F2);
    REQUIRE(layer.rename_field() != nullptr);
    QLineEdit* field = layer.rename_field();
    field->setText(QStringLiteral("Renamed by keyboard"));
    send_key(*field, Qt::Key_Return);
    CHECK(icons.find(b)->icon.name == QStringLiteral("Renamed by keyboard"));
    // Escape keeps the name.
    layer.start_rename(b);
    layer.rename_field()->setText(QStringLiteral("Not this"));
    send_key(*layer.rename_field(), Qt::Key_Escape);
    CHECK(icons.find(b)->icon.name == QStringLiteral("Renamed by keyboard"));
    // Ctrl with an arrow key moves the selection.
    const QPoint before = icons.shown_position(*icons.find(b));
    send_key(layer, Qt::Key_Up, Qt::ControlModifier);
    CHECK(icons.shown_position(*icons.find(b)) == before + QPoint(0, -8));
    send_key(layer, Qt::Key_A, Qt::ControlModifier, QStringLiteral("a"));
    CHECK(icons.selection().size() == 2);
    send_key(layer, Qt::Key_Escape);
    CHECK(icons.selection().empty());
    layer.set_current(a);
    send_key(layer, Qt::Key_Delete);
    CHECK(icons.find(a) == nullptr);
    send_key(layer, Qt::Key_Return);
}

TEST_CASE("process icons: the mouse selects, and the layer comes in front of the windows",
          "[app][process_icons][main_window]") {
    Fixture fixture("mouse");
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    ProcessIconLayer& layer = workspace.layer();
    const auto a = icons.add(ProcessIcon{&process("crop"), process("crop").default_parameters(),
                                         QStringLiteral("A"), QPoint(20, 20)});
    const auto b = icons.add(ProcessIcon{&process("crop"), process("crop").default_parameters(),
                                         QStringLiteral("B"), QPoint(200, 20)});
    const auto c = icons.add(ProcessIcon{&process("crop"), process("crop").default_parameters(),
                                         QStringLiteral("C"), QPoint(20, 300)});
    const auto mouse = [&](QEvent::Type type, QPoint point, Qt::MouseButtons buttons,
                           Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, QPointF(point), layer.mapToGlobal(QPointF(point)), button, buttons,
                          modifiers);
        QApplication::sendEvent(&layer, &event);
    };
    const QPoint centre_a = icons.shown_rect(*icons.find(a)).center();
    const QPoint centre_b = icons.shown_rect(*icons.find(b)).center();
    mouse(QEvent::MouseButtonPress, centre_a, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, centre_a, Qt::NoButton);
    CHECK(icons.selection() == std::vector<ProcessIcons::Id>{a});
    mouse(QEvent::MouseButtonPress, centre_b, Qt::LeftButton, Qt::ControlModifier);
    mouse(QEvent::MouseButtonRelease, centre_b, Qt::NoButton, Qt::ControlModifier);
    CHECK(icons.selection().size() == 2);
    // A rubber band from the empty background around a and c.
    mouse(QEvent::MouseButtonPress, QPoint(5, 5), Qt::LeftButton);
    mouse(QEvent::MouseMove, QPoint(60, 330), Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, QPoint(60, 330), Qt::NoButton);
    auto selected = icons.selection();
    std::sort(selected.begin(), selected.end());
    CHECK(selected == std::vector<ProcessIcons::Id>{a, c});
    // A click on the empty background clears it.
    mouse(QEvent::MouseButtonPress, QPoint(600, 200), Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, QPoint(600, 200), Qt::NoButton);
    CHECK(icons.selection().empty());
    // A double-click opens.
    QMouseEvent twice(QEvent::MouseButtonDblClick, QPointF(centre_a),
                      layer.mapToGlobal(QPointF(centre_a)), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(&layer, &twice);
    CHECK(fixture.window->process_windows().size() == 1);

    // Windows cover the icons; in front, the icons are over them until Escape.
    ImageWindow& image = fixture.open();
    QWidget* covering = sub_window(&image);
    covering->setGeometry(0, 0, layer.width(), layer.height());
    QWidget* viewport = fixture.window->workspace().viewport();
    CHECK(viewport->childAt(centre_a) != &layer);
    fixture.window->process_icons().in_front_action()->trigger();
    CHECK(layer.in_front());
    CHECK(viewport->childAt(centre_a) == &layer);
    send_key(layer, Qt::Key_Escape);
    CHECK_FALSE(layer.in_front());
    CHECK_FALSE(fixture.window->process_icons().in_front_action()->isChecked());
    CHECK(viewport->childAt(centre_a) != &layer);

    // Arrange puts them at the bottom, in reading order.
    fixture.window->process_icons().arrange_action()->trigger();
    CHECK(icons.in_reading_order(std::vector<ProcessIcons::Id>{c, b, a}) ==
          std::vector<ProcessIcons::Id>{a, b, c});
    for (const auto& entry : icons.entries()) {
        CHECK(icons.shown_rect(entry).bottom() >= layer.height() - 2 * 48);
    }
}

TEST_CASE("workspace: a double-click on the empty background asks for images to open",
          "[app][process_icons][main_window]") {
    Fixture fixture("background");
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    ProcessIconLayer& layer = workspace.layer();
    const auto id = icons.add(ProcessIcon{&process("crop"), process("crop").default_parameters(),
                                          QStringLiteral("A"), QPoint(20, 20)});
    const QSignalSpy asked(&workspace, &ProcessIconWorkspace::background_double_clicked);
    // File › Open asks for files (file_dialogs.h): the test notes the request and cancels it.
    // A modal dialog that opens all the same is noted and closed from its own event loop.
    starbench::app::test::FileRequests files;
    QStringList opened;
    QTimer closer;
    closer.setInterval(10);
    QObject::connect(&closer, &QTimer::timeout, &closer, [&] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            opened.append(QString::fromLatin1(dialog->metaObject()->className()));
            dialog->reject();
        }
    });
    closer.start();
    const auto twice = [&](QPoint point, Qt::MouseButton button) {
        QMouseEvent event(QEvent::MouseButtonDblClick, QPointF(point),
                          layer.mapToGlobal(QPointF(point)), button, button, Qt::NoModifier);
        QApplication::sendEvent(&layer, &event);
    };

    // On an icon it opens the icon, not the dialog.
    twice(icons.shown_rect(*icons.find(id)).center(), Qt::LeftButton);
    CHECK(asked.count() == 0);
    CHECK(opened.isEmpty());
    CHECK(files.requests.empty());
    CHECK(fixture.window->process_windows().size() == 1);
    // Another button does nothing.
    twice(QPoint(600, 200), Qt::RightButton);
    CHECK(asked.count() == 0);
    // On the empty background File > Open asks for files, and cancelling opens nothing.
    twice(QPoint(600, 200), Qt::LeftButton);
    CHECK(asked.count() == 1);
    CHECK(opened.isEmpty());
    REQUIRE(files.requests.size() == 1);
    CHECK(files.requests.front().mode == starbench::app::file_dialogs::Mode::open_files);
    CHECK(fixture.window->image_windows().empty());
}

TEST_CASE("process icons: restored when the main window is made again",
          "[app][process_icons][main_window]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_icons_restart");
    const QString store = path_text(directory / "data" / "process-icons.sbicons");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("icons-restart"));
    starbench::ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.2);
    {
        MainWindow window(pool, settings.settings);
        window.process_icons().use_store_file(store);
        window.add_process_icon(process("midtone_stretch"), midtone, QStringLiteral("Kept"));
        window.add_process_icon(process("crop"), process("crop").default_parameters());
        window.process_icons().icons().move(std::vector<std::pair<ProcessIcons::Id, QPoint>>{
            {window.process_icons().icons().entries().front().id, QPoint(77, 88)}});
    }
    MainWindow window(pool, settings.settings);
    CHECK(window.process_icons().icons().size() == 0);
    window.process_icons().use_store_file(store);
    const ProcessIcons& icons = window.process_icons().icons();
    REQUIRE(icons.size() == 2);
    CHECK(icons.entries().front().icon.name == QStringLiteral("Kept"));
    CHECK(icons.entries().front().icon.parameters == midtone);
    CHECK(*icons.entries().front().icon.position == QPoint(77, 88));
    CHECK(icons.entries().back().icon.name == QStringLiteral("Crop"));
}

TEST_CASE("process icons: kept from the moment the setting is switched on",
          "[app][process_icons][main_window]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_icons_switched_on");
    const QString store = path_text(directory / "data" / "process-icons.sbicons");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("icons-switched-on"));
    starbench::app::Settings& chosen = settings.settings;
    REQUIRE_FALSE(chosen.keep_process_icons());
    const auto names = [](const MainWindow& window) {
        QStringList list;
        for (const ProcessIcons::Entry& entry : window.process_icons().icons().entries()) {
            list << entry.icon.name;
        }
        return list;
    };
    // Icons made while keeping is off, then switched on and nothing else: kept at the end of
    // the run.
    {
        MainWindow window(pool, chosen);
        starbench::app::keep_icons_as_set(window.process_icons(), chosen, store);
        window.add_process_icon(process("invert"), process("invert").default_parameters(),
                                QStringLiteral("First"));
        window.add_process_icon(process("crop"), process("crop").default_parameters(),
                                QStringLiteral("Second"));
        CHECK_FALSE(QFileInfo::exists(store));
        chosen.set_keep_process_icons(true);
    }
    REQUIRE(QFileInfo::exists(store));
    {
        MainWindow window(pool, chosen);
        starbench::app::keep_icons_as_set(window.process_icons(), chosen, store);
        CHECK(names(window) == QStringList{QStringLiteral("First"), QStringLiteral("Second")});
        // Off and on again in the same run: the file is not read into the workspace a second
        // time.
        chosen.set_keep_process_icons(false);
        chosen.set_keep_process_icons(true);
        CHECK(names(window) == QStringList{QStringLiteral("First"), QStringLiteral("Second")});
        // Switched on over an empty workspace: the file's icons are neither loaded nor
        // overwritten with none.
        chosen.set_keep_process_icons(false);
        ProcessIcons& icons = window.process_icons().icons();
        std::vector<ProcessIcons::Id> all;
        for (const ProcessIcons::Entry& entry : icons.entries()) {
            all.push_back(entry.id);
        }
        icons.remove(all);
        chosen.set_keep_process_icons(true);
        CHECK(icons.size() == 0);
    }
    MainWindow window(pool, chosen);
    starbench::app::keep_icons_as_set(window.process_icons(), chosen, store);
    CHECK(names(window) == QStringList{QStringLiteral("First"), QStringLiteral("Second")});
    // Switched on with other icons than the file's: it is copied before they replace its icons,
    // and the user is told where the copy is.
    chosen.set_keep_process_icons(false);
    window.add_process_icon(process("invert"), process("invert").default_parameters(),
                            QStringLiteral("Third"));
    chosen.set_keep_process_icons(true);
    window.process_icons().icons().write_store();
    CHECK(window.process_icons().last_message().contains(QStringLiteral("is kept as")));
    CHECK(QFileInfo(store)
              .dir()
              .entryList({QStringLiteral("process-icons-unread-*.sbicons")})
              .size() == 1);
}

TEST_CASE("process icons: an icon applied to an image runs in the window of its process",
          "[app][process_icons][main_window]") {
    Fixture fixture("through_window");
    ImageWindow& first = fixture.open("first.fits");
    ImageWindow& second = fixture.open("second.fits");
    REQUIRE(fixture.window->active_image_window() == &second);
    ProcessIconWorkspace& workspace = fixture.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    starbench::ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.3);
    const ProcessIcons::Id id =
        fixture.window->add_process_icon(process("midtone_stretch"), midtone, QStringLiteral("M"));

    // Dropped on the image that is not active: the window of the process opens with the icon's
    // settings, fixed on that image, and runs the step there; it stays open afterwards.
    const std::unique_ptr<QMimeData> data(workspace.layer().mime_data({id}));
    CHECK(drag_and_drop(*sub_window(&first), *data));
    REQUIRE(fixture.window->process_windows().size() == 1);
    ProcessWindow* window = fixture.window->process_windows().front();
    CHECK(&window->process() == &process("midtone_stretch"));
    CHECK(window->form().parameters() == midtone);
    CHECK(window->target() == &first.session());
    CHECK(window->pinned());
    CHECK(fixture.window->floating_window_of(window) != nullptr);
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK(finished.at(0).at(0).toBool());
    CHECK(steps(first) == 1);
    CHECK(steps(second) == 0);
    CHECK(fixture.window->process_windows() == std::vector<ProcessWindow*>{window});
    CHECK_FALSE(window->message_label()->text().isEmpty());

    // A second drop of another icon of the process reuses the window, also minimised, and the
    // status line says that its settings were replaced.
    window->form().set_parameters(process("midtone_stretch").default_parameters());
    fixture.window->minimise_process_window(window);
    QApplication::processEvents();
    starbench::ParameterSet darker = midtone;
    darker.set("midtone", 0.6);
    const ProcessIcons::Id other =
        fixture.window->add_process_icon(process("midtone_stretch"), darker, QStringLiteral("D"));
    const std::unique_ptr<QMimeData> again(workspace.layer().mime_data({other}));
    CHECK(drag_and_drop(*sub_window(&second), *again));
    CHECK(fixture.window->statusBar()->currentMessage().contains(QStringLiteral("replaced")));
    CHECK(fixture.window->process_windows() == std::vector<ProcessWindow*>{window});
    CHECK(fixture.window->floating_window_of(window) != nullptr);
    CHECK(window->form().parameters() == darker);
    CHECK(window->target() == &second.session());
    REQUIRE(wait_until([&] { return finished.size() == 2; }));
    CHECK(finished.at(1).at(0).toBool());
    CHECK(steps(second) == 1);
    REQUIRE(second.session().document().history()[0].process.has_value());
    CHECK(second.session().document().history()[0].process->parameter_set(
              process("midtone_stretch")) == darker);
}

TEST_CASE("process icons: several icons run one after the other, each in its window",
          "[app][process_icons][main_window]") {
    Fixture fixture("several_windows");
    ImageWindow& image = fixture.open();
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    const auto flatten = icons.add(ProcessIcon{&process("gradient_removal"),
                                               process("gradient_removal").default_parameters(),
                                               QStringLiteral("Flatten"), QPoint(10, 10)});
    const auto stretch = icons.add(ProcessIcon{&process("auto_stretch"),
                                               process("auto_stretch").default_parameters(),
                                               QStringLiteral("Stretch"), QPoint(200, 10)});
    const auto invert =
        icons.add(ProcessIcon{&process("invert"), process("invert").default_parameters(),
                              QStringLiteral("Invert"), QPoint(400, 10)});
    // Each step starts once the one before has ended, in the order of the drag.
    std::vector<std::string> started;
    QObject::connect(&image.session(), &starbench::app::ImageSession::step_started,
                     [&](QObject* owner, const QString&) {
                         auto* window = qobject_cast<ProcessWindow*>(owner);
                         started.push_back(window != nullptr
                                               ? window->process().declaration().identifier
                                               : std::string("run"));
                     });
    const std::unique_ptr<QMimeData> data(workspace.layer().mime_data({flatten, stretch, invert}));
    CHECK(drag_and_drop(*sub_window(&image), *data));
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK(finished.at(0).at(0).toBool());
    CHECK(steps(image) == 3);
    CHECK(step_process(image, 0) == "gradient_removal");
    CHECK(step_process(image, 1) == "auto_stretch");
    CHECK(step_process(image, 2) == "invert");
    CHECK(started == std::vector<std::string>{"gradient_removal", "auto_stretch", "run"});
    // The windows of the processes with settings stay open; Invert has none.
    const auto windows = fixture.window->process_windows();
    REQUIRE(windows.size() == 2);
    CHECK(&windows[0]->process() == &process("gradient_removal"));
    CHECK(&windows[1]->process() == &process("auto_stretch"));
    for (ProcessWindow* window : windows) {
        CHECK(window->target() == &image.session());
        CHECK_FALSE(window->step_running());
    }
}

TEST_CASE("process icons: a sequence goes on when the window of its step is closed",
          "[app][process_icons][main_window]") {
    Fixture fixture("window_closed");
    ImageWindow& image = fixture.open();
    ProcessIconWorkspace& workspace = fixture.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    const ProcessIcon flatten{&process("gradient_removal"),
                              process("gradient_removal").default_parameters(),
                              QStringLiteral("Flatten"), QPoint(10, 10)};
    const ProcessIcon invert{&process("invert"), process("invert").default_parameters(),
                             QStringLiteral("Invert"), QPoint(200, 10)};
    {
        const PoolGate gate(fixture.pool);
        REQUIRE(workspace.apply(image.session(), {flatten, invert}));
        REQUIRE(image.session().busy());
        REQUIRE(fixture.window->process_windows().size() == 1);
        const QPointer<ProcessWindow> window = fixture.window->process_windows().front();
        auto* floating = fixture.window->floating_window_of(window);
        REQUIRE(floating != nullptr);
        // Closed while its step runs: the step goes on, and the run with it.
        floating->close();
        REQUIRE(wait_until([&] { return window == nullptr; }));
        CHECK(image.session().busy());
        CHECK(workspace.running());
    }
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK(finished.at(0).at(0).toBool());
    CHECK_FALSE(workspace.running());
    CHECK(steps(image) == 2);
    CHECK(step_process(image, 0) == "gradient_removal");
    CHECK(step_process(image, 1) == "invert");
}

TEST_CASE("process icons: the render for a new device choice does not stop a sequence",
          "[app][process_icons][gpu]") {
    Fixture fixture("device_render");
    ImageWindow& image = fixture.open();
    if (fixture.window->devices().devices().devices.empty()) {
        SKIP("no usable GPU device");
    }
    fixture.window->devices().choose(std::nullopt);
    ImageSession& session = image.session();
    // An adjustment layer whose render follows the accuracy of the device (its fast variant may
    // be kept), above the pixels the icons act on.
    const starbench::LayerId pixels = session.document().active_layer();
    starbench::ParameterSet stretch = process("masked_stretch").default_parameters();
    stretch.set("steps", std::int64_t{300});
    // Up to 1, so that the sky of the inverted image is sky to it too.
    stretch.set("background_ceiling", 1.0);
    QObject user;
    REQUIRE(session.add_adjustment_layer(&user, process("masked_stretch"), stretch));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.set_active_layer(&user, pixels));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().depends_on_accuracy());
    const std::size_t before = steps(image);

    ProcessIconWorkspace& workspace = fixture.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    const ProcessIcon invert{&process("invert"), process("invert").default_parameters(),
                             QStringLiteral("Invert"), QPoint(10, 10)};
    REQUIRE(workspace.apply(session, {invert, invert}));
    REQUIRE(session.busy());
    // The device chosen while the first icon runs: its render follows that step, before the
    // second icon would start; the second waits for it.
    fixture.window->devices().choose(starbench::test::device_under_test());
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    INFO(finished.at(0).at(1).toString().toStdString());
    CHECK(finished.at(0).at(0).toBool());
    CHECK(steps(image) == before + 2);
    REQUIRE(wait_until([&] {
        return !session.busy() && session.document().last_render_statistics().device_layers > 0;
    }));
}

TEST_CASE("process icons: the window of an icon shows its progress, and Cancel stops it",
          "[app][process_icons][external]") {
    // The fake DeepSNR reports progress, then waits long enough to be cancelled.
    struct FakeTool {
        FakeTool() {
            starbench::set_external_tool_path("deepsnr",
                                              std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
            qputenv("STARBENCH_FAKE_TOOL", "progress,sleep=30000");
            starbench::app::test::accept_licence("deepsnr");
        }
        ~FakeTool() {
            starbench::app::test::withdraw_licences();
            starbench::set_external_tool_path("deepsnr", {});
            qunsetenv("STARBENCH_FAKE_TOOL");
        }
        FakeTool(const FakeTool&) = delete;
        FakeTool& operator=(const FakeTool&) = delete;
        FakeTool(FakeTool&&) = delete;
        FakeTool& operator=(FakeTool&&) = delete;
    };
    // The main window applies the stored programs, none: the fake tool is set after it.
    Fixture fixture("progress");
    const FakeTool tool;
    const std::filesystem::path path = fixture.directory / "large.fits";
    starbench::save_image(starbench::app::test::linear_image(600, 520, 3), path);
    fixture.window->open_files({path_text(path)});
    REQUIRE(wait_until([&] { return fixture.window->files_opening() == 0; }));
    ImageWindow& image = *fixture.window->active_image_window();
    ProcessIconWorkspace& workspace = fixture.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    const ProcessIcons::Id id =
        fixture.window->add_process_icon(process("deepsnr_noise_reduction"),
                                         process("deepsnr_noise_reduction").default_parameters());

    // Applied from the icon's menu: the window opens and shows the progress and Cancel.
    std::unique_ptr<QMenu> menu(workspace.context_menu({id}));
    auto* apply = menu->findChild<QAction*>(QStringLiteral("apply_icons"));
    REQUIRE(apply != nullptr);
    apply->trigger();
    REQUIRE(fixture.window->process_windows().size() == 1);
    ProcessWindow* window = fixture.window->process_windows().front();
    REQUIRE(wait_until([&] { return window->percent_label()->text().endsWith(QLatin1Char('%')); }));
    CHECK(window->progress_bar()->isVisible());
    CHECK(window->progress_bar()->value() > 0);
    CHECK(window->cancel_button()->isVisible());
    CHECK_FALSE(window->message_label()->text().isEmpty());
    CHECK(workspace.running());

    // Cancel in the window stops the icon's step: the run ends, the image stays as it was.
    window->cancel_button()->click();
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK_FALSE(finished.at(0).at(0).toBool());
    CHECK_FALSE(workspace.running());
    CHECK(wait_until([&] { return !image.session().busy(); }));
    CHECK(steps(image) == 0);
    CHECK(window->apply_button()->isVisible());
}

TEST_CASE("process icons: saved to a file and loaded from files the user chooses",
          "[app][process_icons][file_dialogs]") {
    namespace file_dialogs = starbench::app::file_dialogs;
    Fixture fixture("save_load");
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    (void)icons.add(ProcessIcon{&process("crop"), process("crop").default_parameters(),
                                QStringLiteral("Trim"), QPoint(20, 20)});
    starbench::app::test::FileRequests requests;
    const QString filter = QStringLiteral("Process icons (*.sbicons)");
    // A name without the extension gets it.
    const std::filesystem::path saved = fixture.directory / "kept";
    requests.answer = {{path_text(saved)}, {}};
    workspace.save_with_dialog(true);
    REQUIRE(requests.requests.size() == 1);
    CHECK(requests.requests[0].mode == file_dialogs::Mode::save_file);
    CHECK(requests.requests[0].title == QStringLiteral("Save Process Icons"));
    CHECK(requests.requests[0].filter == filter);
    CHECK(requests.requests[0].parent == fixture.window.get());
    const std::filesystem::path file = fixture.directory / "kept.sbicons";
    REQUIRE(std::filesystem::exists(file));
    // Loading adds the icons of the files chosen; a cancel loads nothing.
    requests.answer = {};
    workspace.load_with_dialog();
    REQUIRE(requests.requests.size() == 2);
    CHECK(requests.requests[1].mode == file_dialogs::Mode::open_files);
    CHECK(requests.requests[1].title == QStringLiteral("Load Process Icons"));
    CHECK(requests.requests[1].filter == filter);
    CHECK(icons.size() == 1);
    requests.answer = {{path_text(file)}, {}};
    workspace.load_with_dialog();
    CHECK(icons.size() == 2);
}

TEST_CASE("process icons: a file of a newer version is told on loading and asked about on saving",
          "[app][process_icons][file_dialogs]") {
    Fixture fixture("newer_file");
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    (void)icons.add(ProcessIcon{&process("crop"), process("crop").default_parameters(),
                                QStringLiteral("Trim"), QPoint(20, 20)});
    const std::filesystem::path file = fixture.directory / "newer.sbicons";
    const std::filesystem::path other = fixture.directory / "other.sbicons";
    REQUIRE(icons.save(path_text(file)).isEmpty());
    std::string newer = starbench::test::read_file(file);
    const std::string own = "\"format_version\": \"1.6\"";
    REQUIRE(newer.find(own) != std::string::npos);
    newer.replace(newer.find(own), own.size(), "\"format_version\": \"1.99\"");
    starbench::test::write_file(file, newer);

    workspace.load_files({path_text(file)});
    CHECK(icons.size() == 2);
    CHECK(workspace.last_message().contains(QStringLiteral("format version 1.99")));

    // Each question is answered with the first button whose text is given, in turn.
    starbench::app::test::FileRequests requests;
    requests.answer = {{path_text(file)}, {}};
    QStringList answers;
    QStringList asked;
    QTimer answerer;
    answerer.setInterval(10);
    QObject::connect(&answerer, &QTimer::timeout, &answerer, [&] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (box == nullptr) {
            return;
        }
        asked << box->text();
        if (answers.isEmpty()) {
            box->reject();
            return;
        }
        const QString wanted = answers.takeFirst();
        if (wanted == QStringLiteral("save")) {
            box->button(QMessageBox::Save)->click();
        } else if (wanted == QStringLiteral("cancel")) {
            box->button(QMessageBox::Cancel)->click();
        } else {
            requests.answer = {{path_text(other)}, {}};
            for (QAbstractButton* button : box->buttons()) {
                if (box->buttonRole(button) == QMessageBox::ActionRole) {
                    button->click();
                    return;
                }
            }
        }
    });
    answerer.start();

    // The question about replacing, then the one about the newer version.
    answers = {QStringLiteral("save"), QStringLiteral("cancel")};
    workspace.save_with_dialog(true);
    REQUIRE(asked.size() == 2);
    CHECK(asked.back().contains(QStringLiteral("format version 1.99")));
    CHECK(starbench::test::read_file(file) == newer);
    // Save As asks for a name again; the new file is written, the newer one stays.
    answers = {QStringLiteral("save"), QStringLiteral("other")};
    workspace.save_with_dialog(true);
    CHECK(asked.size() == 4);
    CHECK(requests.requests.size() == 3);
    CHECK(starbench::test::read_file(file) == newer);
    CHECK(std::filesystem::exists(other));
    // A file of this version is replaced after the one question.
    answers = {QStringLiteral("save")};
    workspace.save_with_dialog(true);
    CHECK(asked.size() == 5);
    // Save replaces the newer file.
    requests.answer = {{path_text(file)}, {}};
    answers = {QStringLiteral("save"), QStringLiteral("save")};
    workspace.save_with_dialog(true);
    CHECK(asked.size() == 7);
    CHECK(starbench::test::read_file(file).find("1.99") == std::string::npos);
}

TEST_CASE("process icons: Keep as Icon dragged onto the workspace, an image and windows",
          "[app][process_icons][main_window]") {
    Fixture fixture("keep_dragged");
    ImageWindow& image = fixture.open();
    ProcessIconWorkspace& workspace = fixture.icons();
    ProcessIcons& icons = workspace.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);

    ProcessWindow* window = fixture.window->open_process_window(process("midtone_stretch"));
    starbench::ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.2);
    window->form().set_parameters(midtone);
    ProcessIconHandle& handle = *window->keep_button();
    handle.window()->activateWindow();
    REQUIRE(handle.isVisible());
    const QPoint far(QApplication::startDragDistance() + 4, 0);

    // Where the drag lets go, and what it carried.
    QWidget* target = nullptr;
    QPoint point(10, 10);
    int drags = 0;
    QPixmap picture;
    QPoint hot_spot;
    bool taken = false;
    const HandleDrags runner([&](QDrag& drag) {
        ++drags;
        picture = drag.pixmap();
        hot_spot = drag.hotSpot();
        CHECK(ProcessIconHandle::dragged() == &handle);
        taken = target != nullptr && drag_and_drop(*target, *drag.mimeData(), point);
        return taken ? Qt::CopyAction : Qt::IgnoreAction;
    });

    // A press and a release without moving is the click: the icon in a free place.
    press_move_release(handle, QPoint());
    CHECK(drags == 0);
    REQUIRE(icons.size() == 1);
    CHECK(icons.entries().back().icon.parameters == midtone);
    CHECK(fixture.window->statusBar()->currentMessage().contains(QStringLiteral("Kept as")));
    icons.remove(std::vector<ProcessIcons::Id>{icons.entries().back().id});

    // Onto the workspace: the icon where it lands, the picture of the icon held at its middle.
    target = &workspace.layer();
    point = QPoint(420, 260);
    press_move_release(handle, far);
    CHECK(drags == 1);
    CHECK(taken);
    REQUIRE(icons.size() == 1);
    CHECK(icons.entries().back().icon.process == &process("midtone_stretch"));
    CHECK(icons.entries().back().icon.parameters == midtone);
    const QPoint middle(ProcessIcons::icon_size.width() / 2, ProcessIcons::icon_size.height() / 2);
    CHECK(icons.shown_position(icons.entries().back()) == point - middle);
    CHECK(picture.deviceIndependentSize().toSize() == ProcessIcons::icon_size);
    CHECK(hot_spot == middle);
    CHECK(ProcessIconHandle::dragged() == nullptr);

    // Onto the image: one step with the window's settings, and no icon.
    target = sub_window(&image);
    press_move_release(handle, far);
    CHECK(taken);
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK(finished.at(0).at(0).toBool());
    CHECK(steps(image) == 1);
    CHECK(step_process(image, 0) == "midtone_stretch");
    CHECK(image.session().document().history()[0].process->parameter_set(
              process("midtone_stretch")) == midtone);
    CHECK(icons.size() == 1);

    // Onto another window of the same process: it takes the settings.
    ProcessWindow* other = fixture.window->open_process_window(process("midtone_stretch"));
    REQUIRE(other != window);
    // It opens with the settings of the last step; the defaults, so that the drop is seen.
    other->form().set_parameters(process("midtone_stretch").default_parameters());
    REQUIRE(other->form().parameters() != midtone);
    target = other->parentWidget();
    point = QPoint(10, 10);
    press_move_release(handle, far);
    CHECK(taken);
    CHECK(other->form().parameters() == midtone);

    // Its own window, a window of another process and Escape (a drag that lets go nowhere):
    // nothing happens.
    other->form().set_parameters(process("midtone_stretch").default_parameters());
    ProcessWindow* crop = fixture.window->open_process_window(process("crop"));
    for (QWidget* nowhere :
         {window->parentWidget(), crop->parentWidget(), static_cast<QWidget*>(nullptr)}) {
        target = nowhere;
        press_move_release(handle, far);
        CHECK_FALSE(taken);
    }
    CHECK(drags == 6);
    CHECK(icons.size() == 1);
    CHECK(steps(image) == 1);
    CHECK(finished.size() == 1);
    CHECK(window->form().parameters() == midtone);
    CHECK(crop->form().parameters() == process("crop").default_parameters());
    CHECK(other->form().parameters() == process("midtone_stretch").default_parameters());

    // Settings that fail the process's check start no drag: the drag keeps the icon as a click
    // does, with its message, and nothing is dropped.
    starbench::ParameterSet crossed = midtone;
    crossed.set("black_point", 0.6);
    crossed.set("white_point", 0.4);
    window->form().set_parameters(crossed);
    REQUIRE(process("midtone_stretch").check(window->form().parameters()).has_value());
    fixture.window->statusBar()->clearMessage();
    target = sub_window(&image);
    press_move_release(handle, far);
    CHECK(drags == 6);
    REQUIRE(icons.size() == 2);
    CHECK(icons.entries().back().icon.parameters == window->form().parameters());
    CHECK(fixture.window->statusBar()->currentMessage().contains(QStringLiteral("Kept as")));
    CHECK(steps(image) == 1);
}

TEST_CASE("process icons: a process dropped on the layers panel becomes an adjustment layer",
          "[app][process_icons][layers]") {
    Fixture fixture("adjustment_drops");
    ImageWindow& image = fixture.open();
    ImageSession& session = image.session();
    fixture.window->activate(&image);
    QApplication::processEvents();
    LayersPanel& panel = fixture.window->layers_panel();
    REQUIRE(panel.session() == &session);
    LayerList& list = *panel.list();
    const starbench::Document& document = session.document();
    const starbench::LayerId base = document.active_layer();
    std::size_t step_count = document.history_position();

    const auto row_point = [&](starbench::LayerId layer) {
        const int row = panel.model().row_of(layer);
        REQUIRE(row >= 0);
        return list.visualRect(panel.model().index(row, 0)).center();
    };
    const QPoint empty_part(20, list.viewport()->height() - 3);
    REQUIRE_FALSE(list.indexAt(empty_part).isValid());
    // Drops the data and waits for the step; returns the new layer, the active one.
    const auto drop = [&](const QMimeData& data, QPoint point) {
        REQUIRE(drag_and_drop(*list.viewport(), data, point));
        ++step_count;
        REQUIRE(wait_until(
            [&] { return !session.busy() && document.history_position() == step_count; }));
        const starbench::LayerId made = document.active_layer();
        CHECK(document.layer(made).kind() == starbench::LayerKind::adjustment);
        return made;
    };
    const auto above = [&](starbench::LayerId upper, starbench::LayerId lower) {
        return document.position_of(upper) == document.position_of(lower) + 1 &&
               document.layer(upper).parent() == document.layer(lower).parent();
    };

    // The button Keep as Icon of a process window, onto the row of the image's layer: the layer
    // directly above it, with the window's settings.
    ProcessWindow* window = fixture.window->open_process_window(process("midtone_stretch"));
    starbench::ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.2);
    window->form().set_parameters(midtone);
    const std::unique_ptr<QMimeData> from_button(window->keep_button()->mime_data());
    const std::size_t windows_before = fixture.window->process_windows().size();
    const starbench::LayerId first = drop(*from_button, row_point(base));
    CHECK(above(first, base));
    CHECK(document.layer(first).process() == &process("midtone_stretch"));
    CHECK(*document.layer(first).parameters() == midtone);
    // As after New Adjustment Layer, its process window opens bound to it.
    REQUIRE(
        wait_until([&] { return fixture.window->process_windows().size() == windows_before + 1; }));
    CHECK(fixture.window->process_windows().back()->adjustment_layer() == first);

    // An icon of the workspace onto the empty part: at the top, with the icon's settings.
    starbench::ParameterSet stretched = process("midtone_stretch").default_parameters();
    stretched.set("midtone", 0.35);
    const ProcessIcons::Id id = fixture.window->add_process_icon(process("midtone_stretch"),
                                                                 stretched, QStringLiteral("S"));
    const std::unique_ptr<QMimeData> from_workspace(fixture.icons().layer().mime_data({id}));
    const starbench::LayerId second = drop(*from_workspace, empty_part);
    CHECK(document.position_of(second) == document.layer_count() - 1);
    CHECK(*document.layer(second).parameters() == stretched);

    // A process of the tool panel onto a row, and onto the empty part: with its defaults.
    QMimeData from_panel;
    from_panel.setData(QString::fromLatin1(starbench::app::process_mime_type), "midtone_stretch");
    const starbench::LayerId third = drop(from_panel, row_point(base));
    CHECK(above(third, base));
    CHECK(above(first, third));
    CHECK(*document.layer(third).parameters() == process("midtone_stretch").default_parameters());
    const starbench::LayerId fourth = drop(from_panel, empty_part);
    CHECK(above(fourth, second));
    // The button and an icon onto the other place too.
    CHECK(above(drop(*from_button, empty_part), fourth));
    const starbench::LayerId sixth = drop(*from_workspace, row_point(first));
    CHECK(above(sixth, first));
    CHECK(*document.layer(sixth).parameters() == stretched);

    // Undo takes the last one away.
    const std::size_t layers = document.layer_count();
    session.undo(nullptr);
    --step_count;
    REQUIRE(
        wait_until([&] { return !session.busy() && document.history_position() == step_count; }));
    CHECK(document.layer_count() == layers - 1);
    CHECK_FALSE(document.contains(sixth));

    // What cannot be an adjustment layer is refused with the reason, and nothing is added: a
    // process that changes the size, a command's icon, several icons at once.
    QMimeData crop;
    crop.setData(QString::fromLatin1(starbench::app::process_mime_type), "crop");
    CHECK(drag_and_drop(*list.viewport(), crop, row_point(base)));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(panel.message_label()->text().contains(QStringLiteral("cannot be an adjustment layer")));
    const ProcessIcons::Id command = fixture.icons().icons().add(
        ProcessIcon::with_defaults(*starbench::app::find_icon_command("integration")));
    const std::unique_ptr<QMimeData> of_command(fixture.icons().layer().mime_data({command}));
    CHECK(drag_and_drop(*list.viewport(), *of_command, row_point(base)));
    CHECK(panel.message_label()->text().contains(QStringLiteral("is a command")));
    const std::unique_ptr<QMimeData> several(fixture.icons().layer().mime_data({id, id}));
    CHECK(drag_and_drop(*list.viewport(), *several, empty_part));
    CHECK(panel.message_label()->text().contains(QStringLiteral("one at a time")));
    CHECK(document.layer_count() == layers - 1);
    CHECK(document.history_position() == step_count);
}
