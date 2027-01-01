// SPDX-License-Identifier: GPL-3.0-or-later

// The dialog of Edit › Settings: the history folder, the memory budget and the disk budget of
// the history, and below them the memory budget of the layer composites of all open images
// (render_cache_budget.h), each with one sentence that says what it does, and on tabs of their
// own what the tool panel lists (tool_panel_settings.h) and the accent colour of the look
// (appearance_panel.h).

#pragma once

#include "settings.h"

#include <QDialog>

#include <vector>

class QCheckBox;
class QDialogButtonBox;
class QTabWidget;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace starbench::app {

class SettingsDialog : public QDialog {
    Q_OBJECT

  public:
    /// A dialog that shows the stored settings; OK stores what it shows.
    explicit SettingsDialog(Settings& settings, QWidget* parent = nullptr);

    /// The choice as the dialog shows it.
    [[nodiscard]] HistoryChoice choice() const;
    /// Shows a choice.
    void show_choice(const HistoryChoice& choice);

    /// Asks for the folder with a folder dialog.
    void choose_folder();

    /// Adds a tab with the given title for the settings of another part of the program, and
    /// makes the dialog as high as its highest tab needs, within the screen (a higher tab
    /// scrolls). The part stores its settings on
    /// accepted().
    void add_part(const QString& title, QWidget* part);

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    void store();
    /// Adds a page as a tab that scrolls when the dialog cannot be as high as it needs.
    void add_page(const QString& title, QWidget* page);
    /// As high as the highest tab needs, within the screen.
    void fit_height();
    void update_enabled();

    Settings& settings_;
    QTabWidget* tabs_;
    QDialogButtonBox* buttons_ = nullptr;
    /// The pages of the tabs, each inside its scroll area.
    std::vector<QWidget*> pages_;
    QCheckBox* use_folder_;
    QLineEdit* folder_;
    QPushButton* choose_;
    QLabel* this_run_;
    QDoubleSpinBox* memory_;
    QDoubleSpinBox* disk_;
    /// The render cache budget in GiB; 0 shows "Automatic".
    QDoubleSpinBox* render_cache_;
    QCheckBox* scale_data_numbers_;
    QCheckBox* preview_on_opening_;
    QCheckBox* keep_process_icons_;
};

} // namespace starbench::app
