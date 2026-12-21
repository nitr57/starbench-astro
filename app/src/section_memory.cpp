// SPDX-License-Identifier: GPL-3.0-or-later

#include "section_memory.h"

#include <QSettings>
#include <QStringList>

namespace starbench::app {

namespace {

/// The titles of the sections of a process that the user folded, and of those the user unfolded,
/// under "process_sections/<process identifier>"; a title in neither list is as declared.
QString key(const QString& process, bool folded) {
    return QStringLiteral("process_sections/") + process +
           (folded ? QStringLiteral("/folded") : QStringLiteral("/unfolded"));
}

} // namespace

SectionMemory::SectionMemory(QSettings* store) : store_(store) {}

std::optional<bool> SectionMemory::folded(const QString& process, const QString& section) const {
    if (const auto found = session_.find({process, section}); found != session_.end()) {
        return found->second;
    }
    if (store_ == nullptr) {
        return std::nullopt;
    }
    if (store_->value(key(process, true)).toStringList().contains(section)) {
        return true;
    }
    if (store_->value(key(process, false)).toStringList().contains(section)) {
        return false;
    }
    return std::nullopt;
}

void SectionMemory::remember(const QString& process, const QString& section, bool folded) {
    session_[{process, section}] = folded;
    if (store_ == nullptr) {
        return;
    }
    QStringList now = store_->value(key(process, folded)).toStringList();
    QStringList other = store_->value(key(process, !folded)).toStringList();
    if (!now.contains(section)) {
        now << section;
    }
    other.removeAll(section);
    store_->setValue(key(process, folded), now);
    if (other.isEmpty()) {
        store_->remove(key(process, !folded));
    } else {
        store_->setValue(key(process, !folded), other);
    }
}

} // namespace starbench::app
