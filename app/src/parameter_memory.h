// SPDX-License-Identifier: GPL-3.0-or-later

// The settings a process window had last, for the few processes whose next use starts with them
// rather than with the defaults: only Annotation, whose settings are a look that one keeps from
// picture to picture. They are kept for the rest of the session and the next starts. A window
// opened for a process icon, a step of the history or an adjustment layer shows the settings of
// that; Python, the command line and assistants start with the defaults.
//
// Values that belong to one image (value_of_one_image: the objects of its field, the title of its
// caption) are not kept, nor is a set of settings that the process refuses.

#pragma once

#include <starbench/process.h>

class QSettings;

namespace starbench::app {

class ParameterMemory {
  public:
    /// Keeps the settings in the store, which must outlive the memory.
    explicit ParameterMemory(QSettings& store);

    /// Whether the settings of the process are kept.
    [[nodiscard]] static bool keeps(const Process& process);

    /// What a new window or adjustment layer of the process starts with: the settings kept for
    /// it, with the defaults of what is not kept or not valid any more; the defaults for a
    /// process whose settings are not kept.
    [[nodiscard]] ParameterSet settings(const Process& process) const;
    /// Keeps the settings of the process in the place of those before; the defaults leave nothing
    /// in the store. Does nothing for a process whose settings are not kept and for settings that
    /// it refuses.
    void remember(const Process& process, const ParameterSet& parameters);

  private:
    QSettings& store_;
};

} // namespace starbench::app
