// SPDX-License-Identifier: GPL-3.0-or-later

// The image window in the main window's workspace: the strip with the name tab and the four view
// commands, names of images (renaming, unique names, Save As), and copies made by dragging the
// name tab or by Duplicate.

#include "app_test_support.h"
#include "file_io.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "image_window_strip.h"
#include "layers_panel.h"
#include "main_window.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "selection_menu.h"
#include "style.h"
#include "target_line.h"
#include "test_support.h"
#include "title_bar_contents.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QDrag>
#include <QDropEvent>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalSpy>
#include <QStyle>
#include <QStyleOptionTitleBar>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

using starbench::Image;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::StepResult;
using starbench::app::ViewCommand;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

/// In Qt's form, with '/' also on Windows, as the file dialog gives paths.
QString text_of(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

/// A main window of 1366 by 768 on the offscreen platform, and a directory for its files.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_image_window_") + name)),
          settings(QStringLiteral("image-window-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    /// Writes the image into the directory (a path relative to it) and opens it.
    ImageWindow& open(const Image& image, const std::string& file) {
        const auto path = directory / file;
        std::filesystem::create_directories(path.parent_path());
        starbench::save_image(image, path);
        window.open_files({text_of(path)});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageWindow* opened = window.active_image_window();
        REQUIRE(opened != nullptr);
        settle();
        return *opened;
    }

    static void settle() {
        for (int i = 0; i < 3; ++i) {
            QApplication::processEvents();
        }
    }

    [[nodiscard]] QRect area() const {
        return QRect(QPoint(0, 0), window.workspace().viewport()->size());
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

QMdiSubWindow& sub_of(ImageWindow& window) {
    QMdiSubWindow* sub = window.sub_window();
    REQUIRE(sub != nullptr);
    return *sub;
}

/// What the frame, the strip and the status line take around the view.
QSize around_view(ImageWindow& window) { return sub_of(window).size() - window.view().size(); }

/// Runs a step of a session and waits for it.
StepResult run_step(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    std::optional<StepResult> result;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* who, const StepResult& value) {
                         if (who == &owner) {
                             result = value;
                         }
                     });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return result.has_value(); }));
    return *result;
}

/// Delivers a drag as Qt does: to the widget of the workspace under the point that takes drops
/// (or one of its parents), entering, moving and dropping; returns the action of the drop.
Qt::DropAction deliver(QDrag& drag, QWidget& viewport, QPoint point) {
    QWidget* target = viewport.childAt(point);
    if (target == nullptr) {
        target = &viewport;
    }
    while (target != nullptr && !target->acceptDrops()) {
        target = target->parentWidget();
    }
    if (target == nullptr) {
        return Qt::IgnoreAction;
    }
    const QPoint local = target->mapFrom(&viewport, point);
    QDragEnterEvent enter(local, Qt::CopyAction, drag.mimeData(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &enter);
    if (!enter.isAccepted()) {
        return Qt::IgnoreAction;
    }
    QDragMoveEvent move(local, Qt::CopyAction, drag.mimeData(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &move);
    if (!move.isAccepted()) {
        // Qt keeps a plain pointer to the widget that accepted the drag until a leave or a drop.
        // Without the leave the pointer outlives the window, and a leave sent by a later test goes
        // to a deleted widget.
        QDragLeaveEvent leave;
        QApplication::sendEvent(target, &leave);
        return Qt::IgnoreAction;
    }
    QDropEvent drop(QPointF(local), Qt::CopyAction, drag.mimeData(), Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(target, &drop);
    return drop.isAccepted() ? drop.dropAction() : Qt::IgnoreAction;
}

/// Sets the drag runner of image windows for the life of the object.
struct DragRunner {
    explicit DragRunner(ImageWindow::DragRunner runner) {
        ImageWindow::set_drag_runner(std::move(runner));
    }
    ~DragRunner() { ImageWindow::set_drag_runner({}); }
    DragRunner(const DragRunner&) = delete;
    DragRunner& operator=(const DragRunner&) = delete;
    DragRunner(DragRunner&&) = delete;
    DragRunner& operator=(DragRunner&&) = delete;
};

/// Presses the name tab and moves the pointer far enough to start a drag.
void drag_tab(ImageWindow& window) {
    QWidget& tab = window.strip().tab();
    const QPoint start(tab.width() / 2, std::min(20, tab.height() / 2));
    QMouseEvent press(QEvent::MouseButtonPress, start, tab.mapToGlobal(start), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&tab, &press);
    const QPoint end = start + QPoint(0, QApplication::startDragDistance() + 4);
    QMouseEvent move(QEvent::MouseMove, end, tab.mapToGlobal(end), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(&tab, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, end, tab.mapToGlobal(end), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&tab, &release);
}

/// A plain image whose pixels are not all equal.
Image test_image(std::size_t width, std::size_t height, std::size_t channels = 1) {
    return starbench::app::test::linear_image(width, height, channels, 3);
}

/// The rectangle of a part of the floating window's title bar, as the style places it.
QRect title_bar_part(QMdiSubWindow& sub, QStyle::SubControl part) {
    QStyleOptionTitleBar option;
    option.initFrom(&sub);
    option.subControls = QStyle::SC_All;
    option.titleBarFlags = sub.windowFlags();
    option.titleBarState = static_cast<int>(sub.windowState());
    option.rect = QRect(0, 0, sub.width(),
                        sub.style()->pixelMetric(QStyle::PM_TitleBarHeight, &option, &sub));
    return sub.style()->subControlRect(QStyle::CC_TitleBar, &option, part, &sub);
}

/// The number of pixels of a picture of a widget in a rectangle of the widget that differ from
/// a colour.
int pixels_unlike(const QImage& picture, const QRect& rect, const QColor& colour) {
    const double ratio = picture.devicePixelRatio();
    const QRect device(static_cast<int>(rect.left() * ratio), static_cast<int>(rect.top() * ratio),
                       static_cast<int>(rect.width() * ratio),
                       static_cast<int>(rect.height() * ratio));
    int count = 0;
    for (int y = std::max(0, device.top()); y <= std::min(picture.height() - 1, device.bottom());
         ++y) {
        for (int x = std::max(0, device.left()); x <= std::min(picture.width() - 1, device.right());
             ++x) {
            count += picture.pixelColor(x, y) != colour ? 1 : 0;
        }
    }
    return count;
}

/// The centre of a cell of the title bar, in the coordinates of the floating window.
QPoint cell_centre(ImageWindow& window, std::size_t cell) {
    const QRect label = window.title_label();
    REQUIRE_FALSE(label.isEmpty());
    for (int x = label.left(); x <= label.right(); ++x) {
        const QPoint point(x, label.center().y());
        if (window.title_cell_at(point) == cell) {
            int right = x;
            while (window.title_cell_at(QPoint(right + 1, point.y())) == cell) {
                ++right;
            }
            return QPoint((x + right) / 2, point.y());
        }
    }
    FAIL("the cell is not shown");
    return {};
}

/// Moves the pointer without a button over a point of a widget, as the window system reports it.
void move_over(QWidget& widget, QPoint point) {
    QMouseEvent move(QEvent::MouseMove, point, widget.mapToGlobal(point), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &move);
}

/// The View menu's Display Stretch.
QAction* display_stretch_action(MainWindow& window) {
    for (QAction* menu : window.menuBar()->actions()) {
        if (menu->menu() == nullptr) {
            continue;
        }
        for (QAction* action : menu->menu()->actions()) {
            if (action->text() == QStringLiteral("Display &Stretch")) {
                return action;
            }
        }
    }
    FAIL("no Display Stretch in the menus");
    return nullptr;
}

/// Checks that a newly opened window shows its image whole at the largest whole ratio (1:1,
/// 1:2, 1:3 ...) at which it fits the room from the window's corner to the far edges of the
/// workspace (less the air), and that the window hugs the image where its least size allows.
void check_opened_whole(const QRect& area, ImageWindow& window, QPoint corner, QSize image) {
    QMdiSubWindow& sub = sub_of(window);
    ImageView& view = window.view();
    const double ratio = view.devicePixelRatioF();
    INFO("image " << image.width() << " x " << image.height() << ", window " << sub.geometry().x()
                  << ", " << sub.geometry().y() << ", " << sub.geometry().width() << " x "
                  << sub.geometry().height() << ", view " << view.width() << " x " << view.height()
                  << ", zoom " << view.scale());
    CHECK(sub.pos() == corner);
    CHECK(area.contains(sub.geometry()));
    const QSize around = around_view(window);
    const int air = ImageWindow::new_window_air;
    const QSize room(area.width() - corner.x() - air - around.width(),
                     area.height() - corner.y() - air - around.height());
    // The fewest image pixels per screen pixel, a whole number, at which the image fits.
    const double whole = std::max({std::ceil(image.width() / (room.width() * ratio)),
                                   std::ceil(image.height() / (room.height() * ratio)), 1.0});
    const double expected = 1.0 / whole;
    CHECK(view.scale() == expected);
    // At the next larger whole ratio it would not fit.
    if (whole > 1.0) {
        CHECK((image.width() / (whole - 1.0) > room.width() * ratio ||
               image.height() / (whole - 1.0) > room.height() * ratio));
    }
    // The view goes on fitting by that rule, as after Zoom to Whole-Ratio Fit.
    CHECK(view.fit() == ImageView::Fit::whole_ratio);
    // The whole image is in the view, without room around it where the window is not at its
    // least size.
    const QSize shown = view.size_for(view.scale());
    CHECK(shown.width() <= view.width());
    CHECK(shown.height() <= view.height());
    CHECK(view.image_point_at(QPointF(0, 0)).x() <= 1e-6);
    CHECK(view.image_point_at(QPointF(0, 0)).y() <= 1e-6);
    const QSize least = sub.minimumSizeHint().expandedTo(view.minimumSize() + around);
    if (sub.width() > least.width()) {
        CHECK(view.width() - shown.width() <= 1);
    }
    if (sub.height() > least.height()) {
        CHECK(view.height() - shown.height() <= 1);
    }
}

} // namespace

TEST_CASE("image window: the strip has the name tab and the buttons of the view commands",
          "[app][image_window]") {
    Fixture fixture("strip");
    ImageWindow& window = fixture.open(test_image(300, 200), "strip.fits");
    starbench::app::ImageWindowStrip& strip = window.strip();
    // Along the left edge, beside the view.
    CHECK(strip.geometry().left() == 0);
    CHECK(window.view().geometry().left() >= strip.geometry().right());
    CHECK(strip.tab().name() == QStringLiteral("strip"));
    CHECK(strip.tab().isVisible());
    CHECK_FALSE(strip.tab().cut());
    CHECK(strip.tab().toolTip().contains(QStringLiteral("strip.fits")));
    CHECK(strip.tab().toolTip().contains(QStringLiteral("Double-click to rename")));

    // The buttons from the top: in the order of the View menu, below the tab; each tip gives
    // the command, its shortcut and what it does.
    int previous = strip.tab().geometry().bottom();
    for (const ViewCommand command : starbench::app::view_commands) {
        INFO(starbench::app::view_command_text(command).toStdString());
        QToolButton* button = strip.button(command);
        REQUIRE(button != nullptr);
        CHECK(button->isVisible());
        CHECK(button->geometry().top() > previous);
        previous = button->geometry().bottom();
        CHECK_FALSE(button->icon().isNull());
        QString text = starbench::app::view_command_text(command);
        text.remove(QLatin1Char('&'));
        CHECK(button->toolTip().contains(text));
        CHECK(button->toolTip().contains(starbench::app::view_command_tip(command)));
        CHECK(button->toolTip().contains(
            starbench::app::view_command_shortcut(command).toString(QKeySequence::NativeText)));
        QAction* action = fixture.window.view_action(command);
        REQUIRE(action != nullptr);
        CHECK(action->text() == starbench::app::view_command_text(command));
        CHECK(action->shortcut() == starbench::app::view_command_shortcut(command));
        CHECK(action->isEnabled());
    }
    CHECK(starbench::app::view_command_tip(ViewCommand::zoom_to_whole_ratio_fit)
              .contains(QStringLiteral("resampl")));

    // Quiet tool buttons of one size, stacked at the bottom a pixel above the window's lower
    // edge. There is no foot line: the strip and the view take the whole height below the title
    // bar.
    const QToolButton* lowest = strip.button(ViewCommand::actual_pixels);
    for (const ViewCommand command : starbench::app::view_commands) {
        CHECK(strip.button(command)->size() == QSize(strip.side(), strip.side()));
        CHECK(strip.button(command)->autoRaise());
    }
    CHECK(window.findChild<QWidget*>(QStringLiteral("image_status")) == nullptr);
    CHECK(lowest->geometry().bottom() == strip.height() - 2);
    CHECK(strip.height() == window.height());
    CHECK(window.view().geometry().bottom() == window.height() - 1);
    CHECK(window.view().geometry().top() == 0);
    // The strip is a bar beside the view: the bar colour, and a divider along all of the view.
    const QImage strip_picture = strip.grab().toImage();
    const int middle = strip.height() / 2;
    CHECK(strip_picture.pixelColor(0, middle) == starbench::app::bar_colour());
    for (const int y : {0, middle, strip.height() - 1}) {
        CHECK(strip_picture.pixelColor(strip.width() - 1, y) == starbench::app::divider_colour());
    }
    CHECK(strip_picture.pixelColor(0, strip.height() - 1) == starbench::app::bar_colour());
    // The tab writes the name brightly while its window is the active one.
    CHECK(strip.tab().window_active());

    // A button and the menu entry run the command on the window.
    strip.button(ViewCommand::actual_pixels)->click();
    CHECK(window.view().scale() == 1.0);
    fixture.window.view_action(ViewCommand::zoom_to_fit)->trigger();
    CHECK(window.view().fit() == ImageView::Fit::whole);

    // A short window: the tab gives way first, the buttons stay.
    QMdiSubWindow& sub = sub_of(window);
    const int buttons = 4 * strip.button(ViewCommand::zoom_to_fit)->height();
    sub.resize(sub.width(), sub.height() - strip.height() + buttons + 12);
    Fixture::settle();
    CHECK_FALSE(strip.tab().isVisible());
    // Then the title bar names the image while the pointer is not on it.
    CHECK(window.pointer_text() == QStringLiteral("strip"));
    for (const ViewCommand command : starbench::app::view_commands) {
        CHECK(strip.button(command)->isVisible());
        CHECK(strip.button(command)->geometry().top() >= 0);
    }
    // A long name is cut on the tab; the tip has all of it.
    sub.resize(sub.width(), 330);
    Fixture::settle();
    const QString long_name = QString(60, QLatin1Char('n'));
    CHECK(window.rename(long_name).isEmpty());
    Fixture::settle();
    CHECK(strip.tab().isVisible());
    CHECK(window.pointer_text() == QStringLiteral("Point at the image to read its values."));
    CHECK(strip.tab().cut());
    CHECK(strip.tab().toolTip().contains(long_name));
    CHECK(strip.tab().geometry().bottom() < strip.button(ViewCommand::fit_window_to_image)->y());
    // A name of one letter is shown too: its tab is lower than the least height of a cut one.
    CHECK(window.rename(QStringLiteral("i")).isEmpty());
    Fixture::settle();
    CHECK(strip.tab().isVisible());
    CHECK_FALSE(strip.tab().cut());
    CHECK(strip.tab().shown_text() == QStringLiteral("i"));
    CHECK(window.rename(QStringLiteral("M1")).isEmpty());
    Fixture::settle();
    CHECK(strip.tab().isVisible());
    // And it is drawn: the tab of a short name is not empty.
    const auto drawn = [&] {
        const QImage picture = strip.tab().grab().toImage();
        const QRgb first = picture.pixel(0, 0);
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = 0; x < picture.width(); ++x) {
                if (picture.pixel(x, y) != first) {
                    return true;
                }
            }
        }
        return false;
    };
    for (const char* name : {"i", "il", "bild1"}) {
        INFO(name);
        CHECK(window.rename(QString::fromLatin1(name)).isEmpty());
        Fixture::settle();
        CHECK(strip.tab().isVisible());
        CHECK(drawn());
    }

    // Another window becomes the active one: this tab says it is not.
    ImageWindow& other = fixture.open(test_image(30, 20), "other.fits");
    CHECK(other.strip().tab().window_active());
    CHECK_FALSE(strip.tab().window_active());
    fixture.window.close_image_window(&other);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 1; }));

    // Without an image window the commands are off.
    fixture.window.close_image_window(&window);
    REQUIRE(wait_until([&] { return !fixture.window.duplicate_action()->isEnabled(); }));
    for (const ViewCommand command : starbench::app::view_commands) {
        CHECK_FALSE(fixture.window.view_action(command)->isEnabled());
    }
    CHECK_FALSE(fixture.window.duplicate_action()->isEnabled());
    CHECK_FALSE(fixture.window.rename_action()->isEnabled());
}

TEST_CASE("image window: the title bar shows the readout and the cells instead of the name",
          "[app][image_window]") {
    Fixture fixture("title");
    ImageWindow& window = fixture.open(test_image(300, 200, 3), "title.fits");
    QMdiSubWindow& sub = sub_of(window);
    // The window's title stays the name: the lists of windows read it.
    CHECK(window.windowTitle().startsWith(QStringLiteral("title")));
    CHECK(starbench::app::title_bar_contents_of(&sub) == &window.title_bar_contents());
    // Wide: the readout's prompt, then all cells. The zoom stays while the window changes.
    sub.resize(900, 400);
    Fixture::settle();
    window.view().set_scale_at_centre(0.25);
    Fixture::settle();
    CHECK(window.pointer_text() == QStringLiteral("Point at the image to read its values."));
    const QStringList all = window.title_cells();
    REQUIRE(all.size() == 4);
    CHECK(all[1] == QStringLiteral("300 × 200"));
    CHECK(all[2] == QStringLiteral("RGB"));
    CHECK(all[3] == QStringLiteral("display stretch off"));
    CHECK(window.info_text() == all.join(QStringLiteral("  |  ")));

    // The cells lie in the room of the title, left of the buttons, which they never cover; the
    // bar is drawn by the style, with the accent line of the active window.
    const QRect label = window.title_label();
    REQUIRE_FALSE(label.isEmpty());
    const QRect minimise = title_bar_part(sub, QStyle::SC_TitleBarMinButton);
    REQUIRE(minimise.isValid());
    CHECK(label.right() < minimise.left());
    CHECK(label.bottom() < window.mapTo(&sub, QPoint(0, 0)).y());
    const QImage picture = sub.grab().toImage();
    CHECK(pixels_unlike(
              picture,
              QRect(label.right() + 1, 3, minimise.left() - label.right() - 1, label.height() - 4),
              starbench::app::title_bar_colour()) == 0);
    CHECK(pixels_unlike(picture, QRect(label.left(), 0, label.width(), 2),
                        starbench::app::accent_colour()) == 0);
    // Text is drawn in the readout and in the cells.
    CHECK(pixels_unlike(picture, QRect(label.left(), 3, 60, label.height() - 4),
                        starbench::app::title_bar_colour()) > 0);
    CHECK(pixels_unlike(picture, QRect(cell_centre(window, 0) - QPoint(10, 8), QSize(20, 16)),
                        starbench::app::title_bar_colour()) > 0);

    // The readout follows the pointer.
    QTest::mouseMove(&window.view(), window.view().rect().center());
    REQUIRE(wait_until([&] { return window.pointer_text().startsWith(QStringLiteral("x ")); }));
    CHECK(window.pointer_text().contains(QStringLiteral("R ")));

    // Narrower: the colour model goes first, then the size, then the display stretch; the zoom
    // stays longest. A cell is shown whole or not at all, and the order stays.
    int shown = static_cast<int>(all.size());
    QStringList gone;
    for (int width = 900; width >= sub.minimumSizeHint().width(); width -= 10) {
        sub.resize(width, 400);
        Fixture::settle();
        const QStringList cells = window.title_cells();
        INFO("width " << width);
        CHECK(cells.size() <= shown);
        shown = static_cast<int>(cells.size());
        for (const QString& cell : all) {
            if (!cells.contains(cell) && !gone.contains(cell)) {
                gone << cell;
            }
        }
        if (!cells.isEmpty()) {
            CHECK(cells.front() == all.front());
        }
        for (qsizetype i = 1; i < cells.size(); ++i) {
            CHECK(all.indexOf(cells[i]) > all.indexOf(cells[i - 1]));
        }
        // Clean at every width: nothing drawn between the room of the title and the buttons.
        const QRect room = window.title_label();
        const QRect button = title_bar_part(sub, QStyle::SC_TitleBarMinButton);
        CHECK(room.right() < button.left());
        CHECK(pixels_unlike(
                  sub.grab().toImage(),
                  QRect(room.right() + 1, 3, button.left() - room.right() - 1, room.height() - 4),
                  starbench::app::title_bar_colour()) == 0);
    }
    REQUIRE(gone.size() == all.size());
    CHECK(gone == QStringList({all[2], all[1], all[3], all[0]}));

    // The zoom keeps its cell's width while its digits change: the cells shown stay.
    sub.resize(560, 400);
    Fixture::settle();
    const QStringList before = window.title_cells();
    REQUIRE_FALSE(before.isEmpty());
    window.view().set_scale_at_centre(2.0);
    Fixture::settle();
    REQUIRE(window.title_cells().front() != before.front());
    CHECK(window.title_cells().size() == before.size());

    // Each cell has its tooltip; the cut readout has all of it in its own.
    sub.resize(900, 400);
    Fixture::settle();
    const QPoint size_cell = cell_centre(window, 1);
    QHelpEvent help(QEvent::ToolTip, size_cell, sub.mapToGlobal(size_cell));
    QApplication::sendEvent(&sub, &help);
    CHECK(QToolTip::text() == QStringLiteral("300 × 200"));
    QToolTip::hideText();
    QTest::mouseMove(&window.view(), window.view().rect().center());
    REQUIRE(wait_until([&] { return window.pointer_text().startsWith(QStringLiteral("x ")); }));
    sub.resize(360, 400);
    Fixture::settle();
    const auto layout = starbench::app::lay_out_title_bar(
        window.title_bar_contents(), QFontMetrics(sub.font()), window.title_label());
    REQUIRE(layout.readout_cut);
    const QPoint readout(window.title_label().left() + 4, window.title_label().center().y());
    QHelpEvent readout_help(QEvent::ToolTip, readout, sub.mapToGlobal(readout));
    QApplication::sendEvent(&sub, &readout_help);
    CHECK(QToolTip::text() == window.pointer_text());
    QToolTip::hideText();
}

TEST_CASE("image window: the selection stays on the frame even with the tint hidden",
          "[app][image_window][selection]") {
    using starbench::app::TitleSelection;
    Fixture fixture("frame_selection");
    ImageWindow& window = fixture.open(test_image(300, 200), "frame.fits");
    auto& session = window.session();
    auto& sub = sub_of(window);
    const auto& title = window.title_bar_contents();
    window.view().set_selection_overlay(starbench::app::SelectionOverlay::hidden);
    const auto no_selection = [&] {
        return std::ranges::none_of(
            title.cells, [](const auto& cell) { return cell.selection != TitleSelection::none; });
    };
    CHECK(no_selection());
    run_step(session, [&](QObject* owner) {
        return session.select_shape(owner, starbench::SelectionShape::rectangle(5, 5, 90, 60), 0.0,
                                    starbench::SelectionCombination::replace);
    });
    REQUIRE(title.cells.back().selection == TitleSelection::on);
    const QFontMetrics metrics(sub.font());
    const auto badge = [&](const QRect& label) {
        const auto layout = lay_out_title_bar(title, metrics, label);
        REQUIRE_FALSE(layout.cells.empty());
        const auto& [index, rect] = layout.cells.back();
        CHECK(index == title.cells.size() - 1);
        CHECK(label.contains(rect));
        CHECK_FALSE(layout.readout.intersects(rect));
        return rect;
    };
    const auto compact = badge(QRect(0, 0, 48, 28));
    const auto full = badge(QRect(0, 0, 1200, 28));
    CHECK(compact.width() < full.width());
    // Both switches are clickable, but the tutorial reserves room for Display Stretch alone.
    const auto wide = lay_out_title_bar(title, metrics, QRect(0, 0, 1200, 28));
    const auto stretch = std::ranges::find_if(
        wide.cells, [&](const auto& entry) { return entry.first == window.stretch_cell(); });
    REQUIRE(stretch != wide.cells.end());
    window.set_stretch_guide(starbench::app::TitleButtonGuide::highlight);
    const auto narrow = lay_out_title_bar(title, metrics, stretch->second);
    REQUIRE(narrow.cells.size() == 1);
    CHECK(narrow.cells.front().first == window.stretch_cell());
    CHECK(narrow.cells.front().second == stretch->second);
    window.set_stretch_guide(starbench::app::TitleButtonGuide::none);
    sub.resize(320, 300);
    Fixture::settle();
    const QRect mark = badge(window.title_label());
    CHECK(window.title_cell_at(mark.center()) == title.cells.size() - 1);
    const auto frame = [&] { return sub.grab(mark).toImage(); };
    const QImage on = frame();
    CHECK(pixels_unlike(on, QRect(QPoint(), mark.size()), starbench::app::accent_colour()) <
          on.width() * on.height());
    QHelpEvent help(QEvent::ToolTip, mark.center(), sub.mapToGlobal(mark.center()));
    QApplication::sendEvent(&sub, &help);
    CHECK(QToolTip::text().startsWith(QStringLiteral("selection: on")));
    CHECK(QToolTip::text().contains(QStringLiteral("Click to disable the selection.")));
    CHECK(QToolTip::text().contains(QStringLiteral("Right-click to open the Selection menu.")));
    QToolTip::hideText();

    run_step(session, [&](QObject* owner) { return session.invert_selection(owner); });
    CHECK(title.cells.back().selection == TitleSelection::inverted);
    CHECK(window.title_cells().contains(QStringLiteral("selection: on, inverted")));
    run_step(session, [&](QObject* owner) { return session.set_selection_enabled(owner, false); });
    CHECK(title.cells.back().selection == TitleSelection::off);
    CHECK(window.title_cells().contains(QStringLiteral("selection: off")));
    CHECK(frame() != on);
    const auto layer = session.document().active_layer();
    run_step(session, [&](QObject* owner) { return session.add_layer_mask(owner, layer, true); });
    REQUIRE(session.document().layer(layer).mask());
    CHECK(no_selection());
}

TEST_CASE("image window: the selection button switches the clicked image and opens its menu",
          "[app][image_window][selection]") {
    Fixture fixture("selection_button");
    auto& main = fixture.window;
    auto& window = fixture.open(test_image(300, 200), "frame.fits");
    auto& session = window.session();
    run_step(session, [&](QObject* owner) {
        return session.select_shape(owner, starbench::SelectionShape::ellipse(12, 12, 80, 60), 0.0,
                                    starbench::SelectionCombination::replace);
    });
    auto* copy = main.duplicate_image(&window);
    REQUIRE(copy);
    REQUIRE(main.active_image_window() == copy);
    auto& selection = main.selection_menu();
    auto* use = selection.action(QStringLiteral("use_selection"));
    REQUIRE(use);
    selection.set_overlay(starbench::app::SelectionOverlay::hidden);
    const auto button = [](ImageWindow& image) {
        const auto& cells = image.title_bar_contents().cells;
        REQUIRE(cells.back().clickable);
        REQUIRE(cells.back().selection != starbench::app::TitleSelection::none);
        return cell_centre(image, cells.size() - 1);
    };
    auto& sub = sub_of(window);
    sub.resize(320, 280);
    Fixture::settle();
    const auto geometry = sub.geometry();
    const auto position = session.document().history_position();
    const auto weights = session.document().selection()->image();
    QTest::mouseClick(&sub, Qt::LeftButton, Qt::NoModifier, button(window));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(main.active_image_window() == &window);
    CHECK_FALSE(session.document().selection()->enabled());
    CHECK_FALSE(use->isChecked());
    CHECK(session.document().history_position() == position + 1);
    CHECK(copy->session().document().selection()->enabled());
    CHECK(window.title_bar_contents().cells.back().tip.contains(
        QStringLiteral("Click to enable the selection.")));
    QTest::mouseClick(&sub, Qt::LeftButton, Qt::NoModifier, button(window));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().selection()->enabled());
    CHECK(session.document().selection()->image() == weights);
    CHECK(use->isChecked());
    CHECK(session.document().history_position() == position + 2);
    CHECK(window.view().overlay_in_use() == starbench::app::SelectionOverlay::hidden);
    CHECK(sub.geometry() == geometry);

    // A release over another control triggers neither switch.
    sub.resize(920, 300);
    Fixture::settle();
    const bool stretch = window.view().display_stretch();
    QTest::mousePress(&sub, Qt::LeftButton, Qt::NoModifier, button(window));
    QTest::mouseRelease(&sub, Qt::LeftButton, Qt::NoModifier,
                        cell_centre(window, window.stretch_cell()));
    CHECK(window.view().display_stretch() == stretch);
    CHECK_FALSE(session.busy());
    CHECK(session.document().history_position() == position + 2);

    // The full Selection menu also works on a duplicate, independently of its source.
    auto* menu = selection.menu();
    auto* invert = selection.action(QStringLiteral("invert_selection"));
    REQUIRE(invert);
    QTest::mouseClick(&sub_of(*copy), Qt::RightButton, Qt::NoModifier, button(*copy));
    REQUIRE(wait_until([&] { return menu->isVisible(); }));
    CHECK(main.active_image_window() == copy);
    CHECK(use->isChecked());
    REQUIRE(invert->isEnabled());
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(invert).center());
    REQUIRE(wait_until([&] { return !menu->isVisible() && !copy->session().busy(); }));
    CHECK(copy->session().document().selection()->inverted());
    CHECK_FALSE(session.document().selection()->inverted());
}

TEST_CASE("image window: the cells give way by their rank", "[app][image_window]") {
    using starbench::app::TitleBarCell;
    using starbench::app::TitleBarContents;
    // Seven cells as the window has them, from left to right with their ranks: the zoom, the
    // size, the colour model, the display stretch, the selection, the layers and the running
    // step, which is never wider than 40 % of the bar and is cut at its start.
    TitleBarContents contents;
    contents.readout = {{QStringLiteral("Point at the image to read its values."), {}}};
    const QString step = QStringLiteral("Wavelet Noise Reduction is running on the GPU: 3 of 7 "
                                        "scales, then the residual");
    contents.cells = {{QStringLiteral("12.50 %"), QStringLiteral("00.00 %"), 6, {}, 1.0, false},
                      {QStringLiteral("6224 × 4168"), {}, 2, {}, 1.0, false},
                      {QStringLiteral("RGB"), {}, 1, {}, 1.0, false},
                      {QStringLiteral("display stretch auto"), {}, 4, {}, 1.0, true},
                      {QStringLiteral("selection: on"), {}, 3, {}, 1.0, false},
                      {QStringLiteral("3 layers, acting on Stars"), {}, 5, {}, 1.0, false},
                      {step, {}, 7, {}, 0.4, false}};
    const QFontMetrics metrics(QApplication::font());
    std::vector<std::size_t> gone;
    int previous = static_cast<int>(contents.cells.size()) + 1;
    for (int width = 2000; width >= 0; width -= 5) {
        const auto layout =
            starbench::app::lay_out_title_bar(contents, metrics, QRect(10, 0, width, 28));
        INFO("width " << width);
        CHECK(static_cast<int>(layout.cells.size()) <= previous);
        previous = static_cast<int>(layout.cells.size());
        std::vector<bool> shown(contents.cells.size(), false);
        int left = 10;
        for (const auto& [index, rect] : layout.cells) {
            shown[index] = true;
            // In order, side by side, inside the room, the readout left of them.
            CHECK(rect.left() >= left);
            left = rect.right() + 1;
            CHECK(rect.right() <= 10 + width - 1);
            CHECK(layout.readout.right() < rect.left());
            if (index == 6) {
                CHECK(rect.width() <= static_cast<int>(width * 0.4) + 17);
            }
        }
        for (std::size_t i = 0; i < shown.size(); ++i) {
            if (!shown[i] && std::find(gone.begin(), gone.end(), i) == gone.end()) {
                gone.push_back(i);
            }
        }
        CHECK(layout.readout.left() == 10);
    }
    // The colour model, the size, the selection, the display stretch, the layers, the zoom, and
    // last the running step.
    CHECK(gone == std::vector<std::size_t>{2, 1, 4, 3, 5, 0, 6});
}

TEST_CASE("image window: the text of the title bar is legible", "[app][image_window]") {
    using starbench::app::contrast_ratio;
    const QColor bar = starbench::app::title_bar_colour();
    // Active: values in the text colour, the rest in the secondary text colour; inactive: the
    // values in the secondary and the rest in the muted text colour; under the pointer a cell
    // that reacts to a double click has the text colour on the fill of a button of the bar.
    CHECK(contrast_ratio(starbench::app::text_colour(), bar) >= 4.5);
    CHECK(contrast_ratio(starbench::app::secondary_text_colour(), bar) >= 4.5);
    CHECK(contrast_ratio(starbench::app::muted_text_colour(), bar) >= 4.5);
    CHECK(contrast_ratio(starbench::app::text_colour(), starbench::app::separator_colour()) >= 4.5);
}

TEST_CASE("image window: minimised or shaded, the title bar shows the name",
          "[app][image_window]") {
    Fixture fixture("minimised_title");
    ImageWindow& window = fixture.open(test_image(200, 150), "a.fits");
    QMdiSubWindow& sub = sub_of(window);
    const auto text_pixels = [&] {
        const QRect label = title_bar_part(sub, QStyle::SC_TitleBarLabel);
        return pixels_unlike(sub.grab().toImage(), label.adjusted(0, 3, 0, -2),
                             starbench::app::title_bar_colour());
    };
    sub.showMinimized();
    Fixture::settle();
    CHECK(window.title_cells().isEmpty());
    CHECK(window.title_label().isEmpty());
    const int short_name = text_pixels();
    CHECK(short_name > 0);
    // The bar draws the name: a longer name, more ink.
    CHECK(window.rename(QStringLiteral("Andromeda galaxy with its companions")).isEmpty());
    Fixture::settle();
    CHECK(text_pixels() > 2 * short_name);
    // Shaded the same.
    sub.showNormal();
    sub.resize(700, 400);
    Fixture::settle();
    CHECK_FALSE(window.title_cells().isEmpty());
    sub.showShaded();
    Fixture::settle();
    CHECK(window.title_cells().isEmpty());
    CHECK(text_pixels() > 2 * short_name);
    sub.showNormal();
    Fixture::settle();
    CHECK_FALSE(window.title_cells().isEmpty());
}

TEST_CASE("image window: a click on the display stretch cell switches it", "[app][image_window]") {
    Fixture fixture("stretch_cell");
    ImageWindow& window = fixture.open(test_image(300, 200, 3), "stretch.fits");
    QMdiSubWindow& sub = sub_of(window);
    ImageView& view = window.view();
    ImageSession& session = window.session();
    QAction* action = display_stretch_action(fixture.window);
    sub.resize(900, 400);
    Fixture::settle();
    // Off in a new window; the test starts from on.
    REQUIRE_FALSE(view.display_stretch());
    REQUIRE_FALSE(action->isChecked());
    action->trigger();
    Fixture::settle();
    REQUIRE(view.display_stretch());
    REQUIRE(action->isChecked());
    const std::size_t cell = window.stretch_cell();
    const auto& contents = window.title_bar_contents();
    REQUIRE(contents.cells[cell].clickable);
    CHECK(contents.cells[cell].text == QStringLiteral("display stretch auto"));
    // Only this cell reacts.
    for (std::size_t i = 0; i < contents.cells.size(); ++i) {
        CHECK(contents.cells[i].clickable == (i == cell));
    }
    const QPoint point = cell_centre(window, cell);
    const QRect geometry = sub.geometry();

    // The tip says what a click does.
    QHelpEvent help(QEvent::ToolTip, point, sub.mapToGlobal(point));
    QApplication::sendEvent(&sub, &help);
    CHECK(QToolTip::text().contains(QStringLiteral("Click to switch it off.")));
    CHECK(QToolTip::text().contains(QStringLiteral("Display stretch auto")));
    QToolTip::hideText();

    // The accent follows the switch, including under the pointer.
    CHECK(contents.hovered == -1);
    const auto fill = [&] {
        return sub.grab().toImage().pixelColor(cell_centre(window, cell).x(),
                                               window.title_label().top() + 5);
    };
    CHECK(fill() == starbench::app::accent_colour());
    move_over(sub, point);
    Fixture::settle();
    CHECK(contents.hovered == static_cast<int>(cell));
    CHECK(fill() == starbench::app::accent_hover_colour());
    move_over(sub, QPoint(window.title_label().left() + 4, point.y()));
    Fixture::settle();
    CHECK(contents.hovered == -1);

    // A press that is let go elsewhere switches nothing and does not move the window.
    QTest::mousePress(&sub, Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseRelease(&sub, Qt::LeftButton, Qt::NoModifier,
                        QPoint(window.title_label().left() + 4, point.y()));
    Fixture::settle();
    CHECK(view.display_stretch());
    CHECK(sub.geometry() == geometry);
    // A double click is two clicks: off and on again, and the window is not maximised.
    QTest::mouseDClick(&sub, Qt::LeftButton, Qt::NoModifier, point);
    Fixture::settle();
    CHECK(view.display_stretch());
    CHECK_FALSE(sub.isMaximized());

    // A click switches it off, as the menu does, and the window stays as it is.
    QTest::mouseClick(&sub, Qt::LeftButton, Qt::NoModifier, point);
    Fixture::settle();
    CHECK_FALSE(view.display_stretch());
    CHECK_FALSE(action->isChecked());
    CHECK(contents.cells[cell].text == QStringLiteral("display stretch off"));
    CHECK_FALSE(contents.cells[cell].checked);
    move_over(sub, QPoint(window.title_label().left() + 4, point.y()));
    CHECK(fill() == starbench::app::title_bar_colour());
    CHECK(contents.cells[cell].tip.contains(QStringLiteral("Click to switch it on.")));
    CHECK_FALSE(sub.isMaximized());
    CHECK_FALSE(sub.isShaded());
    CHECK(sub.geometry() == geometry);
    // Only the view: no step, no change to the image.
    CHECK(session.document().history().empty());
    CHECK_FALSE(session.modified());
    // And on again; the menu's switch acts on the same view.
    QTest::mouseClick(&sub, Qt::LeftButton, Qt::NoModifier, cell_centre(window, cell));
    Fixture::settle();
    CHECK(view.display_stretch());
    CHECK(action->isChecked());
    action->trigger();
    Fixture::settle();
    CHECK_FALSE(view.display_stretch());
    CHECK(contents.cells[cell].text == QStringLiteral("display stretch off"));
    action->trigger();
    Fixture::settle();

    // A double click elsewhere on the bar maximises the window, as before (the floating window
    // learns what is under the pointer as it moves there).
    const QPoint readout(window.title_label().left() + 4, point.y());
    move_over(sub, readout);
    QTest::mouseDClick(&sub, Qt::LeftButton, Qt::NoModifier, readout);
    Fixture::settle();
    CHECK(sub.isMaximized());
    CHECK(view.display_stretch());
    sub.showNormal();
    Fixture::settle();
}

TEST_CASE("image window: Ctrl+A switches the display stretch, except where it selects",
          "[app][image_window]") {
    Fixture fixture("stretch_key");
    ImageWindow& window = fixture.open(test_image(300, 200, 3), "key.fits");
    ImageView& view = window.view();
    QAction* action = display_stretch_action(fixture.window);
    // Ctrl+A alone: Ctrl+D duplicates the process icons.
    CHECK(action->shortcuts() == QList<QKeySequence>{QKeySequence(Qt::CTRL | Qt::Key_A)});
    CHECK(fixture.window.findChild<QAction*>(QStringLiteral("display_stretch_on")) == nullptr);
    // The tip of the cell names the key.
    const auto& contents = window.title_bar_contents();
    CHECK(contents.cells[window.stretch_cell()].tip.contains(
        QStringLiteral("Click to switch it on. (Ctrl+A)")));
    fixture.window.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&fixture.window));
    view.setFocus(Qt::MouseFocusReason);
    REQUIRE(view.hasFocus());

    // In the image window it switches the stretch on and, pressed again, off.
    REQUIRE_FALSE(view.display_stretch());
    QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
    Fixture::settle();
    CHECK(view.display_stretch());
    CHECK(action->isChecked());
    CHECK(contents.cells[window.stretch_cell()].tip.endsWith(
        QStringLiteral("Click to switch it off. (Ctrl+A)")));
    QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
    Fixture::settle();
    CHECK_FALSE(view.display_stretch());
    CHECK_FALSE(action->isChecked());

    // In a number field of a process window it selects the field's text, and the stretch stays.
    ProcessWindow* process =
        fixture.window.open_process_window(starbench::app::test::process("crop"));
    Fixture::settle();
    QLineEdit* field = nullptr;
    for (QAbstractSpinBox* spin : process->findChildren<QAbstractSpinBox*>()) {
        if (spin->isVisibleTo(process) && spin->isEnabled()) {
            field = spin->findChild<QLineEdit*>();
            break;
        }
    }
    REQUIRE(field != nullptr);
    REQUIRE_FALSE(field->text().isEmpty());
    field->setFocus(Qt::MouseFocusReason);
    field->deselect();
    REQUIRE(field->hasFocus());
    REQUIRE_FALSE(field->hasSelectedText());
    QTest::keyClick(field, Qt::Key_A, Qt::ControlModifier);
    Fixture::settle();
    CHECK(field->selectedText() == field->text());
    CHECK_FALSE(view.display_stretch());

    // In a text field likewise.
    QLineEdit text_field(QStringLiteral("some text"), process);
    text_field.show();
    text_field.setFocus(Qt::MouseFocusReason);
    text_field.deselect();
    QTest::keyClick(&text_field, Qt::Key_A, Qt::ControlModifier);
    Fixture::settle();
    CHECK(text_field.selectedText() == QStringLiteral("some text"));
    CHECK_FALSE(view.display_stretch());

    // In a list of which several rows can be selected (the frames of Preprocessing), it selects
    // all rows.
    QListWidget list(process);
    list.setSelectionMode(QAbstractItemView::ExtendedSelection);
    list.addItems({QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three")});
    list.show();
    list.setFocus(Qt::MouseFocusReason);
    QTest::keyClick(&list, Qt::Key_A, Qt::ControlModifier);
    Fixture::settle();
    CHECK(list.selectedItems().size() == 3);
    CHECK_FALSE(view.display_stretch());

    // On the layer of the process icons it selects the icons, as before.
    auto* icons = fixture.window.findChild<starbench::app::ProcessIconLayer*>();
    REQUIRE(icons != nullptr);
    icons->setFocus(Qt::MouseFocusReason);
    QTest::keyClick(icons, Qt::Key_A, Qt::ControlModifier);
    Fixture::settle();
    CHECK_FALSE(view.display_stretch());

    // Back in the image window it switches the stretch again.
    fixture.window.activate(&window);
    view.setFocus(Qt::MouseFocusReason);
    QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
    Fixture::settle();
    CHECK(view.display_stretch());
}

TEST_CASE("image window: Ctrl+P switches the preview of the process window",
          "[app][image_window]") {
    Fixture fixture("preview_key");
    ImageWindow& window = fixture.open(test_image(300, 200, 3), "key.fits");
    ImageView& view = window.view();
    auto* action = fixture.window.findChild<QAction*>(QStringLiteral("switch_preview"));
    REQUIRE(action != nullptr);
    CHECK(action->shortcuts() == QList<QKeySequence>{QKeySequence(Qt::CTRL | Qt::Key_P)});
    CHECK(starbench::app::preview_shortcut() == QKeySequence(Qt::CTRL | Qt::Key_P));

    // Without a process window there is nothing to switch, and the command does nothing.
    CHECK(fixture.window.preview_switch() == nullptr);
    action->trigger();
    Fixture::settle();

    // The process window in front: the command and the key switch its Preview on and off.
    ProcessWindow* stretch =
        fixture.window.open_process_window(starbench::app::test::process("midtone_stretch"));
    Fixture::settle();
    REQUIRE(stretch->preview_box()->isEnabled());
    CHECK(fixture.window.preview_switch() == stretch->preview_box());
    const bool before = stretch->preview_on();
    action->trigger();
    Fixture::settle();
    CHECK(stretch->preview_on() != before);
    QTest::keyClick(stretch->apply_button(), Qt::Key_P, Qt::ControlModifier);
    Fixture::settle();
    CHECK(stretch->preview_on() == before);

    // With the image window in front, the process window that previews is meant: the one whose
    // Preview is on rather than the one opened last.
    ProcessWindow* blur =
        fixture.window.open_process_window(starbench::app::test::process("gaussian_blur"));
    Fixture::settle();
    stretch->set_preview(true);
    blur->set_preview(false);
    Fixture::settle();
    fixture.window.activate(&window);
    view.setFocus(Qt::MouseFocusReason);
    Fixture::settle();
    REQUIRE(fixture.window.current_process_window() == nullptr);
    CHECK(fixture.window.preview_switch() == stretch->preview_box());
    QTest::keyClick(&view, Qt::Key_P, Qt::ControlModifier);
    Fixture::settle();
    CHECK_FALSE(stretch->preview_on());
    CHECK_FALSE(blur->preview_on());
    // No Preview is on: the one opened last.
    CHECK(fixture.window.preview_switch() == blur->preview_box());
    action->trigger();
    Fixture::settle();
    CHECK(blur->preview_on());
    CHECK_FALSE(stretch->preview_on());

    // A process without a preview offers no switch: the key leaves it alone and falls to the
    // others.
    ProcessWindow* solve = fixture.window.open_process_window(
        starbench::app::test::process("spectrophotometric_colour_calibration"));
    Fixture::settle();
    CHECK_FALSE(solve->preview_box()->isVisibleTo(solve));
    CHECK(fixture.window.preview_switch() == blur->preview_box());
}

TEST_CASE("image window: maximised, the title bar keeps the cells", "[app][image_window]") {
    Fixture fixture("maximised_title");
    ImageWindow& window = fixture.open(test_image(300, 200, 3), "max.fits");
    QMdiSubWindow& sub = sub_of(window);
    sub.showMaximized();
    Fixture::settle();
    REQUIRE(sub.isMaximized());
    CHECK(window.mapTo(&sub, QPoint(0, 0)).y() > 0);
    CHECK(window.title_cells().size() == 4);
    // While a window is maximised the workspace shows the next one maximised too: a copy, or a
    // newly opened image, is fitted into it whole.
    ImageWindow* copy = fixture.window.duplicate_image(&window);
    REQUIRE(copy != nullptr);
    Fixture::settle();
    CHECK(sub_of(*copy).isMaximized());
    CHECK(copy->view().fit() == ImageView::Fit::whole_ratio);
    CHECK(copy->title_cells().size() == 4);
    // Restored, it starts whole in a window fitted to it, as a newly opened image does.
    sub_of(*copy).showNormal();
    Fixture::settle();
    REQUIRE_FALSE(sub_of(*copy).isMaximized());
    check_opened_whole(fixture.area(), *copy, QPoint(8, 8), QSize(300, 200));
}

TEST_CASE("image window: a newly opened image is whole at a whole ratio in a window fitted to it",
          "[app][image_window]") {
    Fixture fixture("open_whole");
    const QRect area = fixture.area();
    // Larger than the workspace, one that fits at 1:1, very wide, very tall, tiny, and a little
    // wider than the room, which shows it at 1:2 in a window of about half the room; each opened
    // beside the one before.
    const std::vector<QSize> sizes{QSize(2400, 1600), QSize(200, 150),
                                   QSize(8000, 300),  QSize(300, 6000),
                                   QSize(40, 30),     QSize(area.width() - 100, 333)};
    int step = 0;
    for (const QSize size : sizes) {
        ImageWindow& window = fixture.open(test_image(static_cast<std::size_t>(size.width()),
                                                      static_cast<std::size_t>(size.height())),
                                           "open_" + std::to_string(step) + ".fits");
        const QPoint corner(8 + 24 * step, 8 + 24 * step);
        check_opened_whole(area, window, corner, size);
        ++step;
    }
    // The large one: the whole image, as Zoom to Whole-Ratio Fit shows it, and the window hugs
    // it; resized, the view goes on fitting at a whole ratio, as after the command.
    ImageWindow& large = *fixture.window.image_windows().front();
    CHECK(large.view().fit() == ImageView::Fit::whole_ratio);
    const double steps = 1.0 / large.view().scale();
    REQUIRE(steps >= 2.0);
    QMdiSubWindow& large_sub = sub_of(large);
    const QRect opened = large_sub.geometry();
    large_sub.resize(large_sub.width() - 10, large_sub.height());
    Fixture::settle();
    CHECK(large.view().fit() == ImageView::Fit::whole_ratio);
    CHECK(large.view().scale() == 1.0 / (steps + 1.0));
    large_sub.setGeometry(opened);
    Fixture::settle();
    CHECK(large.view().scale() == 1.0 / steps);
    // A little wider than the room: 1:2, in a window of about half the room.
    ImageWindow& wide = *fixture.window.image_windows().back();
    CHECK(wide.view().scale() == 0.5);
    CHECK(sub_of(wide).width() < area.width() / 2 + around_view(wide).width());
    // A corner set free is taken again.
    fixture.window.close_image_window(&large);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == sizes.size() - 1; }));
    ImageWindow& again = fixture.open(test_image(600, 400), "again.fits");
    check_opened_whole(area, again, QPoint(8, 8), QSize(600, 400));
}

TEST_CASE("image window: several images opened at once each start whole, apart",
          "[app][image_window]") {
    Fixture fixture("open_several");
    QStringList files;
    const std::vector<QSize> sizes{QSize(1800, 1200), QSize(500, 900), QSize(120, 80)};
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        const auto path = fixture.directory / ("several_" + std::to_string(i) + ".fits");
        starbench::save_image(test_image(static_cast<std::size_t>(sizes[i].width()),
                                         static_cast<std::size_t>(sizes[i].height())),
                              path);
        files << text_of(path);
    }
    fixture.window.open_files(files);
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    Fixture::settle();
    const auto windows = fixture.window.image_windows();
    REQUIRE(windows.size() == sizes.size());
    std::vector<QPoint> corners;
    for (ImageWindow* window : windows) {
        const QString name = window->session().name();
        const std::size_t index = static_cast<std::size_t>(name.mid(8, 1).toInt());
        REQUIRE(index < sizes.size());
        const QPoint corner = sub_of(*window).pos();
        CHECK(std::find(corners.begin(), corners.end(), corner) == corners.end());
        corners.push_back(corner);
        check_opened_whole(fixture.area(), *window, corner, sizes[index]);
        // Each keeps its title bar in view above the windows opened after it.
        CHECK(corner.x() % 24 == 8);
        CHECK(corner.y() == corner.x());
    }
}

TEST_CASE("image window: an image opened before the workspace is shown starts whole",
          "[app][image_window]") {
    const auto directory = starbench::test::fresh_directory("app_image_window_hidden");
    TestSettings settings(QStringLiteral("image-window-hidden"));
    QThreadPool pool;
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    const auto path = directory / "hidden.fits";
    starbench::save_image(test_image(2400, 1600), path);
    window.open_files({text_of(path)});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    Fixture::settle();
    REQUIRE(window.image_windows().size() == 1);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    Fixture::settle();
    check_opened_whole(QRect(QPoint(0, 0), window.workspace().viewport()->size()),
                       *window.image_windows().front(), QPoint(8, 8), QSize(2400, 1600));
}

TEST_CASE("image window: the view commands on a large image", "[app][image_window]") {
    Fixture fixture("large");
    const std::size_t width = 2400;
    const std::size_t height = 1600;
    ImageWindow& window = fixture.open(test_image(width, height), "large.fits");
    ImageView& view = window.view();
    QMdiSubWindow& sub = sub_of(window);
    const QRect area = fixture.area();
    const double ratio = view.devicePixelRatioF();

    // Zoom to Fit: the whole image at the largest zoom the workspace has room for; the window
    // hugs the image in one direction and lies inside the workspace.
    sub.setGeometry(QRect(200, 150, 400, 300));
    Fixture::settle();
    window.zoom_to_fit();
    Fixture::settle();
    CHECK(view.fit() == ImageView::Fit::whole);
    CHECK(area.contains(sub.geometry()));
    const QSize around = around_view(window);
    const QSize room = area.size() - around;
    const double best = std::min(room.width() * ratio / static_cast<double>(width),
                                 room.height() * ratio / static_cast<double>(height));
    CHECK(std::abs(view.scale() - best) < 1e-9);
    CHECK(view.size().boundedTo(view.size_for(view.scale())) == view.size_for(view.scale()));
    CHECK((view.width() == room.width() || view.height() == room.height()));
    // Resized, the view goes on fitting.
    sub.resize(sub.width() - 100, sub.height() - 80);
    Fixture::settle();
    CHECK(view.fit() == ImageView::Fit::whole);
    CHECK(view.scale() < best);

    // Zoom to Whole-Ratio Fit: 1:n, the largest that fits into the workspace.
    window.zoom_to_whole_ratio_fit();
    Fixture::settle();
    CHECK(view.fit() == ImageView::Fit::whole_ratio);
    const double n = 1.0 / view.scale();
    CHECK(n == std::round(n));
    CHECK(n >= 2.0);
    CHECK(std::ceil(static_cast<double>(width) / n) <= room.width() * ratio);
    CHECK(std::ceil(static_cast<double>(height) / n) <= room.height() * ratio);
    CHECK((static_cast<double>(width) / (n - 1.0) > room.width() * ratio ||
           static_cast<double>(height) / (n - 1.0) > room.height() * ratio));
    CHECK(view.size() == view.size_for(view.scale()));
    CHECK(area.contains(sub.geometry()));

    // Fit Window to Image at 1:4: the zoom stays, the view is the image's size. The window starts
    // a little higher than its least height, which the strip's buttons set.
    view.set_scale_at_centre(0.25 * ratio);
    sub.setGeometry(QRect(area.width() - 200, area.height() - 170, 180, 160));
    Fixture::settle();
    window.fit_window_to_image();
    Fixture::settle();
    CHECK(view.scale() == 0.25 * ratio);
    CHECK(view.size() == QSize(600, 400));
    CHECK(area.contains(sub.geometry()));
    CHECK(sub.size() == QSize(600, 400) + around);

    // At 1:1 the image is larger than the workspace: the window takes all of it, the zoom stays
    // and the view scrolls.
    window.zoom_actual_pixels();
    window.fit_window_to_image();
    Fixture::settle();
    CHECK(view.scale() == 1.0);
    CHECK(sub.geometry() == area);
    // Actual Pixels keeps the window's size.
    sub.setGeometry(QRect(10, 10, 500, 400));
    Fixture::settle();
    window.zoom_to_fit();
    Fixture::settle();
    const QRect fitted = sub.geometry();
    window.zoom_actual_pixels();
    Fixture::settle();
    CHECK(view.scale() == 1.0);
    CHECK(view.fit() == ImageView::Fit::none);
    CHECK(sub.geometry() == fitted);
}

TEST_CASE("image window: the view commands on a small image", "[app][image_window]") {
    Fixture fixture("small");
    ImageWindow& window = fixture.open(test_image(40, 30), "small.fits");
    ImageView& view = window.view();
    QMdiSubWindow& sub = sub_of(window);
    const QRect area = fixture.area();
    const double ratio = view.devicePixelRatioF();

    // Whole-ratio fit never goes above 1:1; the window shrinks as far as it can.
    window.zoom_to_whole_ratio_fit();
    Fixture::settle();
    CHECK(view.scale() == 1.0);
    CHECK(sub.size() ==
          (view.size_for(1.0) + around_view(window)).expandedTo(sub.minimumSizeHint()));
    // Zoom to Fit enlarges it to the workspace.
    window.zoom_to_fit();
    Fixture::settle();
    CHECK(view.scale() > 1.0);
    CHECK(area.contains(sub.geometry()));
    const QSize room = area.size() - around_view(window);
    CHECK(std::abs(view.scale() -
                   std::min(room.width() * ratio / 40.0, room.height() * ratio / 30.0)) < 1e-9);
    // Fit Window to Image at 1:1: as small as the window can be.
    window.zoom_actual_pixels();
    window.fit_window_to_image();
    Fixture::settle();
    CHECK(view.scale() == 1.0);
    CHECK(sub.size() ==
          (view.size_for(1.0) + around_view(window)).expandedTo(sub.minimumSizeHint()));
}

TEST_CASE("image window: maximised and minimised windows keep their size", "[app][image_window]") {
    Fixture fixture("maximised");
    ImageWindow& window = fixture.open(test_image(1200, 900), "max.fits");
    ImageView& view = window.view();
    QMdiSubWindow& sub = sub_of(window);
    QSignalSpy messages(&window, &ImageWindow::message);

    sub.showMaximized();
    Fixture::settle();
    const QRect maximised = sub.geometry();
    window.zoom_actual_pixels();
    window.zoom_to_fit();
    Fixture::settle();
    CHECK(sub.geometry() == maximised);
    CHECK(sub.isMaximized());
    CHECK(view.fit() == ImageView::Fit::whole);
    CHECK(std::abs(view.scale() - view.fitting_scale(QSizeF(view.size()) * view.devicePixelRatioF(),
                                                     ImageView::Fit::whole)) < 1e-9);
    window.zoom_to_whole_ratio_fit();
    Fixture::settle();
    CHECK(sub.geometry() == maximised);
    CHECK(view.scale() == view.fitting_scale(QSizeF(view.size()) * view.devicePixelRatioF(),
                                             ImageView::Fit::whole_ratio));
    CHECK(messages.isEmpty());
    const double scale = view.scale();
    window.fit_window_to_image();
    Fixture::settle();
    CHECK(sub.geometry() == maximised);
    CHECK(view.scale() == scale);
    REQUIRE(messages.size() == 1);
    CHECK(messages.at(0).at(0).toString().contains(QStringLiteral("maximised")));

    sub.showNormal();
    sub.showMinimized();
    Fixture::settle();
    const QRect minimised = sub.geometry();
    window.fit_window_to_image();
    Fixture::settle();
    CHECK(sub.geometry() == minimised);
    REQUIRE(messages.size() == 2);
    CHECK(messages.at(1).at(0).toString().contains(QStringLiteral("minimised")));
}

TEST_CASE("image window: renaming an image, and where its name shows", "[app][image_window]") {
    Fixture fixture("rename");
    ImageWindow& other = fixture.open(test_image(50, 40), "b.fits");
    ImageWindow& window = fixture.open(test_image(60, 50), "a.fits");
    ImageSession& session = window.session();
    ProcessWindow* process =
        fixture.window.open_process_window(starbench::app::test::process("arcsinh_stretch"));
    fixture.window.activate(&window);
    Fixture::settle();
    REQUIRE(process->target_line()->text() == QStringLiteral("Target: a"));

    // Accepted: trimmed; titles, tab, panels and the target line follow; no step, no change.
    CHECK(fixture.window.rename_image(&window, QStringLiteral("  Andromeda  ")).isEmpty());
    Fixture::settle();
    CHECK(session.name() == QStringLiteral("Andromeda"));
    CHECK(session.name_chosen());
    CHECK(window.windowTitle().startsWith(QStringLiteral("Andromeda")));
    CHECK(window.strip().tab().name() == QStringLiteral("Andromeda"));
    CHECK(window.strip().tab().toolTip().contains(QStringLiteral("a.fits")));
    CHECK(process->target_line()->text().contains(QStringLiteral("Andromeda")));
    CHECK(fixture.window.layers_panel().title_label()->toolTip().startsWith(
        QStringLiteral("Andromeda")));
    CHECK(fixture.window.history_panel().title_label()->text() == QStringLiteral("Andromeda"));
    CHECK_FALSE(session.modified());
    CHECK_FALSE(window.isWindowModified());
    CHECK(session.document().history().empty());
    CHECK(session.file_name() == QStringLiteral("a.fits"));

    // Refused: taken (in any case), empty; the name stays.
    CHECK(fixture.window.rename_image(&window, QStringLiteral("B"))
              .contains(QStringLiteral("Another open image is called B")));
    CHECK(fixture.window.rename_image(&window, QStringLiteral(" \t "))
              .contains(QStringLiteral("empty")));
    CHECK(session.name() == QStringLiteral("Andromeda"));
    // The image's own name in another case is no clash; the name from the file counts as given
    // by the program again, the file's name with its extension as chosen.
    CHECK(window.rename(QStringLiteral("ANDROMEDA")).isEmpty());
    CHECK(window.rename(QStringLiteral("a.fits")).isEmpty());
    CHECK(session.name_chosen());
    CHECK(window.rename(QStringLiteral("a")).isEmpty());
    CHECK_FALSE(session.name_chosen());
    CHECK(window.rename(QStringLiteral("Andromeda")).isEmpty());

    // The field: opened by a double-click on the tab, with the name selected.
    QTest::mouseDClick(&window.strip().tab(), Qt::LeftButton, Qt::NoModifier, QPoint(8, 20));
    QLineEdit* field = window.rename_field();
    REQUIRE(field != nullptr);
    CHECK(field->isVisible());
    CHECK(field->text() == QStringLiteral("Andromeda"));
    CHECK(field->selectedText() == QStringLiteral("Andromeda"));
    CHECK(field->geometry().left() >= window.strip().geometry().right());
    // A taken name: the reason next to the field, which stays open.
    field->setText(QStringLiteral("b"));
    QTest::keyClick(field, Qt::Key_Return);
    REQUIRE(window.rename_field() == field);
    QLabel* problem = window.rename_problem();
    REQUIRE(problem != nullptr);
    CHECK(problem->isVisible());
    CHECK(problem->text().contains(QStringLiteral("Another open image is called b.")));
    CHECK(problem->geometry().top() > field->geometry().top());
    CHECK(session.name() == QStringLiteral("Andromeda"));
    // Typing hides the reason; Escape gives up.
    QTest::keyClicks(field, QStringLiteral("x"));
    CHECK_FALSE(problem->isVisible());
    QTest::keyClick(field, Qt::Key_Escape);
    CHECK(window.rename_field() == nullptr);
    CHECK(session.name() == QStringLiteral("Andromeda"));

    // From the File menu: Enter takes the name.
    fixture.window.rename_action()->trigger();
    field = window.rename_field();
    REQUIRE(field != nullptr);
    QTest::keyClicks(field, QStringLiteral("M31"));
    CHECK(field->text() == QStringLiteral("M31"));
    QTest::keyClick(field, Qt::Key_Return);
    CHECK(window.rename_field() == nullptr);
    CHECK(session.name() == QStringLiteral("M31"));

    // From the tab's menu; leaving the field gives up.
    const QPoint inside(6, 12);
    QContextMenuEvent menu_event(QContextMenuEvent::Mouse, inside,
                                 window.strip().tab().mapToGlobal(inside));
    QApplication::sendEvent(&window.strip().tab(), &menu_event);
    auto* menu = window.findChild<QMenu*>(QStringLiteral("image_name_menu"));
    REQUIRE(menu != nullptr);
    auto* rename = menu->findChild<QAction*>(QStringLiteral("rename_image"));
    REQUIRE(rename != nullptr);
    CHECK(menu->findChild<QAction*>(QStringLiteral("duplicate_image")) != nullptr);
    menu->close();
    rename->trigger();
    field = window.rename_field();
    REQUIRE(field != nullptr);
    field->setText(QStringLiteral("Never taken"));
    // A click into the image makes the main window active again, in front of the process
    // window that floats above it, and gives the view the focus.
    fixture.window.activateWindow();
    REQUIRE(wait_until([&] { return fixture.window.isActiveWindow(); }));
    window.view().setFocus(Qt::MouseFocusReason);
    Fixture::settle();
    CHECK(window.rename_field() == nullptr);
    CHECK(session.name() == QStringLiteral("M31"));

    // Save As keeps a chosen name; the tip names the file.
    CHECK(other.session().name() == QStringLiteral("b"));
    const auto formats = starbench::app::save_formats();
    const auto xisf = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
        return format.format == starbench::FileFormat::xisf &&
               format.samples == starbench::SampleFormat::float32;
    });
    REQUIRE(xisf != formats.end());
    fixture.window.activate(&window);
    fixture.window.save_active_image(text_of(fixture.directory / "saved.xisf"), *xisf);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.name() == QStringLiteral("M31"));
    CHECK(session.file_name() == QStringLiteral("saved.xisf"));
    CHECK(window.strip().tab().toolTip().contains(QStringLiteral("saved.xisf")));
}

TEST_CASE("image window: open images with equal file names get numbers", "[app][image_window]") {
    Fixture fixture("unique");
    const Image image = test_image(30, 20);
    ImageWindow& first = fixture.open(image, "one/M31.fits");
    ImageWindow& second = fixture.open(image, "two/M31.fits");
    ImageWindow& third = fixture.open(image, "three/m31.FITS");
    CHECK(first.session().name() == QStringLiteral("M31"));
    CHECK(second.session().name() == QStringLiteral("M31 [2]"));
    CHECK(third.session().name() == QStringLiteral("m31 [3]"));
    CHECK(first.windowTitle().startsWith(QStringLiteral("M31[*]")));
    CHECK(second.windowTitle().startsWith(QStringLiteral("M31 [2]")));
    // A name of the program's is not chosen; a name that is free again is given again.
    CHECK_FALSE(second.session().name_chosen());
    fixture.window.close_image_window(&first);
    Fixture::settle();
    ImageWindow& fourth = fixture.open(image, "one/M31.fits");
    CHECK(fourth.session().name() == QStringLiteral("M31"));
    CHECK(fixture.window.unique_image_name(QStringLiteral("m31")) == QStringLiteral("m31 [4]"));
}

TEST_CASE("image window: an image is named after its file without the extension; Save As follows "
          "the file unless the name was chosen",
          "[app][image_window][names]") {
    Fixture fixture("file_names");
    const auto formats = starbench::app::save_formats();
    const auto format = [&](starbench::FileFormat wanted) {
        const auto found = std::find_if(formats.begin(), formats.end(), [&](const auto& each) {
            return each.format == wanted && each.samples == starbench::SampleFormat::float32;
        });
        REQUIRE(found != formats.end());
        return *found;
    };
    const auto save = [&](ImageWindow& window, const std::string& file,
                          starbench::FileFormat wanted) {
        fixture.window.activate(&window);
        fixture.window.save_active_image(text_of(fixture.directory / file), format(wanted));
        REQUIRE(wait_until([&] { return !window.session().busy(); }));
        Fixture::settle();
    };
    const Image image = test_image(30, 20);
    // Two files with one name in two formats: the second gets a number, not its extension.
    ImageWindow& fits = fixture.open(image, "M31.fits");
    ImageWindow& xisf = fixture.open(image, "M31.xisf");
    CHECK(fits.session().name() == QStringLiteral("M31"));
    CHECK(fits.session().default_name() == QStringLiteral("M31"));
    CHECK(xisf.session().name() == QStringLiteral("M31 [2]"));
    CHECK(xisf.session().default_name() == QStringLiteral("M31"));
    CHECK_FALSE(xisf.session().name_chosen());
    // A dot that is not the extension's stays.
    ImageWindow& dotted = fixture.open(image, "NGC 7000.Ha.fits");
    CHECK(dotted.session().name() == QStringLiteral("NGC 7000.Ha"));
    // The file shows in the tab's tip, with its folder and extension.
    CHECK(fits.strip().tab().toolTip().contains(fits.session().file_text()));
    CHECK(fits.session().file_text().endsWith(QStringLiteral("M31.fits")));
    CHECK(fits.session().file_name() == QStringLiteral("M31.fits"));

    // Saved over its own file: the file and the name stay.
    const QString own_file = fits.session().file_path();
    save(fits, "M31.fits", starbench::FileFormat::fits);
    CHECK(fits.session().file_path() == own_file);
    CHECK(fits.session().name() == QStringLiteral("M31"));
    CHECK(std::filesystem::exists(fixture.directory / "M31.fits"));

    // A name from the file follows the file it is saved as, without the extension.
    save(xisf, "Andromeda.fits", starbench::FileFormat::fits);
    CHECK(xisf.session().file_name() == QStringLiteral("Andromeda.fits"));
    CHECK(xisf.session().name() == QStringLiteral("Andromeda"));
    CHECK_FALSE(xisf.session().name_chosen());
    // Saved as a file whose name is taken by another image: a number again.
    save(xisf, "M31.xisf", starbench::FileFormat::xisf);
    CHECK(xisf.session().name() == QStringLiteral("M31 [2]"));

    // Renamed, the name stays through Save As; renamed to the name from the file, it follows
    // the file again.
    CHECK(fixture.window.rename_image(&dotted, QStringLiteral("North America")).isEmpty());
    CHECK(dotted.session().name_chosen());
    save(dotted, "NGC 7000 final.xisf", starbench::FileFormat::xisf);
    CHECK(dotted.session().name() == QStringLiteral("North America"));
    CHECK(dotted.session().file_name() == QStringLiteral("NGC 7000 final.xisf"));
    CHECK(fixture.window.rename_image(&dotted, QStringLiteral("NGC 7000 final")).isEmpty());
    CHECK_FALSE(dotted.session().name_chosen());
    save(dotted, "NGC 7000.Ha.fit", starbench::FileFormat::fits);
    CHECK(dotted.session().name() == QStringLiteral("NGC 7000.Ha"));
    // The file's name with its extension is a name of the user's.
    CHECK(fixture.window.rename_image(&dotted, QStringLiteral("NGC 7000.Ha.fit")).isEmpty());
    CHECK(dotted.session().name_chosen());
}

TEST_CASE("image window: a copy has the layers, the selection and the look of its source",
          "[app][image_window]") {
    Fixture fixture("copy");
    const Image image = test_image(120, 80, 3);
    ImageWindow& source = fixture.open(image, "source.fits");
    ImageSession& session = source.session();
    // A pixel layer with a mask, a group, an adjustment layer and a selection.
    run_step(session, [&](QObject* owner) { return session.add_pixel_layer(owner, true); });
    const auto pixel_layer = session.document().active_layer();
    run_step(session, [&](QObject* owner) {
        return session.select_shape(owner, starbench::SelectionShape::rectangle(10, 10, 60, 50),
                                    0.0, starbench::SelectionCombination::replace);
    });
    run_step(session,
             [&](QObject* owner) { return session.add_layer_mask(owner, pixel_layer, true); });
    REQUIRE_FALSE(session.document().selection());
    run_step(session, [&](QObject* owner) {
        return session.group_layer(owner, pixel_layer, QStringLiteral("Stars"));
    });
    const starbench::Process& process = starbench::app::test::process("arcsinh_stretch");
    run_step(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, process, process.default_parameters());
    });
    // A separate selection on the image, after the adjustment layer, which would
    // take it as its mask.
    run_step(session, [&](QObject* owner) {
        return session.select_shape(owner, starbench::SelectionShape::rectangle(20, 15, 50, 40),
                                    0.0, starbench::SelectionCombination::replace);
    });
    REQUIRE(wait_until([&] { return !session.busy(); }));
    sub_of(source).setGeometry(QRect(10, 10, 400, 300));
    Fixture::settle();
    source.view().set_display_stretch(false);
    source.view().set_scale_at_centre(0.5 * source.view().devicePixelRatioF());
    const std::size_t steps = session.document().history().size();

    ImageWindow* made = fixture.window.duplicate_image(&source);
    REQUIRE(made != nullptr);
    ImageWindow& copy = *made;
    ImageSession& copied = copy.session();
    Fixture::settle();
    REQUIRE(wait_until([&] { return !copied.busy(); }));
    CHECK(fixture.window.active_image_window() == &copy);
    CHECK(copied.name() == QStringLiteral("source copy"));
    CHECK(copied.copied_from() == QStringLiteral("source"));
    CHECK(copied.file_path().isEmpty());
    CHECK(copied.modified());
    CHECK(copy.isWindowModified());
    CHECK(copy.strip().tab().toolTip().contains(QStringLiteral("Not saved to a file yet")));
    CHECK(fixture.window.log().entries().back().text.startsWith(
        QStringLiteral("Copied source as source copy")));

    // The same layers, masks, groups, selection and pixels, bit for bit.
    const starbench::Document& original = session.document();
    const starbench::Document& document = copied.document();
    REQUIRE(document.layer_count() == original.layer_count());
    for (std::size_t i = 0; i < document.layer_count(); ++i) {
        const starbench::Layer& a = original.layer_at(i);
        const starbench::Layer& b = document.layer_at(i);
        CHECK(a.id() == b.id());
        CHECK(a.kind() == b.kind());
        CHECK(a.name() == b.name());
        CHECK(a.parent() == b.parent());
        CHECK((a.mask() != nullptr) == (b.mask() != nullptr));
    }
    CHECK(document.layer(pixel_layer).mask() != nullptr);
    REQUIRE(document.selection().has_value());
    CHECK(identical(*copied.image(), *session.image()));
    // The look: zoom and display stretch; beside the source, at its size.
    CHECK(sub_of(copy).size() == sub_of(source).size());
    CHECK(sub_of(copy).pos() != sub_of(source).pos());
    CHECK(copy.view().scale() == source.view().scale());
    CHECK(copy.view().display_stretch() == source.view().display_stretch());
    CHECK(copy.view().converted() == source.view().converted());

    // Its history starts with the copy.
    CHECK(document.history().empty());
    CHECK_FALSE(copied.undo_description().has_value());
    CHECK(copied.start_text() == QStringLiteral("Copy of source"));
    starbench::app::HistoryPanel& history = fixture.window.history_panel();
    REQUIRE(history.session() == &copied);
    CHECK(history.model()
              .data(history.model().index(0), Qt::DisplayRole)
              .toString()
              .contains(QStringLiteral("Copy of source")));

    // Independent both ways.
    const Image before = *session.image();
    run_step(copied, [&](QObject* owner) { return copied.flatten_image(owner); });
    REQUIRE(wait_until([&] { return !copied.busy(); }));
    CHECK(copied.document().layer_count() == 1);
    CHECK(session.document().layer_count() > 1);
    CHECK(identical(*session.image(), before));
    run_step(session, [&](QObject* owner) { return session.undo(owner); });
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().history_position() == steps - 1);
    CHECK(copied.document().layer_count() == 1);
    CHECK(copied.document().history().size() == 1);
    run_step(copied, [&](QObject* owner) { return copied.undo(owner); });
    REQUIRE(wait_until([&] { return !copied.busy(); }));
    CHECK(identical(*copied.image(), before));

    // A second copy gets a number; Save As gives the copy its file and the file's name. The copy
    // has layers, so only a project leaves it unmodified.
    ImageWindow* again = fixture.window.duplicate_image(&source);
    REQUIRE(again != nullptr);
    CHECK(again->session().name() == QStringLiteral("source copy [2]"));
    const auto formats = starbench::app::save_formats();
    const auto xisf = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
        return format.format == starbench::FileFormat::xisf &&
               format.samples == starbench::SampleFormat::float32 && format.project;
    });
    REQUIRE(xisf != formats.end());
    fixture.window.activate(&copy);
    const auto target = fixture.directory / "copy.xisf";
    fixture.window.save_active_image(text_of(target), *xisf);
    REQUIRE(wait_until([&] { return !copied.busy(); }));
    CHECK(copied.name() == QStringLiteral("copy"));
    CHECK_FALSE(copied.modified());
    CHECK(identical(starbench::load_image(target), *copied.image()));
    // Closing the source leaves the copies as they are.
    fixture.window.close_image_window(&source);
    Fixture::settle();
    CHECK(identical(*copied.image(), before));
}

TEST_CASE("image window: Duplicate with History copies the steps with undo and redo",
          "[app][image_window]") {
    Fixture fixture("copy_history");
    ImageWindow& source = fixture.open(test_image(120, 80, 3), "source.fits");
    ImageSession& session = source.session();
    const auto opened = session.image();
    // Steps on a layer, the selection and a mask; the last one undone.
    run_step(session, [&](QObject* owner) { return session.add_pixel_layer(owner, true); });
    const auto pixel_layer = session.document().active_layer();
    run_step(session, [&](QObject* owner) {
        return session.select_shape(owner, starbench::SelectionShape::rectangle(10, 10, 60, 50),
                                    0.0, starbench::SelectionCombination::replace);
    });
    run_step(session,
             [&](QObject* owner) { return session.add_layer_mask(owner, pixel_layer, true); });
    run_step(session, [&](QObject* owner) { return session.undo(owner); });
    const std::size_t steps = session.document().history().size();
    REQUIRE(steps == 3);
    REQUIRE(session.document().history_position() == 2);

    // File › Duplicate with History, offered with an image as Duplicate is.
    QAction* action = fixture.window.duplicate_history_action();
    REQUIRE(action != nullptr);
    CHECK(action->isEnabled());
    CHECK(action->text() == QStringLiteral("Duplicate with Hi&story"));
    action->trigger();
    Fixture::settle();
    REQUIRE(fixture.window.image_windows().size() == 2);
    ImageWindow* made = fixture.window.active_image_window();
    REQUIRE(made != nullptr);
    REQUIRE(made != &source);
    ImageSession& copied = made->session();
    REQUIRE(wait_until([&] { return !copied.busy(); }));
    CHECK(copied.name() == QStringLiteral("source copy"));
    CHECK(copied.history_copied());
    CHECK(copied.file_path().isEmpty());
    CHECK(copied.modified());
    CHECK(fixture.window.log().entries().back().text.startsWith(
        QStringLiteral("Copied source as source copy with its history (its layers, selection and "
                       "steps, sharing their pixels) in ")));

    // The same steps at the same position, the layers and the selection as they are now.
    const starbench::Document& document = copied.document();
    REQUIRE(document.history().size() == steps);
    CHECK(document.history_position() == 2);
    for (std::size_t i = 0; i < steps; ++i) {
        CHECK(document.history()[i].description == session.document().history()[i].description);
    }
    CHECK(document.layer_count() == 2);
    CHECK(document.selection().has_value());
    CHECK(document.layer(pixel_layer).mask() == nullptr);
    CHECK(copied.image() == session.image());
    CHECK(copied.redo_description() == session.redo_description());
    // The history panel shows them, and where the first state came from.
    starbench::app::HistoryPanel& history = fixture.window.history_panel();
    REQUIRE(history.session() == &copied);
    REQUIRE(history.model().rowCount() == static_cast<int>(steps) + 1);
    CHECK(history.model()
              .data(history.model().index(0), Qt::DisplayRole)
              .toString()
              .contains(QStringLiteral("Opened (history of source)")));

    // Redo brings the mask back in the copy alone; undo to the first state takes the layer and
    // the selection away again.
    run_step(copied, [&](QObject* owner) { return copied.redo(owner); });
    CHECK(copied.document().layer(pixel_layer).mask() != nullptr);
    CHECK_FALSE(copied.document().selection());
    CHECK(session.document().history_position() == 2);
    CHECK(session.document().layer(pixel_layer).mask() == nullptr);
    run_step(copied, [&](QObject* owner) { return copied.move_to(owner, 0); });
    CHECK(copied.document().layer_count() == 1);
    CHECK_FALSE(copied.document().selection().has_value());
    CHECK(identical(*copied.image(), *opened));
    CHECK(session.document().layer_count() == 2);
    CHECK(session.document().selection().has_value());

    // The tab's context menu offers it too.
    const QPoint inside(6, 12);
    QContextMenuEvent menu_event(QContextMenuEvent::Mouse, inside,
                                 source.strip().tab().mapToGlobal(inside));
    QApplication::sendEvent(&source.strip().tab(), &menu_event);
    auto* menu = source.findChild<QMenu*>(QStringLiteral("image_name_menu"));
    REQUIRE(menu != nullptr);
    auto* with_history = menu->findChild<QAction*>(QStringLiteral("duplicate_image_with_history"));
    REQUIRE(with_history != nullptr);
    CHECK(with_history->text() == QStringLiteral("Duplicate with Hi&story"));
    menu->close();
    with_history->trigger();
    Fixture::settle();
    REQUIRE(fixture.window.image_windows().size() == 3);
    ImageSession& second = fixture.window.image_windows().back()->session();
    CHECK(second.name() == QStringLiteral("source copy [2]"));
    CHECK(second.history_copied());
    CHECK(second.document().history().size() == steps);

    // Enabled and disabled with Duplicate: without an image there is nothing to copy.
    for (ImageWindow* window : fixture.window.image_windows()) {
        fixture.window.close_image_window(window);
    }
    REQUIRE(wait_until([&] { return fixture.window.image_windows().empty(); }));
    Fixture::settle();
    CHECK(fixture.window.duplicate_history_action()->isEnabled() ==
          fixture.window.duplicate_action()->isEnabled());
}

TEST_CASE("image window: a name that holds a marker such as %1 is copied as it is",
          "[app][image_window]") {
    Fixture fixture("copy_marker");
    ImageWindow& source = fixture.open(test_image(40, 30, 1), "marker.fits");
    REQUIRE(fixture.window.rename_image(&source, QStringLiteral("M31 %1")).isEmpty());
    ImageWindow* first = fixture.window.duplicate_image(&source);
    REQUIRE(first != nullptr);
    CHECK(first->session().name() == QStringLiteral("M31 %1 copy"));
    ImageWindow* second = fixture.window.duplicate_image(&source, std::nullopt, true);
    REQUIRE(second != nullptr);
    CHECK(second->session().name() == QStringLiteral("M31 %1 copy [2]"));
    CHECK(fixture.window.log().entries().back().text.startsWith(
        QStringLiteral("Copied M31 %1 as M31 %1 copy [2] with its history (its layers, "
                       "selection and steps, sharing their pixels) in ")));
    CHECK(fixture.window.log().entries().back().text.endsWith(QStringLiteral(" s.")));
    CHECK(second->session().start_text() == QStringLiteral("Opened (history of M31 %1)"));
}

TEST_CASE("image window: dragging the name tab onto the empty workspace makes a copy there",
          "[app][image_window]") {
    Fixture fixture("drag");
    ImageWindow& source = fixture.open(test_image(200, 150), "drag.fits");
    QMdiSubWindow& sub = sub_of(source);
    sub.setGeometry(QRect(10, 10, 300, 260));
    // Stretched by a step, with the display stretch on: the copy, whose history starts after
    // the step, takes the switch of its source's window as it is.
    ImageSession& session = source.session();
    const starbench::Process& stretch = starbench::app::test::process("arcsinh_stretch");
    run_step(session, [&](QObject* owner) {
        return session.apply(owner, stretch, stretch.default_parameters(), {});
    });
    source.view().set_display_stretch(true);
    Fixture::settle();
    QWidget& viewport = *fixture.window.workspace().viewport();

    // Dropped on the empty workspace: a copy whose name tab lies under the pointer.
    const QPoint drop_point(560, 200);
    REQUIRE_FALSE(sub.geometry().contains(drop_point));
    int drags = 0;
    std::optional<Qt::DropAction> ended;
    {
        DragRunner runner([&](QDrag& drag) {
            ++drags;
            CHECK(drag.mimeData()->hasFormat(QString::fromLatin1(ImageWindow::mime_type)));
            CHECK(ImageWindow::dragged(*drag.mimeData(), fixture.window.image_windows()) ==
                  &source);
            CHECK_FALSE(drag.pixmap().isNull());
            ended = deliver(drag, viewport, drop_point);
            return *ended;
        });
        drag_tab(source);
    }
    CHECK(drags == 1);
    CHECK(ended == Qt::CopyAction);
    REQUIRE(fixture.window.image_windows().size() == 2);
    ImageWindow& copy = *fixture.window.image_windows().back();
    Fixture::settle();
    CHECK(copy.session().name() == QStringLiteral("drag copy"));
    const QRect tab(copy.strip().tab().mapTo(&viewport, QPoint(0, 0)), copy.strip().tab().size());
    CHECK(tab.contains(drop_point));
    CHECK(identical(*copy.session().image(), *source.session().image()));
    CHECK(copy.view().display_stretch());
    CHECK(copy.view().shown_display_stretch().transfers ==
          source.view().shown_display_stretch().transfers);
    CHECK(fixture.area().contains(sub_of(copy).geometry()));
    CHECK(sub_of(copy).size() == sub.size());

    // Near the edge of the workspace the copy gets smaller to lie inside it.
    const QRect area = fixture.area();
    const QPoint near_edge(area.width() - 120, area.height() - 100);
    {
        DragRunner runner([&](QDrag& drag) { return deliver(drag, viewport, near_edge); });
        drag_tab(source);
    }
    REQUIRE(fixture.window.image_windows().size() == 3);
    ImageWindow& edge = *fixture.window.image_windows().back();
    Fixture::settle();
    CHECK(edge.session().name() == QStringLiteral("drag copy [2]"));
    CHECK(area.contains(sub_of(edge).geometry()));
    CHECK(sub_of(edge).width() <= sub.width());
    fixture.window.close_image_window(&edge);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 2; }));

    // Dropped on a window, or not dropped: nothing.
    const QPoint on_window = sub.geometry().center();
    {
        DragRunner runner([&](QDrag& drag) { return deliver(drag, viewport, on_window); });
        drag_tab(source);
    }
    {
        DragRunner runner([](QDrag& /*drag*/) { return Qt::IgnoreAction; });
        drag_tab(source);
    }
    CHECK(fixture.window.image_windows().size() == 2);

    // Data from another program, or of a window that is gone, names no window.
    QMimeData foreign;
    foreign.setData(QString::fromLatin1(ImageWindow::mime_type), QByteArray("1 1"));
    CHECK(ImageWindow::dragged(foreign, fixture.window.image_windows()) == nullptr);
    std::unique_ptr<QMimeData> own(source.mime_data());
    CHECK(ImageWindow::dragged(*own, fixture.window.image_windows()) == &source);
    fixture.window.close_image_window(&source);
    Fixture::settle();
    CHECK(ImageWindow::dragged(*own, fixture.window.image_windows()) == nullptr);

    // Duplicate in the tab's menu and the File menu: a copy beside the source.
    fixture.window.duplicate_action()->trigger();
    Fixture::settle();
    REQUIRE(fixture.window.image_windows().size() == 2);
    ImageWindow& beside = *fixture.window.image_windows().back();
    CHECK(beside.session().name() == QStringLiteral("drag copy copy"));
    CHECK(sub_of(beside).pos() != sub_of(copy).pos());
    const QPoint inside(6, 12);
    QContextMenuEvent menu_event(QContextMenuEvent::Mouse, inside,
                                 copy.strip().tab().mapToGlobal(inside));
    QApplication::sendEvent(&copy.strip().tab(), &menu_event);
    auto* menu = copy.findChild<QMenu*>(QStringLiteral("image_name_menu"));
    REQUIRE(menu != nullptr);
    auto* duplicate = menu->findChild<QAction*>(QStringLiteral("duplicate_image"));
    REQUIRE(duplicate != nullptr);
    menu->close();
    duplicate->trigger();
    Fixture::settle();
    REQUIRE(fixture.window.image_windows().size() == 3);
    CHECK(fixture.window.image_windows().back()->session().name() ==
          QStringLiteral("drag copy copy [2]"));
}
