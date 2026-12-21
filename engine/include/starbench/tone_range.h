// SPDX-License-Identifier: GPL-3.0-or-later

// The Range of Curves limits the mix of the result with the input. The plot uses the
// tonal weights alone. Curves and Range Selection also apply the optional spatial blur
// before inversion and brush edits.

#pragma once

#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <span>
#include <vector>

namespace starbench {

class ParameterSet;

/// The limits of a range of values, from 0 to 1, and the width of the soft transition at
/// each; with invert, the weights are 1 minus those of the range.
struct ToneRange {
    double lower = 0.0;
    double upper = 1.0;
    double softness = 0.1;
    bool invert = false;
    bool inward = false;
    double blur = 0.0;

    /// Convert handle positions to the plateau and outer ramps used by both CPU and GPU.
    [[nodiscard]] ToneRange effective() const noexcept;

    /// Whether the range limits anything: not the whole range from 0 to 1 without invert, which
    /// takes in every pixel, those without a value as well, so that the process acts as it does
    /// without a range.
    [[nodiscard]] bool limits() const noexcept {
        return lower > 0.0 || upper < 1.0 || invert || (inward && softness > 0.0);
    }

    friend bool operator==(const ToneRange&, const ToneRange&) = default;
};

/// The range the parameters of a process give, by the identifiers that PointListParameter::range
/// names. Throws ParameterError if the set has no such parameters.
[[nodiscard]] ToneRange tone_range_of(const PointRange& names, const ParameterSet& parameters);

/// Before spatial blur, the weight is 1 on the effective plateau, falling to 0 along the
/// smooth step 3 u^2 - 2 u^3 over the softness below the lower and above the upper limit, with
/// the value limited to 0..1 first and the weight rounded to a float; with invert, 1 minus that.
/// NaN gives the weight of a pixel without a value: 0, or 1 with invert. A range that does not
/// limit (ToneRange::limits) gives these weights too, though the process does not use them.
[[nodiscard]] std::vector<double> tone_range_weights(const ToneRange& range,
                                                     std::span<const double> values);

/// The parameters of Range Selection (brightness_selection) that select what the range of these
/// parameters takes in, with the effective limits, softness, blur and inversion, measured on
/// the samples as they are without Scale by value. Range Selection then gives each pixel
/// the weight with which the process mixes its result there, so that a user
/// interface can show where the range acts as it shows a selection. Throws ParameterError if the
/// set has no such parameters.
[[nodiscard]] ParameterSet range_selection_of(const PointRange& names,
                                              const ParameterSet& parameters);

} // namespace starbench
