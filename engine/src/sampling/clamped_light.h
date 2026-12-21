// SPDX-License-Identifier: GPL-3.0-or-later

// The compensated clamp: the light that the clamp against ringing changes at a result pixel is
// given back to the result pixels near by, so that a resampling keeps the light of the
// unclamped kernel. starbench/layer_transform.h ("Ringing") states the rule; registration,
// the reprojection onto a sky grid, the layer transforms and the geometry processes use it for
// every kernel with negative lobes. The first result of the drizzle's rejection keeps the plain
// clamp (frames/drizzle_geometry.h says why).
//
// A first pass computes every result pixel from the source alone, as before, and notes where
// the clamp changed a value (ClampedLight::note): the light raw - clamped and the clamp's lower
// bound. The second pass (ClampedLight::give_back) is a gather in two steps, each pixel or
// note computed from the first pass's values alone and summed in a fixed order, so that the
// result does not depend on the number of threads or on how the rows are split among them:
// 1. for every note, the weight W of the result pixels within the reach (a box of 2 rx + 1 by
//    2 ry + 1 pixels about it, its own pixel included, cut at a row or column of the box in
//    which no pixel has a value) whose value lies above the note's lower bound, each by its
//    height above that bound (times its weight, where the caller gives one);
// 2. every result pixel adds, for the notes within the reach, the note's light times its own
//    height above the note's lower bound divided by W, and stops at the lowest bound of the
//    notes that take light from it.

#pragma once

#include <starbench/process.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

/// The reach of the second pass, in result pixels along x and y.
struct LightReach {
    std::size_t x = 0;
    std::size_t y = 0;
};

/// The largest reach along an axis; a wider one (an enlargement of more than about five times
/// with Lanczos-3) is cut to it.
inline constexpr std::size_t most_light_reach = 16;

/// The reach for a kernel of the radius widened by widen_x and widen_y along the source's axes,
/// under a map from the result to the source with the derivative (dqx/dpx, dqx/dpy, dqy/dpx,
/// dqy/dpy): the half widths, rounded up, of the box of result pixels that holds the kernel's
/// support about a source point, so that every source sample a clamped value used lies within
/// the reach of the result pixel nearest to it. At least 1 and at most most_light_reach.
[[nodiscard]] LightReach light_reach(double radius, double widen_x, double widen_y,
                                     const std::array<double, 4>& derivative);

/// light_reach for a kernel widened by the derivative of the map itself, as resample_frame and
/// the reprojection widen it: by max(1, |row|) of each row of the derivative.
[[nodiscard]] LightReach mapped_light_reach(double radius, const std::array<double, 4>& derivative);

/// light_reach for a projective map from the result's pixel centres to the source with the
/// matrix m (row by row) and a kernel widened by the derivative of the map, as resample_frame
/// widens it (starbench/registration.h): the widest at the centre and the corners of a result
/// of width x height pixels.
[[nodiscard]] LightReach projective_light_reach(const std::array<double, 9>& m, double radius,
                                                std::size_t width, std::size_t height);

/// The larger reach of the two along each axis.
[[nodiscard]] inline LightReach wider(LightReach a, LightReach b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y};
}

/// What the clamp changed at the pixels of a result of width x height pixels and some
/// channels, noted while the result is computed and given back afterwards.
class ClampedLight {
  public:
    ClampedLight(std::size_t width, std::size_t height, std::size_t channels);

    /// Notes that the clamp limited the value raw of the pixel at (column, row) of the channel
    /// to clamped, with lower the lower bound of the clamp there. Nothing is noted where the two
    /// are equal or either is not finite. Notes of one row must come from one thread at a time
    /// and in the order of their columns (the loops over the result do both).
    void note(std::size_t channel, std::size_t row, std::size_t column, double raw, double clamped,
              double lower) {
        const double light = raw - clamped;
        if (light != 0.0 && std::isfinite(light)) {
            rows_[channel * height_ + row].push_back(
                Note{static_cast<std::uint32_t>(column), static_cast<float>(lower), light});
        }
    }

    /// Gives the noted light back to the planes of the result (one per channel, width x height
    /// samples each, holding the clamped values rounded to 32-bit floating point). Only pixels
    /// with a finite value take part; the caller writes NaN where a pixel has no source and
    /// replaces it afterwards where it wants another value. A row or column of a note's box
    /// without such a pixel (a hole across the box, or pixels without a source along an edge)
    /// ends the box there: pixels beyond it take nothing from the note. Light a note cut (it
    /// lowered a value) with no pixel within the box above its bound stays at the note's pixel,
    /// which keeps the unclamped value (the peak of a star whose nearest samples are equal under
    /// the ringing limit). Light a note made (it lifted a value) is not taken where the pixels
    /// within the box lie less above its bound in all than that light: the note's pixel keeps the
    /// clamped value rather than a value below the bound. That happens where a star's core lies
    /// beyond the edge of the result or in a hole; in the interior the rule does not exclude it (a
    /// pixel lifted to its bound among pixels that all lie at or near their bounds), but the
    /// measurements of docs/architecture.md ("Resampling") met none. A pixel from which notes
    /// take light ends at or above the lowest of their lower bounds; that may lie below its
    /// own (a pixel on the flank of a star next to a ring). A sum beyond the largest float
    /// stops at it. Elsewhere the sum of every channel is the unclamped kernel's, to rounding.
    /// With weights (width x height values, one for all channels, from 0 to 1), each pixel's
    /// light counts by its weight: the weighted sum is kept, for a layer whose pixels the
    /// caller multiplies by their coverage afterwards (starbench/layer_transform.h).
    void give_back(std::span<float* const> planes, LightReach reach,
                   const ExecutionContext& context, const float* weights = nullptr);

    /// The number of notes (for tests and measurements).
    [[nodiscard]] std::size_t notes() const noexcept;

  private:
    struct Note {
        std::uint32_t column;
        float lower;
        /// The light raw - clamped; after the first step, the share given per unit of height.
        double light;
    };

    /// The box of a note where a row or column without a value cuts its reach: how far it
    /// reaches to the left, right, up and down of the note's pixel.
    struct Box {
        std::uint8_t left = 0;
        std::uint8_t right = 0;
        std::uint8_t up = 0;
        std::uint8_t down = 0;
        bool cut = false;
        [[nodiscard]] bool bounded() const noexcept { return cut; }
    };

    std::size_t width_ = 0;
    std::size_t height_ = 0;
    std::size_t channels_ = 0;
    /// The notes of each row of each channel, channel by channel.
    std::vector<std::vector<Note>> rows_;
    /// The boxes of the notes of each row, in the order of rows_; empty for a row none of whose
    /// boxes is cut.
    std::vector<std::vector<Box>> boxes_;
};

} // namespace starbench::detail
