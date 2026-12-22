// SPDX-License-Identifier: GPL-3.0-or-later

// The window both Debayer and Cosmetic Correction (Process › Preprocessing, commands of the
// process catalogue, process_catalogue.h) are made of: a window that floats above the main
// window as a process window does and runs one operation on a list of frame files, writing each
// result into an output folder, or on the active image, whose result opens as a new unsaved
// image. DebayerWindow and CosmeticCorrectionWindow (debayer_window.h,
// cosmetic_correction_window.h) give it their options, their texts and their work. Keep as Icon
// keeps the options and the fields (the suffix and the source files a command reads, such as a
// master dark), with the frames and the output folder, as a process icon (command_icons.h); such
// an icon opened again brings them back here.
//
// At the top the credit line of the code or the method the command takes up from another free
// program (process_help.h), where its declaration has credits. At the left the list of frames:
// Add Files..., Add Folder... (searched with its subfolders),
// Remove and Clear above it, and files and folders dropped on the window are added too. Each
// frame is a row with its status, its results and what the run found; a frame's error is its
// row's tooltip. A double-click on a frame that was done opens its results in the workspace. At
// the right the source files, each a field with Choose... and Clear, and the options in sections
// with the suffix among them. Below everything the line that says what keeps the run from
// starting and what a run did, the command row (Keep as Icon; Copy Report, quiet; the output
// folder with Choose...; Apply to Active Image; the one primary button, whose place the progress
// and Cancel take while a run goes on). The control under the pointer explains itself in its
// tooltip (help_tip.h).
//
// A run goes on a thread of the pool; Cancel stops it as soon as the engine can, and closing the
// window cancels it. Results are written under a temporary name and renamed when complete, so a
// cancelled run leaves no partial file. The report goes to the console as well.
//
// The options and the fields are kept in the program's settings as they change, in the text form
// of the process icon file (ParameterSet::to_text), and come back when the window opens again,
// also after a restart; the frames and the output folder are not kept there (a process icon
// keeps them). A kept value the
// declaration no longer accepts is left at its default.

#pragma once

#include "frame_workspace.h"

#include "command_icons.h"
#include "running_work.h"
#include "source_texts.h"
#include "steady_text.h"

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <QElapsedTimer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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

/// What Debayer and Cosmetic Correction share.
namespace frame_batch {

/// Texts of the engine, such as warnings.
[[nodiscard]] QStringList texts(const std::vector<std::string>& lines);

} // namespace frame_batch

/// What Apply to Active Image works on: the active image's pixels (its composite), its header and
/// its name.
struct FrameBatchSource {
    std::shared_ptr<const Image> image;
    std::shared_ptr<const ImageMetadata> header;
    QString name;
};

/// What Apply to Active Image made, to be opened as a new unsaved image named after base, its
/// history starting from origin.
struct FrameBatchImage {
    Image image;
    QString base;
    ImageOrigin origin;
};

class FrameBatchWindow : public QWidget, public CommandIconWindow, public RunningWork {
    Q_OBJECT

  public:
    /// The columns of the list of frames.
    enum Column { frame_column, status_column, result_column, details_column, column_count };

    ~FrameBatchWindow() override;

    FrameBatchWindow(const FrameBatchWindow&) = delete;
    FrameBatchWindow& operator=(const FrameBatchWindow&) = delete;
    FrameBatchWindow(FrameBatchWindow&&) = delete;
    FrameBatchWindow& operator=(FrameBatchWindow&&) = delete;

    /// Adds the files, and the image files in the folders, at the end of the list; files in the
    /// list already are left out. Returns how many were added.
    void set_open_sessions(OpenSessions sessions);
    void open_images_changed();
    int add_files(const QStringList& paths);
    /// Removes the frames at the rows; clears the list.
    void remove_frames(std::vector<int> rows);
    void clear_frames();
    /// The paths of the frames in the list, in its order.
    [[nodiscard]] QStringList frames() const;

    [[nodiscard]] QString output_folder() const;
    void set_output_folder(const QString& folder);
    /// The text of the field with the key (IconCommand::fields), such as the suffix.
    [[nodiscard]] QString field(const QString& key) const;
    void set_field(const QString& key, const QString& text);

    /// What keeps the run from starting; empty when it can start.
    [[nodiscard]] QString problem() const;

    /// Starts the run on the frames, as the primary button does; false if it cannot start or a
    /// run goes on already.
    bool run();
    /// Works on the image of the source (FrameBatchSource) with the options as they are now, as
    /// Apply to Active Image does; false if it cannot start or a run goes on already.
    bool apply_to_image(const FrameBatchSource& source);
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// The run, until it is cancelled (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override;
    void end_work() override;
    /// The report of the last run as text, for Copy Report; empty before the first.
    [[nodiscard]] QString report_text() const { return report_.join(QLatin1Char('\n')); }

    /// Where Apply to Active Image takes its image from: the active image, or nothing (said by
    /// the main window) when there is none.
    void set_active_image_source(std::function<std::optional<FrameBatchSource>()> source) {
        active_source_ = std::move(source);
    }

    // Process icons (command_icons.h): the options, the fields, the frames and the output
    // folder.
    [[nodiscard]] const IconCommand& icon_command() const override { return command_; }
    [[nodiscard]] ProcessIcon icon() const override;
    bool load_icon(const ProcessIcon& icon, IconMissing& missing) override;
    [[nodiscard]] ProcessIconHandle* keep_button() const override { return keep_button_; }

    // The parts, for tests and for driving the window from outside.
    [[nodiscard]] ParameterForm& form() const noexcept { return *form_; }
    [[nodiscard]] QTableWidget* table() const noexcept { return table_; }
    [[nodiscard]] QLineEdit* field_edit(const QString& key) const;
    [[nodiscard]] QLineEdit* folder_field() const noexcept { return folder_field_; }
    [[nodiscard]] QPushButton* run_button() const noexcept { return run_button_; }
    [[nodiscard]] QPushButton* apply_button() const noexcept { return apply_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] QPushButton* copy_button() const noexcept { return copy_button_; }
    [[nodiscard]] QProgressBar* progress_bar() const noexcept { return progress_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_label_; }
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }
    /// The credit line at the top (process_help.h); null for a command without credits.
    [[nodiscard]] SteadyText* credit_line() const noexcept { return credit_line_; }

  signals:
    /// A frame that was done was double-clicked: its results are to be opened in the workspace.
    void open_requested(const QStringList& files);
    /// Apply to Active Image made an image, to be opened as a new unsaved image.
    void image_made(std::shared_ptr<starbench::app::FrameBatchImage> made);
    /// Keep as Icon was clicked.
    void keep_as_icon_requested();
    /// A run ended: done, failed or cancelled.
    void run_finished();

  protected:
    /// The texts of a command, translated by the window that gives them.
    struct Texts {
        /// The primary button ("Debayer").
        QString run;
        /// What the message line says while the list is empty.
        QString no_frames;
        /// The help of the primary button and of Apply to Active Image.
        QString run_help;
        QString apply_help;
        /// The help of each field by key, such as a master dark.
        std::map<QString, QString> field_help;
    };

    /// One frame's outcome, as the list shows it.
    struct FrameOutcome {
        enum class Status { done, failed, not_started };
        Status status = Status::not_started;
        /// The files written; for a frame that failed, those written before the failure, which
        /// stay.
        std::vector<std::filesystem::path> outputs;
        /// What the work found, for the column Details.
        QString details;
        QString error;
        QStringList warnings;
    };

    /// What a run on the frames did.
    struct BatchOutcome {
        std::vector<FrameOutcome> frames;
        /// The line that sums it up ("2 of 3 frames debayered"), and lines before the frames.
        QString summary;
        QStringList lines;
        QStringList warnings;
    };

    /// The work of a run: on a thread of the pool, from the frames, the output folder and the
    /// context; throws for a problem of the whole run.
    using BatchWork = std::function<BatchOutcome(const std::vector<std::filesystem::path>& frames,
                                                 const std::filesystem::path& folder,
                                                 const ExecutionContext& context, const FrameIO& io)>;
    /// The work of Apply to Active Image: on a thread of the pool, from the image with its
    /// header and its name; throws for a problem.
    using ImageWork = std::function<FrameBatchImage(const Image& image, const QString& name,
                                                    const ExecutionContext& context)>;

    /// command: its declaration and fields; the subclass calls build() in its constructor.
    FrameBatchWindow(const IconCommand& command, QThreadPool& pool, Log& log, QSettings* store,
                     QWidget* parent);
    /// Makes the parts; texts are those of the command.
    void build(Texts texts);

    /// What else keeps a run from starting, beyond the frames, the folder and the options.
    [[nodiscard]] virtual QString command_problem() const { return {}; }
    /// The work with the options and fields as they are now.
    [[nodiscard]] virtual BatchWork batch_work() const = 0;
    [[nodiscard]] virtual ImageWork image_work() const = 0;
    /// The options as they are now.
    [[nodiscard]] ParameterSet parameters() const;
    /// A field trimmed, as a path, or nothing when it is empty.
    void capture_sources(FrameIO& io) const;
    [[nodiscard]] std::optional<std::filesystem::path> file_field(const QString& key) const;

    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

  private:
    FrameWorkspace* workspace_ = nullptr;
    std::map<QString, QString> image_fields_;
    void show_source(const QString& key);
    struct Frame {
        QString path;
        std::optional<FrameOutcome> outcome;
    };

    [[nodiscard]] QString settings_key(const char* name) const;
    void choose_files();
    void choose_folder_to_add();
    void choose_output_folder();
    void choose_field_file(const QString& key);
    void fill_table();
    void update_state();
    void show_explanation(const QString& text);
    void show_message(const QString& text, bool problem = false);
    void watch_for_help(QWidget* widget, const QString& text);
    void restore();
    void store() const;
    [[nodiscard]] std::vector<int> selected_rows() const;
    void start(const QString& started);
    void finish(const QString& message, bool problem);

    const IconCommand& command_;
    QThreadPool& pool_;
    Log& log_;
    QSettings* store_;
    Texts texts_;
    std::vector<Frame> frames_;
    bool running_ = false;
    /// Runs from start(): what a finished run says it took.
    QElapsedTimer run_time_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::function<std::optional<FrameBatchSource>()> active_source_;
    /// The report of the last run, line by line.
    QStringList report_;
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
    QPushButton* clear_button_ = nullptr;
    ParameterForm* form_ = nullptr;
    std::map<QString, QLineEdit*> fields_;
    std::vector<QPushButton*> field_buttons_;
    SteadyText* message_label_ = nullptr;
    ProcessIconHandle* keep_button_ = nullptr;
    QPushButton* copy_button_ = nullptr;
    QLineEdit* folder_field_ = nullptr;
    QPushButton* browse_button_ = nullptr;
    QPushButton* apply_button_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    HelpTip* explanation_ = nullptr;
    SteadyText* credit_line_ = nullptr;
};

} // namespace starbench::app
