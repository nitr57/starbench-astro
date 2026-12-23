// SPDX-License-Identifier: GPL-3.0-or-later

// The Local Normalisation window (Process › Preprocessing › Local Normalisation, a command of the
// process catalogue, process_catalogue.h): a window that floats above the main window as a
// process window does and writes the local normalisation data of registered frames into an
// output folder (starbench/local_normalisation.h, local_normalisation_run.h), for Integration.
// It works on files, as Calibration and Integration do, and changes none of the open images.
// Keep as Icon keeps its options, the reference file (an open image by its name, looked up
// again) and the suffix, with the frames (each used or not) and the output folder, as a process
// icon (command_icons.h).
//
// At the left is the list of frames: added with Add Files and Add Folder (image files in the
// folder and its subfolders) or dropped on the window, each with a check box that says whether it
// is used. Set as Reference takes the selected frame as the reference file. After a run the list
// shows each frame's star signal (1 for the best), brightness scale, the stars it came from, the
// range of its offsets, the share of its samples left out as outliers and its status; the frames
// of an integrated reference are marked. At the right are the options, in sections as a process
// window has them (Reference, Model, Outliers, Stars, Samples, Outputs), with the reference file
// and the suffix of the normalised frames below them. The reference file's Choose... has a menu
// of the open images: one chosen there takes the file's place (open_image_input.h), shown as
// "M31 (open image)". Its current render and header are read at start. The line below the
// options says what keeps the run from starting, and after a run what it did. The command row holds
// Keep as Icon at its left, the output folder, and the one primary button, Normalise, at its right;
// while it runs, its progress and Cancel take its place. The line at the bottom explains the
// control under the pointer.
//
// The run takes place on a thread of the pool; Cancel stops it as soon as the engine can, and
// closing the window cancels it; data files written before stay, none half written. Its report
// goes to the console as well.
//
// The options, the reference file, the suffix and the output folder are kept in the program's
// settings under local_normalisation/ as they change and come back when the window opens again;
// the list of frames and an open image chosen as the reference (gone after a restart) are not
// kept there (a process icon keeps them).

#pragma once

#include "frame_workspace.h"

#include "command_icons.h"
#include "local_normalisation_run.h"
#include "open_image_input.h"
#include "running_work.h"
#include "steady_text.h"

#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QLabel;
class QLineEdit;
class QMenu;
class QProgressBar;
class QPushButton;
class QSettings;
class QTableWidget;
class QThreadPool;
class QToolButton;

namespace starbench::app {

class FrameReviewButtons;
class HelpTip;
class Log;
class ParameterForm;

class LocalNormalisationWindow : public QWidget, public CommandIconWindow, public RunningWork {
    Q_OBJECT

  public:
    /// The columns of the list of frames.
    enum Column {
        used_column,
        frame_column,
        weight_column,
        scale_column,
        stars_column,
        offsets_column,
        outliers_column,
        status_column,
        column_count
    };

    /// pool runs the normalisation; log is the program's console; store keeps the options (none:
    /// the window starts with the defaults and keeps nothing).
    LocalNormalisationWindow(QThreadPool& pool, Log& log, QSettings* store = nullptr,
                             QWidget* parent = nullptr);
    ~LocalNormalisationWindow() override;

    LocalNormalisationWindow(const LocalNormalisationWindow&) = delete;
    LocalNormalisationWindow& operator=(const LocalNormalisationWindow&) = delete;
    LocalNormalisationWindow(LocalNormalisationWindow&&) = delete;
    LocalNormalisationWindow& operator=(LocalNormalisationWindow&&) = delete;

    /// Adds the files, and the image files in the folders, at the end of the list; files in the
    /// list already are left out. Returns how many were added.
    int add_files(const QStringList& paths);
    /// Removes the frames at the rows.
    void remove_frames(std::vector<int> rows);
    /// Takes the frame at the row as the reference file.
    void set_reference(int row);
    /// Whether the frame at the row is used.
    void set_used(int row, bool used);

    /// The paths of the frames in the list, in its order.
    [[nodiscard]] QStringList frames() const;
    [[nodiscard]] bool used(int row) const;
    [[nodiscard]] QString output_folder() const;
    void set_output_folder(const QString& folder);
    /// The reference file as given; empty while an open image is chosen.
    [[nodiscard]] QString reference_file() const;
    /// The name of the open image chosen as the reference file; empty while a file or nothing is.
    [[nodiscard]] QString reference_image() const { return reference_image_.name(); }
    /// Takes the open image of the session as the reference file, as its entry in Choose...'s
    /// menu does; the reference becomes File.
    void set_reference_image(ImageSession& session);
    /// Where Choose... finds the open images it offers (the main window's); none without it.
    void set_open_sessions(OpenSessions sessions);
    /// The open images changed: an open image chosen as the reference follows.
    void open_images_changed();

    /// Where runs combine the reference of the best frames: the device of the Device menu when a
    /// run starts. Without a source, the CPU.
    void set_device_source(std::function<IntegrationDevice()> source) {
        device_source_ = std::move(source);
    }

    /// The engine's options as the window has them now.
    [[nodiscard]] LocalNormalisationOptions options() const;
    /// What keeps the run from starting, for the user; empty if nothing does.
    [[nodiscard]] QString problem() const;

    /// Starts the run, as Normalise does; false if there is a problem or it runs already.
    bool run();
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// The run, until it is cancelled (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override;
    void end_work() override;
    /// The report of the last run that finished, if there was one.
    [[nodiscard]] const std::optional<LocalNormalisationReport>& report() const noexcept {
        return report_;
    }

    // Process icons (command_icons.h): the options, the reference file, the suffix, the
    // frames and the output folder.
    [[nodiscard]] const IconCommand& icon_command() const override;
    [[nodiscard]] ProcessIcon icon() const override;
    bool load_icon(const ProcessIcon& icon, IconMissing& missing) override;
    [[nodiscard]] ProcessIconHandle* keep_button() const override { return keep_button_; }

    // The parts, for tests and for driving the window from outside.
    [[nodiscard]] ParameterForm& form() const noexcept { return *form_; }
    [[nodiscard]] QLineEdit* reference_field() const noexcept { return reference_field_; }
    [[nodiscard]] QToolButton* reference_choose_button() const noexcept {
        return reference_browse_button_;
    }
    [[nodiscard]] QLineEdit* suffix_field() const noexcept { return suffix_field_; }
    [[nodiscard]] QLineEdit* folder_field() const noexcept { return folder_field_; }
    [[nodiscard]] QTableWidget* table() const noexcept { return table_; }
    [[nodiscard]] QPushButton* add_files_button() const noexcept { return add_files_button_; }
    [[nodiscard]] QPushButton* add_folder_button() const noexcept { return add_folder_button_; }
    [[nodiscard]] QPushButton* remove_button() const noexcept { return remove_button_; }
    [[nodiscard]] QPushButton* reference_button() const noexcept { return reference_button_; }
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

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

  private:
    FrameWorkspace* workspace_ = nullptr;
    std::function<IntegrationDevice()> device_source_;
    struct Frame {
        QString path;
        bool used = true;
        /// What the last run did with the frame, if it was in it.
        std::optional<NormalisedFrame> result;
        /// Whether it was one of the frames of the last run's reference.
        bool in_reference = false;
    };

    void choose_files();
    void choose_folder();
    void choose_reference();
    void fill_reference_menu();
    /// The reference field as the reference is: the file's path, or the open image.
    void show_reference();
    void choose_output_folder();
    void fill_table();
    void update_state();
    void show_explanation(const QString& text);
    void show_message(const QString& text, bool problem = false);
    void watch_for_help(QWidget* widget, const QString& text);
    void restore_options();
    void store_options() const;
    [[nodiscard]] std::vector<int> selected_rows() const;
    void run_done(const LocalNormalisationOutcome& outcome, const std::vector<int>& rows);

    QThreadPool& pool_;
    Log& log_;
    QSettings* store_;
    std::vector<Frame> frames_;
    bool running_ = false;
    bool filling_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::optional<LocalNormalisationReport> report_;
    /// What the last run did, shown while nothing keeps the next one from running.
    QString result_message_;
    bool result_problem_ = false;

    QTableWidget* table_ = nullptr;
    QLabel* count_label_ = nullptr;
    QPushButton* add_files_button_ = nullptr;
    QPushButton* add_folder_button_ = nullptr;
    QPushButton* browse_files_button_ = nullptr;
    QPushButton* remove_button_ = nullptr;
    FrameReviewButtons* review_buttons_ = nullptr;
    QPushButton* reference_button_ = nullptr;
    ParameterForm* form_ = nullptr;
    QLineEdit* reference_field_ = nullptr;
    QToolButton* reference_browse_button_ = nullptr;
    QMenu* reference_menu_ = nullptr;
    OpenImageChoice reference_image_;
    OpenSessions open_sessions_;
    /// Names of the auxiliary images of the current or last run.
    FrameNames run_names_;
    QLineEdit* suffix_field_ = nullptr;
    SteadyText* message_label_ = nullptr;
    ProcessIconHandle* keep_button_ = nullptr;
    QLineEdit* folder_field_ = nullptr;
    QPushButton* folder_button_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    HelpTip* explanation_ = nullptr;
};

} // namespace starbench::app
