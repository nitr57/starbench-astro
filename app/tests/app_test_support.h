// SPDX-License-Identifier: GPL-3.0-or-later

// Helpers shared by the tests of the graphical program.

#pragma once

#include "file_dialogs.h"
#include "image_session.h"
#include "log.h"
#include "settings.h"

#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_tostring.hpp>

#include <QPoint>
#include <QRect>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class QMimeData;
class QWidget;

namespace starbench::app {
class FloatingProcessWindow;
class MainWindow;
class SelectionTools;
} // namespace starbench::app

namespace starbench::app::test {

/// Processes events until condition() holds or the time is up; returns condition().
bool wait_until(const std::function<bool()>& condition,
                std::chrono::milliseconds timeout = std::chrono::seconds(60));

/// The pointer resting on a widget at a point (its middle by default): the tooltip Qt shows
/// then, as plain text, or empty for none.
[[nodiscard]] QString tooltip_of(QWidget& widget, std::optional<QPoint> at = std::nullopt);

/// Records the acceptance of a tool's licence agreement as it is now, as the user's would be, in
/// the store of the tests (in memory, test_main.cpp); for a tool whose program is set.
void accept_licence(std::string_view tool);

/// Withdraws the acceptances of all tools.
void withdraw_licences();

/// While it exists, answers every licence dialog (licence_dialog.h) that opens: with Accept or
/// Decline, or with Close for one shown for review. It counts them and keeps the text of the last
/// one, so that a test sees what the user would have seen.
class LicenceAnswerer {
  public:
    explicit LicenceAnswerer(bool accept);
    LicenceAnswerer(const LicenceAnswerer&) = delete;
    LicenceAnswerer& operator=(const LicenceAnswerer&) = delete;
    LicenceAnswerer(LicenceAnswerer&&) = delete;
    LicenceAnswerer& operator=(LicenceAnswerer&&) = delete;
    ~LicenceAnswerer();

    void set_accept(bool accept) { accept_ = accept; }

    /// How many dialogs were answered.
    [[nodiscard]] int answered() const noexcept { return answered_; }
    /// The texts of the last dialog: its labels joined by new lines, and its agreement.
    [[nodiscard]] const QString& labels() const noexcept { return labels_; }
    [[nodiscard]] const QString& agreement() const noexcept { return agreement_; }
    /// Whether Decline was its default button and Accept could be pressed.
    [[nodiscard]] bool decline_default() const noexcept { return decline_default_; }
    [[nodiscard]] bool accept_enabled() const noexcept { return accept_enabled_; }

  private:
    std::unique_ptr<QTimer> timer_;
    bool accept_ = false;
    int answered_ = 0;
    QString labels_;
    QString agreement_;
    bool decline_default_ = false;
    bool accept_enabled_ = false;
};

/// While it exists, answers every message box that opens with the button of the given text (its
/// "&" left out), or with Escape for none, and keeps what the boxes said.
class QuestionAnswerer {
  public:
    explicit QuestionAnswerer(QString answer = {});

    /// The answer from now on, and what happens while the next box is open, before its answer.
    void set_answer(QString answer) { button_ = std::move(answer); }
    void set_meanwhile(std::function<void()> meanwhile) { meanwhile_ = std::move(meanwhile); }

    /// The text of each box so far, and the text of the default button of each.
    [[nodiscard]] const QStringList& texts() const noexcept { return texts_; }
    [[nodiscard]] const QStringList& defaults() const noexcept { return defaults_; }

  private:
    QTimer timer_;
    QString button_;
    std::function<void()> meanwhile_;
    QStringList texts_;
    QStringList defaults_;
};

/// Closes a tool window in a frame, as the program holds it (FloatingProcessWindow), and answers
/// what it asks with Escape: the questions. The window is without a frame again, and shown.
QStringList asked_on_closing(QWidget& window);

/// The process with the given identifier; fails the test if there is none.
const Process& process(const char* identifier);

/// A value of the parameter other than its default that the parameter takes, if there is one.
std::optional<ParameterValue> other_value(const ParameterDeclaration& parameter);

/// The parameters of the process, each at another value where the set takes one (other_value),
/// unless the process refuses the set as a whole: then each value that the combination with the
/// others refuses stays at its default.
ParameterSet changed_parameters(const Process& process);

/// A linear image like a stacked one: a dim background with noise and some stars, per channel a
/// slightly different level, without NaN.
Image linear_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed = 1);

/// The document reduced to the blocks of a grid of the quick pass (quick_preview.h), made from the
/// engine's parts rather than by quick_document: Document::reduced_copy with the means of the
/// grid's blocks (block_means), its pixels at stride 1. The lengths of adjustment layers are
/// left as they are.
Document reduced_to_blocks(const Document& document, const QuickGrid& grid);

/// A nebula that fills most of the frame, with three patches of dark sky, on a gradient with
/// noise of 0.002 (300 x 200 pixels, one channel): the polynomial background model of Gradient
/// Removal holds it, and the process warns. Without nebula, the gradient and the noise alone.
Image filled_nebula_image(bool nebula = true);

/// The bytes of a monolithic XISF file of grey 2 x 2 images of 32-bit floating point, one per
/// id (an empty id gives an image without one), their samples i / 16 for the image at index i.
/// The id "complex" makes that image complex (Complex32), which the program cannot read.
std::string xisf_unit_of(const std::vector<std::string>& ids);

/// What a session needs: a thread pool, a log and the GPU devices.
struct SessionEnvironment {
    explicit SessionEnvironment(GpuDeviceOptions options = {});
    ~SessionEnvironment();

    SessionEnvironment(const SessionEnvironment&) = delete;
    SessionEnvironment& operator=(const SessionEnvironment&) = delete;
    SessionEnvironment(SessionEnvironment&&) = delete;
    SessionEnvironment& operator=(SessionEnvironment&&) = delete;

    /// A session for the image, owned by the caller.
    std::unique_ptr<ImageSession> session(Image image,
                                          const QString& name = QStringLiteral("test.fits"));

    QThreadPool pool;
    Log log;
    std::shared_ptr<GpuDevicePool> devices;
};

/// The accent scheme a run of the tests is asked for by the environment variable
/// STARBENCH_TEST_ACCENT ("teal" or "violet"), so that the whole suite can be run in each scheme;
/// none if it is not set.
[[nodiscard]] std::optional<AccentScheme> test_accent_scheme();

/// The theme a run of the tests is asked for by the environment variable STARBENCH_TEST_THEME
/// ("dark" or "light"), so that the whole suite can be run in each theme; none if it is not set.
[[nodiscard]] std::optional<Theme> test_theme();

/// Settings of a test: a settings file and a history folder of their own in the test output
/// directory (never the user's settings or cache), applied to the history storage of the process
/// unless another is given. The storage of the process gets its default settings back when the
/// test settings are destroyed. The labelled buttons of the first tool bar (main_tool_bar.h) are
/// switched off in them, and they hold the accent scheme of test_accent_scheme() and the theme of
/// test_theme() if there are.
struct TestSettings {
    explicit TestSettings(const QString& name,
                          std::optional<std::optional<QString>> folder_of_this_run = std::nullopt,
                          HistoryStorage storage = HistoryStorage::shared());
    ~TestSettings();

    TestSettings(const TestSettings&) = delete;
    TestSettings& operator=(const TestSettings&) = delete;
    TestSettings(TestSettings&&) = delete;
    TestSettings& operator=(TestSettings&&) = delete;

    /// The directory of the test's files.
    std::filesystem::path directory;
    /// The default history folder: "history" in directory.
    QString history_folder;
    QSettings store;
    Settings settings;
};

/// Gives every screen this available room while it lives (FloatingProcessWindow::
/// set_room_for_tests): the offscreen platform has one screen of 800 by 600 pixels, while the
/// tests of the windows that float above the main window ask for the screens users have.
struct ScreenRoom {
    explicit ScreenRoom(const QRect& room);
    ~ScreenRoom();

    ScreenRoom(const ScreenRoom&) = delete;
    ScreenRoom& operator=(const ScreenRoom&) = delete;
    ScreenRoom(ScreenRoom&&) = delete;
    ScreenRoom& operator=(ScreenRoom&&) = delete;
};

/// Answers the program's requests for files or a folder (file_dialogs.h) while it lives: notes
/// each request and gives the answer set, or cancels. The hook of the run, which cancels, comes
/// back after it.
struct FileRequests {
    FileRequests();
    ~FileRequests();

    FileRequests(const FileRequests&) = delete;
    FileRequests& operator=(const FileRequests&) = delete;
    FileRequests(FileRequests&&) = delete;
    FileRequests& operator=(FileRequests&&) = delete;

    std::vector<file_dialogs::Request> requests;
    /// The answer to the next requests; none cancels.
    file_dialogs::Answer answer;

  private:
    file_dialogs::Hook kept_;
};

/// The height a tool window's frame follows: what its contents need at its width, no more than
/// the room between its top and the lower edge of its room (the workspace while the workspace
/// holds it, its screen while it floats) as far as the contents give way.
int fitted_height(FloatingProcessWindow& floating);

/// Drags the data over the widget and drops it there, as Qt delivers a drag and drop; returns the
/// action of the drop, or nothing if the widget did not take it.
std::optional<Qt::DropAction> drag_and_drop(QWidget& target, const QMimeData& data,
                                            QPoint point = {10, 10});

/// Where the lower edge of a widget lies on the desktop, below it.
int bottom_on_desktop(const QWidget& widget);

/// The widget that stands for a parameter in a form or window: its control, named by its
/// identifier; for a point list that is one target of a process's curves
/// (PointListParameter::stage), the target's button below the shared editor; nullptr for the
/// choice that names the target of the first such list (acts_on of Curves), which the window
/// keeps without a control. nullptr as well where nothing is found.
QWidget* parameter_widget(const QWidget& parent, const ProcessDeclaration& declaration,
                          const ParameterDeclaration& parameter);

/// Whether a parameter is the choice that names the target of a process's curves, which has no
/// control (see parameter_widget).
bool chooses_curve_target(const ProcessDeclaration& declaration,
                          const ParameterDeclaration& parameter);

/// Whether a form shows no control for the parameter: the choice that names the target of a
/// process's curves, and a text the process settles itself (TextParameter::settled, the kept
/// curves of Dual-Band Separation).
bool has_no_control(const ProcessDeclaration& declaration, const ParameterDeclaration& parameter);

/// The image after applying the process with the parameters on the CPU.
Image applied(const Image& image, const Process& process, const ParameterSet& parameters);

/// The image of a document after the step of the process: applied, or the image unchanged for a
/// process that makes a selection (its result, applied, becomes the selection).
Image image_after(const Image& image, const Process& process, const ParameterSet& parameters);

/// Whether the GPU result agrees with the CPU result within the tolerance: NaN where the other
/// is NaN, the same infinity, finite samples within tolerance.
bool within_tolerance(const Image& cpu, const Image& gpu, double tolerance);

/// How the status line of the main window shows the hint of the active tool at rest: on one
/// line at the bottom of the window, whole where it fits, cut with an ellipsis and whole in the
/// tooltip where it does not.
struct HintShown {
    /// The status line, at the bottom inside the window, has the text of SelectionTools::hint as
    /// its hint; while it shows the hint (no message or explanation), it shows it as it should.
    bool shown = false;
    /// Whether the hint fits the width of the line.
    bool fits = false;
    /// Whether the whole text can be read: in the line, or in its tooltip.
    [[nodiscard]] bool whole() const { return shown; }
};
[[nodiscard]] HintShown hint_shown(const MainWindow& window, const SelectionTools& tools);

} // namespace starbench::app::test

/// Texts in test failures.
template <> struct Catch::StringMaker<QString> {
    static std::string convert(const QString& text) { return '"' + text.toStdString() + '"'; }
};

/// Rectangles in test failures: x, y, width and height.
template <> struct Catch::StringMaker<QRect> {
    static std::string convert(const QRect& rect) {
        return '(' + std::to_string(rect.x()) + ", " + std::to_string(rect.y()) + ", " +
               std::to_string(rect.width()) + " x " + std::to_string(rect.height()) + ')';
    }
};
