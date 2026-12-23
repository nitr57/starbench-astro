// SPDX-License-Identifier: GPL-3.0-or-later

#include "file_writes.h"

#include "log.h"

#include <QFileInfo>

namespace starbench::app {

FileWrites::FileWrites(Log& log) : QObject(&log), log_(log) {}

FileWrites& FileWrites::of(Log& log) {
    if (auto* writes = log.findChild<FileWrites*>(QString{}, Qt::FindDirectChildrenOnly)) {
        return *writes;
    }
    return *new FileWrites(log);
}

int FileWrites::start(const QString& file_path) {
    files_.emplace(++count_, QFileInfo(file_path).fileName());
    return count_;
}

void FileWrites::end(int number, const QString& problem, bool reported) {
    files_.erase(number);
    if (!reported && !problem.isEmpty()) {
        log_.error(problem);
        emit failed_after_closing(problem);
    }
    emit ended(problem);
}

QStringList FileWrites::files() const {
    QStringList names;
    for (const auto& [number, name] : files_) {
        names << name;
    }
    return names;
}

} // namespace starbench::app
