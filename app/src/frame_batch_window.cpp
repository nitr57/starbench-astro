// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_batch_window.h"

#include "background.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "file_targets.h"
#include "form_layout.h"
#include "frame_review_link.h"
#include "list_rows.h"
#include "image_session.h"

#include "help_tip.h"
#include "log.h"
#include "option_texts.h"
#include "parameter_form.h"
#include "preprocessing_frames.h"
#include "process_help.h"
#include "process_icon_handle.h"
#include "small_widgets.h"
#include "style.h"
#include <QMenu>

#include <QApplication>
#include <QClipboard>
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
#include <utility>

namespace starbench::app {

namespace {

constexpr const char* help_property = "starbench_help";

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

QString from_path(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

} // namespace

namespace frame_batch {

QStringList texts(const std::vector<std::string>& lines) {
    QStringList result;
    for (const std::string& line : lines) {
        result << to_qstring(line);
    }
    return result;
}

} // namespace frame_batch

FrameBatchWindow::FrameBatchWindow(const IconCommand& command, QThreadPool& pool, Log& log,
                                   QSettings* store, QWidget* parent)
    : QWidget(parent), command_(command), pool_(pool), log_(log), store_(store) {}

FrameBatchWindow::~FrameBatchWindow() {
    // The work, which owns its data, ends at its next check of the flag.
    if (cancel_) {
        cancel_->store(true);
    }
}

void FrameBatchWindow::build(Texts texts) {
    texts_ = std::move(texts);
    const QString label = command_.label();
    setWindowTitle(label);
    setObjectName(QString::fromLatin1(command_.identifier.data(),
                                      static_cast<qsizetype>(command_.identifier.size())));
    setAcceptDrops(true);

    // The frames at the left, with their buttons above them.
    add_files_button_ = new QPushButton(tr("Add Files..."), this);
    add_files_button_->setObjectName(QStringLiteral("add_files"));
    add_folder_button_ = new QPushButton(tr("Add Folder..."), this);
    add_folder_button_->setObjectName(QStringLiteral("add_folder"));
    browse_files_button_ = make_browse_button(
        this, store_, objectName(), label, [this](const QStringList& paths) { add_files(paths); });
    remove_button_ = new QPushButton(tr("Remove"), this);
    remove_button_->setObjectName(QStringLiteral("remove"));
    set_button_look(*remove_button_, ButtonLook::quiet);
    clear_button_ = new QPushButton(tr("Clear"), this);
    clear_button_->setObjectName(QStringLiteral("clear"));
    set_button_look(*clear_button_, ButtonLook::quiet);
    count_label_ = new QLabel(this);
    count_label_->setObjectName(QStringLiteral("frame_count"));
    auto* buttons = new_row();
    buttons->addWidget(add_files_button_);
    buttons->addWidget(add_folder_button_);
    buttons->addWidget(browse_files_button_);
    buttons->addWidget(remove_button_);
    buttons->addWidget(clear_button_);
    // Frame Review on the frames of the list; its rejected frames are removed from it.
    review_buttons_ = new FrameReviewButtons(review_hooks::removing(
                                                 label, frames_, [this] { fill_table(); },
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
    table_->setHorizontalHeaderLabels({tr("Frame"), tr("Status"), tr("Result"), tr("Details")});
    table_->verticalHeader()->hide();
    use_list_rows(*table_, {details_column});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(false);
    table_->setTextElideMode(Qt::ElideMiddle);
    table_->horizontalHeader()->setStretchLastSection(true);
    const int character = table_->fontMetrics().averageCharWidth();
    const std::initializer_list<int> widths{28, 12, 28, 30};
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
    connect(workspace_, &FrameWorkspace::changed, this, &FrameBatchWindow::update_state);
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
                frames_.push_back(Frame{path, std::nullopt});
            }
        }
        fill_table();
    });
    frames_column->addWidget(table_, 1);

    // The options at the right: the source files first, then the parameters, the suffix among
    // them.
    form_ = new ParameterForm(command_.declaration(), this);
    form_->setObjectName(QStringLiteral("options"));
    for (const IconField& field : command_.fields) {
        if (field.image) {
            continue;
        }
        const QString key = QString::fromLatin1(field.key);
        auto* edit = new QLineEdit(this);
        edit->setObjectName(key);
        edit->setMaxLength(static_cast<int>(field.max_length));
        edit->setText(QString::fromUtf8(field.standard));
        fields_[key] = edit;
        const QString help =
            texts_.field_help.count(key) > 0 ? texts_.field_help.at(key) : QString();
        watch_for_help(edit, help);
        if (!field.file) {
            form_->add_row(command_.field_label(field), edit);
            continue;
        }
        edit->setPlaceholderText(tr("none"));
        auto* row = new QWidget(this);
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(form_layout::row_spacing);
        auto* choose = new QPushButton(tr("Choose..."), row);
        choose->setObjectName(key + QStringLiteral("_choose"));
        auto* clear = new QPushButton(tr("Clear"), row);
        clear->setObjectName(key + QStringLiteral("_clear"));
        set_button_look(*clear, ButtonLook::quiet);
        row_layout->addWidget(edit, 1);
        row_layout->addWidget(choose);
        if (command_.find_field(key + QStringLiteral("_image"))) {
            auto* open = new QPushButton(tr("Open images"), row);
            auto* menu = new QMenu(open);
            open->setMenu(menu);
            row_layout->addWidget(open);
            field_buttons_.push_back(open);
            connect(menu, &QMenu::aboutToShow, this, [this, key, menu] {
                menu->clear();
                if (workspace_->sessions) {
                    for (auto* session : workspace_->sessions()) {
                        if (session) {
                            const QString name = session->name();
                            menu->addAction(name, this, [this, key, name] {
                                image_fields_[key] = workspace_->remember(name);
                                show_source(key);
                                update_state();
                            });
                        }
                    }
                }
                if (menu->isEmpty()) {
                    menu->addAction(tr("No open images"))->setEnabled(false);
                }
            });
        }
        row_layout->addWidget(clear);
        field_buttons_.push_back(choose);
        field_buttons_.push_back(clear);
        watch_for_help(choose, help);
        watch_for_help(clear, help);
        connect(choose, &QPushButton::clicked, this, [this, key] { choose_field_file(key); });
        connect(clear, &QPushButton::clicked, this, [this, key] { set_field(key, {}); });
        form_->add_row(command_.field_label(field), row);
    }
    form_->allow_scrolling();
    // Before the changes are followed: the kept options are not kept again.
    restore();

    auto* body = new_row();
    body->addLayout(frames_column, 1);
    body->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    body->addWidget(form_);

    // One place of fixed height for what keeps the run from starting and what a run did.
    message_label_ = new SteadyText(this);
    message_label_->setObjectName(QStringLiteral("message"));
    message_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    message_label_->set_least_lines(2);

    // The command row: Keep as Icon and Copy Report at the left, the output folder, Apply to
    // Active Image, and the primary button at the right, whose place the progress and Cancel
    // take while a run goes on.
    keep_button_ = new ProcessIconHandle([this] { return icon(); }, this);
    keep_button_->set_texts(
        tr("Keeps these settings as an icon on the workspace that opens this window with them "
           "again."),
        ProcessIconHandle::Drops::files);
    connect(keep_button_, &QToolButton::clicked, this, &FrameBatchWindow::keep_as_icon_requested);
    copy_button_ = new QPushButton(tr("Copy Report"), this);
    copy_button_->setObjectName(QStringLiteral("copy_report"));
    set_button_look(*copy_button_, ButtonLook::quiet);
    auto* folder_label = new QLabel(tr("Output folder"), this);
    folder_field_ = new QLineEdit(this);
    folder_field_->setObjectName(QStringLiteral("output_folder"));
    folder_field_->setPlaceholderText(tr("Folder for the results"));
    folder_label->setBuddy(folder_field_);
    browse_button_ = new QPushButton(tr("Choose..."), this);
    browse_button_->setObjectName(QStringLiteral("choose_output_folder"));
    apply_button_ = new QPushButton(tr("Apply to Active Image"), this);
    apply_button_->setObjectName(QStringLiteral("apply_to_active_image"));
    run_button_ = new QPushButton(texts_.run, this);
    run_button_->setObjectName(QStringLiteral("run"));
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
    command_row->addWidget(copy_button_);
    command_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    command_row->addWidget(folder_label);
    command_row->addWidget(folder_field_, 2);
    command_row->addWidget(browse_button_);
    command_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    command_row->addWidget(progress_, 2, Qt::AlignVCenter);
    command_row->addWidget(cancel_button_);
    command_row->addWidget(apply_button_);
    command_row->addWidget(run_button_);
    const int row_height =
        std::max(run_button_->sizeHint().height(), keep_button_->sizeHint().height());
    for (QWidget* part :
         std::initializer_list<QWidget*>{keep_button_, copy_button_, browse_button_, apply_button_,
                                         run_button_, cancel_button_}) {
        part->setFixedHeight(row_height);
    }

    // What the window does, where the pointer rests on nothing that explains itself.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));
    explanation_->set_fallback(to_qstring(command_.declaration().summary));

    // Where the method comes from, at the top, as in the process windows (process_help.h).
    credit_line_ = make_credit_line(command_.declaration().credits, this);

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    if (credit_line_ != nullptr) {
        layout->addWidget(credit_line_);
        layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    }
    layout->addLayout(body, 1);
    layout->addWidget(message_label_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addLayout(command_row);

    connect(add_files_button_, &QPushButton::clicked, this, &FrameBatchWindow::choose_files);
    connect(add_folder_button_, &QPushButton::clicked, this,
            &FrameBatchWindow::choose_folder_to_add);
    connect(remove_button_, &QPushButton::clicked, this,
            [this] { remove_frames(selected_rows()); });
    connect(clear_button_, &QPushButton::clicked, this, &FrameBatchWindow::clear_frames);
    connect(table_, &QTableWidget::itemSelectionChanged, this, &FrameBatchWindow::update_state);
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int /*column*/) {
        if (row < 0 || row >= static_cast<int>(frames_.size())) {
            return;
        }
        const auto& outcome = frames_[static_cast<std::size_t>(row)].outcome;
        if (outcome && outcome->status == FrameOutcome::Status::done) {
            QStringList files;
            for (const auto& output : outcome->outputs) {
                files << from_path(output);
            }
            emit open_requested(files);
        }
    });
    for (const auto& [key, edit] : fields_) {
        connect(edit, &QLineEdit::textChanged, this, [this] {
            store();
            update_state();
        });
    }
    connect(folder_field_, &QLineEdit::textChanged, this, &FrameBatchWindow::update_state);
    connect(browse_button_, &QPushButton::clicked, this, &FrameBatchWindow::choose_output_folder);
    connect(form_, &ParameterForm::changed, this, [this] {
        store();
        update_state();
    });
    connect(form_, &ParameterForm::help_requested, this, &FrameBatchWindow::show_explanation);
    connect(run_button_, &QPushButton::clicked, this, [this] { run(); });
    connect(apply_button_, &QPushButton::clicked, this, [this] {
        const std::optional<FrameBatchSource> source =
            active_source_ ? active_source_() : std::nullopt;
        if (!source) {
            show_message(tr("There is no image to work on: open one first."), true);
            return;
        }
        apply_to_image(*source);
    });
    connect(cancel_button_, &QPushButton::clicked, this, &FrameBatchWindow::cancel);
    connect(copy_button_, &QPushButton::clicked, this,
            [this] { QApplication::clipboard()->setText(report_text()); });

    const QString files_help =
        tr("Add Files: adds frames to the list. Frames and folders can also be dropped on the "
           "window.");
    const QString folder_help =
        tr("Add Folder: adds the image files of a folder and its subfolders; several folders can "
           "be chosen at once.");
    const QString remove_help = tr("Remove: takes the selected frames off the list.");
    const QString clear_help = tr("Clear: takes every frame off the list.");
    const QString table_help =
        tr("The frames: after a run each shows its status, its results and what was found; the "
           "tooltip of a failed frame says why. A double-click opens the results of a frame.");
    const QString output_help =
        tr("Output folder: where the results are written, each named after its frame with the "
           "suffix; made if it does not exist.");
    const QString cancel_help =
        tr("Cancel: stops the run; results finished by then stay, none is left half written.");
    const QString copy_help =
        tr("Copy Report: puts the report of the last run, with every frame, on the clipboard.");
    const QString keep_help =
        tr("Keep as Icon: keeps the options, the fields, the frames and the output folder as "
           "an icon on the workspace; a double-click on the icon opens this window with them "
           "again.") +
        QLatin1Char(' ') + ProcessIconHandle::drag_text(ProcessIconHandle::Drops::files);
    watch_for_help(add_files_button_, files_help);
    watch_for_help(add_folder_button_, folder_help);
    watch_for_help(browse_files_button_,
                   tr("Browse...: opens the File Browser with this window as its target, to "
                      "choose frames by what their headers say."));
    watch_for_help(remove_button_, remove_help);
    watch_for_help(clear_button_, clear_help);
    watch_for_help(table_, table_help);
    watch_for_help(folder_field_, output_help);
    watch_for_help(browse_button_, output_help);
    watch_for_help(run_button_, texts_.run_help);
    watch_for_help(apply_button_, texts_.apply_help);
    watch_for_help(cancel_button_, cancel_help);
    watch_for_help(copy_button_, copy_help);
    watch_for_help(keep_button_, keep_help);
    const QString credit_help = credit_help_text(line_credits(command_.declaration().credits));
    if (credit_line_ != nullptr) {
        watch_for_help(credit_line_, credit_help);
    }
    show_explanation(QString());
    fill_table();
}

void FrameBatchWindow::set_open_sessions(OpenSessions sessions) {
    workspace_->sessions = std::move(sessions);
    open_images_changed();
}

void FrameBatchWindow::open_images_changed() {
    if (!running_) {
        workspace_->refresh();
        for (const auto& entry : image_fields_) {
            show_source(entry.first);
        }
        fill_table();
    }
}

int FrameBatchWindow::add_files(const QStringList& paths) {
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
        frames_.push_back(Frame{path, std::nullopt});
        ++added;
    }
    if (added > 0) {
        result_message_.clear();
    }
    fill_table();
    return added;
}

void FrameBatchWindow::remove_frames(std::vector<int> rows) {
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

void FrameBatchWindow::clear_frames() {
    if (running_) {
        return;
    }
    frames_.clear();
    fill_table();
}

QStringList FrameBatchWindow::frames() const {
    QStringList paths;
    for (const Frame& frame : frames_) {
        paths << workspace_->entry(frame.path).path;
    }
    return paths;
}

QString FrameBatchWindow::output_folder() const { return folder_field_->text().trimmed(); }

void FrameBatchWindow::set_output_folder(const QString& folder) {
    folder_field_->setText(QDir::toNativeSeparators(folder));
}

QLineEdit* FrameBatchWindow::field_edit(const QString& key) const {
    const auto found = fields_.find(key);
    return found != fields_.end() ? found->second : nullptr;
}

QString FrameBatchWindow::field(const QString& key) const {
    const QLineEdit* edit = field_edit(key);
    return edit != nullptr ? edit->text() : QString();
}

void FrameBatchWindow::set_field(const QString& key, const QString& text) {
    if (QLineEdit* edit = field_edit(key)) {
        image_fields_.erase(key);
        edit->setReadOnly(false);
        edit->setText(text);
    }
}

ParameterSet FrameBatchWindow::parameters() const { return form_->parameters(); }

void FrameBatchWindow::show_source(const QString& key) {
    auto* edit = field_edit(key);
    const QSignalBlocker blocker(edit);
    edit->setReadOnly(true);
    edit->setText(workspace_->label(image_fields_.at(key)));
}

void FrameBatchWindow::capture_sources(FrameIO& io) const {
    for (const auto& entry : image_fields_) {
        const auto* image = workspace_->choice(entry.second);
        io.images.emplace(to_path(entry.second), frame_snapshot(*image->session()));
    }
}

std::optional<std::filesystem::path> FrameBatchWindow::file_field(const QString& key) const {
    if (auto it = image_fields_.find(key); it != image_fields_.end()) {
        return to_path(it->second);
    }
    const QString text = field(key).trimmed();
    if (text.isEmpty()) {
        return std::nullopt;
    }
    return to_path(text);
}

QString FrameBatchWindow::problem() const {
    for (const IconField& field : command_.fields) {
        if (field.image) {
            continue;
        }
        const QString key = QString::fromLatin1(field.key);
        if (auto it = image_fields_.find(key); it != image_fields_.end()) {
            if (const auto why = workspace_->problem(it->second); !why.isEmpty()) {
                return why;
            }
            continue;
        }
        const QString text = this->field(key).trimmed();
        if (field.file && !text.isEmpty() && !QFileInfo(text).isFile()) {
            return tr("%1: there is no file %2.")
                .arg(command_.field_label(field), QDir::toNativeSeparators(text));
        }
        if (!field.file && text.isEmpty()) {
            return tr("%1 must not be empty.").arg(command_.field_label(field));
        }
    }
    if (QString found = command_problem(); !found.isEmpty()) {
        return found;
    }
    if (const QStringList problems = form_->problems(); !problems.isEmpty()) {
        return problems.join(QLatin1Char(' '));
    }
    return {};
}

void FrameBatchWindow::fill_table() {
    const QSignalBlocker blocker(table_);
    table_->setRowCount(static_cast<int>(frames_.size()));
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
        QTableWidgetItem* name = cell(frame_column);
        name->setText(workspace_->label(frame.path));
        name->setToolTip(workspace_->choice(frame.path) ? workspace_->choice(frame.path)->tooltip()
                                                       : QDir::toNativeSeparators(frame.path));
        QString status;
        QString result;
        QString details;
        QString tooltip;
        if (frame.outcome) {
            const FrameOutcome& outcome = *frame.outcome;
            switch (outcome.status) {
            case FrameOutcome::Status::done:
                status = tr("done");
                break;
            case FrameOutcome::Status::failed:
                status = tr("failed");
                break;
            case FrameOutcome::Status::not_started:
                status = tr("not started");
                break;
            }
            QStringList names;
            QStringList paths;
            for (const auto& output : outcome.outputs) {
                names << QFileInfo(from_path(output)).fileName();
                paths << QDir::toNativeSeparators(from_path(output));
            }
            result = names.join(QStringLiteral(", "));
            details =
                outcome.status == FrameOutcome::Status::failed ? outcome.error : outcome.details;
            tooltip = outcome.status == FrameOutcome::Status::failed
                          ? (QStringList{outcome.error} + paths).join(QLatin1Char('\n'))
                          : (paths + outcome.warnings).join(QLatin1Char('\n'));
        }
        cell(status_column)->setText(status);
        cell(result_column)->setText(result);
        cell(details_column)->setText(details);
        for (const int column : {status_column, result_column, details_column}) {
            cell(column)->setToolTip(tooltip);
            cell(column)->setForeground(frame.outcome && frame.outcome->status ==
                                                             FrameOutcome::Status::failed
                                            ? QBrush(problem_colour())
                                            : QBrush());
        }
    }
    count_label_->setText(tr("%n frame(s)", nullptr, static_cast<int>(frames_.size())));
    update_state();
}

void FrameBatchWindow::update_state() {
    workspace_->setEnabled(!running_);
    if (review_buttons_ != nullptr) {
        review_buttons_->setEnabled(!running_ && std::none_of(
            frames_.begin(), frames_.end(), [this](const Frame& f) {
                return workspace_->choice(f.path) != nullptr;
            }));
        review_buttons_->list_changed();
    }
    const bool idle = !running_;
    const QString command_problem_text = idle ? problem() : QString();
    QString run_problem = command_problem_text;
    if (run_problem.isEmpty() && idle) {
        if (frames_.empty()) {
            run_problem = texts_.no_frames;
        } else if (workspace_->files() && output_folder().isEmpty()) {
            run_problem = tr("Choose the output folder for the results.");
        }
    }
    for (const auto& frame : frames_) {
        if (!run_problem.isEmpty() || !idle) {
            break;
        }
        run_problem = workspace_->problem(frame.path);
    }
    const std::vector<int> rows = selected_rows();
    for (QPushButton* button :
         {add_files_button_, add_folder_button_, browse_files_button_, browse_button_}) {
        button->setEnabled(idle);
    }
    for (QPushButton* button : field_buttons_) {
        button->setEnabled(idle);
    }
    for (const auto& [key, edit] : fields_) {
        edit->setEnabled(idle);
    }
    folder_field_->setEnabled(idle && workspace_->files());
    browse_button_->setEnabled(idle && workspace_->files());
    remove_button_->setEnabled(idle && !rows.empty());
    clear_button_->setEnabled(idle && !frames_.empty());
    copy_button_->setEnabled(!report_.isEmpty());
    table_->setEnabled(idle);
    form_->setEnabled(idle);
    keep_button_->setEnabled(idle);
    run_button_->setVisible(idle);
    run_button_->setEnabled(run_problem.isEmpty());
    run_button_->setToolTip(run_problem);
    apply_button_->setVisible(idle);
    apply_button_->setEnabled(command_problem_text.isEmpty());
    apply_button_->setToolTip(command_problem_text);
    progress_->setVisible(running_);
    cancel_button_->setVisible(running_);
    if (idle) {
        if (!run_problem.isEmpty() && result_message_.isEmpty()) {
            show_message(run_problem, !command_problem_text.isEmpty());
        } else if (!command_problem_text.isEmpty()) {
            show_message(command_problem_text, true);
        } else {
            show_message(result_message_, result_problem_);
        }
    }
}

std::vector<int> FrameBatchWindow::selected_rows() const {
    std::vector<int> rows;
    for (const QModelIndex& index : table_->selectionModel()->selectedRows()) {
        rows.push_back(index.row());
    }
    std::sort(rows.begin(), rows.end());
    return rows;
}

void FrameBatchWindow::choose_files() {
    const QStringList files = file_dialogs::open_files(
        this, tr("Add Frames"), remembered_frame_folder(store_, objectName()),
        image_files_filter());
    if (!files.isEmpty()) {
        remember_frame_folder(store_, objectName(), files);
        add_files(files);
    }
}

void FrameBatchWindow::choose_folder_to_add() {
    const QStringList folders = file_dialogs::choose_folders(
        this, tr("Add Folder"), remembered_frame_folder(store_, objectName()));
    if (!folders.isEmpty()) {
        remember_frame_folder(store_, objectName(), folders);
        add_files(folders);
    }
}

void FrameBatchWindow::choose_output_folder() {
    const QString folder = file_dialogs::choose_folder(this, tr("Output Folder"), output_folder());
    if (!folder.isEmpty()) {
        set_output_folder(folder);
    }
}

void FrameBatchWindow::choose_field_file(const QString& key) {
    const IconField* field = command_.find_field(key);
    if (field == nullptr) {
        return;
    }
    const QString file =
        file_dialogs::open_file(this, command_.field_label(*field), this->field(key).trimmed(),
                                image_and_text_files_filter());
    if (!file.isEmpty()) {
        set_field(key, QDir::toNativeSeparators(file));
    }
}

void FrameBatchWindow::start(const QString& started) {
    running_ = true;
    run_time_.start();
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    progress_->setValue(0);
    result_message_.clear();
    show_message(started);
    update_state();
    log_.info(started);
}

void FrameBatchWindow::finish(const QString& message, bool problem) {
    running_ = false;
    result_message_ = message;
    result_problem_ = problem;
    if (problem) {
        log_.warning(message);
    } else {
        log_.info(message);
    }
    fill_table();
    emit run_finished();
}

bool FrameBatchWindow::run() {
    if (running_) {
        return false;
    }
    workspace_->refresh();
    if (frames_.empty() || (workspace_->files() && output_folder().isEmpty()) ||
        !problem().isEmpty() || std::any_of(frames_.begin(), frames_.end(), [this](const Frame& f) {
            return !workspace_->problem(f.path).isEmpty();
        })) {
        result_message_.clear();
        update_state();
        return false;
    }
    store();
    std::vector<std::filesystem::path> paths;
    for (const Frame& frame : frames_) {
        paths.push_back(to_path(frame.path));
    }
    const std::filesystem::path folder = to_path(output_folder());
    FrameIO io = workspace_->begin(paths);
    capture_sources(io);
    BatchWork work = batch_work();
    for (Frame& frame : frames_) {
        frame.outcome.reset();
    }
    report_.clear();
    start(tr("%1: %n frame(s) into %2...", nullptr, static_cast<int>(paths.size()))
              .arg(command_.label(), workspace_->destination(output_folder())));
    fill_table();
    using Result = std::shared_ptr<BatchOutcome>;
    run_in_background<Result>(
        pool_, this,
        [work = std::move(work), paths, folder, io = std::move(io),
         cancel = cancel_](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            return std::make_shared<BatchOutcome>(work(paths, folder, context, io));
        },
        [this](Outcome<Result> outcome) {
            workspace_->finish(std::holds_alternative<Result>(outcome));
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                finish(failure->kind == Failure::Kind::cancelled
                           ? tr("%1 was cancelled. Results finished before stay in the output "
                                "folder; none is left half written.")
                                 .arg(command_.label())
                           : tr("%1 could not run: %2").arg(command_.label(), failure->message),
                       true);
                return;
            }
            const BatchOutcome& done = *std::get<Result>(outcome);
            report_ << done.lines;
            std::size_t failed = 0;
            for (std::size_t i = 0; i < done.frames.size() && i < frames_.size(); ++i) {
                const FrameOutcome& frame = done.frames[i];
                frames_[i].outcome = frame;
                QString line = workspace_->choice(frames_[i].path)
                                   ? workspace_->label(frames_[i].path)
                                   : QDir::toNativeSeparators(frames_[i].path);
                switch (frame.status) {
                case FrameOutcome::Status::done: {
                    QStringList outputs;
                    for (const auto& output : frame.outputs) {
                        outputs << QDir::toNativeSeparators(from_path(output));
                    }
                    line += QStringLiteral(" -> ") + outputs.join(QStringLiteral(", ")) +
                            QStringLiteral(" (") + frame.details + QLatin1Char(')');
                    break;
                }
                case FrameOutcome::Status::failed: {
                    ++failed;
                    line += QStringLiteral(": ") + frame.error;
                    QStringList written;
                    for (const auto& output : frame.outputs) {
                        written << QDir::toNativeSeparators(from_path(output));
                    }
                    if (!written.isEmpty()) {
                        line += QStringLiteral(" (") +
                                tr("written: %1").arg(written.join(QStringLiteral(", "))) +
                                QLatin1Char(')');
                    }
                    break;
                }
                case FrameOutcome::Status::not_started:
                    line += QStringLiteral(": ") + tr("not started");
                    break;
                }
                report_ << line;
                for (const QString& warning : frame.warnings) {
                    report_ << QStringLiteral("  ") + warning;
                }
            }
            for (const QString& warning : done.warnings) {
                report_ << warning;
                log_.warning(warning);
            }
            // The whole run as the user waited for it, reading and writing included.
            const QString summary =
                done.summary + QLatin1Char(' ') +
                tr("It took %1 s.")
                    .arg(
                        QString::number(static_cast<double>(run_time_.elapsed()) / 1000.0, 'f', 1));
            report_ << summary;
            for (const QString& line : report_) {
                log_.info(line);
            }
            progress_->setValue(progress_steps);
            finish(summary, failed > 0);
        },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(fraction * progress_steps));
        });
    return true;
}

bool FrameBatchWindow::apply_to_image(const FrameBatchSource& source) {
    if (running_ || !source.image || !problem().isEmpty()) {
        update_state();
        return false;
    }
    store();
    ImageWork work = image_work();
    start(tr("%1 of %2...").arg(command_.label(), source.name));
    using Result = std::shared_ptr<FrameBatchImage>;
    run_in_background<Result>(
        pool_, this,
        [work = std::move(work), source,
         cancel = cancel_](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            Image image = *source.image;
            if (source.header) {
                image.metadata() = *source.header;
            }
            return std::make_shared<FrameBatchImage>(work(image, source.name, context));
        },
        [this, name = source.name](Outcome<Result> outcome) {
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                finish(
                    failure->kind == Failure::Kind::cancelled
                        ? tr("%1 of %2 was cancelled; nothing was opened.")
                              .arg(command_.label(), name)
                        : tr("%1 of %2 failed: %3").arg(command_.label(), name, failure->message),
                    true);
                return;
            }
            const Result& made = std::get<Result>(outcome);
            progress_->setValue(progress_steps);
            finish(tr("%1 of %2 opened as a new image.").arg(command_.label(), name), false);
            emit image_made(made);
        },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(fraction * progress_steps));
        });
    return true;
}

void FrameBatchWindow::cancel() {
    if (running_ && cancel_) {
        cancel_->store(true);
        show_message(tr("Cancelling: %1 stops as soon as it can.").arg(command_.label()));
    }
}

void FrameBatchWindow::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool FrameBatchWindow::eventFilter(QObject* watched, QEvent* event) {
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

void FrameBatchWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && !dropped_files(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void FrameBatchWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (!running_ && !dropped_files(*event).isEmpty()) {
        event->acceptProposedAction();
    }
}

void FrameBatchWindow::dropEvent(QDropEvent* event) {
    const QStringList files = dropped_files(*event);
    if (running_ || files.isEmpty()) {
        return;
    }
    add_files(files);
    event->acceptProposedAction();
}

bool FrameBatchWindow::closing_ends_work() const { return running_ && cancel_ && !cancel_->load(); }

void FrameBatchWindow::end_work() {
    if (closing_ends_work()) {
        cancel_->store(true);
        log_.warning(tr("%1 was cancelled: its window was closed.").arg(command_.label()));
    }
}

void FrameBatchWindow::closeEvent(QCloseEvent* event) {
    event->setAccepted(may_close(*this, *this));
}

ProcessIcon FrameBatchWindow::icon() const {
    ProcessIcon kept = ProcessIcon::with_defaults(icon_command());
    kept.parameters = form_->parameters();
    for (const auto& [key, edit] : fields_) {
        if (auto it = image_fields_.find(key); it != image_fields_.end()) {
            kept.fields[key + QStringLiteral("_image")] = workspace_->choice(it->second)->name();
        } else {
            kept.fields[key] = edit->text();
        }
    }
    // The frames and the output folder, where the window has them.
    if (!frames_.empty()) {
        std::vector<IconListFile>& files = kept.lists[QStringLiteral("frames")];
        for (const Frame& frame : frames_) {
            files.push_back(workspace_->entry(frame.path));
        }
    }
    if (!output_folder().isEmpty()) {
        kept.paths[folder_field_->objectName()] = QDir::fromNativeSeparators(output_folder());
    }
    workspace_->keep(kept);
    return kept;
}

bool FrameBatchWindow::load_icon(const ProcessIcon& icon, IconMissing& missing) {
    if (running_ || icon.command != &icon_command()) {
        return false;
    }
    workspace_->restore(icon);
    // The frames and the output folder the icon holds take the place of the window's, with
    // no outcome of a run; an icon without them (written before icons held the files a window
    // works on, or kept from an empty window) leaves the window's as they are. A frame that is
    // not there is left out, as Add Files leaves it out.
    if (const auto files = present_list_files(icon, "frames", missing)) {
        frames_.clear();
        QSet<QString> known;
        for (const IconListFile& file : *files) {
            const QString path = file.image ? workspace_->remember(file.path)
                                            : QDir::cleanPath(QFileInfo(file.path).absoluteFilePath());
            if (!known.contains(path)) {
                known.insert(path);
                frames_.push_back(Frame{path, std::nullopt});
            }
        }
        result_message_.clear();
    }
    if (const auto folder = icon_path(icon, "output_folder", missing)) {
        set_output_folder(folder->trimmed());
    }
    {
        const QSignalBlocker form_blocker(form_);
        form_->set_parameters(icon.parameters);
        form_->unfold_changed_sections();
    }
    for (const IconField& field : command_.fields) {
        if (field.image) {
            continue;
        }
        const QString key = QString::fromLatin1(field.key);
        const auto found = icon.fields.find(key);
        const QString text =
            found != icon.fields.end() ? found->second : QString::fromUtf8(field.standard);
        QLineEdit* edit = field_edit(key);
        const QSignalBlocker blocker(edit);
        const auto image = icon.fields.find(key + QStringLiteral("_image"));
        if (field.file && image != icon.fields.end() && !image->second.isEmpty()) {
            image_fields_[key] = workspace_->remember(image->second);
            show_source(key);
            if (!workspace_->choice(image_fields_.at(key))->session()) {
                missing.fields << edit->text();
            }
            continue;
        }
        set_field(key, text);
        // A file that is not there stays in its field, where the problem line names it.
        if (field.file && !text.trimmed().isEmpty() && !QFileInfo(text.trimmed()).isFile()) {
            missing.fields << tr("%1: %2").arg(command_.field_label(field),
                                               QDir::toNativeSeparators(text.trimmed()));
        }
    }
    store();
    fill_table();
    update_state();
    return true;
}

QString FrameBatchWindow::settings_key(const char* name) const {
    return QString::fromLatin1(command_.identifier.data(),
                               static_cast<qsizetype>(command_.identifier.size())) +
           QLatin1Char('/') + QLatin1String(name);
}

void FrameBatchWindow::restore() {
    if (store_ == nullptr) {
        return;
    }
    const QVariantMap kept = store_->value(settings_key("options")).toMap();
    std::map<QString, QString> texts;
    for (auto entry = kept.cbegin(); entry != kept.cend(); ++entry) {
        texts[entry.key()] = entry.value().toString();
    }
    // A value the declaration refuses stays at its default; the others are taken.
    ParameterSet parameters(command_.declaration());
    preprocessing::apply_option_texts(texts, parameters);
    form_->set_parameters(parameters);
    const QVariantMap fields = store_->value(settings_key("fields")).toMap();
    for (const auto& [key, edit] : fields_) {
        if (fields.contains(key)) {
            edit->setText(fields.value(key).toString());
        }
    }
}

void FrameBatchWindow::store() const {
    if (store_ == nullptr) {
        return;
    }
    std::map<QString, QString> texts;
    preprocessing::add_option_texts(form_->parameters(), texts);
    QVariantMap kept;
    for (const auto& [identifier, text] : texts) {
        kept.insert(identifier, text);
    }
    store_->setValue(settings_key("options"), kept);
    QVariantMap fields;
    for (const auto& [key, edit] : fields_) {
        fields.insert(key, image_fields_.contains(key) ? QString() : edit->text());
    }
    store_->setValue(settings_key("fields"), fields);
}

void FrameBatchWindow::show_explanation(const QString& text) { explanation_->set_text(text); }

void FrameBatchWindow::show_message(const QString& text, bool problem) {
    QPalette palette = message_label_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_label_->setPalette(palette);
    message_label_->setText(text);
}

} // namespace starbench::app
