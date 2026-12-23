// SPDX-License-Identifier: GPL-3.0-or-later

// The large-scale area of a rejection mask, for the large-scale rejection of
// starbench/integration.h (IntegrationOptions::large_scale_low) and of the flats of
// starbench/frame_combination.h. docs/methods/pixel-rejection.md, section "Large-scale rejection",
// gives the method.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace starbench::detail {

/// Gives row y of a mask: writes 1 for a rejected pixel and 0 for any other into the bytes, one
/// per pixel.
using ReadMaskRow = std::function<void(std::size_t y, std::span<std::uint8_t> rejected)>;

/// Takes row y of the area: bit x % 64 of word x / 64 for pixel x, the bits beyond the row 0.
using WriteAreaRow = std::function<void(std::size_t y, std::span<const std::uint64_t> area)>;

/// The large-scale area of a mask: the pixels where the mask smoothed by layers starlet layers
/// reaches 1/2, grown by growth x 2^(layers - 1) pixels in a square.
///
/// The context gives the threads and the cancellation; the result does not depend on it, and no
/// progress is reported. read and write are called from several threads at once, read more than
/// once for some rows, also after write has been called for others: write must not change what
/// read gives. write is called once for every row.
void large_scale_area_rows(PlaneSize size, std::size_t layers, std::size_t growth,
                           const ReadMaskRow& read, const WriteAreaRow& write,
                           const ExecutionContext& context);

/// The same for a mask of a byte per pixel (1 rejected, 0 not), as a mask of the same kind.
[[nodiscard]] std::vector<std::uint8_t> large_scale_area(std::span<const std::uint8_t> rejected,
                                                         PlaneSize size, std::size_t layers,
                                                         std::size_t growth,
                                                         const ExecutionContext& context = {});

} // namespace starbench::detail
