// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <span>
#include <vector>

namespace starbench {

/// Linked measurements of the positive, finite samples. The editor and reduced previews
/// can reuse these for every setting of the same image.
struct BalancedStretchMeasurement {
    double median;       // Mean of channel medians.
    double foot;         // Lowest fitted black point.
    double peak;         // Brightest finite sample.
    std::size_t at_peak; // Number of samples exactly there, for the clipping display.
};

/// Throws ProcessError without a positive sample or with a channel median at or above white. With
/// a composite below an adjustment layer (ExecutionContext::composite) such a median is returned
/// as the median instead, without the rest: the stretch leaves that image as it is.
[[nodiscard]] BalancedStretchMeasurement
measure_balanced_stretch(const Image& image, const ExecutionContext& context = {});

/// One curve for every channel, including the plot and its predicted histogram.
struct BalancedStretchCurve {
    double black;
    double midtone;
    double white;

    [[nodiscard]] std::vector<double> values(std::span<const double> xs) const;
};

[[nodiscard]] BalancedStretchCurve balanced_stretch_curve(const BalancedStretchMeasurement& sky,
                                                          const ParameterSet& parameters);

} // namespace starbench
