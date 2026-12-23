// SPDX-License-Identifier: GPL-3.0-or-later

#include "local_normalisation_window.h"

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

#include <starbench/image_io.h>

#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QToolButton>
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

// Where the window's settings are kept.
const QString options_key = QStringLiteral("local_normalisation/options");
const QString reference_key = QStringLiteral("local_normalisation/reference_file");
const QString suffix_key = QStringLiteral("local_normalisation/suffix");
const QString folder_key = QStringLiteral("local_normalisation/output_folder");

const QString standard_suffix = QStringLiteral("_n");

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

QString path_string(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

} // namespace

LocalNormalisationWindow::LocalNormalisationWindow(QThreadPool& pool, Log& log, QSettings* store,
                                                   QWidget* parent)
    : QWidget(parent), pool_(pool), log_(log), store_(store) {
    setWindowTitle(tr("Local Normalisation"));
    setObjectName(QStringLiteral("local_normalisation"));
    setAcceptDrops(true);

    // The frames at the left, with their buttons above them.
    add_files_button_ = new QPushButton(tr("Add Files..."), this);
    add_files_button_->setObjectName(QStringLiteral("add_files"));
    add_folder_button_ = new QPushButton(tr("Add Folder..."), this);
    add_folder_button_->setObjectName(QStringLiteral("add_folder"));
    browse_files_button_ = make_browse_button(
        this, store_, QStringLiteral("local_normalisation"), tr("Local Normalisation"),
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
                                   tr("Local Normalisation"), frames_, [this] { fill_table(); },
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
    table_->setHorizontalHeaderLabels({tr("Use"), tr("Frame"), tr("Star signal"), tr("Scale"),
                                       tr("Stars"), tr("Offsets"), tr("Outliers"), tr("Status")});
    table_->verticalHeader()->hide();
    use_list_rows(*table_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(false);
    table_->setTextElideMode(Qt::ElideMiddle);
    table_->horizontalHeader()->setStretchLastSection(true);
    const int character = table_->fontMetrics().averageCharWidth();
    const std::initializer_list<int> widths{5, 28, 10, 10, 8, 20, 9, 12};
    int column = 0;
    for (const int width : widths) {
        table_->horizontalHeader()->resizeSection(column++, character * width + 16);
    }
    table_->viewport()->setAcceptDrops(true);
    table_->viewport()->installEventFilter(this);

    auto* frames_column = new QVBoxLayout;
    frames_column->setSpacing(form_layout::row_spacing);
    frames_column->addLayout(buttons);
    workspace_ = new FrameWorkspace(this);
    frames_column->addWidget(workspace_);
    connect(workspace_, &FrameWorkspace::changed, this, &LocalNormalisationWindow::update_state);
    connect(workspace_, &FrameWorkspace::selected, this, [this](const QStringList& names) {
        if (running_) {
            return;
        }
        if (frames_.empty() && output_folder().isEmpty() && !names.isEmpty()) {
            workspace_->use_memory();
        }
        for (const auto& name : names) {
            const QString path = workspace_->remember(name);
            if (std::none_of(frames_.begin(), frames_.end(),
                             [&](const Frame& frame) { return frame.path == path; })) {
                frames_.push_back(Frame{path, true, std::nullopt, false});
            }
        }
        fill_table();
    });
    frames_column->addWidget(table_, 1);

    // The options at the right, with the reference file and the suffix below them.
    form_ = new ParameterForm(local_normalisation_declaration(), this);
    form_->setObjectName(QStringLiteral("options"));
    reference_field_ = new QLineEdit(this);
    reference_field_->setObjectName(QStringLiteral("reference_file"));
    reference_field_->setPlaceholderText(tr("The reference image"));
    // Choose... asks for a file; its menu offers the open images too.
    reference_browse_button_ = new QToolButton(this);
    reference_browse_button_->setObjectName(QStringLiteral("choose_reference"));
    reference_browse_button_->setText(tr("Choose..."));
    reference_browse_button_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    reference_browse_button_->setPopupMode(QToolButton::MenuButtonPopup);
    reference_browse_button_->setAccessibleName(tr("Choose the reference"));
    reference_menu_ = new QMenu(reference_browse_button_);
    reference_browse_button_->setMenu(reference_menu_);
    connect(reference_menu_, &QMenu::aboutToShow, this,
            &LocalNormalisationWindow::fill_reference_menu);
    auto* reference_row = new QWidget(this);
    auto* reference_layout = new QHBoxLayout(reference_row);
    reference_layout->setContentsMargins(0, 0, 0, 0);
    reference_layout->addWidget(reference_field_, 1);
    reference_layout->addWidget(reference_browse_button_);
    form_->add_row(tr("Reference file"), reference_row);
    suffix_field_ = new QLineEdit(this);
    suffix_field_->setObjectName(QStringLiteral("normalised_suffix"));
    suffix_field_->setMaxLength(64);
    suffix_field_->setText(standard_suffix);
    form_->add_row(tr("Suffix"), suffix_field_);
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

    // The command row: Keep as Icon at the left, the output folder, Normalise at the right,
    // whose place the progress and Cancel take while the run goes on.
    keep_button_ = new ProcessIconHandle([this] { return icon(); }, this);
    keep_button_->set_texts(
        tr("Keeps these settings as an icon on the workspace that opens this window with them "
           "again."),
        ProcessIconHandle::Drops::files);
    connect(keep_button_, &QToolButton::clicked, this,
            &LocalNormalisationWindow::keep_as_icon_requested);
    auto* folder_label = new QLabel(tr("Output folder"), this);
    folder_field_ = new QLineEdit(this);
    folder_field_->setObjectName(QStringLiteral("output_folder"));
    folder_field_->setMinimumWidth(fontMetrics().averageCharWidth() * 24);
    folder_field_->setPlaceholderText(tr("Where the data files go"));
    if (store_ != nullptr) {
        folder_field_->setText(store_->value(folder_key).toString());
    }
    folder_button_ = new QPushButton(tr("Choose..."), this);
    folder_button_->setObjectName(QStringLiteral("choose_folder"));
    run_button_ = new QPushButton(tr("Normalise"), this);
    run_button_->setObjectName(QStringLiteral("normalise"));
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
    command_row->addWidget(folder_button_);
    command_row->addWidget(progress_, 2, Qt::AlignVCenter);
    command_row->addWidget(cancel_button_);
    command_row->addWidget(run_button_);
    const int row_height =
        std::max(run_button_->sizeHint().height(), keep_button_->sizeHint().height());
    for (QWidget* part : std::initializer_list<QWidget*>{
             keep_button_, folder_field_, folder_button_, run_button_, cancel_button_}) {
        part->setFixedHeight(row_height);
    }

    // What the window does, where the pointer rests on nothing that explains itself.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));
    explanation_->set_fallback(to_qstring(local_normalisation_declaration().summary));

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addLayout(body, 1);
    layout->addWidget(message_label_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addLayout(command_row);

    connect(add_files_button_, &QPushButton::clicked, this,
            &LocalNormalisationWindow::choose_files);
    connect(add_folder_button_, &QPushButton::clicked, this,
            &LocalNormalisationWindow::choose_folder);
    connect(reference_button_, &QPushButton::clicked, this, [this] {
        const std::vector<int> rows = selected_rows();
        if (rows.size() == 1) {
            set_reference(rows.front());
        }
    });
    connect(remove_button_, &QPushButton::clicked, this,
            [this] { remove_frames(selected_rows()); });
    connect(reference_browse_button_, &QToolButton::clicked, this,
            &LocalNormalisationWindow::choose_reference);
    connect(folder_button_, &QPushButton::clicked, this,
            &LocalNormalisationWindow::choose_output_folder);
    connect(table_, &QTableWidget::itemSelectionChanged, this,
            &LocalNormalisationWindow::update_state);
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (!filling_ && item->column() == used_column) {
            set_used(item->row(), item->checkState() == Qt::Checked);
        }
    });
    for (QLineEdit* field : {reference_field_, suffix_field_, folder_field_}) {
        connect(field, &QLineEdit::textChanged, this, [this] {
            store_options();
            update_state();
        });
    }
    connect(form_, &ParameterForm::changed, this, [this] {
        store_options();
        update_state();
    });
    connect(form_, &ParameterForm::help_requested, this,
            &LocalNormalisationWindow::show_explanation);
    connect(run_button_, &QPushButton::clicked, this, [this] { run(); });
    connect(cancel_button_, &QPushButton::clicked, this, &LocalNormalisationWindow::cancel);

    const QString files_help =
        tr("Add Files: adds registered frames to the list. Frames can also be dropped on the "
           "window.");
    const QString folder_help =
        tr("Add Folder: adds the image files of a folder and its subfolders; several folders can "
           "be chosen at once.");
    const QString reference_help =
        tr("Set as Reference: the selected frame becomes the reference file, and the reference "
           "a file.");
    const QString remove_help = tr("Remove: takes the selected frames off the list.");
    const QString table_help =
        tr("The frames: the check box says whether a frame is used. After a run each frame "
           "shows its measure for the best frames (its star signal unless Best by says "
           "otherwise; 1 for the best), its brightness scale at the middle of the "
           "frame (with how much it changes across the frame, where its stars show such a "
           "change) and the stars it came from, the range of its offsets, the share of its "
           "samples left out as outliers, and its status, per channel; * marks the frames the "
           "reference was integrated from.");
    const QString reference_file_help =
        tr("Reference file: the image the frames are brought to, of their size. Used with a "
           "reference from a file. Choose...'s menu offers the open images: one is taken as it "
           "is when the run starts.");
    const QString suffix_help =
        tr("Suffix: added to the names of the normalised frames. Used with normalised frames.");
    const QString output_help =
        tr("Output folder: where the data files <frame>.sbnorm go; Integration finds them "
           "there. Made if missing.");
    const QString run_help =
        tr("Normalise: writes the data file of each frame used, in the background. The line "
           "above says what keeps it from running.");
    const QString cancel_help =
        tr("Cancel: stops the run; the data files written stay, none half written.");
    const QString keep_help =
        tr("Keep as Icon: keeps the options, the reference file (an open image by its name) and "
           "the suffix, with the frames (used or not) and the output folder, as an icon on the "
           "workspace; a double-click on the icon opens this window with them again.") +
        QLatin1Char(' ') + ProcessIconHandle::drag_text(ProcessIconHandle::Drops::files);
    watch_for_help(add_files_button_, files_help);
    watch_for_help(add_folder_button_, folder_help);
    watch_for_help(browse_files_button_,
                   tr("Browse...: opens the File Browser with this window as its target, to "
                      "choose frames by what their headers say."));
    watch_for_help(reference_button_, reference_help);
    watch_for_help(remove_button_, remove_help);
    watch_for_help(table_, table_help);
    watch_for_help(reference_field_, reference_file_help);
    watch_for_help(reference_browse_button_, reference_file_help);
    watch_for_help(suffix_field_, suffix_help);
    watch_for_help(folder_field_, output_help);
    watch_for_help(folder_button_, output_help);
    watch_for_help(run_button_, run_help);
    watch_for_help(cancel_button_, cancel_help);
    watch_for_help(keep_button_, keep_help);
    show_explanation(QString());
    fill_table();
}

LocalNormalisationWindow::~LocalNormalisationWindow() {
    // The work, which owns its data, ends at its next check of the flag.
    if (cancel_) {
        cancel_->store(true);
    }
}

int LocalNormalisationWindow::add_files(const QStringList& paths) {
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
        frames_.push_back(Frame{path, true, std::nullopt, false});
        ++added;
    }
    if (added > 0) {
        result_message_.clear();
    }
    fill_table();
    return added;
}

void LocalNormalisationWindow::remove_frames(std::vector<int> rows) {
    if (running_) {
        return;
    }
    std::sort(rows.begin(), rows.end(), std::greater<>());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    for (const int row : rows) {
        if (row >= 0 && row < static_cast<int>(frames_.size())) {
            frames_.erase(frames_.begin() + row);
        }
    }
    fill_table();
}

void LocalNormalisationWindow::set_reference(int row) {
    if (running_ || row < 0 || row >= static_cast<int>(frames_.size())) {
        return;
    }
    ParameterSet parameters = form_->parameters();
    parameters.set_from_text("reference", "file");
    form_->set_parameters(parameters);
    if (const auto* image = workspace_->choice(frames_[static_cast<std::size_t>(row)].path)) {
        if (image->session()) {
            set_reference_image(*image->session());
        }
        return;
    }
    reference_image_ = OpenImageChoice();
    show_reference();
    reference_field_->setText(
        QDir::toNativeSeparators(frames_[static_cast<std::size_t>(row)].path));
    store_options();
    update_state();
}

QString LocalNormalisationWindow::reference_file() const {
    return reference_image_.chosen()
               ? QString()
               : QDir::fromNativeSeparators(reference_field_->text().trimmed());
}

void LocalNormalisationWindow::set_reference_image(ImageSession& session) {
    if (running_) {
        return;
    }
    ParameterSet parameters = form_->parameters();
    parameters.set_from_text("reference", "file");
    form_->set_parameters(parameters);
    reference_image_ = OpenImageChoice(session);
    show_reference();
    store_options();
    update_state();
}

void LocalNormalisationWindow::set_open_sessions(OpenSessions sessions) {
    workspace_->sessions = sessions;
    open_sessions_ = std::move(sessions);
    open_images_changed();
}

void LocalNormalisationWindow::open_images_changed() {
    if (running_) {
        return;
    }
    workspace_->refresh();
    fill_table();
    if (!reference_image_.chosen()) {
        return;
    }
    // Renamed, closed or opened again: the field says so, and the problem line follows.
    reference_image_.refresh(open_sessions_);
    show_reference();
    update_state();
}

void LocalNormalisationWindow::show_reference() {
    const QSignalBlocker blocker(reference_field_);
    if (reference_image_.chosen()) {
        reference_field_->setReadOnly(true);
        reference_field_->setText(reference_image_.field_text());
    } else if (reference_field_->isReadOnly()) {
        // Back from an open image: the field is empty until a file is given.
        reference_field_->setReadOnly(false);
        reference_field_->clear();
    }
    reference_field_->setCursorPosition(0);
}

void LocalNormalisationWindow::fill_reference_menu() {
    QMenu* menu = reference_menu_;
    menu->clear();
    QAction* choose =
        menu->addAction(tr("Choose..."), this, &LocalNormalisationWindow::choose_reference);
    choose->setObjectName(QStringLiteral("choose"));
    // The open images, by name: the one chosen is ticked.
    menu->addSection(tr("Open images"));
    const std::vector<ImageSession*> sessions =
        open_sessions_ ? open_sessions_() : std::vector<ImageSession*>();
    if (sessions.empty()) {
        QAction* none = menu->addAction(tr("No image is open"));
        none->setObjectName(QStringLiteral("no_open_image"));
        none->setEnabled(false);
    }
    for (ImageSession* session : sessions) {
        const QPointer<ImageSession> guarded(session);
        QAction* action = menu->addAction(session->name(), this, [this, guarded] {
            if (guarded != nullptr) {
                set_reference_image(*guarded);
            }
        });
        action->setObjectName(QStringLiteral("open_image"));
        action->setCheckable(true);
        action->setChecked(reference_image_.session() == session);
        action->setToolTip(
            tr("Takes %1 as the reference, as it is when the run starts.").arg(session->name()));
    }
    menu->addSeparator();
    QAction* clear = menu->addAction(tr("Clear"), this, [this] {
        reference_image_ = OpenImageChoice();
        show_reference();
        reference_field_->clear();
        store_options();
        update_state();
    });
    clear->setObjectName(QStringLiteral("clear"));
    clear->setEnabled(reference_image_.chosen() || !reference_field_->text().isEmpty());
}

void LocalNormalisationWindow::set_used(int row, bool used) {
    if (running_ || row < 0 || row >= static_cast<int>(frames_.size())) {
        return;
    }
    frames_[static_cast<std::size_t>(row)].used = used;
    fill_table();
}

QStringList LocalNormalisationWindow::frames() const {
    QStringList paths;
    for (const Frame& frame : frames_) {
        paths << workspace_->entry(frame.path).path;
    }
    return paths;
}

bool LocalNormalisationWindow::used(int row) const {
    return row >= 0 && row < static_cast<int>(frames_.size()) &&
           frames_[static_cast<std::size_t>(row)].used;
}

QString LocalNormalisationWindow::output_folder() const {
    return QDir::fromNativeSeparators(folder_field_->text().trimmed());
}

void LocalNormalisationWindow::set_output_folder(const QString& folder) {
    folder_field_->setText(QDir::toNativeSeparators(folder));
}

LocalNormalisationOptions LocalNormalisationWindow::options() const {
    return local_normalisation_options_from(form_->parameters(), reference_file(), output_folder(),
                                            suffix_field_->text());
}

QString LocalNormalisationWindow::problem() const {
    for (const auto& frame : frames_) {
        if (frame.used) {
            if (const auto why = workspace_->problem(frame.path); !why.isEmpty()) {
                return why;
            }
        }
    }
    if (frames_.empty()) {
        return tr("Add the registered frames to normalise: Add Files, Add Folder, or drop them "
                  "on the window.");
    }
    if (std::none_of(frames_.begin(), frames_.end(), [](const Frame& f) { return f.used; })) {
        return tr("No frame is used: tick the frames to normalise.");
    }
    const ParameterSet parameters = form_->parameters();
    if (parameters.choice("reference") == "file" && reference_image_.chosen()) {
        if (const QString problem = open_image_problem(reference_image_, tr("reference"));
            !problem.isEmpty()) {
            return problem;
        }
    } else if (parameters.choice("reference") == "file") {
        const QString reference = reference_field_->text().trimmed();
        if (reference.isEmpty()) {
            return tr("A reference from a file needs the file: choose it, or set a frame as the "
                      "reference.");
        }
        if (!QFileInfo(QDir::fromNativeSeparators(reference)).isFile()) {
            return tr("The reference file %1 is not there.").arg(reference);
        }
    }
    if (workspace_->files()) {
        const QString folder = output_folder();
        if (folder.isEmpty()) {
            return tr("Choose the output folder the data files go to.");
        }
        if (!QDir::isAbsolutePath(folder)) {
            return tr("The output folder must be a full path, such as %1.")
                .arg(QDir::toNativeSeparators(QDir::homePath()));
        }
        if (const QFileInfo info(folder); info.exists() && !info.isDir()) {
            return tr("%1 is a file, not a folder.").arg(QDir::toNativeSeparators(folder));
        }
    }
    if (parameters.boolean("normalised_frames") || workspace_->opens()) {
        const QString suffix = suffix_field_->text();
        if (suffix.isEmpty() || suffix.contains(QLatin1Char('/')) ||
            suffix.contains(QLatin1Char('\\'))) {
            return tr("The suffix of the normalised frames must not be empty and must not hold "
                      "a slash.");
        }
    }
    if (!(parameters.real("lowest_usable") < parameters.real("highest_usable"))) {
        return tr("The lowest usable sample must lie below the highest.");
    }
    if (const QStringList problems = form_->problems(); !problems.isEmpty()) {
        return problems.join(QLatin1Char(' '));
    }
    return {};
}

void LocalNormalisationWindow::fill_table() {
    filling_ = true;
    const QSignalBlocker blocker(table_);
    // The weight column names the measure of the last run, else that of the options.
    const ReferenceCriterion criterion =
        report_ ? report_->options.reference_criterion
                : reference_criterion_from(form_->parameters().choice("reference_criterion"))
                      .value_or(ReferenceCriterion::star_signal);
    table_->horizontalHeaderItem(weight_column)->setText(ranking_measure_heading(criterion));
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
        name->setText(frame.in_reference ? tr("%1 *").arg(file) : file);
        name->setToolTip(workspace_->choice(frame.path) ? workspace_->choice(frame.path)->tooltip()
                                                       : QDir::toNativeSeparators(frame.path));
        const std::optional<NormalisedFrame>& result = frame.result;
        const bool measured = result.has_value() && result->status != NormalisationStatus::failed;
        QStringList stars;
        QStringList outliers;
        if (measured) {
            for (const std::size_t count : result->stars) {
                stars << QString::number(count);
            }
            for (const double share : result->outliers) {
                outliers << QString::number(100.0 * share, 'f', 2) + QStringLiteral(" %");
            }
        }
        cell(weight_column)
            ->setText(result.has_value() && std::isfinite(result->weight)
                          ? QString::number(result->weight, 'f', 3)
                          : QString());
        cell(scale_column)->setText(measured ? scale_text(*result) : QString());
        cell(stars_column)->setText(stars.join(QStringLiteral(", ")));
        cell(offsets_column)->setText(measured ? offsets_text(*result) : QString());
        cell(outliers_column)->setText(outliers.join(QStringLiteral(", ")));
        QTableWidgetItem* status = cell(status_column);
        if (!result.has_value()) {
            status->setText(QString());
            status->setToolTip(QString());
        } else if (result->status == NormalisationStatus::normalised) {
            status->setText(tr("normalised"));
            status->setToolTip(QDir::toNativeSeparators(path_string(result->data_file)));
        } else {
            status->setText(result->status == NormalisationStatus::invalid ? tr("invalid")
                                                                           : tr("failed"));
            status->setToolTip(to_qstring(result->message));
        }
        status->setForeground(result.has_value() &&
                                      result->status != NormalisationStatus::normalised
                                  ? problem_colour()
                                  : text_colour());
    }
    count_label_->setText(
        tr("%1 of %n frame(s) used", nullptr, static_cast<int>(frames_.size())).arg(used));
    filling_ = false;
    update_state();
}

void LocalNormalisationWindow::update_state() {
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
    const bool from_file = parameters.choice("reference") == "file";
    reference_field_->setEnabled(!running_ && from_file);
    reference_browse_button_->setEnabled(!running_ && from_file);
    reference_field_->setToolTip(!from_file ? tr("Used with a reference from a file.")
                                 : reference_image_.chosen() ? reference_image_.tooltip()
                                                             : QString());
    const bool normalised = parameters.boolean("normalised_frames") || workspace_->opens();
    suffix_field_->setEnabled(!running_ && normalised);
    suffix_field_->setToolTip(normalised ? QString() : tr("Used with normalised frames."));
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
    folder_field_->setEnabled(!running_ && workspace_->files());
    folder_button_->setEnabled(!running_ && workspace_->files());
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

std::vector<int> LocalNormalisationWindow::selected_rows() const {
    std::vector<int> rows;
    for (const QModelIndex& index : table_->selectionModel()->selectedRows()) {
        rows.push_back(index.row());
    }
    std::sort(rows.begin(), rows.end());
    return rows;
}

void LocalNormalisationWindow::choose_files() {
    const QStringList files = file_dialogs::open_files(
        this, tr("Add Frames"),
        remembered_frame_folder(store_, QStringLiteral("local_normalisation")),
        image_files_filter());
    if (!files.isEmpty()) {
        remember_frame_folder(store_, QStringLiteral("local_normalisation"), files);
        add_files(files);
    }
}

void LocalNormalisationWindow::choose_folder() {
    const QStringList folders = file_dialogs::choose_folders(
        this, tr("Add Folder"),
        remembered_frame_folder(store_, QStringLiteral("local_normalisation")));
    if (!folders.isEmpty()) {
        remember_frame_folder(store_, QStringLiteral("local_normalisation"), folders);
        add_files(folders);
    }
}

void LocalNormalisationWindow::choose_reference() {
    const QString file =
        file_dialogs::open_file(this, tr("Reference"), reference_file(), image_files_filter());
    if (!file.isEmpty()) {
        reference_image_ = OpenImageChoice();
        show_reference();
        reference_field_->setText(QDir::toNativeSeparators(file));
    }
}

void LocalNormalisationWindow::choose_output_folder() {
    const QString folder = file_dialogs::choose_folder(this, tr("Output Folder"), output_folder());
    if (!folder.isEmpty()) {
        set_output_folder(folder);
    }
}

bool LocalNormalisationWindow::run() {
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
    LocalNormalisationOptions settings = options();
    settings.io = workspace_->begin(paths);
    run_names_ = {};
    const bool open_reference = settings.reference == NormalisationReference::file &&
                                reference_image_.chosen();
    if (open_reference) {
        settings.reference_file = run_names_.add(settings.io, *reference_image_.session());
    }
    running_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    progress_->setValue(0);
    show_message(tr("Normalising %n frame(s)...", nullptr, static_cast<int>(paths.size())));
    update_state();
    log_.info(tr("Local normalisation of %n frame(s) into %1 started.", nullptr,
                 static_cast<int>(paths.size()))
                  .arg(workspace_->destination(output_folder())));
    if (open_reference) {
        log_.info(tr("Local normalisation takes the open image %1 as the reference, as it is "
                     "now.")
                      .arg(reference_image_.name()));
    }
    run_local_normalisation(
        pool_, this, std::move(paths), settings, cancel_,
        [this, rows](LocalNormalisationOutcome outcome) { run_done(outcome, rows); },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(fraction * progress_steps));
        },
        device_source_ ? device_source_() : IntegrationDevice{});
    return true;
}

void LocalNormalisationWindow::cancel() {
    if (running_ && cancel_) {
        cancel_->store(true);
        show_message(tr("Cancelling: the normalisation stops as soon as it can."));
    }
}

void LocalNormalisationWindow::run_done(const LocalNormalisationOutcome& outcome,
                                        const std::vector<int>& rows) {
    workspace_->finish(!std::holds_alternative<Failure>(outcome));
    running_ = false;
    if (const auto* failure = std::get_if<Failure>(&outcome)) {
        if (failure->kind == Failure::Kind::cancelled) {
            result_message_ = tr("The local normalisation was cancelled; the data files written "
                                 "before stay.");
            log_.warning(result_message_);
        } else {
            result_message_ =
                tr("The local normalisation failed: %1")
                    .arg(run_names_.named(failure->message));
            log_.error(result_message_);
        }
        result_problem_ = true;
        update_state();
        emit run_finished();
        return;
    }
    const auto& made = std::get<std::shared_ptr<LocalNormalisationRun>>(outcome);
    report_ = made->report;
    // What the run says of an open image's file, it says of the image.
    {
        if (const QString image = run_names_.image_at(report_->reference_file); !image.isEmpty()) {
            report_->reference = tr("the open image %1").arg(image).toStdString();
            report_->reference_file.clear();
        }
        for (std::string& warning : report_->warnings) {
            warning = run_names_.named(warning);
        }
        for (NormalisedFrame& frame : report_->frames) {
            frame.message = run_names_.named(frame.message);
            for (std::string& warning : frame.warnings) {
                warning = run_names_.named(warning);
            }
        }
    }
    for (Frame& frame : frames_) {
        frame.result.reset();
        frame.in_reference = false;
    }
    // The rows may not have changed while it ran; the report's frames are those rows in order.
    for (std::size_t i = 0; i < rows.size() && i < report_->frames.size(); ++i) {
        const auto row = static_cast<std::size_t>(rows[i]);
        if (row < frames_.size()) {
            frames_[row].result = report_->frames[i];
            frames_[row].in_reference =
                report_->options.reference == NormalisationReference::best_frames &&
                std::find(report_->reference_frames.begin(), report_->reference_frames.end(), i) !=
                    report_->reference_frames.end();
        }
    }
    const QString summary = local_normalisation_summary(*report_, made->seconds);
    log_.info(summary);
    for (const QString& line : local_normalisation_report_lines(*report_)) {
        log_.info(line);
    }
    result_message_ = summary;
    result_problem_ = report_->failed > 0;
    progress_->setValue(progress_steps);
    fill_table();
    emit run_finished();
}

void LocalNormalisationWindow::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool LocalNormalisationWindow::eventFilter(QObject* watched, QEvent* event) {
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

void LocalNormalisationWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && !dropped_files(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void LocalNormalisationWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (!running_ && !dropped_files(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void LocalNormalisationWindow::dropEvent(QDropEvent* event) {
    const QStringList files = dropped_files(*event);
    if (running_ || files.isEmpty()) {
        return;
    }
    add_files(files);
    event->acceptProposedAction();
}

bool LocalNormalisationWindow::closing_ends_work() const {
    return running_ && cancel_ && !cancel_->load();
}

void LocalNormalisationWindow::end_work() {
    if (closing_ends_work()) {
        cancel_->store(true);
        log_.warning(tr("The local normalisation was cancelled: its window was closed."));
    }
}

void LocalNormalisationWindow::closeEvent(QCloseEvent* event) {
    event->setAccepted(may_close(*this, *this));
}

const IconCommand& LocalNormalisationWindow::icon_command() const {
    return *find_icon_command("local_normalisation");
}

ProcessIcon LocalNormalisationWindow::icon() const {
    ProcessIcon kept = ProcessIcon::with_defaults(icon_command());
    kept.parameters = form_->parameters();
    kept.fields[reference_field_->objectName()] = reference_file();
    // An open image by its name, looked up again when the icon is opened.
    kept.fields[QStringLiteral("reference_image")] = reference_image_.name();
    kept.fields[suffix_field_->objectName()] = suffix_field_->text();
    // The frames, each used or not, and the output folder, where the window has them.
    if (!frames_.empty()) {
        std::vector<IconListFile>& files = kept.lists[QStringLiteral("frames")];
        for (const Frame& frame : frames_) {
            files.push_back(workspace_->entry(frame.path, frame.used));
        }
    }
    if (!output_folder().isEmpty()) {
        kept.paths[folder_field_->objectName()] = output_folder();
    }
    workspace_->keep(kept);
    return kept;
}

bool LocalNormalisationWindow::load_icon(const ProcessIcon& icon, IconMissing& missing) {
    if (running_ || icon.command != &icon_command()) {
        return false;
    }
    workspace_->restore(icon);
    const auto field = [&](const QString& key, const QString& otherwise) {
        const auto found = icon.fields.find(key);
        return found != icon.fields.end() ? found->second : otherwise;
    };
    // The frames the icon holds take the place of the window's, each used or not as it was,
    // with nothing a run found; so does the output folder. An icon without them (written
    // before icons held the files a window works on, or kept from an empty window) leaves the
    // window's as they are. A frame that is not there is left out, as Add Files leaves it out.
    if (const auto files = present_list_files(icon, "frames", missing)) {
        frames_.clear();
        QSet<QString> known;
        for (const IconListFile& file : *files) {
            const QString path = file.image ? workspace_->remember(file.path)
                                            : QDir::cleanPath(QFileInfo(file.path).absoluteFilePath());
            if (!known.contains(path)) {
                known.insert(path);
                frames_.push_back(Frame{path, file.used, std::nullopt, false});
            }
        }
        result_message_.clear();
    }
    if (const auto folder = icon_path(icon, "output_folder", missing)) {
        set_output_folder(folder->trimmed());
    }
    {
        const QSignalBlocker form_blocker(form_);
        const QSignalBlocker reference_blocker(reference_field_);
        const QSignalBlocker suffix_blocker(suffix_field_);
        form_->set_parameters(icon.parameters);
        form_->unfold_changed_sections();
        const QString reference = field(reference_field_->objectName(), QString());
        const QString image = field(QStringLiteral("reference_image"), QString()).trimmed();
        reference_image_ = OpenImageChoice();
        show_reference();
        reference_field_->setText(QDir::toNativeSeparators(reference));
        suffix_field_->setText(field(suffix_field_->objectName(), standard_suffix));
        if (!image.isEmpty()) {
            // The open image of that name; one that is not open stays named in the field.
            reference_image_ = OpenImageChoice(image);
            reference_image_.refresh(open_sessions_);
            show_reference();
            if (reference_image_.session() == nullptr) {
                missing.fields << tr("Reference file: %1").arg(reference_image_.field_text());
            }
        } else if (!reference.trimmed().isEmpty() && !QFileInfo(reference).isFile()) {
            // A reference that is not there stays in its field, where the problem names it.
            missing.fields << tr("Reference file: %1").arg(QDir::toNativeSeparators(reference));
        }
    }
    store_options();
    fill_table();
    update_state();
    return true;
}

void LocalNormalisationWindow::restore_options() {
    if (store_ == nullptr) {
        return;
    }
    const QVariantMap kept = store_->value(options_key).toMap();
    std::map<QString, QString> texts;
    for (auto entry = kept.cbegin(); entry != kept.cend(); ++entry) {
        texts[entry.key()] = entry.value().toString();
    }
    // A value the declaration refuses stays at its default; the others are taken.
    ParameterSet parameters(local_normalisation_declaration());
    preprocessing::apply_option_texts(texts, parameters);
    form_->set_parameters(parameters);
    reference_field_->setText(store_->value(reference_key).toString());
    suffix_field_->setText(store_->value(suffix_key, standard_suffix).toString());
}

void LocalNormalisationWindow::store_options() const {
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
    // An open image is no file: the settings keep none for it.
    store_->setValue(reference_key, QDir::toNativeSeparators(reference_file()));
    store_->setValue(suffix_key, suffix_field_->text());
    if (folder_field_ != nullptr) {
        store_->setValue(folder_key, folder_field_->text());
    }
}

void LocalNormalisationWindow::show_explanation(const QString& text) {
    explanation_->set_text(text);
}

void LocalNormalisationWindow::show_message(const QString& text, bool problem) {
    QPalette palette = message_label_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_label_->setPalette(palette);
    message_label_->setText(text);
}

} // namespace starbench::app
