// SPDX-License-Identifier: GPL-3.0-or-later

// Frame Review: a tool window for looking through many frames quickly before they are stacked,
// all at one zoom, position and stretch, to find those with clouds, trails, wind or lost guiding
// and leave them out. There is one in the program. It is opened by its entry in the Processes
// panel and the Process menu (process_catalogue.h), from the File Browser (its selected files, or
// the image files of the folder shown) and from Review... of every list of frames
// (frame_review_link.h). It changes no file but by Move Rejected Files, which asks first.
//
// Two kinds of list. The review shows either a list of its own or the list of a window of frames.
// - Its own list. Opened from its entry the first time, it is empty and says what to do. Frames
//   come in by Add Files..., Add Folder... (the image files of the folder and its subfolders,
//   found as the windows of frames find them: preprocessing::image_files, the folder remembered
//   under "frame_folders/frame_review"), by files and folders dropped on the window, and by
//   Review... of the File Browser. They are added after those there: a file in the review
//   already is not added again, and the frames there keep their marks and numbers. Remove
//   Selected and Clear take frames out of the review only, never a file from the disk. Its marks
//   act through Move Rejected Files... and Add Kept (into a window of frames).
// - The list of a window (Review... there). Leave Out in <window> gives that list the rejected
//   frames, and Undo Review there takes it back (frame_review_link.h).
// The rule between them, which the line above the list says:
// - Review... of a window always shows that window's list. Where the review holds a list of its
//   own with rejected frames, it asks first (Replace or Keep Own List), so that no mark goes
//   unnoticed; a list of its own without marks gives way, and the message says so.
// - Frames added by hand to the review of a window's list (Add Files..., Add Folder..., a drop,
//   the File Browser) ask first (Add or Cancel): added, the review has a list of its own with
//   the frames and marks it had, and no longer acts on the window's list, which keeps what Leave
//   Out did there with its Undo Review. Clear leaves an empty list of its own; Remove Selected
//   keeps the review on the window's list.
// - Marks by hand are kept by path for the program's session (frame_review_frames.h), so frames
//   taken out and added again, or a list shown again, come back with their marks.
//
// From top to bottom: a row with First, Previous, Play (Pause while playing), Next and Last, the
// rate in frames per second, Zoom to Fit and Actual Pixels, the stretch (One for all or Each
// frame), the switch Link Channels, the look of mosaics (Grey or Quick colour) and Set as
// Reference; at the left the list of frames, at the right the picture (frame_review_view.h);
// below the picture two lines that say which frame is shown and how. Below them, behind a splitter
// that gives the frames or the numbers more room, the numbers: a row with Measure (Stop Measuring
// while it measures), Measure Anew, the measures plotted (up to three, the second and third may be
// None), the horizontal axis (List order or Time) and the count of the frames kept; under it the
// rejection rules at the left (frame_review_rules_panel.h) and the plots at the right
// (frame_review_plot.h), between them a splitter too. Then a row with what the marks do: Leave
// Out in ... for a list the review was opened from, or the target and Add Kept for the review's
// own list; then the subfolder, Move Rejected Files... and Move Back; at the bottom the message
// line, which also asks the questions: of a move (Move, Cancel), of frames added to the review of
// a window's list (Add, Cancel), and of a window's list in place of the review's own list with
// marks (Replace, Keep Own List), or of a stack a run waits for in place of any other frames shown
// (Replace, Keep List); a question stays there until it is answered, and what
// measuring says meanwhile is not shown. The layout keeps the picture the largest part and fits a
// screen of 1366 x 768 pixels: the numbers start small and the splitter gives them room when asked.
// Above the list stand the line that says which list it is and the row Add Files..., Add
// Folder..., Remove Selected and Clear; several rows of the list can be selected for Remove
// Selected.
//
// The list has a row per frame: whether it is kept (its box; unticked is rejected) and why not (by
// hand, or the rule with the frame's value and the limit; its tip names every rule that rejects
// it), its number in the set as opened, the file's name, the local time of the exposure, the
// exposure, the filter (from the header, read on a thread of its own), the numbers measured
// (FWHM, eccentricity, stars, background, noise and the weight relative to the best frame) and
// those of the header (PSF signal weight, PSF signal to noise ratio, airmass, focuser
// temperature; frame_review_frames.h). A click on a column's title sorts by it (frames without
// the value last); flipping and playing follow the order of the list.
//
// Keys: Left and Up previous, Right and Down next, Home and End first and last, Space plays and
// pauses, X rejects the frame shown or takes the mark back, C held shows the reference frame in
// its place (released, the frame shown again), F fits, 1 shows the actual pixels. The wheel over
// the list goes to the next or previous frame, one per notch; over the picture it zooms.
//
// Playing advances by the rate set, wrapping round at the end; a frame that is not read yet holds
// the play until it is (the picture says what it waits for), and frames that cannot be read are
// passed over. Tests step the play with play_tick() rather than waiting for its timer.
//
// The stretch. One for all (the default) shows every frame with the stretch of the reference
// frame (the first frame shown, until Set as Reference chooses another), so that a frame with a
// brighter sky, thin cloud or haze looks brighter or flatter than its neighbours: that is what
// the review looks for. Each frame stretches every frame by itself, so that the detail of each
// shows (a frame with less signal looks noisier). The channels of colour frames are stretched
// together (Link Channels on, the default, which keeps a change of colour visible) or each by
// itself. Mosaics are shown in grey (the default: nothing is interpolated) or in a quick colour.
// The choices are kept in the settings.
//
// Numbers. Measure measures the frames not measured yet: first those whose rows are in view in the
// list, then the others in the order of the list from the frame shown on, several at a time on
// threads of their own (frame_review_frames.h: measure_frame) as far as the memory budget allows
// (measuring_memory; a frame whose header has not told its size alone, whatever the budget
// becomes), together on half the cores; Stop Measuring stops it, and Measure goes on with the
// frames not measured (once what was stopped has ended, whose memory stays counted until then,
// also past the window closed meanwhile and opened anew: review::MeasuringLoad). The numbers are
// kept between runs while the files do not change (frame_review_frames.h); Measure Anew forgets
// those of the frames in the review and measures them again (where the numbers file cannot be
// written then, the log says that the numbers forgotten may come back). The view works without
// them. What arrives while measuring (and the headers read) is gathered and shown a few times a
// second, so that thousands of frames do not hold the window; Leave Out, Add Kept and Move
// Rejected Files (and its answer) apply what was gathered first.
//
// Marks. A frame is rejected by hand or by the rules (frame_review_rules.h), the hand standing
// above the rules: X or a click on a row's box rejects a frame by hand, or keeps by hand a frame
// a rule rejects; the plots' menu rejects every frame above or below a value by hand. Drop Hand
// Marks forgets the marks by hand of the frames in the review. Everything that acts on marks
// (Leave Out, Add Kept, Move Rejected Files, the count) acts on the two together. The count says
// how many of how many are kept. Marks by hand are kept by path for as long as the program runs
// (frame_review_frames.h). While files are moved or moved back, the file actions (Leave Out, Add
// Kept, Move Rejected Files, Move Back) wait, their buttons off, until the results are applied:
// until then a frame's path is the one before the move. A window closed meanwhile and opened anew
// keeps them off until that move has ended (review::MovesRunning). A frame moved is read and
// measured at its new place: what failed for its old path is tried again there.
//
// Rules. The rules, Per filter, the measures plotted and the axis are kept in the settings with
// the other choices; Clear Rules removes every rule. The rules apply at once, also while frames
// are measured: a frame not measured yet is not rejected by any rule, and the line under the
// rules says how many are not measured. Dragging a rule's limit in the plots changes its amount.
//
// Reading. What is read of the frames and kept is FrameCache's (frame_review_cache.h); the window
// never waits for a read: a frame not read yet leaves the picture before it on the screen and
// says so, one that cannot be read says why.

#pragma once

#include "frame_review_cache.h"
#include "frame_review_frames.h"
#include "frame_review_link.h"
#include "frame_review_plot.h"
#include "frame_review_rules.h"
#include "running_work.h"

#include <QAbstractTableModel>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <starbench/frame_weight.h>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSettings;
class QSplitter;
class QStackedWidget;
class QTimer;
class QTreeView;

namespace starbench::app {

class FrameReviewPlot;
class FrameReviewRulesPanel;
class Log;
class FrameReviewView;
class SteadyText;

namespace review {

/// One frame of the review.
struct ReviewFrame {
    /// Where the file is now, and where it was when the review was opened.
    QString path;
    QString original;
    std::optional<FrameFacts> facts;
    QString facts_problem;
    std::optional<FrameNumbers> numbers;
    QString numbers_problem;
    /// The mark by hand, the rules that reject the frame (bit k for rule k), and whether it is
    /// rejected by the two together (combined_rejection).
    HandMark hand = HandMark::none;
    std::uint32_t rules = 0;
    bool rejected = false;
};

/// The columns of the list.
enum Column {
    kept_column,
    number_column,
    name_column,
    time_column,
    exposure_column,
    filter_column,
    fwhm_column,
    eccentricity_column,
    stars_column,
    background_column,
    noise_column,
    weight_column,
    psf_weight_column,
    psf_snr_column,
    airmass_column,
    focus_temperature_column,
    column_count
};

/// The measurements of Frame Review that run, and the memory they hold by measuring_memory,
/// counted from their start until each has ended, also past the window that started it: a window
/// closed while it measures leaves its measurements to end on the threads of the measurements,
/// and a window opened anew counts them. One in the program, on the thread of the windows;
/// ended() says that a measurement has ended, after it has been counted out.
class MeasuringLoad : public QObject {
    Q_OBJECT

  public:
    [[nodiscard]] static MeasuringLoad& instance();
    [[nodiscard]] int running() const noexcept { return running_; }
    [[nodiscard]] std::size_t memory() const noexcept { return memory_; }
    /// The measurements running that run alone (of a frame whose size is not known), whatever
    /// the memory they were counted with and the budget is now.
    [[nodiscard]] int alone() const noexcept { return alone_; }
    /// Counts a measurement started (alone: of a frame whose size is not known), and returns
    /// what its work calls, on its own thread, when it has ended: that counts it out on the
    /// thread of the windows.
    [[nodiscard]] std::function<void()> start(std::size_t memory, bool alone = false);

  signals:
    void ended();

  private:
    MeasuringLoad() = default;
    void end(std::size_t memory, bool alone);

    int running_ = 0;
    int alone_ = 0;
    std::size_t memory_ = 0;
};

/// The moves of files of Frame Review that run (Move Rejected Files, Move Back), counted from
/// their start until each has ended, also past the window that started it: a window closed while
/// files are moved leaves the move to end on its thread, and a window opened anew keeps its file
/// actions off until it has ended. One in the program, on the thread of the windows; ended() says
/// that a move has ended, after it has been counted out.
class MovesRunning : public QObject {
    Q_OBJECT

  public:
    [[nodiscard]] static MovesRunning& instance();
    [[nodiscard]] int running() const noexcept { return running_; }
    /// Counts a move started, and returns what its work calls, on its own thread, when it has
    /// ended: that counts it out on the thread of the windows.
    [[nodiscard]] std::function<void()> start();

  signals:
    void ended();

  private:
    MovesRunning() = default;

    int running_ = 0;
};

/// The column of a measure, and the measure of a column (none for a column of no measure).
[[nodiscard]] int column_of(Measure measure) noexcept;
[[nodiscard]] std::optional<Measure> measure_of(int column) noexcept;

/// The list of frames, in the order it is sorted by.
class FrameModel : public QAbstractTableModel {
    Q_OBJECT

  public:
    explicit FrameModel(std::vector<ReviewFrame>& frames, QObject* parent = nullptr);

    /// The frames were replaced: the order is that of the set again.
    void reset();
    /// Frames were added after the others: their rows follow at the end.
    void append(int first, int added);
    /// Frames were taken out: the order of those left, by their new indices.
    void set_order(std::vector<int> order);
    /// The row of a frame changed.
    void frame_changed(int frame);
    /// Every row may have changed (numbers arrived, the rules changed): the weights relative to
    /// the best are found again.
    void refresh_all();
    /// Finds the best weight measured again, by which the weights are relative (before the rules
    /// take them, so that the rules, the list and the plots go by the same best).
    void find_best_weight();
    void use_recorded_weights(bool enabled) { recorded_weights_ = enabled; }
    void set_weight_formula(std::optional<WeightFormula> formula) { formula_ = std::move(formula); }
    /// Frame of a row, row of a frame.
    [[nodiscard]] int frame_at(int row) const;
    [[nodiscard]] int row_of(int frame) const;
    [[nodiscard]] const std::vector<int>& order() const noexcept { return order_; }
    /// The weight of a frame relative to the best measured, NaN where there is none.
    [[nodiscard]] double relative_weight(int frame) const;
    /// The value of a column of numbers for a frame, NaN where there is none.
    [[nodiscard]] double number(int frame, int column) const;
    [[nodiscard]] double value(int frame, Measure measure) const;
    /// The reference frame, whose name is shown in bold.
    void set_reference(int frame) { reference_ = frame; }
    /// Why a frame cannot be read, empty where it can: its name is shown in the problem colour
    /// with the reason in its tip.
    void set_problem_source(std::function<QString(int frame)> source) {
        problem_of_ = std::move(source);
    }
    /// Why a frame is rejected or kept against a rule: short for the box's column, whole (every
    /// rule with the frame's value and the limit) for its tip; empty where there is nothing to
    /// say.
    void set_reason_source(std::function<QString(int frame, bool whole)> source) {
        reason_of_ = std::move(source);
    }

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    void sort(int column, Qt::SortOrder order) override;

  signals:
    /// A row's box was clicked.
    void mark_toggled(int frame, bool rejected);

  private:
    std::vector<ReviewFrame>& frames_;
    std::vector<int> order_;
    double raw_weight(int frame) const;
    bool recorded_weights_ = false;
    std::optional<WeightFormula> formula_;
    double best_weight_ = 0.0;
    int reference_ = -1;
    std::function<QString(int frame)> problem_of_;
    std::function<QString(int frame, bool whole)> reason_of_;
};

} // namespace review

class FrameReviewWindow : public QWidget, public RunningWork {
    Q_OBJECT

  public:
    enum class Stretch { common, each };

    /// What measures a frame on the thread of the measurements (measure_frame unless a test
    /// gives another).
    using Measurement =
        std::function<review::FrameNumbers(const QString& path, const std::atomic<bool>& stop)>;

    /// store keeps the choices of stretch, rate, mosaics, the subfolder, the rules and the plots;
    /// it may be null.
    explicit FrameReviewWindow(QSettings* store, QWidget* parent = nullptr);
    ~FrameReviewWindow() override;

    FrameReviewWindow(const FrameReviewWindow&) = delete;
    FrameReviewWindow& operator=(const FrameReviewWindow&) = delete;
    FrameReviewWindow(FrameReviewWindow&&) = delete;
    FrameReviewWindow& operator=(FrameReviewWindow&&) = delete;

    /// The questions the message line can ask.
    enum class Question { none, move, add, replace };

    /// Where the window says what went wrong without a question, such as numbers that were not
    /// saved because another run held their file; none says nothing.
    void set_log(Log* log) noexcept { log_ = log; }

    /// Shows the files (absolute paths), from a list's buttons or none (the review's own list);
    /// the first frame becomes the one shown and the reference. Asks nothing: request() applies
    /// the rule between the two kinds of list.
    void set_frames(const QStringList& files, QPointer<FrameReviewButtons> list = {});
    /// What Review... asks for, by the rule at the top of this file: a window's list replaces what
    /// is shown (after a question where the own list has marks); files without a list are added.
    void request(const FrameReviewRequest& request);
    /// Whether the review shows a list of its own rather than that of a window.
    [[nodiscard]] bool own_list() const noexcept { return !from_list_; }

    /// Adds image files and the image files of folders (with their subfolders) to the review's
    /// own list, after a question where it shows a window's list. Folders are searched on a
    /// thread of their own (listing() meanwhile).
    void add_frames(const QStringList& paths);
    [[nodiscard]] bool listing() const noexcept { return listing_ > 0; }
    /// Add Files... and Add Folder...: the dialogs, then add_frames.
    void choose_files();
    void choose_folder();
    /// Takes frames (indices of the set) out of the review; their files stay. Returns how many.
    int remove_frames(std::vector<int> indices);
    /// Remove Selected: the frames of the rows selected.
    int remove_selected();
    /// Clear: every frame out of the review, which then has an empty list of its own.
    void clear_frames();
    /// The answers to the questions of adding and of replacing.
    void confirm_add();
    void cancel_add();
    void confirm_replace();
    void keep_own_list();
    [[nodiscard]] Question question() const noexcept { return question_kind_; }
    [[nodiscard]] int count() const noexcept { return static_cast<int>(frames_.size()); }
    [[nodiscard]] const review::ReviewFrame& frame(int index) const;
    /// The frames in the order of the list.
    [[nodiscard]] std::vector<int> order() const;

    /// The frame shown (an index of the set), and going through the list.
    [[nodiscard]] int current() const noexcept { return current_; }
    void show_frame(int index);
    void next();
    void previous();
    void first();
    void last();
    /// By rows of the list, positive forwards; stops at the first and the last.
    void step(int rows);

    void play();
    void pause();
    [[nodiscard]] bool playing() const noexcept { return playing_; }
    void set_rate(double frames_per_second);
    [[nodiscard]] double rate() const;
    /// What the play's timer does at each beat: the next frame that can be shown, or nothing
    /// while it is not read.
    void play_tick();
    /// Whether the play waits for a frame to be read.
    [[nodiscard]] bool waiting() const noexcept { return waiting_for_ >= 0; }

    /// Marks by hand: X rejects the frame shown, or keeps it where it is rejected (by hand, or by
    /// a rule); set_rejected marks a frame so by hand (a frame kept that no rule rejects has no
    /// mark by hand).
    void toggle_mark();
    void set_rejected(int index, bool rejected);
    /// Drop Hand Marks: the rules alone decide again for the frames in the review.
    void drop_hand_marks();
    [[nodiscard]] int kept_count() const;
    /// The frames rejected, by the paths they had when the review opened (as the list of the
    /// window they came from knows them), and the frames kept, by where their files are now; in
    /// the order of the list. They are the marks as shown: the file actions (Leave Out, Add Kept,
    /// Move Rejected Files) flush() first.
    [[nodiscard]] QStringList rejected_files() const;
    [[nodiscard]] QStringList kept_files() const;
    /// Rejects by hand every frame whose number of the column lies above (or below) value, also
    /// those a rule rejects; returns how many were not rejected by hand before.
    int reject_beyond(int column, double value, bool above);

    /// The rules (frame_review_rules.h), applied at once; at most most_rules are kept.
    void set_rules(std::vector<review::Rule> rules);
    [[nodiscard]] const std::vector<review::Rule>& rules() const noexcept { return rules_; }
    int add_rule(const review::Rule& rule);
    [[nodiscard]] const review::RuleOutcome& rule_outcome() const noexcept { return outcome_; }
    /// Statistics and relative limits per filter.
    void set_per_filter(bool per_filter);
    [[nodiscard]] bool per_filter() const noexcept { return per_filter_; }
    [[nodiscard]] const review::Grouping& grouping() const noexcept { return grouping_; }
    /// The rule chosen in the list of rules (its line in the plots is solid), -1 for none.
    void choose_rule(int rule);
    /// The limit of a rule for a group set to a value, as dragging its line does: the rule's
    /// amount becomes the one whose limit lies there.
    void drag_limit(int rule, int group, double value);
    /// Frames without numbers and without a problem measuring them.
    [[nodiscard]] int unmeasured_count() const;
    /// Applies what was gathered at once (numbers, headers) rather than at the next beat.
    void flush();

    void set_stretch(Stretch stretch);
    [[nodiscard]] Stretch stretch() const noexcept { return stretch_; }
    void set_linked(bool linked);
    [[nodiscard]] bool linked() const noexcept { return linked_; }
    void set_mosaic_look(review::MosaicLook look);
    void set_reference(int index);
    [[nodiscard]] int reference() const noexcept { return reference_; }
    /// Shows the reference in the place of the frame shown, as C held does.
    void set_comparing(bool comparing);
    [[nodiscard]] bool comparing() const noexcept { return comparing_; }

    void measure();
    void stop_measuring();
    [[nodiscard]] bool measuring() const noexcept { return measure_stop_ != nullptr; }
    /// The measuring; files being moved are moved to the end without the window (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override { return measuring(); }
    void end_work() override { stop_measuring(); }
    void set_measurement(Measurement measurement);
    /// Measure Anew: forgets the numbers of every frame in the review and measures them again.
    void measure_anew();
    /// The frames measured at once, at most, and how many run now (also those of a run stopped,
    /// or of a window closed, that have not ended yet, whose memory stays counted until they
    /// have: review::MeasuringLoad).
    [[nodiscard]] int parallel_measurements() const noexcept { return parallel_; }
    void set_parallel_measurements(int frames);
    [[nodiscard]] int running_measurements() const noexcept;

    /// Sorts the list by a column.
    void sort(int column, Qt::SortOrder order);
    /// The measures plotted (one to three; the first stands for set_plotted's column).
    void set_plotted(int column);
    void set_plotted_measures(std::vector<review::Measure> measures);
    [[nodiscard]] const std::vector<review::Measure>& plotted_measures() const noexcept {
        return plotted_;
    }
    /// The horizontal axis of the plots: the order of the list or the time.
    void set_plot_by_time(bool by_time);
    [[nodiscard]] bool plot_by_time() const noexcept { return by_time_; }

    /// Gives the list the review was opened from the rejected frames (Leave Out in ...).
    int leave_out_in_list();
    /// Adds the kept frames to the window of frames of that identifier (file_targets.h).
    int add_kept_to(const QString& identifier);

    /// Asks in the window whether to move the rejected files into the subfolder; false with the
    /// reason in the message line where it cannot.
    bool ask_move();
    /// The answers to that question. Move moves the files rejected at the answer into the
    /// subfolder named then; where either changed since the question, it asks again instead.
    void confirm_move();
    void cancel_move();
    /// Moves back the files moved while the window is open.
    void move_back();
    /// Whether files are moved: by this window, or by one closed before (review::MovesRunning).
    [[nodiscard]] bool moving() const noexcept {
        return moving_ || review::MovesRunning::instance().running() > 0;
    }
    [[nodiscard]] bool asking() const;
    [[nodiscard]] std::size_t moved_count() const noexcept { return moved_.size(); }

    /// The bound of what the window keeps of the frames, from the program's memory setting.
    void set_memory_budget(std::size_t bytes);

    [[nodiscard]] review::FrameCache& cache() const noexcept { return *cache_; }
    [[nodiscard]] review::FrameModel& model() const noexcept { return *model_; }
    [[nodiscard]] QTreeView* list() const noexcept { return list_; }
    [[nodiscard]] FrameReviewView* view() const noexcept { return view_; }
    [[nodiscard]] FrameReviewPlot* plot() const noexcept { return plot_; }
    [[nodiscard]] SteadyText* caption() const noexcept { return caption_; }
    [[nodiscard]] SteadyText* state_line() const noexcept { return state_line_; }
    [[nodiscard]] SteadyText* message() const noexcept { return message_; }
    [[nodiscard]] QLabel* count_label() const noexcept { return count_label_; }
    [[nodiscard]] QPushButton* play_button() const noexcept { return play_button_; }
    [[nodiscard]] QPushButton* measure_button() const noexcept { return measure_button_; }
    [[nodiscard]] QPushButton* leave_out_button() const noexcept { return leave_out_button_; }
    [[nodiscard]] QComboBox* target_box() const noexcept { return target_box_; }
    [[nodiscard]] QPushButton* add_kept_button() const noexcept { return add_kept_button_; }
    [[nodiscard]] QLineEdit* subfolder_field() const noexcept { return subfolder_field_; }
    [[nodiscard]] QPushButton* move_button() const noexcept { return move_button_; }
    [[nodiscard]] QPushButton* move_back_button() const noexcept { return move_back_button_; }
    [[nodiscard]] QPushButton* confirm_button() const noexcept { return confirm_button_; }
    [[nodiscard]] QPushButton* add_confirm_button() const noexcept { return add_confirm_button_; }
    [[nodiscard]] QPushButton* replace_button() const noexcept { return replace_button_; }
    [[nodiscard]] QPushButton* keep_button() const noexcept { return keep_button_; }
    [[nodiscard]] QPushButton* add_files_button() const noexcept { return add_files_button_; }
    [[nodiscard]] QPushButton* add_folder_button() const noexcept { return add_folder_button_; }
    [[nodiscard]] QPushButton* remove_button() const noexcept { return remove_button_; }
    [[nodiscard]] QPushButton* clear_button() const noexcept { return clear_button_; }
    [[nodiscard]] SteadyText* source_line() const noexcept { return source_line_; }
    [[nodiscard]] QComboBox* stretch_box() const noexcept { return stretch_box_; }
    [[nodiscard]] QCheckBox* link_box() const noexcept { return link_box_; }
    [[nodiscard]] QComboBox* mosaic_box() const noexcept { return mosaic_box_; }
    [[nodiscard]] QComboBox* plot_box() const noexcept { return plot_boxes_[0]; }
    [[nodiscard]] QComboBox* plot_box(int strip) const noexcept {
        return plot_boxes_[static_cast<std::size_t>(strip)];
    }
    [[nodiscard]] QComboBox* axis_box() const noexcept { return axis_box_; }
    [[nodiscard]] QPushButton* measure_anew_button() const noexcept { return measure_anew_button_; }
    [[nodiscard]] FrameReviewRulesPanel* rules_panel() const noexcept { return rules_panel_; }
    [[nodiscard]] QSplitter* numbers_split() const noexcept { return numbers_split_; }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

  private:
    /// The files found, without those in the review already: added to the own list, or asked
    /// about on a window's list.
    void offer_frames(const QStringList& files);
    void append_frames(const QStringList& files, int known);
    /// Reads the headers of these frames; fresh drops what reads of the frames before deliver.
    void read_facts(const std::vector<int>& indices, bool fresh);
    /// Shows a question in the message line with its answers (none closes it).
    void ask(Question question, const QString& text);
    /// Closes the question asked, without its answer.
    void close_question();
    void update_source();
    /// The rules a request brings (FrameReviewRequest::rules), shown and applied without being
    /// kept as the review's own; nothing where it brings none.
    void take_request_rules(const FrameReviewRequest& request);
    void leave_stack();
    void show_frames(const QStringList& files, QPointer<FrameReviewButtons> list,
                     const FrameReviewRequest* request);
    /// What the message line says while the review is empty.
    [[nodiscard]] QString empty_text() const;
    /// The order of travel and the frames kept besides, for the cache.
    void request_reads(int direction);
    void refresh_picture();
    void update_caption();
    void update_count();
    void update_plot();
    /// Only the frame shown, in the plots.
    void update_plot_current();
    /// Applies the rules to the frames (marks, model, plots, the panel, the count).
    void apply_rules();
    /// Something arrived (numbers, headers): applied at the next beat of the gathering timer.
    void gather();
    void refresh_numbers();
    void update_rules_panel();
    void store_rules() const;
    /// The values of every measure per frame, and the filter of each frame.
    [[nodiscard]] review::MeasureTable measure_table() const;
    [[nodiscard]] QString reason_of(int frame, bool whole) const;
    /// Sets a frame's mark by hand (and the session's) and its combined state.
    void mark_by_hand(int index, review::HandMark mark);
    /// The next frame to measure: rows in view first, then from the frame shown on; -1 for none.
    [[nodiscard]] int next_to_measure() const;
    void update_buttons();
    void update_targets();
    void show_message(const QString& text, bool problem = false);
    void measure_next();
    /// Saves the numbers kept (review::save_numbers), and says in the log when they were not;
    /// after Measure Anew (anew), also that the numbers forgotten may come back until then.
    void save_numbers(bool anew = false);
    /// The files Move Rejected Files would move now: those rejected that were not moved.
    [[nodiscard]] QStringList files_to_move() const;
    void move_done(const review::MoveOutcome& outcome, bool back);
    void store_choice(const QString& key, const QVariant& value) const;
    [[nodiscard]] bool frame_ready(int index) const;
    [[nodiscard]] int next_showable(int from_row, int direction) const;
    [[nodiscard]] std::vector<DisplayTransfer> transfers_for(int index, QString& note) const;
    [[nodiscard]] int row_of_current() const;

    QSettings* store_;
    std::vector<review::ReviewFrame> frames_;
    QPointer<FrameReviewButtons> list_source_;
    bool from_list_ = false;
    QStringList stack_filters_;
    std::function<bool()> stack_current_;
    std::optional<std::vector<review::Rule>> own_rules_;
    bool own_per_filter_ = false;
    QString list_name_;
    int listing_ = 0;
    Question question_kind_ = Question::none;
    QStringList to_add_;
    int to_add_known_ = 0;
    std::optional<FrameReviewRequest> to_replace_;
    int current_ = -1;
    /// The frame whose picture is on the screen (the one before, while the current one is read).
    int shown_ = -1;
    int reference_ = -1;
    int direction_ = 1;
    Stretch stretch_ = Stretch::common;
    bool linked_ = true;
    bool comparing_ = false;
    bool playing_ = false;
    int waiting_for_ = -1;
    std::shared_ptr<std::atomic<bool>> facts_stop_;
    std::shared_ptr<std::atomic<bool>> measure_stop_;
    Measurement measurement_;
    int parallel_ = 1;
    Log* log_ = nullptr;
    /// The frames of this run being measured (the measurements running, of every run and
    /// window, and their memory are review::MeasuringLoad's).
    std::set<int> in_flight_;
    std::vector<review::Measure> plotted_{review::Measure::fwhm};
    /// The point of the plots of each row of the list, -1 where it is not plotted.
    std::vector<int> point_of_row_;
    bool by_time_ = false;
    std::vector<review::Rule> rules_;
    review::RuleOutcome outcome_;
    review::Grouping grouping_;
    bool per_filter_ = false;
    int chosen_rule_ = -1;
    bool gathered_ = false;
    QTimer* gather_timer_ = nullptr;
    QTimer* save_timer_ = nullptr;
    int wheel_rest_ = 0;

    bool moving_ = false;
    /// The files and the subfolder the question of moving asks about.
    QStringList to_move_;
    QString to_move_into_;
    std::vector<review::MovedFile> moved_;
    QStringList folders_made_;

    review::FrameCache* cache_ = nullptr;
    review::FrameModel* model_ = nullptr;
    QTimer* play_timer_ = nullptr;
    QPushButton* first_button_ = nullptr;
    QPushButton* previous_button_ = nullptr;
    QPushButton* play_button_ = nullptr;
    QPushButton* next_button_ = nullptr;
    QPushButton* last_button_ = nullptr;
    QDoubleSpinBox* rate_box_ = nullptr;
    QPushButton* fit_button_ = nullptr;
    QPushButton* actual_button_ = nullptr;
    QComboBox* stretch_box_ = nullptr;
    QCheckBox* link_box_ = nullptr;
    QComboBox* mosaic_box_ = nullptr;
    QPushButton* reference_button_ = nullptr;
    QTreeView* list_ = nullptr;
    FrameReviewView* view_ = nullptr;
    SteadyText* caption_ = nullptr;
    SteadyText* state_line_ = nullptr;
    std::array<QComboBox*, 3> plot_boxes_{};
    QComboBox* axis_box_ = nullptr;
    FrameReviewPlot* plot_ = nullptr;
    FrameReviewRulesPanel* rules_panel_ = nullptr;
    QSplitter* numbers_split_ = nullptr;
    QPushButton* measure_button_ = nullptr;
    QPushButton* measure_anew_button_ = nullptr;
    QLabel* count_label_ = nullptr;
    QStackedWidget* send_pages_ = nullptr;
    QPushButton* leave_out_button_ = nullptr;
    QComboBox* target_box_ = nullptr;
    QPushButton* add_kept_button_ = nullptr;
    QWidget* formula_bar_ = nullptr;
    QLineEdit* formula_field_ = nullptr;
    QLineEdit* subfolder_field_ = nullptr;
    QPushButton* move_button_ = nullptr;
    QPushButton* move_back_button_ = nullptr;
    SteadyText* message_ = nullptr;
    QStackedWidget* question_ = nullptr;
    QPushButton* confirm_button_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    QPushButton* add_confirm_button_ = nullptr;
    QPushButton* add_cancel_button_ = nullptr;
    QPushButton* replace_button_ = nullptr;
    QPushButton* keep_button_ = nullptr;
    SteadyText* source_line_ = nullptr;
    QPushButton* add_files_button_ = nullptr;
    QPushButton* add_folder_button_ = nullptr;
    QPushButton* remove_button_ = nullptr;
    QPushButton* clear_button_ = nullptr;
};

} // namespace starbench::app
