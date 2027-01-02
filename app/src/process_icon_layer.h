// SPDX-License-Identifier: GPL-3.0-or-later

// The process icons on the workspace: a layer over the workspace's background and behind its
// windows, which shows the icons of a ProcessIcons and lets the user work with them.
//
// An icon is a small chip with its name and, below it, the label of its process or command, drawn
// like a control. Selected icons get the fill of a selected row and a frame in the accent colour;
// while several are selected, each carries its place in the order in which "Apply selected in
// order" applies them. The icon
// under the pointer explains itself in its tooltip and through hint_changed.
//
// Mouse: a click selects an icon (Ctrl adds or removes it, Shift adds it), a drag on the
// background selects with a rubber band (which selects the minimised windows it touches too:
// background_pressed and rubber_band_changed tell MinimisedWindows), a double-click opens the
// icon (on the empty background
// it asks for images to open, background_double_clicked), and dragging icons
// moves them on the workspace or, dropped onto an image window or a process window, applies
// them or loads their parameters (ProcessIconWorkspace handles those drops). Keyboard: arrow
// keys go from icon to icon, Ctrl with an arrow key moves the selected icons, Space selects,
// Enter opens, F2 renames, Delete deletes, Ctrl+A selects all, Ctrl+D duplicates, the menu key
// opens the context menu, and Escape ends renaming, puts the layer back behind the windows or
// clears the selection.
//
// Windows may cover icons. The layer can be brought in front of the windows (set_in_front): the
// windows are then veiled and the icons drawn over them, until Escape, a click on an empty place
// or the start of a drag puts the layer back.

#pragma once

#include "process_icons.h"

#include <QLineEdit>
#include <QPixmap>
#include <QPoint>
#include <QPointer>
#include <QWidget>

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

class QMimeData;
class QRubberBand;

namespace starbench::app {

/// A picture of the icon as the layer draws it at rest, in the font, at the device pixel ratio:
/// the image of a drag that makes such an icon (the tool panel's rows). A drag of several icons
/// shows one of them with their count in a badge.
[[nodiscard]] QPixmap process_icon_picture(const ProcessIcon& icon, const QFont& font, qreal ratio,
                                           int count = 1);
/// The same chip with the symbol of the identifier and the label as its name: the image of the
/// drag of a row that becomes no icon (a command that keeps no settings as icons).
[[nodiscard]] QPixmap process_chip_picture(std::string_view identifier, const QString& label,
                                           const QFont& font, qreal ratio);

/// What an icon is and what can be done with it, where it is shown (on the workspace and in the
/// panel of the icons): the text of its tooltip, as markup that keeps the lines, and the line of
/// the status bar while the pointer is over it.
[[nodiscard]] QString process_icon_tip(const ProcessIcon& icon);
[[nodiscard]] QString process_icon_explanation(const ProcessIcon& icon);

class ProcessIconLayer : public QWidget {
    Q_OBJECT

  public:
    /// A layer over the background of workspace (the viewport of the main window's workspace),
    /// showing icons, which must outlive it.
    ProcessIconLayer(ProcessIcons& icons, QWidget& workspace);

    [[nodiscard]] ProcessIcons& icons() const noexcept { return icons_; }

    /// Whether the layer is in front of the windows.
    [[nodiscard]] bool in_front() const noexcept { return in_front_; }
    void set_in_front(bool in_front);

    /// The icon at the point of the layer, the front one where icons overlap.
    [[nodiscard]] std::optional<ProcessIcons::Id> icon_at(QPoint point) const;
    /// The icon that has the keyboard focus, if any.
    [[nodiscard]] std::optional<ProcessIcons::Id> current() const noexcept { return current_; }
    void set_current(std::optional<ProcessIcons::Id> id);

    /// Starts renaming the icon in place: a text field over its name.
    void start_rename(ProcessIcons::Id id);
    /// The text field while an icon is renamed, or null.
    [[nodiscard]] QLineEdit* rename_field() const noexcept { return rename_field_; }

    /// The data of a drag of these icons: the file text of process_icon_file.h.
    [[nodiscard]] QMimeData* mime_data(const std::vector<ProcessIcons::Id>& ids) const;

    /// The icons of a drag that another widget runs (the panel of the icons), and the one of them
    /// that the pointer holds, until it is set to none when the drag ends: dropped here they move,
    /// that one to the point and the others keeping their places to it, and no copies are made.
    void set_dragged(std::vector<ProcessIcons::Id> ids, ProcessIcons::Id held = {}) {
        dragged_ = std::move(ids);
        held_ = held;
    }
    /// Whether icons of this workspace are being dragged.
    [[nodiscard]] bool dragging() const noexcept { return !dragged_.empty(); }

    /// Handles data dropped at a point of the layer, as a drop does: icons dragged on this layer
    /// move by offset (the distance the pointer moved), those of set_dragged to the point; other
    /// icons and processes become new icons there, or in free places without a point; files of
    /// icons are passed on with files_dropped. Returns whether the data was taken.
    bool drop(const QMimeData& mime, std::optional<QPoint> point, bool from_here,
              QPoint offset = {});
    /// Whether drop would take the data.
    [[nodiscard]] static bool accepts(const QMimeData& mime);

  signals:
    void open_requested(starbench::app::ProcessIcons::Id id);
    /// The empty background was double-clicked: the program offers to open images.
    void background_double_clicked();
    /// A context menu for the icons (empty: for the background) at a global point.
    void context_menu_requested(QPoint global, std::vector<starbench::app::ProcessIcons::Id> ids);
    /// The text that explains what is under the pointer; empty when there is nothing.
    void hint_changed(const QString& text);
    void files_dropped(const QStringList& paths);
    void in_front_changed(bool in_front);
    /// The left button went down on the empty background, with these keys: a rubber band may
    /// start; without Ctrl the selection is cleared.
    void background_pressed(Qt::KeyboardModifiers modifiers);
    /// The rubber band covers this rectangle of the layer now.
    void rubber_band_changed(const QRect& band);
    /// Escape cleared the selection.
    void selection_cleared();

  protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void fit_to_workspace();
    void start_drag(QPoint press);
    void finish_rename(bool keep);
    void move_current(int dx, int dy);
    void move_selection(QPoint by);
    [[nodiscard]] std::vector<ProcessIcons::Id> rubber_band_ids(const QRect& band) const;
    void paint_icon(QPainter& painter, const ProcessIcons::Entry& entry, int order) const;

    ProcessIcons& icons_;
    QWidget& workspace_;
    bool in_front_ = false;
    std::optional<ProcessIcons::Id> current_;
    std::optional<ProcessIcons::Id> hovered_;

    /// Where the left button went down, and the icon there (none: the background).
    std::optional<QPoint> press_;
    std::optional<ProcessIcons::Id> pressed_;
    /// Whether the press added a selected icon with Ctrl (released, it stays selected).
    bool press_toggled_ = false;
    QRubberBand* rubber_band_ = nullptr;
    std::vector<ProcessIcons::Id> selection_before_band_;
    /// The icons of the running drag from this layer or of set_dragged.
    std::vector<ProcessIcons::Id> dragged_;
    ProcessIcons::Id held_ = {};
    QPoint drag_start_;

    QPointer<QLineEdit> rename_field_;
    std::optional<ProcessIcons::Id> renaming_;
};

} // namespace starbench::app
