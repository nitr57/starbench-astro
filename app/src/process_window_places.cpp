// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_window_places.h"

#include <QSettings>

namespace starbench::app {

ProcessWindowPlaces::ProcessWindowPlaces(QSettings* store) : store_(store) {}

QString ProcessWindowPlaces::position_key(const QString& process) {
    return QStringLiteral("process_windows/") + process + QStringLiteral("/position");
}

QString ProcessWindowPlaces::size_key(const QString& process) {
    return QStringLiteral("process_windows/") + process + QStringLiteral("/size");
}

ProcessWindowPlaces::Place ProcessWindowPlaces::place(const QString& process) const {
    if (const auto found = session_.find(process); found != session_.end()) {
        return found->second;
    }
    Place place;
    if (store_ == nullptr) {
        return place;
    }
    const QVariant position = store_->value(position_key(process));
    if (position.isValid() && position.canConvert<QPoint>()) {
        place.position = position.toPoint();
    }
    const QVariant size = store_->value(size_key(process));
    if (size.isValid() && size.canConvert<QSize>() && size.toSize().isValid() &&
        !size.toSize().isEmpty()) {
        place.size = size.toSize();
    }
    return place;
}

void ProcessWindowPlaces::remember(const QString& process, QPoint position,
                                   std::optional<QSize> size) {
    Place& now = session_[process];
    now.position = position;
    now.size = size;
    if (store_ == nullptr) {
        return;
    }
    store_->setValue(position_key(process), position);
    if (size) {
        store_->setValue(size_key(process), *size);
    } else {
        store_->remove(size_key(process));
    }
}

} // namespace starbench::app
