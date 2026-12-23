// SPDX-License-Identifier: GPL-3.0-or-later

#include "drizzle_window.h"

#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "frame_review_link.h"
#include "help_tip.h"
#include "list_rows.h"
#include "log.h"
#include "option_texts.h"
#include "parameter_form.h"
#include "process_icon_handle.h"
#include "small_widgets.h"
#include "style.h"

#include <starbench/drizzle.h>

#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <exception>
#include <initializer_list>
#include <map>
#include <utility>

namespace starbench::app {

namespace {

constexpr const char* help_property = "starbench_help";

// Where the options are kept: by parameter identifier, the values as text.
const QString options_key = QStringLiteral("drizzle_integration/options");
const QString keyword_key = QStringLiteral("drizzle_integration/weight_keyword");

QHBoxLayout* new_row() {
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    return row;
}

QStringList dropped_files(const QDropEvent& event) {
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

/// The record among dropped files: the one file ending in .json.
QString dropped_record(const QDropEvent& event) {
    const QStringList files = dropped_files(event);
    if (files.size() != 1 ||
        !files.front().endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        return {};
    }
    return files.front();
}

QString fixed(double value, int decimals) {
    return std::isfinite(value) ? QString::number(value, 'f', decimals) : QString();
}

QString path_string(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

} // namespace

DrizzleWindow::DrizzleWindow(QThreadPool& pool, Log& log, QSettings* store, QWidget* parent)
    : QWidget(parent), pool_(pool), log_(log), store_(store) {
    setWindowTitle(tr("Drizzle Integration"));
    setObjectName(QStringLiteral("drizzle_integration"));
    setAcceptDrops(true);

    // The record and its frames at the left.
    auto* record_label = new QLabel(tr("Registration record"), this);
    record_field_ = new QLineEdit(this);
    record_field_->setObjectName(QStringLiteral("record"));
    record_field_->setReadOnly(true);
    record_field_->setPlaceholderText(tr("The registration.json of a Star Alignment"));
    record_button_ = new QPushButton(tr("Choose..."), this);
    record_button_->setObjectName(QStringLiteral("choose_record"));
    count_label_ = new QLabel(this);
    count_label_->setObjectName(QStringLiteral("frame_count"));
    auto* record_row = new_row();
    record_row->addWidget(record_label);
    record_row->addWidget(record_field_, 1);
    record_row->addWidget(record_button_);
    // Frame Review on the frames of the record; its rejected frames are unticked here.
    review_buttons_ =
        new FrameReviewButtons(review_hooks::ticking(
                                   tr("Drizzle Integration"), frames_, [this] { fill_table(); },
                                   [this](const QString& text) {
                                       result_message_ = text;
                                       result_problem_ = false;
                                       update_state();
                                   }),
                               this);
    record_row->addWidget(review_buttons_);
    record_row->addWidget(count_label_);

    table_ = new QTableWidget(0, column_count, this);
    table_->setObjectName(QStringLiteral("frames"));
    table_->setHorizontalHeaderLabels({tr("Use"), tr("Frame"), tr("Stars"), tr("FWHM"), tr("RMS"),
                                       tr("Weight"), tr("Rejected"), tr("Result")});
    table_->verticalHeader()->hide();
    use_list_rows(*table_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(false);
    table_->setTextElideMode(Qt::ElideMiddle);
    table_->horizontalHeader()->setStretchLastSection(true);
    const int character = table_->fontMetrics().averageCharWidth();
    const std::initializer_list<int> widths{5, 28, 7, 7, 7, 9, 9, 14};
    int column = 0;
    for (const int width : widths) {
        table_->horizontalHeader()->resizeSection(column++, character * width + 16);
    }
    table_->viewport()->setAcceptDrops(true);
    table_->viewport()->installEventFilter(this);

    auto* frames_column = new QVBoxLayout;
    frames_column->setSpacing(form_layout::row_spacing);
    frames_column->addLayout(record_row);
    auto* sources = new_row();
    alignment_button_ = new QPushButton(tr("Use last Star Alignment"), this);
    alignment_button_->setObjectName(QStringLiteral("use_last_alignment"));
    connect(alignment_button_, &QPushButton::clicked, this, &DrizzleWindow::use_last_alignment);
    sources->addWidget(alignment_button_);
    workspace_ = new FrameWorkspace(this, FrameWorkspace::Mode::drizzle);
    sources->addWidget(workspace_, 1);
    connect(workspace_, &FrameWorkspace::changed, this, &DrizzleWindow::update_state);
    frames_column->addLayout(sources);
    frames_column->addWidget(table_, 1);

    // The options at the right, with the window's own fields in their sections.
    form_ = new ParameterForm(drizzle_declaration(), this);
    form_->setObjectName(QStringLiteral("options"));
    keyword_field_ = new QLineEdit(this);
    keyword_field_->setObjectName(QStringLiteral("weight_keyword"));
    keyword_field_->setMaxLength(8);
    keyword_field_->setPlaceholderText(tr("Keyword"));
    form_->add_row(tr("Keyword"), keyword_field_, QStringLiteral("weights"));
    weight_map_field_ = new QLineEdit(this);
    weight_map_field_->setObjectName(QStringLiteral("weight_map_file"));
    form_->add_row(tr("Weight-map file"), weight_map_field_, QStringLiteral("weight_map"));
    form_->allow_scrolling();
    // Before the changes are followed: the kept options are not kept again.
    restore_options();

    auto* body = new_row();
    body->addLayout(frames_column, 1);
    body->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    body->addWidget(form_);

    // One place of fixed height for what keeps the run from starting and what a run did.
    message_label_ = new SteadyText(this);
    message_label_->setObjectName(QStringLiteral("message"));
    message_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    message_label_->set_least_lines(2);

    // The command row: Keep as Icon at the left, the output file, Drizzle at the right, whose
    // place the progress and Cancel take while the drizzle runs.
    keep_button_ = new ProcessIconHandle([this] { return icon(); }, this);
    keep_button_->set_texts(
        tr("Keeps these settings as an icon on the workspace that opens this window with them "
           "again."),
        ProcessIconHandle::Drops::files);
    connect(keep_button_, &QToolButton::clicked, this, &DrizzleWindow::keep_as_icon_requested);
    auto* output_label = new QLabel(tr("Output file"), this);
    output_field_ = new QLineEdit(this);
    output_field_->setObjectName(QStringLiteral("output_file"));
    output_field_->setMinimumWidth(character * 24);
    output_field_->setPlaceholderText(tr("The drizzled image, FITS or XISF"));
    browse_button_ = new QPushButton(tr("Choose..."), this);
    browse_button_->setObjectName(QStringLiteral("choose_output"));
    run_button_ = new QPushButton(tr("Drizzle"), this);
    run_button_->setObjectName(QStringLiteral("drizzle"));
    set_button_look(*run_button_, ButtonLook::primary);
    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("progress"));
    progress_->setRange(0, progress_steps);
    progress_->setTextVisible(false);
    progress_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    progress_->hide();
    cancel_button_ = new QPushButton(tr("Cancel"), this);
    cancel_button_->setObjectName(QStringLiteral("cancel"));
    cancel_button_->hide();
    auto* command_row = new_row();
    command_row->addWidget(keep_button_);
    command_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    command_row->addWidget(output_label);
    command_row->addWidget(output_field_, 3);
    command_row->addWidget(browse_button_);
    command_row->addWidget(progress_, 2, Qt::AlignVCenter);
    command_row->addWidget(cancel_button_);
    command_row->addWidget(run_button_);
    const int row_height =
        std::max(run_button_->sizeHint().height(), output_field_->sizeHint().height());
    for (QWidget* part : std::initializer_list<QWidget*>{keep_button_, browse_button_, run_button_,
                                                         cancel_button_, output_field_}) {
        part->setFixedHeight(row_height);
    }

    // What the window does, where the pointer rests on nothing that explains itself.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));
    explanation_->set_fallback(to_qstring(drizzle_declaration().summary));

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addLayout(body, 1);
    layout->addWidget(message_label_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addLayout(command_row);

    connect(record_button_, &QPushButton::clicked, this, &DrizzleWindow::choose_record);
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (!filling_ && item->column() == used_column) {
            set_used(item->row(), item->checkState() == Qt::Checked);
        }
    });
    connect(keyword_field_, &QLineEdit::textChanged, this, [this] {
        store_options();
        inputs_changed();
    });
    connect(weight_map_field_, &QLineEdit::textChanged, this, &DrizzleWindow::inputs_changed);
    connect(form_, &ParameterForm::changed, this, [this] {
        store_options();
        inputs_changed();
    });
    connect(form_, &ParameterForm::help_requested, this, &DrizzleWindow::show_explanation);
    connect(output_field_, &QLineEdit::textChanged, this, &DrizzleWindow::inputs_changed);
    connect(browse_button_, &QPushButton::clicked, this, &DrizzleWindow::choose_output_file);
    connect(run_button_, &QPushButton::clicked, this, [this] { run(); });
    connect(cancel_button_, &QPushButton::clicked, this, &DrizzleWindow::cancel);

    const QString record_help = tr(
        "Registration record: the transformations of the frames, written by Star Alignment "
        "with Destination: Frames and record or Record only. Choose it, or drop it on the window. "
        "The frames are read from where it says, or else from its folder.");
    const QString table_help =
        tr("The frames of the record: the check box says whether a frame is used. Each shows "
           "its stars, their median FWHM and the residual of its registration, and what the "
           "record says of it. After a run each frame shows its weight, the share of its "
           "samples rejected and what happened to it.");
    const QString keyword_help =
        tr("Keyword: the header keyword whose number is a frame's weight. Used with weights "
           "from a keyword.");
    const QString weight_map_help =
        tr("Weight-map file: where the weight map goes; empty, it goes beside the output file "
           "with _weights added to its name.");
    const QString output_help =
        tr("Output file: the drizzled image, a FITS or XISF file by its extension; its folder "
           "must exist.");
    const QString run_help =
        tr("Drizzle: drizzles the frames used, in the background, and writes the result and the "
           "weight map. The line above says what keeps it from running.");
    const QString cancel_help = tr("Cancel: stops the drizzle; no file is written.");
    const QString keep_help =
        tr("Keep as Icon: keeps the options and the keyword, with the record, its frames used "
           "or not, the weight-map file and the output file, as an icon on the workspace; a "
           "double-click on the icon opens this window with them again.") +
        QLatin1Char(' ') + ProcessIconHandle::drag_text(ProcessIconHandle::Drops::files);
    watch_for_help(record_field_, record_help);
    watch_for_help(record_button_, record_help);
    watch_for_help(table_, table_help);
    watch_for_help(keyword_field_, keyword_help);
    watch_for_help(weight_map_field_, weight_map_help);
    watch_for_help(output_field_, output_help);
    watch_for_help(browse_button_, output_help);
    watch_for_help(run_button_, run_help);
    watch_for_help(cancel_button_, cancel_help);
    watch_for_help(keep_button_, keep_help);
    show_explanation(QString());
    fill_table();
}

DrizzleWindow::~DrizzleWindow() {
    // The work, which owns its data, ends at its next check of the flag.
    if (cancel_) {
        cancel_->store(true);
    }
}

void DrizzleWindow::use_last_alignment() {
    if (running_) {
        return;
    }
    const auto source = alignment_source ? alignment_source() : nullptr;
    if (!source) {
        show_message(tr("Run Star Alignment first and keep its window open."), true);
        return;
    }
    alignment_ = source;
    record_ = source->record;
    record_field_->setText(tr("Last Star Alignment (in memory)"));
    record_error_.clear();
    report_.reset();
    result_message_.clear();
    frames_.clear();
    for (const auto& recorded : record_->frames) {
        Frame frame;
        frame.path = path_string(recorded.input);
        frame.found = source->originals.images.contains(recorded.input) ||
                      QFileInfo(frame.path).isFile();
        frame.used = recorded.status == RegisteredFrame::Status::registered;
        frames_.push_back(frame);
    }
    if (output_file().isEmpty()) {
        workspace_->use_memory();
    }
    fill_table();
}

bool DrizzleWindow::set_record(const QString& path) {
    if (running_) {
        return false;
    }
    const QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    alignment_.reset();
    record_field_->setText(QDir::toNativeSeparators(clean));
    record_.reset();
    record_error_.clear();
    frames_.clear();
    report_.reset();
    result_message_.clear();
    try {
        record_ = read_registration_record(to_path(clean));
    } catch (const std::exception& error) {
        record_error_ = tr("The record cannot be read: %1").arg(to_qstring(error.what()));
    }
    if (record_) {
        const std::filesystem::path folder = to_path(clean).parent_path();
        for (const RecordedFrame& recorded : record_->frames) {
            Frame frame;
            const std::filesystem::path found = find_recorded_frame(recorded.input, folder);
            frame.found = !found.empty();
            frame.path = path_string(frame.found ? found : recorded.input);
            frame.used = recorded.status == RegisteredFrame::Status::registered;
            frames_.push_back(frame);
        }
    }
    fill_table();
    return record_.has_value();
}

QString DrizzleWindow::record_path() const {
    return alignment_ ? QString() : QDir::fromNativeSeparators(record_field_->text().trimmed());
}

void DrizzleWindow::set_used(int row, bool used) {
    if (running_ || row < 0 || row >= static_cast<int>(frames_.size())) {
        return;
    }
    frames_[static_cast<std::size_t>(row)].used = used;
    result_message_.clear();
    fill_table();
}

bool DrizzleWindow::used(int row) const {
    return row >= 0 && row < static_cast<int>(frames_.size()) &&
           frames_[static_cast<std::size_t>(row)].used;
}

QString DrizzleWindow::output_file() const {
    return QDir::fromNativeSeparators(output_field_->text().trimmed());
}

void DrizzleWindow::set_output_file(const QString& path) {
    output_field_->setText(QDir::toNativeSeparators(path));
}

QString DrizzleWindow::weight_map_file() const {
    const QString given = QDir::fromNativeSeparators(weight_map_field_->text().trimmed());
    if (!given.isEmpty()) {
        return given;
    }
    return output_file().isEmpty() ? QString() : drizzle_weight_map_path(output_file());
}

DrizzleOptions DrizzleWindow::options() const {
    return drizzle_options_from(form_->parameters(), keyword_field_->text());
}

QString DrizzleWindow::problem() const {
    if (!record_error_.isEmpty()) {
        return record_error_;
    }
    if (!record_) {
        return tr("Choose the registration record of the frames, or drop it on the window.");
    }
    if (std::none_of(frames_.begin(), frames_.end(), [](const Frame& f) { return f.used; })) {
        return tr("No frame is used: tick the frames to drizzle.");
    }
    const ParameterSet parameters = form_->parameters();
    if (parameters.choice("weights") == "formula") {
        try {
            (void)WeightFormula(parameters.text("weight_formula"));
        } catch (const ParameterError& error) {
            return tr("Invalid weight formula (%1)").arg(QString::fromStdString(error.problem()));
        }
    }
    if (parameters.choice("weights") == "keyword" && keyword_field_->text().trimmed().isEmpty()) {
        return tr("Weights from a keyword need the keyword's name.");
    }
    if (workspace_->files()) {
        const bool overwrite = parameters.boolean("overwrite");
        if (output_file().isEmpty()) {
            return tr("Choose the output file.");
        }
        if (const QString why = drizzle_output_problem(output_file(), overwrite); !why.isEmpty()) {
            return why;
        }
        if (const QString why = drizzle_input_problem(output_file(), record_path(), *record_);
            !why.isEmpty()) {
            return why;
        }
        if (parameters.boolean("weight_map")) {
            const QString map = weight_map_file();
            if (const QString why = drizzle_output_problem(map, overwrite); !why.isEmpty()) {
                return tr("Weight map: %1").arg(why);
            }
            if (const QString why = drizzle_input_problem(map, record_path(), *record_);
                !why.isEmpty()) {
                return tr("Weight map: %1").arg(why);
            }
            if (QDir::cleanPath(map) == QDir::cleanPath(output_file())) {
                return tr("The weight map and the output must be different files.");
            }
        }
    }
    if (const QStringList problems = form_->problems(); !problems.isEmpty()) {
        return problems.join(QLatin1Char(' '));
    }
    return {};
}

void DrizzleWindow::fill_table() {
    filling_ = true;
    const QSignalBlocker blocker(table_);
    table_->setRowCount(static_cast<int>(frames_.size()));
    const std::size_t used = static_cast<std::size_t>(
        std::count_if(frames_.begin(), frames_.end(), [](const Frame& f) { return f.used; }));
    for (int row = 0; row < static_cast<int>(frames_.size()); ++row) {
        const Frame& frame = frames_[static_cast<std::size_t>(row)];
        const RecordedFrame& recorded = record_->frames[static_cast<std::size_t>(row)];
        const auto cell = [&](int column) {
            QTableWidgetItem* item = table_->item(row, column);
            if (item == nullptr) {
                item = new QTableWidgetItem;
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                table_->setItem(row, column, item);
            }
            return item;
        };
        QTableWidgetItem* use = cell(used_column);
        use->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        use->setCheckState(frame.used ? Qt::Checked : Qt::Unchecked);
        use->setToolTip(tr("Whether the frame is used."));
        QTableWidgetItem* name = cell(frame_column);
        const QString file = QFileInfo(path_string(recorded.input)).fileName();
        name->setText(recorded.is_reference ? tr("%1 (reference)").arg(file) : file);
        name->setToolTip(QDir::toNativeSeparators(path_string(recorded.input)));
        QFont font = table_->font();
        font.setBold(recorded.is_reference);
        name->setFont(font);
        const bool registered = recorded.status == RegisteredFrame::Status::registered;
        cell(stars_column)
            ->setText(recorded.stars > 0 ? QString::number(recorded.stars) : QString());
        cell(fwhm_column)->setText(fixed(recorded.median_fwhm, 2));
        cell(rms_column)
            ->setText(registered && !recorded.is_reference ? fixed(recorded.rms_residual, 3)
                                                           : QString());

        const std::optional<DrizzledFrame>& result = frame.result;
        const bool drizzled = result.has_value() && result->included;
        QStringList weights;
        if (drizzled) {
            for (const double weight : result->weight) {
                weights << QString::number(weight, 'g', 3);
            }
        }
        cell(weight_column)->setText(weights.join(QStringLiteral(", ")));
        cell(rejected_column)
            ->setText(drizzled && report_ && report_->first_pass
                          ? fixed(100.0 * drizzle_rejected_share(*result), 2) + QStringLiteral(" %")
                          : QString());
        QString outcome;
        QString why;
        if (result.has_value()) {
            outcome = result->included ? tr("drizzled") : tr("left out");
            why = to_qstring(result->reason);
        } else if (!frame.found && registered) {
            outcome = tr("file missing");
            why = tr("The file is neither where the record says nor in its folder.");
        } else {
            switch (recorded.status) {
            case RegisteredFrame::Status::registered:
                outcome = recorded.is_reference ? tr("reference") : tr("registered");
                break;
            case RegisteredFrame::Status::failed:
                outcome = tr("failed");
                why = to_qstring(recorded.error);
                break;
            case RegisteredFrame::Status::rejected:
                outcome = tr("left out");
                why = to_qstring(recorded.error);
                break;
            case RegisteredFrame::Status::not_started:
                outcome = tr("not started");
                break;
            }
        }
        cell(result_column)->setText(outcome);
        cell(result_column)->setToolTip(why);
    }
    count_label_->setText(
        tr("%1 of %n frame(s) used", nullptr, static_cast<int>(frames_.size())).arg(used));
    filling_ = false;
    update_state();
}

void DrizzleWindow::update_state() {
    if (review_buttons_ != nullptr) {
        review_buttons_->setEnabled(!running_ && !alignment_);
        review_buttons_->list_changed();
    }
    const QString problem_text = running_ ? QString() : problem();
    record_button_->setEnabled(!running_);
    alignment_button_->setEnabled(!running_);
    workspace_->setEnabled(!running_);
    browse_button_->setEnabled(!running_ && workspace_->files());
    output_field_->setEnabled(!running_ && workspace_->files());
    const ParameterSet parameters = form_->parameters();
    const bool keyword = parameters.choice("weights") == "keyword";
    keyword_field_->setEnabled(!running_ && keyword);
    keyword_field_->setToolTip(keyword ? QString() : tr("Used with weights from a keyword."));
    const bool map = parameters.boolean("weight_map");
    weight_map_field_->setEnabled(!running_ && workspace_->files() && map);
    weight_map_field_->setPlaceholderText(
        output_file().isEmpty() ? tr("Beside the output file")
                                : QDir::toNativeSeparators(drizzle_weight_map_path(output_file())));
    table_->setEnabled(!running_);
    form_->setEnabled(!running_);
    run_button_->setVisible(!running_);
    run_button_->setEnabled(problem_text.isEmpty());
    run_button_->setToolTip(problem_text);
    progress_->setVisible(running_);
    cancel_button_->setVisible(running_);
    // What the last run did stays until something changes, also when its own output keeps the
    // next run from starting; the button's tip says that.
    if (!running_) {
        if (!result_message_.isEmpty()) {
            show_message(result_message_, result_problem_);
        } else {
            show_message(problem_text, !problem_text.isEmpty());
        }
    }
}

void DrizzleWindow::inputs_changed() {
    result_message_.clear();
    update_state();
}

void DrizzleWindow::choose_record() {
    const QString file =
        file_dialogs::open_file(this, tr("Registration Record"), QFileInfo(record_path()).path(),
                                tr("Registration records (*.json);;All files (*)"));
    if (!file.isEmpty()) {
        set_record(file);
    }
}

void DrizzleWindow::choose_output_file() {
    const QString file =
        file_dialogs::save_file(this, tr("Output File"), output_file(),
                                tr("FITS (*.fits *.fit *.fts);;XISF (*.xisf)"), nullptr, false);
    if (!file.isEmpty()) {
        set_output_file(file);
    }
}

bool DrizzleWindow::run() {
    if (running_ || !problem().isEmpty()) {
        update_state();
        return false;
    }
    DrizzleJob job;
    std::vector<int> rows;
    job.record.reference = record_->reference;
    job.record.reference_width = record_->reference_width;
    job.record.reference_image = record_->reference_image;
    job.record.reference_keywords = record_->reference_keywords;
    job.record.reference_height = record_->reference_height;
    for (int row = 0; row < static_cast<int>(frames_.size()); ++row) {
        if (frames_[static_cast<std::size_t>(row)].used) {
            job.record.frames.push_back(record_->frames[static_cast<std::size_t>(row)]);
            rows.push_back(row);
        }
    }
    job.record_folder = to_path(record_path()).parent_path();
    job.options = options();
    job.options.integration.io = workspace_->begin({});
    if (alignment_) {
        job.options.integration.io.images = alignment_->originals.images;
    }
    const ParameterSet parameters = form_->parameters();
    if (workspace_->files()) {
        job.output = to_path(QDir::cleanPath(output_file()));
        if (job.options.weight_map) {
            job.weight_map = to_path(QDir::cleanPath(weight_map_file()));
        }
    }
    job.overwrite = parameters.boolean("overwrite");
    const bool open = !workspace_->opens() && parameters.boolean("open_result");
    const std::size_t count = rows.size();
    running_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    progress_->setValue(0);
    show_message(tr("Drizzling %n frame(s)...", nullptr, static_cast<int>(count)));
    update_state();
    log_.info(
        tr("Drizzle Integration of %n frame(s) into %1 started.", nullptr, static_cast<int>(count))
            .arg(workspace_->destination(output_file())));
    run_drizzle(
        pool_, this, std::move(job), cancel_,
        [this, rows, open](DrizzleOutcome outcome) { run_done(outcome, rows, open); },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(fraction * progress_steps));
        },
        device_source_ ? device_source_() : IntegrationDevice{});
    return true;
}

void DrizzleWindow::cancel() {
    if (running_ && cancel_) {
        cancel_->store(true);
        show_message(tr("Cancelling: the drizzle stops as soon as it can."));
    }
}

void DrizzleWindow::run_done(const DrizzleOutcome& outcome, const std::vector<int>& rows,
                             bool open) {
    workspace_->finish(std::holds_alternative<DrizzleResult>(outcome));
    running_ = false;
    if (const auto* failure = std::get_if<Failure>(&outcome)) {
        if (failure->kind == Failure::Kind::cancelled) {
            result_message_ = tr("The drizzle was cancelled; no file was written.");
            log_.warning(result_message_);
        } else {
            result_message_ = tr("The drizzle could not run: %1").arg(failure->message);
            log_.error(result_message_);
        }
        result_problem_ = true;
        update_state();
        emit run_finished();
        return;
    }
    const DrizzleResult& made = std::get<DrizzleResult>(outcome);
    report_ = made.report;
    for (Frame& frame : frames_) {
        frame.result.reset();
    }
    // The rows cannot change while it runs; the report's frames are those rows in order.
    for (std::size_t i = 0; i < rows.size() && i < report_->frames.size(); ++i) {
        const auto row = static_cast<std::size_t>(rows[i]);
        if (row < frames_.size()) {
            frames_[row].result = report_->frames[i];
        }
    }
    const QString summary = drizzle_summary(*report_, made.seconds);
    log_.info(summary);
    for (const QString& line : drizzle_report_lines(*report_)) {
        log_.info(line);
    }
    result_message_ = summary;
    if (report_->included < report_->frames.size()) {
        result_message_ += QLatin1Char(' ') + tr("The list says why, in the tips of its results.");
    }
    if (!report_->warnings.empty()) {
        result_message_ += QLatin1Char(' ') + tr("%n warning(s) in the console.", nullptr,
                                                 static_cast<int>(report_->warnings.size()));
    }
    result_problem_ = false;
    progress_->setValue(progress_steps);
    fill_table();
    emit run_finished();
    if (open) {
        emit open_requested({path_string(made.output)});
    }
}

void DrizzleWindow::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool DrizzleWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == table_->viewport()) {
        const auto type = event->type();
        if (type == QEvent::DragEnter || type == QEvent::DragMove) {
            auto* drag = static_cast<QDropEvent*>(event);
            if (!running_ && !dropped_record(*drag).isEmpty()) {
                drag->acceptProposedAction();
            } else {
                drag->ignore();
            }
            return true;
        }
        if (type == QEvent::Drop) {
            auto* drop = static_cast<QDropEvent*>(event);
            const QString file = dropped_record(*drop);
            if (running_ || file.isEmpty()) {
                drop->ignore();
                return true;
            }
            set_record(file);
            drop->acceptProposedAction();
            return true;
        }
    }
    if (event->type() == QEvent::Enter && watched->property(help_property).isValid()) {
        show_explanation(watched->property(help_property).toString());
    } else if (event->type() == QEvent::Leave && watched->property(help_property).isValid()) {
        show_explanation(QString());
    }
    return QWidget::eventFilter(watched, event);
}

void DrizzleWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && !dropped_record(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void DrizzleWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (!running_ && !dropped_record(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void DrizzleWindow::dropEvent(QDropEvent* event) {
    const QString file = dropped_record(*event);
    if (running_ || file.isEmpty()) {
        return;
    }
    set_record(file);
    event->acceptProposedAction();
}

bool DrizzleWindow::closing_ends_work() const { return running_ && cancel_ && !cancel_->load(); }

void DrizzleWindow::end_work() {
    if (closing_ends_work()) {
        cancel_->store(true);
        log_.warning(tr("The drizzle was cancelled: its window was closed."));
    }
}

void DrizzleWindow::closeEvent(QCloseEvent* event) { event->setAccepted(may_close(*this, *this)); }

const IconCommand& DrizzleWindow::icon_command() const {
    return *find_icon_command("drizzle_integration");
}

ProcessIcon DrizzleWindow::icon() const {
    ProcessIcon kept = ProcessIcon::with_defaults(icon_command());
    kept.parameters = form_->parameters();
    kept.fields[keyword_field_->objectName()] = keyword_field_->text();
    // The record with its frames, each used or not, the output file and the weight-map file,
    // where the window has them.
    if (!record_path().isEmpty()) {
        kept.paths[record_field_->objectName()] = record_path();
    }
    if (!frames_.empty()) {
        std::vector<IconListFile>& files = kept.lists[QStringLiteral("frames")];
        for (const Frame& frame : frames_) {
            files.push_back(IconListFile{frame.path, frame.used});
        }
    }
    if (!output_file().isEmpty()) {
        kept.paths[output_field_->objectName()] = output_file();
    }
    if (const QString map = weight_map_field_->text().trimmed(); !map.isEmpty()) {
        kept.paths[weight_map_field_->objectName()] = QDir::fromNativeSeparators(map);
    }
    workspace_->keep(kept);
    return kept;
}

bool DrizzleWindow::load_icon(const ProcessIcon& icon, IconMissing& missing) {
    if (running_ || icon.command != &icon_command()) {
        return false;
    }
    workspace_->restore(icon);
    // The record the icon holds is read again, which gives its frames, each used as the record
    // says; the frames the icon holds then are used or not as they were. A record that is not
    // there stays in its field, where the problem line names it; a frame of the record that is
    // not found stays in the list, marked as not there, as for any record. The output file and
    // the weight-map file the icon holds take the place of the window's. What an icon does not
    // hold (written before icons held the files a window works on, or kept from an empty
    // window) stays as the window has it.
    if (const auto record = icon_path(icon, "record", missing);
        record && !record->trimmed().isEmpty()) {
        set_record(QDir::fromNativeSeparators(record->trimmed()));
        const auto* list = icon.command->find_list(QStringLiteral("frames"));
        for (const Frame& frame : frames_) {
            if (!frame.found && list != nullptr) {
                missing.marked << tr("%1: %2").arg(icon.command->label_of(list->label),
                                                   QDir::toNativeSeparators(frame.path));
            }
        }
    }
    if (const auto files = icon.lists.find(QStringLiteral("frames")); files != icon.lists.end()) {
        std::map<QString, bool> used;
        for (const IconListFile& file : files->second) {
            used[QDir::cleanPath(file.path)] = file.used;
        }
        for (Frame& frame : frames_) {
            if (const auto found = used.find(QDir::cleanPath(frame.path)); found != used.end()) {
                frame.used = found->second;
            }
        }
    }
    {
        const QSignalBlocker output_blocker(output_field_);
        const QSignalBlocker map_blocker(weight_map_field_);
        if (const auto output = icon_path(icon, "output_file", missing)) {
            set_output_file(output->trimmed());
        }
        if (const auto map = icon_path(icon, "weight_map_file", missing)) {
            weight_map_field_->setText(QDir::toNativeSeparators(map->trimmed()));
        }
    }
    {
        const QSignalBlocker form_blocker(form_);
        const QSignalBlocker keyword_blocker(keyword_field_);
        form_->set_parameters(icon.parameters);
        form_->unfold_changed_sections();
        const auto keyword = icon.fields.find(keyword_field_->objectName());
        keyword_field_->setText(keyword != icon.fields.end() ? keyword->second : QString());
    }
    store_options();
    fill_table();
    update_state();
    return true;
}

void DrizzleWindow::restore_options() {
    if (store_ == nullptr) {
        return;
    }
    const QVariantMap kept = store_->value(options_key).toMap();
    std::map<QString, QString> texts;
    for (auto entry = kept.cbegin(); entry != kept.cend(); ++entry) {
        texts[entry.key()] = entry.value().toString();
    }
    // A value the declaration refuses stays at its default; the others are taken.
    ParameterSet parameters(drizzle_declaration());
    preprocessing::apply_option_texts(texts, parameters);
    form_->set_parameters(parameters);
    keyword_field_->setText(store_->value(keyword_key).toString());
}

void DrizzleWindow::store_options() const {
    if (store_ == nullptr) {
        return;
    }
    std::map<QString, QString> texts;
    preprocessing::add_option_texts(form_->parameters(), texts);
    QVariantMap kept;
    for (const auto& [identifier, text] : texts) {
        kept.insert(identifier, text);
    }
    store_->setValue(options_key, kept);
    store_->setValue(keyword_key, keyword_field_->text());
}

void DrizzleWindow::show_explanation(const QString& text) { explanation_->set_text(text); }

void DrizzleWindow::show_message(const QString& text, bool problem) {
    QPalette palette = message_label_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_label_->setPalette(palette);
    message_label_->setText(text);
}

} // namespace starbench::app
