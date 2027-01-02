// SPDX-License-Identifier: GPL-3.0-or-later

// The panel of the process icons: the icons of the workspace (ProcessIcons) once more, as a list
// in a side panel, for when the windows cover the workspace or the panel floats on a second
// screen. Hidden at first; View › Process Icons shows it. There is one set of icons: what is
// added, renamed, moved, selected or deleted in one place is so in the other.
//
// The rows are in the reading order of the workspace (ProcessIcons::in_reading_order), the order
// in which several icons are applied. A row gives the symbol and the name of the icon, quiet at
// its right the process or command where the name does not say it, and, while several are
// selected, the place in that order. The tooltip and the status line say of a row what they say
// of an icon on the workspace.
//
// Double-click and Return open the icon as a double-click on the workspace does; F2 renames it in
// its row, Delete deletes the selected ones, Ctrl+D copies them, and the context menu is that of
// the workspace (ProcessIconWorkspace::context_menu). Rows are dragged as icons are: onto an image
// window they are applied, onto a process window they set it. Dropped on the workspace the icons
// move there; they are not copied. The panel takes what makes a new icon: a process of the tool
// panel and the button Keep as Icon, in a free place, and files of icons, at the places they
// give. Icons of the workspace are in it already, so it does not take them.

#pragma once

#include "process_icons.h"

#include <QPointer>
#include <QSize>
#include <QWidget>

#include <functional>
#include <vector>

class QDrag;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace starbench::app {

class ElidedLabel;
class PanelHeader;
class ProcessIconWorkspace;

class ProcessIconPanel : public QWidget {
    Q_OBJECT

  public:
    /// The panel for the icons of the workspace.
    explicit ProcessIconPanel(ProcessIconWorkspace& workspace, QWidget* parent = nullptr);

    [[nodiscard]] bool expanded() const noexcept { return expanded_; }
    /// Folds the panel or unfolds it; its dock widget shows it folded. A click on the header
    /// does the one or the other.
    void set_expanded(bool expanded);
    /// The header, which the main window makes the title bar of the panel's dock widget.
    [[nodiscard]] PanelHeader* header() const noexcept { return header_; }
    [[nodiscard]] QSize sizeHint() const override;

    /// The icons of the rows, from the top.
    [[nodiscard]] std::vector<ProcessIcons::Id> rows() const;
    /// The row of the icon, or null.
    [[nodiscard]] QTreeWidgetItem* row_of(ProcessIcons::Id id) const;
    /// The selected icons in the order of the rows.
    [[nodiscard]] std::vector<ProcessIcons::Id> selected() const;
    /// Renames the icon in its row, as F2 does.
    void start_rename(ProcessIcons::Id id);

    /// Runs a drag and returns the action it ended with; QDrag::exec unless set otherwise. Tests
    /// set their own, which deliver the drop as Qt would and return.
    using DragRunner = std::function<Qt::DropAction(QDrag& drag)>;
    static void set_drag_runner(DragRunner runner);

    // The parts of the panel, for tests.
    [[nodiscard]] QTreeWidget* list() const noexcept;
    [[nodiscard]] ElidedLabel* empty_label() const noexcept { return empty_label_; }

  signals:
    void expanded_changed(bool expanded);
    /// What the row under the pointer is, for the status line; empty when there is none.
    void explanation_changed(const QString& text);

  protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

  private:
    class List;

    /// The icon of a row.
    [[nodiscard]] static ProcessIcons::Id icon_of(const QTreeWidgetItem& row);
    /// Whether the data makes new icons here: not icons that are in the list already.
    [[nodiscard]] bool takes(const QDropEvent& event) const;
    /// Takes the drag or not; what it takes marks the panel, and the status line says what
    /// letting go does, until end_drop_mark.
    void drag_over(QDropEvent& event);
    void end_drop_mark();
    /// Opens the workspace's menu for the icons, or for its background; its Rename is in the row.
    void popup_menu(const std::vector<ProcessIcons::Id>& ids, QPoint at);
    /// Brings the rows up to date with the icons, in place: the selection, the place of the list
    /// and a name being edited stay.
    void update_rows();
    /// Selects the rows of the selected icons, and numbers them if there are several.
    void update_selection();
    /// The name edited in a row goes to the icon.
    void take_name(QTreeWidgetItem* row);

    QPointer<ProcessIconWorkspace> workspace_;
    /// The icons, which go with the workspace.
    QPointer<ProcessIcons> icons_;
    QWidget* content_;
    PanelHeader* header_;
    QStackedWidget* pages_;
    List* list_;
    ElidedLabel* empty_label_;
    /// The mark of a drag that would be taken.
    QWidget* drop_mark_;
    bool expanded_ = true;
    /// While the rows are brought up to date, what they report is not the user's.
    bool updating_ = false;
    /// While a choice made in the list goes to the icons.
    bool choosing_ = false;
};

} // namespace starbench::app
