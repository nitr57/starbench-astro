// SPDX-License-Identifier: GPL-3.0-or-later

// A tour of the main window on the offscreen platform: screenshots of the typical states of the
// program, including applied steps, undo and redo, the Edit menu and the settings dialog, and
// measurements of its speed and memory use, also of a history whose states move between memory,
// recomputation and the history folder. For review, not a test. The tour has its own settings
// file and history folder in the output directory.
//
//     starbench_app_tour <output directory> <large RGB image> <large mono image>
//     starbench_app_tour --startup
//     starbench_app_tour --mcp <output directory> <RGB image>
//
// With --startup the program ends as soon as the empty main window has been drawn, so that the
// whole start of the process can be timed from outside. With --mcp the tour shows the MCP
// server instead: its part of the settings dialog, and the window while an assistant drives it
// (through the protocol core, without a socket).
//
//     starbench_app_tour --icons <output directory> <RGB image>
//
// With --icons the tour shows only the tool panel and the process icons: searching the panel, its
// group of the commands on channels, folding it, icons on the workspace (selected, renamed,
// explained, in front of the windows), an icon and a sequence of icons applied to the image, and
// the icons restored in a new window. The full tour shows them too. The icons are kept in a file
// of the output directory.
//
//     starbench_app_tour --editors <output directory> <RGB image>
//
// With --editors the tour shows only the editors of point lists and texts: the curves window with
// an S-curve over the histogram of the image and the marker of the sample under the pointer, a
// point being dragged with the preview following, the pixel math window with a valid expression,
// with a mistake marked and with the reference open, and the history panel with a long
// expression and its context menu; and the stretches set on the histogram, the hyperbolic
// stretch as it opens, with its sections all open and all folded, and the star selection with
// its sections open and folded. The full tour shows them too.
//     starbench_app_tour --external <output directory> <RGB image>
//
// With --external the tour shows the external tools: their tab of the settings dialog, as found
// on this computer without running any of them, and the process window of a bridge whose program
// is missing (the StarNet path is set to a file that does not exist).
//     starbench_app_tour --selection <output directory> <RGB image>
//
// With --selection the tour shows only the selection: the Selection menu, the star selection
// previewed and applied, the overlay as a tint and alone, a process previewed and applied
// through the selection, the selection inverted, feathered and switched off with the history
// panel, and the selection after a crop; and it measures the overlay at several zooms. Then the
// selection tools: the tool choice, a rectangle being dragged, an ellipse, a lasso around the
// brightest extended object and a polygon lasso in progress. The full tour shows it too.
//
//     starbench_app_tour --previews <output directory> <RGB image>
//
// With --previews the tour measures one preview update of each process with a fast GPU variant
// (the computation as a preview runs it: the process on a copy of the document, its render and
// statistics) on the CPU, on the GPU device of the automatic choice with the reference and with
// the fast variant, and the time from a change of the parameters to the shown result in the
// window; and it shows the noise reduction previewed with the fast variant.
//
//     starbench_app_tour --layers <output directory> <RGB image>
//
// With --layers the tour shows only the layers: the layers panel with adjustment layers, a
// masked and a hidden layer, the Layer menu, the context menu of a row, adjustment layers in
// their process windows, which act continuously, made from the menu and opened again from the
// panel, the history after an editing run, and the image before and after flattening an
// adjustment layer into the pixels.
//
//     starbench_app_tour --painting <output directory> <RGB image>
//
// With --painting the tour shows the painting tools on a copy of the image: the brush's options
// in the tool strip with its outline, a stroke in progress and painted, painting black on the
// layer's mask with the layers panel, and the eraser.
//
//     starbench_app_tour --cloning <output directory> <RGB image>
//
// With --cloning the tour retouches a small star out of a copy of the image with the clone
// stamp: its options before and after the source is set, a stroke in progress with the marker
// of the source, the result, and the place before and after, zoomed in.
//
//     starbench_app_tour --gradient <output directory> <RGB image>
//
// With --gradient the tour shows the gradient tool dragged on the mask of a stretch layer and its
// result with the layers panel, its options for pixels, the magic wand with its default options
// on the core of the galaxy and on the background, Fill in the Layer menu and through the
// selection, and then the tool strip for every tool with its hint in the status line, at
// 1366 x 768 and at 1920 x 1080.
//
//     starbench_app_tour --colour <output directory> <RGB image>
//
// With --colour the tour stretches the image and shows the colour processes previewed over it:
// SCNR with its defaults and with Fine tuning unfolded, and after it is applied,
// Saturation with its defaults, limited to a range of hues with Fine tuning unfolded, and zoomed
// in on the brightest extended object before and with the preview.
//
//     starbench_app_tour --transform <output directory> <RGB image>
//
// With --transform the tour moves a half-transparent copy of the image with the Move tool (the
// strip, a drag in progress and its result), shows Layer › Transform, the Free Transform window
// with its frame, handles and live preview and the rotated and scaled result, a close look at
// stars after the rotation, a quarter turn, the refusal of a hidden layer, and a rotation dragged
// on the image about a corner chosen as the centre. It reports how long the live preview takes
// from a change of the fields to the shown result, at the fitted zoom and at 100 %.
//
//     starbench_app_tour --groups <output directory> <RGB image>
//
// With --groups the tour shows layer groups: a group with two adjustment layers above a stretch,
// listed and folded away in the layers panel, hidden, at half opacity and with a painted mask; a
// layer being dragged into the group and between its layers; the Layer menu and the context menu
// of the group's row; and the brush refused on the group, with the reason in the hint line.
//
//     starbench_app_tour --symbols <output directory>
//
// With --symbols the tour draws one sheet of every icon of the program (icons.h) at 16, 20 and
// 32 pixels, in the ink of a button, of a disabled one and of a checked one, on the colour of the
// panels and on that of the bars, and every icon at 16 pixels magnified eight times; then the
// same two sheets of the symbols of the processes and the commands on channels (process_symbols.h)
// with their names, and the process symbols at 16 pixels beside their names as the tool panel
// lists them, with the tools of the strip below them for comparison, and the Process menu of a
// main window at 1366 × 768 with one of three submenus open at a time (Channels, Noise and Detail,
// External Tools). Run it also with QT_SCALE_FACTOR=2 to see the icons at a device pixel
// ratio of 2; the file names of the sheets say the ratio.
//
//     starbench_app_tour --style <output directory>
//
// With --style the tour shows a gallery of the style instead of the program: every control at
// rest, under the pointer, with keyboard focus, pressed or on, and disabled; the primary and
// quiet buttons, a switch, sliders, scroll bars and progress bars; a tree with a selection and a
// row under the pointer, a list with a header; tabs and a group box; the menu bar, a tool bar
// with the active tool, the status line; an active and an inactive floating window; and a menu,
// a tool tip and the list of a combo box open. At 1366 x 768 and at 1920 x 1080.
//
//     starbench_app_tour --window <output directory> <RGB image>
//
// With --window the tour shows the image window's strip: the name tab and the buttons of the four
// view commands (also magnified), the View menu, each command run on the image in a window of
// another size, a short window whose tab has given way, the tab's menu, the tab while the image
// is renamed to a name that is taken, a copy made by dragging the tab onto the empty workspace,
// beside its source, with the layers panel, and the copy minimised with the picture of its image
// (also magnified), with the pointer on the button that switches the picture, and with the
// picture switched off by it, and the main tool bar with its labelled buttons switched on (the
// other pictures of the tour show the tool bars without them); at 1366 x 768 and at
// 1920 x 1080. It reports the time and the memory the copy takes, and the time until the
// minimised copy's picture is there.
//
//     starbench_app_tour --preprocessing <output directory>
//
// With --preprocessing the tour writes about 1400 small synthetic frames of two nights to the
// output directory, the lights with stars of one target, and shows File › Preprocessing with them:
// the frames, the masters, the calibration of the lights with the choice of a flat open, the
// targets and their reference, the stacks, the steps before and during a run, and the report; at
// 1366 x 768 and at 1920 x 1080, the second time with the arrangement the window kept. It reports
// how long reading the headers and the run take.
//
//     starbench_app_tour --channels <output directory> <RGB image>
//
// With --channels the tour shows File › Channels on a stretched copy of the image: the menu, the
// image split into three and its lightness extracted, the Combine Channels window filled by the
// red, green and blue preset with the lightness at half strength and its preview, with a source
// row added and its explanation, the combined image, and the window with the sources as the
// components of HSV and of CIE L*a*b*. It reports the times of the commands.
//
//     starbench_app_tour --browser <output directory> <folder> <file>
//
// With --browser the tour shows File › Browse Files... on a folder at 1920 x 1080, with the
// headers of its files read and the details and preview of the file given: over the main window
// and alone.
//
// The pictures show the accent scheme of the tour's settings: teal, the program's default, or
// violet with the environment variable STARBENCH_TOUR_ACCENT=violet, which the tour stores in its
// settings as the settings dialog would; and their theme: dark, the default, or light with
// STARBENCH_TOUR_THEME=light.

#include "channel_commands.h"
#include "channel_dialog.h"
#include "compute_devices.h"
#include "curve_editor.h"
#include "display_stretch.h"
#include "expression_editor.h"
#include "file_browser_preview.h"
#include "file_browser_window.h"
#include "file_browser_model.h"
#include "file_io.h"
#include "fine_adjustment.h"
#include "floating_process_window.h"
#include "gradient_tool.h"
#include "histogram_plot.h"
#include "history_panel.h"
#include "icons.h"
#include "image_session.h"
#include "image_thumbnail.h"
#include "image_view.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "magic_wand.h"
#include "main_tool_bar.h"
#include "main_window.h"
#include "mcp_protocol.h"
#include "mcp_server.h"
#include "minimised_windows.h"
#include "move_tool.h"
#include "paint_tools.h"
#include "parameter_form.h"
#include "pipeline_window.h"
#include "preprocessing_test_frames.h"
#include "process_catalogue.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_symbols.h"
#include "process_window.h"
#include "program_font.h"
#include "selection_menu.h"
#include "selection_overlay.h"
#include "selection_tools.h"
#include "settings.h"
#include "settings_dialog.h"
#include "small_widgets.h"
#include "status_line.h"
#include "stretch_editor.h"
#include "style.h"
#include "tool_panel.h"
#include "transform_preview.h"
#include "transform_window.h"

#include <starbench/display.h>
#include <starbench/external_tools.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/similarity.h>
#include <starbench/statistics.h>

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QEnterEvent>
#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHoverEvent>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QLocale>
#include <QMainWindow>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QStyleOption>
#include <QTabWidget>
#include <QTableView>
#include <QThreadPool>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeView>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainToolBar;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::Settings;
using starbench::app::SettingsDialog;
using starbench::app::StatusLine;

namespace {

using Clock = std::chrono::steady_clock;

/// The accent scheme of the tour: STARBENCH_TOUR_ACCENT ("teal" or "violet") if it is set, the
/// program's default otherwise.
starbench::app::AccentScheme tour_accent() {
    const QString key = qEnvironmentVariable("STARBENCH_TOUR_ACCENT");
    return key.isEmpty() ? starbench::app::default_accent_scheme
                         : starbench::app::accent_scheme_of_key(key);
}

/// The theme of the tour: STARBENCH_TOUR_THEME ("dark" or "light") if it is set, the program's
/// default otherwise.
starbench::app::Theme tour_theme() {
    const QString key = qEnvironmentVariable("STARBENCH_TOUR_THEME");
    return key.isEmpty() ? starbench::app::default_theme : starbench::app::theme_of_key(key);
}

/// The settings of a tour, holding the tour's accent scheme and theme, which they apply as the
/// program's settings apply the stored ones.
class TourSettings : public Settings {
  public:
    TourSettings(QSettings& store, const QString& history_folder)
        : Settings(store, history_folder) {
        set_theme(tour_theme());
        set_accent(tour_accent());
    }
};

double milliseconds_since(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void say(const QString& text) {
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

[[noreturn]] void fail(const QString& text) {
    say(QStringLiteral("tour failed: ") + text);
    std::exit(EXIT_FAILURE);
}

/// Processes events until condition() holds; fails the tour after two minutes.
void wait_for(const std::function<bool()>& condition, const QString& what) {
    const auto start = Clock::now();
    while (!condition()) {
        if (milliseconds_since(start) > 120000.0) {
            fail(QStringLiteral("timed out waiting for ") + what);
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
}

/// Lets all pending events and paints happen, and closed windows go, as the event loop of the
/// program does.
void settle() {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}

/// Resident memory of the process in MiB, or a negative number where it cannot be read.
double resident_mib() {
#if defined(__linux__)
    std::ifstream statm("/proc/self/statm");
    std::size_t total = 0;
    std::size_t resident = 0;
    if (statm >> total >> resident) {
        return static_cast<double>(resident) * 4096.0 / (1024.0 * 1024.0);
    }
#endif
    return -1.0;
}

double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values.empty() ? 0.0 : values[values.size() / 2];
}

QString describe(const std::vector<double>& values) {
    if (values.empty()) {
        return QStringLiteral("no values");
    }
    return QStringLiteral("median %1 ms, min %2 ms, max %3 ms (%4 runs)")
        .arg(median(values), 0, 'f', 1)
        .arg(*std::min_element(values.begin(), values.end()), 0, 'f', 1)
        .arg(*std::max_element(values.begin(), values.end()), 0, 'f', 1)
        .arg(values.size());
}

/// Counts the paint events of a widget.
class PaintCounter : public QObject {
  public:
    explicit PaintCounter(QWidget& widget) : QObject(&widget) { widget.installEventFilter(this); }
    int paints = 0;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Paint) {
            ++paints;
        }
        return QObject::eventFilter(watched, event);
    }
};

const starbench::Process& process(const char* identifier) {
    const starbench::Process* found = starbench::find_process(identifier);
    if (found == nullptr) {
        fail(QStringLiteral("no process ") + QString::fromUtf8(identifier));
    }
    return *found;
}

QMdiSubWindow* sub_window(QWidget* widget) {
    return qobject_cast<QMdiSubWindow*>(widget->parentWidget());
}

/// The window that holds a window's contents: its frame in the workspace, or the floating window
/// of a process window.
QWidget* frame_of(QWidget* widget) { return widget->parentWidget(); }

/// The main window as the screen shows it: with the windows that float above it (process
/// windows and other tool windows) drawn where the system shows them.
QPixmap grab_all(QWidget& window) {
    QPixmap shot = window.grab();
    {
        QPainter painter(&shot);
        for (auto* floating : window.findChildren<starbench::app::FloatingProcessWindow*>(
                 Qt::FindDirectChildrenOnly)) {
            if (floating->isVisible()) {
                painter.drawPixmap(window.mapFromGlobal(floating->pos()), floating->grab());
            }
        }
    }
    return shot;
}

void hover(QWidget* widget) {
    const QPointF point(2.0, 2.0);
    QEnterEvent enter(point, point, widget->mapToGlobal(point));
    QApplication::sendEvent(widget, &enter);
}

/// The pointer leaves the widget: what it explained leaves the status line.
void leave(QWidget* widget) {
    QEvent event(QEvent::Leave);
    QApplication::sendEvent(widget, &event);
}

/// The pointer moves to a point of the widget.
void move_pointer(QWidget* widget, QPoint at) {
    QMouseEvent move(QEvent::MouseMove, QPointF(at), widget->mapToGlobal(QPointF(at)), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &move);
}

class Tour {
  public:
    Tour(QString directory, QString rgb, QString mono, Settings& settings)
        : directory_(std::move(directory)), rgb_(std::move(rgb)), mono_(std::move(mono)),
          settings_(settings) {
        // The pictures show the tool bars without the labelled buttons, as they were taken
        // before the option; one picture shows them (run_window).
        MainToolBar::store_choice(settings_.store(), false);
    }

    void run(QSize size, bool measure);
    /// Only the tool panel and the process icons, on the RGB image.
    void run_icons(QSize size);
    /// A new main window that restores the icons kept by the last one.
    void restored_icons(QSize size);
    /// Only the editors of point lists and texts, on the RGB image.
    void run_editors(QSize size);

  private:
    void shoot(MainWindow& window, const QString& name) const;
    /// A screenshot as the window is now, without letting events happen first.
    void shoot_now(MainWindow& window, const QString& name) const;
    /// A screenshot with the menu open; the menu is a window of its own and is drawn in.
    void shoot_menu(MainWindow& window, QMenu& menu, const QString& name) const;
    /// A screenshot with the settings dialog open, drawn in as the menu.
    void shoot_settings(MainWindow& window, const QString& name) const;
    ImageWindow* open(MainWindow& window, const QString& file, bool measure);
    void measure_preview_latency(MainWindow& window, ImageWindow& image, ProcessWindow& process);
    void measure_panning(MainWindow& window, ImageWindow& image);
    void steps_and_undo(MainWindow& window, ImageWindow& image, bool measure);
    void crop(MainWindow& window, ImageWindow& image, bool measure);
    void history_tiers(MainWindow& window, ImageWindow& image);
    void history_panel(MainWindow& window, ImageWindow& image, bool measure);
    void stretch_preview(MainWindow& window, ImageWindow& image);
    void tools_and_icons(MainWindow& window, ImageWindow& image);
    void editors(MainWindow& window, ImageWindow& image);
    /// A screenshot with the widget, a window of its own such as a popup, drawn in at corner (in
    /// the main window's coordinates).
    void shoot_with(MainWindow& window, QWidget& popup, QPoint corner, const QString& name) const;
    /// Scenes 40 to 48: the selection; the image is brought back to where it was by undo.
    void selection(MainWindow& window, ImageWindow& image, bool measure);
    /// Scenes 49 to 53: the selection tools, driven with mouse and key events; undone after.
    void selection_tools(MainWindow& window, ImageWindow& image);
    /// A screenshot with the view's pointer drawn in at a point of the view.
    void shoot_pointer(MainWindow& window, ImageView& view, QPointF at, const QString& name) const;

  public:
    /// Only the selection, on the RGB image.
    void run_selection(QSize size);
    /// Only the previews with the fast GPU variants, on the RGB image.
    void run_previews(QSize size);
    /// Only the layers, on the RGB image.
    void run_layers(QSize size);
    /// Only the painting tools, on the RGB image.
    void run_painting(QSize size);
    /// Only the clone stamp, on the RGB image.
    void run_cloning(QSize size);
    /// Only the gradient tool, the magic wand and Fill, on the RGB image.
    void run_gradient(QSize size);
    /// Only the colour processes, on the RGB image.
    void run_colour(QSize size);
    /// Only the move tool and Layer › Transform, on the RGB image.
    void run_transform(QSize size);
    /// Only the layer groups, on the RGB image.
    void run_groups(QSize size);
    /// The image window's strip, its view commands, renaming and copies (--window).
    void run_window(QSize size);
    /// File › Channels: split, extract and combine (--channels).
    void run_channels(QSize size);

  private:
    void previews(MainWindow& window, ImageWindow& image);
    /// Scenes 70 to 78: the layers panel, the Layer menu, the context menu, adjustment layers in
    /// their process windows, an editing run in the history, and flattening.
    void layers(MainWindow& window, ImageWindow& image);
    /// Scenes 80 to 84: the brush and the eraser on pixels and on a mask.
    void painting(MainWindow& window, ImageWindow& image);
    /// Scenes 90 to 94: the clone stamp retouching a small star.
    void cloning(MainWindow& window, ImageWindow& image);
    /// Scenes 85 to 89, 95 and 96: the gradient tool, the magic wand and Fill.
    void gradient(MainWindow& window, ImageWindow& image);
    /// Scene 97: every tool of the strip chosen in turn on the image, at the size of the window
    /// and at 1920 x 1080: the options, and the hint in the status line.
    void strip(MainWindow& window, ImageWindow& image);
    /// Scenes 110 to 115: Saturation and Green Cast Removal previewed on the stretched image.
    void colour(MainWindow& window, ImageWindow& image);
    /// Scenes 100 to 108: the move tool, Layer › Transform and the Free Transform window.
    void transform(MainWindow& window, ImageWindow& image);
    /// Scenes 120 to 129: a group in the layers panel, folded, hidden, at half opacity and with a
    /// painted mask, a drag into it, its menus and the brush refused on it.
    void groups(MainWindow& window, ImageWindow& image);
    /// Scenes 130 to 141: the strip, the view commands, renaming and a copy.
    void window_scenes(MainWindow& window, ImageWindow& image);
    /// Scenes 150 to 156: File › Channels.
    void channels(MainWindow& window, ImageWindow& image);

  public:
  private:
    [[nodiscard]] QString icon_store() const {
        return QDir(directory_).filePath(QStringLiteral("tour-process-icons.sbicons"));
    }
    void save(const QImage& image, const QString& name) const;

    QString directory_;
    QString rgb_;
    QString mono_;
    Settings& settings_;
    QString prefix_;
    /// The history position the selection scenes undo back to.
    std::size_t session_start_ = 0;
};

void Tour::shoot(MainWindow& window, const QString& name) const {
    settle();
    shoot_now(window, name);
}

void Tour::shoot_now(MainWindow& window, const QString& name) const {
    const QString path = QDir(directory_).filePath(prefix_ + name + QStringLiteral(".png"));
    if (!grab_all(window).toImage().save(path)) {
        fail(QStringLiteral("cannot write ") + path);
    }
    say(QStringLiteral("screenshot ") + path);
}

void Tour::shoot_settings(MainWindow& window, const QString& name) const {
    SettingsDialog* dialog = window.open_settings();
    settle();
    QPixmap shot = grab_all(window);
    {
        QPainter painter(&shot);
        painter.drawPixmap(window.mapFromGlobal(dialog->frameGeometry().topLeft()), dialog->grab());
    }
    dialog->reject();
    settle();
    const QString path = QDir(directory_).filePath(prefix_ + name + QStringLiteral(".png"));
    if (!shot.toImage().save(path)) {
        fail(QStringLiteral("cannot write ") + path);
    }
    say(QStringLiteral("screenshot ") + path);
}

void Tour::shoot_menu(MainWindow& window, QMenu& menu, const QString& name) const {
    const QRect item = window.menuBar()->actionGeometry(menu.menuAction());
    menu.popup(window.menuBar()->mapToGlobal(item.bottomLeft()));
    settle();
    QPixmap shot = grab_all(window);
    {
        QPainter painter(&shot);
        painter.drawPixmap(window.mapFromGlobal(menu.pos()), menu.grab());
    }
    menu.hide();
    settle();
    const QString path = QDir(directory_).filePath(prefix_ + name + QStringLiteral(".png"));
    if (!shot.toImage().save(path)) {
        fail(QStringLiteral("cannot write ") + path);
    }
    say(QStringLiteral("screenshot ") + path);
}

void Tour::shoot_with(MainWindow& window, QWidget& popup, QPoint corner,
                      const QString& name) const {
    QPixmap shot = grab_all(window);
    {
        QPainter painter(&shot);
        painter.drawPixmap(corner, popup.grab());
    }
    save(shot.toImage(), name);
}

ImageWindow* Tour::open(MainWindow& window, const QString& file, bool measure) {
    const double before = resident_mib();
    const auto start = Clock::now();
    ImageWindow* opened = nullptr;
    const auto connection = QObject::connect(&window, &MainWindow::image_opened, &window,
                                             [&](ImageWindow* image) { opened = image; });
    window.open_files({file});
    wait_for([&] { return window.files_opening() == 0; }, QStringLiteral("opening ") + file);
    QObject::disconnect(connection);
    if (opened == nullptr) {
        fail(QStringLiteral("cannot open ") + file);
    }
    const double read = milliseconds_since(start);
    PaintCounter counter(opened->view());
    wait_for([&] { return counter.paints > 0; }, QStringLiteral("the first paint"));
    const double shown = milliseconds_since(start);
    if (measure) {
        const auto& image = *opened->session().image();
        say(QStringLiteral("open %1: read with statistics %2 ms, first shown after %3 ms "
                           "(conversion for the screen %4 ms); resident memory %5 -> %6 MiB, "
                           "image %7 MiB")
                .arg(opened->session().name())
                .arg(read, 0, 'f', 0)
                .arg(shown, 0, 'f', 0)
                .arg(opened->view().last_render_milliseconds(), 0, 'f', 1)
                .arg(before, 0, 'f', 0)
                .arg(resident_mib(), 0, 'f', 0)
                .arg(static_cast<double>(image.samples().size()) * 4.0 / (1024.0 * 1024.0), 0, 'f',
                     0));
    }
    return opened;
}

void Tour::measure_preview_latency(MainWindow& window, ImageWindow& image,
                                   ProcessWindow& process_window) {
    starbench::app::ImageSession& session = image.session();
    auto* slider = process_window.findChild<QSlider*>(QStringLiteral("midtone_slider"));
    if (slider == nullptr) {
        fail(QStringLiteral("no midtone slider"));
    }
    PaintCounter counter(image.view());
    const auto measure_once = [&](int position) {
        const auto old_image = session.shown().image;
        const auto start = Clock::now();
        slider->setValue(position);
        wait_for(
            [&] {
                const auto shown = session.shown();
                return shown.preview_result && shown.image != old_image && !session.preview_busy();
            },
            QStringLiteral("a preview result"));
        const int paints = counter.paints;
        wait_for([&] { return counter.paints > paints; }, QStringLiteral("the preview's paint"));
        return milliseconds_since(start);
    };

    // The parts of a preview computation on the CPU, one after the other on this thread, and
    // the whole computation as previews run it.
    {
        const starbench::Process& midtone = process_window.process();
        const starbench::ParameterSet parameters = process_window.form().parameters();
        std::vector<double> copies;
        std::vector<double> applies;
        std::vector<double> statistics;
        std::vector<double> wholes;
        for (int run = 0; run < 5; ++run) {
            auto start = Clock::now();
            starbench::Image copy(*session.image());
            copies.push_back(milliseconds_since(start));
            start = Clock::now();
            midtone.apply(copy, parameters, {});
            applies.push_back(milliseconds_since(start));
            start = Clock::now();
            (void)starbench::image_statistics(copy);
            statistics.push_back(milliseconds_since(start));
            start = Clock::now();
            // As a preview computes: on a copy of the document, which shares its images.
            starbench::Document document(session.document());
            (void)starbench::app::apply_to_document(document, midtone, parameters, std::nullopt,
                                                    *window.devices().pool(), nullptr, {});
            wholes.push_back(milliseconds_since(start));
        }
        say(QStringLiteral("preview parts on the CPU: copy with one thread %1; midtone_stretch "
                           "%2; statistics %3; the whole preview computation %4")
                .arg(describe(copies), describe(applies), describe(statistics), describe(wholes)));
    }

    std::vector<std::optional<std::size_t>> devices{std::nullopt};
    if (!window.devices().devices().devices.empty()) {
        devices.emplace_back(window.devices().devices().automatic_choice.value_or(0));
    }
    for (const auto& device : devices) {
        if (device.has_value()) {
            window.devices().choose(device);
        } else {
            window.devices().choose(std::nullopt);
        }
        // The device change computes the preview again; the first run on a GPU device also
        // opens it.
        wait_for([&] { return !session.preview_busy(); }, QStringLiteral("the device change"));
        measure_once(slider->minimum() + (slider->maximum() - slider->minimum()) / 3);
        std::vector<double> times;
        std::vector<double> renders;
        for (int run = 0; run < 12; ++run) {
            const int position =
                slider->minimum() + (slider->maximum() - slider->minimum()) * (2 + run % 5) / 10;
            times.push_back(measure_once(position));
            renders.push_back(image.view().last_render_milliseconds());
        }
        say(QStringLiteral("preview latency, slider to view, midtone_stretch on %1 on %2: %3; "
                           "of which conversion for the screen: %4")
                .arg(session.name(), window.devices().current().name, describe(times),
                     describe(renders)));
    }
    window.devices().choose(std::nullopt);
    wait_for([&] { return !session.preview_busy(); }, QStringLiteral("the device change"));
}

void Tour::measure_panning(MainWindow& window, ImageWindow& image) {
    QMdiSubWindow* sub = sub_window(&image);
    window.activate(&image);
    sub->showMaximized();
    settle();
    starbench::app::ImageView& view = image.view();
    say(QStringLiteral("view size %1 × %2 device pixels")
            .arg(view.width() * view.devicePixelRatioF())
            .arg(view.height() * view.devicePixelRatioF()));

    // At fit the whole image is visible; a repaint converts it again.
    view.zoom_to_fit();
    settle();
    std::vector<double> fit_times;
    std::vector<double> fit_renders;
    for (int run = 0; run < 15; ++run) {
        const auto start = Clock::now();
        view.zoom_to_fit();
        view.repaint();
        fit_times.push_back(milliseconds_since(start));
        fit_renders.push_back(view.last_render_milliseconds());
    }
    say(QStringLiteral("repaint at fit (scale %1): %2; of which conversion: %3")
            .arg(view.scale(), 0, 'f', 3)
            .arg(describe(fit_times), describe(fit_renders)));

    // At 1:1 dragging moves the image; each move converts the visible part again.
    view.zoom_actual_pixels();
    settle();
    std::vector<double> pan_times;
    std::vector<double> pan_renders;
    const QPointF from(view.width() / 2.0, view.height() / 2.0);
    QMouseEvent press(QEvent::MouseButtonPress, from, view.mapToGlobal(from), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &press);
    QPointF at = from;
    for (int run = 0; run < 30; ++run) {
        at += QPointF(run % 2 == 0 ? 7.0 : -3.0, 4.0);
        const auto start = Clock::now();
        QMouseEvent move(QEvent::MouseMove, at, view.mapToGlobal(at), Qt::NoButton, Qt::LeftButton,
                         Qt::NoModifier);
        QApplication::sendEvent(&view, &move);
        view.repaint();
        pan_times.push_back(milliseconds_since(start));
        pan_renders.push_back(view.last_render_milliseconds());
    }
    QMouseEvent release(QEvent::MouseButtonRelease, at, view.mapToGlobal(at), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &release);
    say(QStringLiteral("repaint while panning at 1:1: %1; of which conversion: %2")
            .arg(describe(pan_times), describe(pan_renders)));
    sub->showNormal();
    settle();
}

void Tour::steps_and_undo(MainWindow& window, ImageWindow& image, bool measure) {
    starbench::app::ImageSession& session = image.session();
    QMdiSubWindow* sub = sub_window(&image);
    const QSize area = window.workspace().viewport()->size();
    sub->setGeometry(8, 8, area.width() * 2 / 3, area.height() - 16);
    window.activate(&image);
    image.view().zoom_to_fit();
    settle();
    const double opened = resident_mib();

    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    stretch->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.3);
    PaintCounter counter(image.view());
    // Each step ends when its result is drawn.
    const auto until_drawn = [&](const std::function<void()>& start_step, const QString& what) {
        const int paints = counter.paints;
        const auto start = Clock::now();
        start_step();
        wait_for([&] { return !session.busy(); }, what);
        wait_for([&] { return counter.paints > paints; }, what + QStringLiteral(" drawn"));
        return milliseconds_since(start);
    };

    const int steps = measure ? 8 : 2;
    std::vector<double> applies;
    std::vector<double> memory;
    for (int step = 0; step < steps; ++step) {
        applies.push_back(
            until_drawn([&] { stretch->apply_button()->click(); }, QStringLiteral("a step")));
        memory.push_back(resident_mib());
    }
    std::vector<double> undos;
    std::vector<double> redos;
    for (int run = 0; run < (measure ? 6 : 1); ++run) {
        undos.push_back(
            until_drawn([&] { window.undo_action()->trigger(); }, QStringLiteral("an undo")));
        if (run + 1 < (measure ? 6 : 1)) {
            redos.push_back(
                until_drawn([&] { window.redo_action()->trigger(); }, QStringLiteral("a redo")));
        }
    }
    if (measure) {
        // How far undo reaches, counted on a copy; within the memory budget, undo neither copies
        // nor allocates images.
        starbench::Document copy(session.document());
        int reach = 0;
        while (copy.can_undo()) {
            copy.undo();
            ++reach;
        }
        const auto mib = [](std::size_t bytes) {
            return static_cast<double>(bytes) / (1024.0 * 1024.0);
        };
        say(QStringLiteral("steps on %1 on the CPU: apply midtone_stretch, click to drawn: %2; "
                           "undo, menu to drawn: %3; redo: %4")
                .arg(session.name(), describe(applies), describe(undos), describe(redos)));
        say(QStringLiteral("resident memory: %1 MiB with the image open, %2 MiB after 1 step, "
                           "%3 MiB after 5 steps, %4 MiB after %5 steps; the history holds %6 MiB "
                           "(budget %7 MiB); after %5 steps and one undo, undo reaches back %8 "
                           "more steps")
                .arg(opened, 0, 'f', 0)
                .arg(memory[0], 0, 'f', 0)
                .arg(memory[4], 0, 'f', 0)
                .arg(memory.back(), 0, 'f', 0)
                .arg(steps)
                .arg(mib(session.document().history_memory()), 0, 'f', 0)
                .arg(mib(settings_.storage().settings().memory_budget), 0, 'f', 0)
                .arg(reach));
    }
    // One step is undone: both entries of the Edit menu name a step.
    shoot_menu(window, *window.edit_menu(), QStringLiteral("8-edit-menu"));
    shoot(window, QStringLiteral("9-after-undo"));
    frame_of(stretch)->close();
    settle();
}

void Tour::crop(MainWindow& window, ImageWindow& image, bool measure) {
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    window.activate(&image);
    // The view as scene 7 left it: 1:1 on stars, fit off.
    const double scale = view.scale();
    const QPointF origin = view.origin();
    const auto& opened = *session.image();
    const auto width = static_cast<int>(opened.width());
    const auto height = static_cast<int>(opened.height());
    // A rectangle without the outer sixth of each side.
    const int left = width / 6;
    const int top = height / 6;
    const int kept_width = width - 2 * left;
    const int kept_height = height - 2 * top;
    ProcessWindow* crop = window.open_process_window(process("crop"));
    const auto set = [&](const char* identifier, int value) {
        auto* spin = crop->findChild<QSpinBox*>(QString::fromLatin1(identifier));
        if (spin == nullptr) {
            fail(QStringLiteral("no control ") + QString::fromLatin1(identifier));
        }
        spin->setValue(value);
    };
    set("left", left);
    set("top", top);
    set("width", kept_width);
    set("height", kept_height);
    settle();

    // 18. The preview while its first result is computed, then shown: the view fits the
    // preview's size, the status line says it is the preview's.
    crop->set_preview(true);
    shoot_now(window, QStringLiteral("18-crop-preview-computing"));
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the crop preview"));
    shoot(window, QStringLiteral("18-crop-preview"));
    // New parameters of the same size: the last result stays, marked as updating.
    set("left", left + 8);
    shoot_now(window, QStringLiteral("18-crop-preview-updating"));
    wait_for([&] { return !session.preview_busy(); }, QStringLiteral("the crop preview"));
    set("left", left);
    wait_for([&] { return !session.preview_busy(); }, QStringLiteral("the crop preview"));

    // 19. Applied: the message gives the new size; the same rectangle does not fit the cropped
    // image, so Apply is disabled and says why.
    PaintCounter counter(view);
    const auto until_drawn = [&](const std::function<void()>& start_step, const QString& what) {
        const int paints = counter.paints;
        const auto start = Clock::now();
        start_step();
        wait_for([&] { return !session.busy(); }, what);
        wait_for([&] { return counter.paints > paints; }, what + QStringLiteral(" drawn"));
        return milliseconds_since(start);
    };
    const double applied =
        until_drawn([&] { crop->apply_button()->click(); }, QStringLiteral("the crop"));
    shoot(window, QStringLiteral("19-crop-applied"));
    if (session.document().width() != static_cast<std::size_t>(kept_width)) {
        fail(QStringLiteral("the crop did not crop"));
    }
    if (crop->apply_button()->isEnabled()) {
        fail(QStringLiteral("Apply would crop the cropped image again"));
    }

    // 20. The preview of a rectangle that does not fit: the view says that there is no
    // preview, and why.
    crop->set_preview(true);
    settle();
    if (!session.shown().preview_failed) {
        fail(QStringLiteral("the preview of a rectangle that does not fit did not say so"));
    }
    shoot(window, QStringLiteral("20-crop-does-not-fit"));
    crop->set_preview(false);
    frame_of(crop)->close();
    settle();

    // 21. A preview that fails while it runs: a stretch on a GPU device that does not exist.
    const auto device = window.devices().current().gpu_index;
    window.devices().choose(std::optional<std::size_t>(99));
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    stretch->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.1);
    stretch->set_preview(true);
    wait_for([&] { return session.shown().preview_failed; }, QStringLiteral("the failure"));
    shoot(window, QStringLiteral("21-preview-failed"));
    stretch->set_preview(false);
    frame_of(stretch)->close();
    window.devices().choose(device);
    settle();

    // 22. Undone: the full image as scene 7 showed it.
    const double undone =
        until_drawn([&] { window.undo_action()->trigger(); }, QStringLiteral("the undo"));
    shoot(window, QStringLiteral("22-crop-undone"));
    if (view.scale() != scale || view.origin() != origin) {
        fail(QStringLiteral("the view of the full image did not come back after the undo"));
    }
    if (measure) {
        say(QStringLiteral("crop of %1 to %2 x %3 pixels: apply, click to drawn %4 ms; undo, "
                           "menu to drawn %5 ms")
                .arg(session.name())
                .arg(kept_width)
                .arg(kept_height)
                .arg(applied, 0, 'f', 0)
                .arg(undone, 0, 'f', 0));
    }
}

QString location_name(starbench::StateLocation location) {
    switch (location) {
    case starbench::StateLocation::memory:
        return QStringLiteral("memory");
    case starbench::StateLocation::disk:
        return QStringLiteral("disk");
    case starbench::StateLocation::recomputed:
        return QStringLiteral("recomputed");
    case starbench::StateLocation::unavailable:
        break;
    }
    return QStringLiteral("unavailable");
}

void Tour::history_tiers(MainWindow& window, ImageWindow& image) {
    starbench::app::ImageSession& session = image.session();
    starbench::HistoryStorage storage = settings_.storage();
    const std::size_t image_bytes = session.image()->samples().size() * sizeof(float);
    const auto mib = [](std::size_t bytes) {
        return static_cast<double>(bytes) / (1024.0 * 1024.0);
    };
    // Room in memory for three images that only the history holds; at most 2.8 GiB of files.
    starbench::app::HistoryChoice choice = settings_.history();
    choice.use_folder = true;
    choice.memory_budget = 3 * image_bytes;
    choice.disk_budget = std::size_t{2800} << 20U;
    settings_.set_history(choice);
    storage.wait_until_idle();
    say(QStringLiteral("history: memory budget %1 MiB (3 images of %2 MiB), disk budget %3 MiB "
                       "in %4, recompute limit %5 s")
            .arg(mib(choice.memory_budget), 0, 'f', 0)
            .arg(mib(image_bytes), 0, 'f', 0)
            .arg(mib(choice.disk_budget), 0, 'f', 0)
            .arg(QDir::toNativeSeparators(choice.folder))
            .arg(storage.settings().recompute_limit, 0, 'f', 2));

    QMdiSubWindow* sub = sub_window(&image);
    const QSize area = window.workspace().viewport()->size();
    sub->setGeometry(8, 8, area.width() * 2 / 3, area.height() - 16);
    window.activate(&image);
    image.view().zoom_to_fit();
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    auto* midtone = stretch->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"));
    PaintCounter counter(image.view());
    const auto until_drawn = [&](const std::function<void()>& start_step, const QString& what) {
        const int paints = counter.paints;
        const auto start = Clock::now();
        start_step();
        wait_for([&] { return !session.busy(); }, what);
        wait_for([&] { return counter.paints > paints; }, what + QStringLiteral(" drawn"));
        return milliseconds_since(start);
    };
    const auto memory_line = [&](const QString& when) {
        const starbench::HistoryUsage usage = storage.usage();
        say(QStringLiteral("  %1: resident %2 MiB; history %3 MiB in memory, %4 MiB on disk")
                .arg(when)
                .arg(resident_mib(), 0, 'f', 0)
                .arg(mib(usage.memory), 0, 'f', 0)
                .arg(mib(usage.disk), 0, 'f', 0));
    };

    // 40 midtone stretches.
    constexpr int steps = 40;
    const std::size_t first = session.document().history_position();
    std::vector<double> applies;
    memory_line(QStringLiteral("before the 40 steps"));
    for (int step = 0; step < steps; ++step) {
        midtone->setValue(step % 2 == 0 ? 0.48 : 0.52);
        applies.push_back(
            until_drawn([&] { stretch->apply_button()->click(); }, QStringLiteral("a step")));
        if (step % 10 == 9) {
            memory_line(QStringLiteral("after %1 steps").arg(step + 1));
        }
    }
    storage.wait_until_idle();
    window.log_history_events();
    memory_line(QStringLiteral("after 40 steps, the history idle"));
    QStringList locations;
    for (std::size_t position = first; position < first + steps; ++position) {
        locations << location_name(session.document().state_info(position).location);
    }
    say(QStringLiteral("  the states before each of the 40 steps: ") +
        locations.join(QStringLiteral(" ")));
    say(QStringLiteral("  apply, click to drawn: %1").arg(describe(applies)));

    // Undo all 40 and redo them, timing each by where its state was.
    std::map<QString, std::vector<double>> undo_times;
    std::map<QString, std::vector<double>> redo_times;
    bool status_shot = false;
    const auto connection =
        QObject::connect(&session, &starbench::app::ImageSession::step_text_changed, &window, [&] {
            if (!status_shot) {
                status_shot = true;
                shoot_now(window, QStringLiteral("11-undo-status"));
            }
        });
    // The text of the first undo that restores is shown at once, for the screenshot.
    session.set_status_delay(std::chrono::milliseconds(0));
    // As far back as the history reaches: with the disk budget full, the oldest states are gone.
    int undone = 0;
    for (; undone < steps && session.document().can_undo(); ++undone) {
        const int step = undone;
        const std::size_t position = session.document().history_position();
        const QString kind = location_name(session.document().state_info(position - 1).location);
        undo_times[kind].push_back(
            until_drawn([&] { window.undo_action()->trigger(); }, QStringLiteral("an undo")));
        if (status_shot) {
            session.set_status_delay(std::chrono::milliseconds(500));
        }
        if (step % 10 == 9) {
            memory_line(QStringLiteral("after %1 undos").arg(step + 1));
        }
    }
    QObject::disconnect(connection);
    say(QStringLiteral("  undo reached back %1 of the 40 steps").arg(undone));
    for (int step = 0; step < undone; ++step) {
        const std::size_t position = session.document().history_position();
        const QString kind = location_name(session.document().state_info(position + 1).location);
        if (!session.document().can_redo()) {
            fail(QStringLiteral("redo cannot reach the state after step %1 of %2")
                     .arg(step + 1)
                     .arg(undone));
        }
        redo_times[kind].push_back(
            until_drawn([&] { window.redo_action()->trigger(); }, QStringLiteral("a redo")));
        if (step % 10 == 9) {
            memory_line(QStringLiteral("after %1 redos").arg(step + 1));
        }
    }
    for (const auto& [kind, times] : undo_times) {
        say(QStringLiteral("  undo, state in %1, menu to drawn: %2").arg(kind, describe(times)));
    }
    for (const auto& [kind, times] : redo_times) {
        say(QStringLiteral("  redo, state in %1, menu to drawn: %2").arg(kind, describe(times)));
    }

    // Apply while the state before is written to disk, and without any writing.
    const auto five_applies = [&] {
        std::vector<double> times;
        for (int step = 0; step < 5; ++step) {
            midtone->setValue(step % 2 == 0 ? 0.48 : 0.52);
            times.push_back(
                until_drawn([&] { stretch->apply_button()->click(); }, QStringLiteral("a step")));
        }
        return times;
    };
    starbench::app::HistoryChoice roomy = choice;
    roomy.use_folder = false;
    roomy.memory_budget = 6 * image_bytes;
    settings_.set_history(roomy);
    storage.wait_until_idle();
    const std::vector<double> without_writing = five_applies();
    storage.wait_until_idle();
    // The states held in memory now go to disk at once, on the background thread: the time per
    // state is the cost of writing one with its hash, apart from any step.
    starbench::app::HistoryChoice writing = choice;
    writing.memory_budget = 1;
    // Every state is written: none counts as cheap to recompute. The choice keeps that limit.
    starbench::HistorySettings always_disk = storage.settings();
    always_disk.recompute_limit = 0.0;
    storage.set_settings(always_disk);
    storage.wait_until_idle();
    const auto locations_now = [&] {
        std::vector<starbench::StateLocation> all;
        for (std::size_t position = 0; position < session.document().history_position();
             ++position) {
            all.push_back(session.document().state_info(position).location);
        }
        return all;
    };
    const std::vector<starbench::StateLocation> before_bulk = locations_now();
    const auto bulk_start = Clock::now();
    settings_.set_history(writing);
    storage.wait_until_idle();
    const double bulk_write = milliseconds_since(bulk_start);
    const std::vector<starbench::StateLocation> after_bulk = locations_now();
    int states_written = 0;
    for (std::size_t position = 0; position < before_bulk.size(); ++position) {
        states_written += before_bulk[position] == starbench::StateLocation::memory &&
                                  after_bulk[position] == starbench::StateLocation::disk
                              ? 1
                              : 0;
    }
    const std::vector<double> with_writing = five_applies();
    const auto idle_start = Clock::now();
    storage.wait_until_idle();
    const double writing_left = milliseconds_since(idle_start);
    say(QStringLiteral("  apply without any state being written (memory budget 6 images, no "
                       "folder): %1")
            .arg(describe(without_writing)));
    say(QStringLiteral("  writing the states held in memory to disk on the background thread: "
                       "%1 states in %2 ms, %3 ms per state of %4 MiB with its hash (and the "
                       "deletion of the oldest files beyond the disk budget)")
            .arg(states_written)
            .arg(bulk_write, 0, 'f', 0)
            .arg(states_written > 0 ? bulk_write / states_written : 0.0, 0, 'f', 0)
            .arg(mib(image_bytes), 0, 'f', 0));
    say(QStringLiteral("  apply while the state before it is written in the background (every "
                       "state written): %1; the writing still had %2 ms to go after the fifth "
                       "step")
            .arg(describe(with_writing))
            .arg(writing_left, 0, 'f', 0));
    memory_line(QStringLiteral("at the end"));

    always_disk.recompute_limit = starbench::default_recompute_limit;
    storage.set_settings(always_disk);
    settings_.set_history(choice);
    window.log_history_events();
    frame_of(stretch)->close();
    settle();
}

void Tour::save(const QImage& image, const QString& name) const {
    const QString path = QDir(directory_).filePath(prefix_ + name + QStringLiteral(".png"));
    if (!image.save(path)) {
        fail(QStringLiteral("cannot write ") + path);
    }
    say(QStringLiteral("screenshot ") + path);
}

/// Clicks a row of the history panel as the mouse does.
void click_row(starbench::app::HistoryPanel& panel, int row) {
    QWidget* viewport = panel.list()->viewport();
    const QPointF point = panel.list()->visualRect(panel.model().index(row)).center();
    const QPointF global = viewport->mapToGlobal(point);
    QMouseEvent press(QEvent::MouseButtonPress, point, global, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(viewport, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, point, global, Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(viewport, &release);
}

void Tour::history_panel(MainWindow& window, ImageWindow& image, bool measure) {
    starbench::app::ImageSession& session = image.session();
    starbench::app::HistoryPanel& panel = window.history_panel();
    starbench::HistoryStorage storage = settings_.storage();
    const std::size_t image_bytes = session.image()->samples().size() * sizeof(float);
    // Room in memory for three images that only the history holds, and a folder: the state the
    // image was opened in goes to disk, the states after cheap steps are recomputed.
    const starbench::app::HistoryChoice original = settings_.history();
    starbench::app::HistoryChoice choice = original;
    choice.use_folder = true;
    choice.memory_budget = 3 * image_bytes;
    choice.disk_budget = std::size_t{2800} << 20U;
    settings_.set_history(choice);
    storage.wait_until_idle();

    QMdiSubWindow* sub = sub_window(&image);
    const QSize area = window.workspace().viewport()->size();
    sub->setGeometry(8, 8, area.width() * 2 / 3, area.height() - 16);
    window.activate(&image);
    image.view().zoom_to_fit();
    PaintCounter counter(image.view());
    const auto until_drawn = [&](const std::function<void()>& start_step, const QString& what) {
        const int paints = counter.paints;
        const auto start = Clock::now();
        start_step();
        wait_for([&] { return !session.busy(); }, what);
        wait_for([&] { return counter.paints > paints; }, what + QStringLiteral(" drawn"));
        return milliseconds_since(start);
    };

    // An arcsinh stretch and nine midtone stretches, then one undo.
    ProcessWindow* arcsinh = window.open_process_window(process("arcsinh_stretch"));
    arcsinh->findChild<QDoubleSpinBox*>(QStringLiteral("strength"))->setValue(12.0);
    (void)until_drawn([&] { arcsinh->apply_button()->click(); }, QStringLiteral("a step"));
    const auto arcsinh_row = static_cast<int>(session.document().history_position());
    frame_of(arcsinh)->close();
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    auto* midtone = stretch->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"));
    for (int step = 0; step < 9; ++step) {
        midtone->setValue(step % 2 == 0 ? 0.48 : 0.52);
        (void)until_drawn([&] { stretch->apply_button()->click(); }, QStringLiteral("a step"));
    }
    frame_of(stretch)->close();
    (void)until_drawn([&] { window.undo_action()->trigger(); }, QStringLiteral("an undo"));
    storage.wait_until_idle();
    panel.model().refresh_locations();
    // The status line tells about the state the image was opened in, under the pointer.
    hover(&panel);
    move_pointer(panel.list()->viewport(),
                 panel.list()->visualRect(panel.model().index(0)).center());
    shoot(window, QStringLiteral("12-history-panel"));
    say(QStringLiteral("status line over the first state: ") + window.status_line().line()->text());
    leave(&panel);
    QStringList locations;
    for (int row = 0; row < panel.model().rowCount(); ++row) {
        locations << location_name(static_cast<starbench::StateLocation>(
            panel.model().index(row).data(starbench::app::HistoryModel::location_role).toInt()));
    }
    say(QStringLiteral("history panel: %1 rows, current row %2; where the states are: %3")
            .arg(panel.model().rowCount())
            .arg(panel.model().current_row())
            .arg(locations.join(QStringLiteral(" "))));

    // The arcsinh stretch opened again with its settings.
    panel.open_step(arcsinh_row);
    settle();
    shoot(window, QStringLiteral("13-reopened-step"));
    for (ProcessWindow* opened : window.findChildren<ProcessWindow*>()) {
        frame_of(opened)->close();
    }
    settle();

    // A click on the first row goes back to the state the image was opened in; the panel shows
    // the move while it runs.
    const int last = panel.model().current_row();
    session.set_status_delay(std::chrono::milliseconds(0));
    click_row(panel, 0);
    wait_for([&] { return panel.progress_bar()->isVisible() || !session.busy(); },
             QStringLiteral("the move"));
    if (session.busy()) {
        shoot_now(window, QStringLiteral("14-jump-running"));
    }
    wait_for([&] { return !session.busy(); }, QStringLiteral("the move"));
    session.set_status_delay(std::chrono::milliseconds(500));
    shoot(window, QStringLiteral("14-jump-done"));
    if (session.document().history_position() != 0) {
        fail(QStringLiteral("the click did not go back to the opened state"));
    }
    // Timed: forward to the last state and back again, click to drawn.
    if (measure) {
        storage.wait_until_idle();
        const double forward =
            until_drawn([&] { click_row(panel, last); }, QStringLiteral("a move forward"));
        storage.wait_until_idle();
        panel.model().refresh_locations();
        QStringList back_locations;
        for (int row = 0; row < last; ++row) {
            back_locations << location_name(
                session.document().state_info(static_cast<std::size_t>(row)).location);
        }
        const double back =
            until_drawn([&] { click_row(panel, 0); }, QStringLiteral("a move back"));
        say(QStringLiteral("history panel on %1 (memory budget 3 images): a click forward %2 "
                           "steps, click to drawn %3 ms; back %2 steps through states in %4, "
                           "click to drawn %5 ms")
                .arg(session.name())
                .arg(last)
                .arg(forward, 0, 'f', 0)
                .arg(back_locations.join(QStringLiteral(" ")))
                .arg(back, 0, 'f', 0));
        // A jump costs what restoring its target costs: one to each kind of state.
        storage.wait_until_idle();
        for (const starbench::StateLocation kind :
             {starbench::StateLocation::recomputed, starbench::StateLocation::disk}) {
            int row = last;
            while (row > 0 &&
                   session.document().state_info(static_cast<std::size_t>(row)).location != kind) {
                --row;
            }
            if (row == 0) {
                continue;
            }
            const double there =
                until_drawn([&] { click_row(panel, row); }, QStringLiteral("a jump"));
            say(QStringLiteral("history panel: a click from row 0 to row %1, a state in %2, "
                               "click to drawn %3 ms")
                    .arg(row)
                    .arg(location_name(kind))
                    .arg(there, 0, 'f', 0));
            (void)until_drawn([&] { click_row(panel, 0); }, QStringLiteral("a jump back"));
            storage.wait_until_idle();
        }
    }
    settings_.set_history(original);
    storage.wait_until_idle();
}

/// The image at a width of the given number of pixels, converted with the transfers.
QImage render_fit(const starbench::Image& image, std::span<const starbench::DisplayTransfer> t,
                  int width) {
    const double scale = static_cast<double>(width) / static_cast<double>(image.width());
    const auto height = static_cast<int>(std::lround(static_cast<double>(image.height()) * scale));
    QImage result(width, height, QImage::Format_RGB32);
    auto* bits = reinterpret_cast<std::uint32_t*>(result.bits());
    const auto stride = static_cast<std::size_t>(result.bytesPerLine()) / sizeof(std::uint32_t);
    starbench::render_display(
        image, starbench::DisplayView{.left = 0.0, .top = 0.0, .scale = scale}, t,
        starbench::DisplayBuffer{.pixels =
                                     std::span(bits, stride * static_cast<std::size_t>(height)),
                                 .width = static_cast<std::size_t>(width),
                                 .height = static_cast<std::size_t>(height),
                                 .stride = stride});
    return result;
}

void Tour::stretch_preview(MainWindow& window, ImageWindow& image) {
    starbench::app::ImageSession& session = image.session();
    if (session.document().history_position() != 0) {
        fail(QStringLiteral("the stretch preview needs the image as it was opened"));
    }
    window.activate(&image);
    image.view().zoom_to_fit();
    // A milder stretch than the display stretch: its black point, and five times the midtone it
    // suggests for the first channel.
    const starbench::app::ImageSession::Shown opened = session.shown();
    const starbench::DisplayTransfer suggested =
        starbench::suggest_display_transfers(
            opened.statistics ? *opened.statistics : starbench::image_statistics(*opened.image))
            .front();
    const double midtone = std::clamp(5.0 * suggested.midtone, 0.0001, 0.5);
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    stretch->findChild<QDoubleSpinBox*>(QStringLiteral("black_point"))->setValue(suggested.black);
    stretch->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(midtone);
    stretch->set_preview(true);
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the preview"));
    shoot(window, QStringLiteral("15-stretch-preview"));

    // The preview and the image after Apply as pictures with the transfers the view applies
    // and without any. The view applies none to the preview of a stretch and switches the
    // display stretch off at Apply, so the pictures of a row are alike.
    const starbench::app::ImageSession::Shown preview = session.shown();
    const std::vector<starbench::DisplayTransfer> before =
        starbench::app::choose_display_stretch(
            true,
            opened.statistics ? *opened.statistics : starbench::image_statistics(*opened.image),
            starbench::display_channel_count(*opened.image))
            .transfers;
    const std::vector<starbench::DisplayTransfer> preview_transfers =
        image.view().shown_display_stretch().transfers;
    constexpr int width = 600;
    const QImage preview_on = render_fit(*preview.image, preview_transfers, width);
    const QImage preview_off = render_fit(*preview.image, {}, width);
    PaintCounter counter(image.view());
    const int paints = counter.paints;
    stretch->apply_button()->click();
    wait_for([&] { return !session.busy() && counter.paints > paints; }, QStringLiteral("Apply"));
    const starbench::app::ImageSession::Shown applied = session.shown();
    const QImage applied_on =
        render_fit(*applied.image, image.view().shown_display_stretch().transfers, width);
    const QImage applied_off = render_fit(*applied.image, {}, width);
    shoot(window, QStringLiteral("16-stretch-applied"));
    const auto yes = [](bool value) {
        return value ? QStringLiteral("yes") : QStringLiteral("no");
    };
    say(QStringLiteral("stretch preview, black point %1 and midtone %2 (5 times the suggested "
                       "%3) on the linear image with the display stretch on, which has "
                       "transfers for the image before it: %4; the preview is shown as the "
                       "stretch leaves the image, without transfers: %5; the switch is off after "
                       "Apply: %6; the picture after Apply is the preview's: %7")
            .arg(suggested.black, 0, 'g', 4)
            .arg(midtone, 0, 'g', 4)
            .arg(suggested.midtone, 0, 'g', 4)
            .arg(yes(!before.empty()))
            .arg(yes(preview_transfers.empty()))
            .arg(yes(!image.view().display_stretch()))
            .arg(yes(applied_on == preview_on)));

    // As the view shows it at the left, without any transfer at the right; the preview above,
    // after Apply below.
    const int caption = 28;
    const int gap = 12;
    QImage grid(2 * width + gap, 2 * (preview_on.height() + caption), QImage::Format_RGB32);
    grid.fill(window.palette().color(QPalette::Window));
    {
        QPainter painter(&grid);
        painter.setPen(window.palette().color(QPalette::WindowText));
        const QStringList captions{QStringLiteral("Preview, as the view shows it"),
                                   QStringLiteral("Preview, without transfers"),
                                   QStringLiteral("After Apply, as the view shows it"),
                                   QStringLiteral("After Apply, without transfers")};
        const std::vector<const QImage*> parts{&preview_on, &preview_off, &applied_on,
                                               &applied_off};
        for (int part = 0; part < 4; ++part) {
            const int x = (part % 2) * (width + gap);
            const int y = (part / 2) * (preview_on.height() + caption);
            painter.drawText(QRect(x, y, width, caption), Qt::AlignCenter, captions[part]);
            painter.drawImage(x, y + caption, *parts[static_cast<std::size_t>(part)]);
        }
    }
    save(grid, QStringLiteral("15-stretch-rules"));
    // After an undo the image is linear again, and the display stretch is on again.
    stretch->set_preview(false);
    window.undo_action()->trigger();
    wait_for([&] { return !session.busy(); }, QStringLiteral("an undo"));
    shoot(window, QStringLiteral("17-after-undo"));
    frame_of(stretch)->close();
    settle();
}

void Tour::run(QSize size, bool measure) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    const double baseline = resident_mib();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    if (window.size() != size) {
        fail(QStringLiteral("the window has the wrong size"));
    }
    QFile::remove(icon_store());
    window.process_icons().use_store_file(icon_store());
    say(QStringLiteral("workspace at %1 × %2 with the tool panel and the history panel unfolded: "
                       "%3 × %4 pixels")
            .arg(size.width())
            .arg(size.height())
            .arg(window.workspace().width())
            .arg(window.workspace().height()));

    // 1. The empty workspace.
    shoot(window, QStringLiteral("1-empty"));

    // 2. The RGB image at fit, with the display stretch.
    ImageWindow* rgb = open(window, rgb_, measure);
    rgb->view().set_display_stretch(true);
    shoot(window, QStringLiteral("2-image-fit"));
    const double with_image = resident_mib();

    // 3. A midtone stretch with an active preview.
    ProcessWindow* midtone = window.open_process_window(process("midtone_stretch"));
    midtone->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.02);
    midtone->set_preview(true);
    wait_for([&] { return rgb->session().shown().preview_result; }, QStringLiteral("the preview"));
    shoot(window, QStringLiteral("3-preview"));
    if (measure) {
        const double with_preview = resident_mib();
        const double image_mib =
            static_cast<double>(rgb->session().image()->samples().size()) * 4.0 / (1024.0 * 1024.0);
        say(QStringLiteral("resident memory: %1 MiB with the empty window, %2 MiB with %3 open "
                           "(image %4 MiB), %5 MiB with its preview")
                .arg(baseline, 0, 'f', 0)
                .arg(with_image, 0, 'f', 0)
                .arg(rgb->session().name())
                .arg(image_mib, 0, 'f', 0)
                .arg(with_preview, 0, 'f', 0));
        measure_preview_latency(window, *rgb, *midtone);
    }
    frame_of(midtone)->close();
    settle();

    // 4. The auto stretch with Fine tuning unfolded and the help of a parameter.
    ProcessWindow* automatic = window.open_process_window(process("auto_stretch"));
    automatic->form().fold_all_sections(false);
    settle();
    hover(automatic->findChild<QWidget*>(QStringLiteral("shadow_clipping")));
    shoot(window, QStringLiteral("4-fine-tuning"));

    // 5. Two images, the process window pinned to the first.
    window.activate(rgb);
    automatic->set_pinned(true);
    ImageWindow* mono = open(window, mono_, measure);
    QMdiSubWindow* rgb_sub = sub_window(rgb);
    QMdiSubWindow* mono_sub = sub_window(mono);
    const QSize area = window.workspace().viewport()->size();
    const int half = (area.width() - automatic->parentWidget()->width() - 24) / 2;
    rgb_sub->setGeometry(8, 8, half, area.height() - 16);
    mono_sub->setGeometry(16 + half, 8, half, area.height() - 16);
    rgb->view().zoom_to_fit();
    mono->view().zoom_to_fit();
    window.activate(mono);
    shoot(window, QStringLiteral("5-pinned"));
    frame_of(automatic)->close();
    settle();

    // 6. A problem with the parameters, shown in the process window.
    ProcessWindow* problem = window.open_process_window(process("midtone_stretch"));
    problem->form().fold_all_sections(false);
    problem->findChild<QDoubleSpinBox*>(QStringLiteral("black_point"))->setValue(0.5);
    problem->findChild<QDoubleSpinBox*>(QStringLiteral("white_point"))->setValue(0.4);
    shoot(window, QStringLiteral("6-problem"));
    frame_of(problem)->close();
    settle();

    // 7. 1:1 on stars.
    window.close_image_window(mono);
    wait_for([&] { return window.image_windows().size() == 1; }, QStringLiteral("closing"));
    rgb_sub->setGeometry(8, 8, area.width() * 2 / 3, area.height() - 16);
    window.activate(rgb);
    rgb->view().zoom_actual_pixels();
    const auto& image = *rgb->session().image();
    rgb->view().center_on(QPointF(static_cast<double>(image.width()) * 0.22,
                                  static_cast<double>(image.height()) * 0.25));
    shoot(window, QStringLiteral("7-actual-pixels"));

    if (measure) {
        measure_panning(window, *rgb);
        rgb->view().zoom_actual_pixels();
        rgb->view().center_on(QPointF(static_cast<double>(image.width()) * 0.22,
                                      static_cast<double>(image.height()) * 0.25));
    }

    // 18 to 22. A crop with fit off and the view at 1:1: its preview, applied, a rectangle that
    // does not fit, a preview that fails, and undone.
    crop(window, *rgb, measure);

    // 8 and 9. Applied steps, the Edit menu, and the image after an undo.
    steps_and_undo(window, *rgb, measure);

    // 10. The settings dialog.
    shoot_settings(window, QStringLiteral("10-settings"));

    // 12 to 14. The history panel with states in memory, recomputed and on disk, a step opened
    // again with its settings, and a click that goes back many steps.
    history_panel(window, *rgb, measure);

    // 15 to 17. A preview of a stretch on the linear image, after Apply, and after an undo.
    stretch_preview(window, *rgb);

    // 40 to 48. The selection.
    session_start_ = rgb->session().document().history_position();
    selection(window, *rgb, measure);

    // 20 to 30. The tool panel and the process icons.
    tools_and_icons(window, *rgb);

    // 32 to 39. The editors of point lists and texts, and long texts in the history panel.
    editors(window, *rgb);

    // 11. Where the states of 40 steps go with a small memory budget, and undo and redo of all
    // of them.
    if (measure) {
        history_tiers(window, *rgb);
    }
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
    window.log_history_events();
}

void Tour::selection(MainWindow& window, ImageWindow& image, bool measure) {
    using starbench::app::SelectionOverlay;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    starbench::app::SelectionMenu& menu = window.selection_menu();
    window.activate(&image);
    view.set_display_stretch(true);
    view.zoom_to_fit();

    // 40. The Selection menu.
    shoot_menu(window, *menu.menu(), QStringLiteral("40-selection-menu"));

    // 41. Select Stars with its preview: the new selection as a tint over what it protects.
    ProcessWindow* stars = menu.select_stars();
    stars->set_new_image(false);
    auto start = Clock::now();
    stars->set_preview(true);
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the star selection preview"));
    const double preview_ms = milliseconds_since(start);
    shoot(window, QStringLiteral("41-star-selection-preview"));
    const auto& pixels = *session.image();
    const QPointF stars_at(static_cast<double>(pixels.width()) * 0.22,
                           static_cast<double>(pixels.height()) * 0.25);
    view.zoom_actual_pixels();
    view.center_on(stars_at);
    shoot(window, QStringLiteral("41-star-selection-preview-1to1"));

    // 42. Applied: the mark at the bottom left, the status line and the title say so.
    start = Clock::now();
    stars->apply();
    wait_for([&] { return !session.busy(); }, QStringLiteral("the star selection"));
    const double select_ms = milliseconds_since(start);
    if (!session.document().selection()) {
        fail(QStringLiteral("the star selection was not made"));
    }
    frame_of(stars)->close();
    settle();
    shoot(window, QStringLiteral("42-star-selection-applied"));

    // 43. The selection only, and with another overlay colour.
    menu.set_overlay(SelectionOverlay::selection_only);
    shoot(window, QStringLiteral("43-selection-only"));
    view.zoom_to_fit();
    shoot(window, QStringLiteral("43-selection-only-fit"));
    menu.set_overlay(SelectionOverlay::tint);
    menu.set_tint(QColor::fromRgb(starbench::app::selection_tint_choices[1].colour));
    view.zoom_actual_pixels();
    view.center_on(stars_at);
    shoot(window, QStringLiteral("43-tint-blue"));
    menu.set_tint(QColor::fromRgb(starbench::app::selection_tint_choices[0].colour));

    if (measure) {
        // The overlay costs: the selection converted for the screen and composed, at several
        // zooms of the view.
        for (const double scale : {0.0, 1.0, 4.0}) {
            if (scale == 0.0) {
                view.zoom_to_fit();
            } else {
                view.zoom_actual_pixels();
                view.zoom_by(scale, QPointF(view.width() / 2.0, view.height() / 2.0));
                view.center_on(stars_at);
            }
            std::vector<double> image_ms;
            std::vector<double> overlay_ms;
            for (int run = 0; run < 15; ++run) {
                // Switching the overlay marks the frame out of date; the next conversion draws
                // it again.
                menu.set_overlay(SelectionOverlay::hidden);
                menu.set_overlay(SelectionOverlay::tint);
                static_cast<void>(view.converted());
                image_ms.push_back(view.last_render_milliseconds());
                overlay_ms.push_back(view.last_overlay_milliseconds());
            }
            say(QStringLiteral("selection overlay on %1 at zoom %2 % (view %3 × %4): frame with "
                               "overlay %5; of it the overlay %6")
                    .arg(session.name())
                    .arg(view.scale() * 100.0, 0, 'f', 1)
                    .arg(view.width())
                    .arg(view.height())
                    .arg(describe(image_ms), describe(overlay_ms)));
        }
        say(QStringLiteral("star selection of %1: preview %2 ms, step %3 ms")
                .arg(session.name())
                .arg(preview_ms, 0, 'f', 0)
                .arg(select_ms, 0, 'f', 0));
        view.zoom_actual_pixels();
        view.center_on(stars_at);
    }

    // 44 and 45. A process previewed and applied through the selection: a blur that only acts
    // on the stars.
    ProcessWindow* blur = window.open_process_window(process("gaussian_blur"));
    blur->findChild<QDoubleSpinBox*>(QStringLiteral("radius"))->setValue(4.0);
    menu.set_overlay(SelectionOverlay::hidden);
    blur->set_preview(true);
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the blur preview"));
    shoot(window, QStringLiteral("44-blur-through-selection-preview"));
    blur->apply();
    wait_for([&] { return !session.busy(); }, QStringLiteral("the blur"));
    frame_of(blur)->close();
    menu.set_overlay(SelectionOverlay::tint);
    settle();
    shoot(window, QStringLiteral("45-blur-through-selection-applied"));

    // 46. Inverted: the stars are protected, the rest selected.
    menu.invert();
    wait_for([&] { return !session.busy(); }, QStringLiteral("inverting"));
    view.zoom_to_fit();
    shoot(window, QStringLiteral("46-selection-inverted"));

    // 47. Feathered and switched off; the history panel lists the steps on the selection.
    menu.feather(3.0);
    wait_for([&] { return !session.busy(); }, QStringLiteral("feathering"));
    menu.set_enabled(false);
    wait_for([&] { return !session.busy(); }, QStringLiteral("switching off"));
    shoot(window, QStringLiteral("47-history-selection-off"));
    menu.set_enabled(true);
    wait_for([&] { return !session.busy(); }, QStringLiteral("switching on"));

    // 48. After a crop the image keeps its selection, cropped with it.
    starbench::ParameterSet rectangle = process("crop").default_parameters();
    rectangle.set("left", static_cast<std::int64_t>(pixels.width() / 4));
    rectangle.set("top", static_cast<std::int64_t>(pixels.height() / 4));
    rectangle.set("width", static_cast<std::int64_t>(pixels.width() / 2));
    rectangle.set("height", static_cast<std::int64_t>(pixels.height() / 2));
    QObject owner;
    if (!session.apply(&owner, process("crop"), rectangle, starbench::app::ComputeDevices::cpu())) {
        fail(QStringLiteral("the crop was refused"));
    }
    wait_for([&] { return !session.busy(); }, QStringLiteral("the crop"));
    if (!session.document().selection() ||
        session.document().selection()->image()->width() != pixels.width() / 2) {
        fail(QStringLiteral("the crop did not keep the selection"));
    }
    view.zoom_to_fit();
    shoot(window, QStringLiteral("48-crop-keeps-selection"));
    menu.set_overlay(SelectionOverlay::selection_only);
    shoot(window, QStringLiteral("48-crop-keeps-selection-only"));
    menu.set_overlay(SelectionOverlay::tint);

    // Back to the image as it was, for the rest of the tour.
    const auto steps = session.document().history_position() - session_start_;
    QObject back;
    for (std::size_t step = 0; step < steps; ++step) {
        if (!session.undo(&back)) {
            fail(QStringLiteral("undo was refused"));
        }
        wait_for([&] { return !session.busy(); }, QStringLiteral("undo"));
    }
    view.zoom_to_fit();
    selection_tools(window, image);
}

void Tour::shoot_pointer(MainWindow& window, ImageView& view, QPointF at,
                         const QString& name) const {
    settle();
    QPixmap shot = grab_all(window);
    const QCursor cursor = view.cursor();
    const QPixmap pointer = cursor.pixmap();
    if (!pointer.isNull()) {
        QPainter painter(&shot);
        painter.drawPixmap(view.mapTo(&window, at.toPoint()) - cursor.hotSpot(), pointer);
    }
    save(shot.toImage(), name);
}

void Tour::selection_tools(MainWindow& window, ImageWindow& image) {
    using starbench::app::SelectionTool;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    starbench::app::SelectionMenu& menu = window.selection_menu();
    starbench::app::SelectionTools& tools = menu.tools();
    const std::size_t start = session.document().history_position();
    window.activate(&image);
    view.zoom_to_fit();

    // Mouse and key events as the view gets them from the user.
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::KeyboardModifiers modifiers = {}) {
        const bool move = type == QEvent::MouseMove;
        const bool held = type == QEvent::MouseButtonPress;
        QMouseEvent event(type, at, view.mapToGlobal(at), move ? Qt::NoButton : Qt::LeftButton,
                          held ? Qt::MouseButtons(Qt::LeftButton) : Qt::MouseButtons(), modifiers);
        QApplication::sendEvent(&view, &event);
    };
    const auto drag_move = [&](QPointF at, Qt::KeyboardModifiers modifiers = {}) {
        QMouseEvent event(QEvent::MouseMove, at, view.mapToGlobal(at), Qt::NoButton, Qt::LeftButton,
                          modifiers);
        QApplication::sendEvent(&view, &event);
    };
    const auto key = [&](int code) {
        QKeyEvent pressed(QEvent::KeyPress, code, Qt::NoModifier);
        QApplication::sendEvent(&view, &pressed);
        QKeyEvent released(QEvent::KeyRelease, code, Qt::NoModifier);
        QApplication::sendEvent(&view, &released);
    };
    const auto at = [&](QPointF image_point) { return view.widget_point_of(image_point); };
    const auto finished = [&](const QString& what) {
        wait_for([&] { return !session.busy(); }, what);
    };

    // The brightest extended object: the medians of blocks of 32 × 32 pixels, their brightest
    // group, and around it the moments of the region of blocks above a faint level (for an
    // evenly filled ellipse the half axes are twice the standard deviations).
    const starbench::Image& pixels = *session.image();
    constexpr std::size_t block = 32;
    const std::size_t columns = pixels.width() / block;
    const std::size_t rows = pixels.height() / block;
    std::vector<float> level(columns * rows);
    std::vector<float> samples(block * block);
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            for (std::size_t y = 0; y < block; ++y) {
                for (std::size_t x = 0; x < block; ++x) {
                    float sum = 0.0F;
                    for (std::size_t k = 0; k < pixels.channels(); ++k) {
                        sum += pixels.at(c * block + x, r * block + y, k);
                    }
                    samples[y * block + x] = sum;
                }
            }
            auto middle = samples.begin() + static_cast<std::ptrdiff_t>(samples.size() / 2);
            std::nth_element(samples.begin(), middle, samples.end());
            level[r * columns + c] = *middle;
        }
    }
    std::vector<float> sorted = level;
    auto middle = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2);
    std::nth_element(sorted.begin(), middle, sorted.end());
    const double background = *middle;
    // The peak: the group of 4 × 4 blocks with the highest median of their medians, which a
    // bright star (a block or two) does not win.
    double peak_level = background;
    double peak_column = 0.0;
    double peak_row = 0.0;
    std::vector<float> group(16);
    for (std::size_t r = 0; r + 4 <= rows; r += 2) {
        for (std::size_t c = 0; c + 4 <= columns; c += 2) {
            for (std::size_t k = 0; k < 16; ++k) {
                group[k] = level[(r + k / 4) * columns + c + k % 4];
            }
            std::nth_element(group.begin(), group.begin() + 8, group.end());
            if (group[8] > peak_level) {
                peak_level = group[8];
                peak_column = static_cast<double>(c) + 1.5;
                peak_row = static_cast<double>(r) + 1.5;
            }
        }
    }
    const double threshold = background + 0.03 * (peak_level - background);
    double total = 0.0;
    double sx = 0.0;
    double sy = 0.0;
    double sxx = 0.0;
    double syy = 0.0;
    double sxy = 0.0;
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            const double weight = level[r * columns + c] > threshold ? 1.0 : 0.0;
            if (weight == 0.0 || std::hypot(static_cast<double>(c) - peak_column,
                                            static_cast<double>(r) - peak_row) > 40.0) {
                continue;
            }
            const double x = (static_cast<double>(c) + 0.5) * block;
            const double y = (static_cast<double>(r) + 0.5) * block;
            total += weight;
            sx += weight * x;
            sy += weight * y;
            sxx += weight * x * x;
            syy += weight * y * y;
            sxy += weight * x * y;
        }
    }
    const QPointF centre(sx / total, sy / total);
    const double vxx = sxx / total - centre.x() * centre.x();
    const double vyy = syy / total - centre.y() * centre.y();
    const double vxy = sxy / total - centre.x() * centre.y();
    const double angle = 0.5 * std::atan2(2.0 * vxy, vxx - vyy);
    const double spread = std::sqrt(0.25 * (vxx - vyy) * (vxx - vyy) + vxy * vxy);
    const double major = 2.0 * std::sqrt(0.5 * (vxx + vyy) + spread) + block;
    const double minor = 2.0 * std::sqrt(std::max(0.5 * (vxx + vyy) - spread, 0.0)) + block;
    const QPointF axis(std::cos(angle), std::sin(angle));
    const QPointF across(-axis.y(), axis.x());
    const QPointF half(std::hypot(major * axis.x(), minor * across.x()),
                       std::hypot(major * axis.y(), minor * across.y()));
    say(QStringLiteral("selection tools: object at %1, %2, axes %3 and %4 px, angle %5°")
            .arg(centre.x(), 0, 'f', 0)
            .arg(centre.y(), 0, 'f', 0)
            .arg(2.0 * major, 0, 'f', 0)
            .arg(2.0 * minor, 0, 'f', 0)
            .arg(angle * 180.0 / 3.14159265358979, 0, 'f', 0));

    // 49. The tool choice at the top of the Selection menu, and the tool strip with its feather
    // radius and the line that says what the tool does.
    tools.set_tool(SelectionTool::rectangle);
    shoot_menu(window, *menu.menu(), QStringLiteral("49-selection-tools-menu"));
    shoot_pointer(window, view, at(centre), QStringLiteral("49-rectangle-tool"));

    // 50. A rectangle around the object, being dragged and then made.
    const QPointF from = at(centre - half);
    const QPointF to = at(centre + half);
    mouse(QEvent::MouseButtonPress, from);
    for (int i = 1; i <= 8; ++i) {
        drag_move(from + (to - from) * (i / 8.0));
    }
    shoot_pointer(window, view, to, QStringLiteral("50-rectangle-dragging"));
    mouse(QEvent::MouseButtonRelease, to);
    finished(QStringLiteral("the rectangle selection"));
    shoot(window, QStringLiteral("50-rectangle-made"));

    // 51. An ellipse from the centre, feathered, replacing it.
    tools.set_tool(SelectionTool::ellipse);
    tools.set_feather(8.0);
    const QPointF middle_point = at(centre);
    mouse(QEvent::MouseButtonPress, middle_point);
    for (int i = 1; i <= 6; ++i) {
        drag_move(middle_point + (to - middle_point) * (i / 6.0));
    }
    shoot_pointer(window, view, to, QStringLiteral("51-ellipse-dragging-from-centre"));
    mouse(QEvent::MouseButtonRelease, to);
    finished(QStringLiteral("the ellipse selection"));
    shoot(window, QStringLiteral("51-ellipse-made"));
    tools.set_feather(0.0);

    // 52. Closer: a freehand lasso around the object.
    tools.set_tool(SelectionTool::lasso);
    view.zoom_to_fit();
    view.zoom_by(2.0, QPointF(view.width() / 2.0, view.height() / 2.0));
    view.center_on(centre);
    settle();
    std::vector<QPointF> loop;
    constexpr int corners = 120;
    for (int i = 0; i <= corners; ++i) {
        const double t = 2.0 * 3.14159265358979 * i / corners;
        const double wobble = 1.12 + 0.05 * std::sin(5.0 * t) + 0.03 * std::sin(11.0 * t + 1.0);
        loop.push_back(at(centre + axis * (major * wobble * std::cos(t)) +
                          across * (minor * wobble * std::sin(t))));
    }
    mouse(QEvent::MouseButtonPress, loop.front());
    for (std::size_t i = 1; i < loop.size(); ++i) {
        drag_move(loop[i]);
        if (i == loop.size() * 3 / 4) {
            shoot_pointer(window, view, loop[i], QStringLiteral("52-lasso-drawing"));
        }
    }
    mouse(QEvent::MouseButtonRelease, loop.back());
    finished(QStringLiteral("the lasso selection"));
    shoot(window, QStringLiteral("52-lasso-around-object"));

    // 53. A polygon lasso subtracting the core (Ctrl at the first corner), in progress with the
    // pointer on its way to the next corner, then closed with Enter.
    tools.set_tool(SelectionTool::polygon);
    std::vector<QPointF> pentagon;
    for (int i = 0; i < 5; ++i) {
        const double t = 2.0 * 3.14159265358979 * i / 5.0 - 0.5 * 3.14159265358979;
        pentagon.push_back(at(centre + QPointF(std::cos(t), std::sin(t)) * (0.6 * minor)));
    }
    for (std::size_t i = 0; i + 1 < pentagon.size(); ++i) {
        const Qt::KeyboardModifiers modifiers = i == 0 ? Qt::ControlModifier : Qt::NoModifier;
        mouse(QEvent::MouseButtonPress, pentagon[i], modifiers);
        mouse(QEvent::MouseButtonRelease, pentagon[i], modifiers);
    }
    const QPointF on_the_way = pentagon[3] + (pentagon[4] - pentagon[3]) * 0.7;
    mouse(QEvent::MouseMove, on_the_way);
    shoot_pointer(window, view, on_the_way, QStringLiteral("53-polygon-in-progress"));
    mouse(QEvent::MouseButtonPress, pentagon[4]);
    mouse(QEvent::MouseButtonRelease, pentagon[4]);
    key(Qt::Key_Return);
    finished(QStringLiteral("the polygon selection"));
    shoot(window, QStringLiteral("53-polygon-subtracted"));

    // Back to the pointer and the image as it was.
    tools.set_tool(SelectionTool::pointer);
    QObject back;
    while (session.document().history_position() > start) {
        if (!session.undo(&back)) {
            fail(QStringLiteral("undo was refused"));
        }
        finished(QStringLiteral("undo"));
    }
    view.zoom_to_fit();
}

void Tour::run_selection(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    session_start_ = rgb->session().document().history_position();
    selection(window, *rgb, true);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::run_previews(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    rgb->view().set_display_stretch(true);
    previews(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::run_layers(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    layers(window, *rgb);
    for (ProcessWindow* process_window : window.process_windows()) {
        frame_of(process_window)->close();
    }
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::run_painting(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    painting(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::run_cloning(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    cloning(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::cloning(MainWindow& window, ImageWindow& image) {
    using starbench::app::SelectionTool;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    starbench::app::SelectionTools& tools = window.selection_menu().tools();
    starbench::app::PaintTools& paint = tools.paint_tools();
    auto* tool = view.findChild<starbench::app::PaintTool*>();
    if (tool == nullptr) {
        fail(QStringLiteral("the view has no painting tool"));
    }
    window.activate(&image);
    QObject owner;
    const auto idle = [&](const QString& what) {
        wait_for([&] { return !session.busy() && tool->waiting() == 0; }, what);
    };
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButtons buttons,
                           Qt::KeyboardModifiers modifiers = {}) {
        const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, at, view.mapToGlobal(at), button, buttons, modifiers);
        QApplication::sendEvent(&view, &event);
    };
    const auto at = [&](QPointF image_point) { return view.widget_point_of(image_point); };

    // A small, isolated star: a local maximum well above the background whose light has mostly
    // fallen to the background 10 pixels out and with no other star 24 pixels out, away from the
    // edges and on the background; and a place 40 pixels from it with only background.
    const starbench::Image& pixels = *session.image();
    const auto w = static_cast<long>(pixels.width());
    const auto h = static_cast<long>(pixels.height());
    const auto luminance = [&pixels](long x, long y) {
        double sum = 0.0;
        for (std::size_t c = 0; c < pixels.channels(); ++c) {
            sum += pixels.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), c);
        }
        return sum / static_cast<double>(pixels.channels());
    };
    // The mean and the largest value on a circle around a pixel.
    const auto ring = [&luminance](long x, long y, double radius) {
        double sum = 0.0;
        double largest = -1e300;
        for (int k = 0; k < 24; ++k) {
            const double angle = k * std::numbers::pi / 12.0;
            const double v = luminance(x + std::lround(radius * std::cos(angle)),
                                       y + std::lround(radius * std::sin(angle)));
            sum += v;
            largest = std::max(largest, v);
        }
        return std::pair(sum / 24.0, largest);
    };
    std::vector<double> samples;
    for (long y = 0; y < h; y += 16) {
        for (long x = 0; x < w; x += 16) {
            samples.push_back(luminance(x, y));
        }
    }
    const double background = median(samples);
    for (double& sample : samples) {
        sample = std::abs(sample - background);
    }
    const double spread = std::max(median(samples), 1e-9);
    // Every candidate with its contrast; the tour takes one of the fainter ones, which look
    // small once stretched, where the brightest have halos and spikes.
    std::vector<std::pair<double, QPoint>> stars;
    const long margin = std::max<long>(120, std::min(w, h) / 10);
    for (long y = margin; y < h - margin; ++y) {
        for (long x = margin; x < w - margin; ++x) {
            const double peak = luminance(x, y);
            if (peak < background + 30.0 * spread) {
                continue;
            }
            bool maximum = true;
            for (long v = y - 2; v <= y + 2 && maximum; ++v) {
                for (long u = x - 2; u <= x + 2 && maximum; ++u) {
                    maximum = luminance(u, v) <= peak;
                }
            }
            if (!maximum) {
                continue;
            }
            const auto [around, outer] = ring(x, y, 24.0);
            const double contrast = peak - around;
            const double near = ring(x, y, 10.0).second;
            if (near - around > 0.1 * contrast || outer - around > 0.1 * contrast ||
                around > background + 3.0 * spread) {
                continue;
            }
            stars.emplace_back(contrast, QPoint(static_cast<int>(x), static_cast<int>(y)));
        }
    }
    if (stars.empty()) {
        fail(QStringLiteral("no small isolated star found"));
    }
    std::sort(stars.begin(), stars.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    const auto [best, chosen] = stars[stars.size() * 7 / 10];
    const std::optional<QPoint> star = chosen;
    std::optional<QPoint> source;
    double quietest = 1e300;
    for (int k = 0; k < 8; ++k) {
        const double angle = k * std::numbers::pi / 4.0;
        const QPoint candidate(star->x() + static_cast<int>(std::lround(40.0 * std::cos(angle))),
                               star->y() + static_cast<int>(std::lround(40.0 * std::sin(angle))));
        double largest = -1e300;
        for (long v = candidate.y() - 14; v <= candidate.y() + 14; ++v) {
            for (long u = candidate.x() - 14; u <= candidate.x() + 14; ++u) {
                largest = std::max(largest, luminance(u, v));
            }
        }
        if (largest < quietest) {
            quietest = largest;
            source = candidate;
        }
    }
    say(QStringLiteral("clone: star at %1, %2 (%3 times the noise, one of %6), source at %4, %5")
            .arg(star->x())
            .arg(star->y())
            .arg(best / spread, 0, 'f', 0)
            .arg(source->x())
            .arg(source->y())
            .arg(stars.size()));

    // The retouch on a copy of the image, above it, as a retoucher would.
    if (!session.add_pixel_layer(&owner, true)) {
        fail(QStringLiteral("the copy was refused"));
    }
    idle(QStringLiteral("the copy"));
    const starbench::LayerId retouch = session.document().active_layer();
    if (!session.rename_layer(&owner, retouch, QStringLiteral("Retouch"))) {
        fail(QStringLiteral("renaming was refused"));
    }
    idle(QStringLiteral("renaming"));

    // The place at 4:1, with the star a little left of the middle.
    view.zoom_actual_pixels();
    view.zoom_by(4.0, QPointF(view.width() / 2.0, view.height() / 2.0));
    const QPointF centre(star->x() + 0.5, star->y() + 0.5);
    view.center_on(centre + QPointF(20.0, 0.0));
    tools.action(SelectionTool::clone_stamp)->trigger();
    paint.set_brush(
        starbench::Brush{.diameter = 18.0, .hardness = 0.5, .opacity = 1.0, .flow = 1.0});
    settle();
    const QImage before = view.grab().toImage();

    // 90. Before the source is set: the strip says how to set one, and a stroke is refused with
    // that message.
    const QPointF over = at(centre);
    mouse(QEvent::MouseButtonPress, over, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, over, Qt::NoButton);
    mouse(QEvent::MouseMove, over, Qt::NoButton);
    shoot_pointer(window, view, over, QStringLiteral("90-clone-no-source"));
    say(QStringLiteral("clone strip without a source: ") + tools.hint());
    say(QStringLiteral("clone stroke without a source: ") + window.statusBar()->currentMessage());

    // 91. Ctrl+click sets the source; the marker shows it, and the strip where it is.
    const QPointF from = at(QPointF(source->x() + 0.5, source->y() + 0.5));
    mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::ControlModifier);
    mouse(QEvent::MouseButtonRelease, from, Qt::NoButton, Qt::ControlModifier);
    mouse(QEvent::MouseMove, over, Qt::NoButton);
    shoot_pointer(window, view, over, QStringLiteral("91-clone-source-set"));
    say(QStringLiteral("clone strip with a source: ") + tools.hint());

    // 92. A short scrub over the star, the button still held: the preview shows the cloned
    // pixels, and the marker moves with the brush.
    const std::vector<QPointF> scrub{centre + QPointF(-3.0, -2.0), centre + QPointF(3.0, -2.0),
                                     centre + QPointF(-3.0, 1.0), centre + QPointF(3.0, 1.0),
                                     centre + QPointF(0.0, 3.0)};
    mouse(QEvent::MouseButtonPress, at(scrub.front()), Qt::LeftButton);
    for (std::size_t i = 1; i < scrub.size(); ++i) {
        mouse(QEvent::MouseMove, at(scrub[i]), Qt::LeftButton);
    }
    shoot_pointer(window, view, at(scrub.back()), QStringLiteral("92-clone-stroke-in-progress"));

    // 93. Released: the stroke is a step, and the star is gone.
    const auto cloning_start = Clock::now();
    mouse(QEvent::MouseButtonRelease, at(scrub.back()), Qt::NoButton);
    idle(QStringLiteral("the clone stroke"));
    say(QStringLiteral("clone stroke of %1 px: %2 ms to the shown result")
            .arg(paint.brush().diameter)
            .arg(milliseconds_since(cloning_start), 0, 'f', 0));
    const QPointF aside = at(centre + QPointF(30.0, 25.0));
    mouse(QEvent::MouseMove, aside, Qt::NoButton);
    shoot_pointer(window, view, aside, QStringLiteral("93-clone-done"));
    say(QStringLiteral("clone strip after the stroke: ") + tools.hint());
    say(QStringLiteral("history: ") +
        QString::fromStdString(session.document().history().back().description));

    // 94. The place before and after, without the pointer and the marker.
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&view, &leave);
    settle();
    const QImage after = view.grab().toImage();
    const QRect part =
        QRect(over.toPoint() - QPoint(200, 150), QSize(400, 300)).intersected(before.rect());
    QImage pair(part.width() * 2 + 8, part.height(), QImage::Format_RGB32);
    pair.fill(Qt::white);
    {
        QPainter painter(&pair);
        painter.drawImage(QPoint(0, 0), before, part);
        painter.drawImage(QPoint(part.width() + 8, 0), after, part);
    }
    save(pair, QStringLiteral("94-clone-before-after"));
}

void Tour::painting(MainWindow& window, ImageWindow& image) {
    using starbench::app::SelectionTool;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    starbench::app::SelectionTools& tools = window.selection_menu().tools();
    starbench::app::PaintTools& paint = tools.paint_tools();
    window.activate(&image);
    view.zoom_to_fit();
    QObject owner;
    const auto step = [&](const QString& what, const std::function<bool()>& start) {
        if (!start()) {
            fail(what + QStringLiteral(" was refused"));
        }
        wait_for([&] { return !session.busy(); }, what);
    };
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButtons buttons,
                           Qt::KeyboardModifiers modifiers = {}) {
        const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, at, view.mapToGlobal(at), button, buttons, modifiers);
        QApplication::sendEvent(&view, &event);
    };
    const auto at = [&](QPointF image_point) { return view.widget_point_of(image_point); };
    const double width = static_cast<double>(session.document().width());
    const double height = static_cast<double>(session.document().height());
    // A path across the middle of the image, along a gentle wave, in image coordinates.
    const auto wave = [&](double from, double to, double row, int count) {
        std::vector<QPointF> path;
        for (int i = 0; i <= count; ++i) {
            const double t = static_cast<double>(i) / count;
            const double x = width * (from + (to - from) * t);
            path.emplace_back(x, height * (row + 0.04 * std::sin(t * 7.0)));
        }
        return path;
    };
    const auto stroke = [&](const std::vector<QPointF>& path, bool finish) {
        mouse(QEvent::MouseButtonPress, at(path.front()), Qt::LeftButton);
        for (std::size_t i = 1; i < path.size(); ++i) {
            mouse(QEvent::MouseMove, at(path[i]), Qt::LeftButton);
        }
        if (finish) {
            mouse(QEvent::MouseButtonRelease, at(path.back()), Qt::NoButton);
            wait_for([&] { return !session.busy(); }, QStringLiteral("the stroke"));
        }
    };

    // A copy of the image to retouch, above it.
    step(QStringLiteral("the copy"), [&] { return session.add_pixel_layer(&owner, true); });
    const starbench::LayerId retouch = session.document().active_layer();
    step(QStringLiteral("renaming"),
         [&] { return session.rename_layer(&owner, retouch, QStringLiteral("Retouch")); });

    // 80. The brush chosen: its options in the tool strip and its outline under the pointer.
    tools.action(SelectionTool::brush)->trigger();
    paint.set_brush(starbench::Brush{
        .diameter = std::round(width / 40.0), .hardness = 0.5, .opacity = 1.0, .flow = 0.8});
    // The paint picked with Ctrl+click from the brightest place of the image, on a grid of 16
    // pixels, as the mean of 9 x 9 pixels: the core of the galaxy rather than a star.
    QPointF core(width / 2.0, height / 2.0);
    {
        const starbench::Image& pixels = *session.image();
        double brightest = -1.0;
        for (std::size_t y = 8; y + 8 < pixels.height(); y += 16) {
            for (std::size_t x = 8; x + 8 < pixels.width(); x += 16) {
                double sum = 0.0;
                for (std::size_t v = y - 4; v <= y + 4; ++v) {
                    for (std::size_t u = x - 4; u <= x + 4; ++u) {
                        for (std::size_t c = 0; c < pixels.channels(); ++c) {
                            sum += pixels.at(u, v, c);
                        }
                    }
                }
                if (sum > brightest) {
                    brightest = sum;
                    core = QPointF(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
                }
            }
        }
    }
    mouse(QEvent::MouseButtonPress, at(core), Qt::LeftButton, Qt::ControlModifier);
    mouse(QEvent::MouseButtonRelease, at(core), Qt::NoButton, Qt::ControlModifier);
    const QPointF hover = at(QPointF(width * 0.3, height * 0.3));
    mouse(QEvent::MouseMove, hover, Qt::NoButton);
    shoot_pointer(window, view, hover, QStringLiteral("80-brush-options"));
    say(QStringLiteral("brush strip: ") + tools.hint());

    // 81. A stroke in progress, drawn over the view as a preview.
    const std::vector<QPointF> first = wave(0.15, 0.85, 0.3, 40);
    stroke(first, false);
    shoot_pointer(window, view, at(first.back()), QStringLiteral("81-brush-stroke-in-progress"));

    // 82. The stroke painted on the layer, as a step.
    const auto painting_start = Clock::now();
    mouse(QEvent::MouseButtonRelease, at(first.back()), Qt::NoButton);
    wait_for([&] { return !session.busy(); }, QStringLiteral("the stroke"));
    say(QStringLiteral("brush stroke of %1 px across the image: %2 ms to the shown result")
            .arg(paint.brush().diameter)
            .arg(milliseconds_since(painting_start), 0, 'f', 0));
    const std::vector<QPointF> second = wave(0.15, 0.85, 0.7, 40);
    stroke(second, true);
    shoot(window, QStringLiteral("82-brush-stroke-painted"));
    say(QStringLiteral("after the strokes: ") + window.statusBar()->currentMessage());

    // 83. On the mask: black hides the retouched layer where it is painted, so the strokes
    // disappear there; the layers panel shows the mask.
    step(QStringLiteral("the mask"),
         [&] { return session.add_layer_mask(&owner, retouch, false); });
    if (!session.set_active_layer(&owner, retouch, true)) {
        fail(QStringLiteral("choosing the mask was refused"));
    }
    paint.set_grey(0.0);
    paint.set_brush(starbench::Brush{
        .diameter = std::round(width / 12.0), .hardness = 0.3, .opacity = 1.0, .flow = 1.0});
    const std::vector<QPointF> across{QPointF(width * 0.3, height * 0.15),
                                      QPointF(width * 0.32, height * 0.5),
                                      QPointF(width * 0.3, height * 0.85)};
    stroke(across, false);
    shoot_pointer(window, view, at(across.back()), QStringLiteral("83-mask-stroke-in-progress"));
    mouse(QEvent::MouseButtonRelease, at(across.back()), Qt::NoButton);
    wait_for([&] { return !session.busy(); }, QStringLiteral("the mask stroke"));
    shoot(window, QStringLiteral("83-mask-painted"));
    say(QStringLiteral("mask strip: ") + tools.hint());

    // 84. The eraser on the layer: it hides the layer through its mask.
    if (!session.set_active_layer(&owner, retouch, false)) {
        fail(QStringLiteral("choosing the layer was refused"));
    }
    tools.action(SelectionTool::eraser)->trigger();
    paint.set_brush(starbench::Brush{
        .diameter = std::round(width / 20.0), .hardness = 0.8, .opacity = 1.0, .flow = 1.0});
    const std::vector<QPointF> wipe{QPointF(width * 0.62, height * 0.15),
                                    QPointF(width * 0.7, height * 0.5),
                                    QPointF(width * 0.66, height * 0.85)};
    stroke(wipe, false);
    shoot_pointer(window, view, at(wipe.back()), QStringLiteral("84-eraser-in-progress"));
    mouse(QEvent::MouseButtonRelease, at(wipe.back()), Qt::NoButton);
    wait_for([&] { return !session.busy(); }, QStringLiteral("the eraser stroke"));
    mouse(QEvent::MouseMove, at(QPointF(width * 0.8, height * 0.4)), Qt::NoButton);
    shoot(window, QStringLiteral("84-eraser-done"));
    say(QStringLiteral("eraser strip: ") + tools.hint());
    say(QStringLiteral("history: ") +
        QString::fromStdString(session.document().history().back().description));
}

void Tour::run_gradient(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    gradient(window, *rgb);
    strip(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::run_colour(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    colour(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::colour(MainWindow& window, ImageWindow& image) {
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    window.activate(&image);
    view.zoom_to_fit();
    QObject owner;
    const auto applied = [&](const QString& what, const starbench::Process& process,
                             const starbench::ParameterSet& parameters) {
        if (!session.apply(&owner, process, parameters, starbench::app::ComputeDevices::cpu())) {
            fail(what + QStringLiteral(" was refused"));
        }
        wait_for([&] { return !session.busy(); }, what);
        settle();
    };
    const auto previewed = [&](const QString& what) {
        wait_for([&] { return session.shown().preview_result && !session.preview_busy(); }, what);
        settle();
    };
    // The colour processes act on the stretched image: Auto Stretch as a step first.
    applied(QStringLiteral("the stretch"), process("auto_stretch"),
            process("auto_stretch").default_parameters());

    // 110. SCNR with its defaults, previewed on the whole image.
    ProcessWindow* green = window.open_process_window(process("green_cast_removal"));
    green->set_preview(true);
    previewed(QStringLiteral("the SCNR preview"));
    hover(green->findChild<QWidget*>(QStringLiteral("amount")));
    shoot(window, QStringLiteral("110-scnr-preview"));

    // 111. Fine tuning unfolded, keeping the lightness by adding grey with the maximum mask,
    // with the help of the protection method in the explanation line. Applied with the defaults
    // afterwards, as the colour is usually corrected before it is strengthened.
    green->form().fold_all_sections(false);
    starbench::ParameterSet keep = process("green_cast_removal").default_parameters();
    keep.set("reference", std::string("maximum_mask"));
    keep.set("keep_luminance", std::string("shift"));
    green->form().set_parameters(keep);
    previewed(QStringLiteral("the preview with the maximum mask"));
    hover(green->findChild<QWidget*>(QStringLiteral("reference")));
    shoot(window, QStringLiteral("111-scnr-fine-tuning"));
    frame_of(green)->close();
    settle();
    applied(QStringLiteral("SCNR"), process("green_cast_removal"),
            process("green_cast_removal").default_parameters());

    // 112. Saturation with its defaults, previewed.
    ProcessWindow* saturation = window.open_process_window(process("saturation"));
    saturation->set_preview(true);
    previewed(QStringLiteral("the saturation preview"));
    hover(saturation->findChild<QWidget*>(QStringLiteral("shadow_limit")));
    shoot(window, QStringLiteral("112-saturation-preview"));

    // 113. Limited to the blue hues, stronger, with Fine tuning unfolded and the help of the
    // falloff in the explanation line.
    saturation->form().fold_all_sections(false);
    starbench::ParameterSet blue = process("saturation").default_parameters();
    blue.set("amount", 2.5);
    blue.set("hue_centre", 220.0);
    blue.set("hue_width", 90.0);
    saturation->form().set_parameters(blue);
    previewed(QStringLiteral("the preview of a hue range"));
    hover(saturation->findChild<QWidget*>(QStringLiteral("hue_falloff")));
    shoot(window, QStringLiteral("113-saturation-hue-range"));

    // 114 and 115. The brightest extended object, zoomed in, before and with the default
    // preview. It is the brightest mean of 65 x 65 pixels (every fourth) on a grid of 32 pixels,
    // which a star does not win.
    saturation->form().fold_all_sections(true);
    saturation->form().set_parameters(process("saturation").default_parameters());
    previewed(QStringLiteral("the default preview"));
    hover(saturation->findChild<QWidget*>(QStringLiteral("amount")));
    QPointF core;
    {
        const starbench::Image& pixels = *session.image();
        double brightest = -1.0;
        for (std::size_t y = 32; y + 32 < pixels.height(); y += 32) {
            for (std::size_t x = 32; x + 32 < pixels.width(); x += 32) {
                double sum = 0.0;
                for (std::size_t v = y - 32; v <= y + 32; v += 4) {
                    for (std::size_t u = x - 32; u <= x + 32; u += 4) {
                        for (std::size_t c = 0; c < pixels.channels(); ++c) {
                            sum += static_cast<double>(pixels.at(u, v, c));
                        }
                    }
                }
                if (sum > brightest) {
                    brightest = sum;
                    core = QPointF(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
                }
            }
        }
    }
    view.zoom_by(2.5, view.widget_point_of(core));
    view.center_on(core);
    saturation->set_preview(false);
    wait_for([&] { return !session.shown().preview_result; }, QStringLiteral("no preview"));
    settle();
    shoot(window, QStringLiteral("114-galaxy-before"));
    saturation->set_preview(true);
    previewed(QStringLiteral("the zoomed preview"));
    shoot(window, QStringLiteral("115-galaxy-saturation-preview"));
    frame_of(saturation)->close();
    settle();
}

void Tour::gradient(MainWindow& window, ImageWindow& image) {
    using starbench::app::SelectionTool;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    starbench::app::SelectionTools& tools = window.selection_menu().tools();
    starbench::app::GradientTools& gradients = tools.gradient_tools();
    starbench::app::WandTools& wand = tools.wand_tools();
    window.activate(&image);
    view.zoom_to_fit();
    QObject owner;
    const auto step = [&](const QString& what, const std::function<bool()>& start) {
        if (!start()) {
            fail(what + QStringLiteral(" was refused"));
        }
        wait_for([&] { return !session.busy(); }, what);
    };
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButtons buttons,
                           Qt::KeyboardModifiers modifiers = {}) {
        const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, at, view.mapToGlobal(at), button, buttons, modifiers);
        QApplication::sendEvent(&view, &event);
    };
    const auto at = [&](QPointF image_point) { return view.widget_point_of(image_point); };
    const double width = static_cast<double>(session.document().width());
    const double height = static_cast<double>(session.document().height());
    const std::size_t start = session.document().history_position();

    // 85. A stretch as an adjustment layer with a mask; the gradient tool dragged on the mask,
    // white to black from the left to the right, so that the stretch fades out.
    step(QStringLiteral("the stretch layer"), [&] {
        return session.add_adjustment_layer(&owner, process("auto_stretch"),
                                            process("auto_stretch").default_parameters());
    });
    const starbench::LayerId stretch = session.document().active_layer();
    step(QStringLiteral("the mask"),
         [&] { return session.add_layer_mask(&owner, stretch, false); });
    if (!session.set_active_layer(&owner, stretch, true)) {
        fail(QStringLiteral("choosing the mask was refused"));
    }
    tools.action(SelectionTool::gradient)->trigger();
    gradients.set_smooth(true);
    const QPointF from = at(QPointF(width * 0.35, height * 0.5));
    const QPointF to = at(QPointF(width * 0.65, height * 0.55));
    mouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
    mouse(QEvent::MouseMove, (from + to) / 2.0, Qt::LeftButton);
    mouse(QEvent::MouseMove, to, Qt::LeftButton);
    shoot_pointer(window, view, to, QStringLiteral("85-gradient-dragging-on-mask"));
    say(QStringLiteral("gradient strip while dragging: ") + tools.hint());

    // 86. Released: the mask holds the gradient, as the layers panel shows.
    const auto gradient_start = Clock::now();
    mouse(QEvent::MouseButtonRelease, to, Qt::NoButton);
    wait_for([&] { return !session.busy(); }, QStringLiteral("the gradient"));
    say(QStringLiteral("gradient on the mask: %1 ms to the shown result")
            .arg(milliseconds_since(gradient_start), 0, 'f', 0));
    mouse(QEvent::MouseMove, at(QPointF(width * 0.8, height * 0.2)), Qt::NoButton);
    shoot(window, QStringLiteral("86-gradient-on-mask"));
    say(QStringLiteral("after the gradient: ") + window.statusBar()->currentMessage());

    // The gradient on the pixels of a layer, with its options in the strip.
    if (!session.set_active_layer(&owner, session.document().layer_ids().front(), false)) {
        fail(QStringLiteral("choosing the bottom layer was refused"));
    }
    gradients.set_shape(starbench::GradientShape::radial);
    gradients.set_opacity(0.3);
    settle();
    shoot(window, QStringLiteral("87-gradient-options-pixels"));
    say(QStringLiteral("gradient strip on pixels: ") + tools.hint());

    // Back to the image as it was opened, for the wand.
    step(QStringLiteral("going back"), [&] { return session.move_to(&owner, start); });

    // 87. The magic wand on the core of the galaxy: the brightest place of the part of the image
    // where the galaxy of the test image lies, as the mean of 68 x 68 pixels (every fourth), on
    // a grid of 16 pixels; wide enough that a bright star does not win.
    QPointF core(width * 0.4, height * 0.6);
    {
        const starbench::Image& pixels = *session.image();
        const auto from_x = static_cast<std::size_t>(width * 0.25);
        const auto to_x = static_cast<std::size_t>(width * 0.55);
        const auto from_y = static_cast<std::size_t>(height * 0.45);
        const auto to_y = static_cast<std::size_t>(height * 0.8);
        double brightest = -1.0;
        for (std::size_t y = from_y + 34; y + 34 < to_y; y += 16) {
            for (std::size_t x = from_x + 34; x + 34 < to_x; x += 16) {
                double sum = 0.0;
                for (std::size_t v = y - 32; v <= y + 32; v += 4) {
                    for (std::size_t u = x - 32; u <= x + 32; u += 4) {
                        for (std::size_t c = 0; c < pixels.channels(); ++c) {
                            sum += pixels.at(u, v, c);
                        }
                    }
                }
                if (sum > brightest) {
                    brightest = sum;
                    core = QPointF(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
                }
            }
        }
    }
    tools.action(SelectionTool::wand)->trigger();
    view.zoom_by(3.0, at(core));
    view.center_on(core);
    wand.set_tolerance(starbench::SimilarPixels{}.tolerance);
    wand.set_smoothing(starbench::default_similarity_smoothing);
    tools.set_feather(2.0);
    const auto wand_start = Clock::now();
    mouse(QEvent::MouseButtonPress, at(core), Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, at(core), Qt::NoButton);
    wait_for([&] { return !session.busy(); }, QStringLiteral("the wand on the core"));
    say(QStringLiteral("magic wand on the core (%1 x %2): %3 ms to the shown result")
            .arg(width)
            .arg(height)
            .arg(milliseconds_since(wand_start), 0, 'f', 0));
    shoot_pointer(window, view, at(core), QStringLiteral("88-wand-core"));
    say(QStringLiteral("wand strip: ") + tools.hint());
    say(QStringLiteral("after the wand: ") + window.statusBar()->currentMessage());

    view.zoom_to_fit();

    // 88. The background connected to a dark place near a corner, as shown, with the default
    // options. Comparing single pixels, the noise of the stretched background would break it up
    // into small pieces below a tolerance of about 0.12; smoothed over 2 pixels it holds together
    // from about 0.02.
    const QPointF dark(width * 0.08, height * 0.1);
    wand.set_contiguous(true);
    tools.set_feather(0.0);
    const auto background_start = Clock::now();
    mouse(QEvent::MouseButtonPress, at(dark), Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, at(dark), Qt::NoButton);
    wait_for([&] { return !session.busy(); }, QStringLiteral("the wand on the background"));
    say(QStringLiteral("magic wand on the background: %1 ms to the shown result")
            .arg(milliseconds_since(background_start), 0, 'f', 0));
    shoot_pointer(window, view, at(dark), QStringLiteral("89-wand-background"));
    say(QStringLiteral("after the wand: ") + window.statusBar()->currentMessage());

    // 89. Fill in the Layer menu; then the background filled with the brush's paint, black at
    // half opacity, through the selection: the background halved, the stars and the galaxy as
    // they were.
    shoot_menu(window, *window.layer_menu(), QStringLiteral("95-layer-menu-fill"));
    tools.paint_tools().set_values({0.0, 0.0, 0.0});
    tools.paint_tools().set_brush(
        starbench::Brush{.diameter = 20.0, .hardness = 0.5, .opacity = 0.5, .flow = 1.0});
    const auto fill_start = Clock::now();
    gradients.fill_action()->trigger();
    wait_for([&] { return !session.busy(); }, QStringLiteral("the fill"));
    say(QStringLiteral("fill through the selection: %1 ms to the shown result")
            .arg(milliseconds_since(fill_start), 0, 'f', 0));
    shoot(window, QStringLiteral("96-fill-done"));
    say(QStringLiteral("after the fill: ") + window.statusBar()->currentMessage());
}

void Tour::strip(MainWindow& window, ImageWindow& image) {
    using starbench::app::SelectionTool;
    starbench::app::SelectionTools& tools = window.selection_menu().tools();
    starbench::app::ImageView& view = image.view();
    window.activate(&image);
    const QString prefix = prefix_;
    const QSize size = window.size();
    const struct {
        SelectionTool tool;
        const char* name;
    } entries[] = {
        {SelectionTool::pointer, "pointer"},   {SelectionTool::rectangle, "rectangle"},
        {SelectionTool::ellipse, "ellipse"},   {SelectionTool::lasso, "lasso"},
        {SelectionTool::polygon, "polygon"},   {SelectionTool::wand, "wand"},
        {SelectionTool::brush, "brush"},       {SelectionTool::eraser, "eraser"},
        {SelectionTool::clone_stamp, "clone"}, {SelectionTool::gradient, "gradient"},
    };
    // The messages of the steps before are over: the status line shows the hint of the tool.
    window.status_line().clearMessage();
    for (const QSize shown : {size, QSize(1920, 1080)}) {
        window.resize(shown);
        prefix_ = QStringLiteral("%1x%2-").arg(shown.width()).arg(shown.height());
        settle();
        view.zoom_to_fit();
        // 97. Every tool, with the pointer over the image.
        for (const auto& entry : entries) {
            tools.action(entry.tool)->trigger();
            const QPointF at = view.widget_point_of(
                QPointF(static_cast<double>(image.session().document().width()) * 0.3,
                        static_cast<double>(image.session().document().height()) * 0.3));
            QMouseEvent move(QEvent::MouseMove, at, view.mapToGlobal(at), Qt::NoButton,
                             Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&view, &move);
            shoot(window, QStringLiteral("97-strip-") + QString::fromLatin1(entry.name));
            const StatusLine& status = window.status_line();
            say(QStringLiteral("strip of %1 at %2 x %3%4: ")
                    .arg(QString::fromLatin1(entry.name))
                    .arg(shown.width())
                    .arg(shown.height())
                    .arg(status.text() != tools.hint() ? QStringLiteral(" (not shown)")
                         : status.elided()             ? QStringLiteral(" (cut)")
                                                       : QString()) +
                tools.hint());
        }
    }
    tools.action(SelectionTool::pointer)->trigger();
    window.resize(size);
    prefix_ = prefix;
    settle();
}

void Tour::run_transform(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    transform(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::transform(MainWindow& window, ImageWindow& image) {
    using starbench::app::SelectionTool;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    starbench::app::SelectionTools& tools = window.selection_menu().tools();
    starbench::app::MoveTools& moves = tools.move_tools();
    starbench::app::TransformWindow& transform_window = moves.transform_window();
    window.activate(&image);
    view.zoom_to_fit();
    QObject owner;
    const auto step = [&](const QString& what, const std::function<bool()>& start) {
        if (!start()) {
            fail(what + QStringLiteral(" was refused"));
        }
        wait_for([&] { return !session.busy(); }, what);
    };
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButtons buttons,
                           Qt::KeyboardModifiers modifiers = {}) {
        const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, at, view.mapToGlobal(at), button, buttons, modifiers);
        QApplication::sendEvent(&view, &event);
    };
    const auto at = [&](QPointF image_point) { return view.widget_point_of(image_point); };
    const double width = static_cast<double>(session.document().width());
    const double height = static_cast<double>(session.document().height());
    const std::size_t start = session.document().history_position();
    const auto timed = [&](const QString& what, const std::function<void()>& begin) {
        const auto begun = Clock::now();
        begin();
        wait_for([&] { return !session.busy(); }, what);
        say(QStringLiteral("%1: %2 ms to the shown result")
                .arg(what)
                .arg(milliseconds_since(begun), 0, 'f', 0));
    };

    // 100. A copy of the image at half opacity, so that a move shows as a doubled picture; the
    // Move tool chosen, its line in the strip.
    const starbench::LayerId base = session.document().active_layer();
    step(QStringLiteral("the copy"), [&] { return session.duplicate_layer(&owner, base); });
    const starbench::LayerId copy = session.document().active_layer();
    step(QStringLiteral("the opacity"),
         [&] { return session.set_layer_opacity(&owner, copy, 0.5); });
    tools.action(SelectionTool::move)->trigger();
    const QPointF centre = at(QPointF(width * 0.5, height * 0.5));
    mouse(QEvent::MouseMove, centre, Qt::NoButton);
    shoot_pointer(window, view, centre, QStringLiteral("100-move-tool"));
    say(QStringLiteral("move strip: ") + tools.hint());

    // 101. A move dragged: the copy's pixels and frame follow the pointer.
    const QPointF to = at(QPointF(width * 0.5 + 180.0, height * 0.5 - 120.0));
    mouse(QEvent::MouseButtonPress, centre, Qt::LeftButton);
    mouse(QEvent::MouseMove, (centre + to) / 2.0, Qt::LeftButton);
    mouse(QEvent::MouseMove, to, Qt::LeftButton);
    shoot_pointer(window, view, to, QStringLiteral("101-move-dragging"));
    say(QStringLiteral("move strip while dragging: ") + tools.hint());

    // 102. Released: one step; the doubled stars show the move.
    timed(QStringLiteral("whole-pixel move"),
          [&] { mouse(QEvent::MouseButtonRelease, to, Qt::NoButton); });
    shoot(window, QStringLiteral("102-moved"));
    say(QStringLiteral("after the move: ") + window.statusBar()->currentMessage());

    // 103. Layer › Transform, opened beside the Layer menu.
    {
        QMenu& layer_menu = *window.layer_menu();
        const QRect item = window.menuBar()->actionGeometry(layer_menu.menuAction());
        layer_menu.popup(window.menuBar()->mapToGlobal(item.bottomLeft()));
        settle();
        QMenu& submenu = *moves.transform_menu();
        const QRect entry = layer_menu.actionGeometry(submenu.menuAction());
        layer_menu.setActiveAction(submenu.menuAction());
        submenu.popup(layer_menu.mapToGlobal(entry.topRight()));
        settle();
        QPixmap shot = grab_all(window);
        {
            QPainter painter(&shot);
            painter.drawPixmap(window.mapFromGlobal(layer_menu.pos()), layer_menu.grab());
            painter.drawPixmap(window.mapFromGlobal(submenu.pos()), submenu.grab());
        }
        submenu.hide();
        layer_menu.hide();
        settle();
        save(shot.toImage(), QStringLiteral("103-layer-transform-menu"));
    }

    // 104. Free Transform: rotated by 12.5° and scaled to 80 %, the frame with its handles drawn
    // on the image over the live preview of the result.
    step(QStringLiteral("going back"), [&] { return session.move_to(&owner, start + 2); });
    moves.free_transform_action()->trigger();
    settle();
    starbench::app::TransformPreview& preview = transform_window.preview();
    // The time from a change of the fields to the shown preview, as the user sees it.
    const auto previewed = [&](const starbench::LayerTransform& wanted) {
        const auto begun = Clock::now();
        transform_window.set_transform(wanted);
        const double fields = milliseconds_since(begun);
        wait_for([&] { return preview.shown_transform() == wanted && !preview.busy(); },
                 QStringLiteral("the preview"));
        return std::pair{fields, milliseconds_since(begun)};
    };
    const auto measure = [&](const QString& where) {
        starbench::LayerTransform probe;
        probe.scale_x = 0.8;
        probe.scale_y = 0.8;
        double first = 0.0;
        double total = 0.0;
        double slowest = 0.0;
        double fields = 0.0;
        constexpr int rounds = 12;
        for (int i = 0; i < rounds; ++i) {
            probe.rotation = 3.0 + i * 0.75;
            probe.dx = 10.0 + i * 3.0;
            const auto [set, shown] = previewed(probe);
            if (i == 0) {
                first = shown;
            } else {
                total += shown;
                slowest = std::max(slowest, shown);
            }
            fields = std::max(fields, set);
        }
        say(QStringLiteral("live preview %1: first %2 ms (with the reductions of the layers), "
                           "then %3 ms on average, at most %4 ms, from a change of the fields to "
                           "the shown result; the fields and the frame take at most %5 ms; the "
                           "view converts the preview in %6 ms")
                .arg(where)
                .arg(first, 0, 'f', 0)
                .arg(total / (rounds - 1), 0, 'f', 0)
                .arg(slowest, 0, 'f', 0)
                .arg(fields, 0, 'f', 1)
                .arg(view.last_render_milliseconds(), 0, 'f', 1));
    };
    measure(QStringLiteral("at the fitted zoom"));
    {
        // A drag: a request every 16 ms, each replacing the waiting one.
        const int before = preview.computations();
        const auto begun = Clock::now();
        starbench::LayerTransform probe;
        for (int i = 0; i < 40; ++i) {
            probe.rotation = i * 0.5;
            probe.dx = i * 2.0;
            transform_window.set_transform(probe);
            const auto until = Clock::now() + std::chrono::milliseconds(16);
            while (Clock::now() < until) {
                QApplication::processEvents(QEventLoop::AllEvents, 5);
            }
        }
        wait_for([&] { return preview.shown_transform() == probe && !preview.busy(); },
                 QStringLiteral("the preview"));
        say(QStringLiteral("live preview while dragging: 40 changes in %1 ms computed %2 "
                           "previews; the last shown %3 ms after the drag ended")
                .arg(milliseconds_since(begun), 0, 'f', 0)
                .arg(preview.computations() - before)
                .arg(preview.last_milliseconds(), 0, 'f', 0));
    }
    view.zoom_actual_pixels();
    view.center_on(QPointF(width * 0.45, height * 0.4));
    settle();
    measure(QStringLiteral("at 100 %"));
    view.zoom_to_fit();
    settle();
    starbench::LayerTransform rotated;
    rotated.rotation = 12.5;
    rotated.scale_x = 0.8;
    rotated.scale_y = 0.8;
    rotated.dx = 40.0;
    transform_window.set_linked(true);
    transform_window.set_transform(rotated);
    wait_for([&] { return preview.shown_transform() == rotated && !preview.busy(); },
             QStringLiteral("the preview"));
    settle();
    shoot_with(window, transform_window,
               window.mapFromGlobal(transform_window.frameGeometry().topLeft()),
               QStringLiteral("104-free-transform"));
    say(QStringLiteral("free transform window, problem line: \"%1\"")
            .arg(transform_window.problem()));

    // 105. Applied with Lanczos-3.
    timed(QStringLiteral("Lanczos-3 rotation 12.5° at 80 %"), [&] {
        if (!transform_window.apply()) {
            fail(QStringLiteral("the free transform was refused"));
        }
    });
    shoot(window, QStringLiteral("105-transformed"));
    say(QStringLiteral("after the transform: ") + window.statusBar()->currentMessage());

    // 106. Stars after the rotation, at 400 %, the copy shown alone: no dark rings.
    step(QStringLiteral("hiding the base"),
         [&] { return session.set_layer_visible(&owner, base, false); });
    step(QStringLiteral("full opacity"),
         [&] { return session.set_layer_opacity(&owner, copy, 1.0); });
    const QPointF look(width * 0.45, height * 0.4);
    view.zoom_actual_pixels();
    view.zoom_by(4.0, at(look));
    view.center_on(look);
    shoot(window, QStringLiteral("106-rotated-stars-400"));
    view.zoom_to_fit();

    // 107. A quarter turn of the copy: exact, the parts outside the image cut off, and the
    // image below showing where the copy no longer covers it.
    // Hiding is no step: going back leaves the base hidden, so it is shown again.
    step(QStringLiteral("going back"), [&] { return session.move_to(&owner, start + 2); });
    step(QStringLiteral("showing the base"),
         [&] { return session.set_layer_visible(&owner, base, true); });
    step(QStringLiteral("full opacity"),
         [&] { return session.set_layer_opacity(&owner, copy, 1.0); });
    timed(QStringLiteral("rotation by 90°"), [&] { moves.rotate_clockwise_action()->trigger(); });
    shoot(window, QStringLiteral("107-quarter-turn"));
    say(QStringLiteral("after the quarter turn: ") + window.statusBar()->currentMessage());

    // 108. A hidden layer: the strip says why the Move tool cannot move it, and a drag is
    // refused with the same reason.
    step(QStringLiteral("hiding the copy"),
         [&] { return session.set_layer_visible(&owner, copy, false); });
    mouse(QEvent::MouseButtonPress, centre, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, to, Qt::NoButton);
    shoot_pointer(window, view, centre, QStringLiteral("108-move-hidden-layer"));
    say(QStringLiteral("move strip on a hidden layer: ") + tools.hint());
    say(QStringLiteral("status: ") + window.statusBar()->currentMessage());

    // 109. The handles: the half-transparent copy turned about its top left corner, chosen with
    // the nine points, by a drag outside the frame; the pointer, the hint and the preview follow.
    step(QStringLiteral("going back"), [&] { return session.move_to(&owner, start + 2); });
    step(QStringLiteral("showing the copy"),
         [&] { return session.set_layer_visible(&owner, copy, true); });
    moves.free_transform_action()->trigger();
    settle();
    transform_window.set_linked(true);
    starbench::LayerTransform smaller;
    smaller.scale_x = 0.7;
    smaller.scale_y = 0.7;
    transform_window.set_transform(smaller);
    if (auto* corner =
            transform_window.findChild<QAbstractButton*>(QStringLiteral("transform_reference_0"))) {
        corner->click();
    }
    QWidget* overlay = view.findChild<QWidget*>(QStringLiteral("transform_overlay"));
    if (overlay == nullptr) {
        fail(QStringLiteral("the frame of the free transform is missing"));
    }
    const auto overlay_mouse = [&](QEvent::Type type, QPointF at_point, Qt::MouseButtons buttons) {
        const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, at_point, overlay->mapToGlobal(at_point), button, buttons, {});
        QApplication::sendEvent(overlay, &event);
    };
    const QPointF grip = at(QPointF(width * 0.95, height * 0.5));
    const QPointF turned = at(QPointF(width * 0.85, height * 0.85));
    overlay_mouse(QEvent::MouseMove, grip, Qt::NoButton);
    overlay_mouse(QEvent::MouseButtonPress, grip, Qt::LeftButton);
    overlay_mouse(QEvent::MouseMove, (grip + turned) / 2.0, Qt::LeftButton);
    overlay_mouse(QEvent::MouseMove, turned, Qt::LeftButton);
    wait_for(
        [&] {
            return preview.shown_transform() == transform_window.transform() && !preview.busy();
        },
        QStringLiteral("the preview"));
    settle();
    {
        QPixmap shot = grab_all(window);
        QPainter painter(&shot);
        painter.drawPixmap(window.mapFromGlobal(transform_window.frameGeometry().topLeft()),
                           transform_window.grab());
        const QCursor cursor = overlay->cursor();
        if (!cursor.pixmap().isNull()) {
            painter.drawPixmap(view.mapTo(&window, turned.toPoint()) - cursor.hotSpot(),
                               cursor.pixmap());
        }
        painter.end();
        save(shot.toImage(), QStringLiteral("109-free-transform-handles"));
    }
    say(QStringLiteral("free transform strip while rotating: ") + tools.hint());
    overlay_mouse(QEvent::MouseButtonRelease, turned, Qt::NoButton);
    transform_window.cancel();
    settle();
    step(QStringLiteral("going back"), [&] { return session.move_to(&owner, start); });
}

void Tour::run_groups(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    groups(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::run_channels(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    channels(window, *rgb);
    for (ImageWindow* image : window.image_windows()) {
        window.close_image_window(image);
    }
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::channels(MainWindow& window, ImageWindow& image) {
    using starbench::app::ChannelCombineWindow;
    using starbench::app::ChannelCommands;
    starbench::app::ImageSession& session = image.session();
    window.activate(&image);
    image.view().zoom_to_fit();
    // The lightness is meant for stretched images: Auto Stretch as a step first.
    QObject owner;
    if (!session.apply(&owner, process("auto_stretch"),
                       process("auto_stretch").default_parameters(),
                       starbench::app::ComputeDevices::cpu())) {
        fail(QStringLiteral("the stretch was refused"));
    }
    wait_for([&] { return !session.busy(); }, QStringLiteral("the stretch"));
    settle();
    auto* commands = window.findChild<ChannelCommands*>(QStringLiteral("channel_commands"));
    auto* channels_menu = window.findChild<QMenu*>(QStringLiteral("channels_menu"));
    if (commands == nullptr || channels_menu == nullptr) {
        fail(QStringLiteral("File > Channels is missing"));
    }
    // The File menu with Channels open beside it.
    {
        QMenu* file = window.menuBar()->actions().front()->menu();
        const QRect item = window.menuBar()->actionGeometry(file->menuAction());
        file->popup(window.menuBar()->mapToGlobal(item.bottomLeft()));
        settle();
        file->setActiveAction(channels_menu->menuAction());
        const QRect row = file->actionGeometry(channels_menu->menuAction());
        channels_menu->popup(file->mapToGlobal(row.topRight()));
        settle();
        QPixmap shot = grab_all(window);
        {
            QPainter painter(&shot);
            painter.drawPixmap(window.mapFromGlobal(file->pos()), file->grab());
            painter.drawPixmap(window.mapFromGlobal(channels_menu->pos()), channels_menu->grab());
        }
        channels_menu->hide();
        file->hide();
        settle();
        save(shot.toImage(), QStringLiteral("150-channels-menu"));
    }

    auto start = Clock::now();
    if (!commands->split_active()) {
        fail(QStringLiteral("Split Channels was refused"));
    }
    wait_for([&] { return commands->running() == 0; }, QStringLiteral("the split"));
    say(QStringLiteral("split channels: %1 ms (to three open windows)")
            .arg(milliseconds_since(start), 0, 'f', 0));
    window.activate(&image);
    start = Clock::now();
    if (!commands->extract_active(true)) {
        fail(QStringLiteral("the extraction of the lightness was refused"));
    }
    wait_for([&] { return commands->running() == 0; }, QStringLiteral("the lightness"));
    say(QStringLiteral("extract lightness: %1 ms").arg(milliseconds_since(start), 0, 'f', 0));
    shoot(window, QStringLiteral("151-channels-split"));

    ChannelCombineWindow* combine = commands->open_combine_window();
    combine->choose_preset(QStringLiteral("rgb"));
    QString lightness_key;
    for (const auto& candidate : combine->candidates()) {
        if (candidate.name.endsWith(QStringLiteral("_lightness"))) {
            lightness_key = candidate.key;
        }
    }
    combine->set_lightness(true, lightness_key, 0.5);
    start = Clock::now();
    wait_for([&] { return !combine->preview().isNull(); }, QStringLiteral("the preview"));
    say(QStringLiteral("combine preview: %1 ms (reducing the sources the first time)")
            .arg(milliseconds_since(start), 0, 'f', 0));
    if (!combine->message().isEmpty()) {
        fail(QStringLiteral("the combination was refused: ") + combine->message());
    }
    shoot(window, QStringLiteral("152-combine-window"));

    // A fourth row, its column in the mix, and the explanation of a weight.
    combine->add_source(starbench::ChannelFilter::h_alpha);
    settle();
    if (auto* weight = combine->findChild<QWidget*>(QStringLiteral("weight_0_3"))) {
        hover(weight);
    }
    shoot(window, QStringLiteral("153-combine-added-row"));
    combine->remove_source(3);
    settle();

    const auto before = window.image_windows().size();
    start = Clock::now();
    if (!combine->combine()) {
        fail(QStringLiteral("Combine was refused"));
    }
    wait_for([&] { return window.image_windows().size() == before + 1; },
             QStringLiteral("the combined image"));
    say(QStringLiteral("combine with lightness: %1 ms (to an open window)")
            .arg(milliseconds_since(start), 0, 'f', 0));
    shoot(window, QStringLiteral("154-combined"));

    // The sources as the components of HSV: the rows relabelled, the palette, the filters and
    // the weights disabled, with the explanation of the palette; then CIE L*a*b*, where the
    // lightness is a component and Lightness from is off.
    commands->open_combine_window();
    combine->choose_space(starbench::ColourSpace::hsv);
    wait_for([&] { return !combine->preview().isNull(); }, QStringLiteral("the HSV preview"));
    if (auto* palette = combine->findChild<QWidget*>(QStringLiteral("palette"))) {
        hover(palette);
    }
    shoot(window, QStringLiteral("155-combine-hsv"));
    combine->choose_space(starbench::ColourSpace::lab);
    wait_for([&] { return !combine->preview().isNull(); }, QStringLiteral("the L*a*b* preview"));
    if (auto* lightness = combine->findChild<QWidget*>(QStringLiteral("lightness"))) {
        hover(lightness);
    }
    shoot(window, QStringLiteral("156-combine-lab"));
    combine->choose_space(starbench::ColourSpace::rgb);
    for (QMdiSubWindow* sub : window.workspace().subWindowList()) {
        if (sub->widget() == combine) {
            sub->close();
        }
    }
    settle();
}

void Tour::run_window(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    window_scenes(window, *rgb);
    // 158: the labelled buttons of the main tool bar, switched on in the View menu, with the
    // image in front; switched off again for the next window.
    if (auto* main_bar = window.findChild<MainToolBar*>()) {
        window.activate(rgb);
        main_bar->switch_action()->trigger();
        shoot(window, QStringLiteral("158-window-labelled-tool-bar"));
        main_bar->switch_action()->trigger();
        settle();
    }
    for (ImageWindow* image : window.image_windows()) {
        window.close_image_window(image);
    }
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
    settings_.storage().wait_until_idle();
}

void Tour::window_scenes(MainWindow& window, ImageWindow& image) {
    using starbench::app::ViewCommand;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    QMdiSubWindow* sub = image.sub_window();
    if (sub == nullptr) {
        fail(QStringLiteral("the image window floats in no workspace"));
    }
    QWidget& viewport = *window.workspace().viewport();
    const QSize area = viewport.size();
    window.activate(&image);
    settle();
    const auto describe = [&](const QString& what) {
        say(QStringLiteral("%1: window %2 x %3 at %4, %5; view %6 x %7, zoom %8 %")
                .arg(what)
                .arg(sub->width())
                .arg(sub->height())
                .arg(sub->x())
                .arg(sub->y())
                .arg(view.width())
                .arg(view.height())
                .arg(view.scale() / view.devicePixelRatioF() * 100.0, 0, 'f', 2));
    };

    // 130: the window as opened, and its strip magnified.
    describe(QStringLiteral("opened"));
    shoot(window, QStringLiteral("130-window-strip"));
    {
        starbench::app::ImageWindowStrip& strip = image.strip();
        const QImage grabbed = strip.grab().toImage();
        save(grabbed.scaled(grabbed.size() * 3, Qt::IgnoreAspectRatio, Qt::FastTransformation),
             QStringLiteral("131-window-strip-magnified"));
    }
    // 132: the View menu.
    for (QAction* action : window.menuBar()->actions()) {
        if (action->menu() != nullptr &&
            action->text().remove(QLatin1Char('&')) == QStringLiteral("View")) {
            shoot_menu(window, *action->menu(), QStringLiteral("132-window-view-menu"));
        }
    }

    // 133 to 136: the commands, each from a window of another size and place.
    sub->setGeometry(QRect(area.width() / 3, area.height() / 4, 360, 280));
    settle();
    image.run(ViewCommand::zoom_to_fit);
    describe(QStringLiteral("Zoom to Fit"));
    shoot(window, QStringLiteral("133-window-zoom-to-fit"));
    sub->setGeometry(QRect(40, 30, 420, 300));
    settle();
    image.run(ViewCommand::zoom_to_whole_ratio_fit);
    describe(QStringLiteral("Zoom to Whole-Ratio Fit"));
    shoot(window, QStringLiteral("134-window-whole-ratio-fit"));
    view.set_scale_at_centre(0.125 * view.devicePixelRatioF());
    sub->setGeometry(QRect(area.width() - 300, area.height() - 220, 280, 200));
    settle();
    image.run(ViewCommand::fit_window_to_image);
    describe(QStringLiteral("Fit Window to Image at 1:8"));
    shoot(window, QStringLiteral("135-window-fit-window-to-image"));
    image.run(ViewCommand::actual_pixels);
    describe(QStringLiteral("Actual Pixels"));
    shoot(window, QStringLiteral("136-window-actual-pixels"));
    image.run(ViewCommand::fit_window_to_image);
    describe(QStringLiteral("Fit Window to Image at 1:1"));
    shoot(window, QStringLiteral("137-window-fit-window-at-actual-pixels"));

    // 138: a short window; the tab gives way to the buttons.
    image.run(ViewCommand::zoom_to_whole_ratio_fit);
    sub->setGeometry(QRect(30, 30, 300, 150));
    settle();
    shoot(window, QStringLiteral("138-window-short"));
    sub->setGeometry(QRect(30, 30, 640, 460));
    image.run(ViewCommand::zoom_to_whole_ratio_fit);
    settle();

    // Layers to copy: a group with an adjustment layer above the image.
    QObject owner;
    const auto step = [&](const QString& what, const std::function<bool()>& start) {
        if (!start()) {
            fail(what + QStringLiteral(" was refused"));
        }
        wait_for([&] { return !session.busy(); }, what);
    };
    const starbench::Process& stretch = process("arcsinh_stretch");
    step(QStringLiteral("the stretch layer"), [&] {
        return session.add_adjustment_layer(&owner, stretch, stretch.default_parameters());
    });
    step(QStringLiteral("the group"), [&] {
        return session.group_layer(&owner, session.document().active_layer(),
                                   QStringLiteral("Stretch"));
    });
    settle();

    // 139: the tab's menu.
    {
        starbench::app::ImageNameTab& tab = image.strip().tab();
        const QPoint inside(tab.width() / 2, 20);
        QContextMenuEvent event(QContextMenuEvent::Mouse, inside, tab.mapToGlobal(inside));
        QApplication::sendEvent(&tab, &event);
        settle();
        auto* menu = image.findChild<QMenu*>(QStringLiteral("image_name_menu"));
        if (menu == nullptr) {
            fail(QStringLiteral("no menu of the name tab"));
        }
        shoot_with(window, *menu, window.mapFromGlobal(menu->pos()),
                   QStringLiteral("139-window-tab-menu"));
        menu->close();
        settle();
    }

    // 140: a copy made by dragging the tab onto the empty workspace, beside its source.
    const double before = resident_mib();
    const QPoint drop(std::min(area.width() - 200, 700), 60);
    const auto start = Clock::now();
    ImageWindow::set_drag_runner([&](QDrag& drag) {
        starbench::app::ProcessIconLayer& layer = window.process_icons().layer();
        const QPoint at = layer.mapFrom(&viewport, drop);
        QDragEnterEvent enter(at, Qt::CopyAction, drag.mimeData(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&layer, &enter);
        QDropEvent dropped(QPointF(at), Qt::CopyAction, drag.mimeData(), Qt::LeftButton,
                           Qt::NoModifier);
        QApplication::sendEvent(&layer, &dropped);
        return dropped.isAccepted() ? Qt::CopyAction : Qt::IgnoreAction;
    });
    image.start_drag(QPoint(4, 20));
    ImageWindow::set_drag_runner({});
    const double copied = milliseconds_since(start);
    if (window.image_windows().size() != 2) {
        fail(QStringLiteral("the drop made no copy"));
    }
    ImageWindow& copy = *window.image_windows().back();
    PaintCounter counter(copy.view());
    wait_for([&] { return counter.paints > 0; }, QStringLiteral("the copy's first paint"));
    const double shown = milliseconds_since(start);
    settle();
    say(QStringLiteral("copy of %1 (%2 x %3, %4 layers): made in %5 ms, first shown after %6 ms; "
                       "resident memory %7 -> %8 MiB")
            .arg(session.name())
            .arg(session.document().width())
            .arg(session.document().height())
            .arg(session.document().layer_count())
            .arg(copied, 0, 'f', 1)
            .arg(shown, 0, 'f', 0)
            .arg(before, 0, 'f', 0)
            .arg(resident_mib(), 0, 'f', 0));
    shoot(window, QStringLiteral("140-window-copy-beside-source"));

    // 141: renaming the source to the copy's name: refused, with the reason next to the field.
    window.activate(&image);
    settle();
    image.start_rename();
    QLineEdit* field = image.rename_field();
    if (field == nullptr) {
        fail(QStringLiteral("no field to rename the image"));
    }
    shoot(window, QStringLiteral("141-window-renaming"));
    field->setText(copy.session().name());
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(field, &enter);
    settle();
    shoot(window, QStringLiteral("142-window-rename-refused"));
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(field, &escape);
    settle();
    // A name of its own, with a file name in the tab's tip.
    if (!window.rename_image(&image, QStringLiteral("M106 before the stretch")).isEmpty()) {
        fail(QStringLiteral("renaming was refused"));
    }
    shoot(window, QStringLiteral("143-window-renamed"));

    // 144: the copy minimised, with the picture of its image below its bar, moved from the
    // bottom right corner up to the right edge; and magnified.
    if (QMdiSubWindow* copy_sub = copy.sub_window()) {
        const auto minimising = Clock::now();
        copy_sub->showMinimized();
        settle();
        starbench::app::ImageThumbnail* thumbnail = copy.thumbnail();
        if (thumbnail == nullptr) {
            fail(QStringLiteral("the minimised copy has no picture"));
        }
        wait_for([&] { return thumbnail->up_to_date(); }, QStringLiteral("the copy's picture"));
        const double first_picture = milliseconds_since(minimising);
        // The copy's stretch layer hidden: the picture follows, and shows the linear image with
        // the display stretch, beside the stretched source.
        starbench::app::ImageSession& copy_session = copy.session();
        for (const starbench::LayerId id : copy_session.document().layer_ids()) {
            if (copy_session.document().layer(id).kind() == starbench::LayerKind::adjustment) {
                if (!copy_session.set_layer_visible(&owner, id, false)) {
                    fail(QStringLiteral("hiding the copy's stretch layer was refused"));
                }
                wait_for([&] { return !copy_session.busy(); },
                         QStringLiteral("hiding the stretch layer"));
            }
        }
        const auto hiding = Clock::now();
        settle();
        wait_for([&] { return thumbnail->up_to_date(); }, QStringLiteral("the copy's picture"));
        const double second_picture = milliseconds_since(hiding);
        auto* minimised = window.findChild<starbench::app::MinimisedWindows*>();
        if (minimised == nullptr) {
            fail(QStringLiteral("minimised windows stay where the workspace puts them"));
        }
        minimised->move_to(*copy_sub, QPoint(area.width() - copy_sub->width() - 16,
                                             area.height() / 3 - copy_sub->height() / 2));
        settle();
        say(QStringLiteral("minimised copy: %1 x %2 at %3, %4; picture %5 x %6; %7; first "
                           "picture after %8 ms, after the layer was hidden %9 ms more; %10 "
                           "pictures converted")
                .arg(copy_sub->width())
                .arg(copy_sub->height())
                .arg(copy_sub->x())
                .arg(copy_sub->y())
                .arg(thumbnail->picture_size().width())
                .arg(thumbnail->picture_size().height())
                .arg(copy.info_text())
                .arg(first_picture, 0, 'f', 1)
                .arg(second_picture, 0, 'f', 1)
                .arg(thumbnail->conversions()));
        shoot(window, QStringLiteral("144-window-minimised"));
        const auto magnified = [&](const QString& name) {
            const QImage grabbed = copy_sub->grab().toImage();
            save(grabbed.scaled(grabbed.size() * 2, Qt::IgnoreAspectRatio, Qt::FastTransformation),
                 name);
        };
        magnified(QStringLiteral("145-window-minimised-magnified"));

        // 146: the pointer on the button of the bar that switches the picture (magnified); 147
        // and 148: the picture switched off by it, the window its bar alone (also magnified).
        QStyleOptionTitleBar bar;
        bar.initFrom(copy_sub);
        bar.subControls = QStyle::SC_All;
        bar.titleBarFlags = copy_sub->windowFlags();
        bar.titleBarState = static_cast<int>(copy_sub->windowState());
        bar.rect = QRect(0, 0, copy_sub->width(), copy_sub->contentsMargins().top());
        const QPoint button =
            copy_sub->style()
                ->subControlRect(QStyle::CC_TitleBar, &bar,
                                 starbench::app::MinimisedWindows::face_button, copy_sub)
                .center();
        const auto mouse = [&](QEvent::Type type, Qt::MouseButton pressed, Qt::MouseButtons held) {
            QMouseEvent event(type, QPointF(button), QPointF(copy_sub->mapToGlobal(button)),
                              pressed, held, Qt::NoModifier);
            QApplication::sendEvent(copy_sub, &event);
        };
        // The window shows the part of its bar under the pointer once it has settled after
        // being resized.
        const auto fill = [&] {
            return copy_sub->grab().toImage().pixelColor(button.x() - 9, button.y());
        };
        const QColor rest = fill();
        wait_for(
            [&] {
                mouse(QEvent::MouseMove, Qt::NoButton, Qt::NoButton);
                return fill() != rest;
            },
            QStringLiteral("the button under the pointer"));
        magnified(QStringLiteral("146-window-minimised-button-magnified"));
        mouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
        settle();
        if (minimised->face_shown(*copy_sub) || thumbnail->isVisible()) {
            fail(QStringLiteral("the button did not switch the picture off"));
        }
        say(QStringLiteral("minimised copy without its picture: %1 x %2 at %3, %4")
                .arg(copy_sub->width())
                .arg(copy_sub->height())
                .arg(copy_sub->x())
                .arg(copy_sub->y()));
        shoot(window, QStringLiteral("147-window-minimised-without-picture"));
        magnified(QStringLiteral("148-window-minimised-without-picture-magnified"));
        // On again, for the next run of the tour with the same settings.
        mouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
        settle();
    }

    // 157: the bar of a floating process window with the buttons that minimise and close it
    // (magnified); 149: the window floating above the main window over the image, with its
    // preview, drawn over the main window where the system would show it; 159: the same window
    // minimised onto the workspace, in front of the image.
    {
        window.activate(&image);
        settle();
        ProcessWindow* midtone = window.open_process_window(process("midtone_stretch"));
        settle();
        starbench::app::FloatingProcessWindow* floating = window.floating_window_of(midtone);
        if (floating == nullptr) {
            fail(QStringLiteral("the process window did not float"));
        }
        floating->move_frame(viewport.mapToGlobal(QPoint(area.width() / 2, 40)));
        settle();
        const QImage bar =
            floating->grab(QRect(0, 0, floating->width(), floating->bar_height())).toImage();
        save(bar.scaled(bar.size() * 3, Qt::IgnoreAspectRatio, Qt::FastTransformation),
             QStringLiteral("157-window-process-bar-magnified"));
        midtone->set_preview(true);
        wait_for([&] { return session.shown().preview_result; }, QStringLiteral("the preview"));
        settle();
        say(QStringLiteral("floating process window: %1 x %2 at %3, %4 of the main window")
                .arg(floating->width())
                .arg(floating->height())
                .arg(window.mapFromGlobal(floating->frame().topLeft()).x())
                .arg(window.mapFromGlobal(floating->frame().topLeft()).y()));
        shoot(window, QStringLiteral("149-window-process-floating"));
        QMdiSubWindow* minimised = window.minimise_process_window(midtone);
        settle();
        if (minimised == nullptr || !minimised->isMinimized()) {
            fail(QStringLiteral("the process window was not minimised onto the workspace"));
        }
        say(QStringLiteral("minimised process window: %1 x %2 at %3, %4")
                .arg(minimised->width())
                .arg(minimised->height())
                .arg(minimised->x())
                .arg(minimised->y()));
        shoot(window, QStringLiteral("159-window-process-minimised"));
        // Closed, for the next run of the tour with the same settings.
        minimised->close();
        settle();
    }
}

void Tour::groups(MainWindow& window, ImageWindow& image) {
    using starbench::app::SelectionTool;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ImageView& view = image.view();
    starbench::app::LayersPanel& panel = window.layers_panel();
    const starbench::app::LayersModel& model = panel.model();
    starbench::app::SelectionTools& tools = window.selection_menu().tools();
    starbench::app::PaintTools& paint = tools.paint_tools();
    window.activate(&image);
    view.zoom_to_fit();
    QObject owner;
    const auto step = [&](const QString& what, const std::function<bool()>& start) {
        if (!start()) {
            fail(what + QStringLiteral(" was refused"));
        }
        wait_for([&] { return !session.busy(); }, what);
    };
    const auto choose = [&](starbench::LayerId layer, bool mask) {
        if (!session.set_active_layer(&owner, layer, mask)) {
            fail(QStringLiteral("choosing a layer was refused"));
        }
    };
    const double width = static_cast<double>(session.document().width());
    const double height = static_cast<double>(session.document().height());

    // A stretch as an adjustment layer, and above it a group with two adjustment layers: an
    // S-curve and more saturation.
    step(QStringLiteral("the stretch layer"), [&] {
        return session.add_adjustment_layer(&owner, process("auto_stretch"),
                                            process("auto_stretch").default_parameters());
    });
    const starbench::LayerId stretch = session.document().active_layer();
    starbench::ParameterSet curve = process("curves").default_parameters();
    curve.set_from_text("points", "0,0; 0.25,0.16; 0.75,0.88; 1,1");
    step(QStringLiteral("the curves layer"),
         [&] { return session.add_adjustment_layer(&owner, process("curves"), curve); });
    const starbench::LayerId curves = session.document().active_layer();
    step(QStringLiteral("the saturation layer"), [&] {
        return session.add_adjustment_layer(&owner, process("saturation"),
                                            process("saturation").default_parameters());
    });
    const starbench::LayerId saturation = session.document().active_layer();
    step(QStringLiteral("grouping"), [&] {
        return session.group_layer(&owner, curves, QStringLiteral("Contrast and colour"));
    });
    const starbench::LayerId group = session.document().active_layer();
    step(QStringLiteral("moving into the group"),
         [&] { return session.move_layer(&owner, saturation, group, 1); });
    choose(group, false);
    const auto group_row = [&] { return model.row_of(group); };

    // 120. The group with its two adjustment layers listed below it, indented.
    shoot(window, QStringLiteral("120-group-expanded"));
    // 121. Folded away: only the view changes.
    panel.set_row_expanded(group_row(), false);
    shoot(window, QStringLiteral("121-group-collapsed"));
    panel.set_row_expanded(group_row(), true);
    // 122. Hidden: the image shows the stretch alone, the group's layers are dimmed.
    step(QStringLiteral("hiding the group"),
         [&] { return session.set_layer_visible(&owner, group, false); });
    shoot(window, QStringLiteral("122-group-hidden"));
    step(QStringLiteral("showing the group"),
         [&] { return session.set_layer_visible(&owner, group, true); });
    // 123. At half opacity: half of what the group's layers do.
    step(QStringLiteral("the opacity"),
         [&] { return session.set_layer_opacity(&owner, group, 0.5); });
    shoot(window, QStringLiteral("123-group-half-opacity"));
    step(QStringLiteral("full opacity"),
         [&] { return session.set_layer_opacity(&owner, group, 1.0); });

    // 124. A mask painted on the group with the brush: black keeps the group's layers off the
    // left of the image.
    step(QStringLiteral("the group's mask"),
         [&] { return session.add_layer_mask(&owner, group, false); });
    choose(group, true);
    tools.action(SelectionTool::brush)->trigger();
    paint.set_grey(0.0);
    paint.set_brush(starbench::Brush{
        .diameter = std::round(width / 5.0), .hardness = 0.2, .opacity = 1.0, .flow = 1.0});
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
        const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, at, view.mapToGlobal(at), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&view, &event);
    };
    const auto at = [&](QPointF image_point) { return view.widget_point_of(image_point); };
    const std::vector<QPointF> down{QPointF(width * 0.12, height * 0.05),
                                    QPointF(width * 0.14, height * 0.5),
                                    QPointF(width * 0.12, height * 0.95)};
    mouse(QEvent::MouseButtonPress, at(down.front()), Qt::LeftButton);
    for (std::size_t i = 1; i < down.size(); ++i) {
        mouse(QEvent::MouseMove, at(down[i]), Qt::LeftButton);
    }
    mouse(QEvent::MouseButtonRelease, at(down.back()), Qt::NoButton);
    wait_for([&] { return !session.busy(); }, QStringLiteral("the mask stroke"));
    tools.action(SelectionTool::pointer)->trigger();
    shoot(window, QStringLiteral("124-group-painted-mask"));

    // 125 and 126. A drag in progress: the stretch layer over the group's row (a frame: into the
    // group) and between the group's layers (a line at their indentation).
    choose(stretch, false);
    settle();
    QMimeData mime;
    mime.setData(QString::fromLatin1(starbench::app::LayerList::mime_type),
                 QByteArray::number(static_cast<qulonglong>(stretch)));
    QWidget* viewport = panel.list()->viewport();
    const QRect group_rect = panel.list()->visualRect(model.index(group_row()));
    QDragEnterEvent enter(group_rect.center(), Qt::MoveAction, &mime, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(viewport, &enter);
    QDragMoveEvent over(group_rect.center(), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &over);
    shoot(window, QStringLiteral("125-drag-into-group"));
    const QRect inside = panel.list()->visualRect(model.index(model.row_of(curves)));
    const QPoint between = inside.topLeft() + QPoint(inside.width() / 2, 3);
    QDragMoveEvent move(between, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &move);
    shoot(window, QStringLiteral("126-drag-between-group-layers"));
    QDragLeaveEvent leave;
    QApplication::sendEvent(viewport, &leave);

    // 127. The Layer menu with the group entries, the group active.
    choose(group, false);
    shoot_menu(window, *window.layer_menu(), QStringLiteral("127-layer-menu-groups"));
    // 128. The context menu of the group's row.
    const std::unique_ptr<QMenu> menu = panel.context_menu(group_row());
    const QRect rect = panel.list()->visualRect(model.index(group_row()));
    const QPoint corner = panel.list()->viewport()->mapTo(&window, rect.center());
    menu->adjustSize();
    shoot_with(window, *menu,
               QPoint(std::min(corner.x(), window.width() - menu->width() - 4),
                      std::min(corner.y(), window.height() - menu->height() - 4)),
               QStringLiteral("128-group-context-menu"));
    // 129. The brush on the group itself is refused, with the reason in the hint line.
    tools.action(SelectionTool::brush)->trigger();
    mouse(QEvent::MouseMove, at(QPointF(width * 0.6, height * 0.4)), Qt::NoButton);
    shoot(window, QStringLiteral("129-brush-refused-on-group"));
    say(QStringLiteral("brush strip on the group: ") + tools.hint());
    tools.action(SelectionTool::pointer)->trigger();
    say(QStringLiteral("history: ") +
        QString::number(static_cast<qulonglong>(session.document().history().size())) +
        QStringLiteral(" steps"));
}

void Tour::layers(MainWindow& window, ImageWindow& image) {
    starbench::app::ImageSession& session = image.session();
    starbench::app::LayersPanel& panel = window.layers_panel();
    starbench::app::LayerActions& actions = panel.actions();
    window.activate(&image);
    image.view().zoom_to_fit();
    QObject owner;
    const auto step = [&](const QString& what, const std::function<bool()>& start) {
        if (!start()) {
            fail(what + QStringLiteral(" was refused"));
        }
        wait_for([&] { return !session.busy(); }, what);
    };
    const starbench::LayerId base = session.document().active_layer();

    // A stretch as an adjustment layer, so that the linear image below stays as it is.
    step(QStringLiteral("the stretch layer"), [&] {
        return session.add_adjustment_layer(&owner, process("auto_stretch"),
                                            process("auto_stretch").default_parameters());
    });
    const starbench::LayerId stretch = session.document().active_layer();
    // A copy of the image below the stretch, masked to its bright parts, a little transparent.
    session.set_active_layer(&owner, base);
    step(QStringLiteral("the copy"), [&] { return session.duplicate_layer(&owner, base); });
    const starbench::LayerId copy = session.document().active_layer();
    step(QStringLiteral("renaming"),
         [&] { return session.rename_layer(&owner, copy, QStringLiteral("Bright parts")); });
    starbench::ParameterSet bright = process("brightness_selection").default_parameters();
    step(QStringLiteral("the brightness selection"), [&] {
        return session.apply(&owner, process("brightness_selection"), bright,
                             starbench::app::ComputeDevices::cpu());
    });
    step(QStringLiteral("the mask"), [&] { return session.add_layer_mask(&owner, copy, true); });
    step(QStringLiteral("the opacity"),
         [&] { return session.set_layer_opacity(&owner, copy, 0.8); });
    // A hidden copy of the composite above it. (A black layer here would leave the stretch above
    // nothing to measure: Auto Stretch refuses an image without a background.)
    step(QStringLiteral("the composite layer"),
         [&] { return session.add_pixel_layer(&owner, true); });
    step(QStringLiteral("hiding"), [&] {
        return session.set_layer_visible(&owner, session.document().active_layer(), false);
    });
    // Curves on top, as the Layer menu makes it: its window opens bound to the new layer.
    session.set_active_layer(&owner, stretch);
    QAction* curves =
        actions.adjustment_menu()->findChild<QAction*>(QStringLiteral("adjustment_curves"));
    if (curves == nullptr) {
        fail(QStringLiteral("Curves is not offered as an adjustment layer"));
    }
    const auto windows = window.process_windows().size();
    curves->trigger();
    wait_for([&] { return !session.busy() && window.process_windows().size() > windows; },
             QStringLiteral("the curves layer and its window"));
    ProcessWindow* curves_window = window.process_windows().back();
    starbench::ParameterSet curve = process("curves").default_parameters();
    curve.set_from_text("points", "0,0; 0.25,0.18; 0.75,0.86; 1,1");
    curves_window->form().set_parameters(curve);
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the curves preview"));

    // 73. The adjustment layer's window: no apply button, the change shown at once, and the
    // offer to flatten the layer into the pixels.
    shoot(window, QStringLiteral("73-adjustment-window-preview"));
    // The change is stored once it has settled; a second change of the same run continues the
    // run's step.
    const auto stored = [&](const QString& what) {
        curves_window->settle();
        wait_for([&] { return !session.busy() && !curves_window->change_pending(); }, what);
    };
    stored(QStringLiteral("storing the curve"));
    curve.set_from_text("points", "0,0; 0.25,0.2; 0.75,0.88; 1,1");
    curves_window->form().set_parameters(curve);
    stored(QStringLiteral("storing the curve again"));
    settle();
    // 76. The history after the editing run: one step for both changes.
    shoot(window, QStringLiteral("76-history-after-editing-run"));
    frame_of(curves_window)->close();
    settle();

    // 70. The panel with the layers: adjustment layers, a masked layer, a hidden one.
    panel.choose_row(panel.model().row_of(copy));
    shoot(window, QStringLiteral("70-layers-panel"));
    // 71. The Layer menu.
    shoot_menu(window, *window.layer_menu(), QStringLiteral("71-layer-menu"));
    // 72. The context menu of a row.
    const int row = panel.model().row_of(copy);
    const std::unique_ptr<QMenu> menu = panel.context_menu(row);
    const QRect rect = panel.list()->visualRect(panel.model().index(row));
    const QPoint corner = panel.list()->viewport()->mapTo(&window, rect.center());
    menu->adjustSize();
    // Where the menu would open, kept inside the window as on a screen.
    shoot_with(window, *menu,
               QPoint(std::min(corner.x(), window.width() - menu->width() - 4),
                      std::min(corner.y(), window.height() - menu->height() - 4)),
               QStringLiteral("72-layers-context-menu"));
    // 74. The stretch layer opened again by a double-click, with its stored parameters; the
    // image shows the layer itself until a setting changes.
    panel.open_row(panel.model().row_of(stretch));
    settle();
    shoot(window, QStringLiteral("74-adjustment-reopened"));
    // 75. The mask as the target: the process windows and the image window say so.
    ProcessWindow* blur = window.open_process_window(process("gaussian_blur"));
    session.set_active_layer(&owner, copy, true);
    settle();
    shoot(window, QStringLiteral("75-mask-as-target"));
    frame_of(blur)->close();
    settle();

    // 77 and 78. Before and after flattening the curves layer from its window: it acts on the
    // stretch, the masked copy and the image, which become one layer; the image looks the same.
    for (ProcessWindow* process_window : window.process_windows()) {
        frame_of(process_window)->close();
    }
    settle();
    const starbench::LayerId curves_layer =
        session.document().layer_at(session.document().layer_count() - 1).id();
    ProcessWindow* flattening = window.open_adjustment_window(session, curves_layer);
    if (flattening == nullptr) {
        fail(QStringLiteral("the curves window did not open again"));
    }
    if (const auto* editor = flattening->findChild<starbench::app::CurveEditor*>()) {
        wait_for([&] { return !editor->histogram_pending(); }, QStringLiteral("the histogram"));
    }
    settle();
    shoot(window, QStringLiteral("77-before-flattening"));
    const auto steps = session.document().history().size();
    flattening->flatten_button()->click();
    wait_for([&] { return !session.busy() && session.document().history().size() > steps; },
             QStringLiteral("flattening"));
    settle();
    shoot(window, QStringLiteral("78-after-flattening"));
}

void Tour::previews(MainWindow& window, ImageWindow& image) {
    using starbench::GpuAccuracy;
    starbench::app::ImageSession& session = image.session();
    starbench::app::ComputeDevices& devices = window.devices();
    const std::optional<std::size_t> gpu = devices.devices().automatic_choice;

    // The computation of one preview update, as ImageSession runs it, on this thread; the first
    // of six runs is left out (it opens the device and compiles the kernels).
    struct Case {
        const char* identifier;
        std::vector<std::pair<const char*, const char*>> settings;
    };
    const std::vector<Case> cases{
        {"colour_balance", {{"red", "1.1"}, {"blue", "0.9"}}},
        {"curves", {{"points", "0,0; 0.25,0.18; 0.75,0.82; 1,1"}}},
        {"neutral_background", {}},
        {"gaussian_blur", {}},
        {"gaussian_blur", {{"radius", "20"}}},
        {"unsharp_mask", {}},
        {"wavelet_noise_reduction", {}},
        {"wavelet_noise_reduction", {{"scales", "6"}}},
        {"wavelet_sharpening", {}},
    };
    for (const Case& item : cases) {
        const starbench::Process& previewed = process(item.identifier);
        starbench::ParameterSet parameters = previewed.default_parameters();
        QStringList described;
        for (const auto& [name, value] : item.settings) {
            parameters.set_from_text(name, value);
            described.append(
                QStringLiteral("%1=%2").arg(QString::fromUtf8(name), QString::fromUtf8(value)));
        }
        const auto time = [&](std::optional<std::size_t> index, GpuAccuracy accuracy) {
            std::vector<double> times;
            for (int run = 0; run < 6; ++run) {
                starbench::Document document(session.document());
                const auto start = Clock::now();
                (void)starbench::app::apply_to_document(
                    document, previewed, parameters, index, *devices.pool(), nullptr, {},
                    starbench::SelectionCombination::replace, {}, accuracy);
                if (run > 0) {
                    times.push_back(milliseconds_since(start));
                }
            }
            return describe(times);
        };
        const QString none = QStringLiteral("none");
        say(QStringLiteral("preview update of %1 %2 on %3: CPU %4; GPU reference %5; GPU fast %6")
                .arg(QString::fromUtf8(item.identifier), described.join(QLatin1Char(' ')),
                     session.name(), time(std::nullopt, GpuAccuracy::reference),
                     gpu && previewed.declaration().gpu ? time(gpu, GpuAccuracy::reference) : none,
                     gpu ? time(gpu, GpuAccuracy::fast) : none));
    }

    // 60. The noise reduction previewed with the fast variant while the CPU is chosen (the
    // filters preview on the GPU device of the automatic choice), and the time from a change of
    // its strength to the shown result.
    devices.choose(std::nullopt);
    image.view().zoom_to_fit();
    ProcessWindow* noise = window.open_process_window(process("wavelet_noise_reduction"));
    noise->set_preview(true);
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the first preview"));
    PaintCounter counter(image.view());
    std::vector<double> latencies;
    for (int run = 0; run < 8; ++run) {
        starbench::ParameterSet parameters = noise->form().parameters();
        parameters.set("strength", 1.0 + 0.25 * static_cast<double>(run % 4));
        const auto old_image = session.shown().image;
        const int paints = counter.paints;
        const auto start = Clock::now();
        noise->form().set_parameters(parameters);
        wait_for(
            [&] {
                const auto shown = session.shown();
                return shown.preview_result && shown.image != old_image &&
                       !session.preview_busy() && counter.paints > paints;
            },
            QStringLiteral("a preview result"));
        latencies.push_back(milliseconds_since(start));
    }
    say(QStringLiteral("preview latency, change to view, wavelet_noise_reduction on %1, CPU "
                       "chosen (fast variant on %2): %3")
            .arg(session.name(),
                 gpu ? devices.name(*gpu) : QStringLiteral("no GPU device, the CPU"),
                 describe(latencies)));
    shoot(window, QStringLiteral("60-fast-preview-noise-reduction"));
    const auto& pixels = *session.image();
    image.view().zoom_actual_pixels();
    image.view().center_on(QPointF(static_cast<double>(pixels.width()) * 0.5,
                                   static_cast<double>(pixels.height()) * 0.5));
    settle();
    shoot(window, QStringLiteral("61-fast-preview-noise-reduction-actual-pixels"));
    noise->set_preview(false);
    wait_for([&] { return !session.shown().preview; }, QStringLiteral("the original"));
    shoot(window, QStringLiteral("62-without-preview-actual-pixels"));
    frame_of(noise)->close();
    settle();
}

void Tour::tools_and_icons(MainWindow& window, ImageWindow& image) {
    using starbench::app::ProcessIcons;
    starbench::app::ToolPanel& panel = window.tool_panel();
    starbench::app::ProcessIconWorkspace& workspace = window.process_icons();
    ProcessIcons& icons = workspace.icons();
    starbench::app::ProcessIconLayer& layer = workspace.layer();
    QMdiSubWindow* image_sub = sub_window(&image);
    const QSize area = window.workspace().viewport()->size();
    image_sub->setGeometry(8, 8, area.width() * 2 / 3, area.height() - 16);
    window.activate(&image);
    image.view().zoom_to_fit();

    // 20. Searching the tool panel; with the keyboard in the search field, the status line shows
    // the summary of the first match.
    panel.focus_search();
    panel.set_search(QStringLiteral("stretch"));
    shoot(window, QStringLiteral("20-tool-panel-search"));
    panel.set_search(QString());

    // 20. The list with the commands on channels in their group, Combine Channels current with
    // the keyboard in the list: the status line shows its summary.
    for (QTreeWidgetItemIterator it(panel.tree()); *it != nullptr; ++it) {
        if ((*it)->parent() != nullptr && (*it)->parent()->text(0) == QStringLiteral("Channels")) {
            panel.tree()->setCurrentItem(*it);
            panel.tree()->scrollToItem(*it);
            break;
        }
    }
    panel.tree()->setFocus(Qt::OtherFocusReason);
    shoot(window, QStringLiteral("20-tool-panel-channels"));
    panel.tree()->setCurrentItem(nullptr);

    // 21. The tool panel folded.
    panel.set_expanded(false);
    shoot(window, QStringLiteral("21-tool-panel-folded"));
    say(QStringLiteral("workspace with the tool panel folded: %1 pixels wide")
            .arg(window.workspace().width()));
    panel.set_expanded(true);
    settle();

    // 22. A process window with "Keep as Icon".
    ProcessWindow* midtone = window.open_process_window(process("midtone_stretch"));
    midtone->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.15);
    hover(midtone->findChild<QWidget*>(QStringLiteral("keep_as_icon")));
    shoot(window, QStringLiteral("22-keep-as-icon"));
    const auto gentle = workspace.keep(*midtone);
    icons.rename(gentle, QStringLiteral("Gentle stretch"));
    frame_of(midtone)->close();
    settle();

    // 23. Icons on the workspace, kept and dragged from the tool panel, one selected.
    starbench::ParameterSet gradient = process("gradient_removal").default_parameters();
    gradient.set("degree", std::int64_t{3});
    const auto flatten =
        window.add_process_icon(process("gradient_removal"), gradient, QStringLiteral("Flatten"));
    const auto neutral = window.add_process_icon(
        process("neutral_background"), process("neutral_background").default_parameters());
    starbench::ParameterSet balance = process("colour_balance").default_parameters();
    balance.set("red", 1.08);
    balance.set("blue", 0.94);
    const auto warm =
        window.add_process_icon(process("colour_balance"), balance, QStringLiteral("Warmer"));
    QMimeData from_panel;
    from_panel.setData(QString::fromLatin1(starbench::app::process_mime_type), "auto_stretch");
    const QRect warm_tile = icons.shown_rect(*icons.find(warm));
    layer.drop(from_panel, QPoint(warm_tile.center().x(), warm_tile.top() - 40), false);
    const auto automatic = icons.entries().back().id;
    const std::vector<ProcessIcons::Id> one{flatten};
    icons.set_selection(one);
    layer.setFocus();
    layer.set_current(flatten);
    shoot(window, QStringLiteral("23-icons"));

    // 24. An icon being renamed.
    layer.start_rename(neutral);
    if (QLineEdit* field = layer.rename_field()) {
        field->setText(QStringLiteral("Grey sky"));
    }
    shoot(window, QStringLiteral("24-icon-rename"));
    if (QLineEdit* field = layer.rename_field()) {
        emit field->editingFinished();
    }
    settle();

    // 25. The tooltip of an icon, drawn in as the menus are.
    {
        const QRect tile = icons.shown_rect(*icons.find(warm));
        say(QStringLiteral("tooltip of an icon:\n") +
            starbench::app::process_icon_description(icons.find(warm)->icon));
        say(QStringLiteral("status line of an icon: ") +
            starbench::app::process_icon_summary(icons.find(warm)->icon));
        QHelpEvent help(QEvent::ToolTip, tile.center(), layer.mapToGlobal(tile.center()));
        QApplication::sendEvent(&layer, &help);
        settle();
        QPixmap shot = grab_all(window);
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->isVisible() && QString::fromLatin1(widget->metaObject()->className()) ==
                                           QStringLiteral("QTipLabel")) {
                // The offscreen screen is smaller than the window and moves the tip into it;
                // drawn where it shows on a real screen: below the pointer, kept inside.
                const QPoint pointer = layer.mapTo(&window, tile.center());
                const QPoint corner(
                    std::min(pointer.x() + 2, window.width() - widget->width() - 4),
                    std::min(pointer.y() + 18, window.height() - widget->height() - 4));
                QPainter painter(&shot);
                painter.drawPixmap(corner, widget->grab());
            }
        }
        save(shot.toImage(), QStringLiteral("25-icon-tooltip"));
        QToolTip::hideText();
        settle();
    }

    // 26. The icons in front of the windows.
    workspace.in_front_action()->trigger();
    shoot(window, QStringLiteral("26-icons-in-front"));
    workspace.in_front_action()->trigger();

    // 27. An icon dropped onto the image is applied as a step.
    const std::size_t before = image.session().document().history_position();
    {
        const std::unique_ptr<QMimeData> dragged(layer.mime_data({automatic}));
        const QPoint point(image_sub->width() / 2, image_sub->height() / 2);
        wait_for([&] { return !image.session().busy(); }, QStringLiteral("a quiet image"));
        // As a drag does: entering sets the target that the move and the drop go to.
        QDragEnterEvent enter(point, Qt::CopyAction, dragged.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(image_sub, &enter);
        QDragMoveEvent move(point, Qt::CopyAction, dragged.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(image_sub, &move);
        QDropEvent drop(QPointF(point), Qt::CopyAction, dragged.get(), Qt::LeftButton,
                        Qt::NoModifier);
        QApplication::sendEvent(image_sub, &drop);
        if (!drop.isAccepted()) {
            fail(QStringLiteral("the image refused the icon"));
        }
        wait_for(
            [&] {
                return image.session().document().history_position() == before + 1 &&
                       !image.session().busy();
            },
            QStringLiteral("the icon's step"));
    }
    shoot(window, QStringLiteral("27-icon-applied"));
    window.undo_action()->trigger();
    wait_for([&] { return !image.session().busy(); }, QStringLiteral("the undo"));

    // 28 and 29. Three icons selected show their order, and their menu offers them in order.
    const std::vector<ProcessIcons::Id> sequence{automatic, warm, flatten};
    icons.set_selection(sequence);
    shoot(window, QStringLiteral("28-sequence-selected"));
    {
        const std::unique_ptr<QMenu> menu(workspace.context_menu(icons.in_reading_order(sequence)));
        const QPoint pointer = icons.shown_rect(*icons.find(flatten)).center();
        menu->popup(layer.mapToGlobal(pointer));
        settle();
        QPixmap shot = grab_all(window);
        {
            // Drawn where it opens on a real screen (the offscreen one is smaller than the
            // window): at the pointer, to its left if it would leave the window.
            const QPoint at = layer.mapTo(&window, pointer);
            const QPoint corner(at.x() + menu->width() <= window.width() ? at.x()
                                                                         : at.x() - menu->width(),
                                std::min(at.y(), window.height() - menu->height()));
            QPainter painter(&shot);
            painter.drawPixmap(corner, menu->grab());
        }
        save(shot.toImage(), QStringLiteral("29-icon-menu"));
        menu->hide();
    }

    // 30. Applied in order, each as a step.
    const auto start = Clock::now();
    bool finished = false;
    QString message;
    const auto connection = QObject::connect(
        &workspace, &starbench::app::ProcessIconWorkspace::run_finished, &window,
        [&](bool success, const QString& text) {
            finished = true;
            message = (success ? QStringLiteral("success: ") : QStringLiteral("failure: ")) + text;
        });
    workspace.apply_to_active(sequence);
    wait_for([&] { return finished; }, QStringLiteral("the sequence"));
    QObject::disconnect(connection);
    say(QStringLiteral("sequence of %1 icons on %2: %3 ms; %4")
            .arg(sequence.size())
            .arg(image.session().name())
            .arg(milliseconds_since(start), 0, 'f', 0)
            .arg(message));
    shoot(window, QStringLiteral("30-sequence-applied"));
    icons.write_store();
}

void Tour::editors(MainWindow& window, ImageWindow& image) {
    using starbench::app::CurveEditor;
    using starbench::app::CurvePlot;
    using starbench::app::ExpressionEditor;
    starbench::app::ImageSession& session = image.session();
    wait_for([&] { return !session.busy(); }, QStringLiteral("a quiet image"));
    for (ProcessWindow* open : window.process_windows()) {
        frame_of(open)->close();
    }
    settle();
    QMdiSubWindow* image_sub = sub_window(&image);
    const QSize area = window.workspace().viewport()->size();
    image_sub->setGeometry(8, 8, area.width() * 3 / 5, area.height() - 16);
    window.activate(&image);
    image.view().zoom_to_fit();

    // 32h. The stretches set on the histogram, on the linear image: Histogram Stretch fitted to
    // the samples and over the whole range, and the Generalised Hyperbolic Stretch, each with
    // its preview and the marker of a pixel of the background.
    {
        using starbench::app::StretchEditor;
        const auto& linear = *session.image();
        const QPoint sky(static_cast<int>(static_cast<double>(linear.width()) * 0.1),
                         static_cast<int>(static_cast<double>(linear.height()) * 0.85));
        const auto open_stretch = [&](const char* identifier) {
            ProcessWindow* stretch = window.open_process_window(process(identifier));
            auto* editor = stretch->findChild<StretchEditor*>();
            if (editor == nullptr) {
                fail(QStringLiteral("the %1 window has no stretch editor")
                         .arg(QString::fromLatin1(identifier)));
            }
            wait_for([&] { return !editor->histogram_pending() && editor->histogram(); },
                     QStringLiteral("the histogram"));
            editor->set_marker_on(true);
            emit image.view().pointer_moved(sky);
            return std::pair{stretch, editor};
        };
        const auto set = [](ProcessWindow* stretch, const char* parameter, double value) {
            stretch->findChild<QDoubleSpinBox*>(QString::fromLatin1(parameter))->setValue(value);
        };
        const auto preview = [&](ProcessWindow* stretch) {
            stretch->set_preview(true);
            wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
                     QStringLiteral("the preview"));
            settle();
        };

        auto [midtone, editor] = open_stretch("midtone_stretch");
        // The black point a little below the peak of the background, the midtone so that the
        // peak becomes 0.2.
        const double peak = editor->peak().value_or(0.01);
        const double black = 0.9 * peak;
        const double x = (peak - black) / (1.0 - black);
        const double target = 0.2;
        set(midtone, "black_point", black);
        set(midtone, "midtone", x * (1.0 - target) / (x + target - 2.0 * target * x));
        preview(midtone);
        editor->plot()->setFocus();
        say(QStringLiteral("midtone stretch window: %1 × %2 pixels, the plot %3 × %4, shown %5 "
                           "to %6; %7")
                .arg(frame_of(midtone)->width())
                .arg(frame_of(midtone)->height())
                .arg(editor->plot()->width())
                .arg(editor->plot()->height())
                .arg(editor->plot()->view_low())
                .arg(editor->plot()->view_high())
                .arg(editor->clipping_label()->text()));
        shoot(window, QStringLiteral("32h1-histogram-stretch"));
        editor->whole_button()->click();
        editor->logarithmic_button()->click();
        settle();
        shoot(window, QStringLiteral("32h2-histogram-stretch-whole-log"));
        midtone->set_preview(false);
        frame_of(midtone)->close();
        settle();

        auto [hyperbolic, ghs] = open_stretch("generalised_hyperbolic_stretch");
        ghs->peak_button()->click();
        set(hyperbolic, "stretch_factor", 9.0);
        set(hyperbolic, "local_intensity", 4.0);
        set(hyperbolic, "highlight_protection", 0.5);
        preview(hyperbolic);
        ghs->plot()->setFocus();
        const auto heights = [&](const QString& what) {
            QWidget* sub = frame_of(hyperbolic);
            say(QStringLiteral("%1: %2 × %3 pixels (at least %4, wanted %5) at %6 in a "
                               "screen room %7 high, the plot %8 × %9")
                    .arg(what)
                    .arg(sub->width())
                    .arg(sub->height())
                    .arg(sub->minimumSizeHint().height())
                    .arg(sub->heightForWidth(sub->width()))
                    .arg(sub->y())
                    .arg(starbench::app::FloatingProcessWindow::available_room(sub->geometry(),
                                                                               nullptr)
                             .height())
                    .arg(ghs->plot()->width())
                    .arg(ghs->plot()->height()));
        };
        heights(QStringLiteral("hyperbolic stretch window as it opens"));
        shoot(window, QStringLiteral("32h3-hyperbolic-stretch"));
        // The symmetry point set by a click on the plot, then the fine adjustment of it, which is
        // a row of the section of the points: a drag of a third of the way, held while the shot
        // is taken.
        hyperbolic->form().fold_section(QStringLiteral("Points"), false);
        settle();
        heights(QStringLiteral("hyperbolic stretch window with the points open"));
        {
            starbench::app::HistogramPlot* plot = ghs->plot();
            const QPointF at(
                plot->to_x(plot->view_low() + 0.3 * (plot->view_high() - plot->view_low())),
                plot->plot_rect().center().y());
            for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent event(type, at, plot->mapToGlobal(at), Qt::LeftButton,
                                  type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                                  Qt::NoModifier);
                QCoreApplication::sendEvent(plot, &event);
            }
            settle();
            say(QStringLiteral("symmetry point after a click: %1")
                    .arg(hyperbolic->form().parameters().real("symmetry_point"), 0, 'g', 9));
            auto* fine = hyperbolic->form().fine_adjustment();
            fine->set_parameter("symmetry_point");
            fine->set_throw_index(3);
            fine->slider()->setSliderDown(true);
            fine->slider()->setValue(330);
            settle();
            say(QStringLiteral("symmetry point during a fine adjustment of ±%1: %2")
                    .arg(fine->throw_amount())
                    .arg(hyperbolic->form().parameters().real("symmetry_point"), 0, 'g', 9));
            shoot(window, QStringLiteral("32h3b-hyperbolic-fine-adjustment"));
            fine->slider()->setSliderDown(false);
            settle();
        }
        // The linear curve: the black point alone, with its clipping.
        {
            auto* curve = hyperbolic->findChild<QComboBox*>(QStringLiteral("curve"));
            curve->setCurrentIndex(curve->findData(QStringLiteral("linear")));
            set(hyperbolic, "black_point", 0.9 * ghs->peak().value_or(0.001));
            preview(hyperbolic);
            heights(QStringLiteral("hyperbolic stretch window, linear curve"));
            say(ghs->clipping_label()->text());
            shoot(window, QStringLiteral("32h3c-hyperbolic-linear"));
            curve->setCurrentIndex(curve->findData(QStringLiteral("arcsinh")));
            preview(hyperbolic);
            shoot(window, QStringLiteral("32h3d-hyperbolic-arcsinh"));
            curve->setCurrentIndex(curve->findData(QStringLiteral("generalised_hyperbolic")));
            settle();
        }
        // Its sections: every one open, then every one folded to its title.
        hyperbolic->form().fold_all_sections(false);
        settle();
        heights(QStringLiteral("hyperbolic stretch window with every section open"));
        shoot(window, QStringLiteral("32h4-hyperbolic-stretch-sections-open"));
        hyperbolic->form().fold_all_sections(true);
        settle();
        heights(QStringLiteral("hyperbolic stretch window with every section folded"));
        shoot(window, QStringLiteral("32h5-hyperbolic-stretch-sections-folded"));
        hyperbolic->set_preview(false);
        frame_of(hyperbolic)->close();
        settle();
    }

    // 32s. A window of a fixed size with sections: the star selection as it opens, Fine tuning
    // folded, and with every section folded to its title.
    {
        ProcessWindow* stars = window.open_process_window(process("star_selection"));
        settle();
        const auto size = [&](const QString& what) {
            say(QStringLiteral("star selection window %1: %2 × %3 pixels")
                    .arg(what)
                    .arg(frame_of(stars)->width())
                    .arg(frame_of(stars)->height()));
        };
        size(QStringLiteral("as it opens"));
        shoot(window, QStringLiteral("32s1-star-selection-sections"));
        stars->form().fold_all_sections(true);
        settle();
        size(QStringLiteral("with every section folded"));
        shoot(window, QStringLiteral("32s2-star-selection-sections-folded"));
        frame_of(stars)->close();
        settle();
    }

    // Curves and pixel math act on a stretched image.
    {
        ProcessWindow* stretch = window.open_process_window(process("auto_stretch"));
        stretch->apply();
        wait_for([&] { return !session.busy(); }, QStringLiteral("the stretch"));
        frame_of(stretch)->close();
        settle();
    }
    const auto& pixels = *session.image();

    // 32. Curves: an S-curve over the histogram of the image, with the marker of the sample under
    // the pointer.
    ProcessWindow* curves = window.open_process_window(process("curves"));
    auto* curve = curves->findChild<CurveEditor*>(QStringLiteral("points"));
    if (curve == nullptr) {
        fail(QStringLiteral("the curves window has no curve editor"));
    }
    curve->examples_button()->menu()->actions().front()->trigger();
    wait_for([&] { return !curve->histogram_pending() && curve->plot()->histogram(); },
             QStringLiteral("the histogram"));
    curve->set_marker_on(true);
    const QPoint star(static_cast<int>(static_cast<double>(pixels.width()) * 0.22),
                      static_cast<int>(static_cast<double>(pixels.height()) * 0.25));
    emit image.view().pointer_moved(star);
    settle();
    // The third point selected from the keyboard: its numbers show in the fields.
    curve->plot()->setFocus();
    for (const auto& [key, modifiers] :
         {std::pair{Qt::Key_Right, Qt::NoModifier}, std::pair{Qt::Key_Right, Qt::ControlModifier},
          std::pair{Qt::Key_Right, Qt::ControlModifier}}) {
        QKeyEvent press(QEvent::KeyPress, key, modifiers);
        QApplication::sendEvent(curve->plot(), &press);
    }
    say(QStringLiteral("curves window: %1 × %2 pixels, the plot %3 × %4")
            .arg(frame_of(curves)->width())
            .arg(frame_of(curves)->height())
            .arg(curve->plot()->width())
            .arg(curve->plot()->height()));
    shoot(window, QStringLiteral("32-curves-histogram"));

    // 33. A point being dragged, the preview following.
    curves->set_preview(true);
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the preview"));
    CurvePlot& plot = *curve->plot();
    const starbench::Point from = curve->editing().points()[1];
    const QPointF start = plot.to_widget(from);
    const QPointF end = plot.to_widget(starbench::Point{from.x, from.y - 0.08});
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
        QMouseEvent event(type, at, plot.mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(&plot, &event);
    };
    mouse(QEvent::MouseButtonPress, start, Qt::LeftButton);
    for (int step = 1; step <= 8; ++step) {
        mouse(QEvent::MouseMove, start + (end - start) * (step / 8.0), Qt::LeftButton);
        settle();
    }
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the preview of the drag"));
    settle();
    shoot(window, QStringLiteral("33-curve-drag"));
    mouse(QEvent::MouseButtonRelease, end, Qt::NoButton);
    curves->set_preview(false);
    settle();
    frame_of(curves)->close();
    settle();

    // 34. Pixel math with a valid expression and its preview.
    ProcessWindow* pixel_math = window.open_process_window(process("pixel_math"));
    auto* expression = pixel_math->findChild<ExpressionEditor*>(QStringLiteral("expression"));
    if (expression == nullptr) {
        fail(QStringLiteral("the pixel math window has no expression editor"));
    }
    const QString valid =
        QStringLiteral("if(v > 0.5,\n   mix(v, sqrt(v), 0.25),\n   v) * 1.05 - 0.002");
    expression->text_edit()->setPlainText(valid);
    expression->flush();
    pixel_math->set_preview(true);
    wait_for([&] { return session.shown().preview_result && !session.preview_busy(); },
             QStringLiteral("the preview of the expression"));
    say(QStringLiteral("pixel math window: %1 × %2 pixels")
            .arg(frame_of(pixel_math)->width())
            .arg(frame_of(pixel_math)->height()));
    shoot(window, QStringLiteral("34-pixel-math"));
    pixel_math->set_preview(false);

    // 35. A mistake, marked where the engine finds it and named in the problem line.
    expression->text_edit()->setPlainText(
        QStringLiteral("if(v > 0.5,\n   mix(v, sqrt(v), 0.25),\n   v) * 1.05 - offset"));
    expression->flush();
    settle();
    say(QStringLiteral("pixel math problem: ") + pixel_math->problem_label()->text());
    shoot(window, QStringLiteral("35-pixel-math-mistake"));

    // 36. The reference open, the expression valid again.
    expression->text_edit()->setPlainText(valid);
    expression->flush();
    expression->show_reference(true);
    settle();
    if (QTreeWidget* tree = expression->reference()) {
        tree->setCurrentItem(tree->topLevelItem(1)->child(2));
    }
    say(QStringLiteral("pixel math window with the reference: %1 × %2 pixels")
            .arg(frame_of(pixel_math)->width())
            .arg(frame_of(pixel_math)->height()));
    shoot(window, QStringLiteral("36-pixel-math-reference"));
    expression->show_reference(false);

    // 37. The history panel with the step of a long expression, its explanation shown.
    pixel_math->apply();
    wait_for([&] { return !session.busy(); }, QStringLiteral("the expression's step"));
    frame_of(pixel_math)->close();
    settle();
    starbench::app::HistoryPanel& panel = window.history_panel();
    QListView* list = panel.list();
    const int row = panel.model().rowCount() - 1;
    const QRect rect = list->visualRect(panel.model().index(row));
    hover(&panel);
    move_pointer(list->viewport(), rect.center());
    shoot(window, QStringLiteral("37-history-long-expression"));
    say(QStringLiteral("status line over the step%1: ")
            .arg(window.status_line().elided() ? QStringLiteral(" (cut, whole in the tooltip)")
                                               : QString()) +
        window.status_line().text());
    leave(&panel);

    // 38. Its context menu, drawn in where it opens.
    bool shot = false;
    QTimer::singleShot(50, &window, [&] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            settle();
            const QPoint at = list->viewport()->mapTo(&window, rect.center());
            const QPoint corner(at.x() + menu->width() <= window.width() ? at.x()
                                                                         : at.x() - menu->width(),
                                std::min(at.y(), window.height() - menu->height()));
            shoot_with(window, *menu, corner, QStringLiteral("38-history-menu"));
            shot = true;
            menu->close();
        }
    });
    emit list->customContextMenuRequested(rect.center());
    if (!shot) {
        fail(QStringLiteral("the context menu of the history panel did not open"));
    }

    // 39. "Keep as Icon": the step's process with its expression, as an icon on the workspace.
    panel.keep_step(row);
    settle();
    say(QStringLiteral("status line after Keep as Icon: ") + window.statusBar()->currentMessage());
    shoot(window, QStringLiteral("39-history-kept-icon"));
    for (int undo = 0; undo < 2; ++undo) {
        window.undo_action()->trigger();
        wait_for([&] { return !session.busy(); }, QStringLiteral("the undo"));
    }
}

void Tour::run_editors(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    ImageWindow* rgb = open(window, rgb_, false);
    rgb->view().set_display_stretch(true);
    editors(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
}

void Tour::restored_icons(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    MainWindow window(*QThreadPool::globalInstance(), settings_);
    window.resize(size);
    window.show();
    settle();
    window.process_icons().use_store_file(icon_store());
    say(QStringLiteral("icons restored in a new window: %1")
            .arg(window.process_icons().icons().size()));
    shoot(window, QStringLiteral("31-icons-restored"));
}

void Tour::run_icons(QSize size) {
    prefix_ = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QThreadPool& pool = *QThreadPool::globalInstance();
    MainWindow window(pool, settings_);
    window.set_confirm_discard(false);
    window.resize(size);
    window.show();
    settle();
    QFile::remove(icon_store());
    window.process_icons().use_store_file(icon_store());
    say(QStringLiteral("workspace at %1 × %2 with the tool panel and the history panel unfolded: "
                       "%3 × %4 pixels")
            .arg(size.width())
            .arg(size.height())
            .arg(window.workspace().width())
            .arg(window.workspace().height()));
    ImageWindow* rgb = open(window, rgb_, false);
    rgb->view().set_display_stretch(true);
    tools_and_icons(window, *rgb);
    window.close_image_window(rgb);
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
}

/// The MCP part of the tour: the settings dialog with the server running, and the window while
/// an assistant opens an image, stretches it and looks at it.
void mcp_tour(const QString& directory, const QString& rgb, Settings& settings) {
    using starbench::app::McpHeaders;
    using starbench::app::McpReply;
    // The tool bars as in the pictures before the labelled buttons.
    MainToolBar::store_choice(settings.store(), false);
    QThreadPool pool;
    MainWindow window(pool, settings);
    window.resize(1366, 768);
    window.show();
    settle();
    starbench::app::McpServer& server = window.mcp_server();
    if (!server.switch_on_for_this_run(0)) {
        fail(QStringLiteral("the MCP server does not start: ") + server.problem());
    }
    say(QStringLiteral("MCP server at ") + server.url());

    // A request as a client sends it, answered by the protocol core of the running server.
    int next_id = 0;
    const auto call = [&](const QString& tool, const QJsonObject& arguments) {
        const QJsonObject meta{
            {QStringLiteral("io.modelcontextprotocol/protocolVersion"),
             QString::fromLatin1(starbench::app::mcp_current_version)},
            {QStringLiteral("io.modelcontextprotocol/clientCapabilities"), QJsonObject{}},
            {QStringLiteral("io.modelcontextprotocol/clientInfo"),
             QJsonObject{{QStringLiteral("name"), QStringLiteral("example-assistant")},
                         {QStringLiteral("version"), QStringLiteral("1.0")}}}};
        const QJsonObject message{
            {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
            {QStringLiteral("id"), ++next_id},
            {QStringLiteral("method"), QStringLiteral("tools/call")},
            {QStringLiteral("params"), QJsonObject{{QStringLiteral("name"), tool},
                                                   {QStringLiteral("arguments"), arguments},
                                                   {QStringLiteral("_meta"), meta}}}};
        const McpHeaders headers{{"mcp-protocol-version", starbench::app::mcp_current_version},
                                 {"mcp-method", "tools/call"},
                                 {"mcp-name", tool.toLatin1()}};
        auto reply = std::make_shared<std::optional<McpReply>>();
        const auto start = Clock::now();
        server.protocol().post(headers, QJsonDocument(message).toJson(QJsonDocument::Compact),
                               [reply](McpReply answer) { *reply = std::move(answer); });
        wait_for([&] { return reply->has_value(); }, tool);
        const QJsonObject result = QJsonDocument::fromJson((*reply)->body)
                                       .object()
                                       .value(QStringLiteral("result"))
                                       .toObject();
        if (result.value(QStringLiteral("isError")).toBool()) {
            fail(tool + QStringLiteral(": ") +
                 result.value(QStringLiteral("content"))
                     .toArray()
                     .first()
                     .toObject()
                     .value(QStringLiteral("text"))
                     .toString());
        }
        say(QStringLiteral("MCP %1: %2 ms").arg(tool).arg(milliseconds_since(start), 0, 'f', 0));
        return result.value(QStringLiteral("structuredContent")).toObject();
    };

    // 1. The settings dialog with the server's part.
    SettingsDialog* dialog = window.open_settings();
    settle();
    QPixmap shot = grab_all(window);
    {
        QPainter painter(&shot);
        painter.drawPixmap(window.mapFromGlobal(dialog->frameGeometry().topLeft()), dialog->grab());
    }
    dialog->reject();
    settle();
    const QString settings_path = QDir(directory).filePath(QStringLiteral("mcp-1-settings.png"));
    if (!shot.toImage().save(settings_path)) {
        fail(QStringLiteral("cannot write ") + settings_path);
    }
    say(QStringLiteral("screenshot ") + settings_path);

    // 2. An assistant at work: the status bar says it is connected, the console shows its calls.
    const int id = call(QStringLiteral("open_image"), {{QStringLiteral("path"), rgb}})
                       .value(QStringLiteral("id"))
                       .toInt();
    call(QStringLiteral("image_statistics"), {{QStringLiteral("image"), id}});
    call(QStringLiteral("apply_process"),
         {{QStringLiteral("image"), id},
          {QStringLiteral("process"), QStringLiteral("auto_stretch")}});
    call(QStringLiteral("render_view"),
         {{QStringLiteral("image"), id}, {QStringLiteral("max_size"), 1024}});
    PaintCounter counter(window);
    window.update();
    wait_for([&] { return counter.paints > 0; }, QStringLiteral("a paint"));
    settle();
    const QString connected_path = QDir(directory).filePath(QStringLiteral("mcp-2-connected.png"));
    if (!grab_all(window).toImage().save(connected_path)) {
        fail(QStringLiteral("cannot write ") + connected_path);
    }
    say(QStringLiteral("screenshot ") + connected_path);
    say(QStringLiteral("status bar: ") + server.status_label().text());

    window.set_confirm_discard(false);
    for (ImageWindow* image : window.image_windows()) {
        window.close_image_window(image);
    }
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
}

/// The external tools part of the tour: their tab of the settings dialog, and the process window
/// of a bridge whose program is missing. No tool is run.
void external_tour(const QString& directory, const QString& rgb, Settings& settings) {
    // The tool bars as in the pictures before the labelled buttons.
    MainToolBar::store_choice(settings.store(), false);
    QThreadPool pool;
    MainWindow window(pool, settings);
    window.resize(1366, 768);
    window.show();
    settle();

    // 1. The tab of the settings dialog.
    SettingsDialog* dialog = window.open_settings();
    auto* tabs = dialog->findChild<QTabWidget*>(QStringLiteral("settings_tabs"));
    if (tabs == nullptr) {
        fail(QStringLiteral("the settings dialog has no tabs"));
    }
    tabs->setCurrentIndex(tabs->count() - 1);
    settle();
    QPixmap shot = grab_all(window);
    {
        QPainter painter(&shot);
        painter.drawPixmap(window.mapFromGlobal(dialog->frameGeometry().topLeft()), dialog->grab());
    }
    dialog->reject();
    settle();
    const QString settings_path =
        QDir(directory).filePath(QStringLiteral("external-1-settings.png"));
    if (!shot.toImage().save(settings_path)) {
        fail(QStringLiteral("cannot write ") + settings_path);
    }
    say(QStringLiteral("screenshot ") + settings_path);

    // 2. A bridge whose program is missing, on an open image.
    starbench::set_external_tool_path(
        "starnet", starbench::app::to_path(QDir(directory).filePath(QStringLiteral("no-starnet"))));
    window.open_files({rgb});
    wait_for([&] { return window.files_opening() == 0 && !window.image_windows().empty(); },
             QStringLiteral("opening ") + rgb);
    settle();
    window.open_process_window(process("starnet_star_removal"));
    settle();
    const QString missing_path = QDir(directory).filePath(QStringLiteral("external-2-missing.png"));
    if (!grab_all(window).toImage().save(missing_path)) {
        fail(QStringLiteral("cannot write ") + missing_path);
    }
    say(QStringLiteral("screenshot ") + missing_path);
    starbench::set_external_tool_path("starnet", {});

    window.set_confirm_discard(false);
    for (ImageWindow* image : window.image_windows()) {
        window.close_image_window(image);
    }
    wait_for([&] { return window.image_windows().empty(); }, QStringLiteral("closing"));
    pool.waitForDone();
}

/// A symbol of a sheet: its name and the icon as buttons, menus and rows show it.
struct SheetSymbol {
    QString name;
    QIcon icon;
};

/// Every icon of icons.h.
std::vector<SheetSymbol> line_icon_symbols() {
    std::vector<SheetSymbol> list;
    for (const starbench::app::Icon icon : starbench::app::all_icons()) {
        list.push_back({QString::fromLatin1(starbench::app::icon_identifier(icon)),
                        starbench::app::line_icon(icon)});
    }
    return list;
}

/// The symbol of every process and command of the tool panel (process_symbols.h), named by its
/// label, in the order of the groups of the tool panel, then those of the processes another's
/// window serves (Gradient Removal by Reference), which their icons show.
std::vector<SheetSymbol> process_symbols() {
    std::vector<SheetSymbol> list;
    for (const starbench::app::CatalogueGroup& group : starbench::app::catalogue_groups(
             starbench::all_processes(), starbench::app::catalogue_commands())) {
        for (const starbench::app::CatalogueEntry& entry : group.entries) {
            list.push_back(
                {entry.label(), starbench::app::process_symbol_icon(entry.identifier())});
        }
    }
    for (const starbench::Process* process : starbench::all_processes()) {
        const std::string& identifier = process->declaration().identifier;
        if (starbench::app::window_process(identifier) != identifier) {
            const starbench::app::CatalogueEntry entry(*process);
            list.push_back({entry.label(), starbench::app::process_symbol_icon(identifier)});
        }
    }
    return list;
}

/// A sheet of symbols as buttons show them (QIcon::pixmap at the sheet's ratio): at 16, 20 and
/// 32 pixels, each in the ink of a button, of a disabled one and of a checked one, on the colour
/// of the panels and on the colour of the buttons and bars.
class SymbolSheet final : public QWidget {
  public:
    static constexpr int cell = 38;
    static constexpr int header = 40;
    static constexpr std::array<int, 3> sizes{16, 20, 32};

    SymbolSheet(std::vector<SheetSymbol> symbols, int name_width)
        : symbols_(std::move(symbols)), name_width_(name_width) {
        const int per_column = (static_cast<int>(symbols_.size()) + 1) / 2;
        setFixedSize(2 * column_width(), header + per_column * cell + 8);
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Window));
        const std::array<std::pair<QIcon::Mode, QIcon::State>, 3> inks{
            std::pair{QIcon::Normal, QIcon::Off}, std::pair{QIcon::Disabled, QIcon::Off},
            std::pair{QIcon::Normal, QIcon::On}};
        const std::array<std::pair<QString, QColor>, 2> grounds{
            std::pair{QStringLiteral("panel"), palette().color(QPalette::Window)},
            std::pair{QStringLiteral("bar"), palette().color(QPalette::Button)}};
        const std::array<QString, 3> ink_names{QStringLiteral("normal"), QStringLiteral("disabled"),
                                               QStringLiteral("on")};
        const int per_column = (static_cast<int>(symbols_.size()) + 1) / 2;
        const double ratio = devicePixelRatioF();
        painter.setPen(palette().color(QPalette::WindowText));
        for (int column = 0; column < 2; ++column) {
            const int left = column * column_width();
            for (std::size_t g = 0; g < grounds.size(); ++g) {
                const int ground_left = left + name_width_ + static_cast<int>(g) * ground_width();
                painter.drawText(QRect(ground_left, 2, ground_width(), 18), Qt::AlignCenter,
                                 grounds[g].first);
                for (std::size_t i = 0; i < inks.size(); ++i) {
                    painter.drawText(
                        QRect(ground_left + static_cast<int>(i) * 3 * cell, 20, 3 * cell, 18),
                        Qt::AlignCenter, ink_names[i]);
                }
            }
        }
        for (std::size_t n = 0; n < symbols_.size(); ++n) {
            const int column = static_cast<int>(n) / per_column;
            const int row = static_cast<int>(n) % per_column;
            const int left = column * column_width();
            const int top = header + row * cell;
            painter.setPen(palette().color(QPalette::WindowText));
            painter.drawText(QRect(left + 6, top, name_width_ - 8, cell),
                             Qt::AlignLeft | Qt::AlignVCenter, symbols_[n].name);
            for (std::size_t g = 0; g < grounds.size(); ++g) {
                const int ground_left = left + name_width_ + static_cast<int>(g) * ground_width();
                painter.fillRect(QRect(ground_left, top, 9 * cell, cell), grounds[g].second);
                for (std::size_t i = 0; i < inks.size(); ++i) {
                    for (std::size_t s = 0; s < sizes.size(); ++s) {
                        const int size = sizes[s];
                        const int x =
                            ground_left + static_cast<int>(i * 3 + s) * cell + (cell - size) / 2;
                        const int y = top + (cell - size) / 2;
                        painter.drawPixmap(x, y,
                                           symbols_[n].icon.pixmap(QSize(size, size), ratio,
                                                                   inks[i].first, inks[i].second));
                    }
                }
            }
        }
    }

  private:
    static constexpr int ground_width() { return 9 * cell + 10; }
    [[nodiscard]] int column_width() const { return name_width_ + 2 * ground_width() + 12; }

    std::vector<SheetSymbol> symbols_;
    int name_width_;
};

/// Saves a sheet of the symbols, and every symbol at 16 pixels in the normal ink magnified eight
/// times without smoothing, so that the pixels can be judged, with its name below it where names
/// is on; the file names begin with stem and say the ratio.
void save_symbol_sheets(const std::vector<SheetSymbol>& symbols, int name_width, bool names,
                        const QString& directory, const QString& stem) {
    SymbolSheet sheet(symbols, name_width);
    sheet.show();
    settle();
    const QPixmap shot = sheet.grab();
    const QString ratio = QString::number(shot.devicePixelRatio());
    const QString sheet_path =
        QDir(directory).filePath(QStringLiteral("%1-ratio-%2.png").arg(stem, ratio));
    if (!shot.toImage().save(sheet_path)) {
        fail(QStringLiteral("cannot write ") + sheet_path);
    }
    say(QStringLiteral("screenshot ") + sheet_path);

    constexpr int zoom = 8;
    constexpr int per_row = 8;
    const double device_ratio = sheet.devicePixelRatioF();
    const int side = static_cast<int>(std::lround(16 * device_ratio));
    const int step = (side + 2) * zoom;
    const int name_height = names ? 20 : 0;
    const int rows = (static_cast<int>(symbols.size()) + per_row - 1) / per_row;
    QImage magnified(per_row * step, rows * (step + name_height), QImage::Format_ARGB32);
    magnified.fill(sheet.palette().color(QPalette::Window));
    {
        QPainter painter(&magnified);
        painter.setPen(sheet.palette().color(QPalette::WindowText));
        for (std::size_t n = 0; n < symbols.size(); ++n) {
            QImage pixels = symbols[n].icon.pixmap(QSize(16, 16), device_ratio).toImage();
            pixels.setDevicePixelRatio(1.0);
            const int x = static_cast<int>(n) % per_row * step + zoom;
            const int y = static_cast<int>(n) / per_row * (step + name_height) + zoom;
            painter.fillRect(QRect(x, y, side * zoom, side * zoom),
                             sheet.palette().color(QPalette::Button));
            painter.drawImage(QRect(x, y, side * zoom, side * zoom), pixels);
            if (names) {
                painter.drawText(
                    QRect(x - zoom, y + side * zoom, step, name_height), Qt::AlignCenter,
                    painter.fontMetrics().elidedText(symbols[n].name, Qt::ElideRight, step - 4));
            }
        }
    }
    const QString magnified_path =
        QDir(directory).filePath(QStringLiteral("%1-ratio-%2-magnified.png").arg(stem, ratio));
    if (!magnified.save(magnified_path)) {
        fail(QStringLiteral("cannot write ") + magnified_path);
    }
    say(QStringLiteral("screenshot ") + magnified_path);
}

/// The process symbols as the tool panel lists them, at 16 pixels beside their names, with the
/// tools of the strip in a row below them, so that they can be judged at their real size and as
/// one family with the tools.
void save_symbol_rows(const std::vector<SheetSymbol>& processes, const QString& directory) {
    QWidget sheet;
    const QFontMetrics metrics = sheet.fontMetrics();
    constexpr int row = 22;
    constexpr int column = 240;
    const int per_column = (static_cast<int>(processes.size()) + 1) / 2;
    const std::vector<SheetSymbol> tools = line_icon_symbols();
    constexpr std::size_t strip_tools = 11;
    const double ratio = sheet.devicePixelRatioF();
    QPixmap shot(QSize(2 * column + 16, (per_column + 1) * row + 8) * ratio);
    shot.setDevicePixelRatio(ratio);
    shot.fill(sheet.palette().color(QPalette::Window));
    {
        QPainter painter(&shot);
        painter.setFont(sheet.font());
        painter.setPen(sheet.palette().color(QPalette::WindowText));
        for (std::size_t n = 0; n < processes.size(); ++n) {
            const int x = static_cast<int>(n) / per_column * column + 8;
            const int y = static_cast<int>(n) % per_column * row + 4;
            painter.drawPixmap(x, y + (row - 16) / 2,
                               processes[n].icon.pixmap(QSize(16, 16), ratio));
            painter.drawText(QRect(x + 22, y, column - 30, row), Qt::AlignLeft | Qt::AlignVCenter,
                             metrics.elidedText(processes[n].name, Qt::ElideRight, column - 30));
        }
        const int y = per_column * row + 4;
        for (std::size_t n = 0; n < strip_tools && n < tools.size(); ++n) {
            painter.drawPixmap(8 + static_cast<int>(n) * 22, y + (row - 16) / 2,
                               tools[n].icon.pixmap(QSize(16, 16), ratio));
        }
    }
    const QString path = QDir(directory).filePath(
        QStringLiteral("process-symbol-rows-ratio-%1.png").arg(shot.devicePixelRatio()));
    if (!shot.toImage().save(path)) {
        fail(QStringLiteral("cannot write ") + path);
    }
    say(QStringLiteral("screenshot ") + path);
}

/// The Process menu of a main window at 1366 × 768 with a submenu open and the pointer on its
/// second entry, for three of the groups.
void save_process_menus(const QString& directory) {
    const QDir output(directory);
    QSettings store(output.filePath(QStringLiteral("tour-symbols-settings.ini")),
                    QSettings::IniFormat);
    // The tool bars as in the pictures before the labelled buttons.
    MainToolBar::store_choice(store, false);
    TourSettings settings(store, output.filePath(QStringLiteral("history")));
    MainWindow window(*QThreadPool::globalInstance(), settings);
    window.resize(1366, 768);
    window.show();
    settle();
    QMenu* menu = window.process_menu();
    int shown = 0;
    for (QAction* group : menu->actions()) {
        if (group->menu() == nullptr || (group->text() != QStringLiteral("Channels") &&
                                         group->text() != QStringLiteral("Noise and Detail") &&
                                         group->text() != QStringLiteral("External Tools"))) {
            continue;
        }
        const QRect item = window.menuBar()->actionGeometry(menu->menuAction());
        menu->popup(window.menuBar()->mapToGlobal(item.bottomLeft()));
        settle();
        menu->setActiveAction(group);
        QMenu* submenu = group->menu();
        submenu->popup(menu->mapToGlobal(menu->actionGeometry(group).topRight()));
        settle();
        if (submenu->actions().size() > 1) {
            submenu->setActiveAction(submenu->actions()[1]);
        }
        settle();
        QPixmap shot = grab_all(window);
        {
            QPainter painter(&shot);
            painter.drawPixmap(window.mapFromGlobal(menu->pos()), menu->grab());
            painter.drawPixmap(window.mapFromGlobal(submenu->pos()), submenu->grab());
        }
        submenu->hide();
        menu->hide();
        settle();
        const QString path = output.filePath(QStringLiteral("process-menu-%1.png").arg(++shown));
        if (!shot.toImage().save(path)) {
            fail(QStringLiteral("cannot write ") + path);
        }
        say(QStringLiteral("screenshot ") + path);
    }
}

/// The sheets of the line icons and of the process symbols, and the Process menu.
void symbols_tour(const QString& directory) {
    save_symbol_sheets(line_icon_symbols(), 132, false, directory, QStringLiteral("symbols"));
    const std::vector<SheetSymbol> processes = process_symbols();
    save_symbol_sheets(processes, 230, true, directory, QStringLiteral("process-symbols"));
    save_symbol_rows(processes, directory);
    save_process_menus(directory);
}

// --- The style gallery -------------------------------------------------------------------------

QString gallery_text(const char* text) { return QCoreApplication::translate("StyleGallery", text); }

/// A widget that draws itself in extra states (under the pointer, with keyboard focus, pressed),
/// so that the gallery shows every state at once; the states come from its style option.
template <class Widget, class Option> class Shown : public Widget {
  public:
    template <class... Arguments>
    explicit Shown(QStyle::State extra, Arguments&&... arguments)
        : Widget(std::forward<Arguments>(arguments)...), extra_(extra) {}

    /// The part of a complex control that the extra states apply to.
    void set_active(QStyle::SubControls active) { active_ = active; }

  protected:
    void initStyleOption(Option* option) const override {
        Widget::initStyleOption(option);
        option->state |= extra_;
        if constexpr (std::is_base_of_v<QStyleOptionComplex, Option>) {
            if (active_ != QStyle::SC_None) {
                option->activeSubControls = active_;
            }
        }
    }

  private:
    QStyle::State extra_;
    QStyle::SubControls active_ = QStyle::SC_None;
};

using ShownButton = Shown<QPushButton, QStyleOptionButton>;
using ShownToolButton = Shown<QToolButton, QStyleOptionToolButton>;
using ShownLineEdit = Shown<QLineEdit, QStyleOptionFrame>;
using ShownSpinBox = Shown<QDoubleSpinBox, QStyleOptionSpinBox>;
using ShownComboBox = Shown<QComboBox, QStyleOptionComboBox>;
using ShownCheckBox = Shown<QCheckBox, QStyleOptionButton>;
using ShownRadioButton = Shown<QRadioButton, QStyleOptionButton>;
using ShownSlider = Shown<QSlider, QStyleOptionSlider>;
using ShownScrollBar = Shown<QScrollBar, QStyleOptionSlider>;

/// A small line drawing for the tool buttons of the gallery (the program's own icons are drawn
/// elsewhere).
QIcon gallery_icon(int shape) {
    QIcon icon;
    for (const int ratio : {1, 2}) {
        QPixmap pixmap(20 * ratio, 20 * ratio);
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(starbench::app::secondary_text_colour(), 1.4, Qt::SolidLine,
                            Qt::RoundCap, Qt::RoundJoin));
        switch (shape) {
        case 0:
            painter.drawPolygon(QPolygonF() << QPointF(5, 3) << QPointF(15, 9)
                                            << QPointF(10.5, 10.5) << QPointF(8.5, 15.5));
            break;
        case 1: {
            QPen dashed = painter.pen();
            dashed.setDashPattern({2.0, 1.6});
            painter.setPen(dashed);
            painter.drawRect(QRectF(3.5, 5.5, 13, 9));
            break;
        }
        case 2:
            painter.drawEllipse(QRectF(3.5, 5.5, 13, 9));
            break;
        default:
            painter.drawLine(QPointF(16, 4), QPointF(9, 11));
            painter.drawEllipse(QRectF(4, 11, 5, 5));
            break;
        }
        painter.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

/// Composites a popup window (a menu, the list of a combo box, a tool tip) over a shot of the
/// window.
void paint_popup(QPixmap& shot, QWidget& window, QWidget& popup) {
    QPainter painter(&shot);
    painter.drawPixmap(window.mapFromGlobal(popup.pos()), popup.grab());
}

void save_shot(const QPixmap& shot, const QString& path) {
    if (!shot.toImage().save(path)) {
        fail(QStringLiteral("cannot write ") + path);
    }
    say(QStringLiteral("screenshot ") + path);
}

/// The window of the gallery: every control of the style in its states, a workspace with an
/// active and an inactive floating window, item views with a selection, bars and a status line.
class Gallery : public QMainWindow {
  public:
    Gallery();

    QMenu* view_menu = nullptr;
    QAction* hovered_action = nullptr;
    QComboBox* feather = nullptr;
    QTreeWidget* tree = nullptr;
    QToolButton* tip_button = nullptr;

  private:
    QWidget* controls();
    QWidget* workspace();
    QWidget* side();
};

Gallery::Gallery() {
    setWindowTitle(gallery_text("Style gallery"));
    for (const char* name : {"&File", "&Edit", "&Process", "&Selection", "&Layer"}) {
        menuBar()->addMenu(gallery_text(name));
    }
    view_menu = new QMenu(gallery_text("&View"), this);
    menuBar()->insertMenu(menuBar()->actions().at(2), view_menu);
    view_menu->addAction(gallery_text("Fit to Window"), QKeySequence(Qt::CTRL | Qt::Key_0));
    hovered_action = view_menu->addAction(gallery_text("Zoom In"), QKeySequence::ZoomIn);
    view_menu->addAction(gallery_text("Zoom Out"), QKeySequence::ZoomOut);
    view_menu->addSeparator();
    QAction* console = view_menu->addAction(gallery_text("Console"));
    console->setCheckable(true);
    console->setChecked(true);
    QAction* history = view_menu->addAction(gallery_text("History"));
    history->setCheckable(true);
    view_menu->addSeparator();
    auto* stretch = new QActionGroup(this);
    for (const char* name : {"Linear", "Auto Stretch"}) {
        QAction* action = view_menu->addAction(gallery_text(name));
        action->setCheckable(true);
        stretch->addAction(action);
    }
    stretch->actions().constLast()->setChecked(true);
    view_menu->addSeparator();
    view_menu->addAction(gallery_icon(0), gallery_text("Pointer"), QKeySequence(Qt::Key_P));
    QAction* disabled = view_menu->addAction(gallery_text("Process Icons in Front"));
    disabled->setEnabled(false);
    QMenu* sub = view_menu->addMenu(gallery_text("Display Stretch"));
    sub->addAction(gallery_text("Linked"));

    QToolBar* bar = addToolBar(gallery_text("Tools"));
    bar->setMovable(false);
    bar->setIconSize(QSize(20, 20));
    auto* tools = new QActionGroup(this);
    const char* tool_names[] = {"Pointer", "Rectangle", "Ellipse", "Brush"};
    for (int i = 0; i < 4; ++i) {
        QAction* action = bar->addAction(gallery_icon(i), gallery_text(tool_names[i]));
        action->setCheckable(true);
        action->setChecked(i == 0);
        tools->addAction(action);
        if (i == 0) {
            bar->addSeparator();
        }
    }
    bar->addSeparator();
    bar->addWidget(new QLabel(gallery_text("Feather:"), bar));
    feather = new QComboBox(bar);
    feather->addItems(
        {gallery_text("none"), gallery_text("2 px"), gallery_text("8 px"), gallery_text("32 px")});
    bar->addWidget(feather);

    statusBar()->showMessage(gallery_text("Pointer: drag to move the image, wheel to zoom."));
    statusBar()->addPermanentWidget(new QLabel(gallery_text("Device: CPU"), statusBar()));

    auto* sides = new QSplitter(Qt::Horizontal, this);
    sides->setChildrenCollapsible(false);
    sides->addWidget(controls());
    sides->addWidget(workspace());
    sides->addWidget(side());
    sides->setStretchFactor(0, 0);
    sides->setStretchFactor(1, 1);
    sides->setStretchFactor(2, 0);
    setCentralWidget(sides);
}

QWidget* Gallery::controls() {
    using starbench::app::ButtonLook;
    auto* panel = new QWidget(this);
    auto* grid = new QGridLayout(panel);
    grid->setContentsMargins(12, 10, 12, 10);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);
    const QStyle::State rest = QStyle::State_None;
    const QStyle::State over = QStyle::State_MouseOver;
    const QStyle::State focus = QStyle::State_HasFocus | QStyle::State_KeyboardFocusChange;
    const QStyle::State down = QStyle::State_Sunken;
    const QStyle::State states[] = {rest, over, focus, down, rest};
    const char* headers[] = {"At rest", "Pointer", "Focus", "Pressed, on", "Disabled"};
    for (int c = 0; c < 5; ++c) {
        auto* label = new QLabel(gallery_text(headers[c]), panel);
        QPalette colours = label->palette();
        colours.setColor(QPalette::WindowText, starbench::app::muted_text_colour());
        label->setPalette(colours);
        grid->addWidget(label, 0, c + 1);
    }
    int row = 1;
    const auto add_row = [&](const char* name, const std::function<QWidget*(int)>& make) {
        auto* label = new QLabel(gallery_text(name), panel);
        QPalette colours = label->palette();
        colours.setColor(QPalette::WindowText, starbench::app::secondary_text_colour());
        label->setPalette(colours);
        grid->addWidget(label, row, 0);
        for (int c = 0; c < 5; ++c) {
            QWidget* widget = make(c);
            widget->setEnabled(c != 4);
            grid->addWidget(widget, row, c + 1);
        }
        ++row;
    };
    const auto button_row = [&](const char* name, ButtonLook look, const char* text) {
        add_row(name, [&, look, text](int c) {
            auto* button = new ShownButton(states[c], gallery_text(text), panel);
            starbench::app::set_button_look(*button, look);
            return button;
        });
    };
    button_row("Button", ButtonLook::normal, "Default");
    button_row("Primary", ButtonLook::primary, "Apply");
    button_row("Quiet", ButtonLook::quiet, "Reset");
    add_row("Tool button", [&](int c) {
        auto* button = new ShownToolButton(c == 3 ? rest : states[c], panel);
        button->setIcon(gallery_icon(c % 4));
        button->setIconSize(QSize(20, 20));
        button->setAutoRaise(true);
        button->setCheckable(true);
        button->setChecked(c == 3 || c == 4);
        if (c == 0) {
            tip_button = button;
            button->setToolTip(gallery_text("Rectangle selection (M)"));
        }
        return button;
    });
    add_row("Line edit", [&](int c) {
        auto* edit = new ShownLineEdit(states[c] & ~down, panel);
        if (c == 3) {
            edit->setPlaceholderText(gallery_text("Search processes"));
        } else {
            edit->setText(gallery_text("MasterRGB"));
        }
        return edit;
    });
    add_row("Spin box", [&](int c) {
        auto* spin = new ShownSpinBox(states[c], panel);
        spin->setDecimals(4);
        spin->setRange(0.0, 1.0);
        spin->setValue(0.75);
        if (c == 1) {
            spin->set_active(QStyle::SC_SpinBoxUp);
        } else if (c == 3) {
            spin->set_active(QStyle::SC_SpinBoxDown);
        }
        return spin;
    });
    add_row("Combo box", [&](int c) {
        auto* combo = new ShownComboBox(c == 3 ? QStyle::State_On : states[c], panel);
        combo->addItems({gallery_text("Each channel"), gallery_text("Luminance")});
        return combo;
    });
    add_row("Check box", [&](int c) {
        auto* box = new ShownCheckBox(states[c] & ~down, gallery_text("Linked"), panel);
        box->setTristate(c == 3);
        box->setCheckState(c == 3 ? Qt::PartiallyChecked : (c >= 2 ? Qt::Checked : Qt::Unchecked));
        return box;
    });
    add_row("Radio button", [&](int c) {
        auto* radio = new ShownRadioButton(states[c] & ~down, gallery_text("Pixels"), panel);
        radio->setAutoExclusive(false);
        radio->setChecked(c >= 2);
        return radio;
    });
    add_row("Switch", [&](int c) {
        auto* box = new ShownCheckBox(states[c] & ~down, gallery_text("Preview"), panel);
        starbench::app::set_switch_look(*box);
        box->setChecked(c >= 2);
        return box;
    });
    add_row("Slider", [&](int c) {
        auto* slider = new ShownSlider(states[c], Qt::Horizontal, panel);
        slider->setRange(0, 100);
        slider->setValue(35 + 10 * c);
        if (c == 1 || c == 3) {
            slider->set_active(QStyle::SC_SliderHandle);
        }
        return slider;
    });
    add_row("Scroll bar", [&](int c) {
        // A scroll bar takes no keyboard focus; its third column shows the pointer on the
        // handle.
        const QStyle::State state = c == 2 ? over : states[c];
        auto* bar = new ShownScrollBar(state, Qt::Horizontal, panel);
        bar->setRange(0, 100);
        bar->setPageStep(40);
        bar->setValue(30);
        if (c == 2 || c == 3) {
            bar->set_active(QStyle::SC_ScrollBarSlider);
        }
        return bar;
    });
    add_row("Progress", [&](int c) {
        auto* progress = new QProgressBar(panel);
        progress->setRange(0, 100);
        progress->setValue(20 * (c + 1));
        progress->setTextVisible(c < 2);
        if (c >= 2) {
            progress->setMaximumHeight(12);
        }
        return progress;
    });

    auto* group = new QGroupBox(gallery_text("Group box"), panel);
    auto* group_layout = new QHBoxLayout(group);
    auto* tabs = new QTabWidget(group);
    for (const char* name : {"General", "History", "External Tools"}) {
        auto* page = new QWidget(tabs);
        auto* page_layout = new QHBoxLayout(page);
        page_layout->addWidget(new QLabel(gallery_text("A page of a tab widget."), page));
        tabs->addTab(page, gallery_text(name));
    }
    group_layout->addWidget(tabs);
    grid->addWidget(group, row, 0, 1, 6);
    grid->setRowStretch(row + 1, 1);
    return panel;
}

QWidget* Gallery::workspace() {
    using starbench::app::ButtonLook;
    auto* area = new QMdiArea(this);
    area->setBackground(starbench::app::workspace_colour());
    area->setMinimumWidth(300);

    auto* image = new QLabel;
    image->setMinimumSize(260, 150);
    QPixmap sky(260, 150);
    sky.fill(QColor(0x08, 0x08, 0x0a));
    {
        QPainter painter(&sky);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        for (int i = 0; i < 60; ++i) {
            const double x = (i * 73) % 260;
            const double y = (i * 41) % 150;
            const int level = 120 + (i * 37) % 135;
            const double radius = 0.6 + (i % 4) * 0.35;
            painter.setBrush(QColor(level, level, level));
            painter.drawEllipse(QPointF(x, y), radius, radius);
        }
    }
    image->setPixmap(sky);
    QMdiSubWindow* inactive = area->addSubWindow(image);
    inactive->setWindowTitle(gallery_text("MasterRGB"));
    inactive->setGeometry(12, 12, 290, 220);

    auto* form = new QWidget;
    auto* layout = new QVBoxLayout(form);
    layout->setContentsMargins(12, 10, 12, 12);
    layout->addWidget(new QLabel(gallery_text("Curve points"), form));
    auto* fields = new QHBoxLayout;
    auto* x = new QDoubleSpinBox(form);
    x->setValue(0.75);
    auto* y = new QDoubleSpinBox(form);
    y->setValue(0.82);
    fields->addWidget(new QLabel(gallery_text("x"), form));
    fields->addWidget(x, 1);
    fields->addWidget(new QLabel(gallery_text("y"), form));
    fields->addWidget(y, 1);
    layout->addLayout(fields);
    auto* row = new QHBoxLayout;
    auto* preview = new QCheckBox(gallery_text("Preview"), form);
    starbench::app::set_switch_look(*preview);
    preview->setChecked(true);
    row->addWidget(preview);
    row->addStretch(1);
    for (const char* name : {"Keep as Icon", "Reset"}) {
        auto* button = new QPushButton(gallery_text(name), form);
        starbench::app::set_button_look(*button, ButtonLook::quiet);
        row->addWidget(button);
    }
    layout->addLayout(row);
    auto* apply = new QPushButton(gallery_text("Apply to MasterRGB › Image"), form);
    starbench::app::set_button_look(*apply, ButtonLook::primary);
    layout->addWidget(apply);
    QMdiSubWindow* active = area->addSubWindow(form);
    active->setWindowTitle(gallery_text("Curves"));
    active->setGeometry(30, 250, 310, 200);
    area->setActiveSubWindow(active);
    return area;
}

QWidget* Gallery::side() {
    auto* panel = new QWidget(this);
    panel->setMinimumWidth(250);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 6, 0, 0);
    tree = new QTreeWidget(panel);
    tree->setHeaderHidden(true);
    tree->setFrameShape(QFrame::NoFrame);
    const char* groups[][4] = {{"Background", "Gradient Removal", "Neutral Background", nullptr},
                               {"Colour", "Colour Balance", "Green Cast Removal", "Saturation"},
                               {"Stretch", "Auto Stretch", "Histogram Stretch", nullptr},
                               {"Tone", "Curves", nullptr, nullptr}};
    for (const auto& names : groups) {
        auto* group = new QTreeWidgetItem(tree, {gallery_text(names[0])});
        for (int i = 1; i < 4 && names[i] != nullptr; ++i) {
            new QTreeWidgetItem(group, {gallery_text(names[i])});
        }
    }
    auto* closed = new QTreeWidgetItem(tree, {gallery_text("Noise and Detail")});
    new QTreeWidgetItem(closed, {gallery_text("Unsharp Mask")});
    tree->expandAll();
    closed->setExpanded(false);
    tree->setCurrentItem(tree->topLevelItem(1)->child(1));
    layout->addWidget(tree, 3);

    auto* list = new QTreeWidget(panel);
    list->setColumnCount(2);
    list->setHeaderLabels({gallery_text("Frames"), gallery_text("Files")});
    list->setRootIsDecorated(false);
    const std::pair<QString, int> frame_groups[] = {{gallery_text("Lights"), 48},
                                                    {gallery_text("Darks"), 20},
                                                    {gallery_text("Flats"), 30},
                                                    {gallery_text("Biases"), 50}};
    for (const auto& [name, count] : frame_groups) {
        new QTreeWidgetItem(list, {name, QString::number(count)});
    }
    list->setCurrentItem(list->topLevelItem(2));
    auto* box = new QWidget(panel);
    auto* box_layout = new QVBoxLayout(box);
    box_layout->setContentsMargins(10, 4, 10, 10);
    box_layout->addWidget(new QLabel(gallery_text("A list inside a window"), box));
    box_layout->addWidget(list);
    layout->addWidget(box, 2);
    return panel;
}

/// Sends the pointer over a row of a view, as a hover event, so that the row shows its hover
/// fill.
void hover_row(QTreeWidget& tree, QTreeWidgetItem* item) {
    const QRect rect = tree.visualItemRect(item);
    const QPointF at = QRectF(rect).center();
    QHoverEvent event(QEvent::HoverMove, at, tree.viewport()->mapToGlobal(at), QPointF(-1, -1));
    QApplication::sendEvent(tree.viewport(), &event);
}

/// The gallery of the style at the size, and with a menu, the list of a combo box and a tool tip
/// open.
void style_tour_at(const QString& directory, QSize size) {
    Gallery window;
    window.resize(size);
    window.show();
    settle();
    hover_row(*window.tree, window.tree->topLevelItem(2)->child(0));
    settle();
    const QString prefix = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    const QDir output(directory);
    save_shot(grab_all(window), output.filePath(prefix + QStringLiteral("1-gallery.png")));

    // A menu open with an item under the pointer, and a tool tip.
    const QRect item = window.menuBar()->actionGeometry(window.view_menu->menuAction());
    window.view_menu->popup(window.menuBar()->mapToGlobal(item.bottomLeft()));
    settle();
    window.view_menu->setActiveAction(window.hovered_action);
    settle();
    QPixmap shot = grab_all(window);
    paint_popup(shot, window, *window.view_menu);
    window.view_menu->hide();
    settle();
    // The tool tip of a tool button, shown away from the menu (and within the offscreen screen,
    // which is smaller than the window).
    QToolTip::showText(window.mapToGlobal(QPoint(440, 575)), window.tip_button->toolTip(),
                       window.tip_button);
    settle();
    for (QWidget* top : QApplication::topLevelWidgets()) {
        if (top->inherits("QTipLabel") && top->isVisible()) {
            paint_popup(shot, window, *top);
        }
    }
    QToolTip::hideText();
    save_shot(shot, output.filePath(prefix + QStringLiteral("2-menu-and-tool-tip.png")));

    // The list of a combo box.
    window.feather->showPopup();
    settle();
    QWidget* popup = window.feather->view()->window();
    QPixmap combo_shot = grab_all(window);
    paint_popup(combo_shot, window, *popup);
    window.feather->hidePopup();
    settle();
    save_shot(combo_shot, output.filePath(prefix + QStringLiteral("3-combo-box-list.png")));
}

void style_tour(const QString& directory) {
    // Numbers in the C locale, as in the program.
    QLocale::setDefault(QLocale::c());
    QDir().mkpath(directory);
    for (const QSize size : {QSize(1366, 768), QSize(1920, 1080)}) {
        style_tour_at(directory, size);
    }
}

/// Small synthetic frames of two nights in folders by kind: bias, darks of 180 s, a master dark
/// of 300 s, flats of L, R and G (none of B), 150 lights per filter and night of one target with
/// stars, dithered and turned by 180 degrees in the second night, a light of another size and a
/// light whose IMAGETYP says Flat.
void write_preprocessing_frames(const std::filesystem::path& folder) {
    using starbench::app::test::nights_field;
    using starbench::app::test::nights_height;
    using starbench::app::test::nights_width;
    using starbench::app::test::SyntheticFrame;
    using starbench::app::test::write_synthetic_frame;
    const auto write = [&](const char* sub, const std::string& name, const SyntheticFrame& frame) {
        write_synthetic_frame(folder / sub / (name + ".fits"), frame);
    };
    const std::array<const char*, 2> evenings{"2026-11-13", "2026-11-14"};
    const std::array<const char*, 2> mornings{"2026-11-14", "2026-11-15"};
    unsigned seed = 1;
    for (int i = 0; i < 30; ++i) {
        SyntheticFrame bias;
        bias.image_type = "Bias";
        bias.exposure = 0.0;
        bias.width = nights_width;
        bias.height = nights_height;
        bias.seed = seed++;
        write("Bias", "bias_" + std::to_string(i), bias);
    }
    for (int i = 0; i < 20; ++i) {
        SyntheticFrame dark;
        dark.image_type = "Dark";
        dark.exposure = 180.0;
        dark.width = nights_width;
        dark.height = nights_height;
        dark.seed = seed++;
        write("Darks", "dark_180s_" + std::to_string(i), dark);
    }
    SyntheticFrame master;
    master.image_type = "Dark";
    master.exposure = 300.0;
    master.width = nights_width;
    master.height = nights_height;
    master.master = true;
    write("Darks", "MasterDark_300s", master);
    for (std::size_t night = 0; night < evenings.size(); ++night) {
        for (const char* filter : {"L", "R", "G", "B"}) {
            if (std::string(filter) != "B") {
                for (int i = 0; i < 20; ++i) {
                    SyntheticFrame flat;
                    flat.image_type = "Flat";
                    flat.exposure = 0.5;
                    flat.filter = filter;
                    flat.width = nights_width;
                    flat.height = nights_height;
                    flat.local_time = std::string(evenings[night]) + "T17:30:00";
                    flat.seed = seed++;
                    write("Flats",
                          std::string("flat_") + filter + "_" + evenings[night] + "_" +
                              std::to_string(i),
                          flat);
                }
            }
            for (int i = 0; i < 150; ++i) {
                SyntheticFrame light;
                light.exposure = 180.0;
                light.filter = filter;
                light.width = nights_width;
                light.height = nights_height;
                light.local_time = std::string(i < 75 ? evenings[night] : mornings[night]) +
                                   (i < 75 ? "T22:00:00" : "T03:00:00");
                light.seed = seed++;
                light.object = "NGC 7000";
                light.stars = &nights_field();
                light.shift_x = static_cast<double>(i % 7) - 3.0;
                light.shift_y = static_cast<double>(i % 5) - 2.0;
                light.rotation = 180.0 * static_cast<double>(night);
                write("Lights",
                      std::string("light_") + filter + "_" + evenings[night] + "_" +
                          std::to_string(i),
                      light);
            }
        }
    }
    SyntheticFrame wide;
    wide.exposure = 180.0;
    wide.width = 32;
    write("Lights", "light_L_wide", wide);
    SyntheticFrame mistaken;
    mistaken.image_type = "Flat";
    mistaken.exposure = 180.0;
    write("Lights", "light_L_says_flat", mistaken);
}

/// The preprocessing window in the main window at the size: its pages with the frames of
/// write_preprocessing_frames, the choice of a master open, the findings of the check, and the
/// report of a run.
void preprocessing_tour_at(const QString& directory, QSize size, bool first) {
    using starbench::app::PipelineWindow;
    using starbench::preprocessing::FrameKind;
    using Page = PipelineWindow::Page;
    const QDir output(directory);
    const QString prefix = QStringLiteral("%1x%2-").arg(size.width()).arg(size.height());
    QSettings store(output.filePath(QStringLiteral("tour-preprocessing-settings.ini")),
                    QSettings::IniFormat);
    // The tool bars as in the pictures before the labelled buttons.
    MainToolBar::store_choice(store, false);
    TourSettings settings(store, output.filePath(QStringLiteral("history")));
    MainWindow window(*QThreadPool::globalInstance(), settings);
    window.resize(size);
    window.show();
    settle();
    auto* action = window.findChild<QAction*>(QStringLiteral("preprocessing_action"));
    if (action == nullptr) {
        fail(QStringLiteral("no File › Preprocessing"));
    }
    action->trigger();
    PipelineWindow* preprocessing = window.preprocessing_window();
    if (preprocessing == nullptr) {
        fail(QStringLiteral("no preprocessing window"));
    }
    const auto started = Clock::now();
    if (first) {
        const QString frames = output.filePath(QStringLiteral("preprocessing-frames"));
        const std::array<std::pair<const char*, FrameKind>, 4> folders{
            {{"Bias", FrameKind::bias},
             {"Darks", FrameKind::dark},
             {"Flats", FrameKind::flat},
             {"Lights", FrameKind::light}}};
        for (const auto& [name, kind] : folders) {
            preprocessing->add_files({QDir(frames).filePath(QString::fromLatin1(name))}, kind);
        }
    }
    // The second time the window restores the arrangement of the first.
    wait_for([&] { return !preprocessing->reading() && !preprocessing->frames().empty(); },
             QStringLiteral("the headers"));
    settle();
    say(QStringLiteral("preprocessing: %1 files read and grouped in %2 ms")
            .arg(preprocessing->frames().size())
            .arg(milliseconds_since(started), 0, 'f', 0));
    preprocessing->set_output_folder(output.filePath(prefix + QStringLiteral("preprocessing-out")));

    QTreeWidget* frames = preprocessing->frames_view();
    for (int i = 0; i < frames->topLevelItemCount(); ++i) {
        frames->topLevelItem(i)->setExpanded(true);
    }
    settle();
    save_shot(grab_all(window),
              output.filePath(prefix + QStringLiteral("1-preprocessing-frames.png")));

    const std::array<std::pair<Page, const char*>, 4> pages{{
        {Page::masters, "2-preprocessing-masters.png"},
        {Page::calibration, "3-preprocessing-calibration.png"},
        {Page::star_alignment, "5-preprocessing-star-alignment.png"},
        {Page::integration, "7-preprocessing-integration.png"},
    }};
    for (const auto& [page, name] : pages) {
        preprocessing->show_page(page);
        settle();
        save_shot(grab_all(window), output.filePath(prefix + QString::fromLatin1(name)));
    }

    preprocessing->show_page(Page::check);
    settle();
    save_shot(grab_all(window),
              output.filePath(prefix + QStringLiteral("8-preprocessing-check.png")));
    const auto run_started = Clock::now();
    if (!preprocessing->run()) {
        fail(QStringLiteral("the preprocessing cannot run: ") +
             preprocessing->problem_line()->text());
    }
    wait_for(
        [&] {
            const auto& reports = preprocessing->reports();
            return reports.size() > 1 &&
                   reports[0].state != starbench::preprocessing::StepState::waiting;
        },
        QStringLiteral("the first step"));
    settle();
    save_shot(grab_all(window),
              output.filePath(prefix + QStringLiteral("9-preprocessing-running.png")));
    wait_for([&] { return !preprocessing->running(); }, QStringLiteral("the preprocessing"));
    say(QStringLiteral("preprocessing: %1 steps run in %2 ms")
            .arg(preprocessing->run_plan().steps.size())
            .arg(milliseconds_since(run_started), 0, 'f', 0));
    QTreeWidget* steps = preprocessing->steps_view();
    if (steps->topLevelItemCount() > 0 && steps->topLevelItem(0)->childCount() > 0) {
        steps->setCurrentItem(steps->topLevelItem(0)->child(0));
    }
    settle();
    save_shot(grab_all(window),
              output.filePath(prefix + QStringLiteral("10-preprocessing-report.png")));
}

/// The File Browser over a folder of the user's frames, with the details and the preview of one
/// file, at 1920 x 1080.
void browser_tour(const QString& directory, const QString& folder, const QString& file,
                  Settings& settings) {
    MainToolBar::store_choice(settings.store(), false);
    QThreadPool pool;
    MainWindow window(pool, settings);
    window.resize(1920, 1080);
    window.show();
    settle();
    starbench::app::FileBrowserWindow* browser = window.open_file_browser({}, folder);
    browser->show_folder(folder);
    browser->set_details(true);
    browser->set_preview(true);
    // As on a screen of this size, with room for the columns.
    if (QWidget* frame = frame_of(browser)) {
        frame->setGeometry(60, 50, 1640, 940);
    }
    settle();
    wait_for([&] { return !browser->reading(); }, QStringLiteral("reading the headers"));
    const QModelIndex row = browser->model().index_of(file);
    if (!row.isValid()) {
        fail(QStringLiteral("the browser does not list ") + file);
    }
    browser->table()->setCurrentIndex(row);
    browser->table()->scrollTo(row);
    using State = starbench::app::FileBrowserPreview::State;
    wait_for(
        [&] {
            const State state = browser->preview()->state();
            if (state == State::needs_click) {
                browser->preview()->load_anyway();
            }
            return state == State::shown || state == State::failed || state == State::no_image;
        },
        QStringLiteral("the preview"));
    settle();
    save_shot(grab_all(window), QDir(directory).filePath(QStringLiteral("browser-1-preview.png")));
    save_shot(browser->grab(), QDir(directory).filePath(QStringLiteral("browser-2-window.png")));
    pool.waitForDone();
}

void preprocessing_tour(const QString& directory) {
    QLocale::setDefault(QLocale::c());
    QDir().mkpath(directory);
    const auto started = Clock::now();
    write_preprocessing_frames(
        starbench::app::to_path(QDir(directory).filePath(QStringLiteral("preprocessing-frames"))));
    say(QStringLiteral("preprocessing: frames written in %1 ms")
            .arg(milliseconds_since(started), 0, 'f', 0));
    bool first = true;
    for (const QSize size : {QSize(1366, 768), QSize(1920, 1080)}) {
        preprocessing_tour_at(directory, size, first);
        first = false;
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const auto start = Clock::now();
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    const bool startup_only = argc == 2 && std::string(argv[1]) == "--startup";
    const bool mcp_only = argc == 4 && std::string(argv[1]) == "--mcp";
    const bool icons_only = argc == 4 && std::string(argv[1]) == "--icons";
    const bool editors_only = argc == 4 && std::string(argv[1]) == "--editors";
    const bool external_only = argc == 4 && std::string(argv[1]) == "--external";
    const bool selection_only = argc == 4 && std::string(argv[1]) == "--selection";
    const bool previews_only = argc == 4 && std::string(argv[1]) == "--previews";
    const bool layers_only = argc == 4 && std::string(argv[1]) == "--layers";
    const bool painting_only = argc == 4 && std::string(argv[1]) == "--painting";
    const bool cloning_only = argc == 4 && std::string(argv[1]) == "--cloning";
    const bool gradient_only = argc == 4 && std::string(argv[1]) == "--gradient";
    const bool colour_only = argc == 4 && std::string(argv[1]) == "--colour";
    const bool transform_only = argc == 4 && std::string(argv[1]) == "--transform";
    const bool groups_only = argc == 4 && std::string(argv[1]) == "--groups";
    const bool symbols_only = argc == 3 && std::string(argv[1]) == "--symbols";
    const bool style_only = argc == 3 && std::string(argv[1]) == "--style";
    const bool window_only = argc == 4 && std::string(argv[1]) == "--window";
    const bool preprocessing_only = argc == 3 && std::string(argv[1]) == "--preprocessing";
    const bool channels_only = argc == 4 && std::string(argv[1]) == "--channels";
    const bool browser_only = argc == 5 && std::string(argv[1]) == "--browser";
    if (!startup_only && !symbols_only && !style_only && !preprocessing_only && !browser_only &&
        argc != 4) {
        std::fputs("usage: starbench_app_tour <output directory> <RGB image> <mono image>\n"
                   "       starbench_app_tour --startup\n"
                   "       starbench_app_tour --mcp <output directory> <RGB image>\n"
                   "       starbench_app_tour --icons <output directory> <RGB image>\n"
                   "       starbench_app_tour --editors <output directory> <RGB image>\n"
                   "       starbench_app_tour --external <output directory> <RGB image>\n"
                   "       starbench_app_tour --selection <output directory> <RGB image>\n"
                   "       starbench_app_tour --previews <output directory> <RGB image>\n"
                   "       starbench_app_tour --layers <output directory> <RGB image>\n"
                   "       starbench_app_tour --painting <output directory> <RGB image>\n"
                   "       starbench_app_tour --cloning <output directory> <RGB image>\n"
                   "       starbench_app_tour --gradient <output directory> <RGB image>\n"
                   "       starbench_app_tour --colour <output directory> <RGB image>\n"
                   "       starbench_app_tour --transform <output directory> <RGB image>\n"
                   "       starbench_app_tour --groups <output directory> <RGB image>\n"
                   "       starbench_app_tour --window <output directory> <RGB image>\n"
                   "       starbench_app_tour --channels <output directory> <RGB image>\n"
                   "       starbench_app_tour --symbols <output directory>\n"
                   "       starbench_app_tour --style <output directory>\n"
                   "       starbench_app_tour --preprocessing <output directory>\n"
                   "       starbench_app_tour --browser <output directory> <folder> <file>\n",
                   stderr);
        return 2;
    }

    // Qt reads "--style <name>" as the name of a style; the gallery's arguments are kept from it.
    const QString style_directory = style_only ? QString::fromLocal8Bit(argv[2]) : QString();
    int application_argc = style_only ? 1 : argc;
    QApplication application(application_argc, argv);
    starbench::app::apply_program_font(application);
    starbench::app::apply_style(application);
    // Also for the parts of the tour without settings of their own.
    starbench::app::set_theme(tour_theme());
    starbench::app::set_accent_scheme(tour_accent());

    if (symbols_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        symbols_tour(arguments[2]);
        return EXIT_SUCCESS;
    }

    if (preprocessing_only) {
        preprocessing_tour(QApplication::arguments()[2]);
        return EXIT_SUCCESS;
    }

    if (startup_only) {
        // Settings of the tour's own that are never written, without a history folder.
        QSettings store(QDir::temp().filePath(QStringLiteral("starbench-tour-startup.ini")),
                        QSettings::IniFormat);
        Settings settings(store, QString());
        MainWindow window(*QThreadPool::globalInstance(), settings);
        window.resize(1366, 768);
        window.show();
        PaintCounter counter(window);
        wait_for([&] { return counter.paints > 0; }, QStringLiteral("the first paint"));
        say(QStringLiteral("startup to the empty window: %1 ms after main()")
                .arg(milliseconds_since(start), 0, 'f', 0));
        return EXIT_SUCCESS;
    }

    if (style_only) {
        style_tour(style_directory);
        return EXIT_SUCCESS;
    }

    if (mcp_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-mcp-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-mcp-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        mcp_tour(arguments[2], arguments[3], settings);
        return EXIT_SUCCESS;
    }

    if (browser_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-browser-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-browser-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        browser_tour(arguments[2], arguments[3], arguments[4], settings);
        return EXIT_SUCCESS;
    }

    if (external_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-external-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-external-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        external_tour(arguments[2], arguments[3], settings);
        return EXIT_SUCCESS;
    }

    if (icons_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-icons-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-icons-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        for (const QSize size : {QSize(1366, 768), QSize(1920, 1080)}) {
            tour.run_icons(size);
            tour.restored_icons(size);
        }
        return EXIT_SUCCESS;
    }

    if (editors_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-editors-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-editors-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        for (const QSize size : {QSize(1366, 768), QSize(1920, 1080)}) {
            tour.run_editors(size);
        }
        return EXIT_SUCCESS;
    }

    if (selection_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-selection-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-selection-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_selection(QSize(1366, 768));
        return EXIT_SUCCESS;
    }

    if (previews_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-previews-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-previews-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_previews(QSize(1366, 768));
        return EXIT_SUCCESS;
    }

    if (layers_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-layers-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-layers-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_layers(QSize(1366, 768));
        return EXIT_SUCCESS;
    }

    if (painting_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-painting-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-painting-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_painting(QSize(1366, 768));
        return EXIT_SUCCESS;
    }

    if (cloning_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-cloning-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-cloning-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_cloning(QSize(1366, 768));
        return EXIT_SUCCESS;
    }

    if (gradient_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-gradient-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-gradient-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_gradient(QSize(1366, 768));
        return EXIT_SUCCESS;
    }

    if (colour_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-colour-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-colour-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_colour(QSize(1366, 768));
        return EXIT_SUCCESS;
    }
    if (transform_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-transform-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-transform-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_transform(QSize(1366, 768));
        return EXIT_SUCCESS;
    }
    if (groups_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-groups-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-groups-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_groups(QSize(1366, 768));
        return EXIT_SUCCESS;
    }
    if (channels_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-channels-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-channels-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        tour.run_channels(QSize(1366, 768));
        return EXIT_SUCCESS;
    }
    if (window_only) {
        const QStringList arguments = QApplication::arguments();
        QDir().mkpath(arguments[2]);
        const QDir output(arguments[2]);
        QFile::remove(output.filePath(QStringLiteral("tour-window-settings.ini")));
        QSettings store(output.filePath(QStringLiteral("tour-window-settings.ini")),
                        QSettings::IniFormat);
        TourSettings settings(store, output.filePath(QStringLiteral("history")));
        Tour tour(arguments[2], arguments[3], QString(), settings);
        for (const QSize size : {QSize(1366, 768), QSize(1920, 1080)}) {
            tour.run_window(size);
        }
        return EXIT_SUCCESS;
    }

    const QStringList arguments = QApplication::arguments();
    QDir().mkpath(arguments[1]);
    // The tour's own settings file and history folder, in the output directory; a settings
    // file of an earlier run is replaced.
    const QDir output(arguments[1]);
    QFile::remove(output.filePath(QStringLiteral("tour-settings.ini")));
    QSettings store(output.filePath(QStringLiteral("tour-settings.ini")), QSettings::IniFormat);
    TourSettings settings(store, output.filePath(QStringLiteral("history")));
    Tour tour(arguments[1], arguments[2], arguments[3], settings);
    tour.run(QSize(1366, 768), false);
    tour.restored_icons(QSize(1366, 768));
    tour.run(QSize(1920, 1080), true);
    tour.restored_icons(QSize(1920, 1080));
    // Every image is closed: no state of the history is left in the folder.
    const QStringList left = QDir(output.filePath(QStringLiteral("history")))
                                 .entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    say(QStringLiteral("left in the history folder while the tour still runs: %1")
            .arg(left.isEmpty() ? QStringLiteral("nothing") : left.join(QStringLiteral(", "))));
    return EXIT_SUCCESS;
}
