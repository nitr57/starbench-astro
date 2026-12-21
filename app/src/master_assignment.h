// SPDX-License-Identifier: GPL-3.0-or-later

// Which master fits each group of frames, in the program's words: the engine assigns the masters
// (assign_masters, starbench/preprocessing_masters.h, which gives the rules) and offers them; this
// file takes its assignments in the types of preprocessing_frames.h, for Calibration's check of
// its masters (calibration_check.h), and says the engine's remarks in the user's language, for
// those and for the Preprocessing window, which works with the engine's own groups
// (pipeline_texts.h).

#pragma once

#include "preprocessing_frames.h"

#include <starbench/preprocessing_frames.h>
#include <starbench/preprocessing_masters.h>

#include <QString>
#include <QStringList>

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace starbench::app::preprocessing {

/// What a master is to a group: subtracted from flats, or the dark, flat or bias of lights.
enum class Role { subtract, dark, flat, bias };

/// The roles of a group: subtract for raw flats; dark, flat and bias for lights; none for others.
[[nodiscard]] std::vector<Role> roles_of(const Group& group);

/// The identifier of the master a group stands for: "file:<path>" for a master the user gave,
/// "group:<key>" for the master made from a group of raw bias, dark or flat frames. Empty for
/// groups that give no master (lights, files that cannot be read).
[[nodiscard]] QString master_id(const Group& group, const std::vector<Frame>& frames);

/// How the dark is used, which decides what fits.
struct Rules {
    bool scale_dark = false;
    bool dark_includes_bias = true;
    /// Whether a flat of another night, or of a night that cannot be told, is a doubt; the
    /// calibration window, with its one master flat, does not weigh the night.
    bool compare_night = true;
};

/// How well the master of a role fits.
enum class Fit {
    /// It fits.
    fits,
    /// It fits with a doubt that the remarks name.
    doubtful,
    /// The group needs one and none fits.
    missing,
    /// The group does not need one.
    unused,
};

struct Assignment {
    Role role = Role::dark;
    /// The master's identifier (master_id); empty for none.
    QString master;
    Fit fit = Fit::fits;
    /// Whether the user chose it.
    bool chosen = false;
    /// Plain sentences about the fit, such as "another temperature (-5 °C against -10 °C)".
    QStringList remarks;
    /// For a dark of lights: how it fits them by exposure, temperature and gain.
    std::optional<::starbench::preprocessing::DarkMatch> dark;
};

/// The user's choices: for a group's key and a role, a master's identifier, or an empty text for
/// none.
using Choices = std::map<std::pair<QString, Role>, QString>;

/// The assignment of each role of each group, in the order of groups and of roles_of.
[[nodiscard]] std::vector<std::vector<Assignment>> assign_masters(const std::vector<Group>& groups,
                                                                  const std::vector<Frame>& frames,
                                                                  const Rules& rules,
                                                                  const Choices& choices = {});

/// A master that can be offered for a role, and why it does not fit (empty if it does).
struct Offer {
    QString master;
    QStringList conflicts;
};

/// The masters of the kinds the role takes (subtract: darks, then bias), those that fit first.
[[nodiscard]] std::vector<Offer> offered_masters(const std::vector<Group>& groups,
                                                 const std::vector<Frame>& frames,
                                                 std::size_t group, Role role, const Rules& rules);

/// What a remark names besides its values: the size of the frames of a group and the master a
/// group stands for, each by the group's index, in the user's words ("the master of darks 60 s").
struct RemarkSubjects {
    std::function<QString(std::size_t group)> size;
    std::function<QString(std::size_t group)> master;
};

/// The engine's remark about the fit of a master in the user's language.
[[nodiscard]] QString remark_text(const ::starbench::preprocessing::Remark& remark,
                                  const RemarkSubjects& subjects);

} // namespace starbench::app::preprocessing
