// SPDX-License-Identifier: GPL-3.0-or-later

// The Healing Brush (J) shares the source, alignment and brush controls with the stamp.
// The Spot Healing Brush (Shift+J) chooses nearby texture automatically, leaving the manual
// source point and alignment alone. Both tint the footprint until the engine matches the
// local background on release.
//
// The Clone Stamp: a painting tool (paint_tools.h) that paints with pixels taken from another
// place of the image (Document::clone_stroke, Cloning in starbench/brush.h), to retouch satellite
// trails, the remnants of hot pixels and other artefacts with the background next to them. It is
// a tool of SelectionTools (selection_tools.h), chosen in its tool strip, with S, or in the Layer
// menu, and paints like the brush: the same size, hardness, opacity and flow, the same keys, a
// stroke as one step on a worker thread.
//
// The source. Ctrl+click (Command on macOS) on the image sets the source point: the pixel whose
// samples go where a stroke starts. A stroke takes from the pixels at the same distance and
// direction from every pixel it paints, in whole pixels, so the samples are copied as they are,
// with their noise. With Aligned on, that offset stays for the following strokes, wherever they
// start, until a new source is set; with Aligned off, every stroke starts again from the source
// point. Each image window has its own source point; it survives switching tools and is forgotten
// when the image is closed or changes size (a crop, or undoing one). A stroke without a source is
// refused with a message that says how to set one.
//
// What it paints on and where it takes from. It paints on the pixels of the active layer (not on
// a mask, not on an adjustment layer, not on a hidden layer: the line of the tool strip says why
// not). The options choose the source: this layer, or the image (the composite of the layers up
// to and including this one, so that one can retouch on a copy of the image as a layer of its
// own, and erase a stroke there later; layers above are left out, since they act on this layer's
// result). The line of the tool strip says what the tool paints on, where it takes from, and
// before a source is set how to set one.
//
// While painting, a marker (a cross in a circle of the brush's size) shows the source moving
// along with the brush; before a stroke it stands at the source point, or with Aligned and an
// offset already set it follows the pointer at that offset. The stroke in progress shows the
// cloned pixels themselves as the view shows them (the source moved by the offset, converted for
// the screen with the view's display stretch), within the stroke's outline and with its soft edge
// only suggested, as the brush's preview does: this costs one conversion of the window's size per
// stroke and per change of the zoom, so it is cheap at any zoom. For the image as source the
// preview takes the image as the window shows it, which includes the layers above, if any.

#pragma once

#include <starbench/brush.h>

#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QString>

#include <optional>

class QAction;
class QCheckBox;
class QComboBox;
class QCursor;
class QPainter;
class QToolBar;

namespace starbench::app {

class ImageSession;

/// The pointer of Ctrl+click with the clone stamp, which sets the source.
[[nodiscard]] QCursor clone_source_cursor();

/// Draws the marker of the source at centre (widget coordinates): a cross, and a circle of the
/// brush's radius in pixels of the widget.
void draw_clone_source(QPainter& painter, QPointF centre, double radius);

/// The offset of a stroke that starts at the image point start and takes the source's samples
/// from the pixel source: from the pixel under start to source.
[[nodiscard]] PixelOffset clone_offset(QPoint source, QPointF start);

/// The options of the clone stamp in the tool strip: Aligned, and the source. Kept while the
/// program runs, not in the settings.
class CloneOptions : public QObject {
    Q_OBJECT

  public:
    /// Adds the options to the bar, hidden.
    CloneOptions(QToolBar& bar, QObject* parent);

    [[nodiscard]] bool aligned() const noexcept { return aligned_; }
    void set_aligned(bool aligned);
    [[nodiscard]] CloneSource source() const noexcept { return source_; }
    void set_source(CloneSource source);
    /// Shows or hides the options in the bar.
    void set_visible(bool visible, bool automatic);

    /// The line of the tool strip for the clone stamp on session (none without an image), with
    /// the source point of its window and the offset of aligned strokes, while a stroke is drawn
    /// if drawing.
    [[nodiscard]] QString hint(const ImageSession* session, std::optional<QPoint> source_point,
                               std::optional<PixelOffset> offset, bool drawing,
                               CloneMode mode = CloneMode::copy) const;

  signals:
    void aligned_changed(bool aligned);
    void source_changed();

  private:
    bool aligned_ = true;
    CloneSource source_ = CloneSource::layer;
    QAction* action_ = nullptr;
    QCheckBox* aligned_box_ = nullptr;
    QComboBox* source_box_ = nullptr;
};

} // namespace starbench::app
