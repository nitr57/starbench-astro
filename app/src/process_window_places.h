// SPDX-License-Identifier: GPL-3.0-or-later

// Where the window of a process floats, per process (and per tool window opened like one, by a
// key of its own such as "plate_solve"): for the rest of the session and, with a settings store,
// for the next starts, as the folded sections are kept (section_memory.h). A process window opens
// where the window of its process was last, in coordinates of the desktop (the top left corner
// of its frame, which the main window brings onto a screen that is there); a window that can be
// resized by hand also opens at the size it had. Every other window opens at the size its
// contents need.

#pragma once

#include <QPoint>
#include <QSize>
#include <QString>

#include <map>
#include <optional>

class QSettings;

namespace starbench::app {

class ProcessWindowPlaces {
  public:
    /// Where the window of a process was last: the top left corner of its frame on the desktop,
    /// and the size of a window that can be resized by hand.
    struct Place {
        std::optional<QPoint> position;
        std::optional<QSize> size;
    };

    /// Keeps the places in store too, or only for the session without one.
    explicit ProcessWindowPlaces(QSettings* store = nullptr);

    /// The place of the windows of the process (by its identifier); empty if nothing is known.
    [[nodiscard]] Place place(const QString& process) const;
    /// Remembers where the window of the process is, and its size if it is given; a size not
    /// given is forgotten.
    void remember(const QString& process, QPoint position, std::optional<QSize> size);

    /// The keys in the settings: "process_windows/<process>/position" and ".../size".
    [[nodiscard]] static QString position_key(const QString& process);
    [[nodiscard]] static QString size_key(const QString& process);

  private:
    QSettings* store_;
    /// The places of this session, which take precedence over the store.
    std::map<QString, Place> session_;
};

} // namespace starbench::app
