// SPDX-License-Identifier: GPL-3.0-or-later

#include "pipeline_window.h"

#include "background.h"
#include "command_icons.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "frame_review_frames.h"
#include "frame_review_link.h"
#include "help_tip.h"
#include "icons.h"
#include "log.h"
#include "parameter_form.h"
#include "pipeline_texts.h"
#include "process_icon_handle.h"
#include "scoped_parameter_form.h"
#include "small_widgets.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/frame_review_rules.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/preprocessing_report.h>
#include <starbench/publication.h>
#include <starbench/star_catalogue.h>

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <exception>
#include <map>
#include <mutex>
#include <set>
#include <utility>

namespace starbench::app {

namespace pre = ::starbench::preprocessing;

namespace {

constexpr const char* help_property = "starbench_help";
/// The arrangement in the program's settings, as JSON of version 2. The earlier window kept one
/// of version 1 under "preprocessing/arrangement", which is not read and goes.
const QString arrangement_key = QStringLiteral("preprocessing/arrangement_v2");
/// Whether a file holds the arrangement as it is kept.
const QString arrangement_in_file_key = QStringLiteral("preprocessing/arrangement_v2_in_file");
const QString former_arrangement_key = QStringLiteral("preprocessing/arrangement");
/// Headers read by one task of the pool.
constexpr std::size_t files_per_task = 32;
/// How often a run's progress is shown, in milliseconds.
constexpr int poll_interval = 100;
/// The least width of the rail.
constexpr int rail_width = 200;

QString text_of(const std::string& text) { return QString::fromStdString(text); }

QString path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

/// The page of a process in the rail's order.
PipelineWindow::Page page_of_process(pre::ProcessId process) {
    const auto& shown = pipeline::shown_processes();
    const auto found = std::find(shown.begin(), shown.end(), process);
    return static_cast<PipelineWindow::Page>(1 + (found - shown.begin()));
}

std::optional<pre::ProcessId> process_of_page(PipelineWindow::Page page) {
    const auto index = static_cast<std::size_t>(page);
    const auto& shown = pipeline::shown_processes();
    if (index >= 1 && index <= shown.size()) {
        return shown[index - 1];
    }
    return std::nullopt;
}

} // namespace

/// What the run's thread hands to the window: the observer's calls, taken by the window's timer.
struct PipelineWindow::RunFeed {
    struct Event {
        enum class What { started, progress, finished, note };
        What what = What::note;
        std::size_t step = 0;
        double fraction = 0.0;
        pre::StepReport report;
        std::string line;
        /// Of a note: how much the line matters.
        pre::NoteLevel level = pre::NoteLevel::information;
    };
    std::mutex mutex;
    std::vector<Event> events;

    void push(Event event) {
        const std::lock_guard lock(mutex);
        events.push_back(std::move(event));
    }
    std::vector<Event> take() {
        const std::lock_guard lock(mutex);
        return std::exchange(events, {});
    }
};

namespace {

/// The observer of a run on its thread: every call goes into the feed.
class FeedObserver : public pre::RunObserver {
  public:
    template <typename F> explicit FeedObserver(std::shared_ptr<F> feed) {
        push_ = [feed](int what, std::size_t step, double fraction, const pre::StepReport* report,
                       const std::string* line) {
            typename F::Event event;
            event.what = static_cast<typename F::Event::What>(what);
            // A note has no step: its place carries the line's level.
            event.step = line != nullptr ? 0 : step;
            event.level =
                line != nullptr ? static_cast<pre::NoteLevel>(step) : pre::NoteLevel::information;
            event.fraction = fraction;
            if (report != nullptr) {
                event.report = *report;
            }
            if (line != nullptr) {
                event.line = *line;
            }
            feed->push(std::move(event));
        };
    }
    void step_started(std::size_t step) override { push_(0, step, 0.0, nullptr, nullptr); }
    void progress(std::size_t step, double fraction) override {
        push_(1, step, fraction, nullptr, nullptr);
    }
    void step_finished(std::size_t step, const pre::StepReport& report) override {
        push_(2, step, 1.0, &report, nullptr);
    }
    void note(const std::string& line, pre::NoteLevel level) override {
        push_(3, static_cast<std::size_t>(level), 0.0, nullptr, &line);
    }

  private:
    std::function<void(int, std::size_t, double, const pre::StepReport*, const std::string*)> push_;
};

} // namespace

PipelineWindow::PipelineWindow(QThreadPool& pool, Log& log, QSettings* store, QWidget* parent)
    : QWidget(parent), pool_(pool), log_(log), store_(store) {
    setWindowTitle(tr("Preprocessing"));
    setObjectName(QStringLiteral("preprocessing"));
    setAcceptDrops(true);
    folder_opener_ = [](const QString& folder) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    };
    close_question_ = [this] { return ask_to_cancel_run(*this); };

    build_rail();
    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("pages"));
    build_frames_page();
    for (const pre::ProcessId process : pipeline::shown_processes()) {
        build_process_page(process);
    }
    build_check_page();
    build_run_page();
    for (int page = 0; page <= static_cast<int>(Page::run); ++page) {
        pages_->addWidget(page_widgets_.at(static_cast<Page>(page)));
    }

    auto* body = new QHBoxLayout;
    form_layout::set_row(*body);
    body->addWidget(rail_);
    body->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    body->addWidget(pages_, 1);

    problem_line_ = new SteadyText(this);
    problem_line_->setObjectName(QStringLiteral("problem"));
    problem_line_->set_least_lines(2);
    // A click opens Check, which shows every finding whole.
    problem_line_->set_opens_whole(false);
    problem_line_->setCursor(Qt::PointingHandCursor);
    problem_line_->installEventFilter(this);
    message_line_ = new SteadyText(this);
    message_line_->setObjectName(QStringLiteral("message"));
    message_line_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    message_line_->set_least_lines(2);
    QWidget* command_row = build_command_row();
    // What the window does, where the pointer rests on nothing that explains itself.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));
    explanation_->set_fallback(tr("Makes masters, calibrates, registers and integrates frames "
                                  "into stacks and colour images in an output folder."));

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addLayout(body, 1);
    layout->addWidget(problem_line_);
    layout->addWidget(message_line_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addWidget(command_row);

    poll_timer_ = new QTimer(this);
    poll_timer_->setInterval(poll_interval);
    connect(poll_timer_, &QTimer::timeout, this, &PipelineWindow::poll_run);

    show_explanation(QString());
    empty_arrangement_ = arrangement_;
    restore_arrangement();
    replan();
    show_page(Page::frames);
    resize(1240, 760);
}

PipelineWindow::~PipelineWindow() {
    // The run, which owns its data, ends at its next check of the flag.
    if (cancel_flag_) {
        cancel_flag_->store(true);
    }
}

// The rail and the command row.

void PipelineWindow::build_rail() {
    rail_ = new QTreeWidget(this);
    rail_->setObjectName(QStringLiteral("rail"));
    rail_->setColumnCount(2);
    rail_->setHeaderHidden(true);
    rail_->setRootIsDecorated(false);
    rail_->setIndentation(0);
    rail_->setUniformRowHeights(true);
    rail_->setSelectionMode(QAbstractItemView::SingleSelection);
    rail_->setFocusPolicy(Qt::StrongFocus);
    rail_->header()->setStretchLastSection(false);
    rail_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    rail_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    rail_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    const auto section = [this](const QString& title) {
        auto* item = new QTreeWidgetItem(rail_, QStringList{title});
        item->setFlags(Qt::ItemIsEnabled);
        QFont font = item->font(0);
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() * 0.85);
        item->setFont(0, font);
        item->setForeground(0, muted_text_colour());
        item->setFirstColumnSpanned(true);
    };
    const auto row = [this](Page page, const QString& name, bool switchable) {
        auto* item = new QTreeWidgetItem(rail_, QStringList{name, QString()});
        item->setData(0, Qt::UserRole, static_cast<int>(page));
        Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (switchable) {
            flags |= Qt::ItemIsUserCheckable;
            item->setCheckState(0, Qt::Checked);
        }
        item->setFlags(flags);
        item->setForeground(1, secondary_text_colour());
        rail_items_[page] = item;
    };
    section(tr("FRAMES"));
    row(Page::frames, tr("Frames"), false);
    row(Page::masters, pipeline::process_name(pre::ProcessId::masters), false);
    row(Page::calibration, pipeline::process_name(pre::ProcessId::calibration), false);
    section(tr("PROCESSES"));
    for (const pre::ProcessId process : pipeline::shown_processes()) {
        if (process == pre::ProcessId::masters || process == pre::ProcessId::calibration) {
            continue;
        }
        row(page_of_process(process), pipeline::process_name(process), true);
    }
    section(tr("RUN"));
    row(Page::check, tr("Check"), false);
    row(Page::run, tr("Run"), false);

    // As wide as its names and states need, at least the rail's width.
    const QFontMetrics metrics(rail_->font());
    int widest = 0;
    for (const auto& [page, item] : rail_items_) {
        widest = std::max(widest, metrics.horizontalAdvance(item->text(0)));
    }
    int state = 0;
    for (const QString& longest :
         {tr("%n frame(s)", nullptr, 8888), tr("running %1 of %2").arg(888).arg(888),
          tr("no colour frames"), tr("%n stack(s)", nullptr, 888)}) {
        state = std::max(state, metrics.horizontalAdvance(longest));
    }
    const int indicator = rail_->style()->pixelMetric(QStyle::PM_IndicatorWidth);
    rail_->setFixedWidth(std::max(rail_width, widest + state + indicator + 4 * spacing::related));

    connect(rail_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* item, QTreeWidgetItem* /*before*/) {
                if (item == nullptr || !item->data(0, Qt::UserRole).isValid()) {
                    return;
                }
                const auto page = static_cast<Page>(item->data(0, Qt::UserRole).toInt());
                pages_->setCurrentWidget(page_widgets_.at(page));
                if (page == Page::check) {
                    check_system();
                } else if (page == Page::star_alignment && !earlier_) {
                    look_at_earlier_run();
                } else if (page == Page::run && !running_) {
                    look_at_earlier_run();
                    refresh_run_page();
                }
            });
    connect(rail_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (refreshing_ || column != 0 || !item->data(0, Qt::UserRole).isValid() ||
            (item->flags() & Qt::ItemIsUserCheckable) == 0) {
            return;
        }
        const auto page = static_cast<Page>(item->data(0, Qt::UserRole).toInt());
        if (const auto process = process_of_page(page)) {
            set_process_on(*process, item->checkState(0) == Qt::Checked);
        }
    });
    watch_for_help(rail_, tr("The pages of the window: the frames, the masters and their use, "
                             "each process with its switch, the check and the run. A row says its "
                             "state at its right; the warning symbol marks a page the check has "
                             "something to say about."));
}

QWidget* PipelineWindow::build_command_row() {
    auto* row_widget = new QWidget(this);
    auto* row = new QHBoxLayout(row_widget);
    form_layout::set_row(*row);
    load_button_ = new QPushButton(tr("Load..."), row_widget);
    load_button_->setObjectName(QStringLiteral("load"));
    set_button_look(*load_button_, ButtonLook::quiet);
    save_button_ = new QPushButton(tr("Save..."), row_widget);
    save_button_->setObjectName(QStringLiteral("save"));
    set_button_look(*save_button_, ButtonLook::quiet);
    auto* preset_label = new QLabel(tr("Preset"), row_widget);
    preset_box_ = new QComboBox(row_widget);
    preset_box_->setObjectName(QStringLiteral("preset"));
    for (const pre::Preset preset :
         {pre::Preset::quick, pre::Preset::balanced, pre::Preset::thorough}) {
        preset_box_->addItem(pipeline::preset_name(preset), static_cast<int>(preset));
    }
    // Room for the longest name with ", changed".
    int widest = 0;
    const QFontMetrics metrics(preset_box_->font());
    for (int i = 0; i < preset_box_->count(); ++i) {
        widest = std::max(
            widest, metrics.horizontalAdvance(tr("%1, changed").arg(preset_box_->itemText(i))));
    }
    preset_box_->setMinimumContentsLength(0);
    preset_box_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    preset_box_->setMinimumWidth(widest + 4 * spacing::step_3);
    preset_label->setBuddy(preset_box_);
    auto* folder_label = new QLabel(tr("Output folder"), row_widget);
    folder_field_ = new QLineEdit(row_widget);
    folder_field_->setObjectName(QStringLiteral("output_folder"));
    folder_field_->setPlaceholderText(tr("The folder the run writes into"));
    folder_label->setBuddy(folder_field_);
    folder_button_ = new QPushButton(tr("Choose..."), row_widget);
    folder_button_->setObjectName(QStringLiteral("choose_folder"));
    reset_button_ = new QPushButton(tr("Reset"), row_widget);
    reset_button_->setObjectName(QStringLiteral("reset"));
    set_button_look(*reset_button_, ButtonLook::quiet);
    run_button_ = new QPushButton(tr("Run"), row_widget);
    run_button_->setObjectName(QStringLiteral("run"));
    set_button_look(*run_button_, ButtonLook::primary);
    progress_ = new QProgressBar(row_widget);
    progress_->setObjectName(QStringLiteral("progress"));
    progress_->setRange(0, progress_steps);
    progress_->setTextVisible(false);
    progress_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    progress_->hide();
    elapsed_label_ = new QLabel(row_widget);
    elapsed_label_->setObjectName(QStringLiteral("elapsed"));
    elapsed_label_->setToolTip(tr("The time the run has taken so far."));
    elapsed_label_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // As wide as a long run's time, so that the row does not move while it counts.
    elapsed_label_->setMinimumWidth(
        elapsed_label_->fontMetrics().horizontalAdvance(run_time_text(86399.0)));
    elapsed_label_->hide();
    cancel_button_ = new QPushButton(tr("Cancel"), row_widget);
    cancel_button_->setObjectName(QStringLiteral("cancel"));
    cancel_button_->hide();

    row->addWidget(load_button_);
    row->addWidget(save_button_);
    row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    row->addWidget(preset_label);
    row->addWidget(preset_box_);
    row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    row->addWidget(folder_label);
    row->addWidget(folder_field_, 2);
    row->addWidget(folder_button_);
    row->addStretch(1);
    // Reset at the right before Run, as in a process window (docs/developer/ui-principles.md).
    row->addWidget(reset_button_);
    row->addWidget(progress_, 2, Qt::AlignVCenter);
    row->addWidget(elapsed_label_);
    row->addWidget(cancel_button_);
    row->addWidget(run_button_);

    connect(load_button_, &QPushButton::clicked, this, &PipelineWindow::choose_load);
    connect(save_button_, &QPushButton::clicked, this, &PipelineWindow::choose_save);
    connect(folder_button_, &QPushButton::clicked, this, &PipelineWindow::choose_output_folder);
    connect(folder_field_, &QLineEdit::editingFinished, this,
            [this] { set_output_folder(folder_field_->text().trimmed()); });
    connect(preset_box_, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        set_preset(static_cast<pre::Preset>(preset_box_->itemData(index).toInt()));
    });
    connect(reset_button_, &QPushButton::clicked, this, &PipelineWindow::reset_settings);
    connect(run_button_, &QPushButton::clicked, this, [this] { run(); });
    connect(cancel_button_, &QPushButton::clicked, this, &PipelineWindow::cancel);

    watch_for_help(load_button_, tr("Load...: replaces the frames, choices, settings and output "
                                    "folder by those of an arrangement file."));
    watch_for_help(save_button_, tr("Save...: writes the frames, choices, settings and output "
                                    "folder to an arrangement file, to load again or to run with "
                                    "the command line or Python."));
    watch_for_help(preset_box_,
                   tr("Preset: sets the settings for all and the switches of the processes to "
                      "those of Quick, Balanced or Thorough; own settings stay. Every setting can "
                      "be changed afterwards, and the preset then says it was changed."));
    watch_for_help(folder_field_, tr("Output folder: where the run writes masters, calibrated "
                                     "and registered lights, stacks, colour images and its logs, "
                                     "each kind in a folder of its own."));
    watch_for_help(folder_button_, tr("Choose...: chooses the output folder."));
    watch_for_help(reset_button_,
                   tr("Reset: sets every setting of the processes, their own settings, the "
                      "recognition of the frames and the options of the run back to those of a "
                      "new window, with Balanced. The frames, their choices and the output folder "
                      "stay."));
    watch_for_help(run_button_, tr("Run: carries out the plan in the background, step by step. "
                                   "The line above says what keeps it from running."));
    watch_for_help(cancel_button_,
                   tr("Cancel: stops the step that runs as soon as it can, and the "
                      "run with it. The new files of that step are removed; what "
                      "the steps done wrote stays. Before the run starts, while the "
                      "content of the frames is read, it withdraws the run."));
    watch_for_help(problem_line_, tr("The first problem of the check; a click opens Check."));
    return row_widget;
}

// State.

void PipelineWindow::sync_choices() {
    for (std::size_t i = 0; i < frames_.size() && i < arrangement_.frames.size(); ++i) {
        frames_[i].kind_choice = arrangement_.frames[i].kind;
        frames_[i].master_choice = arrangement_.frames[i].master;
    }
}

void PipelineWindow::replan(bool check_if_visible) {
    ++system_check_;
    replan_waiting_ = false;
    sync_choices();
    plan_ = pre::make_plan(arrangement_, frames_);
    const bool check = check_if_visible && !running_ && page() == Page::check;
    if (check) {
        system_findings_.clear();
        free_bytes_.reset();
    }
    refresh_all();
    // A folder or settings change leaves Check visible. No page change will refresh it.
    // While reading headers, read_done() will replan once they are all available.
    if (check && !reading()) {
        check_system();
    }
}

void PipelineWindow::replan_soon() {
    if (replan_waiting_) {
        return;
    }
    replan_waiting_ = true;
    QTimer::singleShot(0, this, [this] {
        if (replan_waiting_) {
            replan();
        }
    });
}

void PipelineWindow::arrangement_changed(bool marks_only) {
    withdraw_run(tr("The run asked for is withdrawn: the arrangement changed while the content of "
                    "the frames was read. Run starts it anew."));
    run_shown_ = running_;
    // Marking a light does not change the waiting stack that Frame Review is editing.
    if (!marks_only) {
        clear_earlier_run();
    }
    store_arrangement();
    replan();
    if (page() == Page::run) {
        look_at_earlier_run();
        refresh_run_page();
    }
}

void PipelineWindow::set_recognition(const pre::RecognitionOptions& options) {
    if (running_) {
        refresh_frames();
        return;
    }
    arrangement_.recognition = options;
    // What the frames are depends on how they are recognised: read them again.
    std::vector<std::size_t> all(frames_.size());
    for (std::size_t i = 0; i < all.size(); ++i) {
        all[i] = i;
    }
    ++generation_;
    read_frames(std::move(all));
    arrangement_changed();
}

void PipelineWindow::clear_earlier_run() {
    ++inspection_;
    earlier_.reset();
    latest_run_.reset();
    reviews_.clear();
}

std::vector<std::string> PipelineWindow::waiting_stacks() const {
    std::vector<std::string> waiting;
    if (running_ || !latest_run_ || latest_run_->state != pre::JournalRunState::waiting) {
        return waiting;
    }
    for (const auto& key : latest_run_->waiting) {
        if (reviews_.contains(key)) {
            waiting.push_back(key);
        }
    }
    return waiting;
}

void PipelineWindow::review_unavailable() {
    show_message(tr("Some stacks cannot be reviewed because their recorded measurements "
                    "or registered lights are missing or have changed. Continue checks "
                    "these stacks again before integration."),
                 true);
}

QStringList PipelineWindow::stack_lights(const std::string& stack_key) {
    const auto found = reviews_.find(stack_key);
    if (found == reviews_.end()) {
        return {};
    }
    // The journal lacks content digests for registered lights. A write can preserve
    // both size and modification time, so require the full identity from inspection.
    for (const auto& [light, stamp] : found->second.stamps) {
        if (pre::frame_identity(to_path(light)) != stamp) {
            review_unavailable();
            return {};
        }
    }
    return found->second.files;
}

namespace {

// Carry each original UTF-8 name along the plan once, rather than rebuilding the entire
// chain for every registered light. The four kinds of step preserve the order of the inputs.
std::map<std::filesystem::path, std::string> raw_lights(const pre::Plan& plan) {
    std::map<std::filesystem::path, std::string> raw;
    for (const auto& frame : plan.frames) {
        raw.emplace(to_path(text_of(frame.path)).lexically_normal(), frame.path);
    }
    for (const auto& step : plan.steps) {
        if ((step.kind == pre::StepKind::calibration || step.kind == pre::StepKind::debayer ||
             step.kind == pre::StepKind::line_pattern ||
             step.kind == pre::StepKind::registration) &&
            step.inputs.size() == step.outputs.size()) {
            for (std::size_t i = 0; i < step.inputs.size(); ++i) {
                const auto source = raw.find(step.inputs[i].lexically_normal());
                if (source != raw.end()) {
                    raw.emplace(step.outputs[i].lexically_normal(), source->second);
                }
            }
        }
    }
    return raw;
}

} // namespace

// Build the review from the exact measures entry and the registration generations it read.
// Failed lights may still have files from another run at their planned destinations.
void PipelineWindow::Inspection::collect_reviews(const pre::Plan& plan,
                                                 const pre::ReusePlan& reuse) {
    if (!reuse.by_journal() || !reuse.journal.run ||
        reuse.journal.run->state != pre::JournalRunState::waiting) {
        return;
    }
    const auto& waiting = reuse.journal.run->waiting;
    const auto originals = raw_lights(plan);
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        const auto& step = plan.steps[i];
        if (step.kind != pre::StepKind::measures || !reuse.reviewable.contains(i) ||
            std::find(waiting.begin(), waiting.end(), step.scope.key) == waiting.end()) {
            continue;
        }
        const auto& entry = reuse.journal.steps.at(reuse.digests[i].key);
        std::set<std::filesystem::path> lights(entry.kept.begin(), entry.kept.end());
        lights.insert(entry.left_out.begin(), entry.left_out.end());
        WaitingStack stack;
        for (const auto& [key, generation] : entry.sources) {
            const auto& source = reuse.journal.steps.at(key);
            if (source.generation != generation) {
                continue;
            }
            for (const auto& [file, numbers] : source.measures) {
                if (lights.contains(file)) {
                    auto& row = stack.numbers.emplace(path_text(file), numbers).first->second;
                    if (const auto count = reuse.fitted_stars.find(file);
                        count != reuse.fitted_stars.end()) {
                        row.stars = static_cast<double>(count->second);
                    }
                }
            }
        }
        for (std::size_t k = 0; k < step.inputs.size(); ++k) {
            const auto& file = step.inputs[k];
            const auto light = path_text(file);
            const auto found = stack.numbers.find(light);
            if (found == stack.numbers.end()) {
                continue;
            }
            if (auto weight = entry.measures.find(file); weight != entry.measures.end()) {
                found->second.weight = weight->second.weight;
            }
            const auto raw = originals.find(file.lexically_normal());
            const auto stamp = pre::frame_identity(file);
            if (raw == originals.end() || !stamp) {
                break;
            }
            stack.stamps.emplace(light, *stamp);
            stack.raw.emplace(light, raw->second);
            stack.files << light;
            stack.filters << (k < step.filters.size() ? text_of(step.filters[k]) : QString{});
        }
        if (lights.size() >= step.least_lights) {
            stack.rules = text_of(::starbench::review::rules_text(step.rules));
        }
        stack.per_filter = step.per_filter;
        if (!stack.files.empty() && stack.raw.size() == lights.size()) {
            reviews.emplace(step.scope.key, std::move(stack));
        }
    }
}

std::string PipelineWindow::chosen_review_stack() const {
    if (run_page_.review_stack == nullptr || run_page_.review_stack->currentIndex() < 0) {
        return {};
    }
    return run_page_.review_stack->currentData().toString().toStdString();
}

bool PipelineWindow::review_stack(const std::string& stack_key, bool unasked) {
    const std::vector<std::string> waiting = waiting_stacks();
    if (std::find(waiting.begin(), waiting.end(), stack_key) == waiting.end()) {
        return false;
    }
    refresh_run_page();
    const int index = run_page_.review_stack->findData(QString::fromStdString(stack_key));
    if (index < 0) {
        return false;
    }
    run_page_.review_stack->setCurrentIndex(index);
    return run_page_.review->review(unasked);
}

void PipelineWindow::prepare_review(const std::string& stack_key,
                                    FrameReviewRequest& request) const {
    const auto& stack = reviews_.at(stack_key);
    request.rules = stack.rules;
    request.per_filter = stack.per_filter;
    request.filters = stack.filters;
    for (const QString& light : stack.files) {
        const auto& measures = stack.numbers.at(light);
        review::FrameNumbers numbers;
        const double stars = std::isfinite(measures.stars) ? measures.stars : 0.0;
        numbers.stars = static_cast<std::size_t>(std::max(0.0, stars));
        numbers.used = numbers.stars;
        numbers.fwhm = measures.fwhm;
        numbers.eccentricity = measures.eccentricity;
        numbers.background = measures.background;
        numbers.noise = measures.noise;
        numbers.weight = measures.weight;
        const QFileInfo info(light);
        numbers.size = info.size();
        numbers.modified = info.lastModified().toMSecsSinceEpoch();
        request.numbers.emplace(light, numbers);
        request.marks.emplace(light, arrangement_.left_out.contains(stack.raw.at(light))
                                         ? review::HandMark::rejected
                                         : review::HandMark::none);
    }
}

int PipelineWindow::take_review(const std::string& stack_key) {
    if (running_) {
        return 0;
    }
    std::set<std::string> of_stack;
    std::set<std::string> by_hand;
    int kept_by_hand = 0;
    const auto found = reviews_.find(stack_key);
    if (found == reviews_.end()) {
        review_unavailable();
        return 0;
    }
    // The user can choose another stack while Frame Review is open. Check the files
    // whose marks are being imported, even if the combo box now names a different stack.
    if (stack_lights(stack_key).isEmpty()) {
        return 0;
    }
    for (const QString& light : found->second.files) {
        const auto& raw = found->second.raw.at(light);
        of_stack.insert(raw);
        const review::HandMark mark = review::hand_mark(light);
        if (mark == review::HandMark::rejected) {
            by_hand.insert(raw);
        } else if (mark == review::HandMark::kept) {
            ++kept_by_hand;
        }
    }
    int changed = 0;
    for (const std::string& raw : of_stack) {
        changed += (arrangement_.left_out.count(raw) > 0) != (by_hand.count(raw) > 0) ? 1 : 0;
    }
    QString title;
    for (const pre::PlannedStack& stack : plan_.stacks) {
        if (stack.stack.key == stack_key) {
            title = pipeline::engine_text(stack.title);
        }
    }
    QString text = changed == 0
                       ? tr("%1 has the lights rejected by hand left out already.").arg(title)
                       : tr("%n light(s) of %1 are left out by hand now; Continue "
                            "integrates the stack without them.",
                            nullptr, static_cast<int>(by_hand.size()))
                             .arg(title);
    if (kept_by_hand > 0) {
        text += QLatin1Char(' ') + tr("A light kept by hand goes in only where the stack's "
                                      "rules keep it as well: the rules are those of the Frame "
                                      "Review page.");
    }
    if (changed > 0) {
        for (const std::string& raw : of_stack) {
            arrangement_.left_out.erase(raw);
        }
        arrangement_.left_out.insert(by_hand.begin(), by_hand.end());
        arrangement_changed(true);
    }
    show_message(text);
    return changed;
}

PipelineWindow::Inspection PipelineWindow::inspect_run(pre::Plan plan) {
    Inspection result;
    if (plan.arrangement.output_folder.empty() || plan.steps.empty()) {
        return result;
    }
    plan.arrangement.run.existing = ExistingResults::skip;
    auto reuse = pre::plan_reuse(plan);
    if (!reuse.by_journal()) {
        return result;
    }
    const auto& latest = reuse.journal.run;
    if (latest && latest->state == pre::JournalRunState::waiting &&
        pre::continues_review(*latest, plan.arrangement)) {
        // Changes to the form since the stop do not change the rules shown for that stop.
        auto saved = pre::parse_arrangement(latest->arrangement);
        saved.run.existing = ExistingResults::skip;
        saved.output_folder = plan.arrangement.output_folder;
        if (saved.settings == plan.arrangement.settings) {
            result.collect_reviews(plan, reuse);
        } else {
            const auto previous = pre::make_plan(saved, plan.frames);
            const auto original = pre::plan_reuse(previous);
            if (original.journal.run && original.journal.run->identity == latest->identity) {
                result.collect_reviews(previous, original);
            }
        }
    }
    auto& earlier = result.earlier.emplace();
    earlier.taken = reuse.taken();
    earlier.steps = plan.steps.size();
    earlier.unfinished = latest && latest->state != pre::JournalRunState::done;
    const auto originals = raw_lights(plan);
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        if (plan.steps[i].kind != pre::StepKind::reference) {
            continue;
        }
        const auto entry = reuse.journal.steps.find(reuse.digests[i].key);
        if (entry == reuse.journal.steps.end() || entry->second.reference.empty()) {
            continue;
        }
        const auto light = originals.find(entry->second.reference.lexically_normal());
        if (light != originals.end()) {
            earlier.references[plan.steps[i].target] = light->second;
        }
    }
    result.latest = std::move(reuse.journal.run);
    return result;
}

void PipelineWindow::show_inspection(Inspection result) {
    // Reopening the Run page must not pair old measurements with new file identities.
    if (latest_run_ && result.latest && latest_run_->identity == result.latest->identity) {
        for (auto& [key, stack] : result.reviews) {
            const auto old = reviews_.find(key);
            if (old != reviews_.end() && old->second.files == stack.files) {
                stack.stamps = std::move(old->second.stamps);
            }
        }
    }
    earlier_ = std::move(result.earlier);
    latest_run_ = std::move(result.latest);
    reviews_ = std::move(result.reviews);
    if (!running_ && latest_run_ && latest_run_->state == pre::JournalRunState::waiting &&
        reviews_.size() < latest_run_->waiting.size()) {
        review_unavailable();
    }
}

void PipelineWindow::look_at_earlier_run(bool finishing) {
    if (!finishing && (running_ || reading() || arrangement_.output_folder.empty() ||
                       plan_.steps.empty() || !contents_ready())) {
        return;
    }
    const auto request = ++inspection_;
    run_in_background<std::shared_ptr<Inspection>>(
        pool_, this,
        [plan = plan_](const std::function<void(double)>&) mutable {
            return std::make_shared<Inspection>(inspect_run(std::move(plan)));
        },
        [this, request, finishing](Outcome<std::shared_ptr<Inspection>> outcome) {
            if (!finishing && (request != inspection_ || running_)) {
                return;
            }
            if (auto* result = std::get_if<std::shared_ptr<Inspection>>(&outcome)) {
                show_inspection(std::move(**result));
                emit inspection_finished();
            } else {
                clear_earlier_run();
                show_message(failure_message(std::get<Failure>(outcome)), true);
            }
            if (finishing) {
                show_finished_run();
            } else {
                refresh_run_page();
                refresh_rail();
            }
        });
}

std::optional<std::uint64_t> PipelineWindow::free_room(std::filesystem::path folder) {
    // The folder, or the nearest folder above it that is there.
    std::error_code error;
    while (!folder.empty() && !std::filesystem::exists(folder, error)) {
        if (folder == folder.parent_path()) {
            return std::nullopt;
        }
        folder = folder.parent_path();
    }
    const std::filesystem::space_info space = std::filesystem::space(folder, error);
    if (error || folder.empty()) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(space.available);
}

void PipelineWindow::store_arrangement() {
    if (store_ == nullptr || restoring_) {
        return;
    }
    store_->setValue(arrangement_key, text_of(pre::arrangement_json(arrangement_)));
    store_->setValue(arrangement_in_file_key, !arrangement_unsaved());
}

bool PipelineWindow::arrangement_unsaved() const {
    return !(arrangement_ == empty_arrangement_) &&
           !(arrangement_in_file_ && arrangement_ == *arrangement_in_file_);
}

void PipelineWindow::note_arrangement_in_file() {
    arrangement_in_file_ = arrangement_;
    store_arrangement();
}

void PipelineWindow::restore_arrangement() {
    if (store_ == nullptr) {
        return;
    }
    // The arrangement of the earlier window is of version 1, which is not read.
    store_->remove(former_arrangement_key);
    const QString kept = store_->value(arrangement_key).toString();
    if (kept.isEmpty()) {
        return;
    }
    try {
        restoring_ = true;
        set_arrangement(pre::parse_arrangement(kept.toStdString()));
        if (store_->value(arrangement_in_file_key, false).toBool()) {
            arrangement_in_file_ = arrangement_;
        }
        restoring_ = false;
    } catch (const std::exception& error) {
        restoring_ = false;
        log_.warning(tr("The arrangement kept for Preprocessing cannot be read: %1")
                         .arg(pipeline::engine_text(error.what())));
    }
}

std::optional<std::size_t> PipelineWindow::frame_index(const std::string& path) const {
    for (std::size_t i = 0; i < arrangement_.frames.size(); ++i) {
        if (arrangement_.frames[i].path == path) {
            return i;
        }
    }
    return std::nullopt;
}

void PipelineWindow::add_files(const QStringList& paths, std::optional<pre::FrameKind> kind,
                               std::optional<bool> master) {
    if (paths.isEmpty() || running_) {
        return;
    }
    ++reads_pending_;
    refresh_frames();
    const int generation = list_generation_;
    // The frame files of the files and folders as the engine lists them (as the command line,
    // Python and the assistants do), with a sentence for each that gives none.
    struct Listed {
        std::vector<std::string> files;
        std::vector<std::string> problems;
    };
    std::vector<std::filesystem::path> given;
    for (const QString& path : paths) {
        given.push_back(to_path(path));
    }
    run_in_background<Listed>(
        pool_, this,
        [given](const std::function<void(double)>& /*progress*/) {
            Listed listed;
            for (const std::filesystem::path& path : given) {
                try {
                    for (std::string& file : pre::frame_files(path)) {
                        listed.files.push_back(std::move(file));
                    }
                } catch (const std::exception& problem) {
                    listed.problems.emplace_back(problem.what());
                }
            }
            return listed;
        },
        [this, kind, master, generation](Outcome<Listed> outcome) {
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                show_message(failure_message(*failure), true);
                read_done();
                return;
            }
            if (generation != list_generation_) {
                read_done();
                return;
            }
            const Listed& listed = std::get<Listed>(outcome);
            if (!listed.problems.empty()) {
                QStringList problems;
                for (const std::string& problem : listed.problems) {
                    problems << pipeline::engine_text(problem);
                }
                show_message(problems.join(QLatin1Char(' ')), true);
            }
            std::vector<std::size_t> added;
            int known = 0;
            for (const std::string& path : listed.files) {
                if (frame_index(path)) {
                    ++known;
                    continue;
                }
                arrangement_.frames.push_back(pre::ArrangedFrame{path, kind, master});
                pre::Frame frame;
                frame.path = path;
                frame.kind_choice = kind;
                frame.master_choice = master;
                frames_.push_back(std::move(frame));
                added.push_back(frames_.size() - 1);
            }
            left_as_known_ += known;
            if (!added.empty()) {
                clear_earlier_run();
                withdraw_run(tr("The run asked for is withdrawn: the arrangement changed while the "
                                "content of the frames was read. Run starts it anew."));
                run_shown_ = running_;
                store_arrangement();
                read_frames(std::move(added));
            }
            read_done();
        });
}

void PipelineWindow::read_frames(std::vector<std::size_t> indices) {
    using Headers = std::vector<std::pair<pre::Frame, Stamp>>;
    const int generation = generation_;
    const pre::RecognitionOptions options = arrangement_.recognition;
    for (std::size_t start = 0; start < indices.size(); start += files_per_task) {
        std::vector<pre::Frame> part;
        for (std::size_t i = start; i < std::min(indices.size(), start + files_per_task); ++i) {
            part.push_back(frames_[indices[i]]);
        }
        ++reads_pending_;
        run_in_background<Headers>(
            pool_, this,
            [part, options](const std::function<void(double)>& /*progress*/) {
                Headers read;
                for (const pre::Frame& frame : part) {
                    const auto stamp = pre::frame_identity(to_path(text_of(frame.path)));
                    pre::Frame each = pre::read_frame(frame.path, frame.kind_choice, options);
                    each.master_choice = frame.master_choice;
                    read.emplace_back(std::move(each), stamp);
                }
                return read;
            },
            [this, generation](Outcome<Headers> outcome) {
                if (generation == generation_) {
                    if (auto* read = std::get_if<Headers>(&outcome)) {
                        for (auto& [frame, stamp] : *read) {
                            if (const auto index = frame_index(frame.path)) {
                                header_stamps_[frame.path] = stamp;
                                frames_[*index].facts = std::move(frame.facts);
                                frames_[*index].problem = std::move(frame.problem);
                            }
                        }
                    } else {
                        show_message(failure_message(std::get<Failure>(outcome)), true);
                    }
                }
                read_done();
            });
    }
}

void PipelineWindow::read_done() {
    --reads_pending_;
    if (reads_pending_ > 0) {
        refresh_frames();
        return;
    }
    if (left_as_known_ > 0) {
        show_message(tr("%n file(s) were in the list already.", nullptr, left_as_known_));
        left_as_known_ = 0;
    }
    replan();
    if (page() == Page::run && !running_) {
        look_at_earlier_run();
        refresh_run_page();
        refresh_rail();
    }
    emit reading_finished();
}

void PipelineWindow::remove_frames(const QStringList& paths) {
    if (running_ || paths.isEmpty()) {
        return;
    }
    std::set<std::string> gone;
    for (const QString& path : paths) {
        gone.insert(path.toStdString());
        // A light that goes is left out by hand no more.
        arrangement_.left_out.erase(path.toStdString());
    }
    for (std::size_t i = arrangement_.frames.size(); i-- > 0;) {
        if (gone.count(arrangement_.frames[i].path) > 0) {
            arrangement_.frames.erase(arrangement_.frames.begin() + static_cast<std::ptrdiff_t>(i));
            frames_.erase(frames_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    arrangement_changed();
}

void PipelineWindow::clear_frames() {
    if (running_ || arrangement_.frames.empty()) {
        return;
    }
    // Headers still read, and files still listed, are for frames no longer in the list.
    ++generation_;
    ++list_generation_;
    arrangement_.frames.clear();
    arrangement_.left_out.clear();
    frames_.clear();
    arrangement_changed();
}

void PipelineWindow::restore_frames(const std::vector<pre::ArrangedFrame>& before) {
    if (running_) {
        return;
    }
    std::vector<std::size_t> added;
    // Each frame given back goes after the frame before it in the list before.
    std::size_t place = 0;
    for (const pre::ArrangedFrame& arranged : before) {
        if (const auto index = frame_index(arranged.path)) {
            place = *index + 1;
            continue;
        }
        arrangement_.frames.insert(arrangement_.frames.begin() + static_cast<std::ptrdiff_t>(place),
                                   arranged);
        pre::Frame frame;
        frame.path = arranged.path;
        frame.kind_choice = arranged.kind;
        frame.master_choice = arranged.master;
        frames_.insert(frames_.begin() + static_cast<std::ptrdiff_t>(place), std::move(frame));
        for (std::size_t& each : added) {
            each += each >= place ? 1 : 0;
        }
        added.push_back(place);
        ++place;
    }
    if (added.empty()) {
        return;
    }
    read_frames(std::move(added));
    arrangement_changed();
}

void PipelineWindow::set_kind(const QStringList& paths, std::optional<pre::FrameKind> kind) {
    if (running_) {
        return;
    }
    for (const QString& path : paths) {
        if (const auto index = frame_index(path.toStdString())) {
            arrangement_.frames[*index].kind = kind;
        }
    }
    arrangement_changed();
}

void PipelineWindow::set_master(const QStringList& paths, std::optional<bool> master) {
    if (running_) {
        return;
    }
    for (const QString& path : paths) {
        if (const auto index = frame_index(path.toStdString())) {
            arrangement_.frames[*index].master = master;
        }
    }
    arrangement_changed();
}

void PipelineWindow::name_target(const std::string& group_key, const QString& name) {
    if (running_) {
        return;
    }
    if (name.trimmed().isEmpty()) {
        arrangement_.targets.erase(group_key);
    } else {
        arrangement_.targets[group_key] = name.trimmed().toStdString();
    }
    arrangement_changed();
}

void PipelineWindow::keep_apart(const std::string& keyword,
                                std::optional<pre::KeepApartScope> scope) {
    if (running_) {
        return;
    }
    auto& kept = arrangement_.grouping.keep_apart;
    std::erase_if(kept, [&](const pre::KeepApart& each) { return each.keyword == keyword; });
    if (scope) {
        kept.push_back(pre::KeepApart{keyword, *scope});
    }
    // The keyword is read from the headers only where it is asked for.
    auto& keywords = arrangement_.recognition.keywords;
    if (scope && std::find(keywords.begin(), keywords.end(), keyword) == keywords.end()) {
        const auto& candidates = pre::keep_apart_candidates();
        if (std::find(candidates.begin(), candidates.end(), keyword) == candidates.end()) {
            keywords.push_back(keyword);
            std::vector<std::size_t> all(frames_.size());
            for (std::size_t i = 0; i < all.size(); ++i) {
                all[i] = i;
            }
            ++generation_;
            read_frames(std::move(all));
        }
    }
    arrangement_changed();
}

void PipelineWindow::choose_master(const std::string& group_key, pre::Role role,
                                   const std::optional<std::string>& master) {
    if (running_) {
        return;
    }
    if (master) {
        arrangement_.choices[{group_key, role}] = *master;
    } else {
        arrangement_.choices.erase({group_key, role});
    }
    arrangement_changed();
}

void PipelineWindow::choose_reference(const std::string& target_key,
                                      const std::optional<std::string>& light) {
    if (running_) {
        return;
    }
    if (light) {
        arrangement_.references[target_key] = *light;
    } else {
        arrangement_.references.erase(target_key);
    }
    arrangement_changed();
}

void PipelineWindow::set_preset(pre::Preset preset) {
    if (running_) {
        refresh_preset();
        return;
    }
    pre::apply_preset(arrangement_.settings, preset);
    arrangement_.settings.preset = preset;
    arrangement_changed();
    show_message(tr("The settings for all and the switches are those of %1 now; own settings "
                    "stayed.")
                     .arg(pipeline::preset_name(preset)));
}

void PipelineWindow::set_process_on(pre::ProcessId process, bool on) {
    if (running_) {
        refresh_rail();
        return;
    }
    arrangement_.settings.of(process).on = on;
    arrangement_changed();
}

void PipelineWindow::set_scope_on(pre::ProcessId process, const pre::Scope& scope,
                                  std::optional<bool> on) {
    if (running_) {
        return;
    }
    pre::ProcessSettings& settings = arrangement_.settings.of(process);
    settings.own_settings(scope).on = on;
    std::erase_if(settings.own, [&](const pre::OwnSettings& each) {
        return each.scope == scope && each.values.empty() && !each.on;
    });
    arrangement_changed();
}

void PipelineWindow::edit_settings(const std::function<void(pre::Settings&)>& edit) {
    if (running_) {
        return;
    }
    edit(arrangement_.settings);
    arrangement_changed();
}

void PipelineWindow::set_output_folder(const QString& folder) {
    const auto path = pre::output_folder_text(QDir::fromNativeSeparators(folder).toStdString());
    const bool change = !running_ && path != arrangement_.output_folder;
    if (change) {
        arrangement_.output_folder = path;
    }
    {
        const QSignalBlocker blocker(folder_field_);
        folder_field_->setText(QDir::toNativeSeparators(text_of(arrangement_.output_folder)));
    }
    if (!change) {
        return;
    }
    system_findings_.clear();
    free_bytes_.reset();
    arrangement_changed();
}

void PipelineWindow::reset_settings() {
    if (running_) {
        return;
    }
    // As a new window has them; the keywords read for Keep Apart By belong to the frames.
    const pre::Arrangement fresh;
    pre::RecognitionOptions recognition = fresh.recognition;
    recognition.keywords = arrangement_.recognition.keywords;
    const pre::RecognitionOptions& was = arrangement_.recognition;
    const bool read_again = recognition.kind_from_path != was.kind_from_path ||
                            recognition.xisf_properties != was.xisf_properties ||
                            recognition.path_values != was.path_values ||
                            recognition.path_before_header != was.path_before_header;
    arrangement_.settings = fresh.settings;
    arrangement_.recognition = recognition;
    arrangement_.run = fresh.run;
    system_findings_.clear();
    free_bytes_.reset();
    if (read_again) {
        // What the frames are depends on how they are recognised: read them again.
        std::vector<std::size_t> all(frames_.size());
        for (std::size_t i = 0; i < all.size(); ++i) {
            all[i] = i;
        }
        ++generation_;
        read_frames(std::move(all));
    }
    arrangement_changed();
}

void PipelineWindow::reset_process(pre::ProcessId process) {
    if (running_) {
        return;
    }
    pre::ProcessSettings& settings = arrangement_.settings.of(process);
    const bool on = settings.on;
    settings = pre::preset_settings(arrangement_.settings.preset).of(process);
    settings.on = on;
    arrangement_changed();
}

QString PipelineWindow::output_folder() const { return text_of(arrangement_.output_folder); }

void PipelineWindow::set_run_settings(const pre::RunSettings& run) {
    if (running_) {
        return;
    }
    arrangement_.run = run;
    system_findings_.clear();
    free_bytes_.reset();
    arrangement_changed();
}

void PipelineWindow::set_arrangement(pre::Arrangement arrangement) {
    if (running_) {
        return;
    }
    withdraw_run(tr("The run asked for is withdrawn: another arrangement took the place of its "
                    "own while the content of the frames was read. Run starts it anew."));
    ++generation_;
    ++list_generation_;
    arrangement_ = std::move(arrangement);
    clear_earlier_run();
    reviewed_stack_.clear();
    stopped_for_review_.clear();
    run_plan_ = {};
    reports_.clear();
    run_log_.clear();
    run_error_.clear();
    run_cancelled_ = false;
    frames_.clear();
    std::vector<std::size_t> all;
    for (const pre::ArrangedFrame& arranged : arrangement_.frames) {
        pre::Frame frame;
        frame.path = arranged.path;
        frame.kind_choice = arranged.kind;
        frame.master_choice = arranged.master;
        frames_.push_back(std::move(frame));
        all.push_back(frames_.size() - 1);
    }
    system_findings_.clear();
    free_bytes_.reset();
    {
        const QSignalBlocker blocker(folder_field_);
        folder_field_->setText(QDir::toNativeSeparators(text_of(arrangement_.output_folder)));
    }
    run_shown_ = false;
    store_arrangement();
    read_frames(std::move(all));
    replan();
}

bool PipelineWindow::load_arrangement(const QString& file, QString* problem) {
    const auto refuse = [&](const QString& why) {
        if (problem != nullptr) {
            *problem = why;
        }
        show_message(why, true);
        return false;
    };
    if (running_) {
        return refuse(tr("An arrangement cannot be loaded while the run lasts."));
    }
    // The arrangement a run wrote beside its record: the run, to go on with it.
    const QFileInfo info(file);
    const QDir logs = info.dir();
    if (info.fileName() == QLatin1String("arrangement.json") &&
        logs.dirName() == QLatin1String("logs") &&
        QFileInfo::exists(logs.filePath(QStringLiteral("journal.json")))) {
        return open_run_folder(QDir::cleanPath(logs.absoluteFilePath(QStringLiteral(".."))),
                               problem);
    }
    std::vector<std::string> remarks;
    pre::Arrangement read;
    try {
        read = pre::read_arrangement(to_path(file), &remarks);
    } catch (const pre::ArrangementError& error) {
        return refuse(tr("%1 is refused: %2")
                          .arg(QFileInfo(file).fileName(), pipeline::engine_text(error.what())));
    } catch (const std::exception& error) {
        return refuse(
            tr("%1 cannot be read: %2").arg(QDir::toNativeSeparators(file), text_of(error.what())));
    }
    const bool withdrawn = run_waiting();
    set_arrangement(std::move(read));
    note_arrangement_in_file();
    for (const std::string& remark : remarks) {
        log_.warning(tr("Arrangement %1: %2").arg(QFileInfo(file).fileName(), text_of(remark)));
    }
    QString loaded = remarks.empty()
                         ? tr("Loaded the arrangement %1.").arg(QFileInfo(file).fileName())
                         : tr("Loaded the arrangement %1; %n remark(s) are in the "
                              "console.",
                              nullptr, static_cast<int>(remarks.size()))
                               .arg(QFileInfo(file).fileName());
    if (withdrawn) {
        // The run asked for before belongs to the arrangement before.
        loaded += QLatin1Char(' ') +
                  tr("The run asked for before it is withdrawn; Run starts a run of it.");
    }
    show_message(loaded);
    return true;
}

bool PipelineWindow::open_run_folder(const QString& folder, QString* problem) {
    const auto refuse = [&](const QString& why) {
        if (problem != nullptr) {
            *problem = why;
        }
        show_message(why, true);
        return false;
    };
    if (running_) {
        return refuse(tr("An arrangement cannot be loaded while the run lasts."));
    }
    std::vector<std::string> remarks;
    pre::Arrangement read;
    try {
        read = pre::resumed_arrangement(to_path(folder), &remarks);
    } catch (const std::exception& error) {
        return refuse(pipeline::engine_text(error.what()));
    }
    set_arrangement(std::move(read));
    note_arrangement_in_file();
    for (const std::string& remark : remarks) {
        log_.warning(tr("Arrangement of the run in %1: %2")
                         .arg(QDir::toNativeSeparators(folder), text_of(remark)));
    }
    look_at_earlier_run();
    refresh_run_page();
    show_message(tr("Took the arrangement of the run in %1, with Existing results Skip: Run goes "
                    "on with it, taking every step whose frames and settings are unchanged.")
                     .arg(QDir::toNativeSeparators(folder)));
    return true;
}

bool PipelineWindow::save_arrangement(const QString& file, QString* problem, bool replace) {
    try {
        if (replace)
            pre::write_arrangement(arrangement_, to_path(file));
        else
            write_new_file(to_path(file), pre::arrangement_json(arrangement_));
    } catch (const std::exception& error) {
        const QString why = tr("%1 cannot be written: %2")
                                .arg(QDir::toNativeSeparators(file), text_of(error.what()));
        if (problem != nullptr) {
            *problem = why;
        }
        show_message(why, true);
        return false;
    }
    note_arrangement_in_file();
    show_message(tr("Saved the arrangement as %1.").arg(QDir::toNativeSeparators(file)));
    return true;
}

void PipelineWindow::choose_load() {
    const QString file = file_dialogs::open_file(this, tr("Load Arrangement"), QString(),
                                                 tr("Arrangements (*.json);;All files (*)"));
    if (!file.isEmpty()) {
        open_arrangement(file);
    }
}

bool PipelineWindow::open_arrangement(const QString& file, QString* problem) {
    // While a run lasts, load_arrangement refuses.
    if (!running_ && arrangement_unsaved() &&
        QMessageBox::question(this, tr("Load Arrangement"),
                              tr("The frames, choices and settings in Preprocessing are not saved "
                                 "as an arrangement. Replace them with %1?")
                                  .arg(QFileInfo(file).fileName()),
                              QMessageBox::Discard | QMessageBox::Cancel,
                              QMessageBox::Cancel) != QMessageBox::Discard) {
        const QString kept =
            tr("The arrangement was kept; %1 was not loaded.").arg(QFileInfo(file).fileName());
        if (problem != nullptr) {
            *problem = kept;
        }
        show_message(kept);
        return false;
    }
    return load_arrangement(file, problem);
}

void PipelineWindow::choose_save() {
    const auto title = tr("Save Arrangement");
    QString file = file_dialogs::save_file(this, title, {}, tr("Arrangements (*.json)"),
                                           nullptr, false);
    if (file.isEmpty()) {
        return;
    }
    // The extension of the kind where the name has none.
    if (QFileInfo(file).suffix().isEmpty()) {
        file += QStringLiteral(".json");
    }
    if (const auto replace = file_dialogs::confirm_save(this, title, file))
        save_arrangement(file, nullptr, *replace);
}

void PipelineWindow::choose_output_folder() {
    const QString folder = file_dialogs::choose_folder(this, tr("Output Folder"), output_folder());
    if (!folder.isEmpty()) {
        set_output_folder(folder);
    }
}

std::vector<pre::Finding> PipelineWindow::findings() const {
    std::vector<pre::Finding> all = plan_.findings;
    for (const pre::Finding& finding : system_findings_) {
        if (std::find(all.begin(), all.end(), finding) == all.end()) {
            all.push_back(finding);
        }
    }
    return all;
}

bool PipelineWindow::contents_ready() {
    if (!arrangement_.run.compare_content || arrangement_.output_folder.empty()) {
        return true;
    }
    std::vector<std::filesystem::path> unread = pre::unread_contents(plan_);
    if (unread.empty()) {
        return true;
    }
    if (reading_contents_) {
        return false;
    }
    reading_contents_ = true;
    show_message(tr("The content of %n frame(s) is read to compare them with the earlier run.",
                    nullptr, static_cast<int>(unread.size())));
    run_in_background<int>(
        pool_, this,
        [unread = std::move(unread),
         budget = arrangement_.run.memory()](const std::function<void(double)>& /*progress*/) {
            pre::read_contents(unread, budget);
            return 0;
        },
        [this](const Outcome<int>& outcome) {
            reading_contents_ = false;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                run_when_read_.reset();
                refresh_running();
                show_message(failure_message(*failure), true);
                return;
            }
            if (const std::optional<std::string> asked = std::exchange(run_when_read_, {})) {
                refresh_running();
                // The run belongs to the arrangement and output folder it was asked for with.
                if (*asked == pre::arrangement_json(arrangement_)) {
                    run();
                } else {
                    show_message(tr("The run asked for is withdrawn: the arrangement changed "
                                    "while the content of the frames was read. Run starts it "
                                    "anew."));
                }
                return;
            }
            if (page() == Page::check) {
                check_system();
            } else if (page() == Page::star_alignment && !earlier_) {
                look_at_earlier_run();
            } else if (page() == Page::run && !running_) {
                look_at_earlier_run();
                refresh_run_page();
            }
        });
    return false;
}

void PipelineWindow::withdraw_run(const QString& why) {
    if (!run_when_read_) {
        return;
    }
    run_when_read_.reset();
    refresh_running();
    show_message(why);
}

void PipelineWindow::check_system() {
    if (running_) {
        // The window's own run holds the output folder: the findings of its start stay.
        refresh_check();
        return;
    }
    if (!contents_ready()) {
        return;
    }
    const auto request = ++system_check_;
    if (arrangement_.output_folder.empty()) {
        system_findings_.clear();
        free_bytes_.reset();
        refresh_check();
        refresh_rail();
        refresh_problem();
        return;
    }
    struct Check {
        std::vector<pre::Finding> findings;
        std::optional<std::uint64_t> free;
    };
    run_in_background<Check>(
        pool_, this,
        [plan = plan_](const std::function<void(double)>&) {
            return Check{pre::system_findings(plan), free_room(plan.output_folder)};
        },
        [this, request](Outcome<Check> outcome) {
            if (request != system_check_ || running_) {
                return;
            }
            if (auto* check = std::get_if<Check>(&outcome)) {
                system_findings_ = std::move(check->findings);
                free_bytes_ = check->free;
            } else {
                system_findings_.clear();
                free_bytes_.reset();
                show_message(failure_message(std::get<Failure>(outcome)), true);
            }
            refresh_check();
            refresh_rail();
            refresh_problem();
        });
}

// Pages.

void PipelineWindow::show_page(Page page) {
    if (QTreeWidgetItem* item = rail_items_.at(page)) {
        rail_->setCurrentItem(item);
    }
    pages_->setCurrentWidget(page_widgets_.at(page));
}

PipelineWindow::Page PipelineWindow::page() const {
    for (const auto& [page, widget] : page_widgets_) {
        if (widget == pages_->currentWidget()) {
            return page;
        }
    }
    return Page::frames;
}

QWidget* PipelineWindow::page_widget(Page page) const { return page_widgets_.at(page); }

PipelineWindow::ProcessPage* PipelineWindow::page_of(pre::ProcessId process) {
    const auto found = processes_.find(process);
    return found == processes_.end() ? nullptr : &found->second;
}

const PipelineWindow::ProcessPage* PipelineWindow::page_of(pre::ProcessId process) const {
    const auto found = processes_.find(process);
    return found == processes_.end() ? nullptr : &found->second;
}

QTreeWidget* PipelineWindow::scope_view(pre::ProcessId process) const {
    const ProcessPage* page = page_of(process);
    return page != nullptr ? page->scopes : nullptr;
}

QComboBox* PipelineWindow::scope_box(pre::ProcessId process) const {
    const ProcessPage* page = page_of(process);
    return page != nullptr ? page->scope_box : nullptr;
}

ScopedParameterForm* PipelineWindow::settings_form(pre::ProcessId process) const {
    const ProcessPage* page = page_of(process);
    return page != nullptr ? page->form : nullptr;
}

ProcessIconHandle* PipelineWindow::keep_button(pre::ProcessId process) const {
    const ProcessPage* page = page_of(process);
    return page != nullptr ? page->keep : nullptr;
}

pre::Scope PipelineWindow::shown_scope(pre::ProcessId process) const {
    const ProcessPage* page = page_of(process);
    return page != nullptr ? page->form->scope() : pre::Scope{};
}

void PipelineWindow::show_scope(pre::ProcessId process, const pre::Scope& scope) {
    ProcessPage* page = page_of(process);
    if (page == nullptr) {
        return;
    }
    int index = 0;
    for (std::size_t i = 0; i < page->choices.size(); ++i) {
        if (!page->choices[i].empty() && page->choices[i].back() == scope) {
            index = static_cast<int>(i) + 1;
        }
    }
    page->scope_box->setCurrentIndex(index);
    show_chosen_scope(*page);
}

void PipelineWindow::go_to(const pre::Place& place) {
    switch (place.kind) {
    case pre::PlaceKind::frames:
        show_page(Page::frames);
        return;
    case pre::PlaceKind::run:
        show_page(Page::run);
        if (arrangement_.output_folder.empty()) {
            folder_field_->setFocus();
        }
        return;
    case pre::PlaceKind::masters: {
        // A group of lights is on Calibration, a group of flats on Masters.
        bool lights = false;
        for (const pre::Group& group : plan_.groups) {
            if (group.key == place.scope.key) {
                lights = group.kind == pre::FrameKind::light;
            }
        }
        const pre::ProcessId process =
            lights ? pre::ProcessId::calibration : pre::ProcessId::masters;
        show_page(page_of_process(process));
        if (place.scope.kind != pre::ScopeKind::all) {
            show_scope(process, place.scope);
        }
        return;
    }
    case pre::PlaceKind::process:
        break;
    }
    if (!place.process) {
        show_page(Page::check);
        return;
    }
    show_page(page_of_process(*place.process));
    if (place.scope.kind != pre::ScopeKind::all) {
        show_scope(*place.process, place.scope);
    }
}

// Process icons.

std::optional<ProcessIcon> PipelineWindow::icon(pre::ProcessId process) const {
    const IconCommand* command = find_icon_command(pre::process_identifier(process));
    const ProcessPage* page = page_of(process);
    if (command == nullptr || page == nullptr) {
        return std::nullopt;
    }
    ProcessIcon kept = ProcessIcon::with_defaults(*command);
    const ParameterSet values = page->form->values();
    for (const ParameterDeclaration& parameter : kept.parameters.declaration().parameters) {
        try {
            kept.parameters.set_from_text(parameter.identifier,
                                          values.to_text(parameter.identifier));
        } catch (const std::exception&) {
            // A value the command does not know (Automatic by count) stays at its default.
        }
    }
    return kept;
}

bool PipelineWindow::take_icon(const ProcessIcon& icon, QString* problem) {
    const auto refuse = [&](const QString& why) {
        if (problem != nullptr) {
            *problem = why;
        }
        show_message(why, true);
        return false;
    };
    if (icon.command == nullptr) {
        return refuse(tr("An icon of %1 sets no settings of Preprocessing.")
                          .arg(icon.process != nullptr
                                   ? to_qstring(icon.process->declaration().label)
                                   : icon.name));
    }
    const auto process = pre::process_from_identifier(icon.command->identifier);
    ProcessPage* page = process ? page_of(*process) : nullptr;
    if (page == nullptr) {
        return refuse(tr("An icon of %1 sets no settings of Preprocessing.")
                          .arg(to_qstring(icon.command->declaration().label)));
    }
    if (running_) {
        return refuse(tr("The settings take no icon while the run lasts."));
    }
    show_page(page_of_process(*process));
    const int taken = page->form->take_values(icon.parameters);
    show_message(tr("%1 took %n setting(s) of the icon %2.", nullptr, taken)
                     .arg(pipeline::process_name(*process), icon.name));
    return true;
}

// The run.

bool PipelineWindow::run() {
    if (running_ || reading()) {
        return false;
    }
    // Run checks the freshly read plan during preparation.
    replan(false);
    if (!contents_ready()) {
        // It runs once the content of the frames is read, if the arrangement stays as it is.
        run_when_read_ = pre::arrangement_json(arrangement_);
        refresh_running();
        return false;
    }
    if (arrangement_.output_folder.empty() || pre::output_folder_in_use(plan_.output_folder)) {
        check_system();
        show_page(Page::check);
        show_message(tr("The run cannot start: the check found problems."), true);
        return false;
    }
    ++inspection_;
    running_ = true;
    run_shown_ = false;
    stopped_for_review_.clear();
    run_cancelled_ = false;
    run_error_.clear();
    cancel_flag_ = std::make_shared<std::atomic<bool>>(false);
    elapsed_label_->setText(run_time_text(0.0));
    refresh_running();
    show_page(Page::run);
    struct Prepared {
        pre::Plan plan;
        std::vector<pre::Finding> findings;
        std::map<std::string, Stamp> stamps;
    };
    run_in_background<Prepared>(
        pool_, this,
        [arrangement = arrangement_, frames = frames_, previous = header_stamps_,
         cancel = cancel_flag_](const std::function<void(double)>&) mutable {
            Prepared prepared;
            for (auto& frame : frames) {
                if (cancel->load()) {
                    return prepared;
                }
                const auto stamp = pre::frame_identity(to_path(text_of(frame.path)));
                prepared.stamps[frame.path] = stamp;
                const auto old = previous.find(frame.path);
                if (frame.facts && stamp && old != previous.end() && old->second == stamp) {
                    continue;
                }
                auto fresh =
                    pre::read_frame(frame.path, frame.kind_choice, arrangement.recognition);
                fresh.master_choice = frame.master_choice;
                frame = std::move(fresh);
            }
            if (!cancel->load()) {
                prepared.plan = pre::make_plan(arrangement, frames);
            }
            if (!cancel->load()) {
                prepared.findings = pre::system_findings(prepared.plan);
            }
            return prepared;
        },
        [this](Outcome<Prepared> outcome) {
            if (cancel_flag_->load()) {
                run_cancelled_ = true;
                run_plan_ = plan_;
                reports_.assign(plan_.steps.size(), pre::StepReport{});
                run_log_.clear();
                run_timer_.invalidate();
                finish_run();
                return;
            }
            if (auto* prepared = std::get_if<Prepared>(&outcome)) {
                header_stamps_ = std::move(prepared->stamps);
                plan_ = std::move(prepared->plan);
                frames_ = plan_.frames;
                system_findings_ = std::move(prepared->findings);
                pre::Plan plan = plan_;
                plan.findings.insert(plan.findings.end(), system_findings_.begin(),
                                     system_findings_.end());
                if (plan.runnable()) {
                    start_plan(std::move(plan));
                    return;
                }
            }
            running_ = false;
            cancel_flag_.reset();
            refresh_running();
            refresh_all();
            show_page(Page::check);
            const auto* failure = std::get_if<Failure>(&outcome);
            show_message(failure ? failure_message(*failure)
                                 : tr("The run cannot start: the check found problems."),
                         true);
            emit run_finished();
        });
    return true;
}

void PipelineWindow::start_plan(pre::Plan plan) {
    std::shared_ptr<StarCatalogue> catalogue;
    const bool solving =
        std::any_of(plan.steps.begin(), plan.steps.end(),
                    [](const pre::Step& step) { return step.kind == pre::StepKind::plate_solve; });
    QString catalogue_note;
    if (solving && catalogue_source_) {
        try {
            catalogue = catalogue_source_();
        } catch (const std::exception& error) {
            catalogue_note = tr("The star catalogue cannot be opened, so Plate Solve does not run: "
                                "%1")
                                 .arg(text_of(error.what()));
        }
    }
    run_plan_ = plan;
    reports_.assign(plan.steps.size(), pre::StepReport{});
    fractions_.assign(plan.steps.size(), 0.0);
    started_.assign(plan.steps.size(), QElapsedTimer{});
    run_timer_.start();
    elapsed_label_->setText(run_time_text(0.0));
    run_log_.clear();
    run_shown_ = true;
    feed_ = std::make_shared<RunFeed>();
    const IntegrationDevice device = device_source_ ? device_source_() : IntegrationDevice{};
    log_.info(
        tr("Preprocessing runs %n step(s) into %1.", nullptr, static_cast<int>(plan.steps.size()))
            .arg(QDir::toNativeSeparators(output_folder())));
    if (!catalogue_note.isEmpty()) {
        log_.warning(catalogue_note);
    }
    auto feed = feed_;
    auto cancel = cancel_flag_;
    run_in_background<pre::RunReport>(
        pool_, this,
        [plan = std::move(plan), feed, cancel, device,
         catalogue](const std::function<void(double)>& /*progress*/) {
            ExecutionContext context;
            context.cancel = cancel.get();
            const OpenedIntegrationDevice opened = open_integration_device(device);
            context.gpu.device = opened.gpu.get();
            FeedObserver observer(feed);
            if (!opened.unopened.isEmpty()) {
                observer.note(opened.unopened.toStdString(), pre::NoteLevel::warning);
            }
            // The engine checks eligibility under the folder lock, including the frame
            // list and generation of each stack. An unreviewed stack always stops.
            return pre::run_plan(plan, context, &observer, catalogue.get(),
                                 pre::RunStop::continue_review);
        },
        [this](Outcome<pre::RunReport> outcome) {
            poll_run();
            if (auto* report = std::get_if<pre::RunReport>(&outcome)) {
                for (std::size_t i = 0; i < report->steps.size() && i < reports_.size(); ++i) {
                    reports_[i] = report->steps[i];
                }
                run_cancelled_ = report->cancelled;
                if (!report->record_error.empty()) {
                    run_error_ = tr("The final state of the run could not be saved. %1")
                                     .arg(QString::fromStdString(report->record_error));
                }
                stopped_for_review_ = report->waiting;
                run_log_ = report->log;
            } else {
                const Failure& failure = std::get<Failure>(outcome);
                run_cancelled_ = failure.kind == Failure::Kind::cancelled;
                if (!run_cancelled_) {
                    run_error_ = failure_message(failure);
                }
            }
            finish_run();
        });
    poll_timer_->start();
    refresh_all();
}

bool PipelineWindow::can_resume() const { return !running_ && earlier_ && earlier_->unfinished; }

bool PipelineWindow::resume() {
    if (running_) {
        return false;
    }
    // A programmatic Resume may be requested without first showing the Run page.
    if (!earlier_ && !reading() && contents_ready()) {
        show_inspection(inspect_run(plan_));
    }
    if (!can_resume()) {
        refresh_run_page();
        return false;
    }
    if (arrangement_.run.existing != ExistingResults::skip) {
        pre::RunSettings settings = arrangement_.run;
        settings.existing = ExistingResults::skip;
        set_run_settings(settings);
        log_.info(tr("Preprocessing: Existing results is Skip now, so that the record of the "
                     "earlier run decides which steps are taken from it."));
    }
    return run();
}

void PipelineWindow::cancel() {
    if (!running_) {
        withdraw_run(tr("The run asked for is withdrawn; the content of the frames is still read "
                        "for the next one."));
        return;
    }
    if (cancel_flag_) {
        cancel_flag_->store(true);
        show_message(tr("Cancelling: the run stops as soon as it can."));
    }
}

bool PipelineWindow::closing_ends_work() const {
    return run_waiting() || (running_ && cancel_flag_ && !cancel_flag_->load());
}

void PipelineWindow::poll_run() {
    if (!feed_) {
        return;
    }
    for (RunFeed::Event& event : feed_->take()) {
        if (event.what != RunFeed::Event::What::note && event.step >= reports_.size()) {
            continue;
        }
        switch (event.what) {
        case RunFeed::Event::What::started:
            reports_[event.step].state = pre::StepState::running;
            started_[event.step].start();
            break;
        case RunFeed::Event::What::progress:
            fractions_[event.step] = event.fraction;
            break;
        case RunFeed::Event::What::finished:
            reports_[event.step] = std::move(event.report);
            fractions_[event.step] = 1.0;
            break;
        case RunFeed::Event::What::note: {
            const QString line = tr("Preprocessing: %1").arg(pipeline::engine_text(event.line));
            if (event.level == pre::NoteLevel::error) {
                log_.error(line);
            } else if (event.level == pre::NoteLevel::warning) {
                log_.warning(line);
            } else {
                log_.info(line);
            }
            break;
        }
        }
    }
    progress_->setValue(static_cast<int>(run_fraction() * progress_steps));
    elapsed_label_->setText(run_time_text(static_cast<double>(run_timer_.elapsed()) / 1000.0));
    refresh_run_page();
    refresh_rail();
}

double PipelineWindow::run_fraction() const {
    if (reports_.empty()) {
        return 0.0;
    }
    double done = 0.0;
    for (std::size_t i = 0; i < reports_.size(); ++i) {
        const pre::StepState state = reports_[i].state;
        done += state == pre::StepState::running   ? fractions_[i]
                : state == pre::StepState::waiting ? 0.0
                                                   : 1.0;
    }
    return done / static_cast<double>(reports_.size());
}

void PipelineWindow::finish_run() {
    // The time goes on until the record is read, so that the window does not seem to hang.
    reading_record_ = true;
    refresh_run_page();
    look_at_earlier_run(true);
}

void PipelineWindow::show_finished_run() {
    poll_timer_->stop();
    reading_record_ = false;
    running_ = false;
    cancel_flag_.reset();
    feed_.reset();
    std::size_t done = 0;
    std::size_t failed = 0;
    for (pre::StepReport& report : reports_) {
        // What waits for the review stays waiting; what a run that ended did not reach is not run.
        if (report.state == pre::StepState::running ||
            (report.state == pre::StepState::waiting && stopped_for_review_.empty())) {
            report.state = run_cancelled_ ? pre::StepState::cancelled : pre::StepState::not_run;
        }
        if (report.state == pre::StepState::done) {
            ++done;
        } else if (report.state == pre::StepState::failed ||
                   report.state == pre::StepState::done_with_failures) {
            ++failed;
        }
    }
    run_seconds_ = run_timer_.isValid() ? static_cast<double>(run_timer_.elapsed()) / 1000.0 : 0.0;
    const QString time = run_time_text(run_seconds_);
    const QString summary =
        !run_error_.isEmpty() ? run_error_
        : run_cancelled_
            ? tr("The run was cancelled after %1 of %2 step(s) and %3; what the steps done wrote "
                 "stays.")
                  .arg(done)
                  .arg(reports_.size())
                  .arg(time)
        : !stopped_for_review_.empty()
            ? tr("The run waits for the review of %n stack(s) after %1: Review... shows the "
                 "lights of a stack in Frame Review, Continue goes on.",
                 nullptr, static_cast<int>(stopped_for_review_.size()))
                  .arg(time)
            : tr("The run ended after %4: %1 of %2 step(s) done, %3 with failures or failed.")
                  .arg(done)
                  .arg(reports_.size())
                  .arg(failed)
                  .arg(time);
    if (run_error_.isEmpty()) {
        log_.info(tr("Preprocessing: %1").arg(summary));
    } else {
        log_.error(run_error_);
    }
    show_message(summary, failed > 0 || !run_error_.isEmpty());
    if (run_error_.isEmpty() && !stopped_for_review_.empty() &&
        reviews_.size() < stopped_for_review_.size()) {
        review_unavailable();
    }
    refresh_running();
    refresh_frames();
    refresh_run_page();
    refresh_rail();
    // The run stopped for the review: it opens by itself, on the first stack.
    if (run_error_.isEmpty() && !stopped_for_review_.empty()) {
        if (const auto waiting = waiting_stacks(); !waiting.empty()) {
            review_stack(waiting.front(), true);
        }
    }
    emit run_finished();
}

QString PipelineWindow::report() const {
    if (run_plan_.steps.empty()) {
        return {};
    }
    return (run_error_.isEmpty() ? QString() : run_error_ + QLatin1Char('\n')) +
           pipeline::report_text(run_plan_, reports_);
}

QStringList PipelineWindow::results() const {
    QStringList files;
    for (std::size_t i = 0; i < run_plan_.steps.size() && i < reports_.size(); ++i) {
        const pre::ProcessId process = run_plan_.steps[i].process;
        if (process != pre::ProcessId::integration &&
            process != pre::ProcessId::drizzle_integration &&
            process != pre::ProcessId::combine_channels && process != pre::ProcessId::plate_solve) {
            continue;
        }
        const auto& step = run_plan_.steps[i];
        for (const std::filesystem::path& result : reports_[i].results) {
            // Weight exports belong to the run, but opening the stacks should not open
            // every individual light (or a CSV file).
            if (result == step.weights_csv ||
                (!step.weighted_copies.empty() &&
                 result.parent_path() == step.weighted_copies.begin()->second.parent_path())) {
                continue;
            }
            const QString file = path_text(result);
            if (QFileInfo::exists(file) && !files.contains(file)) {
                files << file;
            }
        }
    }
    // A solved result takes the place of the stack it solved: one file each.
    files.removeDuplicates();
    return files;
}

void PipelineWindow::refresh_running() {
    run_button_->setVisible(!running_);
    progress_->setVisible(running_);
    elapsed_label_->setVisible(running_);
    cancel_button_->setVisible(running_ || run_when_read_.has_value());
    for (QWidget* part :
         {static_cast<QWidget*>(load_button_), static_cast<QWidget*>(preset_box_),
          static_cast<QWidget*>(folder_field_), static_cast<QWidget*>(folder_button_),
          static_cast<QWidget*>(reset_button_)}) {
        part->setEnabled(!running_);
    }
    for (const auto& [page, widget] : page_widgets_) {
        if (page == Page::run || page == Page::check) {
            continue;
        }
        widget->setEnabled(!running_);
    }
    if (run_page_.existing != nullptr) {
        for (QWidget* part :
             {static_cast<QWidget*>(run_page_.existing),
              static_cast<QWidget*>(run_page_.intermediates),
              static_cast<QWidget*>(run_page_.format), static_cast<QWidget*>(run_page_.compare)}) {
            part->setEnabled(!running_);
        }
    }
    refresh_problem();
}

// Showing.

void PipelineWindow::refresh_all() {
    refresh_frames();
    for (auto& [process, page] : processes_) {
        refresh_process(page);
    }
    refresh_check();
    refresh_run_page();
    refresh_preset();
    refresh_rail();
    refresh_problem();
}

void PipelineWindow::refresh_preset() {
    const QSignalBlocker blocker(preset_box_);
    const pre::Preset preset = arrangement_.settings.preset;
    const auto differences = pre::preset_differences(arrangement_.settings, preset);
    for (int i = 0; i < preset_box_->count(); ++i) {
        const auto each = static_cast<pre::Preset>(preset_box_->itemData(i).toInt());
        preset_box_->setItemText(i, each == preset && !differences.empty()
                                        ? tr("%1, changed").arg(pipeline::preset_name(each))
                                        : pipeline::preset_name(each));
        if (each == preset) {
            preset_box_->setCurrentIndex(i);
        }
    }
    QStringList lines;
    for (const auto& [process, parameter] : differences) {
        QString what = parameter == "on" ? tr("on or off") : text_of(parameter);
        for (const ParameterDeclaration& declared : pipeline::declaration(process).parameters) {
            if (declared.identifier == parameter) {
                what = to_qstring(declared.label);
            }
        }
        lines << QStringLiteral("%1: %2").arg(pipeline::process_name(process), what);
    }
    preset_box_->setToolTip(lines.isEmpty() ? tr("The settings are those of the preset.")
                                            : tr("Changed from the preset:") + QLatin1Char('\n') +
                                                  lines.join(QLatin1Char('\n')));
}

void PipelineWindow::refresh_problem() {
    QString text;
    if (running_) {
        text = tr("The run is under way; the settings take no change until it ends.");
    } else {
        for (const pre::Finding& finding : findings()) {
            if (finding.severity == pre::Severity::problem) {
                text = pipeline::finding_text(finding);
                break;
            }
        }
    }
    QPalette palette = problem_line_->palette();
    palette.setColor(QPalette::WindowText, running_ ? text_colour() : problem_colour());
    problem_line_->setPalette(palette);
    problem_line_->setText(text);
    run_button_->setEnabled(!running_ && !reading() && plan_.runnable());
}

void PipelineWindow::show_message(const QString& text, bool problem) {
    QPalette palette = message_line_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_line_->setPalette(palette);
    message_line_->setText(text);
}

void PipelineWindow::show_explanation(const QString& text) { explanation_->set_text(text); }

void PipelineWindow::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

// Events.

void PipelineWindow::closeEvent(QCloseEvent* event) {
    if (closing_ends_work()) {
        const QPointer<PipelineWindow> alive(this);
        if (!close_question_ || !close_question_() || alive == nullptr) {
            event->ignore();
            return;
        }
        // The run may have ended while the question was open.
        if (closing_ends_work()) {
            end_work();
        }
    }
    store_arrangement();
    QWidget::closeEvent(event);
}

QStringList PipelineWindow::dropped_files(const QDropEvent& event) {
    QStringList files;
    const QMimeData* data = event.mimeData();
    if (data == nullptr || !data->hasUrls()) {
        return files;
    }
    for (const QUrl& url : data->urls()) {
        if (url.isLocalFile()) {
            files << url.toLocalFile();
        }
    }
    return files;
}

void PipelineWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && (!dropped_files(*event).isEmpty() ||
                      event->mimeData()->hasFormat(QLatin1String(process_icon_mime_type)))) {
        event->acceptProposedAction();
    }
}

void PipelineWindow::dropEvent(QDropEvent* event) {
    if (running_) {
        return;
    }
    if (event->mimeData()->hasFormat(QLatin1String(process_icon_mime_type))) {
        const ProcessIconReading read =
            read_process_icons(event->mimeData()->data(QLatin1String(process_icon_mime_type)));
        if (read.icons.empty()) {
            show_message(read.error.isEmpty() ? tr("The drop holds no icon.") : read.error, true);
            return;
        }
        if (take_icon(read.icons.front())) {
            event->acceptProposedAction();
        }
        return;
    }
    const QStringList files = dropped_files(*event);
    if (!files.isEmpty()) {
        add_files(files);
        show_page(Page::frames);
        event->acceptProposedAction();
    }
}

bool PipelineWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == problem_line_ && event->type() == QEvent::MouseButtonRelease &&
        !problem_line_->text().isEmpty() && !running_) {
        show_page(Page::check);
        return true;
    }
    if (watched == frames_page_.view->viewport() &&
        (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove ||
         event->type() == QEvent::Drop)) {
        auto* drop = static_cast<QDropEvent*>(event);
        const QStringList files = dropped_files(*drop);
        if (running_ || files.isEmpty()) {
            drop->ignore();
            return true;
        }
        if (event->type() == QEvent::Drop) {
            // On a kind's row: as that kind.
            std::optional<pre::FrameKind> kind;
            if (QTreeWidgetItem* item = frames_page_.view->itemAt(drop->position().toPoint())) {
                while (item->parent() != nullptr) {
                    item = item->parent();
                }
                const QVariant kind_data = item->data(0, Qt::UserRole + 1);
                if (kind_data.isValid()) {
                    kind = static_cast<pre::FrameKind>(kind_data.toInt());
                }
            }
            add_files(files, kind);
        }
        drop->acceptProposedAction();
        return true;
    }
    if (event->type() == QEvent::Enter && watched->property(help_property).isValid()) {
        show_explanation(watched->property(help_property).toString());
    } else if (event->type() == QEvent::Leave && watched->property(help_property).isValid()) {
        show_explanation(QString());
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace starbench::app
