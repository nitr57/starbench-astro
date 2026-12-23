// SPDX-License-Identifier: GPL-3.0-or-later

// The Drizzle Integration window (Process › Preprocessing › Drizzle Integration, a command of the
// process catalogue, process_catalogue.h): a window that floats above the main window as a
// process window does and drizzles the frames of a registration record (drizzle_frames,
// starbench/drizzle.h, drizzle_run.h) into an output file. It works on files, as Star Alignment
// and Integration do, and changes none of the open images: it has no target line and no
// preview. Keep as Icon keeps its options and the weight keyword, with the record, which of its
// frames are used, the weight-map file and the output file, as a process icon (command_icons.h);
// such an icon opened again brings them back here.
//
// At the top left is the registration record (written by Star Alignment with Destination: Frames
// and record or Record only), chosen with Choose... or dropped on the window, and below it the list
// of its frames: each with a check box that says whether it is used, its stars, their FWHM and
// the residual of its registration from the record, and what the record says of it (registered,
// the reference, failed, left out, or that the file is not there). After a run the list shows
// each frame's weight, the share of its samples rejected and what happened to it: drizzled or
// left out, with the reason in its tip. At the right are the options, in sections as a process
// window has them (Drizzle, Normalisation, Rejection, Weights, Output), the weight keyword and
// the weight-map file; options that the choices made do not use are disabled. The line below
// the options says what keeps the run from starting, and after a run what it did until something
// changes. The command row holds Keep as Icon, the output file with Choose..., and the one primary
// button, Drizzle, at its right; while it runs, its progress and Cancel take its place. The line at
// the bottom explains the control under the pointer.
//
// The run is on a thread of the pool; Cancel stops it as soon as the engine can, and closing the
// window cancels it: no file is written then. Its report goes to the console as well. With Open
// the result, the written image is opened (open_requested).
//
// The options, with the weight keyword, are kept in the program's settings as they change, in
// the text form of the process icon file (ParameterSet::to_text), and come back when the window
// opens again, also after a restart; the record and the files are not kept there (a process icon
// keeps them).

#pragma once

#include "frame_workspace.h"
#include "star_alignment_run.h"

#include "command_icons.h"
#include "drizzle_run.h"
#include "running_work.h"
#include "steady_text.h"

#include <starbench/registration_record.h>

#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSettings;
class QTableWidget;
class QThreadPool;

namespace starbench::app {

class FrameReviewButtons;
class HelpTip;
class Log;
class ParameterForm;

class DrizzleWindow : public QWidget, public CommandIconWindow, public RunningWork {
    Q_OBJECT

  public:
    std::function<std::shared_ptr<const AlignmentSource>()> alignment_source;
    void use_last_alignment();

    /// The columns of the list of frames.
    enum Column {
        used_column,
        frame_column,
        stars_column,
        fwhm_column,
        rms_column,
        weight_column,
        rejected_column,
        result_column,
        column_count
    };

    /// pool runs the drizzle; log is the program's console; store keeps the options (none: the
    /// window starts with the defaults and keeps nothing).
    DrizzleWindow(QThreadPool& pool, Log& log, QSettings* store = nullptr,
                  QWidget* parent = nullptr);
    ~DrizzleWindow() override;

    DrizzleWindow(const DrizzleWindow&) = delete;
    DrizzleWindow& operator=(const DrizzleWindow&) = delete;
    DrizzleWindow(DrizzleWindow&&) = delete;
    DrizzleWindow& operator=(DrizzleWindow&&) = delete;

    /// Reads the record and lists its frames, all used; false, with the problem shown, if it
    /// cannot be read (the list is then empty).
    bool set_record(const QString& path);
    [[nodiscard]] QString record_path() const;
    /// The record read, if one was.
    [[nodiscard]] const std::optional<RegistrationRecord>& record() const noexcept {
        return record_;
    }
    /// Whether the frame at the row is used.
    void set_used(int row, bool used);
    [[nodiscard]] bool used(int row) const;

    [[nodiscard]] QString output_file() const;
    void set_output_file(const QString& path);
    /// The weight map's file: the field, or beside the output file if it is empty.
    [[nodiscard]] QString weight_map_file() const;

    /// Where runs combine the first result: the device of the Device menu when a run starts.
    /// Without a source, the CPU.
    void set_device_source(std::function<IntegrationDevice()> source) {
        device_source_ = std::move(source);
    }

    /// The engine's options as the window has them now.
    [[nodiscard]] DrizzleOptions options() const;
    /// What keeps the drizzle from running, for the user; empty if nothing does.
    [[nodiscard]] QString problem() const;

    /// Starts the drizzle, as Drizzle does; false if there is a problem or it runs already.
    bool run();
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// The run, until it is cancelled (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override;
    void end_work() override;
    /// The report of the last run that finished, if there was one.
    [[nodiscard]] const std::optional<DrizzleReport>& report() const noexcept { return report_; }

    // Process icons (command_icons.h): the options, the weight keyword, the record with
    // the frames used, and the files.
    [[nodiscard]] const IconCommand& icon_command() const override;
    [[nodiscard]] ProcessIcon icon() const override;
    bool load_icon(const ProcessIcon& icon, IconMissing& missing) override;
    [[nodiscard]] ProcessIconHandle* keep_button() const override { return keep_button_; }

    // The parts, for tests and for driving the window from outside.
    [[nodiscard]] ParameterForm& form() const noexcept { return *form_; }
    [[nodiscard]] QLineEdit* record_field() const noexcept { return record_field_; }
    [[nodiscard]] QLineEdit* keyword_field() const noexcept { return keyword_field_; }
    [[nodiscard]] QLineEdit* weight_map_field() const noexcept { return weight_map_field_; }
    [[nodiscard]] QLineEdit* output_field() const noexcept { return output_field_; }
    [[nodiscard]] QTableWidget* table() const noexcept { return table_; }
    [[nodiscard]] QPushButton* record_button() const noexcept { return record_button_; }
    [[nodiscard]] QPushButton* browse_button() const noexcept { return browse_button_; }
    [[nodiscard]] QPushButton* run_button() const noexcept { return run_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] QProgressBar* progress_bar() const noexcept { return progress_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_label_; }
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }

  signals:
    /// A run ended: done, failed or cancelled.
    void run_finished();
    /// Keep as Icon was clicked.
    void keep_as_icon_requested();
    /// A run wrote the result and Open the result is on: the file to open.
    void open_requested(const QStringList& files);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

  private:
    FrameWorkspace* workspace_ = nullptr;
    std::function<IntegrationDevice()> device_source_;
    std::shared_ptr<const AlignmentSource> alignment_;
    QPushButton* alignment_button_ = nullptr;
    struct Frame {
        /// The file where it was found, else as the record names it.
        QString path;
        bool used = true;
        /// Whether the file was found where the record says.
        bool found = false;
        /// What the last run did with it, if the frame was in it.
        std::optional<DrizzledFrame> result;
    };

    void choose_record();
    void choose_output_file();
    void fill_table();
    void update_state();
    /// Something the run depends on changed: what the last run did is no longer shown.
    void inputs_changed();
    void show_explanation(const QString& text);
    void show_message(const QString& text, bool problem = false);
    void watch_for_help(QWidget* widget, const QString& text);
    void restore_options();
    void store_options() const;
    void run_done(const DrizzleOutcome& outcome, const std::vector<int>& rows, bool open);

    QThreadPool& pool_;
    Log& log_;
    QSettings* store_;
    std::optional<RegistrationRecord> record_;
    QString record_error_;
    std::vector<Frame> frames_;
    bool running_ = false;
    bool filling_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::optional<DrizzleReport> report_;
    /// What the last run did, shown while nothing keeps the next one from running.
    QString result_message_;
    bool result_problem_ = false;

    QLineEdit* record_field_ = nullptr;
    QPushButton* record_button_ = nullptr;
    FrameReviewButtons* review_buttons_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* count_label_ = nullptr;
    ParameterForm* form_ = nullptr;
    QLineEdit* keyword_field_ = nullptr;
    QLineEdit* weight_map_field_ = nullptr;
    SteadyText* message_label_ = nullptr;
    ProcessIconHandle* keep_button_ = nullptr;
    QLineEdit* output_field_ = nullptr;
    QPushButton* browse_button_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    HelpTip* explanation_ = nullptr;
};

} // namespace starbench::app
