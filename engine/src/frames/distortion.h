// SPDX-License-Identifier: GPL-3.0-or-later

// The fit of the distortion model of a frame (DistortionModel in starbench/registration.h): a
// thin-plate spline with smoothing fitted to what the matrix of a transformation leaves of the
// offsets of the pairs of stars. docs/architecture.md ("Registering frames", Distortion)
// describes the method and its sources.

#pragma once

#include <starbench/registration.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace starbench::detail {

/// A pair of stars for the fit: the star's position in the reference, the offset of its pair in
/// the frame from the image of the matrix, and the variance of that offset along each axis.
struct DistortionSample {
    double x = 0.0;
    double y = 0.0;
    double dx = 0.0;
    double dy = 0.0;
    double variance = 1.0;
};

/// The fewest pairs a distortion model is fitted to.
inline constexpr std::size_t least_distortion_pairs = 30;

/// The distortion model of the samples, or null where the samples do not show a distortion that
/// a spline predicts clearly better than no correction (cross-validation over the nodes, and a
/// paired test on the samples that are not nodes), or where they are too few. The result depends
/// on nothing but the samples and their order.
[[nodiscard]] std::shared_ptr<const DistortionModel>
fit_distortion(const std::vector<DistortionSample>& samples);

} // namespace starbench::detail
