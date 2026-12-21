// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_thumbnail.h"

#include "background.h"
#include "image_session.h"
#include "style.h"

#include <QPainter>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace starbench::app {

ImageThumbnail::ImageThumbnail(ImageSession& session, ImageView& view, QThreadPool& pool,
                               QWidget* parent)
    : QWidget(parent), session_(&session), view_(&view), pool_(pool) {
    setObjectName(QStringLiteral("image_thumbnail"));
    // The window under it handles the pointer (MinimisedWindows).
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(&session, &ImageSession::shown_changed, this, &ImageThumbnail::changed);
    connect(&view, &ImageView::view_changed, this, &ImageThumbnail::changed);
    size_ = picture_size();
}

int ImageThumbnail::device_longest(int width) const {
    // Rounded down, so that the picture is never wider than the widget.
    return static_cast<int>(std::floor(width * devicePixelRatioF() + 1e-6));
}

QSize ImageThumbnail::picture_size() const { return picture_size(width()); }

QSize ImageThumbnail::picture_size(int width) const {
    if (session_ == nullptr || width <= 0) {
        return {};
    }
    // The picture's pixels on the screen, in pixels of the widget, rounded up.
    const Image& image = *session_->shown().image;
    const QSize device = ImageView::thumbnail_size(
        QSize(static_cast<int>(image.width()), static_cast<int>(image.height())),
        device_longest(width));
    const double ratio = devicePixelRatioF();
    return QSize(static_cast<int>(std::ceil(device.width() / ratio - 1e-6)),
                 static_cast<int>(std::ceil(device.height() / ratio - 1e-6)));
}

int ImageThumbnail::heightForWidth(int width) const { return picture_size(width).height(); }

QRect ImageThumbnail::picture_rect() const {
    const QSize size = picture_size();
    return {QPoint((width() - size.width()) / 2, 0), size};
}

bool ImageThumbnail::up_to_date() const {
    return view_ != nullptr && !converting_ && shown_ &&
           shown_->same_as(view_->thumbnail(device_longest(width())));
}

void ImageThumbnail::changed() {
    const QSize size = picture_size();
    if (size != size_) {
        // Another shape: the window gives the widget another height.
        size_ = size;
        updateGeometry();
    }
    if (!isVisible() || refresh_queued_) {
        return;
    }
    // Several changes at once (a step changes what is shown and the zoom) make one picture.
    refresh_queued_ = true;
    QMetaObject::invokeMethod(this, &ImageThumbnail::refresh, Qt::QueuedConnection);
}

void ImageThumbnail::refresh() {
    refresh_queued_ = false;
    if (view_ == nullptr || !isVisible()) {
        return;
    }
    ImageView::Thumbnail wanted = view_->thumbnail(device_longest(width()));
    if ((converting_ && converting_->same_as(wanted)) ||
        (!converting_ && shown_ && shown_->same_as(wanted))) {
        return;
    }
    converting_ = wanted;
    const std::uint64_t generation = ++generation_;
    const double ratio = devicePixelRatioF();
    run_in_background<QImage>(
        pool_, this,
        [wanted](const std::function<void(double)>& /*progress*/) { return wanted.render(); },
        [this, generation, wanted, ratio](Outcome<QImage> outcome) {
            if (generation != generation_) {
                return;
            }
            converting_.reset();
            if (auto* picture = std::get_if<0>(&outcome)) {
                picture_ = std::move(*picture);
                picture_.setDevicePixelRatio(ratio);
                shown_ = wanted;
                ++conversions_;
                update();
                emit picture_changed();
            }
        });
}

void ImageThumbnail::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    // Beside a picture narrower than the widget, and until the picture is there, the colour
    // around images in the view.
    painter.fillRect(rect(), workspace_colour());
    const QRect place = picture_rect();
    if (!picture_.isNull()) {
        painter.drawImage(place.topLeft(), picture_);
        if (picture_.devicePixelRatio() != devicePixelRatioF() ||
            (shown_ && shown_->outside != workspace_colour().rgb())) {
            // On a screen of another pixel ratio, or in another theme: a picture with its
            // pixels and the grey around images.
            changed();
        }
    }
}

void ImageThumbnail::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    changed();
}

void ImageThumbnail::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // Another width: a picture of another size.
    changed();
}

} // namespace starbench::app
