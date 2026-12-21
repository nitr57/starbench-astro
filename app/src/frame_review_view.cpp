// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_review_view.h"

#include "image_view.h"
#include "style.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>

namespace starbench::app {

namespace {

constexpr double largest_scale = 16.0;
constexpr double smallest_ratio = 1.0 / 32.0;

} // namespace

// --- The picture -------------------------------------------------------------------------------

FrameReviewView::FrameReviewView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("review_picture"));
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(160, 120);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void FrameReviewView::set_picture(ReviewPicture picture) {
    picture_ = std::move(picture);
    if (fits_) {
        fit_now();
    } else {
        clamp_centre();
    }
    dirty_ = true;
    update();
}

void FrameReviewView::clear() {
    picture_ = ReviewPicture{};
    dirty_ = true;
    update();
}

QSizeF FrameReviewView::device_size() const { return QSizeF(size()) * devicePixelRatioF(); }

double FrameReviewView::fit_scale() const {
    if (picture_.width == 0 || picture_.height == 0) {
        return 1.0;
    }
    const QSizeF room = device_size();
    return std::max(1e-6, std::min(room.width() / static_cast<double>(picture_.width),
                                   room.height() / static_cast<double>(picture_.height)));
}

void FrameReviewView::fit_now() {
    scale_ = fit_scale();
    centre_ = QPointF(static_cast<double>(picture_.width) / 2.0,
                      static_cast<double>(picture_.height) / 2.0);
}

void FrameReviewView::clamp_centre() {
    centre_.setX(std::clamp(centre_.x(), 0.0, static_cast<double>(picture_.width)));
    centre_.setY(std::clamp(centre_.y(), 0.0, static_cast<double>(picture_.height)));
}

void FrameReviewView::zoom_to_fit() {
    fits_ = true;
    fit_now();
    dirty_ = true;
    update();
    emit view_changed();
}

void FrameReviewView::zoom_actual_pixels() {
    fits_ = false;
    scale_ = 1.0;
    dirty_ = true;
    update();
    emit view_changed();
}

void FrameReviewView::zoom_steps(int steps, QPointF anchor) {
    if (steps == 0) {
        return;
    }
    const int direction = steps > 0 ? 1 : -1;
    const double smallest = std::min(fit_scale(), smallest_ratio);
    double scale = scale_;
    for (int step = 0; step != steps; step += direction) {
        const double next = next_whole_ratio(scale, direction);
        if (next > largest_scale || next < smallest) {
            break;
        }
        scale = next;
    }
    if (scale == scale_) {
        return;
    }
    // The point of the frame under the anchor stays where it is.
    const QPointF from_centre = anchor * devicePixelRatioF() -
                                QPointF(device_size().width() / 2.0, device_size().height() / 2.0);
    const QPointF point = centre_ + from_centre / scale_;
    scale_ = scale;
    centre_ = point - from_centre / scale_;
    fits_ = false;
    clamp_centre();
    dirty_ = true;
    update();
    emit view_changed();
}

void FrameReviewView::pan(QPointF device_pixels) {
    centre_ -= device_pixels / scale_;
    fits_ = false;
    clamp_centre();
    dirty_ = true;
    update();
    emit view_changed();
}

bool FrameReviewView::needs_full() const {
    if (!picture_.reduced) {
        return picture_.full != nullptr;
    }
    return picture_.step > 1 && scale_ > 1.0 / static_cast<double>(picture_.step) + 1e-9;
}

bool FrameReviewView::shows_full() const {
    return picture_.full != nullptr && (needs_full() || !picture_.reduced);
}

const QImage& FrameReviewView::rendered() {
    if (dirty_) {
        render();
    }
    return rendered_;
}

void FrameReviewView::render() {
    dirty_ = false;
    const QSize pixels = device_size().toSize();
    if (pixels.isEmpty()) {
        rendered_ = QImage();
        return;
    }
    rendered_ = QImage(pixels, QImage::Format_RGB32);
    rendered_.setDevicePixelRatio(devicePixelRatioF());
    const std::uint32_t outside = workspace_colour().rgb();
    if (picture_.empty()) {
        rendered_.fill(workspace_colour());
        return;
    }
    const bool full = shows_full();
    const Image& image = full ? *picture_.full : *picture_.reduced;
    const double step = full ? 1.0 : static_cast<double>(picture_.step);
    const double left = centre_.x() - static_cast<double>(pixels.width()) / 2.0 / scale_;
    const double top = centre_.y() - static_cast<double>(pixels.height()) / 2.0 / scale_;
    const DisplayView view{left / step, top / step, scale_ * step};
    const DisplayBuffer buffer{
        std::span<std::uint32_t>(reinterpret_cast<std::uint32_t*>(rendered_.bits()),
                                 static_cast<std::size_t>(rendered_.sizeInBytes()) / 4U),
        static_cast<std::size_t>(pixels.width()), static_cast<std::size_t>(pixels.height()),
        static_cast<std::size_t>(rendered_.bytesPerLine()) / 4U};
    std::span<const DisplayTransfer> transfers = picture_.transfers;
    if (!transfers.empty() && transfers.size() != display_channel_count(image)) {
        transfers = {};
    }
    try {
        render_display(image, view, transfers, buffer, outside);
    } catch (const std::invalid_argument&) {
        rendered_.fill(workspace_colour());
    }
}

void FrameReviewView::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    if (dirty_) {
        render();
    }
    if (rendered_.isNull()) {
        painter.fillRect(rect(), workspace_colour());
        return;
    }
    painter.drawImage(QPointF(0.0, 0.0), rendered_);
}

void FrameReviewView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (fits_) {
        fit_now();
    }
    dirty_ = true;
}

void FrameReviewView::wheelEvent(QWheelEvent* event) {
    const int turned = event->angleDelta().y();
    if ((turned > 0 && wheel_rest_ < 0) || (turned < 0 && wheel_rest_ > 0)) {
        wheel_rest_ = 0;
    }
    wheel_rest_ += turned;
    const int steps = wheel_rest_ / 120;
    if (steps != 0) {
        wheel_rest_ -= steps * 120;
        zoom_steps(steps, event->position());
    }
    event->accept();
}

void FrameReviewView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        dragging_ = true;
        drag_from_ = event->position();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void FrameReviewView::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_) {
        pan((event->position() - drag_from_) * devicePixelRatioF());
        drag_from_ = event->position();
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void FrameReviewView::mouseReleaseEvent(QMouseEvent* event) {
    if (dragging_) {
        dragging_ = false;
        unsetCursor();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

} // namespace starbench::app
