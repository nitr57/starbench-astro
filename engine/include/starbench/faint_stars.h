// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace starbench {

/// A manual addition still has to pass the profile and brightness checks. Remember its
/// origin when it is protected so a second click can restore it.
enum class FaintStarEdit { exclude, add, exclude_added };
using FaintStarEdits = std::map<std::size_t, FaintStarEdit>;
inline constexpr std::size_t faint_star_edit_bytes = 32'000;

/// Keys are zero-based pixel indices in row order. Empty settings mean no edits.
[[nodiscard]] std::string faint_star_edits(std::size_t width, std::size_t height,
                                           const FaintStarEdits& edits);

struct FaintStar {
    /// Candidates pass the profile check but fall below the chosen detection threshold.
    /// They are available for manual addition and otherwise invisible.
    enum class State { lifted, above_limit, excluded, added, candidate };
    std::size_t index;
    State state;
    double height; // Peak above the local sky used for the brightness limit.
    double gain;   // Model multiplier at the centre, before blending overlapping windows.
    double fwhm;   // Gaussian equivalent in pixels from the model's second moments.
    double eccentricity;
};

/// The exact pass reports a shared_ptr<const FaintStarFindings>. Reuse its candidates
/// for picking without running a different detector on the displayed (lifted) image.
struct FaintStarFindings {
    std::size_t width;
    std::size_t height;
    FaintStarEdits edits;
    std::vector<FaintStar> stars;
};

} // namespace starbench
