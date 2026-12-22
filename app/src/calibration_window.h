// SPDX-License-Identifier: GPL-3.0-or-later

// The calibration window (Process › Preprocessing › Calibration, a command of the process
// catalogue, process_catalogue.h): a window that floats above the main window as a process window
// does and calibrates light frames with one set of master bias, dark, flat and flat-dark frames
// (calibrate_frames, starbench/calibration.h) into an output folder, checked before the run. It
// works on files and changes none of the open images: it has no target line and no preview. Keep
// as Icon keeps its settings as a process icon (command_icons.h): the options, the keyword, the
// suffix and the masters (an open image by its name, looked up again), and the lights and the
// output folder; such an icon opened again brings
// them back here. A double-click on a calibrated light opens its result in the workspace.
//
// At its left the list of lights. Above it what adds lights: Add Files..., Add Folder...
// (searched with its subfolders), Browse... and Review...; below it the count, Show (all lights,
// those with remarks, the failed ones), Remove and Clear, so that the row above sets no width the
// window cannot spare. Files and folders dropped anywhere on the window are added
// too; an empty list says so in its middle. The headers of the lights are read as they are added
// (preprocessing::read_frame, 32 files per task on the pool, never on the interface's thread),
// and the list groups them as Preprocessing does, by filter, exposure and night
// (calibration_check.h). Each group's title says at its right how many lights it holds and which
// masters fit it; what does not fit stands below the title, with the way out. Before a run the
// columns are the headers' (filter, exposure, temperature, gain, size); during and after it they
// are the run's (status, result, the dark's factor, the noise, the pedestals), with each light's
// remarks as rows below it in the window's words (calibration_texts.h), those that repeat within
// a group said once. The list's context menu (also Shift+F10) removes a group, calibrates only
// it, opens it in Preprocessing, opens a light or its result, shows it in the File Browser,
// copies its path or removes it (Delete).
//
// At its right the masters: bias, dark, flat and flat-dark, each a file field (the file's name,
// its folder in the tooltip, the cross that clears it) with Choose... (a menu: Choose..., the
// last five masters of the kind, the open images, Clear) and Make... (MakeMasterDialog,
// master_dialog.h), and a quiet line of what its header says. An open image chosen in the menu
// takes the file's place (open_image_input.h): the field says "M31 (open image)", the line below
// it what the image's header says. The run takes a snapshot at start. The results name
// the image. A master dropped on its field goes there; one dropped
// elsewhere is told apart from a light by its header (IMAGETYP or what makes a master,
// preprocessing_frames.h) and put into its field if that is empty. Below them the options in
// sections (calibration_options.h); a folded section says at the right of its title what it holds.
// Notes below Contains the bias and Dark scaling say what Automatic and Optimise give with these
// masters. The defect map and the defect list are rows of the section Cosmetic Correction; the
// section Defects shows only while settings of an earlier version use it.
//
// Below everything the place of fixed height for what keeps the run from starting, what the run
// would do (how many lights, with doubts, left out, existing results), the warnings about the
// masters and the outcome of a run; then the command row: Keep as Icon, Copy Report, Help (?),
// Reset; the output folder (by default "calibrated" next to the first lights, shown in the field
// and taken with Tab) with Choose..., or after a run Open Folder and Add Results to; and
// Calibrate N Lights, the one primary button and the default one, whose place the progress and
// Cancel take while the run goes on. The control under the pointer says what it does in its
// tooltip; the help button's says what calibration does.
//
// The run goes on a thread of the pool; each light shows its outcome as it ends. Cancel stops the
// run as soon as the engine can, and marks as cancelled only the lights not written; closing the
// window cancels it. Results are written under a temporary name and renamed when complete, so a
// cancelled run leaves no partial file. The report goes to the console as well.
//
// The options, with the keyword of the input pedestal and the suffix, are kept in the program's
// settings as they change, in the text form of the process icon file (ParameterSet::to_text),
// and come back when the window opens again, also after a restart; so do the last five masters
// of each kind (files only). The lights, the masters and the output folder are not kept there
// (a process icon keeps them). A kept
// value the declaration no longer accepts is left at its default.

#pragma once

#include "frame_workspace.h"

#include "calibration_check.h"
#include "calibration_options.h"
#include "command_icons.h"
#include "integration_run.h"
#include "open_image_input.h"
#include "running_work.h"
#include "steady_text.h"

#include <starbench/calibration.h>

#include <QElapsedTimer>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

class QComboBox;
class QFileSystemWatcher;
class QGridLayout;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QMenu;
class QProgressBar;
class QPushButton;
class QSettings;
class QSortFilterProxyModel;
class QThreadPool;
class QToolButton;
class QTreeView;

namespace starbench::app {

class BusyIndicator;
class FrameReviewButtons;
class HelpTip;
class Log;
class MakeMasterDialog;
class ParameterForm;
class ProcessHelpView;

namespace calibration {
class LightsModel;
class LightsFilter;
} // namespace calibration

class CalibrationWindow : public QWidget, public CommandIconWindow, public RunningWork {
    Q_OBJECT

  public:
    /// What the list shows (Show below it).
    enum class Shown { all, with_remarks, failed };

    /// pool runs the listing of folders, the reading of headers and the run; log is the
    /// program's console; store keeps the options (none: the window starts with the defaults and
    /// keeps nothing).
    CalibrationWindow(QThreadPool& pool, Log& log, QSettings* store = nullptr,
                      QWidget* parent = nullptr);
    ~CalibrationWindow() override;

    CalibrationWindow(const CalibrationWindow&) = delete;
    CalibrationWindow& operator=(const CalibrationWindow&) = delete;
    CalibrationWindow(CalibrationWindow&&) = delete;
    CalibrationWindow& operator=(CalibrationWindow&&) = delete;

    /// Adds the files, and the image files in the folders, as lights; files in the list already
    /// are left out, and masters (by their headers) are offered to their fields instead. Folders
    /// are searched and headers read on threads of the pool.
    void add_lights(const QStringList& paths);
    /// Whether folders are being searched, headers read or the output folder listed.
    [[nodiscard]] bool reading() const noexcept { return reads_pending_ > 0; }
    /// Removes the lights at the rows (indices into lights()); clears the list.
    void remove_lights(const std::vector<int>& rows);
    void clear_lights();
    [[nodiscard]] QStringList lights() const;

    /// The master's file; empty for none and while an open image is chosen.
    [[nodiscard]] QString master(calibration::Master master) const;
    void set_master(calibration::Master master, const QString& path);
    /// The name of the open image chosen as the master (bias, dark, flat or flat-dark); empty
    /// while a file or nothing is chosen.
    [[nodiscard]] QString master_image(calibration::Master master) const;
    /// Takes the open image of the session as the master (bias, dark, flat or flat-dark) in the
    /// place of a file, as its entry in Choose...'s menu does.
    void set_master_image(calibration::Master master, ImageSession& session);
    /// Where Choose... finds the open images it offers (the main window's); none without it.
    void set_open_sessions(OpenSessions sessions);
    /// The open images changed (one was opened, closed or renamed, or its history moved): the
    /// masters chosen among them follow.
    void open_images_changed();

    /// The output folder typed or chosen; empty for none.
    [[nodiscard]] QString output_folder() const;
    void set_output_folder(const QString& folder);
    /// The folder the field suggests while it is empty: "calibrated" next to the first light's
    /// folder; empty without lights.
    [[nodiscard]] QString suggested_output_folder() const;
    /// The folder a run writes into: the one chosen, else the suggestion.
    [[nodiscard]] QString run_folder() const;

    /// Where Make Master combines the frames: the device source's choice when it starts (the
    /// Device menu); the CPU without a source.
    void set_device_source(std::function<IntegrationDevice()> source) {
        device_source_ = std::move(source);
    }

    /// Everything the window holds, and all of it replaced.
    [[nodiscard]] calibration::Setup setup() const;
    void set_setup(const calibration::Setup& setup);
    /// Sets every option, the keyword and the suffix back to their defaults; the lights, the
    /// masters and the output folder stay. Nothing while a run goes on. The Reset button.
    void reset_settings();

    /// What keeps the run from starting; empty when it can start.
    [[nodiscard]] QStringList problems() const;
    /// What the check before the run found (calibration_check.h).
    [[nodiscard]] const calibration::Check& check() const noexcept { return check_; }
    /// The number of lights a run would calibrate now: those not left out, and with Skip not
    /// those whose result exists.
    [[nodiscard]] int lights_to_calibrate() const;

    /// Starts the run, as Calibrate does; false if it cannot start or runs already. With a
    /// group's key, only the lights of that group. The key is taken by value: the run checks
    /// the lights again first, which replaces check().
    bool run(QString group = {});
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// The run, or that of its Make Master, until it is cancelled (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override;
    void end_work() override;
    /// The report of the last run that ended, if it was not cancelled or stopped as a whole.
    [[nodiscard]] const std::optional<CalibrationReport>& report() const noexcept {
        return report_;
    }
    /// The report as text, for Copy Report.
    [[nodiscard]] QString report_text() const;

    /// Opens Make Master for the master (not the defect map); its master fills the field.
    MakeMasterDialog* make_master(calibration::Master master);

    /// Shows all lights, those with remarks, or those that failed.
    void show_lights(Shown shown);
    /// Removes the lights of the group (calibration::LightGroup::key).
    void remove_group(const QString& key);
    /// The context menu of the list at the index of its model (the view's), as the list opens
    /// it; the caller owns it.
    [[nodiscard]] QMenu* context_menu(const QModelIndex& index);

    // Process icons (command_icons.h): the options, the keyword, the suffix, the masters,
    // the lights and the output folder.
    [[nodiscard]] const IconCommand& icon_command() const override;
    [[nodiscard]] ProcessIcon icon() const override;
    bool load_icon(const ProcessIcon& icon, IconMissing& missing) override;
    [[nodiscard]] ProcessIconHandle* keep_button() const override { return keep_button_; }

    // The parts, for tests.
    [[nodiscard]] ParameterForm& form() const noexcept { return *form_; }
    [[nodiscard]] QTreeView* lights_view() const noexcept { return lights_view_; }
    [[nodiscard]] QLineEdit* master_field(calibration::Master master) const;
    [[nodiscard]] QToolButton* choose_button(calibration::Master master) const;
    [[nodiscard]] QLabel* facts_label(calibration::Master master) const;
    [[nodiscard]] QLineEdit* keyword_field() const noexcept { return keyword_field_; }
    [[nodiscard]] QLineEdit* suffix_field() const noexcept { return suffix_field_; }
    [[nodiscard]] QLineEdit* folder_field() const noexcept { return folder_field_; }
    [[nodiscard]] QPushButton* run_button() const noexcept { return run_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] QPushButton* open_folder_button() const noexcept { return open_folder_button_; }
    [[nodiscard]] QPushButton* add_results_button() const noexcept { return add_results_button_; }
    [[nodiscard]] QToolButton* help_button() const noexcept { return help_button_; }
    [[nodiscard]] QComboBox* show_box() const noexcept { return show_box_; }
    [[nodiscard]] QProgressBar* progress_bar() const noexcept { return progress_; }
    [[nodiscard]] SteadyText* problem_label() const noexcept { return problem_label_; }
    [[nodiscard]] SteadyText* plan_label() const noexcept { return plan_label_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_label_; }
    [[nodiscard]] SteadyText* masters_note() const noexcept { return masters_note_; }
    [[nodiscard]] QLabel* lights_count() const noexcept { return count_label_; }
    [[nodiscard]] QLabel* dark_bias_note() const noexcept { return dark_bias_note_; }
    [[nodiscard]] QLabel* dark_scaling_note() const noexcept { return scaling_note_; }
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }
    /// The window has no credit line: the cosmetic correction's credit is in its help.
    [[nodiscard]] SteadyText* credit_line() const noexcept { return nullptr; }

  signals:
    void master_image_made(calibration::Master kind, const std::shared_ptr<Image>& image,
                           const QString& base);
    /// A calibrated light was double-clicked, or Open Light chosen: the files are to be opened
    /// in the workspace.
    void open_requested(const QStringList& files);
    /// Keep as Icon was clicked.
    void keep_as_icon_requested();
    /// The run ended: done, failed or cancelled.
    void run_finished();
    /// The folders added so far have been searched and their headers read.
    void reading_finished();
    /// Add Results to: the results are to be added to the window of the command identifier.
    void results_requested(const QString& identifier, const QStringList& files);
    /// Open in Preprocessing: the lights and the masters given (by kind: "bias", "dark",
    /// "flat") are to be added to the Preprocessing window.
    void preprocessing_requested(const QStringList& lights,
                                 const std::map<QString, QString>& masters);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

  private:
    FrameWorkspace* workspace_ = nullptr;
    struct MasterRow;

    QWidget* make_lights_part();
    QWidget* make_settings_part();
    void make_master_row(calibration::Master master, QWidget* parent, QGridLayout* grid, int row);
    void watch_for_help(QWidget* widget, const QString& text);
    void show_explanation(const QString& text);
    void show_message(const QString& text, bool problem = false);
    void update_state();
    void update_notes();
    void store() const;
    void choose_folder();
    void choose_master(calibration::Master master);
    void master_changed(calibration::Master master);
    /// The field as its master is: the file's name (its path while it is edited), or the open
    /// image.
    void show_field(MasterRow& row);
    /// Whether the master is given: a file or an open image.
    [[nodiscard]] bool given(calibration::Master master) const;
    /// The masters chosen among the open images.
    [[nodiscard]] std::set<calibration::Master> image_masters() const;
    /// Sets the facts below a master's field; the line is hidden while it is empty.
    void show_facts(MasterRow& row, const QString& text);
    void remember_master(calibration::Master master);
    void fill_choose_menu(calibration::Master master);
    void read_headers(const QStringList& paths);
    void take_dropped_masters(std::vector<preprocessing::Frame>& frames);
    void recheck();
    void leave_run_view();
    /// The problems of a run of the lights given (indices into lights()), or of every light not
    /// left out for none.
    [[nodiscard]] QStringList problems_of(const std::set<std::size_t>* run) const;
    void list_output_folder(bool again = false);
    void list_output_folder_again();
    void list_output_folder_now();
    void watch_output_folder(const QString& folder);
    [[nodiscard]] calibration::MasterFrames master_frames() const;
    [[nodiscard]] std::vector<int> selected_rows() const;
    [[nodiscard]] QStringList result_files() const;
    void frame_done(std::size_t index, const CalibratedFrame& frame);
    void drain_finished_frames();
    void run_done(const CalibrationReport* report, const QString& failure, bool cancelled);

    QThreadPool& pool_;
    Log& log_;
    QSettings* store_;

    calibration::LightsModel* model_ = nullptr;
    calibration::LightsFilter* filter_ = nullptr;
    int reads_pending_ = 0;
    /// Raised to stop the reading of headers still waiting (the list was cleared, the window
    /// closed); each reading has its own.
    std::shared_ptr<std::atomic<bool>> stop_reading_;
    bool running_ = false;
    /// Runs from the start of a run: what a finished run says it took.
    QElapsedTimer run_time_;
    /// Whether the list shows what a run did (its columns, Open Folder, Add Results to) rather
    /// than the headers; until the lights change.
    bool run_view_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    /// The lights of the run, by the engine's index, and the frames that ended and wait for the
    /// list.
    std::vector<std::size_t> run_lights_;
    struct Finished;
    std::shared_ptr<Finished> finished_;
    std::optional<CalibrationReport> report_;
    calibration::Check check_;
    /// The file names in the output folder as last listed, and the folder listed: listed again
    /// when the folder in force or the suffix changes, when the folder changes on disk (watcher_),
    /// when the window is activated and, on the interface's thread, as a run starts.
    QSet<QString> existing_;
    QString listed_folder_;
    int listing_ = 0;
    /// Listings under way, counted in reads_pending_ as well; quiet_listings_ of them list the
    /// folder listed before again, which does not show the window as busy.
    int listings_pending_ = 0;
    int quiet_listings_ = 0;
    QFileSystemWatcher* watcher_ = nullptr;
    QPointer<MakeMasterDialog> master_dialog_;
    std::function<IntegrationDevice()> device_source_;
    OpenSessions open_sessions_;
    /// Names of the auxiliary images of the current or last run.
    FrameNames run_names_;

    QTreeView* lights_view_ = nullptr;
    QLabel* empty_line_ = nullptr;
    QLabel* count_label_ = nullptr;
    BusyIndicator* busy_ = nullptr;
    QComboBox* show_box_ = nullptr;
    QPushButton* remove_button_ = nullptr;
    FrameReviewButtons* review_buttons_ = nullptr;
    QPushButton* clear_button_ = nullptr;
    SteadyText* masters_note_ = nullptr;
    std::map<calibration::Master, std::unique_ptr<MasterRow>> master_rows_;
    ParameterForm* form_ = nullptr;
    QLineEdit* keyword_field_ = nullptr;
    QLabel* keyword_label_ = nullptr;
    QLineEdit* suffix_field_ = nullptr;
    QLabel* dark_bias_note_ = nullptr;
    QLabel* scaling_note_ = nullptr;
    SteadyText* problem_label_ = nullptr;
    SteadyText* plan_label_ = nullptr;
    SteadyText* message_label_ = nullptr;
    ProcessIconHandle* keep_button_ = nullptr;
    QPushButton* copy_button_ = nullptr;
    QToolButton* help_button_ = nullptr;
    ProcessHelpView* help_view_ = nullptr;
    QPushButton* reset_button_ = nullptr;
    QLabel* folder_label_ = nullptr;
    QLineEdit* folder_field_ = nullptr;
    QPushButton* browse_button_ = nullptr;
    QPushButton* open_folder_button_ = nullptr;
    QPushButton* add_results_button_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    HelpTip* explanation_ = nullptr;
    /// Controls that are disabled while the run goes on.
    std::vector<QWidget*> inputs_;
};

} // namespace starbench::app
