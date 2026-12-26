// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_picking.h"

#include "image_view.h"

#include <QEvent>

#include <algorithm>
#include <vector>

namespace starbench::app {

namespace {

/// The picking overlays of a view except one.
std::vector<PickingOverlay*> other_overlays(const ImageView& view, const PickingOverlay* own) {
    std::vector<PickingOverlay*> others;
    for (QObject* child : view.children()) {
        // One that is being destroyed is no picking overlay any more.
        if (auto* other = dynamic_cast<PickingOverlay*>(child); other != nullptr && other != own) {
            others.push_back(other);
        }
    }
    return others;
}

} // namespace

PickingOverlay::PickingOverlay(ImageView& view) : QWidget(&view), view_(view) {
    setAttribute(Qt::WA_NoSystemBackground);
    setMouseTracking(true);
    setGeometry(view.rect());
    view.installEventFilter(this);
}

PickingOverlay::~PickingOverlay() {
    if (takes_clicks_) {
        takes_clicks_ = false;
        tell_others();
    }
}

void PickingOverlay::stop_others(const ImageView& view, const PickingOverlay* own) {
    for (PickingOverlay* other : other_overlays(view, own)) {
        if (other->picking()) {
            other->stop_picking();
        }
    }
}

void PickingOverlay::set_takes_clicks(bool takes) {
    if (takes_clicks_ != takes) {
        takes_clicks_ = takes;
        tell_others();
    }
}

bool PickingOverlay::another_takes_clicks() const {
    const std::vector<PickingOverlay*> others = other_overlays(view_, this);
    return std::any_of(others.begin(), others.end(),
                       [](const PickingOverlay* other) { return other->takes_clicks(); });
}

void PickingOverlay::tell_others() const {
    for (PickingOverlay* other : other_overlays(view_, this)) {
        other->others_changed();
    }
}

bool PickingOverlay::eventFilter(QObject* watched, QEvent* event) {
    if (watched == &view_ && event->type() == QEvent::Resize) {
        setGeometry(view_.rect());
    }
    return false;
}

} // namespace starbench::app
