// SPDX-License-Identifier: GPL-3.0-or-later

// The Gradient tool of the image windows and the Fill command: a gradient dragged on the active
// layer or its mask (Document::paint_gradient, starbench/gradient.h), and a fill of it with the
// brush's paint (Document::fill), each as a step of the history on a worker thread. The gradient
// is a tool of SelectionTools (selection_tools.h): chosen in its tool strip, with G, or in the
// Layer menu; Fill is a command of the Layer menu (Shift+F).
//
// What they paint on: what the brush paints on (paint_target, image_session.h), the active
// layer's mask when the mask is chosen, otherwise the active layer's pixels; an adjustment layer
// and a hidden layer are refused as the brush refuses them. The line of the tool strip says what
// the tool paints on ("Gradient on image › layer", "… › mask of layer") or why it cannot.
//
// Options of the gradient, in the tool strip while it is chosen and kept while the program runs:
// the shape (linear, or radial from the centre to the circle through the end), the opacity,
// Smooth (the smoothstep instead of a straight ramp, so that no edge shows at the ends), and the
// values it runs between: for pixels a value per channel for the start and one for the end, in
// the range of the image, each with a swatch of how it looks; for a mask a grey for each, white to
// black unless changed. Swap exchanges the start and the end.
//
// Keys and the mouse:
// - Dragging with the left button draws the gradient from where the button went down to where
//   it is released; while the button is held, its line (and the circle of a radial one) and a
//   cheap preview are drawn over the view: the gradient in the colours the window shows its
//   values in, at its opacity, or for a mask as a grey tint (the preview does not show the
//   selection). Releasing it paints the gradient as one step. A click without dragging paints
//   nothing.
// - Shift while dragging keeps the direction to steps of 45°.
// - Ctrl+click (Command on macOS) takes the start value from the image under the pointer,
//   Shift+Ctrl+click the end value: for pixels from what the image window shows, for a mask from
//   the mask, as the mean of the 5 × 5 pixels around the pointer.
// - Escape cancels the gradient in progress. The wheel zooms, the middle button pans, and so does
//   the left button while Space is held.

#pragma once

#include "selection_tools.h"

#include <starbench/document.h>
#include <starbench/gradient.h>

#include <QColor>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>

#include <optional>
#include <utility>
#include <vector>

class QAction;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPainter;
class QSpinBox;
class QToolBar;
class QWidget;

namespace starbench::app {

class ImageWindow;
class MainWindow;

/// The options of the gradient in the tool strip, the Fill command, and a GradientTool in every
/// image window.
class GradientTools : public QObject {
    Q_OBJECT

  public:
    /// Adds the options to the bar (hidden until the gradient is chosen), the Fill command to
    /// window, and a GradientTool to every image window of window, open now or later. tools,
    /// window and bar must outlive this.
    GradientTools(SelectionTools& tools, MainWindow& window, QToolBar& bar);

    [[nodiscard]] SelectionTools& tools() const noexcept { return tools_; }

    [[nodiscard]] GradientShape shape() const noexcept { return shape_; }
    void set_shape(GradientShape shape);
    /// The opacity, 0.01 to 1.
    [[nodiscard]] double opacity() const noexcept { return opacity_; }
    void set_opacity(double opacity);
    [[nodiscard]] bool smooth() const noexcept { return smooth_; }
    void set_smooth(bool smooth);

    /// The values for pixels, one per channel (a grey image uses the first), at the start and
    /// at the end.
    [[nodiscard]] const std::vector<double>& start_values() const noexcept { return start_; }
    [[nodiscard]] const std::vector<double>& end_values() const noexcept { return end_; }
    void set_values(std::vector<double> start, std::vector<double> end);
    /// The greys for masks, 0 to 1, at the start and at the end.
    [[nodiscard]] double start_grey() const noexcept { return start_grey_; }
    [[nodiscard]] double end_grey() const noexcept { return end_grey_; }
    void set_greys(double start, double end);
    /// Exchanges the start and the end, of the values and of the greys.
    void swap();

    /// The values at the start and at the end on the paint target of document (paint_target):
    /// one per channel for pixels, one grey for a mask.
    [[nodiscard]] std::pair<std::vector<double>, std::vector<double>>
    values_for(const Document& document) const;
    /// The gradient between two points with the options.
    [[nodiscard]] Gradient gradient(ShapePoint start, ShapePoint end) const;

    /// Fill: fills the paint target of the active image with the brush's paint at the brush's
    /// opacity, limited by the selection (ImageSession::fill). Enabled while an image is open.
    [[nodiscard]] QAction* fill_action() const noexcept { return fill_; }

    /// The line of the options bar for the gradient and the active image; while one is dragged,
    /// what it is.
    [[nodiscard]] QString hint(const std::optional<Gradient>& dragged = std::nullopt) const;
    /// Shows the options of the gradient in the bar when tool is the gradient, hides them
    /// otherwise.
    void show_options(SelectionTool tool);

  signals:
    /// An option changed.
    void options_changed();

  private:
    void image_opened(ImageWindow* window);
    void active_image_changed(ImageWindow* window);
    /// Starts the fill of the active image.
    void fill();
    /// Brings the fields and the line of the bar up to date with the active image.
    void update_target();
    void update_fields();
    void update_swatches();

    SelectionTools& tools_;
    MainWindow& window_;
    GradientShape shape_ = GradientShape::linear;
    double opacity_ = 1.0;
    bool smooth_ = false;
    std::vector<double> start_{1.0, 1.0, 1.0};
    std::vector<double> end_{0.0, 0.0, 0.0};
    double start_grey_ = 1.0;
    double end_grey_ = 0.0;
    SelectionTool shown_tool_ = SelectionTool::pointer;
    QPointer<ImageWindow> active_;
    std::vector<QMetaObject::Connection> active_connections_;

    std::vector<QAction*> options_;
    QAction* pixel_options_ = nullptr;
    QAction* mask_options_ = nullptr;
    QAction* fill_ = nullptr;
    QComboBox* shape_box_ = nullptr;
    QSpinBox* opacity_box_ = nullptr;
    QCheckBox* smooth_box_ = nullptr;
    /// The fields of the start and of the end values, one per channel.
    std::vector<QDoubleSpinBox*> start_boxes_;
    std::vector<QDoubleSpinBox*> end_boxes_;
    QLabel* start_swatch_ = nullptr;
    QLabel* end_swatch_ = nullptr;
    QDoubleSpinBox* start_grey_box_ = nullptr;
    QDoubleSpinBox* end_grey_box_ = nullptr;
};

/// Draws gradients in the view of one image window with the options of GradientTools, through
/// the window's session. Watches the view's events; lives as long as the view.
class GradientTool : public QObject {
    Q_OBJECT

  public:
    GradientTool(GradientTools& tools, ImageWindow& window);

    /// Whether a gradient is being dragged (the button is held).
    [[nodiscard]] bool drawing() const noexcept { return drawing_; }
    /// The gradient in progress in image coordinates, as it would be painted now; nothing while
    /// none is dragged or its ends are still the same point.
    [[nodiscard]] std::optional<Gradient> gradient() const;
    /// Whether a released gradient is being painted: its preview stays until it is.
    [[nodiscard]] bool painting() const noexcept { return painting_.has_value(); }
    /// Ends the gradient in progress without painting it.
    void cancel();

    /// Draws the gradient in progress or being painted, in widget coordinates of the view.
    void paint(QPainter& painter) const;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// A gradient as the preview draws it.
    struct Preview {
        Gradient gradient;
        QColor start;
        QColor end;
        bool on_mask = false;
    };

    [[nodiscard]] bool active() const;
    void press(QPointF position, Qt::KeyboardModifiers modifiers);
    void move(QPointF position, Qt::KeyboardModifiers modifiers);
    void release(QPointF position, Qt::KeyboardModifiers modifiers);
    /// Takes the start value (or with end the end value) from the image under position.
    void pick(QPointF position, bool end);
    /// The end point for the pointer at position: with snap, at a multiple of 45° from the start.
    [[nodiscard]] QPointF end_point(QPointF position, bool snap) const;
    [[nodiscard]] std::optional<Preview> preview() const;
    void paint_preview(QPainter& painter, const Preview& preview) const;
    void update_view();
    void update_cursor();
    void update_activity();

    GradientTools& tools_;
    QPointer<ImageWindow> window_;
    QWidget* overlay_ = nullptr;
    bool drawing_ = false;
    bool space_ = false;
    /// Whether the left button was pressed for the tool (not for panning) and is still down.
    bool pressing_ = false;
    bool snap_ = false;
    /// In image coordinates: where the drag started and where its end is.
    QPointF start_;
    QPointF end_;
    /// The pointer in widget coordinates, for the snapping when Shift changes.
    QPointF pointer_;
    /// The press in widget coordinates.
    QPointF press_;
    /// The gradient released and being painted, drawn until its step has ended.
    std::optional<Preview> painting_;
};

} // namespace starbench::app
