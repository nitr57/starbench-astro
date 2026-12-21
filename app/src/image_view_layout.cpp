// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_view_layout.h"

#include "image_view.h"
#include "style.h"

#include <QPaintEvent>
#include <QPainter>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>
#include <QWidgetItem>

#include <algorithm>
#include <cmath>

namespace starbench::app {

namespace {

/// A step of an arrow button, in widget pixels; the wheel over a bar moves a few of them.
constexpr int bar_single_step = 20;
/// A reach that is whole but for rounding counts as whole.
constexpr double slack = 1e-6;

/// The plain corner between the two bars, in the bars' surface.
class BarCorner final : public QWidget {
  public:
    explicit BarCorner(QWidget* parent) : QWidget(parent) {
        setAttribute(Qt::WA_OpaquePaintEvent);
        setObjectName(QStringLiteral("image_scroll_corner"));
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.fillRect(rect(), panel_colour());
    }
};

QScrollBar* make_bar(Qt::Orientation orientation, QWidget& window, const char* name) {
    auto* bar = new QScrollBar(orientation, &window);
    bar->setObjectName(QString::fromLatin1(name));
    // The keys stay with the view.
    bar->setFocusPolicy(Qt::NoFocus);
    bar->setSingleStep(bar_single_step);
    bar->hide();
    return bar;
}

} // namespace

ScrollBarsNeeded scroll_bars_needed(QSize shown, QSize room, int thickness) {
    ScrollBarsNeeded needed;
    needed.horizontal = shown.width() > room.width();
    needed.vertical = shown.height() > room.height();
    // A bar takes room from the other direction.
    if (needed.horizontal && !needed.vertical) {
        needed.vertical = shown.height() > room.height() - thickness;
    }
    if (needed.vertical && !needed.horizontal) {
        needed.horizontal = shown.width() > room.width() - thickness;
    }
    return needed;
}

ImageViewLayout::ImageViewLayout(ImageView& view, QWidget& window)
    : view_(view), horizontal_(make_bar(Qt::Horizontal, window, "image_horizontal_scroll_bar")),
      vertical_(make_bar(Qt::Vertical, window, "image_vertical_scroll_bar")),
      corner_(new BarCorner(&window)), least_(view.minimumSize()) {
    corner_->hide();
    items_ = {new QWidgetItem(&view_), new QWidgetItem(horizontal_), new QWidgetItem(vertical_),
              new QWidgetItem(corner_)};
    // The view may give room to the bars at the least size of the room.
    const int thickness = bar_thickness();
    view_.setMinimumSize((least_ - QSize(thickness, thickness)).expandedTo(QSize(1, 1)));
    connect(&view_, &ImageView::view_changed, this, &ImageViewLayout::arrange);
    connect(horizontal_, &QScrollBar::valueChanged, this,
            [this](int value) { bar_moved(Qt::Horizontal, value); });
    connect(vertical_, &QScrollBar::valueChanged, this,
            [this](int value) { bar_moved(Qt::Vertical, value); });
}

ImageViewLayout::~ImageViewLayout() {
    for (QLayoutItem* item : items_) {
        delete item;
    }
}

int ImageViewLayout::bar_thickness() const {
    return horizontal_->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, horizontal_);
}

void ImageViewLayout::addItem(QLayoutItem* item) { items_.push_back(item); }

int ImageViewLayout::count() const { return static_cast<int>(items_.size()); }

QLayoutItem* ImageViewLayout::itemAt(int index) const {
    if (index < 0 || index >= count()) {
        return nullptr;
    }
    return items_[static_cast<std::size_t>(index)];
}

QLayoutItem* ImageViewLayout::takeAt(int index) {
    if (index < 0 || index >= count()) {
        return nullptr;
    }
    QLayoutItem* item = items_[static_cast<std::size_t>(index)];
    items_.erase(items_.begin() + index);
    return item;
}

QSize ImageViewLayout::sizeHint() const { return least_; }

QSize ImageViewLayout::minimumSize() const { return least_; }

Qt::Orientations ImageViewLayout::expandingDirections() const {
    return Qt::Horizontal | Qt::Vertical;
}

void ImageViewLayout::setGeometry(const QRect& rect) {
    QLayout::setGeometry(rect);
    arrange();
}

void ImageViewLayout::arrange() {
    const QRect room = geometry();
    // The view's own changes while it is placed are read once it is.
    if (arranging_ || room.width() <= 0 || room.height() <= 0) {
        return;
    }
    arranging_ = true;
    // A view that fits the image fits it to the room, before the bars are chosen.
    const int thickness = bar_thickness();
    view_.set_room(room.size(), thickness);
    const ScrollBarsNeeded needed =
        scroll_bars_needed(view_.size_for(view_.scale()), room.size(), thickness);
    const QSize size(std::max(1, room.width() - (needed.vertical ? thickness : 0)),
                     std::max(1, room.height() - (needed.horizontal ? thickness : 0)));
    view_.setGeometry(QRect(room.topLeft(), size));
    horizontal_->setGeometry(room.left(), room.top() + size.height(), size.width(), thickness);
    vertical_->setGeometry(room.left() + size.width(), room.top(), thickness, size.height());
    corner_->setGeometry(room.left() + size.width(), room.top() + size.height(), thickness,
                         thickness);
    horizontal_->setVisible(needed.horizontal);
    vertical_->setVisible(needed.vertical);
    corner_->setVisible(needed.horizontal && needed.vertical);
    arranging_ = false;
    set_bars();
}

void ImageViewLayout::set_bars() {
    const double ratio = view_.devicePixelRatioF();
    const double scale = view_.scale();
    const QPointF origin = view_.origin();
    const QSize image = view_.image_size();
    const auto set = [&](QScrollBar& bar, int extent, int page, double position) {
        // How far the view can be moved, in widget pixels at the zoom (ImageView::clamp_view).
        const double reach =
            std::max(0.0, static_cast<double>(extent) * scale / ratio - static_cast<double>(page));
        const int maximum = std::max(0, static_cast<int>(std::ceil(reach - slack)));
        const double at = position * scale / ratio;
        // At the far end the bar is at its end, also where the reach is not whole.
        const int value = std::clamp(
            at >= reach - slack ? maximum : static_cast<int>(std::lround(at)), 0, maximum);
        const QSignalBlocker blocker(&bar);
        bar.setRange(0, maximum);
        bar.setPageStep(std::max(1, page));
        bar.setValue(value);
    };
    set(*horizontal_, image.width(), view_.width(), origin.x());
    set(*vertical_, image.height(), view_.height(), origin.y());
}

void ImageViewLayout::bar_moved(Qt::Orientation orientation, int value) {
    const double to = static_cast<double>(value) * view_.devicePixelRatioF() / view_.scale();
    QPointF origin = view_.origin();
    if (orientation == Qt::Horizontal) {
        origin.setX(to);
    } else {
        origin.setY(to);
    }
    view_.set_origin(origin);
}

} // namespace starbench::app
