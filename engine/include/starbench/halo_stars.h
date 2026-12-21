// SPDX-License-Identifier: GPL-3.0-or-later

// The stars of a run of the process halo_removal (starbench/halo_findings.h): the list of
// positions its parameter More stars holds, read and written as text, and a proposal of the
// stars of an image whose halo is worth removing, for a user interface or a script that fills
// the list. Coordinates are those of starbench/star_measurement.h: the centre of the top left
// pixel is at (0.5, 0.5).

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The position of a star, in pixels.
struct HaloStarPosition {
    double x = 0.0;
    double y = 0.0;

    friend bool operator==(const HaloStarPosition&, const HaloStarPosition&) = default;
};

/// The most stars of one run: Star x and Star y and the positions of More stars together.
inline constexpr std::size_t halo_most_stars = 16;

/// The positions a text of More stars holds, or why it holds none.
struct HaloStarList {
    std::vector<HaloStarPosition> positions;
    /// Empty where the text is valid; otherwise what is wrong with it, in a sentence.
    std::string problem;
};

/// Reads a text of More stars: positions "x, y" in pixels, separated by semicolons or line ends,
/// the two numbers of a position by a comma or by spaces, in the C locale (a point for the
/// decimals); spaces around them and empty parts do not count. Each number must be 0 or more;
/// whether a position lies inside the image is checked with the image.
[[nodiscard]] HaloStarList read_halo_stars(std::string_view text);

/// The text of More stars for positions: "x, y" with one decimal each, joined by "; ".
[[nodiscard]] std::string halo_stars_text(std::span<const HaloStarPosition> positions);

/// A star whose halo is worth removing, as propose_halo_stars finds it.
struct HaloStarProposal {
    /// The star's centre.
    double x = 0.0;
    double y = 0.0;
    /// Whether its top is flat (clipped), and the radius of its core, in pixels.
    bool saturated = false;
    double core = 0.0;
    /// The reach of its halo as Reach 0 finds it, in pixels.
    double reach = 0.0;
    /// The halo above the background at twice the radius where the rings begin (3 times the
    /// core), in noise widths of the sky there, from the power law fitted to the rings: what
    /// ranks the stars.
    double level = 0.0;
};

/// The most stars the proposal gives by default.
inline constexpr std::size_t halo_proposed_stars = 8;
/// The level (HaloStarProposal::level) from which a halo is worth removing. Stars without a halo
/// reach about 5 on the test frames (the wing of the core and the clouds about it), stars whose
/// halo a stretch shows clearly 10 and more, the brightest stars of real frames 70 to 150.
inline constexpr double halo_worth_level = 10.0;

/// Proposes the stars of a linear image whose halo is worth removing, the strongest halo first,
/// at most most of them: the largest sources that the star detection of starbench finds on the
/// brightness (stars/star_detection.h; 4 times most of them, by their area, the brighter first
/// among equals; spike pieces and hot pixels left out, but not sources too large for a star,
/// which a wide halo makes), each found and measured as halo_removal finds a star and its reach
/// (steps 1 and 2 of the process, the rings taken out to 512 pixels or 64 times the core where
/// that is more), kept where its level reaches halo_worth_level and its reach at least 4 times
/// its core, and not within 16 pixels of a star kept before it. The result is the same for every
/// number of threads.
///
/// Throws ProcessCancelled when the context's flag is set.
[[nodiscard]] std::vector<HaloStarProposal>
propose_halo_stars(const Image& image, std::size_t most = halo_proposed_stars,
                   const ExecutionContext& context = {});

} // namespace starbench
