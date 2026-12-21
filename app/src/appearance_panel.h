// SPDX-License-Identifier: GPL-3.0-or-later

// The part of Edit › Settings for the look: the theme, dark or light, and the accent colour, teal
// or violet (the themes and accent schemes of style.h); the background of the workspace, the logo
// or the plain surface (workspace_background.h); whether the program shows its start picture
// (start_picture.h); whether a long step that ends in the background is announced
// (step_activity.h); the language of the texts (language.h); and, under Files, what answers
// where the program asks for files or a folder: the File Browser or the system's file dialog
// (file_dialogs.h). The theme, the accent and the background apply to every open window as soon
// as they are chosen, so that they can be judged before OK; OK stores the choices (store) and
// Cancel puts the stored ones back (restore). The start picture and the language apply at the
// next start.

#pragma once

#include "language.h"
#include "style.h"
#include "workspace_background.h"

#include <QWidget>

class QCheckBox;
class QComboBox;

namespace starbench::app {

class Settings;

class AppearancePanel : public QWidget {
    Q_OBJECT

  public:
    explicit AppearancePanel(Settings& settings, QWidget* parent = nullptr);

    /// The theme the panel shows.
    [[nodiscard]] Theme theme_choice() const;
    /// The scheme the panel shows.
    [[nodiscard]] AccentScheme choice() const;
    /// The background the panel shows.
    [[nodiscard]] WorkspaceBackground background_choice() const;
    /// Whether the panel shows the start picture switched on.
    [[nodiscard]] bool start_picture_choice() const;
    /// Whether the panel shows the notice of long steps switched on.
    [[nodiscard]] bool notify_long_steps_choice() const;
    /// The language the panel shows.
    [[nodiscard]] Language language_choice() const;

    /// Whether the panel shows the system's file dialog chosen.
    [[nodiscard]] bool system_dialog_choice() const;
    /// Stores the choices the panel shows.
    void store();
    /// Uses the stored theme, scheme and background again and shows the stored choices.
    void restore();

  private:
    void show_theme(Theme theme);
    void show_choice(AccentScheme scheme);
    void show_background(WorkspaceBackground background);
    void show_chooser();
    void show_language(Language language);

    Settings& settings_;
    QComboBox* theme_;
    QComboBox* accent_;
    QComboBox* background_;
    QCheckBox* start_picture_;
    QCheckBox* notify_long_steps_;
    QComboBox* chooser_;
    QComboBox* language_;
};

} // namespace starbench::app
