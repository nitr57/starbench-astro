// SPDX-License-Identifier: GPL-3.0-or-later

// The pages of the Preprocessing window (pipeline_window.h): building them and showing the
// arrangement and the plan on them.

#include "pipeline_window.h"

#include "command_icons.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "file_targets.h"
#include "form_layout.h"
#include "frame_review_link.h"
#include "icons.h"
#include "list_rows.h"
#include "parameter_form.h"
#include "pipeline_texts.h"
#include "process_icon_handle.h"
#include "scoped_parameter_form.h"
#include "section_title.h"
#include "small_widgets.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>

namespace starbench::app {

namespace pre = ::starbench::preprocessing;

namespace {

// The data of the rows of the trees.
constexpr int path_role = Qt::UserRole;
constexpr int kind_role = Qt::UserRole + 1;
constexpr int group_role = Qt::UserRole + 2;
constexpr int scope_kind_role = Qt::UserRole + 3;
constexpr int scope_key_role = Qt::UserRole + 4;
constexpr int step_role = Qt::UserRole + 5;
constexpr int finding_role = Qt::UserRole + 6;

QString text_of(const std::string& text) { return QString::fromStdString(text); }

QString path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

QString number_text(double value) { return QLocale::c().toString(value, 'g', 6); }

QString seconds_text(double seconds) {
    return PipelineWindow::tr("%1 s").arg(number_text(seconds));
}

QString degrees_text(double degrees) {
    return PipelineWindow::tr("%1 °C").arg(QLocale::c().toString(degrees, 'f', 1));
}

/// A duration of a step: "12 s", "3 min 5 s", "1 h 2 min 5 s".
QString duration_text(double seconds) {
    const auto whole = static_cast<long long>(std::lround(seconds));
    if (whole < 60) {
        return PipelineWindow::tr("%1 s").arg(whole);
    }
    if (whole < 3600) {
        return PipelineWindow::tr("%1 min %2 s").arg(whole / 60).arg(whole % 60);
    }
    return PipelineWindow::tr("%1 h %2 min %3 s")
        .arg(whole / 3600)
        .arg(whole % 3600 / 60)
        .arg(whole % 60);
}

} // namespace

QString PipelineWindow::run_time_text(double seconds) { return duration_text(seconds); }

namespace {

QHBoxLayout* new_row() {
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    return row;
}

QTreeWidget* new_tree(QWidget* parent, const QString& name, const QStringList& headers) {
    auto* tree = new QTreeWidget(parent);
    tree->setObjectName(name);
    tree->setColumnCount(static_cast<int>(headers.size()));
    tree->setHeaderLabels(headers);
    tree->setUniformRowHeights(true);
    tree->setAlternatingRowColors(false);
    tree->setWordWrap(false);
    tree->setTextElideMode(Qt::ElideMiddle);
    tree->header()->setStretchLastSection(true);
    tree->header()->setSectionsMovable(false);
    use_list_rows(*tree);
    return tree;
}

std::vector<pre::Scope> scopes_of(const QTreeWidgetItem& item) {
    if (!item.data(0, scope_kind_role).isValid()) {
        return {};
    }
    return {pre::Scope{static_cast<pre::ScopeKind>(item.data(0, scope_kind_role).toInt()),
                       item.data(0, scope_key_role).toString().toStdString()}};
}

void set_scope_data(QTreeWidgetItem& item, const pre::Scope& scope) {
    item.setData(0, scope_kind_role, static_cast<int>(scope.kind));
    item.setData(0, scope_key_role, text_of(scope.key));
}

/// Whether the process can be off for one of its groups, targets or stacks.
bool switchable_per_scope(pre::ProcessId process) {
    switch (process) {
    case pre::ProcessId::debayer:
    case pre::ProcessId::local_normalisation:
    case pre::ProcessId::drizzle_integration:
    case pre::ProcessId::combine_channels:
    case pre::ProcessId::plate_solve:
        return true;
    default:
        return false;
    }
}

} // namespace

// The rail.

PipelineWindow::Page PipelineWindow::page_of_place(const pre::Place& place) const {
    switch (place.kind) {
    case pre::PlaceKind::frames:
        return Page::frames;
    case pre::PlaceKind::run:
        return Page::run;
    case pre::PlaceKind::masters:
        for (const pre::Group& group : plan_.groups) {
            if (group.key == place.scope.key && group.kind == pre::FrameKind::light) {
                return Page::calibration;
            }
        }
        return place.scope.kind == pre::ScopeKind::all ? Page::calibration : Page::masters;
    case pre::PlaceKind::process:
        break;
    }
    if (!place.process) {
        return Page::check;
    }
    const auto& shown = pipeline::shown_processes();
    const auto found = std::find(shown.begin(), shown.end(), *place.process);
    return static_cast<Page>(1 + (found - shown.begin()));
}

void PipelineWindow::refresh_rail() {
    refreshing_ = true;
    std::map<Page, QStringList> said;
    int problems = 0;
    int warnings = 0;
    for (const pre::Finding& finding : findings()) {
        if (finding.severity == pre::Severity::note) {
            continue;
        }
        (finding.severity == pre::Severity::problem ? problems : warnings) += 1;
        said[page_of_place(finding.place)] << pipeline::finding_text(finding);
    }
    for (const auto& [page, item] : rail_items_) {
        QString state;
        switch (page) {
        case Page::frames:
            state = reading() ? tr("reading")
                              : tr("%n frame(s)", nullptr, static_cast<int>(frames_.size()));
            break;
        case Page::masters: {
            int masters = 0;
            for (const pre::Group& group : plan_.groups) {
                masters += group.readable && group.kind && *group.kind != pre::FrameKind::light;
            }
            state = masters > 0 ? tr("%n master(s)", nullptr, masters) : QString();
            break;
        }
        case Page::calibration: {
            int lights = 0;
            for (const pre::Group& group : plan_.groups) {
                lights += group.readable && group.kind == pre::FrameKind::light;
            }
            state = lights > 0 ? tr("%n group(s)", nullptr, lights) : QString();
            break;
        }
        case Page::check:
            state = problems > 0   ? tr("%n problem(s)", nullptr, problems)
                    : warnings > 0 ? tr("%n warning(s)", nullptr, warnings)
                                   : QString();
            break;
        case Page::run:
            if (!running_ && !waiting_stacks().empty()) {
                state = pipeline::state_name(pre::StepState::waiting);
            } else if (running_) {
                std::size_t at = 0;
                for (std::size_t i = 0; i < reports_.size(); ++i) {
                    if (reports_[i].state != pre::StepState::waiting) {
                        at = i + 1;
                    }
                }
                state = tr("running %1 of %2").arg(at).arg(reports_.size());
            } else if (run_shown_ && !reports_.empty()) {
                state = run_cancelled_ ? pipeline::state_name(pre::StepState::cancelled)
                                       : pipeline::state_name(pre::StepState::done);
            }
            break;
        default:
            if (const auto process = std::optional<pre::ProcessId>(
                    pipeline::shown_processes()[static_cast<std::size_t>(page) - 1])) {
                const pre::ProcessSettings& settings = arrangement_.settings.of(*process);
                if ((item->flags() & Qt::ItemIsUserCheckable) != 0) {
                    item->setCheckState(0, settings.on ? Qt::Checked : Qt::Unchecked);
                }
                if (!settings.on) {
                    state = tr("off");
                } else if (*process == pre::ProcessId::frame_review && !waiting_stacks().empty()) {
                    // The run waits for the review before integrating.
                    state = pipeline::state_name(pre::StepState::waiting);
                } else if (!settings.own.empty()) {
                    state = tr("%n own", nullptr, static_cast<int>(settings.own.size()));
                } else if (*process == pre::ProcessId::debayer) {
                    // Debayer acts on the groups of a colour camera only.
                    int colour = 0;
                    for (const pre::Group& group : plan_.groups) {
                        colour += group.readable && group.kind == pre::FrameKind::light &&
                                  (!group.facts.cfa_pattern.empty() ||
                                   !group.facts.unknown_cfa_pattern.empty());
                    }
                    state = colour > 0        ? tr("%n group(s)", nullptr, colour)
                            : frames_.empty() ? QString()
                                              : tr("no colour frames");
                } else if (const auto count = static_cast<int>(scope_choices(*process).size());
                           count > 0) {
                    switch (pre::scope_kinds_of(*process).back()) {
                    case pre::ScopeKind::stack:
                        state = tr("%n stack(s)", nullptr, count);
                        break;
                    case pre::ScopeKind::target:
                        state = tr("%n target(s)", nullptr, count);
                        break;
                    default:
                        state = tr("%n group(s)", nullptr, count);
                        break;
                    }
                }
            }
            break;
        }
        item->setText(1, state);
        const auto found = said.find(page);
        item->setIcon(0, found != said.end() ? line_icon(Icon::warning) : QIcon());
        item->setToolTip(0,
                         found != said.end() ? found->second.join(QLatin1Char('\n')) : QString());
        item->setToolTip(1, item->toolTip(0));
    }
    refreshing_ = false;
}

// Frames.

void PipelineWindow::build_frames_page() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("frames_page"));
    frames_page_.page = page;
    page_widgets_[Page::frames] = page;

    auto* add_files_button = new QPushButton(tr("Add Files..."), page);
    add_files_button->setObjectName(QStringLiteral("add_files"));
    auto* add_folder_button = new QPushButton(tr("Add Folder..."), page);
    add_folder_button->setObjectName(QStringLiteral("add_folder"));
    QPushButton* browse_button =
        make_browse_button(this, store_, QStringLiteral("preprocessing"), tr("Preprocessing"),
                           [this](const QStringList& paths) { add_files(paths); });
    auto* remove_button = new QPushButton(tr("Remove"), page);
    remove_button->setObjectName(QStringLiteral("remove"));
    set_button_look(*remove_button, ButtonLook::quiet);
    frames_page_.clear = new QPushButton(tr("Clear"), page);
    frames_page_.clear->setObjectName(QStringLiteral("clear"));
    set_button_look(*frames_page_.clear, ButtonLook::quiet);
    {
        FrameReviewButtons::Hooks hooks;
        hooks.name = tr("Preprocessing");
        hooks.frames = [this] {
            QStringList lights;
            for (const pre::Frame& frame : frames_) {
                if (frame.kind() == pre::FrameKind::light) {
                    lights << text_of(frame.path);
                }
            }
            return lights;
        };
        hooks.leave_out = [this](const QStringList& rejected) {
            QStringList gone;
            for (const pre::Frame& frame : frames_) {
                if (frame.kind() == pre::FrameKind::light &&
                    rejected.contains(text_of(frame.path))) {
                    gone << text_of(frame.path);
                }
            }
            remove_frames(gone);
            return static_cast<int>(gone.size());
        };
        hooks.state = [this] {
            QString state;
            for (const pre::ArrangedFrame& frame : arrangement_.frames) {
                state += text_of(frame.path) + QLatin1Char('\n');
            }
            return state;
        };
        hooks.keep = [this]() -> std::function<void()> {
            // The frames the review removes come back; every other change stays.
            return [this, before = arrangement_.frames] { restore_frames(before); };
        };
        hooks.message = [this](const QString& text) { show_message(text); };
        frames_page_.review = new FrameReviewButtons(std::move(hooks), page);
    }
    // What adds frames stands above the list; the count, Remove and Clear below it, so that the row
    // above does not set the window's width (docs/developer/ui-principles.md, "Windows and
    // panels").
    frames_page_.count = new ElidedLabel(page);
    frames_page_.count->setObjectName(QStringLiteral("frame_count"));
    auto* buttons = new_row();
    buttons->addWidget(add_files_button);
    buttons->addWidget(add_folder_button);
    buttons->addWidget(browse_button);
    buttons->addWidget(frames_page_.review);
    buttons->addStretch(1);
    auto* below = new_row();
    below->addWidget(frames_page_.count, 1);
    below->addWidget(remove_button);
    below->addWidget(frames_page_.clear);
    frames_page_.adding = {add_files_button, add_folder_button, browse_button};

    // Keep apart and the exposures of a stack.
    frames_page_.keep_apart = new QToolButton(page);
    frames_page_.keep_apart->setObjectName(QStringLiteral("keep_apart"));
    frames_page_.keep_apart->setText(tr("Keep Apart By"));
    frames_page_.keep_apart->setPopupMode(QToolButton::InstantPopup);
    auto* keep_menu = new QMenu(frames_page_.keep_apart);
    frames_page_.keep_apart->setMenu(keep_menu);
    connect(keep_menu, &QMenu::aboutToShow, this, [this, keep_menu] {
        keep_menu->clear();
        std::vector<std::string> keywords = pre::keep_apart_candidates();
        for (const pre::KeepApart& kept : arrangement_.grouping.keep_apart) {
            if (std::find(keywords.begin(), keywords.end(), kept.keyword) == keywords.end()) {
                keywords.push_back(kept.keyword);
            }
        }
        for (const std::string& keyword : keywords) {
            QMenu* sub = keep_menu->addMenu(text_of(keyword));
            std::optional<pre::KeepApartScope> now;
            for (const pre::KeepApart& kept : arrangement_.grouping.keep_apart) {
                if (kept.keyword == keyword) {
                    now = kept.scope;
                }
            }
            QAction* none = sub->addAction(tr("Not Kept Apart"));
            none->setCheckable(true);
            none->setChecked(!now);
            connect(none, &QAction::triggered, this, [this, keyword] { keep_apart(keyword, {}); });
            for (const pre::KeepApartScope scope :
                 {pre::KeepApartScope::groups, pre::KeepApartScope::stacks,
                  pre::KeepApartScope::both}) {
                QAction* action = sub->addAction(pipeline::keep_apart_name(scope));
                action->setCheckable(true);
                action->setChecked(now == scope);
                connect(action, &QAction::triggered, this,
                        [this, keyword, scope] { keep_apart(keyword, scope); });
            }
        }
    });
    frames_page_.kept_apart = new ElidedLabel(page);
    frames_page_.kept_apart->setObjectName(QStringLiteral("kept_apart"));
    // Exposures together within: a share, seconds or any, chosen or typed.
    auto* exposures_label = new QLabel(tr("Exposures together within"), page);
    frames_page_.stack_exposures = new QComboBox(page);
    QComboBox* exposures = frames_page_.stack_exposures;
    exposures->setObjectName(QStringLiteral("stack_exposures"));
    exposures->setEditable(true);
    exposures->setInsertPolicy(QComboBox::NoInsert);
    exposures_label->setBuddy(exposures);
    for (const char* text : {"0", "1%", "10%", "2s", "any"}) {
        exposures->addItem(pipeline::exposure_tolerance_text(*pre::tolerance_from_text(text)));
    }
    {
        int widest = 0;
        for (int i = 0; i < exposures->count(); ++i) {
            widest = std::max(widest, exposures->fontMetrics().horizontalAdvance(
                                          exposures->itemText(i) + QStringLiteral("000")));
        }
        exposures->setMinimumWidth(widest + 4 * spacing::step_3);
    }
    const auto take_exposures = [this] {
        const QString text = frames_page_.stack_exposures->currentText();
        const std::optional<pre::Tolerance> tolerance =
            pipeline::exposure_tolerance_from_text(text);
        if (!tolerance) {
            show_message(
                tr("Exposures together within takes a share such as 1 %, seconds such "
                   "as 2 s, or %1; \"%2\" is none of them.")
                    .arg(pipeline::exposure_tolerance_text({pre::Tolerance::Kind::any, 0.0}), text),
                true);
            refresh_frames();
            return;
        }
        if (pre::tolerance_text(*tolerance) ==
            pre::tolerance_text(arrangement_.grouping.stack_exposure)) {
            refresh_frames();
            return;
        }
        if (running_) {
            refresh_frames();
            return;
        }
        arrangement_.grouping.stack_exposure = *tolerance;
        arrangement_changed();
    };
    connect(exposures, QOverload<int>::of(&QComboBox::activated), this, take_exposures);
    connect(exposures->lineEdit(), &QLineEdit::editingFinished, this, take_exposures);
    auto* grouping = new_row();
    grouping->addWidget(frames_page_.keep_apart);
    grouping->addWidget(frames_page_.kept_apart, 1);
    grouping->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    grouping->addWidget(exposures_label);
    grouping->addWidget(frames_page_.stack_exposures);

    frames_page_.view = new_tree(page, QStringLiteral("frames"),
                                 {tr("Frame"), tr("Filter"), tr("Exposure"), tr("Temperature"),
                                  tr("Gain"), tr("Night"), tr("Target")});
    QTreeWidget* view = frames_page_.view;
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    view->viewport()->setAcceptDrops(true);
    view->viewport()->installEventFilter(this);
    const int character = view->fontMetrics().averageCharWidth();
    int column = 0;
    for (const int width : {34, 10, 10, 11, 8, 12}) {
        view->header()->resizeSection(column++, character * width + spacing::step_4);
    }
    connect(view, &QWidget::customContextMenuRequested, this, &PipelineWindow::frames_menu);
    connect(view, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int changed) {
        if (refreshing_ || changed != 6 || !item->data(0, group_role).isValid()) {
            return;
        }
        const std::string key = item->data(0, group_role).toString().toStdString();
        const QString name = item->text(6);
        QTimer::singleShot(0, this, [this, key, name] { name_target(key, name); });
    });

    // Fine tuning: how frames are recognised, folded at first.
    frames_page_.fine_tuning = new SectionTitle(tr("Fine tuning"), page);
    frames_page_.fine_tuning->setObjectName(QStringLiteral("fine_tuning"));
    frames_page_.recognition = new QWidget(page);
    frames_page_.recognition->setObjectName(QStringLiteral("recognition"));
    const auto add_switch = [&](const QString& text, const char* name) {
        auto* box = new QCheckBox(text, frames_page_.recognition);
        box->setObjectName(QLatin1String(name));
        return box;
    };
    frames_page_.kind_from_path =
        add_switch(tr("Kinds from folder and file names"), "kind_from_path");
    frames_page_.path_values = add_switch(tr("Values from the path"), "path_values");
    frames_page_.path_before_header =
        add_switch(tr("Path values before the header"), "path_before_header");
    frames_page_.xisf_properties =
        add_switch(tr("XISF properties as header values"), "xisf_properties");
    {
        auto* switches = new QVBoxLayout(frames_page_.recognition);
        // The switches start where the title's text does, as the rows of a process window.
        switches->setContentsMargins(SectionTitleMeasures::title_left, 0, 0, 0);
        switches->setSpacing(form_layout::row_spacing);
        for (QCheckBox* box : {frames_page_.kind_from_path, frames_page_.path_values,
                               frames_page_.path_before_header, frames_page_.xisf_properties}) {
            switches->addWidget(box);
        }
    }
    const bool fine_tuning_open =
        store_ != nullptr &&
        store_->value(QStringLiteral("preprocessing/frames_fine_tuning_open"), false).toBool();
    frames_page_.fine_tuning->set_open(fine_tuning_open);
    frames_page_.recognition->setVisible(fine_tuning_open);
    connect(frames_page_.fine_tuning, &QAbstractButton::clicked, this, [this] {
        const bool open = !frames_page_.fine_tuning->open();
        frames_page_.fine_tuning->set_open(open);
        frames_page_.recognition->setVisible(open);
        if (store_ != nullptr) {
            store_->setValue(QStringLiteral("preprocessing/frames_fine_tuning_open"), open);
        }
    });
    for (QCheckBox* box : {frames_page_.kind_from_path, frames_page_.path_values,
                           frames_page_.path_before_header, frames_page_.xisf_properties}) {
        connect(box, &QAbstractButton::clicked, this, [this] {
            pre::RecognitionOptions options = arrangement_.recognition;
            options.kind_from_path = frames_page_.kind_from_path->isChecked();
            options.path_values = frames_page_.path_values->isChecked();
            options.path_before_header = frames_page_.path_before_header->isChecked();
            options.xisf_properties = frames_page_.xisf_properties->isChecked();
            set_recognition(options);
        });
    }

    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    layout->addLayout(buttons);
    layout->addLayout(grouping);
    layout->addWidget(view, 1);
    layout->addLayout(below);
    layout->addWidget(frames_page_.fine_tuning);
    layout->addWidget(frames_page_.recognition);

    connect(add_files_button, &QPushButton::clicked, this, [this] {
        const QStringList files = file_dialogs::open_files(
            this, tr("Add Frames"),
            remembered_frame_folder(store_, QStringLiteral("preprocessing")), image_files_filter());
        if (!files.isEmpty()) {
            remember_frame_folder(store_, QStringLiteral("preprocessing"), files);
            add_files(files);
        }
    });
    connect(add_folder_button, &QPushButton::clicked, this, [this] {
        const QStringList folders = file_dialogs::choose_folders(
            this, tr("Add Folder"),
            remembered_frame_folder(store_, QStringLiteral("preprocessing")));
        if (!folders.isEmpty()) {
            remember_frame_folder(store_, QStringLiteral("preprocessing"), folders);
            add_files(folders);
        }
    });
    connect(remove_button, &QPushButton::clicked, this, [this] {
        QStringList paths;
        for (QTreeWidgetItem* item : frames_page_.view->selectedItems()) {
            if (item->data(0, path_role).isValid()) {
                paths << item->data(0, path_role).toString();
            }
            for (int i = 0; i < item->childCount(); ++i) {
                if (item->child(i)->data(0, path_role).isValid()) {
                    paths << item->child(i)->data(0, path_role).toString();
                }
            }
        }
        paths.removeDuplicates();
        remove_frames(paths);
    });
    connect(frames_page_.clear, &QPushButton::clicked, this, &PipelineWindow::clear_frames);

    watch_for_help(add_files_button,
                   tr("Add Files...: adds frames of any kind; their kind comes from IMAGETYP, "
                      "else the names of their folders and files. Files and folders can also be "
                      "dropped on the window, or on a kind's row to be that kind."));
    watch_for_help(add_folder_button, tr("Add Folder...: adds the image files of a folder and its "
                                         "subfolders; several folders can be chosen at once."));
    watch_for_help(browse_button, tr("Browse...: opens the File Browser with this window as its "
                                     "target, to choose frames by what their headers say."));
    watch_for_help(remove_button, tr("Remove: takes the selected frames, or the frames of the "
                                     "selected groups, off the list."));
    watch_for_help(frames_page_.clear,
                   tr("Clear: takes every frame off the list; the settings stay."));
    watch_for_help(frames_page_.keep_apart,
                   tr("Keep Apart By: header keywords whose values keep frames apart, in groups "
                      "(each calibrated with its own masters), in stacks, or in both."));
    watch_for_help(frames_page_.stack_exposures,
                   tr("Exposures together within: how far the exposures of lights may differ to "
                      "be integrated in one stack: a share such as 1 %, seconds such as 2 s, or "
                      "any, which stacks every exposure of a filter (the weights make that "
                      "sound). Choose one or type it."));
    watch_for_help(frames_page_.fine_tuning,
                   tr("Fine tuning: how the kinds and values of the frames are recognised where "
                      "their headers do not say."));
    watch_for_help(frames_page_.kind_from_path,
                   tr("Kinds from folder and file names: where IMAGETYP names no kind, the names "
                      "of the folders (bias, dark, flat, light, flat dark; the nearest first) and "
                      "then of the file give it."));
    watch_for_help(frames_page_.path_values,
                   tr("Values from the path: KEY_value or KEY-value in folder and file names "
                      "(FILTER_Ha, EXPOSURE_300s, BIN_2, GAIN_100, TEMP_-10C, and the keywords "
                      "kept apart) and an exposure such as 300s in a folder's name fill what the "
                      "header does not give. An exposure such as 300s in the file's own name "
                      "counts also without them."));
    watch_for_help(frames_page_.path_before_header,
                   tr("Path values before the header: where the header and the path give a "
                      "value differently, the path's is taken; otherwise the header's. The "
                      "frame's tooltip names both."));
    watch_for_help(frames_page_.xisf_properties,
                   tr("XISF properties as header values: the standard properties of XISF images "
                      "(the exposure, the filter) count as header values where the header has "
                      "none."));
    watch_for_help(view, tr("The frames by kind and group, as the engine groups them; a group of "
                            "lights shows its target, which a double-click renames. The menu sets "
                            "a frame's kind and whether a master is used as it is or combined."));
}

void PipelineWindow::refresh_frames() {
    QTreeWidget* view = frames_page_.view;
    if (view == nullptr) {
        return;
    }
    refreshing_ = true;
    // What was open and selected, by key and path.
    QSet<QString> open;
    QSet<QString> selected;
    for (QTreeWidgetItemIterator it(view); *it != nullptr; ++it) {
        const QString key = (*it)->data(0, group_role).isValid()
                                ? (*it)->data(0, group_role).toString()
                                : (*it)->data(0, kind_role).toString();
        if ((*it)->isExpanded()) {
            open.insert(key);
        }
        if ((*it)->isSelected() && (*it)->data(0, path_role).isValid()) {
            selected.insert((*it)->data(0, path_role).toString());
        }
    }
    view->clear();
    std::map<int, QTreeWidgetItem*> kinds;
    const auto kind_item = [&](std::optional<pre::FrameKind> kind,
                               bool readable) -> QTreeWidgetItem* {
        const int key = !readable ? -2 : kind ? static_cast<int>(*kind) : -1;
        if (const auto found = kinds.find(key); found != kinds.end()) {
            return found->second;
        }
        const QString title = !readable ? pipeline::engine_text("Files that cannot be read")
                              : kind    ? pipeline::kind_name(*kind)
                                        : pipeline::engine_text("Kind unknown");
        auto* item = new QTreeWidgetItem(view, QStringList{title});
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled);
        item->setData(0, kind_role, key >= 0 ? QVariant(key) : QVariant());
        item->setExpanded(true);
        kinds[key] = item;
        return item;
    };
    for (const pre::FrameKind kind : pre::frame_kinds) {
        kind_item(kind, true);
    }
    std::map<std::size_t, std::string> target_of_group;
    for (const pre::Target& target : plan_.targets) {
        for (const std::size_t group : target.groups) {
            target_of_group[group] = target.name;
        }
    }
    std::size_t grouped = 0;
    for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
        const pre::Group& group = plan_.groups[g];
        QTreeWidgetItem* parent = kind_item(group.kind, group.readable);
        const pre::FrameFacts& facts = group.facts;
        auto* item = new QTreeWidgetItem(parent);
        item->setText(
            0,
            tr("%1 (%2)").arg(pipeline::group_title(group, plan_.frames)).arg(group.frames.size()));
        item->setData(0, group_role, text_of(group.key));
        if (facts.filter) {
            item->setText(1, text_of(*facts.filter));
        }
        if (facts.exposure) {
            item->setText(2, seconds_text(*facts.exposure));
        }
        if (group.temperature) {
            item->setText(3, degrees_text(*group.temperature));
        }
        if (facts.gain) {
            item->setText(4, number_text(*facts.gain));
        }
        if (facts.night) {
            item->setText(5, text_of(facts.night->text()));
        }
        Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (group.kind == pre::FrameKind::light && group.readable) {
            if (const auto found = target_of_group.find(g); found != target_of_group.end()) {
                item->setText(6, text_of(found->second));
            }
            flags |= Qt::ItemIsEditable;
        }
        item->setFlags(flags);
        item->setExpanded(open.contains(text_of(group.key)));
        for (const std::size_t index : group.frames) {
            const pre::Frame& frame = plan_.frames[index];
            auto* row = new QTreeWidgetItem(item);
            const QString path = text_of(frame.path);
            row->setText(0, QFileInfo(path).fileName());
            QStringList tip{QDir::toNativeSeparators(path)};
            if (!frame.problem.empty()) {
                tip << text_of(frame.problem);
            }
            tip << pipeline::recognised_lines(frame);
            row->setToolTip(0, tip.join(QLatin1Char('\n')));
            row->setData(0, path_role, path);
            row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            if (frame.facts) {
                const pre::FrameFacts& own = *frame.facts;
                if (own.filter) {
                    row->setText(1, text_of(*own.filter));
                }
                if (own.exposure) {
                    row->setText(2, seconds_text(*own.exposure));
                }
                if (own.temperature) {
                    row->setText(3, degrees_text(*own.temperature));
                }
                if (own.gain) {
                    row->setText(4, number_text(*own.gain));
                }
                if (own.night) {
                    row->setText(5, text_of(own.night->text()));
                }
            }
            if (frame.master()) {
                row->setText(0, tr("%1 (master)").arg(row->text(0)));
            }
            row->setSelected(selected.contains(path));
            ++grouped;
        }
    }
    QString count = tr("%n frame(s)", nullptr, static_cast<int>(frames_.size()));
    if (reading()) {
        count = tr("Reading headers: %1 of %2 frame(s) read").arg(grouped).arg(frames_.size());
    }
    frames_page_.count->setText(count);
    frames_page_.clear->setEnabled(!running_ && !arrangement_.frames.empty());
    QStringList kept;
    for (const pre::KeepApart& each : arrangement_.grouping.keep_apart) {
        kept << QStringLiteral("%1 (%2)").arg(text_of(each.keyword),
                                              pipeline::keep_apart_name(each.scope));
    }
    frames_page_.kept_apart->setText(kept.join(QStringLiteral(", ")));
    {
        const QSignalBlocker blocker(frames_page_.stack_exposures);
        const QString text =
            pipeline::exposure_tolerance_text(arrangement_.grouping.stack_exposure);
        const int index = frames_page_.stack_exposures->findText(text);
        if (index >= 0) {
            frames_page_.stack_exposures->setCurrentIndex(index);
        }
        frames_page_.stack_exposures->setEditText(text);
    }
    {
        const pre::RecognitionOptions& options = arrangement_.recognition;
        const std::pair<QCheckBox*, bool> switches[] = {
            {frames_page_.kind_from_path, options.kind_from_path},
            {frames_page_.path_values, options.path_values},
            {frames_page_.path_before_header, options.path_before_header},
            {frames_page_.xisf_properties, options.xisf_properties}};
        for (const auto& [box, on] : switches) {
            const QSignalBlocker blocker(box);
            box->setChecked(on);
        }
        // Path values come before the header only where there are any.
        frames_page_.path_before_header->setEnabled(options.path_values);
        frames_page_.fine_tuning->set_summary(pipeline::recognition_summary(options));
    }
    if (frames_page_.review != nullptr) {
        frames_page_.review->list_changed();
    }
    refreshing_ = false;
}

void PipelineWindow::frames_menu(const QPoint& point) {
    QStringList paths;
    for (QTreeWidgetItem* item : frames_page_.view->selectedItems()) {
        if (item->data(0, path_role).isValid()) {
            paths << item->data(0, path_role).toString();
        }
        for (int i = 0; i < item->childCount(); ++i) {
            if (item->child(i)->data(0, path_role).isValid()) {
                paths << item->child(i)->data(0, path_role).toString();
            }
        }
    }
    paths.removeDuplicates();
    if (paths.isEmpty() || running_) {
        return;
    }
    QMenu menu(this);
    QMenu* kinds = menu.addMenu(tr("Kind"));
    for (const pre::FrameKind kind : pre::frame_kinds) {
        connect(kinds->addAction(pipeline::kind_singular(kind)), &QAction::triggered, this,
                [this, paths, kind] { set_kind(paths, kind); });
    }
    kinds->addSeparator();
    connect(kinds->addAction(tr("As the Header Says")), &QAction::triggered, this,
            [this, paths] { set_kind(paths, std::nullopt); });
    menu.addSeparator();
    connect(menu.addAction(tr("Use as Finished Master")), &QAction::triggered, this,
            [this, paths] { set_master(paths, true); });
    connect(menu.addAction(tr("Combine into a Master")), &QAction::triggered, this,
            [this, paths] { set_master(paths, false); });
    connect(menu.addAction(tr("Master as Recognised")), &QAction::triggered, this,
            [this, paths] { set_master(paths, std::nullopt); });
    menu.addSeparator();
    connect(menu.addAction(tr("Remove")), &QAction::triggered, this,
            [this, paths] { remove_frames(paths); });
    menu.exec(frames_page_.view->viewport()->mapToGlobal(point));
}

// The pages of the processes.

void PipelineWindow::build_process_page(pre::ProcessId process) {
    ProcessPage& page = processes_[process];
    page.process = process;
    auto* widget = new QWidget(this);
    widget->setObjectName(text_of(std::string(pre::process_identifier(process))) +
                          QStringLiteral("_page"));
    page.page = widget;
    const auto& shown = pipeline::shown_processes();
    page_widgets_[static_cast<Page>(
        1 + (std::find(shown.begin(), shown.end(), process) - shown.begin()))] = widget;

    auto* summary = new QLabel(to_qstring(pipeline::declaration(process).summary), widget);
    summary->setObjectName(QStringLiteral("summary"));
    summary->setWordWrap(true);

    QStringList headers;
    switch (process) {
    case pre::ProcessId::masters:
        headers = {tr("Master"), tr("Frames"), tr("Subtracted"), tr("Own settings")};
        break;
    case pre::ProcessId::calibration:
        headers = {tr("Lights"), pipeline::role_name(pre::Role::dark),
                   pipeline::role_name(pre::Role::flat), pipeline::role_name(pre::Role::bias),
                   tr("Own settings")};
        break;
    case pre::ProcessId::star_alignment:
        headers = {tr("Target"), tr("Lights"), tr("Reference"), tr("Own settings")};
        break;
    default:
        headers = {pre::scope_kinds_of(process).back() == pre::ScopeKind::stack    ? tr("Stack")
                   : pre::scope_kinds_of(process).back() == pre::ScopeKind::target ? tr("Target")
                                                                                   : tr("Lights"),
                   tr("Frames")};
        if (switchable_per_scope(process)) {
            headers << tr("On");
        }
        headers << tr("Own settings");
        break;
    }
    page.scopes = new_tree(widget, QStringLiteral("scopes"), headers);
    page.scopes->setRootIsDecorated(false);
    page.scopes->setSelectionMode(QAbstractItemView::SingleSelection);
    page.scopes->setContextMenuPolicy(Qt::CustomContextMenu);
    page.scopes->header()->resizeSection(0, page.scopes->fontMetrics().averageCharWidth() * 30);

    auto* scope_label = new QLabel(tr("Settings for"), widget);
    page.scope_box = new QComboBox(widget);
    page.scope_box->setObjectName(QStringLiteral("settings_for"));
    page.scope_box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    page.scope_box->setMinimumContentsLength(16);
    scope_label->setBuddy(page.scope_box);
    page.as_for_all = new QPushButton(tr("All as for All"), widget);
    page.as_for_all->setObjectName(QStringLiteral("all_as_for_all"));
    set_button_look(*page.as_for_all, ButtonLook::quiet);
    page.form = new ScopedParameterForm(process, widget);
    page.form->form().allow_scrolling();

    auto* chooser = new_row();
    chooser->addWidget(scope_label);
    chooser->addWidget(page.scope_box, 1);
    chooser->addWidget(page.as_for_all);
    auto* right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(form_layout::row_spacing);
    right->addLayout(chooser);
    right->addWidget(page.form, 1);

    auto* left = new QVBoxLayout;
    left->setContentsMargins(0, 0, 0, 0);
    left->setSpacing(form_layout::row_spacing);
    left->addWidget(page.scopes, 1);
    if (process == pre::ProcessId::calibration) {
        page.path = new QLabel(widget);
        page.path->setObjectName(QStringLiteral("calibration_path"));
        page.path->setWordWrap(true);
        page.path->setTextInteractionFlags(Qt::TextSelectableByMouse);
        page.path->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        left->addWidget(page.path);
    }

    auto* body = new_row();
    body->addLayout(left, 1);
    body->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    body->addLayout(right);

    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    layout->addWidget(summary);
    layout->addLayout(body, 1);

    // The bottom row: Keep as Icon at the left where the process keeps icons, Reset Page at the
    // right, as in the command row of a process window.
    auto* bottom_row = new_row();
    if (find_icon_command(pre::process_identifier(process)) != nullptr) {
        page.keep = new ProcessIconHandle(
            // A page has the handle only where its process keeps icons.
            [this, process] { return *icon(process); }, widget);
        page.keep->set_texts(tr("Keeps the settings shown as an icon on the workspace, which "
                                "opens the window of %1 with them; dropped on this page, such an "
                                "icon sets the settings shown.")
                                 .arg(pipeline::process_name(process)),
                             ProcessIconHandle::Drops::files);
        connect(page.keep, &QToolButton::clicked, this, [this, process] {
            if (const std::optional<ProcessIcon> kept = icon(process)) {
                emit keep_as_icon_requested(*kept);
            }
        });
        bottom_row->addWidget(page.keep);
        watch_for_help(page.keep,
                       tr("Keep as Icon: keeps the settings shown as an icon of %1 on the "
                          "workspace; an icon of it dropped on this page sets the settings "
                          "shown.")
                               .arg(pipeline::process_name(process)) +
                           QLatin1Char(' ') +
                           ProcessIconHandle::drag_text(ProcessIconHandle::Drops::files));
    }
    page.reset = new QPushButton(tr("Reset Page"), widget);
    page.reset->setObjectName(QStringLiteral("reset_page"));
    set_button_look(*page.reset, ButtonLook::quiet);
    bottom_row->addStretch(1);
    bottom_row->addWidget(page.reset);
    layout->addLayout(bottom_row);
    connect(page.reset, &QPushButton::clicked, this, [this, process] { reset_process(process); });
    watch_for_help(page.reset,
                   tr("Reset Page: sets the settings of %1 back to those of the preset and takes "
                      "its own settings away; its switch stays.")
                       .arg(pipeline::process_name(process)));

    connect(page.scope_box, QOverload<int>::of(&QComboBox::activated), this,
            [this, process](int /*index*/) {
                if (ProcessPage* shown_page = page_of(process)) {
                    show_chosen_scope(*shown_page);
                }
            });
    connect(page.as_for_all, &QPushButton::clicked, this, [this, process] {
        if (ProcessPage* shown_page = page_of(process)) {
            shown_page->form->all_as_for_all();
        }
    });
    connect(page.form, &ScopedParameterForm::edited, this, [this, process] {
        if (ProcessPage* shown_page = page_of(process)) {
            form_edited(*shown_page);
        }
    });
    connect(page.form, &ScopedParameterForm::help_requested, this,
            &PipelineWindow::show_explanation);
    connect(page.scopes, &QTreeWidget::currentItemChanged, this,
            [this, process](QTreeWidgetItem* item, QTreeWidgetItem* /*before*/) {
                ProcessPage* shown_page = page_of(process);
                if (refreshing_ || item == nullptr || shown_page == nullptr) {
                    return;
                }
                const std::vector<pre::Scope> scopes = scopes_of(*item);
                if (!scopes.empty()) {
                    show_scope(process, scopes.back());
                }
            });
    connect(page.scopes, &QTreeWidget::itemDoubleClicked, this,
            [this, process](QTreeWidgetItem* item, int column) {
                // The reference of a target, as the masters of a group, by a double-click.
                if (process == pre::ProcessId::star_alignment && item != nullptr && column == 2 &&
                    !running_) {
                    const std::vector<pre::Scope> scopes = scopes_of(*item);
                    if (!scopes.empty()) {
                        QMenu menu(this);
                        add_reference_choices(menu, scopes.back().key);
                        QTreeWidget* view = item->treeWidget();
                        menu.exec(
                            view->viewport()->mapToGlobal(view->visualItemRect(item).bottomLeft()));
                    }
                    return;
                }
                choose_master_menu(item, column);
            });
    connect(page.scopes, &QTreeWidget::itemChanged, this,
            [this, process](QTreeWidgetItem* item, int column) {
                if (refreshing_ || !switchable_per_scope(process) || column != 2) {
                    return;
                }
                const std::vector<pre::Scope> scopes = scopes_of(*item);
                if (scopes.empty()) {
                    return;
                }
                const bool on = item->checkState(2) == Qt::Checked;
                const bool all = arrangement_.settings.of(process).on;
                const pre::Scope scope = scopes.back();
                QTimer::singleShot(0, this, [this, process, scope, on, all] {
                    set_scope_on(process, scope, on == all ? std::nullopt : std::optional(on));
                });
            });
    connect(page.scopes, &QWidget::customContextMenuRequested, this,
            [this, process](const QPoint& point) {
                if (ProcessPage* shown_page = page_of(process)) {
                    scope_menu(*shown_page, point);
                }
            });

    watch_for_help(page.scope_box,
                   tr("Settings for: all, or one of them, whose own settings lie over those for "
                      "all; an own setting is marked at its label, whose menu sets it as for "
                      "all."));
    watch_for_help(page.as_for_all, tr("All as for All: takes every own setting of the one shown "
                                       "away, so that it has the settings for all."));
    QString table_help;
    switch (process) {
    case pre::ProcessId::masters:
        table_help = tr("The masters of the run: made from groups of raw frames, or given as "
                        "files. A double-click on Subtracted chooses what is subtracted from a "
                        "group of flats.");
        break;
    case pre::ProcessId::calibration:
        table_help = tr("Per group of lights, its dark, flat and bias with how each fits; a "
                        "double-click chooses another master or none. Below, the calibration path "
                        "of the chosen group.");
        break;
    case pre::ProcessId::star_alignment:
        table_help = tr("The targets with their lights and reference; a double-click on the "
                        "reference or the menu chooses it: Automatic (the light of the sharpest "
                        "stars), the one the earlier run into the output folder chose, or a "
                        "light.");
        break;
    default:
        table_help = switchable_per_scope(process)
                         ? tr("What the process works on, each with its own switch and the number "
                              "of its own settings; choosing one shows its settings.")
                         : tr("What the process works on, with the number of its own settings; "
                              "choosing one shows its settings.");
        break;
    }
    watch_for_help(page.scopes, table_help);
}

std::vector<std::pair<QString, std::vector<pre::Scope>>>
PipelineWindow::scope_choices(pre::ProcessId process) const {
    std::vector<std::pair<QString, std::vector<pre::Scope>>> choices;
    const pre::ScopeKind narrowest = pre::scope_kinds_of(process).back();
    switch (narrowest) {
    case pre::ScopeKind::group: {
        const bool masters = process == pre::ProcessId::masters;
        if (masters) {
            for (const pre::FrameKind kind :
                 {pre::FrameKind::bias, pre::FrameKind::dark, pre::FrameKind::flat}) {
                choices.push_back({pipeline::kind_name(kind),
                                   {pre::Scope{pre::ScopeKind::kind,
                                               std::string(pre::frame_kind_identifier(kind))}}});
            }
        }
        for (const pre::Group& group : plan_.groups) {
            if (!group.readable || !group.kind || group.master) {
                continue;
            }
            if (masters != (*group.kind != pre::FrameKind::light)) {
                continue;
            }
            std::vector<pre::Scope> scopes;
            QString label = pipeline::group_title(group, plan_.frames);
            if (masters) {
                scopes.push_back(pre::Scope{pre::ScopeKind::kind,
                                            std::string(pre::frame_kind_identifier(*group.kind))});
                label = tr("%1 %2").arg(pipeline::kind_name(*group.kind), label);
            }
            scopes.push_back(pre::Scope{pre::ScopeKind::group, group.key});
            choices.emplace_back(label, std::move(scopes));
        }
        break;
    }
    case pre::ScopeKind::target:
        for (const pre::Target& target : plan_.targets) {
            choices.push_back(
                {text_of(target.name), {pre::Scope{pre::ScopeKind::target, target.key}}});
        }
        break;
    case pre::ScopeKind::stack:
        for (const pre::PlannedStack& stack : plan_.stacks) {
            choices.push_back({pipeline::engine_text(stack.title),
                               {pre::Scope{pre::ScopeKind::stack, stack.stack.key}}});
        }
        break;
    case pre::ScopeKind::all:
    case pre::ScopeKind::kind:
        break;
    }
    return choices;
}

void PipelineWindow::refresh_process(ProcessPage& page) {
    refreshing_ = true;
    const pre::ProcessId process = page.process;
    const pre::ProcessSettings& settings = arrangement_.settings.of(process);
    // The chooser: All, then the scopes, keeping the one chosen.
    const std::vector<pre::Scope> was =
        page.scope_box->currentIndex() > 0 &&
                static_cast<std::size_t>(page.scope_box->currentIndex()) <= page.choices.size()
            ? page.choices[static_cast<std::size_t>(page.scope_box->currentIndex()) - 1]
            : std::vector<pre::Scope>{};
    const auto choices = scope_choices(process);
    page.choices.clear();
    {
        const QSignalBlocker blocker(page.scope_box);
        page.scope_box->clear();
        QString all;
        switch (pre::scope_kinds_of(process).back()) {
        case pre::ScopeKind::group:
            all = process == pre::ProcessId::masters ? tr("All masters") : tr("All groups");
            break;
        case pre::ScopeKind::target:
            all = tr("All targets");
            break;
        default:
            all = tr("All stacks");
            break;
        }
        page.scope_box->addItem(all);
        int current = 0;
        for (const auto& [label, scopes] : choices) {
            const pre::OwnSettings* own = settings.find_own(scopes.back());
            const std::size_t count = own != nullptr ? own->values.size() : 0;
            page.scope_box->addItem(
                count > 0 ? tr("%1 (%n own)", nullptr, static_cast<int>(count)).arg(label) : label);
            page.choices.push_back(scopes);
            if (!was.empty() && scopes.back() == was.back()) {
                current = page.scope_box->count() - 1;
            }
        }
        page.scope_box->setCurrentIndex(current);
    }
    // The table.
    if (process == pre::ProcessId::masters) {
        refresh_masters_table(page);
    } else if (process == pre::ProcessId::calibration) {
        refresh_calibration_table(page);
    } else {
        const pre::Scope chosen = was.empty() ? pre::Scope{} : was.back();
        page.scopes->clear();
        for (const auto& [label, scopes] : choices) {
            auto* item = new QTreeWidgetItem(page.scopes);
            item->setText(0, label);
            set_scope_data(*item, scopes.back());
            std::size_t frames = 0;
            QString reference;
            if (scopes.back().kind == pre::ScopeKind::target) {
                for (const pre::Target& target : plan_.targets) {
                    if (target.key == scopes.back().key) {
                        frames = target.frames.size();
                    }
                }
                if (const auto found = arrangement_.references.find(scopes.back().key);
                    found != arrangement_.references.end()) {
                    reference = QFileInfo(text_of(found->second)).fileName();
                } else {
                    reference = tr("Automatic");
                }
            } else if (scopes.back().kind == pre::ScopeKind::stack) {
                for (const pre::PlannedStack& stack : plan_.stacks) {
                    if (stack.stack.key == scopes.back().key) {
                        frames = stack.stack.frames.size();
                    }
                }
            } else {
                for (const pre::Group& group : plan_.groups) {
                    if (group.key == scopes.back().key) {
                        frames = group.frames.size();
                    }
                }
            }
            item->setText(1, QString::number(frames));
            int column = 2;
            if (process == pre::ProcessId::star_alignment) {
                item->setText(column++, reference);
            }
            if (switchable_per_scope(process)) {
                const bool on = pre::effective_on(settings, scopes);
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                item->setCheckState(column++, on ? Qt::Checked : Qt::Unchecked);
            }
            const pre::OwnSettings* own = settings.find_own(scopes.back());
            item->setText(column, own != nullptr && !own->values.empty()
                                      ? QString::number(own->values.size())
                                      : QString());
            if (scopes.back() == chosen) {
                page.scopes->setCurrentItem(item);
            }
        }
    }
    refreshing_ = false;
    if (&page != edited_page_) {
        show_chosen_scope(page);
    }
}

void PipelineWindow::show_chosen_scope(ProcessPage& page) {
    const int index = page.scope_box->currentIndex();
    const std::vector<pre::Scope> scopes =
        index > 0 && static_cast<std::size_t>(index) <= page.choices.size()
            ? page.choices[static_cast<std::size_t>(index) - 1]
            : std::vector<pre::Scope>{};
    page.form->show_settings(arrangement_.settings.of(page.process), scopes);
    page.as_for_all->setEnabled(!scopes.empty() && !page.form->own_parameters().empty());
    // The table follows the chooser.
    refreshing_ = true;
    page.scopes->clearSelection();
    for (int i = 0; i < page.scopes->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = page.scopes->topLevelItem(i);
        const std::vector<pre::Scope> own = scopes_of(*item);
        if (!scopes.empty() && !own.empty() && own.back() == scopes.back()) {
            page.scopes->setCurrentItem(item);
        }
    }
    refreshing_ = false;
    if (page.process == pre::ProcessId::calibration) {
        refresh_calibration_path(page);
    }
}

void PipelineWindow::form_edited(ProcessPage& page) {
    edited_page_ = &page;
    arrangement_.settings.of(page.process) = page.form->settings();
    arrangement_changed();
    edited_page_ = nullptr;
    page.as_for_all->setEnabled(page.scope_box->currentIndex() > 0 &&
                                !page.form->own_parameters().empty());
}

namespace {

/// A master by its identifier as the user knows it: the file's name, or what it is made from.
QString master_label(const std::string& id, const pre::Plan& plan) {
    if (id.empty()) {
        return PipelineWindow::tr("none");
    }
    if (id.rfind("file:", 0) == 0) {
        return QFileInfo(text_of(id.substr(5))).fileName();
    }
    if (id.rfind("group:", 0) == 0) {
        const std::string key = id.substr(6);
        for (const pre::Group& group : plan.groups) {
            if (group.key == key && group.kind) {
                return PipelineWindow::tr("%1 %2").arg(pipeline::kind_name(*group.kind),
                                                       pipeline::group_title(group, plan.frames));
            }
        }
    }
    return text_of(id);
}

QString fit_word(pre::Fit fit, bool chosen) {
    if (chosen) {
        return PipelineWindow::tr("chosen");
    }
    switch (fit) {
    case pre::Fit::fits:
        return PipelineWindow::tr("fits");
    case pre::Fit::doubtful:
        return PipelineWindow::tr("doubtful");
    case pre::Fit::missing:
        return PipelineWindow::tr("missing");
    case pre::Fit::unused:
        break;
    }
    return PipelineWindow::tr("not used");
}

int role_column(pre::Role role) {
    switch (role) {
    case pre::Role::dark:
        return 1;
    case pre::Role::flat:
        return 2;
    case pre::Role::bias:
        return 3;
    case pre::Role::subtract:
        break;
    }
    return 2;
}

} // namespace

void PipelineWindow::refresh_masters_table(ProcessPage& page) {
    const pre::ProcessSettings& settings = arrangement_.settings.of(pre::ProcessId::masters);
    const QString chosen = page.scopes->currentItem() != nullptr
                               ? page.scopes->currentItem()->data(0, scope_key_role).toString()
                               : QString();
    page.scopes->clear();
    for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
        const pre::Group& group = plan_.groups[g];
        if (!group.readable || !group.kind || *group.kind == pre::FrameKind::light) {
            continue;
        }
        auto* item = new QTreeWidgetItem(page.scopes);
        item->setText(0, tr("%1 %2").arg(pipeline::kind_name(*group.kind),
                                         pipeline::group_title(group, plan_.frames)));
        item->setData(0, group_role, text_of(group.key));
        item->setText(1, group.master ? tr("given") : QString::number(group.frames.size()));
        if (!group.master) {
            set_scope_data(*item, pre::Scope{pre::ScopeKind::group, group.key});
        }
        if (g < plan_.assignments.size()) {
            for (const pre::Assignment& assignment : plan_.assignments[g]) {
                if (assignment.role != pre::Role::subtract) {
                    continue;
                }
                item->setText(2, master_label(assignment.master, plan_));
                QStringList remarks;
                for (const pre::Remark& remark : assignment.remarks) {
                    remarks << pipeline::remark_text(remark, plan_.groups, plan_.frames);
                }
                item->setToolTip(
                    2, fit_word(assignment.fit, assignment.chosen) +
                           (remarks.isEmpty()
                                ? QString()
                                : QStringLiteral(": ") + remarks.join(QStringLiteral("; "))));
                if (assignment.fit == pre::Fit::doubtful || assignment.fit == pre::Fit::missing) {
                    item->setIcon(2, line_icon(Icon::warning));
                }
            }
        }
        const pre::OwnSettings* own =
            settings.find_own(pre::Scope{pre::ScopeKind::group, group.key});
        item->setText(3, own != nullptr && !own->values.empty()
                             ? QString::number(own->values.size())
                             : QString());
        if (text_of(group.key) == chosen) {
            page.scopes->setCurrentItem(item);
        }
    }
}

void PipelineWindow::refresh_calibration_table(ProcessPage& page) {
    const pre::ProcessSettings& settings = arrangement_.settings.of(pre::ProcessId::calibration);
    const QString chosen = page.scopes->currentItem() != nullptr
                               ? page.scopes->currentItem()->data(0, scope_key_role).toString()
                               : QString();
    page.scopes->clear();
    for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
        const pre::Group& group = plan_.groups[g];
        if (!group.readable || group.kind != pre::FrameKind::light) {
            continue;
        }
        auto* item = new QTreeWidgetItem(page.scopes);
        item->setText(
            0,
            tr("%1 (%2)").arg(pipeline::group_title(group, plan_.frames)).arg(group.frames.size()));
        item->setData(0, group_role, text_of(group.key));
        set_scope_data(*item, pre::Scope{pre::ScopeKind::group, group.key});
        if (g < plan_.assignments.size()) {
            for (const pre::Assignment& assignment : plan_.assignments[g]) {
                const int column = role_column(assignment.role);
                const bool none = assignment.master.empty() || assignment.fit == pre::Fit::unused;
                item->setText(column, none ? (assignment.fit == pre::Fit::missing ? tr("missing")
                                                                                  : tr("none"))
                                           : master_label(assignment.master, plan_));
                QStringList remarks;
                for (const pre::Remark& remark : assignment.remarks) {
                    remarks << pipeline::remark_text(remark, plan_.groups, plan_.frames);
                }
                item->setToolTip(
                    column, fit_word(assignment.fit, assignment.chosen) +
                                (remarks.isEmpty()
                                     ? QString()
                                     : QStringLiteral(": ") + remarks.join(QStringLiteral("; "))));
                if (assignment.fit == pre::Fit::doubtful || assignment.fit == pre::Fit::missing) {
                    item->setIcon(column, line_icon(Icon::warning));
                }
            }
        }
        const pre::OwnSettings* own =
            settings.find_own(pre::Scope{pre::ScopeKind::group, group.key});
        item->setText(4, own != nullptr && !own->values.empty()
                             ? QString::number(own->values.size())
                             : QString());
        if (text_of(group.key) == chosen) {
            page.scopes->setCurrentItem(item);
        }
    }
    refresh_calibration_path(page);
}

void PipelineWindow::refresh_calibration_path(ProcessPage& page) {
    if (page.path == nullptr) {
        return;
    }
    QTreeWidgetItem* item = page.scopes->currentItem();
    if (item == nullptr) {
        page.path->setText(tr("Choose a group of lights to see its calibration path."));
        return;
    }
    const std::string key = item->data(0, group_role).toString().toStdString();
    for (std::size_t g = 0; g < plan_.groups.size() && g < plan_.assignments.size(); ++g) {
        if (plan_.groups[g].key != key) {
            continue;
        }
        QStringList lines;
        lines << tr("Calibration path of %1:")
                     .arg(pipeline::group_title(plan_.groups[g], plan_.frames));
        for (const pre::Assignment& assignment : plan_.assignments[g]) {
            QStringList remarks;
            for (const pre::Remark& remark : assignment.remarks) {
                remarks << pipeline::remark_text(remark, plan_.groups, plan_.frames);
            }
            const bool none = assignment.master.empty() || assignment.fit == pre::Fit::unused;
            QString line = QStringLiteral("%1: %2 (%3)")
                               .arg(pipeline::role_name(assignment.role),
                                    none ? tr("none") : master_label(assignment.master, plan_),
                                    fit_word(assignment.fit, assignment.chosen));
            if (!remarks.isEmpty()) {
                line += QStringLiteral(" · ") + remarks.join(QStringLiteral("; "));
            }
            lines << line;
        }
        for (const pre::Step& step : plan_.steps) {
            if (step.kind == pre::StepKind::calibration && step.scope.key == key &&
                !step.output.empty()) {
                lines << tr("→ %1").arg(QDir::toNativeSeparators(path_text(step.output)));
            }
        }
        page.path->setText(lines.join(QLatin1Char('\n')));
        return;
    }
    page.path->clear();
}

void PipelineWindow::choose_master_menu(QTreeWidgetItem* item, int column) {
    if (item == nullptr || running_ || !item->data(0, group_role).isValid()) {
        return;
    }
    const std::string key = item->data(0, group_role).toString().toStdString();
    std::optional<pre::Role> role;
    if (item->treeWidget() == processes_.at(pre::ProcessId::calibration).scopes) {
        role = column == 1   ? std::optional(pre::Role::dark)
               : column == 2 ? std::optional(pre::Role::flat)
               : column == 3 ? std::optional(pre::Role::bias)
                             : std::nullopt;
    } else if (item->treeWidget() == processes_.at(pre::ProcessId::masters).scopes && column == 2) {
        role = pre::Role::subtract;
    }
    if (!role) {
        return;
    }
    std::optional<std::size_t> index;
    for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
        if (plan_.groups[g].key == key) {
            index = g;
        }
    }
    if (!index) {
        return;
    }
    const auto choice = arrangement_.choices.find({key, *role});
    QMenu menu(this);
    QAction* automatic = menu.addAction(tr("Automatic"));
    automatic->setCheckable(true);
    automatic->setChecked(choice == arrangement_.choices.end());
    connect(automatic, &QAction::triggered, this,
            [this, key, role] { choose_master(key, *role, std::nullopt); });
    menu.addSeparator();
    for (const pre::Offer& offer :
         pre::offered_masters(plan_.groups, plan_.frames, *index, *role,
                              pre::assignment_rules(arrangement_.settings, plan_.groups[*index]))) {
        QString text = master_label(offer.master, plan_);
        if (!offer.conflicts.empty()) {
            QStringList conflicts;
            for (const pre::Remark& remark : offer.conflicts) {
                conflicts << pipeline::remark_text(remark, plan_.groups, plan_.frames);
            }
            text += QStringLiteral(" (") + conflicts.join(QStringLiteral("; ")) + QLatin1Char(')');
        }
        QAction* action = menu.addAction(text);
        action->setCheckable(true);
        action->setChecked(choice != arrangement_.choices.end() && choice->second == offer.master);
        const std::string master = offer.master;
        connect(action, &QAction::triggered, this,
                [this, key, role, master] { choose_master(key, *role, master); });
    }
    menu.addSeparator();
    QAction* none = menu.addAction(tr("None"));
    none->setCheckable(true);
    none->setChecked(choice != arrangement_.choices.end() && choice->second.empty());
    connect(none, &QAction::triggered, this,
            [this, key, role] { choose_master(key, *role, std::string()); });
    QTreeWidget* view = item->treeWidget();
    menu.exec(view->viewport()->mapToGlobal(view->visualItemRect(item).bottomLeft()));
}

void PipelineWindow::add_reference_choices(QMenu& menu, const std::string& target) {
    const auto chosen = arrangement_.references.find(target);
    const auto add = [&](const QString& text, const std::optional<std::string>& light) {
        QAction* action = menu.addAction(text);
        action->setCheckable(true);
        action->setChecked(light
                               ? chosen != arrangement_.references.end() && chosen->second == *light
                               : chosen == arrangement_.references.end());
        connect(action, &QAction::triggered, this,
                [this, target, light] { choose_reference(target, light); });
    };
    add(tr("Automatic"), std::nullopt);
    // Never inspect a journal on the menu's thread. The menu may close before the
    // worker replies, so the action owns the connection and the target is copied.
    auto* previous = menu.addAction(QString());
    previous->setVisible(false);
    previous->setCheckable(true);
    const auto update = [this, previous, target] {
        if (!earlier_)
            return;
        const auto found = earlier_->references.find(target);
        if (found == earlier_->references.end())
            return;
        const auto path = text_of(found->second);
        previous->setText(tr("As in the Earlier Run: %1").arg(QFileInfo(path).fileName()));
        previous->setData(path);
        const auto selected = arrangement_.references.find(target);
        previous->setChecked(selected != arrangement_.references.end() &&
                             selected->second == found->second);
        previous->setVisible(true);
    };
    connect(previous, &QAction::triggered, this, [this, previous, target] {
        choose_reference(target, previous->data().toString().toStdString());
    });
    if (earlier_) {
        update();
    } else {
        connect(this, &PipelineWindow::inspection_finished, previous, update);
        look_at_earlier_run();
    }
    menu.addSeparator();
    for (const pre::Target& each : plan_.targets) {
        if (each.key != target) {
            continue;
        }
        for (const std::size_t frame : each.frames) {
            add(QFileInfo(text_of(plan_.frames[frame].path)).fileName(), plan_.frames[frame].path);
        }
    }
}

void PipelineWindow::scope_menu(ProcessPage& page, const QPoint& point) {
    QTreeWidgetItem* item = page.scopes->itemAt(point);
    if (item == nullptr || running_) {
        return;
    }
    const std::vector<pre::Scope> scopes = scopes_of(*item);
    QMenu menu(this);
    if (page.process == pre::ProcessId::star_alignment && !scopes.empty()) {
        add_reference_choices(*menu.addMenu(tr("Reference")), scopes.back().key);
    }
    if (page.process == pre::ProcessId::calibration || page.process == pre::ProcessId::masters) {
        for (int column = 1; column <= 3; ++column) {
            if (page.process == pre::ProcessId::masters && column != 2) {
                continue;
            }
            connect(menu.addAction(tr("Choose %1...").arg(page.scopes->headerItem()->text(column))),
                    &QAction::triggered, this,
                    [this, item, column] { choose_master_menu(item, column); });
        }
    }
    if (!scopes.empty()) {
        const pre::ProcessId process = page.process;
        const pre::Scope scope = scopes.back();
        connect(menu.addAction(tr("All as for All")), &QAction::triggered, this,
                [this, process, scope] {
                    show_scope(process, scope);
                    if (ProcessPage* shown = page_of(process)) {
                        shown->form->all_as_for_all();
                    }
                });
    }
    if (!menu.isEmpty()) {
        menu.exec(page.scopes->viewport()->mapToGlobal(point));
    }
}

// Check.

void PipelineWindow::build_check_page() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("check_page"));
    check_.page = page;
    page_widgets_[Page::check] = page;
    check_.room = new QLabel(page);
    check_.room->setObjectName(QStringLiteral("room"));
    check_.room->setWordWrap(true);
    check_.view = new_tree(page, QStringLiteral("findings"), {tr("Finding"), tr("Place")});
    check_.view->header()->setStretchLastSection(false);
    check_.view->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    check_.view->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    check_.view->setWordWrap(true);
    check_.view->setUniformRowHeights(false);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    layout->addWidget(check_.room);
    layout->addWidget(check_.view, 1);
    connect(check_.view, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (item == nullptr || !item->data(0, finding_role).isValid()) {
            return;
        }
        const std::vector<pre::Finding> all = findings();
        const auto index = static_cast<std::size_t>(item->data(0, finding_role).toInt());
        if (index < all.size()) {
            go_to(all[index].place);
        }
    });
    watch_for_help(check_.view,
                   tr("What the check found: problems keep the run from starting, warnings and "
                      "notes say what may surprise. A double-click or Enter goes to the place."));
}

void PipelineWindow::refresh_check() {
    if (check_.view == nullptr) {
        return;
    }
    check_.room->setText(
        plan_.steps.empty()
            ? tr("No step is planned.")
            : tr("%n step(s) are planned. The run needs %1 on the drive of the output folder at "
                 "its peak and leaves %2.",
                 nullptr, static_cast<int>(plan_.steps.size()))
                      .arg(pipeline::bytes_text(plan_.peak_bytes),
                           pipeline::bytes_text(plan_.final_bytes)) +
                  (free_bytes_
                       ? QLatin1Char(' ') +
                             tr("%1 are free there.").arg(pipeline::bytes_text(*free_bytes_))
                       : QString()));
    check_.view->clear();
    const std::vector<pre::Finding> all = findings();
    for (const pre::Severity severity :
         {pre::Severity::problem, pre::Severity::warning, pre::Severity::note}) {
        QTreeWidgetItem* heading = nullptr;
        int count = 0;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all[i].severity != severity) {
                continue;
            }
            if (heading == nullptr) {
                heading = new QTreeWidgetItem(check_.view);
                heading->setFlags(Qt::ItemIsEnabled);
                heading->setExpanded(true);
            }
            auto* item = new QTreeWidgetItem(heading);
            item->setText(0, pipeline::finding_text(all[i]));
            item->setToolTip(0, item->text(0));
            item->setText(1, pipeline::place_name(all[i].place));
            item->setData(0, finding_role, static_cast<int>(i));
            if (severity != pre::Severity::note) {
                item->setIcon(0, line_icon(Icon::warning));
            }
            ++count;
        }
        if (heading != nullptr) {
            heading->setText(
                0, QStringLiteral("%1 (%2)").arg(pipeline::severity_heading(severity)).arg(count));
            QFont font = heading->font(0);
            font.setBold(true);
            heading->setFont(0, font);
            heading->setExpanded(true);
        }
    }
    if (all.empty()) {
        auto* item = new QTreeWidgetItem(check_.view);
        item->setText(0, tr("The check found nothing to say."));
        item->setFlags(Qt::ItemIsEnabled);
    }
}

// Run.

void PipelineWindow::build_run_page() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("run_page"));
    run_page_.page = page;
    page_widgets_[Page::run] = page;

    auto* existing_label = new QLabel(tr("Existing results"), page);
    run_page_.existing = new QComboBox(page);
    run_page_.existing->setObjectName(QStringLiteral("existing_results"));
    for (const ExistingResults each :
         {ExistingResults::fail, ExistingResults::replace, ExistingResults::skip}) {
        run_page_.existing->addItem(pipeline::existing_name(each), static_cast<int>(each));
    }
    existing_label->setBuddy(run_page_.existing);
    auto* intermediates_label = new QLabel(tr("Intermediate files"), page);
    run_page_.intermediates = new QComboBox(page);
    run_page_.intermediates->setObjectName(QStringLiteral("intermediates"));
    for (const pre::Intermediates each :
         {pre::Intermediates::remove, pre::Intermediates::keep_calibrated,
          pre::Intermediates::keep_all}) {
        run_page_.intermediates->addItem(pipeline::intermediates_name(each),
                                         static_cast<int>(each));
    }
    intermediates_label->setBuddy(run_page_.intermediates);
    auto* format_label = new QLabel(tr("Format"), page);
    run_page_.format = new QComboBox(page);
    run_page_.format->setObjectName(QStringLiteral("format"));
    run_page_.format->addItem(tr("As the frames"), -1);
    run_page_.format->addItem(QStringLiteral("FITS"), static_cast<int>(FileFormat::fits));
    run_page_.format->addItem(QStringLiteral("XISF"), static_cast<int>(FileFormat::xisf));
    format_label->setBuddy(run_page_.format);
    run_page_.compare = new QCheckBox(tr("Compare frames by content"), page);
    run_page_.compare->setObjectName(QStringLiteral("compare_content"));
    auto* settings_row = new_row();
    settings_row->addWidget(existing_label);
    settings_row->addWidget(run_page_.existing);
    settings_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    settings_row->addWidget(intermediates_label);
    settings_row->addWidget(run_page_.intermediates);
    settings_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    settings_row->addWidget(format_label);
    settings_row->addWidget(run_page_.format);
    settings_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    settings_row->addWidget(run_page_.compare);
    settings_row->addStretch(1);

    run_page_.summary = new SteadyText(page);
    run_page_.summary->setObjectName(QStringLiteral("run_summary"));
    run_page_.summary->set_least_lines(2);
    run_page_.steps = new_tree(page, QStringLiteral("steps"),
                               {tr("Step"), tr("Frames"), tr("State"), tr("Time")});
    run_page_.steps->header()->setStretchLastSection(false);
    run_page_.steps->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 4; ++column) {
        run_page_.steps->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    run_page_.report = new QPlainTextEdit(page);
    run_page_.report->setObjectName(QStringLiteral("step_report"));
    run_page_.report->setReadOnly(true);
    run_page_.report->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    run_page_.copy = new QPushButton(tr("Copy Report"), page);
    run_page_.copy->setObjectName(QStringLiteral("copy_report"));
    run_page_.show_folder = new QPushButton(tr("Show Output Folder"), page);
    run_page_.show_folder->setObjectName(QStringLiteral("show_output_folder"));
    run_page_.resume = new QPushButton(tr("Resume"), page);
    run_page_.resume->setObjectName(QStringLiteral("resume"));
    run_page_.open_results = new QPushButton(tr("Open Results"), page);
    run_page_.open_results->setObjectName(QStringLiteral("open_results"));
    // The review before integrating: the waiting stack to review and Review..., shown while the
    // last run waits for it.
    run_page_.review_label = new QLabel(tr("Stack"), page);
    run_page_.review_stack = new QComboBox(page);
    run_page_.review_stack->setObjectName(QStringLiteral("review_stack"));
    run_page_.review_stack->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    run_page_.review_label->setBuddy(run_page_.review_stack);
    {
        FrameReviewButtons::Hooks hooks;
        hooks.name = tr("Preprocessing");
        hooks.by_hand = true;
        hooks.frames = [this] { return stack_lights(chosen_review_stack()); };
        hooks.prepare = [this](FrameReviewRequest& request) {
            const auto key = chosen_review_stack();
            prepare_review(key, request);
            request.still_current = [this, key, stamps = reviews_.at(key).stamps] {
                const auto found = reviews_.find(key);
                return !running_ && found != reviews_.end() && found->second.stamps == stamps &&
                       !stack_lights(key).isEmpty();
            };
            request.accepted = [this, key] { reviewed_stack_ = key; };
        };
        hooks.leave_out = [this](const QStringList& /*rejected*/) {
            // The marks by hand of the stack shown in Frame Review, whichever is chosen now.
            return take_review(reviewed_stack_.empty() ? chosen_review_stack() : reviewed_stack_);
        };
        hooks.state = [this] {
            QString state;
            for (const std::string& light : arrangement_.left_out) {
                state += text_of(light) + QLatin1Char('\n');
            }
            return state;
        };
        hooks.keep = [this]() -> std::function<void()> {
            return [this, before = arrangement_.left_out] {
                if (!running_ && arrangement_.left_out != before) {
                    arrangement_.left_out = before;
                    arrangement_changed(true);
                }
            };
        };
        hooks.message = [this](const QString& text) { show_message(text); };
        run_page_.review = new FrameReviewButtons(std::move(hooks), page);
    }
    auto* buttons = new_row();
    buttons->addWidget(run_page_.copy);
    buttons->addWidget(run_page_.show_folder);
    buttons->addStretch(1);
    buttons->addWidget(run_page_.review_label);
    buttons->addWidget(run_page_.review_stack);
    buttons->addWidget(run_page_.review);
    buttons->addWidget(run_page_.resume);
    buttons->addWidget(run_page_.open_results);

    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    layout->addLayout(settings_row);
    layout->addWidget(run_page_.summary);
    layout->addWidget(run_page_.steps, 3);
    layout->addWidget(run_page_.report, 2);
    layout->addLayout(buttons);

    const auto run_settings_changed = [this] {
        pre::RunSettings run = arrangement_.run;
        run.existing = static_cast<ExistingResults>(run_page_.existing->currentData().toInt());
        run.intermediates =
            static_cast<pre::Intermediates>(run_page_.intermediates->currentData().toInt());
        const int format = run_page_.format->currentData().toInt();
        run.format = format < 0 ? std::nullopt : std::optional(static_cast<FileFormat>(format));
        run.compare_content = run_page_.compare->isChecked();
        set_run_settings(run);
    };
    for (QComboBox* box : {run_page_.existing, run_page_.intermediates, run_page_.format}) {
        connect(box, QOverload<int>::of(&QComboBox::activated), this, run_settings_changed);
    }
    connect(run_page_.compare, &QCheckBox::toggled, this, run_settings_changed);
    connect(run_page_.steps, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* /*item*/, QTreeWidgetItem* /*before*/) {
                if (!refreshing_) {
                    refresh_run_page();
                }
            });
    connect(run_page_.copy, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(run_shown_ ? report()
                                                      : pipeline::report_text(plan_, {}));
        show_message(tr("The report is on the clipboard."));
    });
    connect(run_page_.show_folder, &QPushButton::clicked, this, [this] {
        if (folder_opener_ && !arrangement_.output_folder.empty()) {
            folder_opener_(QDir::toNativeSeparators(output_folder()));
        }
    });
    connect(run_page_.resume, &QPushButton::clicked, this, [this] { resume(); });
    connect(run_page_.open_results, &QPushButton::clicked, this, [this] {
        const QStringList files = results();
        if (!files.isEmpty()) {
            emit open_requested(files);
        }
    });

    watch_for_help(run_page_.existing,
                   tr("Existing results: Fail keeps a run from writing over results that exist; "
                      "Replace makes every result again; Skip takes from an earlier run into the "
                      "folder every step whose frames and settings are unchanged, as the run's "
                      "record says, and makes the others and the steps that read what they make. "
                      "Skip takes results only through that record: where the folder holds "
                      "results but no trusted record, the run is refused; choose Replace or "
                      "another folder."));
    watch_for_help(run_page_.intermediates,
                   tr("Intermediate files: whether the calibrated and registered lights are "
                      "removed once nothing needs them, or kept."));
    watch_for_help(run_page_.format, tr("Format: the file format of what the run writes; as the "
                                        "frames takes the format of the frames read."));
    watch_for_help(run_page_.compare,
                   tr("Compare frames by content: the run's record knows each frame and master "
                      "added by its path, size and time of change; with this, by its content as "
                      "well, so that Skip also sees a frame replaced by another of the same size "
                      "and time. Each frame is read once more after it changed."));
    watch_for_help(run_page_.steps, tr("The steps of the plan under their processes, with their "
                                       "frames, state and time; choosing one shows its report "
                                       "below."));
    watch_for_help(run_page_.copy, tr("Copy Report: copies the report of every step."));
    watch_for_help(run_page_.show_folder,
                   tr("Show Output Folder: shows the output folder in the system's file "
                      "manager."));
    watch_for_help(run_page_.resume,
                   tr("Resume: goes on with the last run into the output folder, which was "
                      "cancelled, failed or stopped: Existing results becomes Skip, so that the "
                      "steps it finished whose frames and settings are unchanged are taken from "
                      "it and the others are made. Continue, where the run waits for the review "
                      "before integrating: goes on so, without the lights left out by hand."));
    watch_for_help(run_page_.review_stack,
                   tr("Stack: the stack whose lights Review... shows, of those the run waits "
                      "for."));
    watch_for_help(run_page_.review,
                   tr("Review...: opens Frame Review on the registered lights of the stack, with "
                      "its rules and the measures the run took. Its Leave Out leaves the lights "
                      "rejected by hand out of the stack; Undo Review takes that back."));
    watch_for_help(run_page_.open_results,
                   tr("Open Results: opens the stacks, colour images and solved results of the "
                      "last run as images."));
}

void PipelineWindow::refresh_run_page() {
    if (run_page_.steps == nullptr) {
        return;
    }
    {
        const QSignalBlocker existing(run_page_.existing);
        const QSignalBlocker intermediates(run_page_.intermediates);
        const QSignalBlocker format(run_page_.format);
        const QSignalBlocker compare(run_page_.compare);
        run_page_.existing->setCurrentIndex(
            run_page_.existing->findData(static_cast<int>(arrangement_.run.existing)));
        run_page_.intermediates->setCurrentIndex(
            run_page_.intermediates->findData(static_cast<int>(arrangement_.run.intermediates)));
        run_page_.format->setCurrentIndex(run_page_.format->findData(
            arrangement_.run.format ? static_cast<int>(*arrangement_.run.format) : -1));
        run_page_.compare->setChecked(arrangement_.run.compare_content);
    }
    const pre::Plan& shown = run_shown_ ? run_plan_ : plan_;
    const auto report_of = [&](std::size_t step) -> const pre::StepReport* {
        return run_shown_ && step < reports_.size() ? &reports_[step] : nullptr;
    };
    refreshing_ = true;
    // The tree anew where its steps changed, else its columns.
    std::size_t rows = 0;
    for (int i = 0; i < run_page_.steps->topLevelItemCount(); ++i) {
        rows += static_cast<std::size_t>(run_page_.steps->topLevelItem(i)->childCount());
    }
    const bool same = rows == shown.steps.size() && rows > 0 &&
                      run_page_.steps->topLevelItem(0)->child(0)->text(0) ==
                          pipeline::engine_text(shown.steps.front().title);
    if (!same) {
        run_page_.steps->clear();
        std::map<pre::ProcessId, QTreeWidgetItem*> processes;
        for (std::size_t i = 0; i < shown.steps.size(); ++i) {
            const pre::Step& step = shown.steps[i];
            QTreeWidgetItem*& parent = processes[step.process];
            if (parent == nullptr) {
                parent = new QTreeWidgetItem(run_page_.steps);
                parent->setText(0, pipeline::process_name(step.process));
                parent->setFlags(Qt::ItemIsEnabled);
                parent->setExpanded(true);
            }
            auto* item = new QTreeWidgetItem(parent);
            item->setText(0, pipeline::engine_text(step.title));
            item->setToolTip(0, item->text(0));
            item->setData(0, step_role, static_cast<int>(i));
            item->setText(1, QString::number(step.inputs.size()));
        }
    }
    for (QTreeWidgetItemIterator it(run_page_.steps); *it != nullptr; ++it) {
        if (!(*it)->data(0, step_role).isValid()) {
            continue;
        }
        const auto step = static_cast<std::size_t>((*it)->data(0, step_role).toInt());
        const pre::StepReport* report = report_of(step);
        const pre::StepState state = report != nullptr ? report->state : pre::StepState::waiting;
        QString text = pipeline::state_name(state);
        if (state == pre::StepState::running && step < fractions_.size()) {
            text += QStringLiteral(" %1 %").arg(std::lround(fractions_[step] * 100.0));
        }
        if (report != nullptr && !report->earlier.empty()) {
            text = pipeline::taken_state_text(report->earlier);
        }
        (*it)->setText(2, text);
        (*it)->setToolTip(2, text);
        (*it)->setIcon(2, state == pre::StepState::failed ||
                                  state == pre::StepState::done_with_failures
                              ? line_icon(Icon::warning)
                              : QIcon());
        QString time;
        if (report != nullptr && state != pre::StepState::waiting &&
            state != pre::StepState::running && report->seconds > 0.0) {
            time = duration_text(report->seconds);
        } else if (state == pre::StepState::running && step < started_.size() &&
                   started_[step].isValid()) {
            time = duration_text(static_cast<double>(started_[step].elapsed()) / 1000.0);
        }
        (*it)->setText(3, time);
    }
    refreshing_ = false;

    // The review before integrating: the stacks the last run waits for.
    const std::vector<std::string> waiting = waiting_stacks();
    {
        QStringList keys;
        for (const std::string& key : waiting) {
            keys << text_of(key);
        }
        QStringList shown_keys;
        for (int i = 0; i < run_page_.review_stack->count(); ++i) {
            shown_keys << run_page_.review_stack->itemData(i).toString();
        }
        if (keys != shown_keys) {
            const QSignalBlocker blocker(run_page_.review_stack);
            const QString chosen = run_page_.review_stack->currentData().toString();
            run_page_.review_stack->clear();
            for (const std::string& key : waiting) {
                QString title = text_of(key);
                for (const pre::PlannedStack& stack : plan_.stacks) {
                    if (stack.stack.key == key) {
                        title = pipeline::engine_text(stack.title);
                    }
                }
                run_page_.review_stack->addItem(title, text_of(key));
            }
            run_page_.review_stack->setCurrentIndex(
                std::max(0, run_page_.review_stack->findData(chosen)));
        }
        run_page_.review_label->setVisible(!waiting.empty());
        run_page_.review_stack->setVisible(!waiting.empty());
        run_page_.review->setVisible(!waiting.empty());
        run_page_.review->list_changed();
    }

    // The summary of the run.
    std::size_t done = 0;
    std::size_t current = 0;
    for (std::size_t i = 0; i < shown.steps.size(); ++i) {
        if (const pre::StepReport* report = report_of(i)) {
            if (report->state != pre::StepState::waiting &&
                report->state != pre::StepState::running) {
                ++done;
            }
            if (report->state == pre::StepState::running) {
                current = i + 1;
            }
        }
    }
    QString summary;
    if (reading_record_) {
        summary = tr("The steps are over; the record of the run is read.");
    } else if (running_ && current > 0) {
        summary = tr("Step %1 of %2: %3")
                      .arg(current)
                      .arg(shown.steps.size())
                      .arg(pipeline::engine_text(shown.steps[current - 1].title));
    } else if (running_ && done > 0) {
        // Between two steps: the step before stays named.
        summary = run_page_.summary->text();
    } else if (running_) {
        summary = tr("The run starts.");
    } else if (run_shown_ && !run_error_.isEmpty()) {
        summary = run_error_;
    } else if (!waiting.empty()) {
        summary = tr("Waiting for the review of %n stack(s), after %1 of the run. Review... shows "
                     "the lights of a stack in Frame Review; Continue goes on without the lights "
                     "left out by hand.",
                     nullptr, static_cast<int>(waiting.size()))
                      .arg(duration_text(latest_run_ ? latest_run_->seconds : 0.0));
    } else if (can_resume()) {
        summary = tr("The last run into this folder was cancelled or did not end. Resume goes on "
                     "with it: %1 of %n step(s) are taken from it, the others are made.",
                     nullptr, static_cast<int>(earlier_->steps))
                      .arg(earlier_->taken);
    } else if (run_shown_) {
        summary = message_line_->text();
    } else {
        summary = shown.steps.empty()
                      ? tr("Nothing is planned yet: add frames and choose an output folder.")
                      : tr("%n step(s) are planned into %1.", nullptr,
                           static_cast<int>(shown.steps.size()))
                            .arg(QDir::toNativeSeparators(output_folder()));
    }
    run_page_.summary->setText(summary);

    // The report of the chosen step.
    QTreeWidgetItem* chosen = run_page_.steps->currentItem();
    QString text;
    if (chosen != nullptr && chosen->data(0, step_role).isValid()) {
        const auto step = static_cast<std::size_t>(chosen->data(0, step_role).toInt());
        if (step < shown.steps.size()) {
            const pre::Step& planned = shown.steps[step];
            const pre::StepReport* report = report_of(step);
            QStringList lines;
            lines << pipeline::engine_text(planned.title);
            lines << tr("State: %1")
                         .arg(report != nullptr && !report->earlier.empty()
                                  ? pipeline::taken_state_text(report->earlier)
                                  : pipeline::state_name(report != nullptr
                                                             ? report->state
                                                             : pre::StepState::waiting));
            if (!planned.output.empty()) {
                lines << tr("Into: %1").arg(QDir::toNativeSeparators(path_text(planned.output)));
            }
            for (const std::string& note : planned.notes) {
                lines << tr("Note: %1").arg(pipeline::engine_text(note));
            }
            if (report != nullptr) {
                if (!report->summary.empty()) {
                    lines << pipeline::engine_text(report->summary);
                }
                if (!report->reason.empty()) {
                    lines << pipeline::engine_text(report->reason);
                }
                for (const std::string& failure : report->failures) {
                    lines << tr("Failed: %1").arg(pipeline::report_line_text(failure));
                }
                for (const std::string& warning : report->warnings) {
                    lines << tr("Warning: %1").arg(pipeline::report_line_text(warning));
                }
                for (const std::string& detail : report->details) {
                    lines << QStringLiteral("  ") + pipeline::engine_text(detail);
                }
            }
            text = lines.join(QLatin1Char('\n'));
        }
    }
    if (run_page_.report->toPlainText() != text) {
        run_page_.report->setPlainText(text);
    }
    run_page_.copy->setEnabled(!shown.steps.empty());
    run_page_.show_folder->setEnabled(!arrangement_.output_folder.empty());
    run_page_.open_results->setEnabled(!running_ && run_shown_ && !results().isEmpty());
    // One way to go on: Continue where the run waits for the review, else Resume.
    run_page_.resume->setText(waiting.empty() ? tr("Resume") : tr("Continue"));
    run_page_.resume->setEnabled(can_resume() || (!running_ && !waiting.empty()));
    run_page_.resume->setToolTip(
        !waiting.empty() ? tr("Goes on with the run after the review: the steps before are taken "
                              "from it, the stacks are integrated without the lights left out by "
                              "hand.")
        : can_resume()   ? QString()
                         : tr("There is no run into the output folder that was cancelled or did "
                                "not end."));
}

} // namespace starbench::app
