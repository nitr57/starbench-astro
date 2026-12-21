// SPDX-License-Identifier: GPL-3.0-or-later

// Making a selection from weights that a tool computed (the coverage of a shape, the pixels
// similar to a seed): feathering them and combining them with the selection a document has, as
// Document::select_shape describes. Shared by the steps that make such selections.

#pragma once

#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <optional>
#include <string>

namespace starbench::detail {

/// Throws DocumentError unless feather is 0 (no feathering) or a radius of gaussian_blur.
void check_feather(double feather);

/// The selection made from the weights made (single-channel, the document's width and height,
/// values from 0 to 1): feathered by gaussian_blur with the radius feather if it is above 0 and
/// limited to 0..1 against rounding, then combined with before by the rule of
/// SelectionCombination (with replace, or without before, made as it is; subtract without before
/// gives made inverted). Switched on; inverted as before is when combined. The image is not
/// checked; callers check it as every selection is checked. Throws ProcessCancelled.
[[nodiscard]] Selection combine_selection(const std::optional<Selection>& before, Image made,
                                          double feather, SelectionCombination combination,
                                          const ExecutionContext& context);

/// " (feather 3 px)" for a feather above 0, otherwise empty: the end of the description of a
/// selection step.
[[nodiscard]] std::string feather_words(double feather);

} // namespace starbench::detail
