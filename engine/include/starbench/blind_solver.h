// SPDX-License-Identifier: GPL-3.0-or-later

// Blind solving: the rough position of an image on the sky, found from its stars alone without a
// centre or a scale, which the plate solver (starbench/plate_solver.h) then refines.
//
// The engine has no blind solver of its own. It runs Skyshot, a blind plate solver of its own
// author (Apache-2.0), as the external tool "skyshot" (starbench/external_tools.h): a separate
// program that the user builds or installs, with an index of the sky that the user downloads.
// Starbench contains neither. The command line it relies on (docs/CLI.md of skyshot-solver 0.1.0,
// the JSON envelope of schema_version 1):
//
//     skyshot solve <stars.json> --index <folder> --deadline-ms <ms> [--min-fov <deg>]
//                   [--max-fov <deg>]
//
// <stars.json> is a StarField document, {"width", "height", "stars": [{"x", "y", "flux",
// "sigma"}]}: the stars that measure_stars found, so that the image itself is not written. Their
// positions go over as they are, with the centre of the top left pixel at (0.5, 0.5); Skyshot takes
// ((width - 1) / 2, (height - 1) / 2) as the image's centre, half a pixel from Starbench's, which
// does not matter for the start of a search. The program prints one JSON document on standard
// output with "schema_version" 1 and a "solution" whose "status" is "solved", "unsolved",
// "timeout", "cancelled", "invalid_input" or "ambiguous", and when solved "ra" and "dec" (degrees,
// the sky position of the image's centre), "scale_arcsec", "fov_width_deg" and "n_matches" (with
// further fields that are not read). It exits with 0 when solved, 1 when unsolved or ambiguous, 2
// for a failure of its arguments, its index or its input.
//
// Only the centre and the scale of the answer are used. Skyshot's solution is a gnomonic
// projection without distortion terms and against its own catalogue; the plate solver fits the
// solution that is written into the image itself, around that centre, against Starbench's
// catalogue.
//
// The index. Skyshot needs the folder of its index (its "full" index, or a DEEP index for narrow
// fields). The first of these decides: the folder set with set_skyshot_index (the program's
// settings, the command line's --skyshot-index, Python's starbench.set_skyshot_index); the
// environment variable STARBENCH_SKYSHOT_INDEX. There is no search for it.
//
// Threads. Every function may be called from any thread.

#pragma once

#include <starbench/world_coordinates.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace starbench {

struct StarMeasurement;

/// Where a blind solver puts the image.
struct BlindPosition {
    /// The sky position of the image's centre.
    SkyPosition centre;
    /// The pixel scale in arcseconds per pixel.
    double pixel_scale = 0.0;
    /// The width of the field in degrees.
    double field_width = 0.0;
    /// The stars the blind solver matched.
    std::size_t matched = 0;
    /// The blind solver and its version, for the user: "Skyshot 0.1.0" (its version command is
    /// run once for each program file), or "Skyshot" when its version is not known.
    std::string solver;
};

/// How a blind solve ended.
enum class BlindSolveStatus {
    /// A position was found.
    found,
    /// No blind solver can run: the program or its index was not found.
    unavailable,
    /// The blind solver ran and found no position (or found two that it could not tell apart).
    not_found,
    /// Cancelled.
    cancelled,
    /// The blind solver failed: it could not be started, or it rejected its input or its index.
    failed,
};

/// The identifier of a status, such as "not_found".
[[nodiscard]] std::string_view blind_solve_status_identifier(BlindSolveStatus status) noexcept;

/// The outcome of a blind solve.
struct BlindSolveResult {
    BlindSolveStatus status = BlindSolveStatus::not_found;
    /// For the user (English, one or two sentences): where the image was found, or why not.
    std::string message;
    /// With found.
    std::optional<BlindPosition> position;
};

/// What a blind solve may do.
struct BlindSolveRequest {
    /// The longest the search may take. The blind solver's own start (mapping its index) comes on
    /// top of it.
    std::chrono::milliseconds deadline{10000};
    /// The narrowest and the widest field to consider, in degrees across the image's width; none
    /// for no limit.
    std::optional<double> least_field;
    std::optional<double> most_field;
    /// Stops the run when another thread sets it; may be null.
    const std::atomic<bool>* cancel = nullptr;
    /// Receives a line about what the blind solver does; may be empty.
    std::function<void(std::string_view message)> progress;
};

/// A blind solver: what skyshot_blind_solve does, or a stand-in of the tests.
using BlindSolver =
    std::function<BlindSolveResult(const StarMeasurement& stars, const BlindSolveRequest& request)>;

/// The most stars that are handed to Skyshot, the brightest first.
inline constexpr std::size_t most_blind_stars = 1000;

/// Sets the folder of Skyshot's index; an empty path removes the setting, so that the
/// environment variable decides.
void set_skyshot_index(const std::filesystem::path& folder);

/// The folder set with set_skyshot_index; empty if none.
[[nodiscard]] std::filesystem::path skyshot_index_setting();

/// The folder of Skyshot's index as described at the top: the setting, else the environment
/// variable; empty if neither is set.
[[nodiscard]] std::filesystem::path skyshot_index();

/// Why a blind solve with Skyshot cannot run, for the user, with what to install or set and
/// where; nothing if its program and the folder of its index are found. Does not run the
/// program.
[[nodiscard]] std::optional<std::string> skyshot_unavailable_reason();

/// Finds the position of the stars on the sky with Skyshot, as described at the top. Every
/// outcome is a result: unavailable when skyshot_unavailable_reason gives a reason.
[[nodiscard]] BlindSolveResult skyshot_blind_solve(const StarMeasurement& stars,
                                                   const BlindSolveRequest& request);

} // namespace starbench
