// SPDX-License-Identifier: GPL-3.0-or-later

// The Preprocessing window (File › Preprocessing...): a window that floats above the main window as
// a process window does, and turns frame files into masters, calibrated and registered lights,
// stacks, colour images and solved results in an output folder, through the engine's preprocessing
// (starbench/preprocessing_arrangement.h, preprocessing_plan.h, preprocessing_run.h: the window
// holds an arrangement, the engine makes its plan, checks it and runs it).
// docs/user/preprocessing.md describes it.
//
// Rail. At the left, a list of the window's pages under three section titles: FRAMES (Frames,
// Masters, Calibration), PROCESSES (Cosmetic Correction, Debayer, Star Alignment, Frame Review,
// Local Normalisation, Integration, Drizzle Integration, Combine Channels, Plate Solve, each with a
// check box that switches the process on or off for all) and RUN (Check, Run). Each row says its
// state quietly at its right ("12 frames", "off", "2 own", "4 stacks", "running 3 of 16"); a row
// whose page has a problem or a warning of the check shows the warning symbol, with the findings in
// its tooltip.
//
// Pages.
// - Frames: Add Files..., Add Folder... and Browse... (the File Browser with the window as its
//   target) add frames, sorted into their kinds by what the engine recognises (IMAGETYP, folder and
//   file names); files and folders can be dropped on the window too. Review... runs Frame Review on
//   the lights, whose rejected lights are removed. The tree holds the kinds, their groups (as the
//   engine groups them: filter, exposure, night, binning ...) and the files, with the filter,
//   exposure, temperature, gain, night and, for lights, the target, which a double-click renames; a
//   file's tooltip says where its kind and values come from. Its menu sets a file's kind (or the
//   header's), uses a master as a finished master or combines it into one, and removes files;
//   below the tree, Remove and Clear (every frame, the settings staying). Keep
//   Apart By chooses header keywords that keep frames apart in groups, in stacks or in both;
//   Exposures Together Within says how far exposures may differ in one stack (a share, seconds or
//   any, chosen or typed). Fine Tuning, folded, switches how frames are recognised: kinds from
//   folder and file names, values from the path, path values before the header, XISF properties as
//   header values.
// - Masters: the masters of the run, made from groups of raw bias, dark and flat frames or given as
//   files, with what is subtracted from the flats (a double-click chooses it); the settings of
//   Masters for all, a kind or one master.
// - Calibration: per group of lights, its dark, flat and bias, each with how it fits (fits, a
//   doubt, missing) and a double-click to choose another (Automatic, a master with the reasons it
//   does not fit, None); below, the calibration path of the chosen group in words. The settings of
//   Calibration for all groups or one group.
// - The processes: what the process does in one line, the table of the groups, targets or stacks it
//   works on (with a switch for each where the process can be off for one of them, the number of
//   own settings, for Star Alignment the reference, chosen in the menu or by a double-click:
//   Automatic, the earlier run's or a light), Settings For (all, or one of them;
//   scoped_parameter_form.h) with All as for All, and the generated form of the process's settings.
//   A process that keeps icons (command_icons.h) has Keep as Icon at the bottom of its page, which
//   keeps the settings shown as an icon of the command, and takes the drop of such an icon on its
//   page, setting the settings shown. Reset Page, at the bottom right of every process's page,
//   sets that process's settings back to the preset's and takes its own settings away.
// - Check: the room the run needs on the drive of the output folder and the room free there, and
//   the findings of the engine's check (make_plan with system_findings) under Problems, Warnings
//   and Notes, each with its place; a double-click or Enter goes to the place.
// - Run: what to do with existing results, intermediate files and the format of the results; the
//   steps of the plan under their processes, with frames, state and time, and the report of the
//   chosen step (a step taken from an earlier run says so, with that run's time); Resume, which
//   goes on with a run into the output folder that was cancelled or did not end (as the engine's
//   record of it says), Copy Report, Show Output Folder and Open Results (the stacks, colour images
//   and solved results, opened as images).
//
// Review before integrating (Frame Review's "Review before integrating", off by default). With it
// on, a run stops once every target is registered and measured, before local normalisation and
// integration (RunStop::continue_review) and opens Frame Review on the first stack by itself, which
// asks first where it shows other frames: the Run page says "Waiting for the review of N stacks"
// with the stack to review, Review... (Frame Review on the stack's registered lights, with the
// stack's rules and the measures the run took, none measured again; its Leave Out leaves the lights
// rejected by hand out of the stack, Arrangement::left_out, and Undo Review takes that back), and
// in Resume's place Continue, which takes reusable steps with Skip and leaves out hand rejections
// even where registrations are made again. The rail's Frame Review
// row reads "waiting". The waiting run is in the record of the output folder, so it waits as well
// after the window or the program was closed. Run with Skip goes on as Continue does. Stacks
// with new lights or changed measures wait again, as do those unavailable for review.
//
// Command row. Load... and Save... read and write an arrangement (version 2 of the engine's format;
// one of the earlier window's version 1 is refused with the engine's reason; the
// logs/arrangement.json of a run's output folder opens that run, with Existing Results Skip), the
// preset chooser (Quick, Balanced, Thorough; "Balanced, changed" with the changes in its tooltip
// once values differ; choosing one sets the values for all and the switches, never own settings,
// and locks nothing), the output folder with Choose..., Reset (every setting, own setting,
// recognition switch and option of the run as a new window has them; the frames, their choices
// and the output folder stay), and Run, the one primary button, whose place the progress and
// Cancel take while the run lasts. While it runs, the pages show what they
// hold but take no change. Above the command row, the first problem of the check (a click goes to
// Check) and the window's messages. The control under the pointer explains itself in its tooltip.
//
// The arrangement is kept in the program's settings as it changes (as JSON of version 2) and comes
// back when the window opens again. Loading another over one that is in no file as it is asks
// first. Closing the window while it runs asks whether to cancel the run.

#pragma once

#include "integration_run.h"
#include "process_icon_file.h"
#include "running_work.h"

#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_run.h>

#include <QElapsedTimer>
#include <QWidget>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSettings;
class QStackedWidget;
class QThreadPool;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace starbench {
class StarCatalogue;
}

namespace starbench::app {

class ElidedLabel;
class FrameReviewButtons;
class HelpTip;
struct FrameReviewRequest;
class Log;
class ProcessIconHandle;
class ScopedParameterForm;
class SectionTitle;
class SteadyText;

class PipelineWindow : public QWidget, public RunningWork {
    Q_OBJECT

  public:
    /// The pages, in the order of the rail.
    enum class Page {
        frames,
        masters,
        calibration,
        cosmetic_correction,
        debayer,
        star_alignment,
        frame_review,
        local_normalisation,
        integration,
        drizzle_integration,
        combine_channels,
        plate_solve,
        check,
        run,
    };

    /// pool reads the headers and runs the plan; log is the program's console; store keeps the
    /// arrangement (none: the window starts empty and keeps nothing).
    PipelineWindow(QThreadPool& pool, Log& log, QSettings* store = nullptr,
                   QWidget* parent = nullptr);
    ~PipelineWindow() override;

    PipelineWindow(const PipelineWindow&) = delete;
    PipelineWindow& operator=(const PipelineWindow&) = delete;
    PipelineWindow(PipelineWindow&&) = delete;
    PipelineWindow& operator=(PipelineWindow&&) = delete;

    // Frames.
    /// Adds the files, and the image files in the folders and their subfolders, as the kind
    /// (none: as recognised) and as a finished master or not (none: as recognised), reading
    /// their headers in the background; files in the list already are left out.
    void add_files(const QStringList& paths,
                   std::optional<::starbench::preprocessing::FrameKind> kind = std::nullopt,
                   std::optional<bool> master = std::nullopt);
    /// Whether headers are being read.
    [[nodiscard]] bool reading() const noexcept { return reads_pending_ > 0; }
    void remove_frames(const QStringList& paths);
    /// Takes every frame off the list, as Clear does; the settings and choices stay.
    void clear_frames();
    /// Sets the kind of the frames (none: as the header says).
    void set_kind(const QStringList& paths,
                  std::optional<::starbench::preprocessing::FrameKind> kind);
    /// Uses the frames as finished masters (true), combines them into one (false), or leaves it
    /// to what they are (none).
    void set_master(const QStringList& paths, std::optional<bool> master);
    /// Names the target of the group of lights.
    void name_target(const std::string& group_key, const QString& name);
    /// Keeps frames apart by the keyword in the scope; none takes the keyword away.
    void keep_apart(const std::string& keyword,
                    std::optional<::starbench::preprocessing::KeepApartScope> scope);

    // Masters and calibration.
    /// The master of the role for the group: a master's identifier, empty for none, or
    /// automatic for none given.
    void choose_master(const std::string& group_key, ::starbench::preprocessing::Role role,
                       const std::optional<std::string>& master);
    /// The reference of the target: a light's path, or the light the run chooses for none.
    void choose_reference(const std::string& target_key, const std::optional<std::string>& light);

    // Settings.
    void set_preset(::starbench::preprocessing::Preset preset);
    void set_process_on(::starbench::preprocessing::ProcessId process, bool on);
    /// Switches the process on or off for one scope only; none follows the switch for all.
    void set_scope_on(::starbench::preprocessing::ProcessId process,
                      const ::starbench::preprocessing::Scope& scope, std::optional<bool> on);
    /// Changes the settings, as the forms do.
    void edit_settings(const std::function<void(::starbench::preprocessing::Settings&)>& edit);
    void set_output_folder(const QString& folder);
    [[nodiscard]] QString output_folder() const;
    void set_run_settings(const ::starbench::preprocessing::RunSettings& run);
    /// Sets the settings of every process (own settings taken away), the recognition switches
    /// and the options of the run back to those of a new window (Balanced), as Reset does; the
    /// frames, their choices, the output folder and the folding of the sections stay.
    void reset_settings();
    /// Sets the settings of the process back to those of the preset chosen and takes its own
    /// settings away, as its page's Reset Page does; its switch stays.
    void reset_process(::starbench::preprocessing::ProcessId process);

    // The arrangement.
    [[nodiscard]] const ::starbench::preprocessing::Arrangement& arrangement() const noexcept {
        return arrangement_;
    }
    /// Takes the arrangement over and reads its frames anew.
    void set_arrangement(::starbench::preprocessing::Arrangement arrangement);
    /// Reads an arrangement file into the window; false, with the reason, if it is refused. The
    /// arrangement of a run in its output folder (logs/arrangement.json beside the run's record)
    /// is read as open_run_folder reads it.
    bool load_arrangement(const QString& file, QString* problem = nullptr);
    /// load_arrangement for a file the user chose: asks first where the arrangement would be
    /// lost with it (arrangement_unsaved).
    bool open_arrangement(const QString& file, QString* problem = nullptr);
    /// Whether the arrangement differs from an empty window's and from what was last saved to a
    /// file or loaded from one, also before the window was opened again.
    [[nodiscard]] bool arrangement_unsaved() const;
    /// Takes the arrangement of the last run into the output folder (resumed_arrangement): its
    /// frames, choices and settings, the folder as the output folder and Existing results Skip,
    /// so that Run goes on with it; false, with the reason, if the folder holds none.
    bool open_run_folder(const QString& folder, QString* problem = nullptr);
    bool save_arrangement(const QString& file, QString* problem = nullptr, bool replace = true);
    /// The frames as read, in the order of the arrangement's.
    [[nodiscard]] const std::vector<::starbench::preprocessing::Frame>& frames() const noexcept {
        return frames_;
    }
    /// The plan of the arrangement as it is now.
    [[nodiscard]] const ::starbench::preprocessing::Plan& plan() const noexcept { return plan_; }
    /// The plan's findings with those the file system gives (system_findings), as Check shows
    /// them.
    [[nodiscard]] std::vector<::starbench::preprocessing::Finding> findings() const;
    /// Checks the plan against the file system in the background, as opening Check does.
    void check_system();

    // Pages.
    void show_page(Page page);
    [[nodiscard]] Page page() const;
    /// Goes to the place of a finding: its page, with its scope chosen.
    void go_to(const ::starbench::preprocessing::Place& place);
    /// The scope the page of the process shows its settings for.
    [[nodiscard]] ::starbench::preprocessing::Scope
    shown_scope(::starbench::preprocessing::ProcessId process) const;
    void show_scope(::starbench::preprocessing::ProcessId process,
                    const ::starbench::preprocessing::Scope& scope);

    // The run.
    /// Where runs combine masters and stacks: the device of the Device menu when a run starts.
    void set_device_source(std::function<IntegrationDevice()> source) {
        device_source_ = std::move(source);
    }
    /// Where the steps of Plate Solve find the star catalogue: the one Plate Solve uses, opened
    /// when a run with such steps starts. Without it those steps are not run.
    void set_catalogue_source(std::function<std::unique_ptr<StarCatalogue>()> source) {
        catalogue_source_ = std::move(source);
    }
    /// What Show Output Folder does with the folder (the system's file manager at first).
    void set_folder_opener(std::function<void(const QString&)> opener) {
        folder_opener_ = std::move(opener);
    }
    /// What closing the window during a run asks: true to cancel the run and close (a question
    /// at first).
    void set_close_question(std::function<bool()> question) {
        close_question_ = std::move(question);
    }
    /// True when preparation has been queued in the background. Later check failures and
    /// execution errors are reported in the window before run_finished is emitted.
    bool run();
    /// Whether the last run into the output folder was cancelled, failed in a step or stopped,
    /// by its record (logs/journal.json) and report (logs/report.json), so that Resume offers to
    /// go on with it.
    [[nodiscard]] bool can_resume() const;
    /// Goes on with that run, as Resume does (Continue where it waits for the review before
    /// integrating): Existing results becomes Skip, so that the run's record decides which steps
    /// are taken from it, and the run starts; false where there is nothing to go on with or the
    /// run does not start.
    bool resume();
    /// The keys of the stacks the last run into the output folder waits for (stopped for the
    /// review before integrating, as its record says), those of the plan; empty where it waits
    /// for none.
    [[nodiscard]] std::vector<std::string> waiting_stacks() const;
    /// Opens Frame Review on the registered lights of the waiting stack, as Review... does;
    /// false where the stack does not wait or has none.
    /// unasked where the run that stopped asks by itself (FrameReviewRequest::unasked).
    bool review_stack(const std::string& stack_key, bool unasked = false);
    /// Stops the run and the step that runs as soon as the engine can, or withdraws a Run that
    /// waits for the content of the frames.
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// The run, also one that waits for the content of the frames, until it is cancelled
    /// (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override;
    void end_work() override { cancel(); }
    /// Whether a Run waits for the content of the frames (Compare frames by content).
    [[nodiscard]] bool run_waiting() const noexcept { return run_when_read_.has_value(); }
    /// The plan of the last run and its reports, as they stand (also while it runs).
    [[nodiscard]] const ::starbench::preprocessing::Plan& run_plan() const noexcept {
        return run_plan_;
    }
    [[nodiscard]] const std::vector<::starbench::preprocessing::StepReport>&
    reports() const noexcept {
        return reports_;
    }
    /// Whether the last run was cancelled.
    [[nodiscard]] bool run_cancelled() const noexcept { return run_cancelled_; }
    /// The stacks the last run of this window stopped for, waiting for their review (its
    /// RunReport::waiting); empty for a run that did not stop.
    [[nodiscard]] const std::vector<std::string>& stopped_for_review() const noexcept {
        return stopped_for_review_;
    }
    /// The report of the last run in the user's language, as Copy Report copies it.
    [[nodiscard]] QString report() const;
    /// The results the last run made that Open Results opens.
    [[nodiscard]] QStringList results() const;

    // Process icons.
    /// The settings of the process for the scope its page shows, as an icon of its command;
    /// none for a process without one.
    [[nodiscard]] std::optional<ProcessIcon>
    icon(::starbench::preprocessing::ProcessId process) const;
    /// Sets the settings shown on the page of the icon's command from the icon; false, with the
    /// reason, if no page takes it.
    bool take_icon(const ProcessIcon& icon, QString* problem = nullptr);

    // The parts, for tests.
    [[nodiscard]] QTreeWidget* rail() const noexcept { return rail_; }
    [[nodiscard]] QPushButton* run_button() const noexcept { return run_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] QPushButton* reset_button() const noexcept { return reset_button_; }
    [[nodiscard]] QPushButton* clear_button() const noexcept { return frames_page_.clear; }
    [[nodiscard]] QPushButton* resume_button() const noexcept { return run_page_.resume; }
    /// Review... and Undo Review of the Frames page.
    [[nodiscard]] FrameReviewButtons* frames_review_buttons() const noexcept {
        return frames_page_.review;
    }
    /// The stack chooser and Review... of the review before integrating on the Run page.
    [[nodiscard]] QComboBox* review_stack_box() const noexcept { return run_page_.review_stack; }
    [[nodiscard]] FrameReviewButtons* review_buttons() const noexcept { return run_page_.review; }
    [[nodiscard]] QComboBox* exposures_box() const noexcept { return frames_page_.stack_exposures; }
    /// The switches of the recognition of frames (Fine tuning of the Frames page), for tests.
    [[nodiscard]] QWidget* recognition_panel() const noexcept { return frames_page_.recognition; }
    [[nodiscard]] QProgressBar* progress() const noexcept { return progress_; }
    /// The time the run has taken so far, beside the progress while a run goes.
    [[nodiscard]] QLabel* elapsed_label() const noexcept { return elapsed_label_; }
    /// The time the last run took, in seconds; 0 before any.
    [[nodiscard]] double run_seconds() const noexcept { return run_seconds_; }
    /// A run's or a step's time as the window writes it: "12 s", "3 min 5 s", "1 h 2 min 5 s".
    [[nodiscard]] static QString run_time_text(double seconds);
    [[nodiscard]] QComboBox* preset_box() const noexcept { return preset_box_; }
    [[nodiscard]] QLineEdit* folder_field() const noexcept { return folder_field_; }
    [[nodiscard]] SteadyText* problem_line() const noexcept { return problem_line_; }
    [[nodiscard]] SteadyText* message_line() const noexcept { return message_line_; }
    [[nodiscard]] QTreeWidget* frames_view() const noexcept { return frames_page_.view; }
    [[nodiscard]] QTreeWidget* findings_view() const noexcept { return check_.view; }
    [[nodiscard]] QTreeWidget* steps_view() const noexcept { return run_page_.steps; }
    [[nodiscard]] QPlainTextEdit* step_report_view() const noexcept { return run_page_.report; }
    [[nodiscard]] QTreeWidget* scope_view(::starbench::preprocessing::ProcessId process) const;
    [[nodiscard]] QComboBox* scope_box(::starbench::preprocessing::ProcessId process) const;
    [[nodiscard]] ScopedParameterForm*
    settings_form(::starbench::preprocessing::ProcessId process) const;
    [[nodiscard]] ProcessIconHandle*
    keep_button(::starbench::preprocessing::ProcessId process) const;
    [[nodiscard]] QWidget* page_widget(Page page) const;
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }

  signals:
    /// Open Results: the files to open as images.
    void open_requested(const QStringList& paths);
    /// Keep as Icon on a process's page.
    void keep_as_icon_requested(const ProcessIcon& icon);
    void run_finished();
    void reading_finished();
    void inspection_finished();

  protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    struct RunFeed;
    /// The steps of the progress bar.
    static constexpr int progress_steps = 1000;
    struct FramesPage {
        QWidget* page = nullptr;
        QTreeWidget* view = nullptr;
        ElidedLabel* count = nullptr;
        QPushButton* clear = nullptr;
        QToolButton* keep_apart = nullptr;
        ElidedLabel* kept_apart = nullptr;
        QComboBox* stack_exposures = nullptr;
        FrameReviewButtons* review = nullptr;
        /// Fine tuning: the recognition of the frames, folded at first.
        SectionTitle* fine_tuning = nullptr;
        QWidget* recognition = nullptr;
        QCheckBox* kind_from_path = nullptr;
        QCheckBox* path_values = nullptr;
        QCheckBox* path_before_header = nullptr;
        QCheckBox* xisf_properties = nullptr;
        std::vector<QWidget*> adding;
    };
    /// The page of a process: Masters, Calibration and the processes of the rail.
    struct ProcessPage {
        ::starbench::preprocessing::ProcessId process{};
        QWidget* page = nullptr;
        QTreeWidget* scopes = nullptr;
        QComboBox* scope_box = nullptr;
        QPushButton* as_for_all = nullptr;
        ScopedParameterForm* form = nullptr;
        ProcessIconHandle* keep = nullptr;
        QPushButton* reset = nullptr;
        /// The calibration path of the chosen group (Calibration).
        QLabel* path = nullptr;
        /// The scopes of the chooser, in its order after All.
        std::vector<std::vector<::starbench::preprocessing::Scope>> choices;
    };
    struct CheckPage {
        QWidget* page = nullptr;
        QLabel* room = nullptr;
        QTreeWidget* view = nullptr;
    };
    struct RunPage {
        QWidget* page = nullptr;
        QComboBox* existing = nullptr;
        QComboBox* intermediates = nullptr;
        QComboBox* format = nullptr;
        QCheckBox* compare = nullptr;
        SteadyText* summary = nullptr;
        QTreeWidget* steps = nullptr;
        QPlainTextEdit* report = nullptr;
        QPushButton* copy = nullptr;
        QPushButton* show_folder = nullptr;
        QPushButton* resume = nullptr;
        QPushButton* open_results = nullptr;
        /// The review before integrating: the waiting stack to review, and Review....
        QLabel* review_label = nullptr;
        QComboBox* review_stack = nullptr;
        FrameReviewButtons* review = nullptr;
    };
    /// The last run into the output folder, as its record says (look_at_earlier_run).
    struct EarlierRun {
        /// Whether it was cancelled, failed in a step or stopped while a step ran.
        bool unfinished = false;
        /// The steps of the plan a run with Skip would take from it, of all.
        std::size_t taken = 0;
        std::size_t steps = 0;
        /// The reference it chose for each target, by the target's key: the light as added.
        std::map<std::string, std::string> references;
    };

    // Building (pipeline_window.cpp and the files of the pages).
    void build_rail();
    void build_frames_page();
    void build_process_page(::starbench::preprocessing::ProcessId process);
    void build_check_page();
    void build_run_page();
    QWidget* build_command_row();

    // State.
    /// Makes the plan anew from the arrangement and the frames read, and shows it.
    void replan(bool check_if_visible = true);
    /// Remakes the plan once the events waiting are handled.
    void replan_soon();
    /// The arrangement changed: the plan anew, the settings kept.
    void arrangement_changed(bool marks_only = false);
    void store_arrangement();
    /// The arrangement is in a file as it is now.
    void note_arrangement_in_file();
    /// The recognition options of the Fine tuning changed: the frames are read again.
    void set_recognition(const ::starbench::preprocessing::RecognitionOptions& options);
    /// Compute reuse off the UI thread. Only the most recent request may update the window.
    void look_at_earlier_run(bool finishing = false);
    void clear_earlier_run();
    /// The stack chosen for Review... on the Run page; empty for none.
    [[nodiscard]] std::string chosen_review_stack() const;
    /// The registered lights of a stack of the plan, those there, in its order.
    [[nodiscard]] QStringList stack_lights(const std::string& stack_key);
    void review_unavailable();
    /// What Frame Review is to know before it shows a stack: its rules, the measures of its
    /// lights from the record, and the lights left out by hand as rejected by hand.
    void prepare_review(const std::string& stack_key, FrameReviewRequest& request) const;
    /// Takes the marks by hand of the stack's lights from Frame Review: the lights rejected by
    /// hand are left out of the stack, the others go in; how many changed.
    int take_review(const std::string& stack_key);
    /// With Compare frames by content: whether the content of every frame is read; else reads
    /// it in the background, so that the window does not wait, and checks again (and runs, where
    /// Run asked) once it is.
    bool contents_ready();
    /// Withdraws a Run that waits for the content of the frames, saying why (nothing where none
    /// waits).
    void withdraw_run(const QString& why);
    /// Gives back the frames of the list before that are not in it now, at their places; every
    /// other change since stays (Undo Review).
    void restore_frames(const std::vector<::starbench::preprocessing::ArrangedFrame>& before);
    /// The free room on the drive of the output folder, where it can be told.
    static std::optional<std::uint64_t> free_room(std::filesystem::path folder);
    void restore_arrangement();
    /// Reads the headers of the frames at the indices, in the background.
    void read_frames(std::vector<std::size_t> indices);
    void read_done();
    [[nodiscard]] std::optional<std::size_t> frame_index(const std::string& path) const;
    /// The kinds and master choices of the arrangement into the frames read.
    void sync_choices();

    // Showing.
    void refresh_all();
    void refresh_rail();
    void refresh_frames();
    void refresh_process(ProcessPage& page);
    void refresh_masters_table(ProcessPage& page);
    void refresh_calibration_table(ProcessPage& page);
    void refresh_calibration_path(ProcessPage& page);
    void refresh_check();
    void refresh_run_page();
    void refresh_preset();
    void refresh_problem();
    void refresh_running();
    /// Shows the scope chosen in the page's chooser in its form.
    void show_chosen_scope(ProcessPage& page);
    /// The scopes the plan has for the process, the wider first for each.
    [[nodiscard]] std::vector<std::pair<QString, std::vector<::starbench::preprocessing::Scope>>>
    scope_choices(::starbench::preprocessing::ProcessId process) const;
    /// The settings of a form edited.
    void form_edited(ProcessPage& page);
    void show_message(const QString& text, bool problem = false);
    void show_explanation(const QString& text);
    void watch_for_help(QWidget* widget, const QString& text);

    // The pages' menus and choices.
    void frames_menu(const QPoint& point);
    void choose_master_menu(QTreeWidgetItem* item, int column);
    void scope_menu(ProcessPage& page, const QPoint& point);
    /// The choices of a target's reference: Automatic, that of the earlier run into the output
    /// folder where its record has one, and each light.
    void add_reference_choices(QMenu& menu, const std::string& target);
    /// The page a finding's place is on.
    [[nodiscard]] Page page_of_place(const ::starbench::preprocessing::Place& place) const;
    [[nodiscard]] ProcessPage* page_of(::starbench::preprocessing::ProcessId process);
    [[nodiscard]] const ProcessPage* page_of(::starbench::preprocessing::ProcessId process) const;
    /// The files and folders a drop carries.
    [[nodiscard]] static QStringList dropped_files(const QDropEvent& event);

    // Arrangement files.
    void choose_load();
    void choose_save();
    void choose_output_folder();

    // The run.
    void start_plan(::starbench::preprocessing::Plan plan);
    void poll_run();
    void finish_run();
    void show_finished_run();
    [[nodiscard]] double run_fraction() const;

    QThreadPool& pool_;
    Log& log_;
    QSettings* store_;

    ::starbench::preprocessing::Arrangement arrangement_;
    /// The arrangement as it was last saved or loaded; none if that is not known. And that of a
    /// window without frames and changes.
    std::optional<::starbench::preprocessing::Arrangement> arrangement_in_file_;
    ::starbench::preprocessing::Arrangement empty_arrangement_;
    std::vector<::starbench::preprocessing::Frame> frames_;
    ::starbench::preprocessing::Plan plan_;
    std::vector<::starbench::preprocessing::Finding> system_findings_;
    /// The free room on the output folder's drive, measured with the system's findings.
    std::optional<std::uint64_t> free_bytes_;
    std::optional<EarlierRun> earlier_;
    std::size_t inspection_ = 0;
    std::size_t system_check_ = 0;
    std::optional<::starbench::preprocessing::JournalRun> latest_run_;
    struct WaitingStack {
        std::map<QString, std::string> raw;
        std::map<QString, std::string> stamps;
        QStringList files;
        QStringList filters;
        QString rules;
        bool per_filter = false;
        std::map<QString, ::starbench::preprocessing::JournalMeasures> numbers;
    };
    std::map<std::string, WaitingStack> reviews_;
    struct Inspection {
        std::optional<EarlierRun> earlier;
        std::optional<::starbench::preprocessing::JournalRun> latest;
        std::map<std::string, WaitingStack> reviews;
        void collect_reviews(const ::starbench::preprocessing::Plan& plan,
                             const ::starbench::preprocessing::ReusePlan& reuse);
    };
    static Inspection inspect_run(::starbench::preprocessing::Plan plan);
    void show_inspection(Inspection inspection);
    /// The stack Review... last showed in Frame Review, whose marks Leave Out takes.
    std::string reviewed_stack_;
    int reads_pending_ = 0;
    using Stamp = std::optional<std::string>;
    std::map<std::string, Stamp> header_stamps_;
    /// Raised when the frames are replaced or read anew, so that reads of the frames before are
    /// dropped.
    int generation_ = 0;
    /// Raised when the list is replaced (set_arrangement) or emptied (Clear) alone, so that a
    /// listing of files in flight then is dropped; frames it adds otherwise are read with the
    /// options of their time.
    int list_generation_ = 0;
    /// The content of the frames is read for Compare frames by content (contents_ready).
    bool reading_contents_ = false;
    /// The arrangement (as its text) whose Run waits for that reading: the run belongs to it and
    /// its output folder, and any change of them, another arrangement or Cancel withdraws it
    /// (withdraw_run).
    std::optional<std::string> run_when_read_;
    int left_as_known_ = 0;
    bool replan_waiting_ = false;
    bool restoring_ = false;

    // The run.
    bool running_ = false;
    /// The steps are over and the record of the run is read, which can take a while on a slow
    /// drive; running_ holds until that is done.
    bool reading_record_ = false;
    bool run_cancelled_ = false;
    QString run_error_;
    std::vector<std::string> stopped_for_review_;
    /// Whether the Run page shows the last run (until the arrangement changes).
    bool run_shown_ = false;
    ::starbench::preprocessing::Plan run_plan_;
    std::vector<::starbench::preprocessing::StepReport> reports_;
    std::vector<double> fractions_;
    std::vector<QElapsedTimer> started_;
    /// Runs from the start of a run; what it showed when the run ended is run_seconds_.
    QElapsedTimer run_timer_;
    double run_seconds_ = 0.0;
    QLabel* elapsed_label_ = nullptr;
    std::vector<std::string> run_log_;
    std::shared_ptr<std::atomic<bool>> cancel_flag_;
    std::shared_ptr<RunFeed> feed_;
    QTimer* poll_timer_ = nullptr;
    std::function<IntegrationDevice()> device_source_;
    std::function<std::unique_ptr<StarCatalogue>()> catalogue_source_;
    std::function<void(const QString&)> folder_opener_;
    std::function<bool()> close_question_;

    // Parts.
    QTreeWidget* rail_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QPushButton* load_button_ = nullptr;
    QPushButton* save_button_ = nullptr;
    QComboBox* preset_box_ = nullptr;
    QLineEdit* folder_field_ = nullptr;
    QPushButton* folder_button_ = nullptr;
    QPushButton* reset_button_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    QProgressBar* progress_ = nullptr;
    SteadyText* problem_line_ = nullptr;
    SteadyText* message_line_ = nullptr;
    HelpTip* explanation_ = nullptr;
    FramesPage frames_page_;
    std::map<::starbench::preprocessing::ProcessId, ProcessPage> processes_;
    CheckPage check_;
    RunPage run_page_;
    std::map<Page, QWidget*> page_widgets_;
    std::map<Page, QTreeWidgetItem*> rail_items_;
    bool refreshing_ = false;
    /// The page whose form the user is editing: its form is not set again from the plan.
    const ProcessPage* edited_page_ = nullptr;
};

} // namespace starbench::app
