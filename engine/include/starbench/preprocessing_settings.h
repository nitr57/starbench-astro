// SPDX-License-Identifier: GPL-3.0-or-later

// The settings of a run of preprocessing (preprocessing_plan.h): for each process, whether it is
// on and the values of its command's parameters (the declarations of starbench/frame_commands.h,
// the same as the command's own window, command line, Python and MCP take), for all and as own
// settings of a kind of frames, a group, a target or a stack. docs/architecture.md (section
// "The plan of preprocessing") gives the rules.
//
// Scopes. Masters take settings per kind of frames and per group of raw frames; Calibration,
// Cosmetic Correction and Debayer per group of lights; Star Alignment, Combine Channels and Plate
// Solve per target; Frame Review, Local Normalisation, Integration and Drizzle Integration per
// stack. The settings that hold for one of them are the values for all with its own settings
// over them, the wider scope first (effective): for a master, those of its kind, then those of
// its group.
//
// Presets. Quick, Balanced (the default) and Thorough set the values for all of every process and
// which processes are on, never own settings; every value can be changed afterwards
// (preset_differences says what then differs from the preset).

#pragma once

#include <starbench/channels.h>
#include <starbench/integration.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <array>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::preprocessing {

/// The processes of a run, in the order the run takes them.
enum class ProcessId {
    /// The combination of raw bias, dark and flat frames into masters (masters_declaration).
    masters,
    calibration,
    /// Within the calibration (CalibrationOptions::cosmetic_correction); it writes no file of
    /// its own.
    cosmetic_correction,
    /// Of the lights of a colour camera.
    debayer,
    star_alignment,
    /// The measures of the registered lights and the rules that leave lights out of a stack
    /// (starbench/frame_review_rules.h).
    frame_review,
    local_normalisation,
    integration,
    drizzle_integration,
    combine_channels,
    plate_solve,
};
inline constexpr std::size_t process_count = 11;

/// Every process, in the order of ProcessId.
[[nodiscard]] std::array<ProcessId, process_count> all_process_ids() noexcept;

/// The identifier of a process: that of its command's declaration ("calibration", "debayer",
/// "frame_review" ...), and back.
[[nodiscard]] std::string_view process_identifier(ProcessId process) noexcept;
[[nodiscard]] std::optional<ProcessId> process_from_identifier(std::string_view identifier);

/// The declaration of a process's settings: its command's (starbench/frame_commands.h), or for
/// Frame Review, Integration and Combine Channels those below.
[[nodiscard]] const ProcessDeclaration& process_declaration(ProcessId process);

/// A setting of a process that acts in a run otherwise than in the process's own command.
struct SettingInRun {
    /// The identifier of the parameter in the process's declaration.
    std::string_view parameter;
    /// What it does in a run, as the page of the process says it.
    std::string_view effect;
    /// The message form (plan_message_forms) of the warning where the setting is not at its
    /// default, since it has no effect then; empty where it has another effect.
    std::string_view warning;
    /// Whether this holds only while Cosmetic Correction is on.
    bool with_cosmetic_correction = false;
};

/// The settings of Calibration and of Debayer that act otherwise in a run, in the order of the
/// declaration; none for the other processes. The checks of the plan warn by it, and the pages
/// of the two processes list it.
[[nodiscard]] std::span<const SettingInRun> settings_in_run(ProcessId process) noexcept;

/// The settings of Frame Review in a run: the rules (frame_review_rules.h, as rules_text writes
/// them), whether their statistics are taken per filter, and the fewest lights a stack must have
/// for the rules to apply (a stack of fewer keeps all of them). By default the rules leave out
/// the lights whose FWHM lies above 1.5 times the median of the stack and those with fewer than
/// half the median number of stars.
[[nodiscard]] const ProcessDeclaration& frame_review_declaration();

/// The settings of Integration in a run: those of its command (integration_declaration), with
/// one more rejection, Automatic by count, the default: the method is chosen by the number of
/// lights each stack integrates (automatic_integration_rejection). The limits of the methods it
/// chooses are used with it.
[[nodiscard]] const ProcessDeclaration& run_integration_declaration();

/// The rejection Automatic by count chooses for a stack of lights: none for 1 or 2 lights,
/// percentile clipping for 3 to 5, robust sigma clipping for 6 to 9 and winsorised sigma
/// clipping from 10. The bounds are those of the automatic rejection of Masters
/// (FrameRejection::automatic for frames that are normalised); from 10 lights it is
/// Integration's winsorised sigma clipping, the method of its command.
[[nodiscard]] IntegrationRejection automatic_integration_rejection(std::size_t lights) noexcept;

/// The settings of Combine Channels in a run, per target: which colour images are made from the
/// target's stacks (palette: automatic, or one of channel_presets), whether a stack of a
/// luminance filter gives an image of red, green and blue its lightness (lightness), and filter
/// names that recognise_channel_filter does not know, each with the filter it stands for
/// (filters, as "Rot=R; Klar=L; Ha 6nm=Ha").
[[nodiscard]] const ProcessDeclaration& combine_channels_declaration();

/// The settings of Combine Channels as the run takes them.
struct ColourImageSettings {
    /// The identifier of a preset of channel_presets; empty for automatic: red, green and blue
    /// where the target has those stacks (with the lightness of a luminance stack as a second
    /// image), S II, H-alpha and O III to red, green and blue where it has those, else H-alpha
    /// to red and O III to green and blue.
    std::string palette;
    bool lightness = true;
    /// The filter each name stands for, by the name in lower case without spaces.
    std::map<std::string, ChannelFilter> filters;
};

/// The settings from parameters of combine_channels_declaration. Throws ParameterError
/// (parameter "filters") for an entry that is not name=filter or names no filter
/// recognise_channel_filter knows.
[[nodiscard]] ColourImageSettings colour_image_settings(const ParameterSet& parameters);

/// The filter a stack's filter name stands for: the one the settings give it, else
/// recognise_channel_filter's.
[[nodiscard]] ChannelFilter colour_filter_of(const ColourImageSettings& settings,
                                             std::string_view filter);

/// What own settings belong to.
enum class ScopeKind {
    /// All groups, targets or stacks.
    all,
    /// A kind of frames (key: frame_kind_identifier, "bias", "dark", "flat"), for Masters.
    kind,
    /// A group (key: Group::key).
    group,
    /// A target (key: Target::key).
    target,
    /// A stack (key: Stack::key).
    stack,
};

[[nodiscard]] std::string_view scope_kind_identifier(ScopeKind kind) noexcept;
[[nodiscard]] std::optional<ScopeKind> scope_kind_from_identifier(std::string_view identifier);

struct Scope {
    ScopeKind kind = ScopeKind::all;
    std::string key;

    friend bool operator==(const Scope&, const Scope&) = default;
};

/// The scope kinds of a process's own settings, the wider first (Masters: kind, group;
/// Calibration: group; Integration: stack ...).
[[nodiscard]] std::vector<ScopeKind> scope_kinds_of(ProcessId process);

/// The own settings of one scope: whether the process is on for it, if that differs from all,
/// and values as ParameterSet::to_text writes them, by parameter.
struct OwnSettings {
    Scope scope;
    std::optional<bool> on;
    std::map<std::string, std::string> values;

    friend bool operator==(const OwnSettings&, const OwnSettings&) = default;
};

/// The settings of one process.
struct ProcessSettings {
    explicit ProcessSettings(ProcessId id);

    ProcessId process;
    bool on = true;
    /// The values for all.
    ParameterSet all;
    /// At most one entry per scope.
    std::vector<OwnSettings> own;

    /// The own settings of a scope, made where there are none.
    OwnSettings& own_settings(const Scope& scope);
    /// Those of a scope, or none.
    [[nodiscard]] const OwnSettings* find_own(const Scope& scope) const;
};

[[nodiscard]] bool operator==(const ProcessSettings& a, const ProcessSettings& b);

/// The settings that hold for the scopes, given the wider first: the values for all with the own
/// settings of each scope over them. Throws ParameterError (naming the parameter) for an own
/// value that the declaration refuses.
[[nodiscard]] ParameterSet effective(const ProcessSettings& settings,
                                     const std::vector<Scope>& scopes);

/// Whether the process is on for the scopes: the switch for all, unless an own setting of the
/// narrowest scope that has one says otherwise.
[[nodiscard]] bool effective_on(const ProcessSettings& settings, const std::vector<Scope>& scopes);

enum class Preset { quick, balanced, thorough };

[[nodiscard]] std::string_view preset_identifier(Preset preset) noexcept;
[[nodiscard]] std::optional<Preset> preset_from_identifier(std::string_view identifier);

/// The settings of every process, and the preset they started from.
struct Settings {
    Settings();

    Preset preset = Preset::balanced;
    std::vector<ProcessSettings> processes;

    [[nodiscard]] ProcessSettings& of(ProcessId process);
    [[nodiscard]] const ProcessSettings& of(ProcessId process) const;

    friend bool operator==(const Settings&, const Settings&) = default;
};

/// The settings of a preset, without own settings. Settings() are those of Balanced.
///
/// Every preset: dark optimisation Automatic, the automatic output pedestal, the registration
/// record written, weights by PSF signal, the rejection of Integration Automatic by count, the
/// crop to the common area off, Drizzle Integration, Combine Channels and Plate Solve off.
/// - Quick: Cosmetic Correction with the defects of the master dark only (no detection in each
///   light, no defects that recur), bilinear debayering, an affine model, no local
///   normalisation, no large-scale rejection, no rejection maps.
/// - Balanced: the defects of the dark, of each light and those that recur; RCD; a projective
///   model; local normalisation; no large-scale rejection; no rejection maps.
/// - Thorough: as Balanced, with distortion, large-scale rejection of high outliers and the
///   rejection maps.
[[nodiscard]] Settings preset_settings(Preset preset);

/// Sets the values for all and the switches of every process to those of the preset; own
/// settings stay.
void apply_preset(Settings& settings, Preset preset);

/// What differs from the preset in the values for all and the switches: per process, the
/// parameters (and "on" for the switch) that differ, in the order of the declarations. Empty
/// where the settings are the preset's.
[[nodiscard]] std::vector<std::pair<ProcessId, std::string>>
preset_differences(const Settings& settings, Preset preset);

} // namespace starbench::preprocessing
