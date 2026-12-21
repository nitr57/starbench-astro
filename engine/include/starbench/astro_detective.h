// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <vector>

namespace starbench {

struct ChangeCandidate {
    /// Centre on the reference grid. The top left pixel centre is (0.5, 0.5).
    double x = 0.0;
    double y = 0.0;
    /// Mean difference inside half the matched FWHM, less the local sky difference.
    double change = 0.0;
    /// Absolute change in units of robust scatter, with a bright-star floor. A ranking
    /// statistic, not a probability that the source varied.
    double significance = 0.0;
};

struct DetectiveResult {
    /// Linear luminance of the comparison, registered, scaled and sky-matched, minus that
    /// of the reference. Both have the broader star width. NaN outside the overlap.
    Image difference;
    std::vector<ChangeCandidate> candidates;
    std::size_t pairs = 0;
    double rms_residual = 0.0;
    double gain = 1.0;
    double offset = 0.0;
    double fwhm = 0.0;
    double noise = 0.0;
};

/// Search two linear images of one field in the same passband, grey or RGB. Positive means
/// brighter in the comparison. Tests isolated, unsaturated stars found in either exposure.
/// Throws ProcessError for an unreliable match and ProcessCancelled on cancellation.
[[nodiscard]] DetectiveResult detect_changes(const Image& reference, const Image& comparison,
                                             double threshold = 5.0,
                                             const ExecutionContext& context = {});

} // namespace starbench
