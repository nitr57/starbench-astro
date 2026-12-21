// SPDX-License-Identifier: GPL-3.0-or-later

// The Move tool of the image windows and the commands of Layer > Transform: they move, flip and
// rotate the active layer (Document::transform_layer, starbench/layer_transform.h), each as a
// step of the history on a worker thread. The Move tool is a tool of SelectionTools
// (selection_tools.h): chosen in its tool strip, with V, or in the Layer menu. It has no options;
// the line of the tool strip says which layer it moves ("Move image › layer") or why it cannot.
//
// What they act on: the active layer of the active image, its pixels and its mask together (an
// adjustment layer only its mask), whether or not its mask is chosen; the selection does not
// limit them. A hidden layer and an adjustment layer without a mask are refused
// (transform_problem, image_session.h). The image keeps its size: what is moved out of the image
// is cut off, and where the layer no longer covers the image it becomes transparent, or black for
// the bottom layer (see starbench/layer_transform.h).
//
// The Move tool, with the mouse and the keys:
// - Dragging with the left button moves the layer by whole pixels. While the button is held, a
//   cheap preview follows the pointer: the outline of the layer's frame, and for a layer with
//   pixels those pixels as the view shows them, moved, at the layer's opacity (without its mask
//   and its blend mode). Releasing the button moves the layer as one step; a click without dragging
//   moves nothing.
// - Shift while dragging keeps the move horizontal or vertical, whichever is longer.
// - Escape cancels the move in progress. The wheel zooms, the middle button pans, and so does the
//   left button while Space is held.
// - The arrow keys move the layer by 1 pixel, with Shift by 10 pixels, while the Move tool is
//   chosen and an image window is the active window of the workspace, wherever the keyboard
//   focus is in the main window (the image, the layers panel, the tool strip), except in a field
//   that takes the arrows itself: a text or number field (the layers panel's name editor, spin
//   boxes), a drop-down list, a slider, or a list other than the list of layers (the history,
//   the processes). They are not taken from other windows, nor while the Free Transform window
//   is open, whose frame they move instead (transform_window.h). Each press is a step of its
//   own; presses made while that step still runs are added up and moved as one step after it,
//   so that holding a key never queues more steps than the image can take.
//
// Layer > Transform holds Free Transform… (Ctrl+T, transform_window.h), Flip Layer Horizontally,
// Flip Layer Vertically, Rotate Layer 90° Clockwise, Rotate Layer 90° Anticlockwise and Rotate
// Layer 180°. The flips and the rotations turn the layer about the centre of the image and copy
// its samples exactly (LayerTransform::flip, LayerTransform::rotation_by).

#pragma once

#include "selection_tools.h"

#include <starbench/document.h>
#include <starbench/layer_transform.h>

#include <QColor>
#include <QImage>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QString>

#include <memory>
#include <optional>
#include <vector>

class QAction;
class QEvent;
class QMenu;
class QPainter;
class QWidget;

namespace starbench::app {

class ImageView;
class ImageWindow;
class MainWindow;
class MoveTool;
class TransformWindow;

/// The Move tool's line in the tool strip, the Layer > Transform menu with its commands, the Free
/// Transform window, and a MoveTool in every image window.
class MoveTools : public QObject {
    Q_OBJECT

  public:
    /// Makes the menu and the Free Transform window, and adds a MoveTool to every image window
    /// of window, open now or later. tools and window must outlive this.
    MoveTools(SelectionTools& tools, MainWindow& window);
    ~MoveTools() override;

    [[nodiscard]] SelectionTools& tools() const noexcept { return tools_; }
    [[nodiscard]] MainWindow& main_window() const noexcept { return window_; }

    /// The Transform menu, for the Layer menu, and its commands.
    [[nodiscard]] QMenu* transform_menu() const noexcept { return menu_; }
    [[nodiscard]] QAction* free_transform_action() const noexcept { return free_; }
    [[nodiscard]] QAction* flip_horizontally_action() const noexcept { return flip_x_; }
    [[nodiscard]] QAction* flip_vertically_action() const noexcept { return flip_y_; }
    [[nodiscard]] QAction* rotate_clockwise_action() const noexcept { return clockwise_; }
    [[nodiscard]] QAction* rotate_anticlockwise_action() const noexcept { return anticlockwise_; }
    [[nodiscard]] QAction* rotate_half_turn_action() const noexcept { return half_turn_; }
    /// The Free Transform window.
    [[nodiscard]] TransformWindow& transform_window() const;

    /// Transforms the active layer of the active image as one step, as the commands of the menu
    /// do; false if there is no active image or the session refused.
    bool transform_active(const LayerTransform& transform,
                          Interpolation interpolation = default_interpolation);

    /// The line of the options bar for the move tool and the active image; while a move is
    /// dragged, by how much.
    [[nodiscard]] QString hint(std::optional<QPoint> dragged = std::nullopt) const;

  protected:
    /// Watches the keys of the whole program for the arrows (see the top of this file).
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void image_opened(ImageWindow* window);
    void active_image_changed(ImageWindow* window);
    /// The Move tool of the active image if the arrow key sent to receiver nudges its layer.
    [[nodiscard]] MoveTool* nudging_tool(QObject* receiver) const;
    /// Brings the commands and the line of the bar up to date with the active image.
    void update_target();

    SelectionTools& tools_;
    MainWindow& window_;
    QPointer<ImageWindow> active_;
    std::vector<QMetaObject::Connection> active_connections_;
    QMenu* menu_ = nullptr;
    QAction* free_ = nullptr;
    QAction* flip_x_ = nullptr;
    QAction* flip_y_ = nullptr;
    QAction* clockwise_ = nullptr;
    QAction* anticlockwise_ = nullptr;
    QAction* half_turn_ = nullptr;
    /// A top-level window of the main window's, which may delete it first.
    QPointer<TransformWindow> transform_;
};

/// Moves the active layer in the view of one image window with the mouse and the arrow keys,
/// through the window's session. Watches the view's events; lives as long as the view.
class MoveTool : public QObject {
    Q_OBJECT

  public:
    MoveTool(MoveTools& tools, ImageWindow& window);

    /// Whether a move is being dragged (the button is held).
    [[nodiscard]] bool dragging() const noexcept { return dragging_; }
    /// The move in progress in whole pixels, with Shift's constraint; nothing while none is
    /// dragged.
    [[nodiscard]] std::optional<QPoint> offset() const;
    /// Whether a released move or a nudge is being applied: its preview stays until it is.
    [[nodiscard]] bool moving() const noexcept { return moving_.has_value() || nudging_; }
    /// Ends the move in progress without moving the layer.
    void cancel();
    /// Moves the active layer by offset as the arrow keys do (MoveTools takes them): a step of its
    /// own, or added to the next one while a nudge is being applied.
    void nudge(QPoint offset);

    /// Draws the move in progress or being applied, in widget coordinates of the view.
    void paint(QPainter& painter) const;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// The pixels of the moved layer as the view shows them moved by an offset, made again when
    /// the view or the offset changes.
    struct Picture {
        std::shared_ptr<const Image> pixels;
        QPoint offset;
        QPointF origin;
        double scale = 0.0;
        QImage frame;
    };

    [[nodiscard]] bool active() const;
    void press(QPointF position, Qt::KeyboardModifiers modifiers);
    void move(QPointF position, Qt::KeyboardModifiers modifiers);
    void release(QPointF position, Qt::KeyboardModifiers modifiers);
    /// Starts the nudges added up since the last one, if any.
    void start_nudges();
    void paint_offset(QPainter& painter, QPoint offset) const;
    void update_view();
    void update_cursor();
    void update_activity();

    MoveTools& tools_;
    QPointer<ImageWindow> window_;
    QWidget* overlay_ = nullptr;
    bool dragging_ = false;
    bool space_ = false;
    /// Whether the left button was pressed for the tool (not for panning) and is still down.
    bool pressing_ = false;
    bool constrain_ = false;
    /// The layer being moved.
    LayerId layer_{};
    /// In image coordinates: where the drag started and where the pointer is.
    QPointF start_;
    QPointF current_;
    /// The press in widget coordinates.
    QPointF press_;
    /// The move released and being applied, drawn until its step has ended.
    std::optional<QPoint> moving_;
    /// Whether a nudge is being applied, and the nudges added up since.
    bool nudging_ = false;
    QPoint queued_;
    mutable Picture picture_;
};

} // namespace starbench::app
