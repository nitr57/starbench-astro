// SPDX-License-Identifier: GPL-3.0-or-later

// Which way up a master dark lies whose file does not say it.

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <optional>

namespace starbench::detail {

/// Whether the rows of the master dark lie as those of the light (top_down) or turned round
/// (bottom_up), found from the hot pixels: they are at the same places of the sensor in both.
/// Both images are taken as loaded with their first row at the top. Nothing where the hot pixels
/// do not tell: images of different sizes, fewer than 50 hot pixels of the dark whose mirrored
/// place is not hot as well, or a light that shows them clearly in neither order. Units do not
/// matter, so the dark may hold its bias or not and may be in data numbers. The result is the same
/// with any number of threads. Throws ProcessCancelled.
[[nodiscard]] std::optional<RowOrder> row_order_by_hot_pixels(const Image& dark, const Image& light,
                                                              const ExecutionContext& context);

} // namespace starbench::detail
