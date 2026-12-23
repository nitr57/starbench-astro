// SPDX-License-Identifier: GPL-3.0-or-later

// The least-squares fit of an astrometric solution to pairs of image positions and sky positions,
// for the plate solver (starbench/plate_solver.h), and the projection onto the tangent plane that
// it works in.
//
// The model is that of starbench/world_coordinates.h: the gnomonic projection (Calabretta &
// Greisen 2002, A&A 395, 1077, section 5.1.3) and the SIP polynomials (Shupe et al. 2005, ASP
// Conf. Ser. 347, 491). With the reference pixel fixed (the image's centre), the standard
// coordinates (xi, eta) of the sky positions around the reference point are fitted as two
// polynomials of the pixel offsets (u, v) of the given order: their constant terms move the
// reference point (the fit is repeated around the moved point until they vanish), their linear
// terms are the matrix CD, and their terms of order 2 and above, taken back through CD, are the
// SIP polynomials A and B. The offsets are divided by a length near the image's half diagonal, so
// that the normal equations stay well conditioned up to the highest order. Pairs whose residual
// exceeds 3.5 standard deviations, estimated robustly from the median residual (for errors that
// are normal in both axes the residual follows a Rayleigh distribution, whose median is
// 1.1774 sigma), are left out and the fit repeated until no more pairs go, eight times at most. AP
// and BP, the inverse polynomials, are fitted to the inverse of A and B on a grid over the image.

#pragma once

#include <starbench/world_coordinates.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench::detail {

/// The standard coordinates (xi towards the east, eta towards the north) of a sky position on
/// the plane tangent to the sphere at a centre, in degrees; nothing for a position 90 degrees or
/// more away.
[[nodiscard]] std::optional<std::array<double, 2>> tangent_coordinates(const SkyPosition& centre,
                                                                       const SkyPosition& position);

/// The sky position of standard coordinates in degrees around a centre.
[[nodiscard]] SkyPosition from_tangent_coordinates(const SkyPosition& centre, double xi,
                                                   double eta);

/// The number of terms of a polynomial in two variables of the order: (order + 1)(order + 2) / 2.
[[nodiscard]] constexpr std::size_t polynomial_terms(int order) noexcept {
    const auto n = static_cast<std::size_t>(order < 0 ? 0 : order);
    return (n + 1) * (n + 2) / 2;
}

/// The highest order up to the one asked for (0 for no distortion) whose polynomials the number
/// of pairs carries: at least three pairs per term. -1 when the pairs do not carry even the
/// linear transformation (fewer than 9).
[[nodiscard]] int carried_order(std::size_t pairs, int order) noexcept;

/// A star of the image and the sky position of its catalogue star.
struct FitPair {
    PixelPosition pixel;
    SkyPosition sky;
};

/// A fitted solution.
struct PlateFit {
    WorldCoordinates coordinates;
    /// The order of the SIP polynomials (0 for none).
    int order = 0;
    /// Indices of the pairs kept, ascending.
    std::vector<std::size_t> kept;
};

/// Fits a solution with the reference pixel given to the pairs, starting from a reference point
/// near the truth, with SIP polynomials of the order (lowered as carried_order says), leaving out
/// pairs that do not fit. The inverse polynomials are fitted over an image of the size. Nothing
/// when too few pairs remain, the fit is degenerate or recentring fails. In the last case
/// leave a diagnostic for the solver if no later trial succeeds.
[[nodiscard]] std::optional<PlateFit> fit_plate(std::span<const FitPair> pairs,
                                                const PixelPosition& reference_pixel,
                                                const SkyPosition& start, int order,
                                                std::size_t width, std::size_t height,
                                                std::string* recentring_problem = nullptr);

/// Fits AP and BP to the inverse of the solution's A and B over an image of the size: polynomials
/// of the same order, on a grid of 24 by 24 points over the image.
void fit_inverse_distortion(WorldCoordinates& coordinates, std::size_t width, std::size_t height);

} // namespace starbench::detail
