// SPDX-License-Identifier: GPL-3.0-or-later

// The settings of the commands that work on frame files: Calibration, Cosmetic Correction,
// Debayer, Star Alignment, Local Normalisation, Integration, Drizzle Integration, Plate Solve
// and Masters (the combination of raw bias, dark and flat frames into masters). They are no
// processes of an image, but their settings are declared as a process's parameters are
// (starbench/process_declaration.h), so that a program shows them, keeps them and hands them on
// in one way: the windows of the graphical program show them as forms (in the user's language,
// through translated_declaration, as the texts of the processes are translated), process icons
// and the program's settings keep them as ParameterSet::to_text gives them, and the MCP tools
// describe them. Each declaration comes with its conversion into the engine's options, so that
// every program that holds such a set runs the command with the same options.
//
// The declarations name their parameters in the units a user sets them in: shares in per cent
// where the form shows per cent (the trimmed share of the flat), pedestals in data numbers of 16
// bits. What is no parameter (the files a command reads and writes, the folder of the results,
// the suffix of their names, the header keyword of the input pedestal or of the weights, the
// frame marked as the reference) is given to the conversion or set on its result by the caller.
// Identifiers are stable: they are the keys of kept settings and process icons.

#pragma once

#include <starbench/calibration.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/drizzle.h>
#include <starbench/frame_combination.h>
#include <starbench/integration.h>
#include <starbench/local_normalisation.h>
#include <starbench/plate_solver.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/registration.h>

#include <filesystem>
#include <optional>
#include <span>
#include <string>

namespace starbench {

/// Every declaration of this file, in the order of the commands above. They live as long as the
/// program; their texts are English.
[[nodiscard]] std::span<const ProcessDeclaration* const> frame_command_declarations();

/// A declaration of frame_command_declarations in the language of a user interface: each text
/// passed through translate with the identifier of the command it belongs to, as
/// translated_declaration does. The parameters Drizzle Integration takes over from Integration
/// keep Integration's texts and pass through translate with "integration", so that a word both
/// use for different things (Scale) is said in each as in its own command.
[[nodiscard]] ProcessDeclaration translated_frame_command(const ProcessDeclaration& declaration,
                                                          const DeclarationTranslator& translate);

// Calibration

/// The options of Calibration, in the sections Dark, Flat, Pedestals, Output, Overscan, Checks,
/// Cosmetic Correction and Defects; Flat and Pedestals start folded, as do the last four
/// (advanced). The section Defects holds the settings of an earlier version, used only while
/// Cosmetic Correction is off. Existing results (the identifier "overwrite", kept from when it
/// was a switch) says what becomes of a light whose result exists: Skip, by default, Replace or
/// Fail. The trimmed share of the flat and the share the automatic pedestal may leave below 0 are
/// in per cent, the pedestals in data numbers of 16 bits; the overscan is a text
/// (parse_overscan). Its credits are those of the cosmetic correction.
[[nodiscard]] const ProcessDeclaration& calibration_declaration();

/// The files of a calibration and the keyword of its input pedestal: what is no parameter.
struct CalibrationFiles {
    std::optional<std::filesystem::path> master_bias;
    std::optional<std::filesystem::path> master_dark;
    std::optional<std::filesystem::path> master_flat;
    std::optional<std::filesystem::path> master_flat_dark;
    std::optional<std::filesystem::path> defect_map;
    /// Read only by the cosmetic correction.
    std::optional<std::filesystem::path> defect_list;
    std::string input_pedestal_keyword = "PEDESTAL";
};

/// The engine's options from parameters of calibration_declaration and the files. With the
/// cosmetic correction on (cosmetic_correction), the defect map, the defect list and (with
/// cosmetic_from_dark) the master dark are its sources, the options of the section Defects are
/// not used, and CalibrationOptions::defect_map is empty. Throws ParameterError for an overscan
/// that parse_overscan refuses.
[[nodiscard]] CalibrationOptions calibration_options(const ParameterSet& parameters,
                                                     const CalibrationFiles& files = {});

/// How the results are written: the file and sample format, what becomes of existing results
/// and whether to stop at a failure. The folder and the suffix are the caller's.
[[nodiscard]] CalibrationOutput calibration_output(const ParameterSet& parameters);

// Cosmetic Correction

/// The options of Cosmetic Correction, in the sections Detection, Master Dark (folded), Line
/// Pattern (folded) and Output. The sources (master dark, defect map, defect list) and the suffix
/// are the caller's. The master dark's shares are in per cent; a hot level of 0 is none.
[[nodiscard]] const ProcessDeclaration& cosmetic_correction_declaration();

/// The engine's options from parameters of cosmetic_correction_declaration, without sources: the
/// caller sets master_dark, defect_map and defect_list.
[[nodiscard]] CosmeticCorrectionOptions cosmetic_correction_options(const ParameterSet& parameters);

/// How the results are written; the folder and the suffix are the caller's.
[[nodiscard]] CosmeticOutput cosmetic_correction_output(const ParameterSet& parameters);

// Debayer

/// The options of Debayer, in the sections Debayering and Output. The suffix is the caller's.
[[nodiscard]] const ProcessDeclaration& debayer_declaration();

/// The engine's options from parameters of debayer_declaration; the pattern "auto" is none (from
/// the frame).
[[nodiscard]] DebayerOptions debayer_options(const ParameterSet& parameters);

/// What is written and how; the folder and the suffix are the caller's.
[[nodiscard]] DebayerOutput debayer_output(const ParameterSet& parameters);

// Star Alignment

/// The name of the registration record that Star Alignment writes into its output folder when
/// asked to.
inline constexpr const char* star_alignment_record_file = "registration.json";

/// The options of Star Alignment, in the sections Stars, Matching, Resampling, Frame Acceptance
/// and Output. Reference chooses the frame of the sharpest stars, a frame the caller marks or an
/// open image of a program (reference_image, by its name), which the caller writes to a file.
/// The output folder and the suffix are the caller's.
[[nodiscard]] const ProcessDeclaration& star_alignment_declaration();

/// The engine's options from parameters of star_alignment_declaration; reference is the marked
/// frame, or the file of the open image, taken where the parameter "reference" says so (Marked
/// frame, Open image), else the reference is chosen automatically.
[[nodiscard]] RegistrationOptions
star_alignment_options(const ParameterSet& parameters,
                       const std::optional<std::filesystem::path>& reference = std::nullopt);

/// What is written: the registered frames and their format, the record
/// (star_alignment_record_file, relative to the folder) where "output" asks for it, and whether
/// results are replaced. The folder and the suffix are the caller's.
[[nodiscard]] RegistrationOutput star_alignment_output(const ParameterSet& parameters);

// Local Normalisation

/// The name of the reference that Local Normalisation saves into its output folder when asked
/// to (save_reference).
inline constexpr const char* local_normalisation_reference_file =
    "local_normalisation_reference.fits";

/// The options of Local Normalisation, in the sections Reference, Model, Outliers, Stars, Samples
/// and Outputs. The reference file, the output folder and the suffix of the normalised frames are
/// the caller's.
[[nodiscard]] const ProcessDeclaration& local_normalisation_declaration();

/// The engine's options from parameters of local_normalisation_declaration, with the output
/// folder (the reference is saved there as local_normalisation_reference_file where
/// save_reference asks for it) and the reference file, taken where the reference is File. The
/// suffix of the normalised frames is the caller's.
[[nodiscard]] LocalNormalisationOptions
local_normalisation_options(const ParameterSet& parameters,
                            const std::filesystem::path& output_directory = {},
                            const std::filesystem::path& reference_file = {});

// Integration

/// The options of Integration, in the sections Combination, Normalisation, Local Normalisation,
/// Rejection, Weights, Outputs and Region. The header keyword of the weights, the frame marked as
/// the reference and the folder of the local normalisation data are the caller's; the parameter
/// "local_normalisation" says where the caller reads those data from (none, beside the frames,
/// or in a folder).
[[nodiscard]] const ProcessDeclaration& integration_declaration();

/// The engine's options from parameters of integration_declaration. The caller sets
/// weight_keyword, reference_frame and the local normalisation data.
[[nodiscard]] IntegrationOptions integration_options(const ParameterSet& parameters);

// Drizzle Integration

/// The options of Drizzle Integration: its own (Drizzle, the rejection's tolerance and growth,
/// the weight map) and those it shares with Integration, taken over from
/// integration_declaration with their texts and Drizzle's own defaults (MAD as the scale
/// estimator, no local normalisation). open_result says whether a program opens the result.
[[nodiscard]] const ProcessDeclaration& drizzle_integration_declaration();

/// The engine's options from parameters of drizzle_integration_declaration. The integration's
/// reference is the record's (reference_frame 0) unless the parameter "reference" asks for the
/// highest weight; it writes no rejection maps and evaluates no noise. The caller sets the
/// integration's weight_keyword.
[[nodiscard]] DrizzleOptions drizzle_integration_options(const ParameterSet& parameters);

// Plate Solve

/// The settings of Plate Solve that a process icon keeps: how the scale is given (from the image,
/// a pixel scale, the optics or unknown) with its numbers, the search radius, the distortion
/// order and when the blind solver is asked. The centre is the caller's.
[[nodiscard]] const ProcessDeclaration& plate_solve_declaration();

/// The settings of Plate Solve as the solver takes them.
struct PlateSolveSettings {
    /// How the scale is given: from the image (its header keywords or its own solution, which
    /// the caller reads into the hint), given (pixel_scale), or unknown (none in the hint).
    enum class Scale { image, given, unknown };
    Scale scale = Scale::image;
    /// With Scale::given: arcseconds per pixel, from the pixel scale or from the focal length
    /// and the pixel size (pixel_scale_of).
    std::optional<double> pixel_scale;
    /// PlateSolveLimits::search_radius, in degrees.
    double search_radius = 2.0;
    /// The distortion order among the options.
    PlateSolveOptions options;
    /// PlateSolveLimits::blind.
    BlindSolveMode blind = BlindSolveMode::when_needed;
};

/// The settings from parameters of plate_solve_declaration.
[[nodiscard]] PlateSolveSettings plate_solve_settings(const ParameterSet& parameters);

// Masters

/// The options of Masters: the rejection of the combination of raw bias, dark and flat frames
/// into masters (combine_frames), Automatic by the number of frames by default, and its limits.
[[nodiscard]] const ProcessDeclaration& masters_declaration();

/// The engine's options from parameters of masters_declaration. The normalisation, the master
/// subtracted first and the memory are the caller's.
[[nodiscard]] FrameCombinationOptions masters_options(const ParameterSet& parameters);

} // namespace starbench
