// SPDX-License-Identifier: GPL-3.0-or-later

// The part of Edit › Settings for the tool panel (tool_panel.h): every process and command in the
// groups of the panel, each with a check box that says whether the panel lists it. The box of a
// group's title switches all its entries. An entry without a tick is hidden from the panel only
// (HiddenProcesses in process_catalogue.h): its search and the menus still have it. OK
// stores the choice (store); Cancel leaves it as it was.

#pragma once

#include <QWidget>

class QSettings;
class QTreeWidget;

namespace starbench::app {

class ToolPanelSettings : public QWidget {
    Q_OBJECT

  public:
    /// store is where the tool panel keeps its lists.
    explicit ToolPanelSettings(QSettings& store, QWidget* parent = nullptr);

    /// Stores what the list shows.
    void store();

  private:
    /// Ticks every entry.
    void show_all();

    QSettings& store_;
    QTreeWidget* list_;
};

} // namespace starbench::app
