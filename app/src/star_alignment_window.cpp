// SPDX-License-Identifier: GPL-3.0-or-later

#include "star_alignment_window.h"

#include "file_dialogs.h"
#include "file_io.h"
#include "file_targets.h"
#include "form_layout.h"
#include "frame_review_link.h"
#include "help_tip.h"
#include "image_session.h"
#include "list_rows.h"
#include "log.h"
#include "option_texts.h"
#include "parameter_form.h"
#include "preprocessing_frames.h"
#include "process_icon_handle.h"
#include "small_widgets.h"
#include "style.h"

#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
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
#include <cmath>
#include <functional>
#include <initializer_list>
#include <map>
#include <utility>

namespace starbench::app {

namespace {

constexpr const char* help_property = "starbench_help";

// Where the options are kept: by parameter identifier, the values as text.
const QString options_key = QStringLiteral("star_alignment/options");
const QString suffix_key = QStringLiteral("star_alignment/suffix");
const QString default_suffix = QStringLiteral("_registered");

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

QString fixed(double value, int decimals) {
    return std::isfinite(value) ? QString::number(value, 'f', decimals) : QString();
}

} // namespace

StarAlignmentWindow::StarAlignmentWindow(QThreadPool& pool, Log& log, QSettings* store,
                                         QWidget* parent)
    : QWidget(parent), pool_(pool), log_(log), store_(store) {
    setWindowTitle(tr("Star Alignment"));
    setObjectName(QStringLiteral("star_alignment"));
    setAcceptDrops(true);

    // The frames at the left, with their buttons above them.
    add_images_button_ = new QPushButton(tr("Add Open Images..."), this);
    add_images_button_->setObjectName(QStringLiteral("add_open_images"));
    add_files_button_ = new QPushButton(tr("Add Files..."), this);
    add_files_button_->setObjectName(QStringLiteral("add_files"));
    add_folder_button_ = new QPushButton(tr("Add Folder..."), this);
    add_folder_button_->setObjectName(QStringLiteral("add_folder"));
    browse_files_button_ =
        make_browse_button(this, store_, QStringLiteral("star_alignment"), tr("Star Alignment"),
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
    buttons->addWidget(add_images_button_);
    buttons->addStretch(1);
    buttons->addWidget(count_label_);
    auto* actions = new_row();
    actions->addWidget(reference_button_);
    actions->addWidget(remove_button_);
    // Frame Review on the frames of the list; its rejected frames are unticked here.
    review_buttons_ =
        new FrameReviewButtons(review_hooks::ticking(
                                   tr("Star Alignment"), frames_, [this] { fill_table(); },
                                   [this](const QString& text) {
                                       result_message_ = text;
                                       result_problem_ = false;
                                       update_state();
                                   }),
                               this);
    actions->addWidget(review_buttons_);
    actions->addStretch(1);

    table_ = new QTableWidget(0, column_count, this);
    table_->setObjectName(QStringLiteral("frames"));
    table_->setHorizontalHeaderLabels({tr("Use"), tr("Frame"), tr("Stars"), tr("FWHM"), tr("Pairs"),
                                       tr("RMS"), tr("Shift"), tr("Rotation"), tr("Result")});
    table_->verticalHeader()->hide();
    use_list_rows(*table_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(false);
    table_->setTextElideMode(Qt::ElideMiddle);
    table_->horizontalHeader()->setStretchLastSection(true);
    const int character = table_->fontMetrics().averageCharWidth();
    const std::initializer_list<int> widths{5, 28, 7, 7, 7, 7, 14, 9, 14};
    int column = 0;
    for (const int width : widths) {
        table_->horizontalHeader()->resizeSection(column++, character * width + 16);
    }
    table_->viewport()->setAcceptDrops(true);
    table_->viewport()->installEventFilter(this);

    auto* frames_column = new QVBoxLayout;
    frames_column->setSpacing(form_layout::row_spacing);
    frames_column->addLayout(buttons);
    frames_column->addWidget(table_, 1);
    frames_column->addLayout(actions);

    // The options at the right.
    form_ = new ParameterForm(star_alignment_declaration(), this);
    form_->setObjectName(QStringLiteral("options"));
    // Reference image lists the open images.
    form_->set_image_names([this] {
        QStringList names;
        if (open_sessions_) {
            for (const ImageSession* session : open_sessions_()) {
                names << session->name();
            }
        }
        return names;
    });
    suffix_field_ = new QLineEdit(this);
    suffix_field_->setObjectName(QStringLiteral("suffix"));
    suffix_field_->setMaxLength(255);
    suffix_field_->setText(default_suffix);
    form_->add_row(tr("Suffix"), suffix_field_, QStringLiteral("format"));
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

    // The command row: Keep as Icon at the left, the output folder, Align at the right, whose
    // place the progress and Cancel take while the alignment runs.
    keep_button_ = new ProcessIconHandle([this] { return icon(); }, this);
    keep_button_->set_texts(
        tr("Keeps these settings as an icon on the workspace that opens this window with them "
           "again."),
        ProcessIconHandle::Drops::files);
    connect(keep_button_, &QToolButton::clicked, this,
            &StarAlignmentWindow::keep_as_icon_requested);
    auto* folder_label = new QLabel(tr("Output folder"), this);
    folder_field_ = new QLineEdit(this);
    folder_field_->setObjectName(QStringLiteral("output_folder"));
    folder_field_->setMinimumWidth(character * 24);
    folder_field_->setPlaceholderText(tr("Where the registered frames go"));
    browse_button_ = new QPushButton(tr("Choose..."), this);
    browse_button_->setObjectName(QStringLiteral("choose_folder"));
    run_button_ = new QPushButton(tr("Align"), this);
    run_button_->setObjectName(QStringLiteral("align"));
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
    command_row->addWidget(folder_label);
    command_row->addWidget(folder_field_, 3);
    command_row->addWidget(browse_button_);
    command_row->addWidget(progress_, 2, Qt::AlignVCenter);
    command_row->addWidget(cancel_button_);
    command_row->addWidget(run_button_);
    const int row_height =
        std::max(run_button_->sizeHint().height(), folder_field_->sizeHint().height());
    for (QWidget* part : std::initializer_list<QWidget*>{keep_button_, browse_button_, run_button_,
                                                         cancel_button_, folder_field_}) {
        part->setFixedHeight(row_height);
    }

    // What the window does, where the pointer rests on nothing that explains itself.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));
    explanation_->set_fallback(to_qstring(star_alignment_declaration().summary));

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addLayout(body, 1);
    layout->addWidget(message_label_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addLayout(command_row);

    connect(add_images_button_, &QPushButton::clicked, this,
            &StarAlignmentWindow::choose_open_images);
    connect(add_files_button_, &QPushButton::clicked, this, &StarAlignmentWindow::choose_files);
    connect(add_folder_button_, &QPushButton::clicked, this, &StarAlignmentWindow::choose_folder);
    connect(reference_button_, &QPushButton::clicked, this, [this] {
        const std::vector<int> rows = selected_rows();
        if (rows.size() == 1) {
            set_reference(rows.front());
        }
    });
    connect(remove_button_, &QPushButton::clicked, this,
            [this] { remove_frames(selected_rows()); });
    connect(table_, &QTableWidget::itemSelectionChanged, this, &StarAlignmentWindow::update_state);
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (!filling_ && item->column() == used_column) {
            set_used(item->row(), item->checkState() == Qt::Checked);
        }
    });
    connect(suffix_field_, &QLineEdit::textChanged, this, [this] {
        store_options();
        update_state();
    });
    connect(form_, &ParameterForm::changed, this, [this] {
        // The image chosen in Reference image, so that a rename of it is followed.
        const QString name = to_qstring(form_->parameters().text("reference_image"));
        if (reference_choice_.name() != name) {
            reference_choice_ = OpenImageChoice(name);
            reference_choice_.refresh(open_sessions_);
        }
        store_options();
        fill_table();
    });
    connect(form_, &ParameterForm::help_requested, this, &StarAlignmentWindow::show_explanation);
    connect(folder_field_, &QLineEdit::textChanged, this, &StarAlignmentWindow::update_state);
    connect(browse_button_, &QPushButton::clicked, this,
            &StarAlignmentWindow::choose_output_folder);
    connect(run_button_, &QPushButton::clicked, this, [this] { run(); });
    connect(cancel_button_, &QPushButton::clicked, this, &StarAlignmentWindow::cancel);

    const QString images_help =
        tr("Add Open Images: select one or more images. The run takes their current layers "
           "and headers when it starts.");
    const QString files_help =
        tr("Add Files: adds frames to the list, calibrated frames of one target. Frames can "
           "also be dropped on the window.");
    const QString folder_help =
        tr("Add Folder: adds the image files of a folder and its subfolders; several folders can "
           "be chosen at once.");
    const QString reference_help =
        tr("Set as Reference: marks the selected frame; it is the reference, the frame the "
           "others are aligned onto, when Reference says Marked frame.");
    const QString remove_help = tr("Remove: takes the selected frames off the list.");
    const QString table_help =
        tr("The frames: the check box says whether a frame is used; the marked frame is the "
           "reference when Reference says so. After a run each frame shows its stars, their "
           "median FWHM, the pairs of stars with the reference, the residual of the fit, its "
           "shift and rotation against the reference and what happened to it.");
    const QString suffix_help =
        tr("Suffix: added to each frame's name for its result, such as light_001_registered.");
    const QString output_help =
        tr("Output folder: where the registered frames and the registration record go; it is "
           "made if it does not exist.");
    const QString run_help =
        tr("Align: aligns the selected frames and opens new images or writes files.");
    const QString cancel_help =
        tr("Cancel: stops the alignment. Completed files stay. New images open only after "
           "the run finishes.");
    const QString keep_help =
        tr("Keep as Icon: keeps the options (an open image as the reference by its name) and "
           "the suffix, with the frames (used or not, the one marked) and the output folder, as "
           "an icon on the workspace; a double-click on the icon opens this window with them "
           "again.") +
        QLatin1Char(' ') + ProcessIconHandle::drag_text(ProcessIconHandle::Drops::files);
    watch_for_help(add_images_button_, images_help);
    watch_for_help(add_files_button_, files_help);
    watch_for_help(add_folder_button_, folder_help);
    watch_for_help(browse_files_button_,
                   tr("Browse...: opens the File Browser with this window as its target, to "
                      "choose frames by what their headers say."));
    watch_for_help(reference_button_, reference_help);
    watch_for_help(remove_button_, remove_help);
    watch_for_help(table_, table_help);
    watch_for_help(suffix_field_, suffix_help);
    watch_for_help(folder_field_, output_help);
    watch_for_help(browse_button_, output_help);
    watch_for_help(run_button_, run_help);
    watch_for_help(cancel_button_, cancel_help);
    watch_for_help(keep_button_, keep_help);
    show_explanation(QString());
    fill_table();
}

StarAlignmentWindow::~StarAlignmentWindow() {
    // The work, which owns its data, ends at its next check of the flag.
    if (cancel_) {
        cancel_->store(true);
    }
}

int StarAlignmentWindow::add_files(const QStringList& paths) {
    if (running_) {
        return 0;
    }
    QSet<QString> known;
    for (const Frame& frame : frames_) {
        if (!frame.image.chosen()) {
            known.insert(QDir::cleanPath(frame.path));
        }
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

int StarAlignmentWindow::add_open_images(const QStringList& names) {
    if (running_) {
        return 0;
    }
    const bool first = frames_.empty();
    int added = 0;
    for (const QString& name : names) {
        ImageSession* session = open_session_named(open_sessions_, name);
        if (session == nullptr || std::any_of(frames_.begin(), frames_.end(), [&](const Frame& f) {
                return f.image.session() == session;
            })) {
            continue;
        }
        frames_.push_back(Frame{session->name(), true, std::nullopt, OpenImageChoice(*session)});
        ++added;
    }
    if (added > 0) {
        result_message_.clear();
        // An all-open list can run immediately, without a folder or a record.
        ParameterSet parameters = form_->parameters();
        if (first && output_folder().isEmpty() && parameters.choice("output") != "open_images" &&
            parameters.choice("output") != "images_and_open") {
            parameters.set("output", std::string("open_images"));
            form_->set_parameters(parameters);
        }
        fill_table();
    }
    return added;
}

void StarAlignmentWindow::choose_open_images() {
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Add Open Images"));
    auto* layout = new QVBoxLayout(dialog);
    auto* list = new QListWidget(dialog);
    list->setSelectionMode(QAbstractItemView::MultiSelection);
    for (const QString& name : form_->image_names()) {
        if (std::none_of(frames_.begin(), frames_.end(), [&](const Frame& frame) {
                return frame.image.name() == name;
            })) {
            list->addItem(name);
        }
    }
    layout->addWidget(list);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(list, &QListWidget::itemSelectionChanged, dialog, [list, buttons] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!list->selectedItems().isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::accepted, this, [this, list] {
        QStringList names;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->isSelected()) {
                names << list->item(i)->text();
            }
        }
        add_open_images(names);
    });
    layout->addWidget(buttons);
    dialog->open();
}

void StarAlignmentWindow::remove_frames(std::vector<int> rows) {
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

void StarAlignmentWindow::set_reference(int row) {
    if (running_ || row < 0 || row >= static_cast<int>(frames_.size())) {
        return;
    }
    reference_ = row;
    fill_table();
}

void StarAlignmentWindow::set_used(int row, bool used) {
    if (running_ || row < 0 || row >= static_cast<int>(frames_.size())) {
        return;
    }
    frames_[static_cast<std::size_t>(row)].used = used;
    fill_table();
}

QStringList StarAlignmentWindow::frames() const {
    QStringList paths;
    for (const Frame& frame : frames_) {
        paths << frame.path;
    }
    return paths;
}

bool StarAlignmentWindow::used(int row) const {
    return row >= 0 && row < static_cast<int>(frames_.size()) &&
           frames_[static_cast<std::size_t>(row)].used;
}

QString StarAlignmentWindow::output_folder() const {
    return QDir::fromNativeSeparators(folder_field_->text().trimmed());
}

void StarAlignmentWindow::set_output_folder(const QString& folder) {
    folder_field_->setText(QDir::toNativeSeparators(folder));
}

std::filesystem::path StarAlignmentWindow::frame_key(std::size_t row) const {
    const Frame& frame = frames_[row];
    if (!frame.image.chosen()) {
        return to_path(frame.path);
    }
    // Files always have absolute paths. The row keeps even sanitised names distinct.
    return std::filesystem::path(std::to_string(row)) / to_path(open_image_file_name(frame.path));
}

RegistrationOptions StarAlignmentWindow::options() const {
    std::optional<std::filesystem::path> reference;
    if (reference_ < static_cast<int>(frames_.size())) {
        reference = frame_key(static_cast<std::size_t>(reference_));
    }
    return star_alignment_options_from(form_->parameters(), reference);
}

void StarAlignmentWindow::set_open_sessions(OpenSessions sessions) {
    open_sessions_ = std::move(sessions);
    open_images_changed();
}

void StarAlignmentWindow::open_images_changed() {
    if (running_) {
        return;
    }
    // The image chosen as the reference is followed when it is renamed; one that is closed stays
    // named, as "(not open)", and the problem line says so.
    ParameterSet parameters = form_->parameters();
    const QString name = to_qstring(parameters.text("reference_image"));
    if (!name.isEmpty()) {
        if (reference_choice_.name() != name) {
            reference_choice_ = OpenImageChoice(name);
        }
        reference_choice_.refresh(open_sessions_);
        if (reference_choice_.name() != name) {
            parameters.set("reference_image", reference_choice_.name().toStdString());
            form_->set_parameters(parameters);
        }
    }
    form_->refresh_choices();
    bool changed = false;
    for (Frame& frame : frames_) {
        if (frame.image.chosen()) {
            // QPointer can already be null by the time the close notification arrives.
            if (frame.image.refresh(open_sessions_) || frame.image.session() == nullptr) {
                frame.path = frame.image.name();
                changed = true;
            }
        }
    }
    if (changed) {
        fill_table();
    } else {
        update_state();
    }
}

OpenImageChoice StarAlignmentWindow::reference_image() const {
    const QString name = to_qstring(form_->parameters().text("reference_image"));
    if (!name.isEmpty() && reference_choice_.name() == name &&
        reference_choice_.session() != nullptr) {
        return reference_choice_;
    }
    OpenImageChoice choice(name);
    choice.refresh(open_sessions_);
    return choice;
}

RegistrationOutput StarAlignmentWindow::output() const {
    return star_alignment_output_from(form_->parameters(), to_path(output_folder()),
                                      suffix_field_->text().trimmed());
}

QString StarAlignmentWindow::problem() const {
    if (frames_.empty()) {
        return tr("Add the frames to align with Add Open Images, Add Files or Add Folder.");
    }
    if (std::none_of(frames_.begin(), frames_.end(), [](const Frame& f) { return f.used; })) {
        return tr("No frame is used: tick the frames to align.");
    }
    const ParameterSet parameters = form_->parameters();
    if (parameters.choice("reference") == "open_image") {
        const OpenImageChoice image = reference_image();
        if (!image.chosen()) {
            return tr("Choose the open image to align onto: Reference image, below Reference.");
        }
        if (const QString why = open_image_problem(image, tr("reference")); !why.isEmpty()) {
            return why;
        }
    }
    if (parameters.choice("reference") == "marked" &&
        !frames_[static_cast<std::size_t>(reference_)].used) {
        return tr("The reference frame %1 is not used: use it, set another as the reference, "
                  "or let the reference be chosen automatically.")
            .arg(QFileInfo(frames_[static_cast<std::size_t>(reference_)].path).fileName());
    }
    const auto& destination = parameters.choice("output");
    for (const Frame& frame : frames_) {
        if (!frame.used || !frame.image.chosen()) {
            continue;
        }
        if (const QString why = open_image_problem(frame.image, tr("frame")); !why.isEmpty()) {
            return why;
        }
        if (destination == "record" || destination == "images_and_record") {
            return tr("A registration record needs files for all frames. Choose New images "
                      "or Registered frames.");
        }
    }
    if (destination != "open_images" && output_folder().isEmpty()) {
        return tr("Choose an output folder.");
    }
    const QString suffix = suffix_field_->text().trimmed();
    if (parameters.choice("output") != "record" &&
        (suffix.isEmpty() || suffix.contains(QLatin1Char('/')) ||
         suffix.contains(QLatin1Char('\\')))) {
        return tr("The suffix must not be empty or contain a folder separator.");
    }
    if (const QStringList problems = form_->problems(); !problems.isEmpty()) {
        return problems.join(QLatin1Char(' '));
    }
    return {};
}

void StarAlignmentWindow::fill_table() {
    filling_ = true;
    const QSignalBlocker blocker(table_);
    table_->setRowCount(static_cast<int>(frames_.size()));
    const std::size_t used = static_cast<std::size_t>(
        std::count_if(frames_.begin(), frames_.end(), [](const Frame& f) { return f.used; }));
    const bool marked = form_->parameters().choice("reference") == "marked";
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
        const QString file = frame.image.chosen() ? frame.image.field_text()
                                                  : QFileInfo(frame.path).fileName();
        const bool reference = marked && row == reference_;
        name->setText(reference ? tr("%1 (reference)").arg(file) : file);
        name->setToolTip(frame.image.chosen() ? file : QDir::toNativeSeparators(frame.path));
        QFont font = table_->font();
        font.setBold(reference);
        name->setFont(font);

        const std::optional<RegisteredFrame>& result = frame.result;
        const bool measured = result.has_value() && result->measured;
        const bool registered =
            result.has_value() && result->status == RegisteredFrame::Status::registered;
        const bool moved = registered && !result->is_reference;
        cell(stars_column)->setText(measured ? QString::number(result->star_count) : QString());
        cell(fwhm_column)->setText(measured ? fixed(result->stars.median_fwhm, 2) : QString());
        cell(pairs_column)->setText(moved ? QString::number(result->pairs) : QString());
        cell(rms_column)->setText(moved ? fixed(result->rms_residual, 3) : QString());
        cell(shift_column)
            ->setText(moved ? QStringLiteral("%1, %2").arg(fixed(result->summary.shift_x, 1),
                                                           fixed(result->summary.shift_y, 1))
                            : QString());
        cell(rotation_column)
            ->setText(moved ? fixed(result->summary.rotation, 2) + QStringLiteral("°") : QString());
        QString outcome;
        QString why;
        if (result.has_value()) {
            switch (result->status) {
            case RegisteredFrame::Status::registered:
                outcome = result->is_reference           ? tr("reference")
                          : result->transform.distortion ? tr("registered, distortion")
                                                         : tr("registered");
                why = star_alignment_channel_text(*result);
                break;
            case RegisteredFrame::Status::failed:
                outcome = tr("failed");
                why = star_alignment_reason(*result);
                break;
            case RegisteredFrame::Status::rejected:
                outcome = tr("left out");
                why = star_alignment_reason(*result);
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

void StarAlignmentWindow::update_state() {
    QSet<QString> listed;
    for (const Frame& frame : frames_) {
        if (frame.image.chosen()) {
            listed.insert(frame.image.name());
        }
    }
    const QStringList open = form_->image_names();
    const bool available = std::any_of(open.begin(), open.end(), [&](const QString& name) {
        return !listed.contains(name);
    });
    add_images_button_->setEnabled(!running_ && available);
    if (review_buttons_ != nullptr) {
        review_buttons_->setEnabled(!running_ && listed.isEmpty());
        review_buttons_->list_changed();
    }
    const QString problem_text = running_ ? QString() : problem();
    const std::vector<int> rows = selected_rows();
    for (QPushButton* button : {add_files_button_, add_folder_button_, browse_files_button_}) {
        button->setEnabled(!running_);
    }
    const auto destination = form_->parameters().choice("output");
    const bool images = destination != "record";
    suffix_field_->setEnabled(!running_ && images);
    suffix_field_->setToolTip(images ? QString() : tr("Used when registered frames are written."));
    folder_field_->setEnabled(!running_ && destination != "open_images");
    browse_button_->setEnabled(!running_ && destination != "open_images");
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

std::vector<int> StarAlignmentWindow::selected_rows() const {
    std::vector<int> rows;
    for (const QModelIndex& index : table_->selectionModel()->selectedRows()) {
        rows.push_back(index.row());
    }
    std::sort(rows.begin(), rows.end());
    return rows;
}

void StarAlignmentWindow::choose_files() {
    const QStringList files = file_dialogs::open_files(
        this, tr("Add Frames"), remembered_frame_folder(store_, QStringLiteral("star_alignment")),
        image_files_filter());
    if (!files.isEmpty()) {
        remember_frame_folder(store_, QStringLiteral("star_alignment"), files);
        add_files(files);
    }
}

void StarAlignmentWindow::choose_folder() {
    const QStringList folders = file_dialogs::choose_folders(
        this, tr("Add Folder"), remembered_frame_folder(store_, QStringLiteral("star_alignment")));
    if (!folders.isEmpty()) {
        remember_frame_folder(store_, QStringLiteral("star_alignment"), folders);
        add_files(folders);
    }
}

void StarAlignmentWindow::choose_output_folder() {
    const QString folder = file_dialogs::choose_folder(this, tr("Output Folder"), output_folder());
    if (!folder.isEmpty()) {
        set_output_folder(folder);
    }
}

bool StarAlignmentWindow::run() {
    if (running_ || !problem().isEmpty()) {
        update_state();
        return false;
    }
    std::vector<std::filesystem::path> paths;
    std::vector<int> rows;
    RegistrationOptions settings = options();
    RegistrationOutput written = output();
    result_names_.clear();
    run_reference_.clear();
    run_reference_key_.clear();
    const auto capture = [&](const std::filesystem::path& key, const ImageSession& session) {
        settings.io.images.emplace(key, frame_snapshot(session));
    };
    for (std::size_t row = 0; row < frames_.size(); ++row) {
        const Frame& frame = frames_[row];
        if (!frame.used) {
            continue;
        }
        paths.push_back(frame_key(row));
        rows.push_back(static_cast<int>(row));
        if (frame.image.chosen()) {
            capture(paths.back(), *frame.image.session());
        }
        if (written.return_images) {
            const QString base = frame.image.chosen() ? frame.path
                                                      : QFileInfo(frame.path).completeBaseName();
            result_names_ << base + suffix_field_->text().trimmed();
        }
    }
    if (form_->parameters().choice("reference") == "open_image") {
        const OpenImageChoice image = reference_image();
        run_reference_ = image.name();
        const auto listed = std::find_if(frames_.begin(), frames_.end(), [&](const Frame& f) {
            return f.used && f.image.session() == image.session();
        });
        if (listed != frames_.end()) {
            settings.reference = frame_key(static_cast<std::size_t>(listed - frames_.begin()));
        } else {
            settings.reference = std::filesystem::path("reference") /
                                 to_path(open_image_file_name(image.name()));
            capture(*settings.reference, *image.session());
        }
        run_reference_key_ = QString::fromStdU16String(settings.reference->u16string());
        written.reference_image = image.name().toStdString();
    }
    running_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    progress_->setValue(0);
    show_message(tr("Aligning %n frame(s)...", nullptr, static_cast<int>(paths.size())));
    update_state();
    if (written.return_images) {
        log_.info(tr("Star Alignment started. Results will open as new images."));
    } else {
        log_.info(tr("Star Alignment of %n frame(s) into %1 started.", nullptr,
                     static_cast<int>(paths.size()))
                      .arg(QDir::toNativeSeparators(output_folder())));
    }
    if (!run_reference_.isEmpty()) {
        log_.info(tr("Star Alignment aligns onto the open image %1, as it is now.")
                      .arg(run_reference_));
    }
    auto alignment = std::make_shared<AlignmentSource>();
    alignment->originals.images = settings.io.images;
    settings.io.write_files = written.write_images || !written.record.empty();
    run_star_alignment(
        pool_, this, std::move(paths), std::move(settings), written, cancel_,
        [this, rows, alignment](StarAlignmentOutcome outcome) {
            if (const auto* made = std::get_if<StarAlignmentResult>(&outcome)) {
                auto& record = alignment->record;
                record = registration_record(made->report);
                const auto& images = alignment->originals.images;
                if (auto it = images.find(record.reference); it != images.end()) {
                    record.reference_image = run_reference_.isEmpty()
                        ? QString::fromStdU16String(record.reference.filename().u16string()).toStdString()
                        : run_reference_.toStdString();
                    record.reference_keywords = it->second.metadata.keywords;
                    record.reference.clear();
                }
                last_alignment_ = alignment;
            }
            run_done(outcome, rows);
        },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(fraction * progress_steps));
        },
        device_source_ ? device_source_() : IntegrationDevice{});
    return true;
}

void StarAlignmentWindow::cancel() {
    if (running_ && cancel_) {
        cancel_->store(true);
        show_message(tr("Cancelling: the alignment stops as soon as it can."));
    }
}

void StarAlignmentWindow::run_done(const StarAlignmentOutcome& outcome,
                                   const std::vector<int>& rows) {
    if (const auto* failure = std::get_if<Failure>(&outcome)) {
        if (failure->kind == Failure::Kind::cancelled) {
            result_message_ = !result_names_.isEmpty()
                                  ? tr("The alignment was cancelled. No images were opened.")
                                  : tr("The alignment was cancelled. Results finished before stay "
                                       "in the output folder; none is left half written.");
            log_.warning(result_message_);
        } else {
            QString reason = failure->message;
            if (!run_reference_key_.isEmpty()) {
                reason.replace(run_reference_key_, open_image_text(run_reference_));
            }
            result_message_ = tr("The alignment could not run: %1").arg(reason);
            log_.error(result_message_);
        }
        result_problem_ = true;
        running_ = false;
        open_images_changed();
        emit run_finished();
        return;
    }
    const StarAlignmentResult& made = std::get<StarAlignmentResult>(outcome);
    report_ = made.report;
    if (!run_reference_.isEmpty()) {
        report_->reference = to_path(open_image_text(run_reference_));
    }
    // Opening a window notifies all image consumers. Keep this list frozen until the last one.
    for (std::size_t i = 0; i < report_->images.size(); ++i) {
        if (report_->images[i]) {
            emit image_made(std::move(report_->images[i]),
                            result_names_.at(static_cast<qsizetype>(i)));
        }
    }
    report_->images.clear();
    for (Frame& frame : frames_) {
        frame.result.reset();
    }
    // The rows may not have changed while it ran; the report's frames are those rows in order.
    for (std::size_t i = 0; i < rows.size() && i < report_->frames.size(); ++i) {
        const auto row = static_cast<std::size_t>(rows[i]);
        if (row < frames_.size()) {
            frames_[row].result = report_->frames[i];
        }
    }
    const QString summary = star_alignment_summary(*report_, made.seconds);
    log_.info(summary);
    std::size_t warnings = report_->warnings.size();
    for (const RegisteredFrame& frame : report_->frames) {
        warnings += frame.warnings.size();
    }
    for (const QString& line : star_alignment_report_lines(*report_)) {
        log_.info(line);
    }
    result_message_ = summary;
    if (report_->failed + report_->rejected > 0) {
        result_message_ += QLatin1Char(' ') + tr("The list says why, in the tips of its results.");
    }
    if (warnings > 0) {
        result_message_ += QLatin1Char(' ') +
                           tr("%n warning(s) in the console.", nullptr, static_cast<int>(warnings));
    }
    result_problem_ = report_->registered == 0;
    progress_->setValue(progress_steps);
    running_ = false;
    open_images_changed();
    fill_table();
    emit run_finished();
}

void StarAlignmentWindow::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool StarAlignmentWindow::eventFilter(QObject* watched, QEvent* event) {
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

void StarAlignmentWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && !dropped_files(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void StarAlignmentWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (!running_ && !dropped_files(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void StarAlignmentWindow::dropEvent(QDropEvent* event) {
    const QStringList files = dropped_files(*event);
    if (running_ || files.isEmpty()) {
        return;
    }
    add_files(files);
    event->acceptProposedAction();
}

bool StarAlignmentWindow::closing_ends_work() const {
    return running_ && cancel_ && !cancel_->load();
}

void StarAlignmentWindow::end_work() {
    if (closing_ends_work()) {
        cancel_->store(true);
        log_.warning(tr("The alignment was cancelled: its window was closed."));
    }
}

void StarAlignmentWindow::closeEvent(QCloseEvent* event) {
    event->setAccepted(may_close(*this, *this));
}

const IconCommand& StarAlignmentWindow::icon_command() const {
    return *find_icon_command("star_alignment");
}

ProcessIcon StarAlignmentWindow::icon() const {
    ProcessIcon kept = ProcessIcon::with_defaults(icon_command());
    kept.parameters = form_->parameters();
    kept.fields[suffix_field_->objectName()] = suffix_field_->text();
    // The frames, each used or not and the one marked, and the output folder, where the window
    // has them.
    if (!frames_.empty()) {
        std::vector<IconListFile>& files = kept.lists[QStringLiteral("frames")];
        for (std::size_t row = 0; row < frames_.size(); ++row) {
            files.push_back(IconListFile{frames_[row].path, frames_[row].used,
                                         static_cast<int>(row) == reference_,
                                         frames_[row].image.chosen()});
        }
    }
    if (!output_folder().isEmpty()) {
        kept.paths[folder_field_->objectName()] = output_folder();
    }
    return kept;
}

bool StarAlignmentWindow::load_icon(const ProcessIcon& icon, IconMissing& missing) {
    if (running_ || icon.command != &icon_command()) {
        return false;
    }
    // The frames the icon holds take the place of the window's, each used or not as it was,
    // the one marked as the reference (else the first), with nothing a run found; so does the
    // output folder. An icon without them (written before icons held the files a window works
    // on, or kept from an empty window) leaves the window's as they are. A frame that is not
    // there is left out, as Add Files leaves it out.
    if (const auto files = present_list_files(icon, "frames", missing)) {
        frames_.clear();
        reference_ = 0;
        QSet<QString> known;
        for (const IconListFile& file : *files) {
            OpenImageChoice image;
            QString path;
            if (file.image) {
                image = OpenImageChoice(file.path);
                image.refresh(open_sessions_);
                path = image.name();
                if (image.session() == nullptr) {
                    missing.fields << image.field_text();
                }
            } else {
                path = QDir::cleanPath(QFileInfo(file.path).absoluteFilePath());
            }
            if (known.contains(path)) {
                continue;
            }
            known.insert(path);
            if (file.marked) {
                reference_ = static_cast<int>(frames_.size());
            }
            frames_.push_back(Frame{path, file.used, std::nullopt, image});
        }
        result_message_.clear();
    }
    if (const auto folder = icon_path(icon, "output_folder", missing)) {
        set_output_folder(folder->trimmed());
    }
    {
        const QSignalBlocker form_blocker(form_);
        const QSignalBlocker suffix_blocker(suffix_field_);
        form_->set_parameters(icon.parameters);
        form_->unfold_changed_sections();
        const auto suffix = icon.fields.find(suffix_field_->objectName());
        suffix_field_->setText(suffix != icon.fields.end() ? suffix->second : default_suffix);
    }
    // The open image of the name kept; one that is not open stays named, and is missing.
    reference_choice_ = OpenImageChoice();
    open_images_changed();
    const OpenImageChoice image = reference_image();
    if (form_->parameters().choice("reference") == "open_image" && !image.name().isEmpty() &&
        image.session() == nullptr) {
        missing.fields << tr("Reference image: %1").arg(image.field_text());
    }
    store_options();
    fill_table();
    return true;
}

void StarAlignmentWindow::restore_options() {
    if (store_ == nullptr) {
        return;
    }
    const QVariantMap kept = store_->value(options_key).toMap();
    std::map<QString, QString> texts;
    for (auto entry = kept.cbegin(); entry != kept.cend(); ++entry) {
        texts[entry.key()] = entry.value().toString();
    }
    // A value the declaration refuses stays at its default; the others are taken.
    ParameterSet parameters(star_alignment_declaration());
    preprocessing::apply_option_texts(texts, parameters);
    form_->set_parameters(parameters);
    suffix_field_->setText(store_->value(suffix_key, default_suffix).toString());
}

void StarAlignmentWindow::store_options() const {
    if (store_ == nullptr) {
        return;
    }
    std::map<QString, QString> texts;
    preprocessing::add_option_texts(form_->parameters(), texts);
    // An open image is gone after a restart: the settings keep no name of one.
    texts.erase(QStringLiteral("reference_image"));
    QVariantMap kept;
    for (const auto& [identifier, text] : texts) {
        kept.insert(identifier, text);
    }
    // Never unexpectedly open an entire file batch in RAM the next time the window opens.
    const auto destination = form_->parameters().choice("output");
    if (destination == "open_images" || destination == "images_and_open") {
        const QString key = QStringLiteral("output");
        const auto previous = store_->value(options_key).toMap();
        if (previous.contains(key)) {
            kept.insert(key, previous.value(key));
        } else {
            kept.remove(key);
        }
    }
    store_->setValue(options_key, kept);
    store_->setValue(suffix_key, suffix_field_->text());
}

void StarAlignmentWindow::show_explanation(const QString& text) { explanation_->set_text(text); }

void StarAlignmentWindow::show_message(const QString& text, bool problem) {
    QPalette palette = message_label_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_label_->setPalette(palette);
    message_label_->setText(text);
}

} // namespace starbench::app
