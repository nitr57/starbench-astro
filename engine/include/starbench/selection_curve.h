// SPDX-License-Identifier: GPL-3.0-or-later

// What brightness_selection compares with its limits and the weight it gives each value, as the
// process computes them: for a user interface that draws the histogram of the values with the
// weights over it, and for anything else that needs them without running the process.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <span>
#include <vector>

namespace starbench {

/// The value of each pixel that brightness_selection compares with its limits, for its
/// parameters (source, brightness): a single-channel image of the image's size, with the values
/// as the process measures them before it limits them to 0..1 (NaN where the process finds no
/// value). The header is the image's.
///
/// Throws ParameterError if the set has no such parameters and ProcessCancelled.
[[nodiscard]] Image range_selection_values(const Image& image, const ParameterSet& parameters,
                                           const ExecutionContext& context = {});

/// The weight brightness_selection gives a pixel of each of the values for its parameters
/// (lower, upper, softness, screening, invert), before the blur: the same function as the
/// process, with the value limited to 0..1 and the weight rounded to a float. NaN gives the weight
/// of a pixel without a value (0, or 1 with Invert).
///
/// Throws ParameterError if the set has no such parameters.
[[nodiscard]] std::vector<double> range_selection_weights(const ParameterSet& parameters,
                                                          std::span<const double> values);

} // namespace starbench
