// SPDX-License-Identifier: GPL-3.0-or-later

// The Free Transform window (Layer > Transform > Free Transform…, Ctrl+T): a small tool window
// beside the main window, not modal, that moves, scales and rotates the active layer of the
// active image as one step (ImageSession::transform_layer, starbench/layer_transform.h).
//
// Its fields: the move in X and Y (pixels, fractions allowed), the width and the height in
// percent of the layer's (negative flips; Keep proportions links them, keeping the ratio they
// have when it is switched on), the rotation in degrees (clockwise as shown), the centre the
// layer is scaled and rotated about (the pivot), and how the new pixels are computed
// (interpolation: Lanczos-3 by default).
//
// The centre. By default the layer turns about the centre of the image, as the commands of Layer
// > Transform and the MCP tool transform_layer do (transform_pivot). Nine buttons set it to a
// corner, the centre of an edge or the centre of the layer's frame (the centre is the default),
// the fields Centre X and Y to any point of the layer in image pixels, and so does dragging its
// marker on the image. Changing the centre never moves the layer: the move fields change to make
// up for it (with_pivot, transform_handles.h), so the fields describe the same placement about
// the new centre.
//
// While it is open, the image window draws the frame of the layer as the transform would place
// it, with its corners, the centres of its edges and the marker of the centre where it lands,
// following every change of a field, and under it the live preview (transform_preview.h): the
// image as it will look after Apply, computed at the resolution of the screen on a worker thread,
// marked "Preview of the transform: not applied" and replaced by a newer one while the fields
// change; the frame follows at once and the picture catches up. The preview is an approximation
// (bilinear interpolation at the resolution of the screen, adjustment layers computed on what the
// screen shows, the display stretch of the image before; see transform_preview.h); a line above
// the buttons says so when the image has adjustment layers above the layer. The Preview switch
// (on by default) switches it off, leaving the frame. Previewing adds nothing to the history, and
// Cancel shows the image exactly as before.
//
// On the image, while the window is open, the left button drags the frame whatever tool is
// chosen (transform_handles.h): inside it moves the layer, a corner or the centre of an edge
// scales it (Shift keeps the proportions, as Keep proportions does), outside it rotates it about
// the centre (Shift in steps of 15°), and the centre's marker moves the centre. The pointer shows
// what a press would do, the status line says it in words (as the hint of the tool), and the
// fields follow the drag; Escape during a drag takes it back. The wheel zooms, the middle button
// pans, and so does the left button with Space held. Enter applies and Escape cancels also while
// the image window has the keyboard focus.
//
// Apply (or Enter) starts the step and closes the window; the frame and the preview stay until
// the step has ended. Cancel (or Escape) closes it and changes nothing. It acts on the active
// layer of the active image and follows them when they change; what it would transform is named
// at its top. Under the fields one place of fixed height holds one message at a time: why Apply
// is unavailable (no image, a hidden layer, an adjustment layer without a mask, a scale out of
// range, a transform that changes nothing), else the note on the preview, else what Apply and
// Cancel do. Its height is that of the longest of these texts at the window's width, so that the
// window does not change its size and its buttons do not move while the messages change; a
// longer text (one that names a layer) is cut at its end and whole in its tooltip.
// The fields are set back to no change, about the default centre, each time the window opens.

#pragma once

#include "transform_handles.h"

#include <starbench/document.h>
#include <starbench/layer_transform.h>

#include <QPointer>
#include <QString>
#include <QWidget>

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPainter;
class QPushButton;
class QToolButton;

namespace starbench::app {

class ImageView;
class ImageWindow;
class MoveTools;
class TransformOverlay;
class TransformPreview;

/// Whether Free Transform has the view of its target: its window is open, or the transform it
/// applied is still computing. The left button is then the frame's, and with the preview on the
/// view shows the layer where the transform places it.
[[nodiscard]] bool transform_shown_on(const ImageView& view);

/// The Free Transform window of the main window.
class TransformWindow : public QWidget {
    Q_OBJECT

  public:
    /// A tool window of tools' main window, hidden until open is called.
    explicit TransformWindow(MoveTools& tools);
    ~TransformWindow() override;

    /// Sets the fields back to no change, shows the window and raises it.
    void open();

    /// The transform of the fields, with the pivot chosen (nothing for the default).
    [[nodiscard]] LayerTransform transform() const;
    /// Sets every field, the pivot included.
    void set_transform(const LayerTransform& transform);
    [[nodiscard]] Interpolation interpolation() const;
    void set_interpolation(Interpolation interpolation);
    /// Whether the width and the height are linked.
    [[nodiscard]] bool linked() const;
    void set_linked(bool linked);
    /// Moves the centre the layer turns about (nothing for the default) without moving the layer:
    /// the move changes to make up for it (with_pivot).
    void set_pivot(std::optional<ShapePoint> pivot);
    /// Whether the live preview is switched on.
    [[nodiscard]] bool preview_on() const;
    void set_preview_on(bool on);
    /// The Preview switch, which View > Preview On or Off switches too.
    [[nodiscard]] QCheckBox* preview_box() const noexcept { return preview_box_; }
    /// The preview, for tests and measurements.
    [[nodiscard]] TransformPreview& preview() const noexcept { return *preview_; }

    /// Why Apply is unavailable now, for the user; empty if it is available.
    [[nodiscard]] QString problem() const;
    /// The image window the transform acts on: the active one.
    [[nodiscard]] ImageWindow* target() const noexcept { return target_; }

    /// Starts the step and closes the window; false (and the window stays) if Apply is
    /// unavailable or the session refused.
    bool apply();
    /// Closes the window without changing anything.
    void cancel();

    /// What a press at a point of the target's view (widget coordinates) would drag; none if the
    /// frame is not drawn.
    [[nodiscard]] TransformTarget target_at(QPointF widget_point) const;
    /// The words of the hint in the status line for what a press would drag (none: what the
    /// handles do).
    [[nodiscard]] QString pointer_hint(TransformTarget target) const;
    /// Whether a handle is being dragged on the image.
    [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }

    /// Draws the frame of the transformed layer over view, in its widget coordinates.
    void paint_preview(QPainter& painter, const ImageView& view) const;

  protected:
    void keyPressEvent(QKeyEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    friend class TransformOverlay;

    void active_image_changed(ImageWindow* window);
    /// Brings the name of the target, the line of problems, Apply, the centre's fields and the
    /// preview up to date.
    void update_state();
    /// Puts the frame on the target's view while the window is shown, or takes it away.
    void update_overlay();
    /// Asks for the preview of the fields, or takes it away.
    void update_preview();
    void width_changed(double value);
    void height_changed(double value);
    void pivot_field_changed();
    /// The pivot's fields and the nine buttons for the transform of the fields.
    void show_pivot();
    /// The size of the target's image; 0 x 0 without one.
    [[nodiscard]] std::size_t image_width() const;
    [[nodiscard]] std::size_t image_height() const;

    // The handles on the image, from the overlay.
    bool press(QPointF position, Qt::KeyboardModifiers modifiers);
    void drag_to(QPointF position, Qt::KeyboardModifiers modifiers);
    void release(QPointF position, Qt::KeyboardModifiers modifiers);
    void hover(std::optional<QPointF> position);
    /// Takes the drag back.
    void cancel_drag();
    /// The hint in the status line and the pointer of the overlay for the pointer's position.
    void show_pointer();

    MoveTools& tools_;
    QPointer<ImageWindow> target_;
    std::vector<QMetaObject::Connection> target_connections_;
    QPointer<TransformOverlay> overlay_;
    TransformPreview* preview_ = nullptr;
    /// The ratio of height to width while they are linked.
    double ratio_ = 1.0;
    /// The pivot chosen; nothing for the default.
    std::optional<ShapePoint> pivot_;
    /// Whether an applied transform is still being computed: its frame stays drawn until then.
    bool applying_ = false;
    LayerTransform applied_;
    /// The drag on the image, and the pointer's position over the view; Space held over it.
    std::optional<TransformDrag> drag_;
    std::optional<QPointF> pointer_;
    Qt::KeyboardModifiers modifiers_;
    bool space_ = false;
    QLabel* target_label_ = nullptr;
    QDoubleSpinBox* x_box_ = nullptr;
    QDoubleSpinBox* y_box_ = nullptr;
    QDoubleSpinBox* width_box_ = nullptr;
    QDoubleSpinBox* height_box_ = nullptr;
    QCheckBox* link_box_ = nullptr;
    QDoubleSpinBox* rotation_box_ = nullptr;
    std::array<QToolButton*, 9> reference_buttons_{};
    QDoubleSpinBox* pivot_x_box_ = nullptr;
    QDoubleSpinBox* pivot_y_box_ = nullptr;
    QComboBox* interpolation_box_ = nullptr;
    QCheckBox* preview_box_ = nullptr;
    /// The messages under the fields, one at a time in one place of fixed height: what Apply
    /// does or the note on the preview, and why Apply is unavailable.
    QLabel* note_label_ = nullptr;
    QLabel* problem_label_ = nullptr;
    QPushButton* apply_button_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    QPushButton* reset_button_ = nullptr;
};

} // namespace starbench::app
