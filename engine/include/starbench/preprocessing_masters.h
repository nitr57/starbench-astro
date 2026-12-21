// SPDX-License-Identifier: GPL-3.0-or-later

// Which master each group of frames of a preprocessing run gets (preprocessing_frames.h), and
// how well it fits. docs/architecture.md (section "Frames, groups and masters of preprocessing")
// gives the rules and their sources.
//
// A group of raw flats gets a master to subtract: a dark of the flats' exposure if one fits, else
// a bias. A group of lights gets a dark of its exposure (of any exposure when the dark is
// scaled), the flat of its filter from the nearest night that has one (the earlier on a tie), and
// a bias where one is needed: when the dark is scaled by the exposure time or optimised (always, or
// automatically for a dark that does not fit), when it does not contain the bias, or when there is
// no dark; a bias that fits is given as well where the automatic optimisation measures the factor
// of a dark that fits. A master fits when its size equals the group's and its binning, gain, offset
// and readout mode do wherever both record them; among those that fit, the one that agrees in the
// most recorded values wins, then the nearest in exposure and temperature. A master fits with a
// doubt when its temperature differs by more than 1 degree, when it is a flat of another night,
// when it does not record what the rule needs, or when another fits as well. Exposures agree
// within 1 %. The user can choose any master of the right kind, or none, for any group; the
// remarks then say what does not agree.

#pragma once

#include <starbench/preprocessing_frames.h>

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::preprocessing {

/// What a master is to a group: subtracted from flats, or the dark, flat or bias of lights.
enum class Role { subtract, dark, flat, bias };

/// "subtract", "dark", "flat", "bias".
[[nodiscard]] std::string_view role_identifier(Role role) noexcept;
[[nodiscard]] std::optional<Role> role_from_identifier(std::string_view identifier);

/// The roles of a group: subtract for raw flats; dark, flat and bias for lights; none for others.
[[nodiscard]] std::vector<Role> roles_of(const Group& group);

/// The identifier of the master a group stands for: "file:<path>" for a master the user gave,
/// "group:<key>" for the master made from a group of raw bias, dark or flat frames. Empty for
/// groups that give no master (lights, files that cannot be read, frames of unknown kind).
[[nodiscard]] std::string master_id(const Group& group, const std::vector<Frame>& frames);

/// Whether the calibration optimises the dark (its setting dark_optimisation): never, for every
/// light, or for lights whose dark does not fit (DarkMatch), measuring the factor of one that does.
enum class DarkOptimisation { never, automatic, always };

/// How the dark is used, which decides what fits and whether a bias is needed.
struct Rules {
    /// The dark scaled by the exposure time: a dark of any exposure fits.
    bool scale_dark = false;
    bool dark_includes_bias = true;
    /// Whether a flat of another night, or of a night that cannot be told, is a doubt; a
    /// calibration with one master flat for all lights does not weigh the night.
    bool compare_night = true;
    /// Optimising a dark that contains the bias takes its dark current alone, with the bias.
    DarkOptimisation dark_optimisation = DarkOptimisation::never;
    /// Whether the calibration decides whether the dark contains the bias (its
    /// dark_includes_bias "automatic"): where the HISTORY of the master dark tells
    /// (FrameFacts::includes_bias), that counts before dark_includes_bias; a master made of
    /// plain darks holds the bias; for a given master whose HISTORY does not tell, the
    /// calibration compares its median with the bias's, and a bias that fits is given for it
    /// also where the dark is not optimised.
    bool detect_dark_bias = false;
    /// The area kept by overscan, for matching a master already cropped to it.
    std::size_t cropped_width = 0;
    std::size_t cropped_height = 0;
};

/// How well the master of a role fits.
enum class Fit {
    /// It fits.
    fits,
    /// It fits with a doubt that the remarks name.
    doubtful,
    /// The group needs one and none fits.
    missing,
    /// The group does not need one (or the user chose none).
    unused,
};

/// What a remark says. The values it names are in Remark.
enum class RemarkKind {
    // Why a master does not fit.
    /// Another size: Remark::group is the master's.
    other_size,
    /// Another binning, gain or offset: Remark::value is the master's.
    other_binning,
    other_gain,
    other_offset,
    /// Another readout mode: Remark::text is the master's.
    other_readout_mode,
    /// Another exposure: Remark::value is the master's.
    other_exposure,
    /// The group's frames record no exposure, the master does (a dark that must agree).
    frames_record_no_exposure,
    /// The master records no exposure.
    records_no_exposure,
    /// Another filter: Remark::text is the master's.
    other_filter,
    /// The master has no filter.
    no_filter,
    // Doubts.
    /// The lights record no exposure, the dark does.
    lights_record_no_exposure,
    /// Another temperature: Remark::value the master's, Remark::other_value the group's.
    other_temperature,
    /// A flat of another night: Remark::text is its night.
    other_night,
    /// The night of the flat or the group is not known.
    night_unknown,
    /// Another master fits as well: Remark::group is its group.
    fits_as_well,
    /// A dark scaled from another exposure: Remark::value is the dark's.
    scaled_from,
    /// The master the user chose is no longer among the frames.
    chosen_gone,
    // Why none fits.
    /// No bias or dark fits a group of flats.
    nothing_to_subtract,
    /// No dark fits: Remark::value is the lights' exposure, if they record one.
    no_dark,
    /// There are darks of other exposures that would fit if scaled: Remark::values.
    darks_of_other_exposures,
    /// No flat fits: Remark::text is the lights' filter, empty if none.
    no_flat,
    /// No bias fits.
    no_bias,
    /// Scaling the dark needs a bias, and none fits.
    scaling_needs_bias,
    /// The dark holds no bias, and no bias fits.
    dark_without_bias,
};

struct Remark {
    RemarkKind kind = RemarkKind::other_size;
    std::optional<double> value;
    std::optional<double> other_value;
    std::string text;
    std::vector<double> values;
    /// A group, by index.
    std::optional<std::size_t> group;

    friend bool operator==(const Remark&, const Remark&) = default;
};

/// The remark in English, for the command line and reports.
[[nodiscard]] std::string remark_text(const Remark& remark, const std::vector<Group>& groups,
                                      const std::vector<Frame>& frames);

/// Whether a dark fits the lights it calibrates by exposure, temperature and gain, by the rules
/// above (exposures within 1 %, temperatures within 1 degree, the same gain); each nothing where
/// the lights or the dark do not record it. The choice of the dark's scaling reads it: a dark that
/// fits is subtracted as it is, one that does not is optimised.
struct DarkMatch {
    std::optional<bool> exposure;
    std::optional<bool> temperature;
    std::optional<bool> gain;

    /// Whether the dark fits: the exposure agrees, and neither the temperature nor the gain is
    /// known to differ.
    [[nodiscard]] bool fits() const noexcept;

    friend bool operator==(const DarkMatch&, const DarkMatch&) = default;
};

/// How a dark compares with a group of lights (DarkMatch).
[[nodiscard]] DarkMatch dark_match(const Group& lights, const Group& dark);

struct Assignment {
    Role role = Role::dark;
    /// The master's identifier (master_id); empty for none.
    std::string master;
    Fit fit = Fit::fits;
    /// Whether the user chose it (the fit "chosen").
    bool chosen = false;
    /// What does not agree or is doubtful, or why none fits.
    std::vector<Remark> remarks;
    /// For a dark of lights: how it fits by exposure, temperature and gain.
    std::optional<DarkMatch> dark;
};

/// The user's choices: for a group's key and a role, a master's identifier, or an empty text for
/// none.
using Choices = std::map<std::pair<std::string, Role>, std::string>;

/// The assignment of each role of each group, in the order of groups and of roles_of.
[[nodiscard]] std::vector<std::vector<Assignment>> assign_masters(const std::vector<Group>& groups,
                                                                  const std::vector<Frame>& frames,
                                                                  const Rules& rules,
                                                                  const Choices& choices = {});

/// The same with the rules of each group, in the order of groups: those of its own calibration
/// settings (preprocessing_plan.h, assignment_rules). Throws std::invalid_argument where there are
/// not as many rules as groups.
[[nodiscard]] std::vector<std::vector<Assignment>>
assign_masters_by_group(const std::vector<Group>& groups, const std::vector<Frame>& frames,
                        const std::vector<Rules>& rules, const Choices& choices = {});

/// A master that can be offered for a role, and why it does not fit (empty if it does).
struct Offer {
    std::string master;
    std::vector<Remark> conflicts;
};

/// The masters of the kinds the role takes (subtract: darks, then bias), those that fit first.
[[nodiscard]] std::vector<Offer> offered_masters(const std::vector<Group>& groups,
                                                 const std::vector<Frame>& frames,
                                                 std::size_t group, Role role, const Rules& rules);

} // namespace starbench::preprocessing
