// SPDX-License-Identifier: GPL-3.0-or-later

#include "appearance_panel.h"

#include "file_dialogs.h"
#include "settings.h"
#include "spacing.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLocale>
#include <QVBoxLayout>

namespace starbench::app {

namespace {

QLabel* explanation(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

} // namespace

AppearancePanel::AppearancePanel(Settings& settings, QWidget* parent)
    : QWidget(parent), settings_(settings) {
    setObjectName(QStringLiteral("appearance_panel"));
    auto* group = new QGroupBox(tr("Appearance"), this);
    theme_ = new QComboBox(group);
    theme_->setObjectName(QStringLiteral("theme"));
    theme_->addItem(tr("Dark"), QVariant::fromValue(static_cast<int>(Theme::dark)));
    theme_->addItem(tr("Light"), QVariant::fromValue(static_cast<int>(Theme::light)));
    show_theme(settings_.theme());
    // At once, as the accent below.
    connect(theme_, &QComboBox::currentIndexChanged, this, [this] { set_theme(theme_choice()); });

    accent_ = new QComboBox(group);
    accent_->setObjectName(QStringLiteral("accent_scheme"));
    accent_->addItem(tr("Teal"), QVariant::fromValue(static_cast<int>(AccentScheme::teal)));
    accent_->addItem(tr("Violet"), QVariant::fromValue(static_cast<int>(AccentScheme::violet)));
    show_choice(settings_.accent());
    // At once, so that the colour can be judged on the windows before OK.
    connect(accent_, &QComboBox::currentIndexChanged, this,
            [this] { set_accent_scheme(choice()); });

    background_ = new QComboBox(group);
    background_->setObjectName(QStringLiteral("workspace_background"));
    background_->addItem(tr("Logo"),
                         QVariant::fromValue(static_cast<int>(WorkspaceBackground::logo)));
    background_->addItem(tr("Plain"),
                         QVariant::fromValue(static_cast<int>(WorkspaceBackground::plain)));
    show_background(settings_.workspace_background());
    connect(background_, &QComboBox::currentIndexChanged, this,
            [this] { set_workspace_background(background_choice()); });

    start_picture_ = new QCheckBox(tr("Show the start picture"), group);
    start_picture_->setObjectName(QStringLiteral("start_picture"));
    start_picture_->setChecked(settings_.start_picture());

    notify_long_steps_ = new QCheckBox(tr("Announce long steps that end in the background"), group);
    notify_long_steps_->setObjectName(QStringLiteral("notify_long_steps"));
    notify_long_steps_->setChecked(settings_.notify_long_steps());

    language_ = new QComboBox(group);
    language_->setObjectName(QStringLiteral("language"));
    // The languages by their own names, and the system's choice with the language it comes to.
    language_->addItem(
        tr("System (%1)")
            .arg(language_name(language_in_use(Language::system, QLocale::system().uiLanguages()))),
        QVariant::fromValue(static_cast<int>(Language::system)));
    for (const Language language : {Language::english, Language::german}) {
        language_->addItem(language_name(language),
                           QVariant::fromValue(static_cast<int>(language)));
    }
    show_language(settings_.language());

    auto* form = new QFormLayout(group);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setVerticalSpacing(spacing::form_rows);
    form->addRow(tr("Theme:"), theme_);
    form->addRow(explanation(
        tr("Dark or light panels, bars and controls. The workspace, where images are judged, "
           "stays a neutral grey darker than the panels: near black in Dark, a mid grey in "
           "Light. A choice shows in every window at once; OK keeps it."),
        group));
    form->addRow(tr("Accent colour:"), accent_);
    form->addRow(explanation(
        tr("The colour that marks the active tool, the selection, previews, keyboard focus and "
           "the main button of a window. A choice shows in every window at once; OK keeps it."),
        group));
    form->addRow(tr("Workspace background:"), background_);
    form->addRow(explanation(tr("Logo shows the program's logo on the workspace, in a grey "
                                "just above it, and how to open an image while none is "
                                "open."),
                             group));
    form->addRow(start_picture_);
    form->addRow(explanation(tr("A picture with the logo and what is being loaded while the "
                                "program starts."),
                             group));
    form->addRow(notify_long_steps_);
    form->addRow(explanation(tr("When a step that ran for 10 seconds or more ends while another "
                                "program is in front, the program's entry in the taskbar asks "
                                "for attention and a notification of the system says how the "
                                "step ended."),
                             group));
    form->addRow(tr("Language:"), language_);
    form->addRow(explanation(
        tr("The language of the program's texts. System uses the language of this computer "
           "where the program has it, English otherwise. A choice applies at the next start."),
        group));

    auto* files = new QGroupBox(tr("Files"), this);
    chooser_ = new QComboBox(files);
    chooser_->setObjectName(QStringLiteral("file_chooser"));
    chooser_->addItem(tr("The File Browser"), false);
    chooser_->addItem(tr("The system's file dialog"), true);
    show_chooser();
    auto* files_form = new QFormLayout(files);
    files_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    files_form->setVerticalSpacing(spacing::form_rows);
    files_form->addRow(tr("Choose files with:"), chooser_);
    files_form->addRow(explanation(
        tr("What opens wherever the program asks for files, a folder or a program: to open "
           "and save images, add frames, choose output folders, masters, curves, arrangements, "
           "process icons and external tools. The File Browser shows what the headers say and "
           "a preview, and keeps Favourites; the system's dialog is the one other programs "
           "show."),
        files));
    if (file_dialogs::in_sandbox()) {
        auto* sandbox = explanation(
            tr("The program runs in a sandbox, whose way to your files is the system's dialog: "
               "it is the default here. The File Browser shows only the folders the sandbox "
               "lets the program see."),
            files);
        sandbox->setObjectName(QStringLiteral("sandbox_note"));
        files_form->addRow(sandbox);
    }

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing::sections);
    layout->addWidget(group);
    layout->addWidget(files);
}

bool AppearancePanel::system_dialog_choice() const { return chooser_->currentData().toBool(); }

void AppearancePanel::show_chooser() {
    chooser_->setCurrentIndex(
        file_dialogs::chooser(&settings_.store()) == file_dialogs::Chooser::system_dialog ? 1 : 0);
}

Theme AppearancePanel::theme_choice() const {
    return static_cast<Theme>(theme_->currentData().toInt());
}

AccentScheme AppearancePanel::choice() const {
    return static_cast<AccentScheme>(accent_->currentData().toInt());
}

WorkspaceBackground AppearancePanel::background_choice() const {
    return static_cast<WorkspaceBackground>(background_->currentData().toInt());
}

bool AppearancePanel::start_picture_choice() const { return start_picture_->isChecked(); }

bool AppearancePanel::notify_long_steps_choice() const { return notify_long_steps_->isChecked(); }

Language AppearancePanel::language_choice() const {
    return static_cast<Language>(language_->currentData().toInt());
}

void AppearancePanel::store() {
    settings_.set_theme(theme_choice());
    settings_.set_accent(choice());
    settings_.set_workspace_background(background_choice());
    settings_.set_start_picture(start_picture_choice());
    settings_.set_notify_long_steps(notify_long_steps_choice());
    // Stored once it differs from what applies, so that the default follows the place the
    // program runs in until the user chooses.
    const auto chosen = system_dialog_choice() ? file_dialogs::Chooser::system_dialog
                                               : file_dialogs::Chooser::file_browser;
    if (chosen != file_dialogs::chooser(&settings_.store())) {
        file_dialogs::set_chooser(settings_.store(), chosen);
    }
    settings_.set_language(language_choice());
}

void AppearancePanel::restore() {
    const Theme stored_theme = settings_.theme();
    set_theme(stored_theme);
    show_theme(stored_theme);
    const AccentScheme stored = settings_.accent();
    set_accent_scheme(stored);
    show_choice(stored);
    const WorkspaceBackground background = settings_.workspace_background();
    set_workspace_background(background);
    show_background(background);
    start_picture_->setChecked(settings_.start_picture());
    notify_long_steps_->setChecked(settings_.notify_long_steps());
    show_chooser();
    show_language(settings_.language());
}

void AppearancePanel::show_theme(Theme theme) {
    const int index = theme_->findData(QVariant::fromValue(static_cast<int>(theme)));
    if (index >= 0) {
        theme_->setCurrentIndex(index);
    }
}

void AppearancePanel::show_choice(AccentScheme scheme) {
    const int index = accent_->findData(QVariant::fromValue(static_cast<int>(scheme)));
    if (index >= 0) {
        accent_->setCurrentIndex(index);
    }
}

void AppearancePanel::show_background(WorkspaceBackground background) {
    const int index = background_->findData(QVariant::fromValue(static_cast<int>(background)));
    if (index >= 0) {
        background_->setCurrentIndex(index);
    }
}

void AppearancePanel::show_language(Language language) {
    const int index = language_->findData(QVariant::fromValue(static_cast<int>(language)));
    if (index >= 0) {
        language_->setCurrentIndex(index);
    }
}

} // namespace starbench::app
