// SPDX-License-Identifier: GPL-3.0-or-later

// Morphology on one plane of float samples: the local maximum and minimum over a disk (grey-scale
// dilation and erosion), connected parts of a set of pixels, and the distance of every pixel to
// the nearest pixel of a set.
//
// Sources: R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008),
// chapter 9 (dilation, erosion, opening and closing; grey-scale morphology in section 9.6, where
// the dilation with a flat structuring element is the maximum over it). The maximum along a line
// takes three comparisons per sample whatever its length: M. van Herk, "A fast algorithm for
// local minimum and maximum filters on rectangular and octagonal kernels", Pattern Recognition
// Letters 13 (1992), 517-521, and J. Gil and M. Werman, "Computing 2-D min, median, and max
// filters", IEEE Transactions on Pattern Analysis and Machine Intelligence 15 (1993), 504-507.
// The disk is the union of one line per row of the disk, so its maximum is the maximum of the
// line maxima of those rows. The distances are exact Euclidean distances by the lower envelope
// of parabolas of P. F. Felzenszwalb and D. P. Huttenlocher, "Distance transforms of sampled
// functions", Theory of Computing 8 (2012), 415-428, which also gives the nearest pixel.
//
// Results do not depend on the number of threads: every result sample is computed by one thread
// from the input alone.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

/// The largest (maximum is true) or smallest usable sample within the disk of the given radius
/// around each sample: the samples at offsets (dx, dy) with dx^2 + dy^2 <= radius^2, the disk
/// clipped to the plane. Unusable samples (marked 0 in usable; an empty mask means every sample
/// is usable) take no part and keep their values in target; where the disk holds no usable
/// sample the source sample is kept. A radius below 1 gives the source. target must not overlap
/// source. Each output row costs one pass along each of the 2 floor(radius) + 1 rows of the disk.
void disk_extreme(std::span<const float> source, std::span<float> target, PlaneSize size,
                  double radius, bool maximum, std::span<const std::uint8_t> usable,
                  const ExecutionContext& context);

/// Connected parts of a set of pixels (nonzero in set), pixels being connected to their eight
/// neighbours. labels receives 0 outside the set and the number of the part, from 1, inside;
/// parts are numbered in the order in which their first pixel comes in rows from the top, each
/// from the left. Returns the number of parts. Runs on the calling thread (two passes with a
/// union-find of the provisional labels); polls cancellation once per row.
std::size_t connected_parts(std::span<const std::uint8_t> set, PlaneSize size,
                            std::vector<std::uint32_t>& labels, const ExecutionContext& context);

/// The squared Euclidean distance of every pixel to the nearest pixel of a set (nonzero in set),
/// and that pixel's index (y * width + x); 0 and the pixel itself inside the set. Where the set
/// is empty, every distance is +infinity and every index is the pixel's own. Of several nearest
/// pixels, the one found by the lower envelope is taken (fixed by the order of the columns and
/// rows, not by the threads). The squares are whole numbers kept as float, exact up to 2^24.
struct NearestPixels {
    std::vector<float> squared_distance;
    std::vector<std::uint32_t> nearest;
};
[[nodiscard]] NearestPixels nearest_set_pixels(std::span<const std::uint8_t> set, PlaneSize size,
                                               const ExecutionContext& context);

} // namespace starbench::detail
