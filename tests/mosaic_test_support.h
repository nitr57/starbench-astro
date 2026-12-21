// SPDX-License-Identifier: GPL-3.0-or-later

// A truth sky for the tests of mosaics: an analytic sky of round Gaussian stars and smooth
// emission in angular units, which any solution can render, so that fields cut from it in any
// layout (a chain, 2x2, 3x3, staggered, rotated, of different scales, with SIP distortion,
// mirrored) and the mosaic joined from them can be compared with the sky itself on the grid.
// Everything follows from the seed; no standard distribution is used (they differ between
// libraries).

#pragma once

#include <starbench/image.h>
#include <starbench/sky_mosaic.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace starbench::test {

/// A star of the truth sky.
struct MosaicStar {
    SkyPosition position;
    /// The peak above the emission.
    double peak = 0.0;
};

/// The truth sky: a level, a smooth emission of a few broad blobs, and stars of one width.
struct TruthSky {
    SkyPosition centre;
    double level = 0.05;
    /// The full width at half maximum of every star, arcseconds.
    double fwhm = 10.0;
    std::vector<MosaicStar> stars;
    /// The blobs of emission: centre, peak and width (sigma) in arcseconds.
    struct Blob {
        SkyPosition centre;
        double peak = 0.0;
        double sigma = 0.0;
    };
    std::vector<Blob> blobs;

    /// The surface brightness at a direction.
    [[nodiscard]] double value(const SkyPosition& position) const;
};

/// A sky of about star_count stars (peaks 0.1 to 0.8) and a few blobs within radius degrees of
/// the centre; stars keep at least four widths apart, so that each can be measured alone.
[[nodiscard]] TruthSky truth_sky(const SkyPosition& centre, double radius, std::size_t star_count,
                                 double fwhm, unsigned seed);

/// A field cut from the truth sky.
struct FieldCut {
    std::string name;
    SkyPosition centre;
    std::size_t width = 160;
    std::size_t height = 120;
    /// Arcseconds per pixel, the rotation and the parity as WorldCoordinates::from_pointing takes
    /// them.
    double scale = 2.0;
    double rotation = 0.0;
    bool mirrored = false;
    /// SIP terms of order 2 and 3 that move the corners by about this many pixels; 0 for none.
    double distortion = 0.0;
    /// Gaussian noise of this standard deviation, from the seed.
    double noise = 0.0;
    unsigned seed = 1;
    /// The field's value is gain * sky + offset.
    double gain = 1.0;
    double offset = 0.0;
    std::size_t channels = 1;
};

/// The solution of a cut.
[[nodiscard]] WorldCoordinates cut_solution(const FieldCut& cut);

/// The field: the sky at each pixel centre through the cut's solution, with its noise; its header
/// holds the solution. Every channel holds the same values times (1 + 0.25 channel).
[[nodiscard]] Image render_field(const TruthSky& sky, const FieldCut& cut);

/// The truth on the box of a grid: the sky at each pixel centre (as render_field, without noise),
/// channel c times (1 + 0.25 c).
[[nodiscard]] Image render_on_grid(const TruthSky& sky, const SkyGrid& grid, const GridBox& box,
                                   std::size_t channels = 1);

/// Cuts of a layout: columns x rows fields of width x height pixels at the scale, overlapping by
/// the share of a side, centred on the centre; staggered moves every other row by half a field;
/// rotation turns every field and the layout. Named "Field 1", "Field 2", ... in rows.
[[nodiscard]] std::vector<FieldCut> layout(const SkyPosition& centre, std::size_t columns,
                                           std::size_t rows, double overlap, double scale,
                                           double rotation = 0.0, bool staggered = false,
                                           std::size_t width = 160, std::size_t height = 120);

/// A field taken straight on a box of a grid, as Reproject to Sky Grid leaves it, with its own
/// brightness and background: per channel gain * truth + the background terms (in the box's
/// coordinates u, w from -1 to 1, as field_background takes them: b0 + b1 u + b2 w + b3 u^2 +
/// b4 u w + b5 w^2) + Gaussian noise of the standard deviation from the seed.
struct GridField {
    std::string name;
    GridBox box;
    /// Per channel; a missing channel has gain 1 and no background.
    std::vector<double> gain;
    std::vector<std::array<double, 6>> background;
    double noise = 0.0;
    unsigned seed = 1;
};

/// The field on its box: render_on_grid of the box with the field's gain, background and noise.
[[nodiscard]] Image render_grid_field(const TruthSky& sky, const SkyGrid& grid,
                                      const GridField& field, std::size_t channels = 1);

/// Boxes of columns x rows fields of width x height pixels overlapping by the pixels, in rows
/// from the top left, all of them centred on the grid's tangent point; named "Field 1",
/// "Field 2", ... with the seeds 1, 2, ...
[[nodiscard]] std::vector<GridField> grid_layout(std::size_t columns, std::size_t rows,
                                                 std::size_t width, std::size_t height,
                                                 std::size_t overlap);

/// A Gaussian deviate from a seed and an index, by the Box-Muller transform of two hashed
/// uniforms.
[[nodiscard]] double gaussian_deviate(unsigned seed, std::size_t index);

} // namespace starbench::test
