// SPDX-License-Identifier: GPL-3.0-or-later

// The picture of Frame Review (frame_review_window.h); its plots are frame_review_plot.h.
//
// The picture (FrameReviewView) shows one frame at a time, converted for the screen by the
// engine (render_display) with the transfers the window chooses, and keeps its zoom and position
// from one frame to the next, so that the eye sees what changes. Zoom to Fit shows each frame
// whole, also frames of other sizes and after the view is resized; any other zoom keeps the
// point of the frame at the centre of the view and its scale, in pixels of the frames, so that
// frames of one size line up pixel for pixel. The wheel zooms around the pointer by the whole
// ratios of the image windows (1:3, 1:2, 1:1, 2:1 ...), dragging pans. While the zoom shows no
// more than the reduced copy holds the copy is shown; beyond it the full frame is shown once it
// has been read, and the copy, enlarged, until then (needs_full).

#pragma once

#include <starbench/display.h>
#include <starbench/image.h>

#include <QImage>
#include <QPointF>
#include <QString>
#include <QWidget>

#include <cstddef>
#include <memory>
#include <vector>

namespace starbench::app {

/// What the picture shows of a frame.
struct ReviewPicture {
    /// The reduced copy and its step; the full frame where it has been read.
    std::shared_ptr<const Image> reduced;
    std::size_t step = 1;
    std::shared_ptr<const Image> full;
    /// The size of the frame.
    std::size_t width = 0;
    std::size_t height = 0;
    /// One per channel shown, or none.
    std::vector<DisplayTransfer> transfers;

    [[nodiscard]] bool empty() const noexcept { return !reduced && !full; }
};

class FrameReviewView : public QWidget {
    Q_OBJECT

  public:
    explicit FrameReviewView(QWidget* parent = nullptr);

    void set_picture(ReviewPicture picture);
    [[nodiscard]] const ReviewPicture& picture() const noexcept { return picture_; }
    void clear();

    /// Device pixels per pixel of the frame, and the point of the frame at the centre.
    [[nodiscard]] double scale() const noexcept { return scale_; }
    [[nodiscard]] QPointF centre() const noexcept { return centre_; }
    /// Whether each frame is fitted into the view.
    [[nodiscard]] bool fits() const noexcept { return fits_; }

    void zoom_to_fit();
    void zoom_actual_pixels();
    /// Whole ratios in or out around anchor (widget coordinates), as the wheel does.
    void zoom_steps(int steps, QPointF anchor);
    /// Moves the view by device pixels.
    void pan(QPointF device_pixels);

    /// Whether the zoom shows more than the reduced copy holds.
    [[nodiscard]] bool needs_full() const;
    /// Whether the full frame is what is shown.
    [[nodiscard]] bool shows_full() const;

    /// The picture as last drawn, at the device size of the view (for tests).
    [[nodiscard]] const QImage& rendered();

  signals:
    /// The zoom or the position changed (by the user or a fit).
    void view_changed();

  protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

  private:
    [[nodiscard]] QSizeF device_size() const;
    [[nodiscard]] double fit_scale() const;
    void fit_now();
    void clamp_centre();
    void render();

    ReviewPicture picture_;
    double scale_ = 1.0;
    QPointF centre_;
    bool fits_ = true;
    bool dirty_ = true;
    QImage rendered_;
    int wheel_rest_ = 0;
    bool dragging_ = false;
    QPointF drag_from_;
};

} // namespace starbench::app
