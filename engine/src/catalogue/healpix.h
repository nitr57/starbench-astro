// SPDX-License-Identifier: GPL-3.0-or-later

// The HEALPix pixelisation of the sphere in its nested numbering, the sky tiles of the star
// catalogue: K. M. Gorski et al., "HEALPix: A Framework for High-Resolution Discretization and
// Fast Analysis of Data Distributed on the Sphere", ApJ 622, 759 (2005), section 4. At order k
// (N_side = 2^k) the sphere has 12 * 4^k pixels of equal area. Gaia uses the same numbering: the
// source_id of a Gaia DR3 source divided by 2^35 is the nested index at order 12 of its
// approximate position (Gaia DR3 documentation, gaia_source.source_id), so the sources of a tile
// of order k are those with source_id from index * 2^(35 + 2 (12 - k)) on, below the next tile's.

#pragma once

#include <starbench/world_coordinates.h>

#include <cstdint>
#include <vector>

namespace starbench::detail {

/// The order of the catalogue's tiles: 49152 tiles of 0.84 square degrees, about 0.9 degrees
/// across.
inline constexpr int catalogue_tile_order = 6;

/// The number of pixels at an order: 12 * 4^order.
[[nodiscard]] std::int64_t healpix_pixels(int order) noexcept;

/// The nested index of the pixel that holds a direction.
[[nodiscard]] std::int64_t healpix_pixel(int order, const SkyPosition& position);

/// The centre of a pixel.
[[nodiscard]] SkyPosition healpix_centre(int order, std::int64_t pixel);

/// A point of a pixel at fractions (fx, fy), each 0 to 1, of its two edges from the corner
/// nearest to the south pole of its face: (0.5, 0.5) is the centre, (0, 0) to (1, 1) the corners.
[[nodiscard]] SkyPosition healpix_point(int order, std::int64_t pixel, double fx, double fy);

/// The largest angular distance in degrees from the centre of the pixel to its boundary, with a
/// margin: every point of the pixel lies within it.
[[nodiscard]] double healpix_radius(int order, std::int64_t pixel);

/// The pixels of an order that may reach into a cone, ascending: all pixels that do, and only
/// pixels whose bounding circle (healpix_radius) does.
[[nodiscard]] std::vector<std::int64_t> healpix_cone(int order, const SkyPosition& centre,
                                                     double radius);

/// The first and the last Gaia source_id of a pixel (see the comment at the top).
[[nodiscard]] std::int64_t first_source_id(int order, std::int64_t pixel) noexcept;
[[nodiscard]] std::int64_t last_source_id(int order, std::int64_t pixel) noexcept;

/// The pixel of a Gaia source_id at an order up to 12.
[[nodiscard]] std::int64_t pixel_of_source_id(int order, std::int64_t source_id) noexcept;

} // namespace starbench::detail
