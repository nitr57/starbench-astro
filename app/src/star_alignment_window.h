// SPDX-License-Identifier: GPL-3.0-or-later

// Star Alignment accepts both files and named open images. At run start the GUI thread
// snapshots each chosen render and its document header. The worker never needs a session.
// Completed results go to files or, together on success, to new unsaved image windows.
// A registration record needs persistent frame files. Icons keep open images by name.
//
// At the right are the options, in sections as a process window has them (Stars, Matching,
// Resampling, Frame Acceptance, Output) and the suffix; options that the choices made do not use
// are disabled. The line below the options says what keeps the run from starting, and after a
// run what it did. The command row holds Keep as Icon, the output folder with Choose..., and the
// one primary button, Align, at its right; while it runs, its progress and Cancel take its
// place. The line at the bottom explains the control under the pointer.
//
// The run is on a thread of the pool; Cancel stops it as soon as the engine can, and closing the
// window cancels it: results finished before stay, none is left half written. Its report goes to
// the console as well.
//
// The options, with the suffix, are kept in the program's settings as they change, in the text
// form of the process icon file (ParameterSet::to_text), and come back when the window opens
// again. Only the icon keeps the frame list, the reference image name, the output folder and
// the choice of new windows as the destination. File batches default to the last file output.

#pragma once

#include "command_icons.h"
#include "open_image_input.h"
#include "running_work.h"
#include "star_alignment_run.h"
#include "steady_text.h"

#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <cstddef>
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

class StarAlignmentWindow : public QWidget, public CommandIconWindow, public RunningWork {
    Q_OBJECT

  public:
    [[nodiscard]] std::shared_ptr<const AlignmentSource> last_alignment() const {
        return last_alignment_;
    }

    /// The columns of the list of frames.
    enum Column {
        used_column,
        frame_column,
        stars_column,
        fwhm_column,
        pairs_column,
        rms_column,
        shift_column,
        rotation_column,
        result_column,
        column_count
    };

    /// pool runs the alignment; log is the program's console; store keeps the options (none: the
    /// window starts with the defaults and keeps nothing).
    StarAlignmentWindow(QThreadPool& pool, Log& log, QSettings* store = nullptr,
                        QWidget* parent = nullptr);
    ~StarAlignmentWindow() override;

    StarAlignmentWindow(const StarAlignmentWindow&) = delete;
    StarAlignmentWindow& operator=(const StarAlignmentWindow&) = delete;
    StarAlignmentWindow(StarAlignmentWindow&&) = delete;
    StarAlignmentWindow& operator=(StarAlignmentWindow&&) = delete;

    /// Adds the files, and the image files in the folders, at the end of the list; files in the
    /// list already are left out. Returns how many were added.
    int add_files(const QStringList& paths);
    /// Adds open images once each, in the order given.
    int add_open_images(const QStringList& names);
    /// Removes the frames at the rows.
    void remove_frames(std::vector<int> rows);
    /// Marks the frame at the row as the reference.
    void set_reference(int row);
    /// Whether the frame at the row is used.
    void set_used(int row, bool used);

    /// The paths or session names of the frames in the list, in its order.
    [[nodiscard]] QStringList frames() const;
    [[nodiscard]] int reference() const noexcept { return reference_; }
    [[nodiscard]] bool used(int row) const;

    [[nodiscard]] QString output_folder() const;
    void set_output_folder(const QString& folder);

    /// The engine's options and output as the window has them now.
    [[nodiscard]] RegistrationOptions options() const;
    [[nodiscard]] RegistrationOutput output() const;
    /// What keeps the alignment from running, for the user; empty if nothing does.
    [[nodiscard]] QString problem() const;

    /// Where runs resample the frames: source gives the device chosen when a run starts (the
    /// Device menu). Without a source, the CPU.
    void set_device_source(std::function<IntegrationDevice()> source) {
        device_source_ = std::move(source);
    }

    /// Where the window finds the open images (the main window's).
    void set_open_sessions(OpenSessions sessions);
    /// The open images changed: an open image chosen as the reference follows.
    void open_images_changed();

    /// Starts the alignment, as Align does; false if there is a problem or it runs already.
    bool run();
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// The run, until it is cancelled (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override;
    void end_work() override;
    /// The report of the last run that finished, if there was one.
    [[nodiscard]] const std::optional<RegistrationReport>& report() const noexcept {
        return report_;
    }

    // Process icons (command_icons.h): the options, the suffix, the frames and the output
    // folder.
    [[nodiscard]] const IconCommand& icon_command() const override;
    [[nodiscard]] ProcessIcon icon() const override;
    bool load_icon(const ProcessIcon& icon, IconMissing& missing) override;
    [[nodiscard]] ProcessIconHandle* keep_button() const override { return keep_button_; }

    // The parts, for tests and for driving the window from outside.
    [[nodiscard]] ParameterForm& form() const noexcept { return *form_; }
    [[nodiscard]] QLineEdit* suffix_field() const noexcept { return suffix_field_; }
    [[nodiscard]] QLineEdit* folder_field() const noexcept { return folder_field_; }
    [[nodiscard]] QTableWidget* table() const noexcept { return table_; }
    [[nodiscard]] QPushButton* add_files_button() const noexcept { return add_files_button_; }
    [[nodiscard]] QPushButton* add_folder_button() const noexcept { return add_folder_button_; }
    [[nodiscard]] QPushButton* remove_button() const noexcept { return remove_button_; }
    [[nodiscard]] QPushButton* reference_button() const noexcept { return reference_button_; }
    [[nodiscard]] QPushButton* browse_button() const noexcept { return browse_button_; }
    [[nodiscard]] QPushButton* run_button() const noexcept { return run_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] QProgressBar* progress_bar() const noexcept { return progress_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_label_; }
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }

  signals:
    /// A run ended: done, failed or cancelled.
    void run_finished();
    /// One successfully aligned frame for a new unsaved image, in list order.
    void image_made(std::shared_ptr<starbench::Image> image, const QString& base);
    /// Keep as Icon was clicked.
    void keep_as_icon_requested();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

  private:
    struct Frame {
        QString path;
        bool used = true;
        /// What the last run did with it, if the frame was in it.
        std::optional<RegisteredFrame> result;
        OpenImageChoice image = {};
    };

    void choose_files();
    void choose_open_images();
    [[nodiscard]] std::filesystem::path frame_key(std::size_t row) const;
    void choose_folder();
    void choose_output_folder();
    void fill_table();
    void update_state();
    void show_explanation(const QString& text);
    void show_message(const QString& text, bool problem = false);
    void watch_for_help(QWidget* widget, const QString& text);
    void restore_options();
    void store_options() const;
    [[nodiscard]] std::vector<int> selected_rows() const;
    void run_done(const StarAlignmentOutcome& outcome, const std::vector<int>& rows);

    /// The open image of Reference image, looked up among the open images now.
    [[nodiscard]] OpenImageChoice reference_image() const;

    QThreadPool& pool_;
    Log& log_;
    QSettings* store_;
    OpenSessions open_sessions_;
    std::function<IntegrationDevice()> device_source_;
    /// The open image last chosen as the reference, followed when it is renamed.
    OpenImageChoice reference_choice_;
    /// Names at run start, even if an image was renamed or closed meanwhile.
    QStringList result_names_;
    QString run_reference_;
    /// What the engine calls that image in the place of a path, for its messages.
    QString run_reference_key_;
    std::vector<Frame> frames_;
    int reference_ = 0;
    bool running_ = false;
    bool filling_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::optional<RegistrationReport> report_;
    std::shared_ptr<const AlignmentSource> last_alignment_;
    /// What the last run did, shown while nothing keeps the next one from running.
    QString result_message_;
    bool result_problem_ = false;

    QTableWidget* table_ = nullptr;
    QLabel* count_label_ = nullptr;
    QPushButton* add_images_button_ = nullptr;
    QPushButton* add_files_button_ = nullptr;
    QPushButton* add_folder_button_ = nullptr;
    QPushButton* browse_files_button_ = nullptr;
    QPushButton* remove_button_ = nullptr;
    FrameReviewButtons* review_buttons_ = nullptr;
    QPushButton* reference_button_ = nullptr;
    ParameterForm* form_ = nullptr;
    QLineEdit* suffix_field_ = nullptr;
    SteadyText* message_label_ = nullptr;
    ProcessIconHandle* keep_button_ = nullptr;
    QLineEdit* folder_field_ = nullptr;
    QPushButton* browse_button_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    HelpTip* explanation_ = nullptr;
};

} // namespace starbench::app
