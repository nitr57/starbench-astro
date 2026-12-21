// SPDX-License-Identifier: GPL-3.0-or-later

// The painting tools of the image windows: Brush and Eraser, which paint strokes on the active
// layer of an image (Document::paint_stroke and Document::erase_stroke, starbench/brush.h) as
// steps of the history on a worker thread, and the Clone Stamp and both healing brushes
// (clone_stamp.h), which paint with pixels from another place of the image. Choose them in
// the tool strip (selection_tools.h), with B, X, S, J and Shift+J or in the Layer menu.
//
// What they paint on. The brush paints on the active layer's mask when the mask is chosen (in
// the Layers panel or the Layer menu), otherwise on the active layer's pixels; an adjustment
// layer has no pixels of its own, so the brush refuses it until its mask is chosen. The eraser
// paints black into a chosen mask; on a layer it paints black into the layer's mask, adding a
// mask of white first if the layer has none, all in one step, so that the layers below show
// through. The bottom layer cannot be erased: a document has no transparency, and below it there
// is only black. A hidden layer is refused by both. The options line of the tool strip says what
// the tool paints on ("Brush on image › layer", "… › mask of layer") or why it cannot.
//
// Options, in the tool strip while a painting tool is chosen and kept while the program runs:
// the size (the brush's diameter in pixels of the image), the hardness, the opacity (the most
// that a stroke covers, however often it crosses itself) and the flow (how much one pass
// covers), and the paint: for pixels a value per channel in the range of the image, for a mask a
// grey from 0 (black, hides) to 1 (white, shows) with buttons for both. The eraser has no paint.
//
// Keys and the mouse:
// - Dragging with the left button paints; a click paints one dab. While the button is held the
//   stroke is drawn over the view as a cheap preview (the paint's colour at its opacity, its soft
//   edge only suggested; a stroke on a mask, and the eraser's, as a tint); releasing it computes
//   the stroke on a worker thread, as one step.
// - Ctrl+click (Command on macOS) with the brush takes the paint from the image under the
//   pointer: for pixels from what the image window shows (as the status line reads it), for a
//   mask from the mask, as the mean of the 5 x 5 pixels around the pointer so that the noise of
//   one pixel does not decide it.
// - ] makes the brush a quarter larger and [ a fifth smaller (back to the size before); Escape
//   cancels the stroke in progress.
// - Alt+drag, with the left or the right button, changes the brush on the spot, without
//   painting: dragging to the right makes it larger and to the left smaller, so that the edge of
//   its outline follows the pointer (the diameter on the screen changes by two pixels for each
//   pixel moved, the same at every zoom); dragging up makes it softer and down harder, by the
//   whole range over 200 pixels of the screen. The first 8 pixels moved choose the axis, and only
//   that value changes until the button is released, since a hand dragging sideways drifts up or
//   down by a few pixels, which would change the other value by a few percent; a click with Alt
//   (released within those 8 pixels) changes nothing and paints nothing. Both values stay within
//   the ranges of their fields, which follow as they change, and the status line says them. The
//   outline stays where the drag began, with the brush's falloff as a tint inside it. Releasing
//   the button keeps the new brush; Escape puts back the one from before. Alt counts only at the
//   press (Ctrl+Alt also works), and no context menu follows a drag with the right button, which
//   does the same as the left one where the desktop takes Alt with the left button for moving
//   windows. A press during a stroke or while another button is held does nothing; with Space
//   held the left button pans as without Alt, and the right one does nothing.
// - The wheel zooms, the middle button pans, and so does the left button while Space is held.
// - The outline of the brush follows the pointer at the size it paints at the current zoom.
// - A stroke released while the previous stroke of the same image is still being computed waits
//   for it and follows it; its preview stays until it is painted. Any other step that runs
//   refuses a new stroke, with a message in the status bar.

#pragma once

#include "brush_adjustment.h"
#include "selection_tools.h"

#include <starbench/brush.h>
#include <starbench/document.h>

#include <QColor>
#include <QImage>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QSize>
#include <QString>

#include <deque>
#include <memory>
#include <optional>
#include <vector>

class QAction;
class QDoubleSpinBox;
class QLabel;
class QPainter;
class QSpinBox;
class QToolBar;
class QWidget;

namespace starbench::app {

class CloneOptions;
class ImageWindow;
class MainWindow;

/// The options of the painting tools in the tool strip, the actions that change the size, and a
/// PaintTool in every image window.
class PaintTools : public QObject {
    Q_OBJECT

  public:
    /// Adds the options to the bar (hidden until a painting tool is chosen) and a PaintTool to
    /// every image window of window, open now or later. tools, window and bar must outlive this.
    PaintTools(SelectionTools& tools, MainWindow& window, QToolBar& bar);

    [[nodiscard]] SelectionTools& tools() const noexcept { return tools_; }
    /// Whether the eraser is the tool, rather than the brush.
    [[nodiscard]] bool erasing() const noexcept { return tools_.tool() == SelectionTool::eraser; }
    [[nodiscard]] bool automatic_source() const noexcept {
        return tools_.tool() == SelectionTool::spot_healing_brush;
    }
    [[nodiscard]] bool can_pick() const noexcept { return !erasing() && !automatic_source(); }
    /// Whether the tool retouches from the layer or composite.
    [[nodiscard]] bool cloning() const noexcept {
        return automatic_source() || tools_.tool() == SelectionTool::clone_stamp ||
               tools_.tool() == SelectionTool::healing_brush;
    }
    [[nodiscard]] CloneMode clone_mode() const noexcept {
        if (automatic_source()) {
            return CloneMode::spot_heal;
        }
        return tools_.tool() == SelectionTool::healing_brush ? CloneMode::heal : CloneMode::copy;
    }
    /// The options of the clone stamp.
    [[nodiscard]] CloneOptions& clone_options() const noexcept { return *clone_; }

    /// The brush: size, hardness, opacity and flow.
    [[nodiscard]] const Brush& brush() const noexcept { return brush_; }
    /// Sets the brush, each value clamped into the range of its field.
    void set_brush(const Brush& brush);
    /// Multiplies the size of the brush by factor (within its range).
    void scale_brush(double factor);
    /// Adds change to the hardness of the brush (within 0 to 1).
    void harden_brush(double change);

    /// The paint for pixels: one value per channel (a grey image uses the first).
    [[nodiscard]] const std::vector<double>& values() const noexcept { return values_; }
    void set_values(std::vector<double> values);
    /// The paint for masks: a grey from 0 to 1.
    [[nodiscard]] double grey() const noexcept { return grey_; }
    void set_grey(double grey);
    /// What the brush paints on the paint target of document (paint_target): one value per
    /// channel for pixels, the grey for a mask.
    [[nodiscard]] std::vector<double> paint_for(const Document& document) const;

    /// The actions [ and ], enabled while a painting tool is chosen.
    [[nodiscard]] QAction* smaller_action() const noexcept { return smaller_; }
    [[nodiscard]] QAction* larger_action() const noexcept { return larger_; }
    /// Lower and raise the hardness by 25 %: Shift with the keys of the size.
    [[nodiscard]] QAction* softer_action() const noexcept { return softer_; }
    [[nodiscard]] QAction* harder_action() const noexcept { return harder_; }

    /// The line of the options bar for the chosen painting tool and the active image, while a
    /// stroke is drawn if drawing.
    [[nodiscard]] QString hint(bool drawing = false) const;
    /// Shows the options of tool in the bar, or hides them if it does not paint.
    void show_options(SelectionTool tool);

  signals:
    /// The brush or the paint changed.
    void brush_changed();

  private:
    void image_opened(ImageWindow* window);
    void active_image_changed(ImageWindow* window);
    /// Brings the fields of the paint and the line of the bar up to date with the active image.
    void update_target();
    void update_swatch();

    SelectionTools& tools_;
    MainWindow& window_;
    Brush brush_{.diameter = 30.0, .hardness = 0.5, .opacity = 1.0, .flow = 1.0};
    std::vector<double> values_{0.0, 0.0, 0.0};
    double grey_ = 1.0;
    QPointer<ImageWindow> active_;
    std::vector<QMetaObject::Connection> active_connections_;

    std::vector<QAction*> brush_options_;
    CloneOptions* clone_ = nullptr;
    QAction* pixel_options_ = nullptr;
    QAction* mask_options_ = nullptr;
    QDoubleSpinBox* size_box_ = nullptr;
    QSpinBox* hardness_box_ = nullptr;
    QSpinBox* opacity_box_ = nullptr;
    QSpinBox* flow_box_ = nullptr;
    QLabel* value_label_ = nullptr;
    std::vector<QDoubleSpinBox*> value_boxes_;
    QDoubleSpinBox* grey_box_ = nullptr;
    QLabel* swatch_ = nullptr;
    QAction* smaller_ = nullptr;
    QAction* larger_ = nullptr;
    QAction* softer_ = nullptr;
    QAction* harder_ = nullptr;
};

/// Paints strokes in the view of one image window with the tool of PaintTools, through the
/// window's session. Watches the view's events; lives as long as the view.
class PaintTool : public QObject {
    Q_OBJECT

  public:
    PaintTool(PaintTools& tools, ImageWindow& window);

    /// Whether a stroke is being drawn (the button is held).
    [[nodiscard]] bool drawing() const noexcept { return drawing_; }
    /// The points of the stroke in progress, in image coordinates.
    [[nodiscard]] const std::vector<ShapePoint>& points() const noexcept {
        return current_.stroke.points;
    }
    /// The strokes released and not yet painted: the first is computed, the others wait for it.
    [[nodiscard]] std::size_t waiting() const noexcept { return waiting_.size(); }
    /// Ends the stroke in progress without painting it.
    void cancel();

    /// Whether Alt+drag changes the brush now (see the top of this file).
    [[nodiscard]] bool adjusting() const noexcept { return adjust_ && !adjust_->cancelled; }
    /// Where the outline of the brush is drawn, in widget coordinates of the view: under the
    /// pointer, or where the change of the brush began while adjusting; none where it is not
    /// drawn.
    [[nodiscard]] std::optional<QPointF> outline_centre() const;

    /// The source point of the clone stamp in this window: the pixel whose samples go where a
    /// stroke starts; none until Ctrl+click sets it.
    [[nodiscard]] std::optional<QPoint> clone_source() const noexcept { return source_; }
    /// Sets the source point (or forgets it), and forgets the offset of aligned strokes.
    void set_clone_source(std::optional<QPoint> pixel);
    /// The offset of the strokes of the clone stamp while Aligned is on: set by the first stroke
    /// after the source point; none before.
    [[nodiscard]] std::optional<PixelOffset> clone_offset() const noexcept { return offset_; }

    /// Draws the strokes in progress and waiting, and the brush's outline under the pointer, in
    /// widget coordinates of the view.
    void paint(QPainter& painter) const;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// A stroke as the preview draws it.
    struct Stroke {
        BrushStroke stroke;
        bool erase = false;
        std::vector<double> paint;
        QColor colour;
        /// Whether it changes a mask: the preview then only tints the image.
        bool on_mask = false;
        /// A stroke of the clone stamp: where it takes from, and what the preview shows of the
        /// source, converted for the view as it was placed when the preview was drawn last.
        bool clone = false;
        CloneMode mode = CloneMode::copy;
        PixelOffset offset;
        CloneSource source = CloneSource::layer;
        std::shared_ptr<const Image> source_image;
        mutable QImage frame;
        mutable QPointF frame_origin;
        mutable double frame_scale = 0.0;
    };

    [[nodiscard]] bool active() const;
    void start_adjusting(Qt::MouseButton button, QPointF position);
    void adjust(QPointF position);
    /// Ends the change of the brush, keeping the brush as it is.
    void stop_adjusting();
    void press(QPointF position);
    void move(QPointF position);
    void release(QPointF position);
    /// Takes the paint from the image under position.
    void pick(QPointF position);
    /// Starts the step of the first waiting stroke; drops them all if it is refused.
    void submit();
    void step_ended();
    void update_view();
    void update_cursor();
    void update_activity();
    void paint_stroke(QPainter& painter, const Stroke& stroke) const;
    void paint_clone_stroke(QPainter& painter, const Stroke& stroke) const;
    /// The brush's falloff as a tint around centre, with radius its radius on the screen.
    void paint_falloff(QPainter& painter, QPointF centre, double radius) const;
    /// Where the marker of the clone stamp's source goes, in widget coordinates; none where it
    /// shows nothing.
    [[nodiscard]] std::optional<QPointF> source_marker() const;
    [[nodiscard]] QColor colour_of(bool erase, const std::vector<double>& paint) const;

    PaintTools& tools_;
    QPointer<ImageWindow> window_;
    QWidget* overlay_ = nullptr;
    bool drawing_ = false;
    bool space_ = false;
    bool control_ = false;
    /// Whether the left button was pressed for the tool (not for panning) and is still down.
    bool pressing_ = false;
    /// Whether the step of the first waiting stroke runs.
    bool running_ = false;
    Stroke current_;
    /// The last point taken, in widget coordinates.
    QPointF last_;
    /// The pointer over the view, in widget coordinates.
    std::optional<QPointF> hover_;
    std::deque<Stroke> waiting_;
    /// The change of the brush while the button pressed with Alt is held.
    std::optional<BrushAdjustment> adjust_;
    /// Whether the last press was one with Alt and the right button: the context menus of the
    /// mouse are swallowed until the next press.
    bool swallow_menu_ = false;
    /// The clone stamp's source point, the offset of aligned strokes, and the size of the image
    /// when the source point was set.
    std::optional<QPoint> source_;
    std::optional<PixelOffset> offset_;
    QSize source_size_;
};

} // namespace starbench::app
