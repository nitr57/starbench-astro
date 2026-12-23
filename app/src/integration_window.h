// SPDX-License-Identifier: GPL-3.0-or-later

// The Integration window (Process › Preprocessing › Integration, a command of the process
// catalogue, process_catalogue.h): a window that floats above the main window as a process window
// does and integrates registered frames into one image (starbench/integration.h,
// integration_run.h). It works on files, as Preprocessing does, and changes none of the open
// images: it has no target line and no preview. Keep as Icon keeps its options and the keyword
// of the weights, with the frames (each used or not, the reference) and the folder of the local
// normalisation data, as a process icon (command_icons.h); such an icon opened again brings them
// back here. What it makes, the integrated image and, if chosen, its two rejection maps, opens as
// new unsaved images, is written into a folder, or both (frame_workspace.h).
//
// At the left is the list of frames: added with Add Files and Add Folder (image files in the
// folder and its subfolders) or dropped on the window, each with a check box that says whether it
// is used, and one marked as the reference (Set as Reference; the first frame added at first).
// After a run the list shows each frame's weight, noise, scale and the share of its samples
// rejected below and above the centre; a frame left out for its weight says so. At the right are
// the options, in sections as a process window has them (Combination, Normalisation, Local
// Normalisation, Rejection, Weights, Outputs, Region), with the keyword of the weights and the
// folder of the local normalisation data below them; options that the choices made do not use
// are disabled, and their help says when they apply. The line below the options says what keeps
// the integration from running, and after a run what it did. The command row holds Keep as Icon at
// its left and the one primary button, Integrate, at its right; while it runs, its progress and
// Cancel take its place. The line at the bottom explains the control under the pointer.
//
// The integration runs on a thread of the pool; Cancel stops it as soon as the engine can, and
// closing the window cancels it. Its report goes to the console as well: the methods, a line per
// frame, the noise of the result and the engine's warnings.
//
// The options, with the keyword of the weights, are kept in the program's settings as they
// change, in the text form of the process icon file (ParameterSet::to_text), and come back when
// the window opens again, also after a restart; the list of frames is not kept there (a process
// icon keeps it). A kept value the declaration no longer accepts is left at its default. The
// folder of the local normalisation data is kept in the settings too.

#pragma once

#include "frame_workspace.h"

#include "command_icons.h"
#include "integration_run.h"
#include "running_work.h"
#include "steady_text.h"

#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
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

class IntegrationWindow : public QWidget, public CommandIconWindow, public RunningWork {
    Q_OBJECT

  public:
    /// The columns of the list of frames.
    enum Column {
        used_column,
        frame_column,
        weight_column,
        noise_column,
        scale_column,
        low_column,
        high_column,
        column_count
    };

    /// pool runs the integration; log is the program's console; store keeps the options (none:
    /// the window starts with the defaults and keeps nothing).
    IntegrationWindow(QThreadPool& pool, Log& log, QSettings* store = nullptr,
                      QWidget* parent = nullptr);
    ~IntegrationWindow() override;

    IntegrationWindow(const IntegrationWindow&) = delete;
    IntegrationWindow& operator=(const IntegrationWindow&) = delete;
    IntegrationWindow(IntegrationWindow&&) = delete;
    IntegrationWindow& operator=(IntegrationWindow&&) = delete;

    /// Adds the files, and the image files in the folders, at the end of the list; files in the
    /// list already are left out. Returns how many were added.
    void set_open_sessions(OpenSessions sessions);
    void open_images_changed();
    int add_files(const QStringList& paths);
    /// Removes the frames at the rows.
    void remove_frames(std::vector<int> rows);
    /// Marks the frame at the row as the reference.
    void set_reference(int row);
    /// Whether the frame at the row is used.
    void set_used(int row, bool used);

    /// The paths of the frames in the list, in its order.
    [[nodiscard]] QStringList frames() const;
    [[nodiscard]] int reference() const noexcept { return reference_; }
    [[nodiscard]] bool used(int row) const;

    /// Where runs reject and combine: source gives the device chosen when a run starts (the
    /// Device menu), devices opens it. Without a source, the CPU.
    void set_device_source(std::function<ComputeChoice()> source,
                           std::shared_ptr<GpuDevicePool> devices);

    /// The engine's options as the window has them now, for the frames used. The local
    /// normalisation data are not read here: local_source says where a run reads them.
    [[nodiscard]] IntegrationOptions options() const;
    /// Where a run reads the frames' local normalisation data.
    [[nodiscard]] LocalNormalisationSource local_source() const;
    /// What keeps the integration from running, for the user; empty if nothing does.
    [[nodiscard]] QString problem() const;

    /// Starts the integration, as Integrate does; false if there is a problem or it runs
    /// already.
    bool run();
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// The run, until it is cancelled (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override;
    void end_work() override;
    /// The report of the last run that finished, if there was one.
    [[nodiscard]] const std::optional<IntegrationReport>& report() const noexcept {
        return report_;
    }

    // Process icons (command_icons.h): the options, the keyword of the weights, the frames
    // and the data folder.
    [[nodiscard]] const IconCommand& icon_command() const override;
    [[nodiscard]] ProcessIcon icon() const override;
    bool load_icon(const ProcessIcon& icon, IconMissing& missing) override;
    [[nodiscard]] ProcessIconHandle* keep_button() const override { return keep_button_; }

    // The parts, for tests and for driving the window from outside.
    [[nodiscard]] ParameterForm& form() const noexcept { return *form_; }
    [[nodiscard]] QLineEdit* keyword_field() const noexcept { return keyword_field_; }
    [[nodiscard]] QLineEdit* local_folder_field() const noexcept { return local_folder_field_; }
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
    /// A run made its images, which are to be opened in the workspace.
    void integrated(std::shared_ptr<starbench::app::IntegratedDocuments> result);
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
    std::function<ComputeChoice()> device_source_;
    std::shared_ptr<GpuDevicePool> devices_;
    struct Frame {
        QString path;
        bool used = true;
        /// The statistics of the last run, if the frame was in it.
        std::optional<IntegratedFrame> statistics;
    };

    void choose_files();
    void choose_folder();
    void fill_table();
    void update_state();
    void show_explanation(const QString& text);
    void show_message(const QString& text, bool problem = false);
    void watch_for_help(QWidget* widget, const QString& text);
    void restore_options();
    void store_options() const;
    [[nodiscard]] std::vector<int> selected_rows() const;
    void run_done(const IntegrationOutcome& outcome, const std::vector<int>& rows);

    QThreadPool& pool_;
    Log& log_;
    QSettings* store_;
    std::vector<Frame> frames_;
    int reference_ = 0;
    bool running_ = false;
    bool filling_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::optional<IntegrationReport> report_;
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
    QLineEdit* keyword_field_ = nullptr;
    QLineEdit* local_folder_field_ = nullptr;
    QPushButton* local_folder_button_ = nullptr;
    SteadyText* message_label_ = nullptr;
    ProcessIconHandle* keep_button_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    HelpTip* explanation_ = nullptr;
};

} // namespace starbench::app
