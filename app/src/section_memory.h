// SPDX-License-Identifier: GPL-3.0-or-later

// Which sections of process windows the user folded or unfolded, per process: for the rest of
// the session and, with a settings store, for the next starts. A section that the user never
// folded or unfolded is shown as its declaration says (folded at first when its parameters are
// advanced). Reset in a process window sets the values back and leaves this as it is.

#pragma once

#include <QString>

#include <map>
#include <optional>
#include <utility>

class QSettings;

namespace starbench::app {

class SectionMemory {
  public:
    /// Keeps the choices in store too, or only for the session without one.
    explicit SectionMemory(QSettings* store = nullptr);

    /// Whether the user left the section of the process (by the group of its parameters, the
    /// untranslated title) folded; nothing for a section the user never folded or unfolded.
    [[nodiscard]] std::optional<bool> folded(const QString& process, const QString& section) const;
    /// Remembers that the user folded or unfolded the section.
    void remember(const QString& process, const QString& section, bool folded);

  private:
    QSettings* store_;
    /// The choices of this session, which take precedence over the store.
    std::map<std::pair<QString, QString>, bool> session_;
};

} // namespace starbench::app
