// SPDX-License-Identifier: GPL-3.0-or-later

#include "integration_window.h"

#include "file_dialogs.h"
#include "file_io.h"
#include "file_targets.h"
#include "form_layout.h"
#include "frame_review_link.h"
#include "help_tip.h"
#include "list_rows.h"
#include "log.h"
#include "option_texts.h"
#include "parameter_form.h"
#include "preprocessing_frames.h"
#include "process_icon_handle.h"
#include "small_widgets.h"
#include "style.h"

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
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <map>
#include <utility>

namespace starbench::app {

namespace {

constexpr const char* help_property = "starbench_help";

// Where the options are kept: by parameter identifier, the values as text.
const QString options_key = QStringLiteral("integration/options");
const QString keyword_key = QStringLiteral("integration/weight_keyword");
const QString local_folder_key = QStringLiteral("integration/local_normalisation_folder");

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

/// The values of the channels, "0.0123" or "0.0123, 0.0145, 0.0201".
QString values_text(const std::vector<double>& values, int digits = 4) {
    QStringList parts;
    for (const double value : values) {
        parts << QString::number(value, 'g', digits);
    }
    return parts.join(QStringLiteral(", "));
}

QString shares_text(const IntegrationReport& report, const std::vector<std::uint64_t>& counts) {
    QStringList parts;
    for (const std::uint64_t count : counts) {
        parts << QString::number(100.0 * rejected_share(report, count), 'f', 2) +
                     QStringLiteral(" %");
    }
    return parts.join(QStringLiteral(", "));
}

} // namespace

IntegrationWindow::IntegrationWindow(QThreadPool& pool, Log& log, QSettings* store, QWidget* parent)
    : QWidget(parent), pool_(pool), log_(log), store_(store) {
    setWindowTitle(tr("Integration"));
    setObjectName(QStringLiteral("integration"));
    setAcceptDrops(true);

    // The frames at the left, with their buttons above them.
    add_files_button_ = new QPushButton(tr("Add Files..."), this);
    add_files_button_->setObjectName(QStringLiteral("add_files"));
    add_folder_button_ = new QPushButton(tr("Add Folder..."), this);
    add_folder_button_->setObjectName(QStringLiteral("add_folder"));
    browse_files_button_ =
        make_browse_button(this, store_, QStringLiteral("integration"), tr("Integration"),
                           [this](const QStringList& paths) { add_files(paths); });
    reference_button_ = new QPushButton(tr("Set as Reference"), this);
    reference_button_->setObjectName(QStringLiteral("set_reference"));
    remove_button_ = new QPushButton(tr("Remove"), this);
    remove_button_->setObjectName(QStringLiteral("remove"));
    set_button_look(*remove_button_, ButtonLook::quiet);
    count_label_ = new QLabel(this);
    count_label_->setObjectName(QStringLiteral("frame_count"));
    auto* buttons = new_row();
    buttons->addWidget(add_files_button_);
    buttons->addWidget(add_folder_button_);
    buttons->addWidget(browse_files_button_);
    buttons->addWidget(reference_button_);
    buttons->addWidget(remove_button_);
    // Frame Review on the frames of the list; its rejected frames are unticked here.
    review_buttons_ =
        new FrameReviewButtons(review_hooks::ticking(
                                   tr("Integration"), frames_, [this] { fill_table(); },
                                   [this](const QString& text) {
                                       result_message_ = text;
                                       result_problem_ = false;
                                       update_state();
                                   }),
                               this);
    buttons->addWidget(review_buttons_);
    buttons->addStretch(1);
    buttons->addWidget(count_label_);

    table_ = new QTableWidget(0, column_count, this);
    table_->setObjectName(QStringLiteral("frames"));
    table_->setHorizontalHeaderLabels({tr("Use"), tr("Frame"), tr("Weight"), tr("Noise"),
                                       tr("Scale"), tr("Rejected low"), tr("Rejected high")});
    table_->verticalHeader()->hide();
    use_list_rows(*table_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(false);
    table_->setTextElideMode(Qt::ElideMiddle);
    table_->horizontalHeader()->setStretchLastSection(true);
    const int character = table_->fontMetrics().averageCharWidth();
    const std::initializer_list<int> widths{5, 30, 12, 12, 12, 12, 12};
    int column = 0;
    for (const int width : widths) {
        table_->horizontalHeader()->resizeSection(column++, character * width + 16);
    }
    table_->viewport()->setAcceptDrops(true);
    table_->viewport()->installEventFilter(this);

    auto* frames_column = new QVBoxLayout;
    frames_column->setSpacing(form_layout::row_spacing);
    frames_column->addLayout(buttons);
    workspace_ = new FrameWorkspace(this, FrameWorkspace::Mode::integration);
    frames_column->addWidget(workspace_);
    connect(workspace_, &FrameWorkspace::changed, this, &IntegrationWindow::update_state);
    connect(workspace_, &FrameWorkspace::selected, this, [this](const QStringList& names) {
        if (running_) {
            return;
        }
        for (const auto& name : names) {
            const QString path = workspace_->remember(name);
            if (std::none_of(frames_.begin(), frames_.end(),
                             [&](const Frame& frame) { return frame.path == path; })) {
                frames_.push_back(Frame{path, true, std::nullopt});
            }
        }
        fill_table();
    });
    frames_column->addWidget(table_, 1);

    // The options at the right.
    form_ = new ParameterForm(integration_declaration(), this);
    form_->setObjectName(QStringLiteral("options"));
    keyword_field_ = new QLineEdit(this);
    keyword_field_->setObjectName(QStringLiteral("weight_keyword"));
    keyword_field_->setMaxLength(8);
    keyword_field_->setPlaceholderText(tr("Keyword"));
    form_->add_row(tr("Keyword"), keyword_field_);
    local_folder_field_ = new QLineEdit(this);
    local_folder_field_->setObjectName(QStringLiteral("local_normalisation_folder"));
    local_folder_field_->setPlaceholderText(tr("The folder of the data files"));
    local_folder_button_ = new QPushButton(tr("Choose..."), this);
    local_folder_button_->setObjectName(QStringLiteral("choose_local_normalisation_folder"));
    auto* local_row = new QWidget(this);
    auto* local_layout = new QHBoxLayout(local_row);
    local_layout->setContentsMargins(0, 0, 0, 0);
    local_layout->addWidget(local_folder_field_, 1);
    local_layout->addWidget(local_folder_button_);
    form_->add_row(tr("Data folder"), local_row);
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

    // The command row: Keep as Icon at the left, Integrate at the right, whose place the
    // progress and Cancel take while the integration runs.
    keep_button_ = new ProcessIconHandle([this] { return icon(); }, this);
    keep_button_->set_texts(
        tr("Keeps these settings as an icon on the workspace that opens this window with them "
           "again."),
        ProcessIconHandle::Drops::files);
    connect(keep_button_, &QToolButton::clicked, this, &IntegrationWindow::keep_as_icon_requested);
    run_button_ = new QPushButton(tr("Integrate"), this);
    run_button_->setObjectName(QStringLiteral("integrate"));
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
    command_row->addStretch(1);
    command_row->addWidget(progress_, 2, Qt::AlignVCenter);
    command_row->addWidget(cancel_button_);
    command_row->addWidget(run_button_);
    const int row_height =
        std::max(run_button_->sizeHint().height(), keep_button_->sizeHint().height());
    for (QWidget* part :
         std::initializer_list<QWidget*>{keep_button_, run_button_, cancel_button_}) {
        part->setFixedHeight(row_height);
    }

    // What the window does, where the pointer rests on nothing that explains itself.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));
    explanation_->set_fallback(to_qstring(integration_declaration().summary));

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addLayout(body, 1);
    layout->addWidget(message_label_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addLayout(command_row);

    connect(add_files_button_, &QPushButton::clicked, this, &IntegrationWindow::choose_files);
    connect(add_folder_button_, &QPushButton::clicked, this, &IntegrationWindow::choose_folder);
    connect(reference_button_, &QPushButton::clicked, this, [this] {
        const std::vector<int> rows = selected_rows();
        if (rows.size() == 1) {
            set_reference(rows.front());
        }
    });
    connect(remove_button_, &QPushButton::clicked, this,
            [this] { remove_frames(selected_rows()); });
    connect(table_, &QTableWidget::itemSelectionChanged, this, &IntegrationWindow::update_state);
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (!filling_ && item->column() == used_column) {
            set_used(item->row(), item->checkState() == Qt::Checked);
        }
    });
    for (QLineEdit* field : {keyword_field_, local_folder_field_}) {
        connect(field, &QLineEdit::textChanged, this, [this] {
            store_options();
            update_state();
        });
    }
    connect(local_folder_button_, &QPushButton::clicked, this, [this] {
        const QString folder = file_dialogs::choose_folder(
            this, tr("Local Normalisation Data"),
            QDir::fromNativeSeparators(local_folder_field_->text().trimmed()));
        if (!folder.isEmpty()) {
            local_folder_field_->setText(QDir::toNativeSeparators(folder));
        }
    });
    connect(form_, &ParameterForm::changed, this, [this] {
        store_options();
        update_state();
    });
    connect(form_, &ParameterForm::help_requested, this, &IntegrationWindow::show_explanation);
    connect(run_button_, &QPushButton::clicked, this, [this] { run(); });
    connect(cancel_button_, &QPushButton::clicked, this, &IntegrationWindow::cancel);

    const QString files_help =
        tr("Add Files: adds registered frames to the list. Frames can also be dropped on the "
           "window.");
    const QString folder_help =
        tr("Add Folder: adds the image files of a folder and its subfolders; several folders can "
           "be chosen at once.");
    const QString reference_help =
        tr("Set as Reference: the selected frame becomes the reference, the frame the others "
           "are brought to and weighed against.");
    const QString remove_help = tr("Remove: takes the selected frames off the list.");
    const QString table_help =
        tr("The frames: the check box says whether a frame is used; the reference is marked. "
           "After a run each frame shows its weight, noise and scale and the share of its "
           "samples rejected below and above the centre, per channel.");
    const QString keyword_help =
        tr("Keyword: the header keyword whose number is a frame's weight. Used with weights "
           "from a keyword.");
    const QString local_folder_help =
        tr("Data folder: the folder of the frames' local normalisation data, the output folder "
           "of Local Normalisation. Used with the data in a folder.");
    const QString run_help =
        tr("Integrate: integrates the frames used, in the background, and opens the result, and "
           "the rejection maps if chosen, as new images. The line above says what keeps it from "
           "running.");
    const QString cancel_help = tr("Cancel: stops the integration; nothing is opened.");
    const QString keep_help =
        tr("Keep as Icon: keeps the options and the keyword, with the frames (used or not, "
           "the reference) and the data folder, as an icon on the workspace; a double-click on "
           "the icon opens this window with them again.") +
        QLatin1Char(' ') + ProcessIconHandle::drag_text(ProcessIconHandle::Drops::files);
    watch_for_help(add_files_button_, files_help);
    watch_for_help(add_folder_button_, folder_help);
    watch_for_help(browse_files_button_,
                   tr("Browse...: opens the File Browser with this window as its target, to "
                      "choose frames by what their headers say."));
    watch_for_help(reference_button_, reference_help);
    watch_for_help(remove_button_, remove_help);
    watch_for_help(table_, table_help);
    watch_for_help(keyword_field_, keyword_help);
    watch_for_help(local_folder_field_, local_folder_help);
    watch_for_help(local_folder_button_, local_folder_help);
    watch_for_help(run_button_, run_help);
    watch_for_help(cancel_button_, cancel_help);
    watch_for_help(keep_button_, keep_help);
    show_explanation(QString());
    fill_table();
}

IntegrationWindow::~IntegrationWindow() {
    // The work, which owns its data, ends at its next check of the flag.
    if (cancel_) {
        cancel_->store(true);
    }
}

void IntegrationWindow::set_open_sessions(OpenSessions sessions) {
    workspace_->sessions = std::move(sessions);
    open_images_changed();
}

void IntegrationWindow::open_images_changed() {
    if (!running_) {
        workspace_->refresh();
        fill_table();
    }
}

int IntegrationWindow::add_files(const QStringList& paths) {
    if (running_) {
        return 0;
    }
    QSet<QString> known;
    for (const Frame& frame : frames_) {
        known.insert(QDir::cleanPath(frame.path));
    }
    int added = 0;
    for (const QString& file : preprocessing::image_files(paths)) {
        const QString path = QDir::cleanPath(QFileInfo(file).absoluteFilePath());
        if (known.contains(path) || !QFileInfo(path).isFile()) {
            continue;
        }
        known.insert(path);
        frames_.push_back(Frame{path, true, std::nullopt});
        ++added;
    }
    if (added > 0) {
        result_message_.clear();
    }
    fill_table();
    return added;
}

void IntegrationWindow::remove_frames(std::vector<int> rows) {
    if (running_) {
        return;
    }
    std::sort(rows.begin(), rows.end(), std::greater<>());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    for (const int row : rows) {
        if (row < 0 || row >= static_cast<int>(frames_.size())) {
            continue;
        }
        frames_.erase(frames_.begin() + row);
        if (row < reference_) {
            --reference_;
        } else if (row == reference_) {
            reference_ = 0;
        }
    }
    reference_ = std::clamp(reference_, 0, std::max(0, static_cast<int>(frames_.size()) - 1));
    fill_table();
}

void IntegrationWindow::set_reference(int row) {
    if (running_ || row < 0 || row >= static_cast<int>(frames_.size())) {
        return;
    }
    reference_ = row;
    fill_table();
}

void IntegrationWindow::set_used(int row, bool used) {
    if (running_ || row < 0 || row >= static_cast<int>(frames_.size())) {
        return;
    }
    frames_[static_cast<std::size_t>(row)].used = used;
    fill_table();
}

QStringList IntegrationWindow::frames() const {
    QStringList paths;
    for (const Frame& frame : frames_) {
        paths << workspace_->entry(frame.path).path;
    }
    return paths;
}

bool IntegrationWindow::used(int row) const {
    return row >= 0 && row < static_cast<int>(frames_.size()) &&
           frames_[static_cast<std::size_t>(row)].used;
}

IntegrationOptions IntegrationWindow::options() const {
    // The reference as an index among the frames used.
    std::size_t reference = 0;
    for (int row = 0; row < reference_ && row < static_cast<int>(frames_.size()); ++row) {
        if (frames_[static_cast<std::size_t>(row)].used) {
            ++reference;
        }
    }
    return integration_options_from(form_->parameters(), keyword_field_->text(), reference);
}

LocalNormalisationSource IntegrationWindow::local_source() const {
    return local_normalisation_source(form_->parameters(),
                                      QDir::fromNativeSeparators(local_folder_field_->text()));
}

QString IntegrationWindow::problem() const {
    if (workspace_->files() && !QFileInfo(workspace_->folder()).isDir()) {
        return tr("Choose an existing output folder for Integration.fits.");
    }
    for (const auto& frame : frames_) {
        if (frame.used) {
            if (const auto why = workspace_->problem(frame.path); !why.isEmpty()) {
                return why;
            }
        }
    }
    if (frames_.empty()) {
        return tr("Add the registered frames to integrate: Add Files, Add Folder, or drop them "
                  "on the window.");
    }
    if (std::none_of(frames_.begin(), frames_.end(), [](const Frame& f) { return f.used; })) {
        return tr("No frame is used: tick the frames to integrate.");
    }
    const ParameterSet parameters = form_->parameters();
    if (parameters.choice("reference") == "marked" &&
        !frames_[static_cast<std::size_t>(reference_)].used) {
        return tr("The reference frame %1 is not used: use it, set another as the reference, "
                  "or take the frame of the highest weight as the reference.")
            .arg(workspace_->label(frames_[static_cast<std::size_t>(reference_)].path));
    }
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
    if (parameters.choice("local_normalisation") == "folder") {
        const QString folder = QDir::fromNativeSeparators(local_folder_field_->text().trimmed());
        if (folder.isEmpty()) {
            return tr("Local normalisation data in a folder need the folder: choose it.");
        }
        if (!QFileInfo(folder).isDir()) {
            return tr("The folder of the local normalisation data %1 is not there.")
                .arg(QDir::toNativeSeparators(folder));
        }
    }
    if (parameters.choice("local_normalisation") != "none" &&
        !parameters.boolean("local_rejection") && !parameters.boolean("local_output")) {
        return tr("Local normalisation needs to be for the rejection, for the result or both.");
    }
    if (parameters.choice("range") == "both" &&
        !(parameters.real("range_low") < parameters.real("range_high"))) {
        return tr("The low value of the range rejection must lie below its high value.");
    }
    if (const QStringList problems = form_->problems(); !problems.isEmpty()) {
        return problems.join(QLatin1Char(' '));
    }
    return {};
}

void IntegrationWindow::fill_table() {
    filling_ = true;
    const QSignalBlocker blocker(table_);
    table_->setRowCount(static_cast<int>(frames_.size()));
    const std::size_t used = static_cast<std::size_t>(
        std::count_if(frames_.begin(), frames_.end(), [](const Frame& f) { return f.used; }));
    for (int row = 0; row < static_cast<int>(frames_.size()); ++row) {
        const Frame& frame = frames_[static_cast<std::size_t>(row)];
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
        const QString file = workspace_->label(frame.path);
        const bool reference = row == reference_;
        name->setText(reference ? tr("%1 (reference)").arg(file) : file);
        name->setToolTip(workspace_->choice(frame.path) ? workspace_->choice(frame.path)->tooltip()
                                                       : QDir::toNativeSeparators(frame.path));
        QFont font = table_->font();
        font.setBold(reference);
        name->setFont(font);
        const std::optional<IntegratedFrame>& statistics = frame.statistics;
        const bool shown = statistics.has_value() && report_.has_value();
        if (shown && !statistics->included && statistics->invalid_local_normalisation) {
            cell(weight_column)->setText(tr("left out"));
            cell(weight_column)
                ->setToolTip(tr("Left out: its local normalisation data are marked invalid."));
        } else if (shown && !statistics->included && statistics->weight_overshoot &&
                   report_->options.weight_overshoot == WeightOvershoot::leave_out) {
            cell(weight_column)->setText(tr("left out"));
            cell(weight_column)->setToolTip(tr("Left out: its weight lies far above the others'."));
        } else if (shown && !statistics->included) {
            cell(weight_column)->setText(tr("left out"));
            cell(weight_column)
                ->setToolTip(tr("Left out: its weight %1 is below the least weight.")
                                 .arg(values_text(statistics->weight)));
        } else {
            cell(weight_column)->setText(shown ? values_text(statistics->weight) : QString());
            cell(weight_column)->setToolTip(QString());
        }
        cell(noise_column)->setText(shown ? values_text(statistics->noise) : QString());
        cell(scale_column)->setText(shown ? values_text(statistics->scale) : QString());
        cell(low_column)
            ->setText(shown && statistics->included
                          ? shares_text(*report_, statistics->rejected_low)
                          : QString());
        cell(high_column)
            ->setText(shown && statistics->included
                          ? shares_text(*report_, statistics->rejected_high)
                          : QString());
    }
    count_label_->setText(
        tr("%1 of %n frame(s) used", nullptr, static_cast<int>(frames_.size())).arg(used));
    filling_ = false;
    update_state();
}

void IntegrationWindow::update_state() {
    workspace_->setEnabled(!running_);
    if (review_buttons_ != nullptr) {
        review_buttons_->setEnabled(!running_ && std::none_of(
            frames_.begin(), frames_.end(), [this](const Frame& f) {
                return workspace_->choice(f.path) != nullptr;
            }));
        review_buttons_->list_changed();
    }
    const QString problem_text = running_ ? QString() : problem();
    const ParameterSet parameters = form_->parameters();
    const bool keyword = parameters.choice("weights") == "keyword";
    keyword_field_->setEnabled(!running_ && keyword);
    keyword_field_->setToolTip(keyword ? QString() : tr("Used with weights from a keyword."));
    const bool local_folder = parameters.choice("local_normalisation") == "folder";
    local_folder_field_->setEnabled(!running_ && local_folder);
    local_folder_button_->setEnabled(!running_ && local_folder);
    local_folder_field_->setToolTip(
        local_folder ? QString() : tr("Used with local normalisation data in a folder."));
    const std::vector<int> rows = selected_rows();
    for (QPushButton* button : {add_files_button_, add_folder_button_, browse_files_button_}) {
        button->setEnabled(!running_);
    }
    remove_button_->setEnabled(!running_ && !rows.empty());
    reference_button_->setEnabled(!running_ && rows.size() == 1);
    reference_button_->setToolTip(rows.size() == 1 || running_
                                      ? QString()
                                      : tr("Select one frame to set it as the reference."));
    table_->setEnabled(!running_);
    form_->setEnabled(!running_);
    run_button_->setVisible(!running_);
    run_button_->setEnabled(problem_text.isEmpty());
    run_button_->setToolTip(problem_text);
    progress_->setVisible(running_);
    cancel_button_->setVisible(running_);
    if (!running_) {
        if (!problem_text.isEmpty()) {
            show_message(problem_text, true);
        } else {
            show_message(result_message_, result_problem_);
        }
    }
}

std::vector<int> IntegrationWindow::selected_rows() const {
    std::vector<int> rows;
    for (const QModelIndex& index : table_->selectionModel()->selectedRows()) {
        rows.push_back(index.row());
    }
    std::sort(rows.begin(), rows.end());
    return rows;
}

void IntegrationWindow::choose_files() {
    const QStringList files = file_dialogs::open_files(
        this, tr("Add Frames"), remembered_frame_folder(store_, QStringLiteral("integration")),
        image_files_filter());
    if (!files.isEmpty()) {
        remember_frame_folder(store_, QStringLiteral("integration"), files);
        add_files(files);
    }
}

void IntegrationWindow::choose_folder() {
    const QStringList folders = file_dialogs::choose_folders(
        this, tr("Add Folder"), remembered_frame_folder(store_, QStringLiteral("integration")));
    if (!folders.isEmpty()) {
        remember_frame_folder(store_, QStringLiteral("integration"), folders);
        add_files(folders);
    }
}

void IntegrationWindow::set_device_source(std::function<ComputeChoice()> source,
                                          std::shared_ptr<GpuDevicePool> devices) {
    device_source_ = std::move(source);
    devices_ = std::move(devices);
}

bool IntegrationWindow::run() {
    if (running_ || !problem().isEmpty()) {
        update_state();
        return false;
    }
    std::vector<std::filesystem::path> paths;
    std::vector<int> rows;
    for (int row = 0; row < static_cast<int>(frames_.size()); ++row) {
        if (frames_[static_cast<std::size_t>(row)].used) {
            paths.push_back(to_path(frames_[static_cast<std::size_t>(row)].path));
            rows.push_back(row);
        }
    }
    IntegrationOptions settings = options();
    settings.io = workspace_->begin(paths);
    const LocalNormalisationSource local = local_source();
    running_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    progress_->setValue(0);
    show_message(tr("Integrating %n frame(s)...", nullptr, static_cast<int>(paths.size())));
    update_state();
    log_.info(tr("Integration of %n frame(s) started.", nullptr, static_cast<int>(paths.size())));
    run_integration(
        pool_, this, std::move(paths), settings, cancel_,
        [this, rows](IntegrationOutcome outcome) { run_done(outcome, rows); },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(fraction * progress_steps));
        },
        local,
        IntegrationDevice{device_source_ ? device_source_() : ComputeDevices::cpu(), devices_},
        settings.io.write_files ? to_path(workspace_->folder()) : std::filesystem::path());
    return true;
}

void IntegrationWindow::cancel() {
    if (running_ && cancel_) {
        cancel_->store(true);
        show_message(tr("Cancelling: the integration stops as soon as it can."));
    }
}

void IntegrationWindow::run_done(const IntegrationOutcome& outcome, const std::vector<int>& rows) {
    running_ = false;
    if (const auto* failure = std::get_if<Failure>(&outcome)) {
        if (failure->kind == Failure::Kind::cancelled) {
            result_message_ = tr("The integration was cancelled; nothing was opened.");
            log_.warning(result_message_);
        } else {
            result_message_ = tr("The integration failed: %1").arg(failure->message);
            log_.error(result_message_);
        }
        result_problem_ = true;
        update_state();
        emit run_finished();
        return;
    }
    const auto& made = std::get<std::shared_ptr<IntegratedDocuments>>(outcome);
    report_ = made->report;
    for (Frame& frame : frames_) {
        frame.statistics.reset();
    }
    // The rows may not have changed while it ran; the report's frames are those rows in order.
    for (std::size_t i = 0; i < rows.size() && i < report_->frames.size(); ++i) {
        const auto row = static_cast<std::size_t>(rows[i]);
        if (row < frames_.size()) {
            frames_[row].statistics = report_->frames[i];
        }
    }
    const QString summary = integration_summary(*report_, made->seconds);
    log_.info(summary);
    for (const QString& line : integration_report_lines(*report_)) {
        log_.info(line);
    }
    result_message_ = summary;
    if (!report_->warnings.empty()) {
        result_message_ += QLatin1Char(' ') + tr("%n warning(s) in the console.", nullptr,
                                                 static_cast<int>(report_->warnings.size()));
    }
    result_problem_ = false;
    progress_->setValue(progress_steps);
    fill_table();
    if (workspace_->opens()) {
        emit integrated(made);
    }
    emit run_finished();
}

void IntegrationWindow::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool IntegrationWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == table_->viewport()) {
        const auto type = event->type();
        if (type == QEvent::DragEnter || type == QEvent::DragMove) {
            auto* drag = static_cast<QDropEvent*>(event);
            if (!running_ && !dropped_files(*drag).isEmpty()) {
                drag->acceptProposedAction();
            } else {
                drag->ignore();
            }
            return true;
        }
        if (type == QEvent::Drop) {
            auto* drop = static_cast<QDropEvent*>(event);
            const QStringList files = dropped_files(*drop);
            if (running_ || files.isEmpty()) {
                drop->ignore();
                return true;
            }
            add_files(files);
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

void IntegrationWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && !dropped_files(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void IntegrationWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (!running_ && !dropped_files(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void IntegrationWindow::dropEvent(QDropEvent* event) {
    const QStringList files = dropped_files(*event);
    if (running_ || files.isEmpty()) {
        return;
    }
    add_files(files);
    event->acceptProposedAction();
}

bool IntegrationWindow::closing_ends_work() const {
    return running_ && cancel_ && !cancel_->load();
}

void IntegrationWindow::end_work() {
    if (closing_ends_work()) {
        cancel_->store(true);
        log_.warning(tr("The integration was cancelled: its window was closed."));
    }
}

void IntegrationWindow::closeEvent(QCloseEvent* event) {
    event->setAccepted(may_close(*this, *this));
}

const IconCommand& IntegrationWindow::icon_command() const {
    return *find_icon_command("integration");
}

ProcessIcon IntegrationWindow::icon() const {
    ProcessIcon kept = ProcessIcon::with_defaults(icon_command());
    kept.parameters = form_->parameters();
    kept.fields[keyword_field_->objectName()] = keyword_field_->text();
    // The frames, each used or not and the one marked as the reference, and the folder of the
    // local normalisation data, where the window has them.
    if (!frames_.empty()) {
        std::vector<IconListFile>& files = kept.lists[QStringLiteral("frames")];
        for (std::size_t row = 0; row < frames_.size(); ++row) {
            files.push_back(workspace_->entry(frames_[row].path, frames_[row].used,
                                              static_cast<int>(row) == reference_));
        }
    }
    if (const QString folder = local_folder_field_->text().trimmed(); !folder.isEmpty()) {
        kept.paths[local_folder_field_->objectName()] = QDir::fromNativeSeparators(folder);
    }
    workspace_->keep(kept);
    return kept;
}

bool IntegrationWindow::load_icon(const ProcessIcon& icon, IconMissing& missing) {
    if (running_ || icon.command != &icon_command()) {
        return false;
    }
    workspace_->restore(icon);
    // The frames the icon holds take the place of the window's, each used or not as it was,
    // the one marked as the reference (else the first), with nothing a run found; so does the
    // folder of the local normalisation data, which stays in its field if it is not there. An
    // icon without them (written before icons held the files a window works on, or kept from
    // an empty window) leaves the window's as they are. A frame that is not there is left out,
    // as Add Files leaves it out.
    if (const auto files = present_list_files(icon, "frames", missing)) {
        frames_.clear();
        reference_ = 0;
        QSet<QString> known;
        for (const IconListFile& file : *files) {
            const QString path = file.image ? workspace_->remember(file.path)
                                            : QDir::cleanPath(QFileInfo(file.path).absoluteFilePath());
            if (known.contains(path)) {
                continue;
            }
            known.insert(path);
            if (file.marked) {
                reference_ = static_cast<int>(frames_.size());
            }
            frames_.push_back(Frame{path, file.used, std::nullopt});
        }
        result_message_.clear();
    }
    if (const auto folder = icon_path(icon, "local_normalisation_folder", missing)) {
        const QSignalBlocker folder_blocker(local_folder_field_);
        local_folder_field_->setText(QDir::toNativeSeparators(folder->trimmed()));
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

void IntegrationWindow::restore_options() {
    if (store_ == nullptr) {
        return;
    }
    const QVariantMap kept = store_->value(options_key).toMap();
    std::map<QString, QString> texts;
    for (auto entry = kept.cbegin(); entry != kept.cend(); ++entry) {
        texts[entry.key()] = entry.value().toString();
    }
    // A value the declaration refuses stays at its default; the others are taken.
    ParameterSet parameters(integration_declaration());
    preprocessing::apply_option_texts(texts, parameters);
    form_->set_parameters(parameters);
    keyword_field_->setText(store_->value(keyword_key).toString());
    local_folder_field_->setText(store_->value(local_folder_key).toString());
}

void IntegrationWindow::store_options() const {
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
    store_->setValue(local_folder_key, local_folder_field_->text());
}

void IntegrationWindow::show_explanation(const QString& text) { explanation_->set_text(text); }

void IntegrationWindow::show_message(const QString& text, bool problem) {
    QPalette palette = message_label_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_label_->setPalette(palette);
    message_label_->setText(text);
}

} // namespace starbench::app
