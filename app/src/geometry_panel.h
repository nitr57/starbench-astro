// SPDX-License-Identifier: GPL-3.0-or-later

// The part of the process windows of Crop, Rotate and Resample below their settings
// (starbench/geometry.h).
//
// The result line: the size the image will have, the memory one layer of it takes, and how its
// pixels come about (copied, interpolated with the kernel Automatic chose, blocks combined, pixels
// repeated); "no image" without a target, and a dash while the settings do not fit the target
// (the problem line says why). It is one line of fixed height, cut with an ellipsis where the
// window is narrow and whole in its tooltip, so that the window keeps its size while it changes.
//
// The Crop window also draws its frame on the target's image window while the window is shown
// and its preview is off (crop_frame.h), and no other window shows a preview of another size: the
// rectangle the crop keeps, upright or turned, with the image outside it shaded, eight handles, and
// the result's top left corner marked in the accent colour (so that a flip shows). The frame
// follows every change of the settings. The left button drags it whatever tool is chosen: inside it
// moves the frame, a handle resizes it (Shift keeps the proportions), the band just outside a
// corner turns it about its centre (Shift in steps of 15°); a press anywhere else goes to the image
// window as usual, and so does the left button with Space held (to pan), the wheel and the middle
// button. The settings follow the drag at once (an upright frame becomes a rectangle in whole
// pixels, a turned one the turned rectangle) without computing the image; a preview switched on
// afterwards shows the result. The pointer shows what a press would do and the status line of the
// main window says it in words. While the image window has the keyboard focus and the frame has
// been dragged since its settings were last set otherwise, Escape takes back the drag in progress,
// or else those changes, and Enter applies; otherwise both keys are the image window's.
//
// The Crop window also offers To the Area All Frames Cover (starbench/common_area.h): a button
// that sets the rectangle in pixels to the area a stack records in its header (Integration and
// Drizzle Integration write it), or, for an image that records none, to the largest rectangle
// whose pixels all hold values, found from the samples when the button is pressed. A line below
// it says which of the two the button takes, and what the search found or why it refused. The
// crop itself is then an ordinary step of the history, with the rectangle in pixels.

#pragma once

#include "crop_frame.h"

#include <QMetaObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <optional>
#include <vector>

class QPainter;
class QPushButton;

namespace starbench::app {

class CropOverlay;
class ElidedLabel;
class SteadyText;
class ImageSession;
class ImageView;
class ParameterForm;
class ProcessWindow;

class GeometryPanel : public QWidget {
    Q_OBJECT

  public:
    /// The panel of window, whose form is form; for any geometric process, the frame for crop.
    GeometryPanel(ParameterForm& form, ProcessWindow& window);
    ~GeometryPanel() override;

    /// Whether the process has a frame that is dragged on the image while the preview is off
    /// (Crop).
    [[nodiscard]] bool has_frame() const noexcept { return crop_; }

    GeometryPanel(const GeometryPanel&) = delete;
    GeometryPanel& operator=(const GeometryPanel&) = delete;
    GeometryPanel(GeometryPanel&&) = delete;
    GeometryPanel& operator=(GeometryPanel&&) = delete;

    /// Brings the result line and the frame up to date for the window's target and settings.
    void update_state();

    /// The result line.
    [[nodiscard]] ElidedLabel* result_line() const noexcept { return result_; }

    /// The frame as the settings describe it on the target, if it is drawn.
    [[nodiscard]] std::optional<CropFrame> frame() const;
    /// The view the frame is drawn on, or null.
    [[nodiscard]] ImageView* frame_view() const;
    /// Whether the frame is being dragged.
    [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }
    /// What a press at a point of the frame's view (widget coordinates) would drag.
    [[nodiscard]] CropTarget target_at(QPointF widget_point) const;
    /// The explanation of what a press would drag.
    [[nodiscard]] QString pointer_hint(CropTarget target) const;

    /// Draws the frame over view, in its widget coordinates.
    void paint_frame(QPainter& painter, const ImageView& view) const;

  signals:
    /// What a press on the frame under the pointer does, or empty once the pointer left the
    /// image: for the status line of the main window (ProcessWindow::image_hint).
    void hint_changed(const QString& text);
    /// Enter was pressed over the image.
    void apply_requested();

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    friend class CropOverlay;

    void update_result();
    /// The line about the area all frames cover: what the button would take.
    void update_area_line();
    /// Sets the rectangle to the area all frames cover, or says why there is none.
    void take_common_area();
    /// Puts the frame on the target's view while it is wanted, or takes it away.
    void update_overlay();
    [[nodiscard]] ImageSession* session() const;

    bool press(QPointF position, Qt::KeyboardModifiers modifiers);
    void drag_to(QPointF position, Qt::KeyboardModifiers modifiers);
    void release(QPointF position, Qt::KeyboardModifiers modifiers);
    void hover(std::optional<QPointF> position);
    /// Takes the drag back; true if there was one.
    bool cancel_drag();
    /// Sets the settings from before the changes on the image; true if there were some.
    bool take_back_changes();
    void show_pointer();

    ParameterForm& form_;
    ProcessWindow& window_;
    bool crop_ = false;
    ElidedLabel* result_ = nullptr;
    QPushButton* area_button_ = nullptr;
    SteadyText* area_line_ = nullptr;
    /// What the search from the samples found for the target, until it changes.
    QString area_found_;
    const void* area_found_for_ = nullptr;
    QPointer<CropOverlay> overlay_;
    QPointer<ImageView> filtered_;
    std::optional<CropDrag> drag_;
    /// The settings when the drag in progress was pressed.
    std::optional<ParameterSet> pressed_;
    std::optional<QPointF> pointer_;
    bool space_ = false;
    /// The settings before the first drag since they were set otherwise, and those the latest
    /// drag left (to tell a change by the user's fields from one of the drag).
    std::optional<ParameterSet> before_drags_;
    std::optional<ParameterSet> after_drag_;
};

} // namespace starbench::app
