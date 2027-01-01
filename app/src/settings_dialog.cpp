// SPDX-License-Identifier: GPL-3.0-or-later

#include "settings_dialog.h"

#include "appearance_panel.h"
#include "file_dialogs.h"
#include "numbers.h"
#include "spacing.h"
#include "tool_panel_settings.h"

#include <starbench/document.h>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>

namespace starbench::app {

namespace {

constexpr int dialog_width = 560;
/// The most of the screen's height the dialog takes; beyond it the tabs scroll.
constexpr double most_screen_share = 0.85;

constexpr double gib = 1024.0 * 1024.0 * 1024.0;

double to_gib(std::size_t bytes) { return static_cast<double>(bytes) / gib; }

std::size_t from_gib(double value) { return static_cast<std::size_t>(std::llround(value * gib)); }

/// GiB as the spin boxes write them, with as many decimals as they show.
QString gib_text(std::size_t bytes, int decimals = 1) {
    return number_locale().toString(to_gib(bytes), 'f', decimals);
}

/// A sentence below a control, in the width of the dialog.
QLabel* explanation(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QDoubleSpinBox* gib_box(const QString& name, double maximum, QWidget* parent) {
    auto* box = new DecimalSpinBox(parent);
    box->setObjectName(name);
    box->setDecimals(1);
    box->setRange(0.1, maximum);
    box->setSingleStep(0.5);
    box->setSuffix(QStringLiteral(" GiB"));
    box->setAccelerated(true);
    return box;
}

} // namespace

SettingsDialog::SettingsDialog(Settings& settings, QWidget* parent)
    : QDialog(parent), settings_(settings) {
    setObjectName(QStringLiteral("settings_dialog"));
    setWindowTitle(tr("Settings"));
    const HistoryChoice defaults = settings_.default_history();

    auto* history = new QGroupBox(tr("History"), this);

    use_folder_ = new QCheckBox(tr("Keep older states in a folder"), history);
    use_folder_->setObjectName(QStringLiteral("use_history_folder"));
    folder_ = new QLineEdit(history);
    folder_->setObjectName(QStringLiteral("history_folder"));
    folder_->setPlaceholderText(QDir::toNativeSeparators(defaults.folder));
    choose_ = new QPushButton(tr("Choose..."), history);
    choose_->setObjectName(QStringLiteral("choose_history_folder"));
    connect(choose_, &QPushButton::clicked, this, &SettingsDialog::choose_folder);
    connect(use_folder_, &QCheckBox::toggled, this, &SettingsDialog::update_enabled);
    auto* folder_row = new QHBoxLayout;
    // Its own spacing: a form whose rows and columns differ gives a row inside it none.
    folder_row->setSpacing(spacing::related);
    folder_row->addWidget(folder_, 1);
    folder_row->addWidget(choose_);

    this_run_ = explanation(QString(), history);
    this_run_->setObjectName(QStringLiteral("history_folder_of_this_run"));
    if (const auto& run = settings_.folder_of_this_run()) {
        this_run_->setText(
            *run ? tr("For this run, the command line sets the folder to %1; the folder chosen "
                      "here applies from the next start without that option.")
                       .arg(QDir::toNativeSeparators(**run))
                 : tr("For this run, the command line turns the folder off; the folder chosen "
                      "here applies from the next start without that option."));
    } else {
        this_run_->hide();
    }

    const std::size_t physical = physical_memory();
    memory_ = gib_box(QStringLiteral("history_memory_budget"),
                      physical > 0 ? std::max(1.0, to_gib(physical)) : 1024.0, history);
    disk_ = gib_box(QStringLiteral("history_disk_budget"), 100000.0, history);
    disk_->setMinimum(1.0);
    disk_->setDecimals(0);
    disk_->setSingleStep(1.0);

    auto* layout = new QFormLayout(history);
    layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->setVerticalSpacing(spacing::form_rows);
    layout->addRow(use_folder_);
    layout->addRow(tr("Folder:"), folder_row);
    layout->addRow(explanation(
        tr("Older states that cannot be recomputed quickly are written to this folder, so that "
           "undo reaches further, and deleted as soon as no open image needs them."),
        history));
    layout->addRow(this_run_);
    layout->addRow(tr("Memory:"), memory_);
    layout->addRow(explanation(
        tr("The histories of all open images keep earlier states in this much memory before "
           "they recompute them or write them to the folder (default %1 GiB, a quarter of this "
           "computer's memory).")
            .arg(gib_text(defaults.memory_budget)),
        history));
    layout->addRow(tr("Disk space:"), disk_);
    layout->addRow(explanation(tr("The folder holds at most this much; beyond it, the states "
                                  "used least recently are deleted from it (default %1 GiB).")
                                   .arg(gib_text(defaults.disk_budget, 0)),
                               history));

    // The composites of the layers, which share the page with the history as the other use of
    // memory that the user can set.
    auto* composites = new QGroupBox(tr("Layer Composites"), this);
    const std::size_t memory = settings_.physical_memory();
    render_cache_ = gib_box(QStringLiteral("render_cache_budget"),
                            memory > 0 ? std::max(1.0, to_gib(memory)) : 1024.0, composites);
    render_cache_->setMinimum(0.0);
    render_cache_->setSpecialValueText(tr("Automatic"));
    const std::optional<std::size_t> chosen_budget = settings_.render_cache_choice();
    render_cache_->setValue(chosen_budget ? to_gib(*chosen_budget) : 0.0);
    auto* composites_layout = new QFormLayout(composites);
    composites_layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    composites_layout->setVerticalSpacing(spacing::form_rows);
    composites_layout->addRow(tr("Memory:"), render_cache_);
    composites_layout->addRow(explanation(
        tr("The composites up to each layer of all open images are kept in this much memory, so "
           "that changing, showing or hiding a layer computes only the layers above it. "
           "Automatic takes a quarter of this computer's memory, at least %1 GiB (now %2 GiB); "
           "the image in front keeps its composites first.")
            .arg(gib_text(Document::default_render_cache_limit, 0),
                 gib_text(automatic_render_cache_budget(memory))),
        composites));

    const HistoryUsage usage = settings_.storage().usage();
    auto* in_use = explanation(tr("In use now: %1 GiB of memory and %2 GiB in the folder.")
                                   .arg(gib_text(usage.memory, 2), gib_text(usage.disk, 2)),
                               this);
    in_use->setObjectName(QStringLiteral("history_in_use"));

    buttons_ = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
    connect(buttons_, &QDialogButtonBox::accepted, this, [this] {
        store();
        accept();
    });
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    // The updates are put back by UpdateChecker::extend.
    buttons_->button(QDialogButtonBox::RestoreDefaults)
        ->setToolTip(tr("Puts back the history settings, the memory for layer composites, the "
                        "scaling of data numbers and the choices for updates. The other settings "
                        "stay as they are."));
    connect(buttons_->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this,
            [this] {
                show_choice(settings_.default_history());
                render_cache_->setValue(0.0);
                scale_data_numbers_->setChecked(true);
            });

    // One tab per part, so that the dialog stays low enough for a small screen.
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("settings_tabs"));
    auto* main = new QVBoxLayout(this);
    main->setSpacing(spacing::sections);
    main->addWidget(tabs_);
    main->addWidget(buttons_);

    // Wide enough for a folder path, and as high as the wrapped sentences need at that width.
    setMinimumWidth(dialog_width);
    resize(dialog_width, height());

    auto* page = new QWidget(tabs_);
    auto* page_layout = new QVBoxLayout(page);
    page_layout->setSpacing(spacing::sections);
    page_layout->addWidget(history);
    page_layout->addWidget(in_use);
    page_layout->addWidget(composites);
    page_layout->addStretch(1);
    add_page(tr("History"), page);
    show_choice(settings_.history());

    // How files are read.
    auto* files = new QGroupBox(tr("Opening Files"), this);
    scale_data_numbers_ =
        new QCheckBox(tr("Scale data numbers in floating-point files to 0 to 1"), files);
    scale_data_numbers_->setObjectName(QStringLiteral("scale_data_numbers"));
    scale_data_numbers_->setChecked(settings_.scale_data_numbers());
    auto* files_layout = new QVBoxLayout(files);
    files_layout->addWidget(scale_data_numbers_);
    files_layout->addWidget(explanation(
        tr("Some programs and capture software store counts of 0 to 65535 as floating-point "
           "numbers. When more than half of the samples of such a file lie above 1, the "
           "brightness of white, opening divides them all by 65535 and says so in the console. "
           "Switched off, they stay as stored, and the stretches and Curves refuse the image."),
        files));
    add_part(tr("Files"), files);

    // How a process window opens.
    auto* windows = new QGroupBox(tr("Process Windows"), this);
    preview_on_opening_ =
        new QCheckBox(tr("Switch on Preview when a process window opens"), windows);
    preview_on_opening_->setObjectName(QStringLiteral("preview_on_opening"));
    preview_on_opening_->setChecked(settings_.preview_on_opening());
    auto* windows_layout = new QVBoxLayout(windows);
    windows_layout->addWidget(preview_on_opening_);
    windows_layout->addWidget(explanation(
        tr("The image then shows at once what the process would do; nothing changes until Apply. "
           "An image has one preview at a time, so the window opened last takes it over. Crop "
           "opens without it, since its frame is dragged on the image itself, and so do your "
           "scripts and a step opened from the history, whose effect the image shows already. "
           "Switched off, every window waits for its Preview switch."),
        windows));

    // Whether the process icons outlive the run.
    auto* icons = new QGroupBox(tr("Process Icons"), this);
    keep_process_icons_ = new QCheckBox(tr("Keep the process icons between runs"), icons);
    keep_process_icons_->setObjectName(QStringLiteral("keep_process_icons"));
    keep_process_icons_->setChecked(settings_.keep_process_icons());
    auto* icons_layout = new QVBoxLayout(icons);
    icons_layout->addWidget(keep_process_icons_);
    icons_layout->addWidget(explanation(
        tr("Switched off, the program starts with an empty workspace, and File > Save Process "
           "Icons... and Load Process Icons... keep and bring back icons. Switched on, the "
           "icons on the workspace are written to your data folder as they change and are "
           "there again at the next start. Switching it on keeps the icons the workspace holds "
           "then, in place of those kept before; with an empty workspace, those kept before "
           "stay until the first icon is made."),
        icons));
    auto* workspace = new QWidget(this);
    auto* workspace_layout = new QVBoxLayout(workspace);
    workspace_layout->setContentsMargins(0, 0, 0, 0);
    workspace_layout->setSpacing(spacing::sections);
    workspace_layout->addWidget(windows);
    workspace_layout->addWidget(icons);
    add_part(tr("Workspace"), workspace);

    // What the tool panel lists. The list takes the height that the other tabs give the dialog.
    auto* tool_panel = new ToolPanelSettings(settings_.store(), this);
    connect(this, &QDialog::accepted, tool_panel, &ToolPanelSettings::store);
    auto* tool_panel_page = new QWidget(tabs_);
    auto* tool_panel_layout = new QVBoxLayout(tool_panel_page);
    tool_panel_layout->addWidget(tool_panel);
    add_page(tr("Tool Panel"), tool_panel_page);

    // The accent colour, which applies as it is chosen: OK keeps it, Cancel puts the stored one
    // back.
    auto* appearance = new AppearancePanel(settings_, this);
    connect(this, &QDialog::accepted, appearance, &AppearancePanel::store);
    connect(this, &QDialog::rejected, appearance, &AppearancePanel::restore);
    add_part(tr("Appearance"), appearance);
}

void SettingsDialog::add_part(const QString& title, QWidget* part) {
    auto* page = new QWidget(tabs_);
    auto* page_layout = new QVBoxLayout(page);
    page_layout->setSpacing(spacing::sections);
    page_layout->addWidget(part);
    page_layout->addStretch(1);
    add_page(title, page);
}

void SettingsDialog::add_page(const QString& title, QWidget* page) {
    // A tab scrolls where the screen is too low for it: squeezed rows are worse to read than
    // rows out of sight.
    auto* scroll = new QScrollArea(tabs_);
    scroll->setObjectName(QStringLiteral("settings_page"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    tabs_->addTab(scroll, title);
    pages_.push_back(page);
    fit_height();
}

void SettingsDialog::showEvent(QShowEvent* event) {
    // What the rows need is known for certain only with the fonts and the style of the screen
    // the dialog is shown on.
    fit_height();
    QDialog::showEvent(event);
}

void SettingsDialog::fit_height() {
    const QMargins margins = layout()->contentsMargins();
    const int frame = style()->pixelMetric(QStyle::PM_DefaultFrameWidth, nullptr, tabs_);
    // Wide enough for the widest tab beside its scroll bar: a page is not made narrower than
    // its rows need, and what did not fit would be cut off at the right.
    int widest = 0;
    for (const QWidget* page : pages_) {
        widest = std::max(widest, page->minimumSizeHint().width());
    }
    const int needed_width = widest + style()->pixelMetric(QStyle::PM_ScrollBarExtent) +
                             margins.left() + margins.right() + 2 * frame;
    if (needed_width > minimumWidth()) {
        setMinimumWidth(needed_width);
    }
    if (needed_width > width()) {
        resize(needed_width, height());
    }
    const int inner = width() - margins.left() - margins.right() - 2 * frame;
    int content = 0;
    for (const QWidget* page : pages_) {
        content = std::max(content, page->layout()->totalHeightForWidth(inner));
    }
    const int chrome = margins.top() + margins.bottom() + layout()->spacing() +
                       buttons_->sizeHint().height() + tabs_->tabBar()->sizeHint().height() +
                       2 * frame;
    // As high as the highest tab needs, but never higher than the screen allows.
    const QScreen* shown = screen() != nullptr ? screen() : QGuiApplication::primaryScreen();
    const int most = shown != nullptr
                         ? static_cast<int>(most_screen_share * shown->availableGeometry().height())
                         : content + chrome;
    resize(width(), std::min(content + chrome, most));
}

HistoryChoice SettingsDialog::choice() const {
    HistoryChoice choice;
    choice.use_folder = use_folder_->isChecked();
    choice.folder = folder_->text().trimmed().isEmpty()
                        ? settings_.default_history().folder
                        : QDir::fromNativeSeparators(folder_->text().trimmed());
    choice.memory_budget = from_gib(memory_->value());
    choice.disk_budget = from_gib(disk_->value());
    return choice;
}

void SettingsDialog::show_choice(const HistoryChoice& choice) {
    use_folder_->setChecked(choice.use_folder);
    folder_->setText(QDir::toNativeSeparators(choice.folder));
    // The start of the path is the part that tells where it is.
    folder_->setCursorPosition(0);
    memory_->setValue(to_gib(choice.memory_budget));
    disk_->setValue(to_gib(choice.disk_budget));
    update_enabled();
}

void SettingsDialog::choose_folder() {
    const QString chosen = file_dialogs::choose_folder(this, tr("History Folder"), choice().folder);
    if (!chosen.isEmpty()) {
        folder_->setText(QDir::toNativeSeparators(chosen));
    }
}

void SettingsDialog::store() {
    HistoryChoice chosen = choice();
    // Values the spin boxes show rounded stay as they were, so that OK without a change changes
    // nothing.
    const HistoryChoice stored = settings_.history();
    if (std::abs(to_gib(stored.memory_budget) - memory_->value()) < 0.05) {
        chosen.memory_budget = stored.memory_budget;
    }
    if (std::abs(to_gib(stored.disk_budget) - disk_->value()) < 0.5) {
        chosen.disk_budget = stored.disk_budget;
    }
    settings_.set_history(chosen);
    // The budget of the layer composites: Automatic at 0, and at least the least budget.
    const std::optional<std::size_t> stored_budget = settings_.render_cache_choice();
    std::optional<std::size_t> budget;
    if (render_cache_->value() > 0.0) {
        budget = std::max(from_gib(render_cache_->value()), Settings::least_render_cache_budget);
        if (stored_budget && std::abs(to_gib(*stored_budget) - render_cache_->value()) < 0.05) {
            budget = stored_budget;
        }
    }
    if (budget != stored_budget) {
        settings_.set_render_cache_choice(budget);
    }
    settings_.set_scale_data_numbers(scale_data_numbers_->isChecked());
    settings_.set_preview_on_opening(preview_on_opening_->isChecked());
    settings_.set_keep_process_icons(keep_process_icons_->isChecked());
}

void SettingsDialog::update_enabled() {
    folder_->setEnabled(use_folder_->isChecked());
    choose_->setEnabled(use_folder_->isChecked());
}

} // namespace starbench::app
