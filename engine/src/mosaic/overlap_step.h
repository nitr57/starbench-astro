// SPDX-License-Identifier: GPL-3.0-or-later

// The figures of the fields of a mosaic that Join Fields reports and Match Fields predicts: the
// noise of a field, and the median difference of two fields over their overlap. Both processes
// measure them here, so that the step in units of the noise that Match Fields reports after its
// correction is the one Join Fields reports for the corrected fields. Also a box of the grid
// from a field, which the refinement of the placement measures its stars on.

#pragma once

#include <starbench/field_matching.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <cstddef>
#include <span>
#include <vector>

namespace starbench::detail {

/// Whether the field has data at the pixel of its box: every channel finite.
[[nodiscard]] bool field_has_data(const Image& image, std::size_t index) noexcept;

/// The noise of every channel of a field: the multiscale estimate of its pixels with data; 0
/// for a channel without any.
[[nodiscard]] std::vector<double> field_noise(const Image& image, const ExecutionContext& context);

/// The overlap of two fields: the pixels where both have data, and per channel the median of
/// the first minus the second over them (every k-th pixel in each direction where the overlap is
/// large, at most about 2^18 of them); NaN where they share no pixel.
struct OverlapDifference {
    std::size_t pixels = 0;
    std::vector<double> median;
};

/// The overlap of the fields with the boxes. With corrections (one per channel each, or empty),
/// a field's samples are corrected first, as correct_field corrects them.
[[nodiscard]] OverlapDifference
overlap_difference(const Image& first, const GridBox& first_box,
                   std::span<const ChannelCorrection> first_correction, const Image& second,
                   const GridBox& second_box, std::span<const ChannelCorrection> second_correction,
                   const ExecutionContext& context);

/// A box of the grid from a field whose outline is given (its header may be another image's
/// than the pixels'): resampled by its solution alone, or copied where it lies on the grid,
/// with NaN where the field has no data. No header is written. For the measurements of the
/// refinement of the placement (mosaic/placement.cpp).
[[nodiscard]] Image grid_crop(const Image& field, const FieldOutline& outline, const SkyGrid& grid,
                              const GridBox& box, Interpolation interpolation,
                              const ExecutionContext& context);

} // namespace starbench::detail
