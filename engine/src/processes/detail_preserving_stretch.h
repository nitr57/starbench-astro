// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of detail_preserving_stretch that its tests reach: what it measures on an image, the
// computation of the result on the CPU with a chosen tile size, and the constants of the method.
// detail_preserving_stretch.cpp describes the method.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <cstddef>
#include <vector>

namespace starbench::detail {

/// How the brightness of a pixel is formed from its channels.
enum class StretchBrightness {
    /// The sample of a one-channel image.
    sample,
    /// The BT.709 luminance of red, green and blue (three channels).
    luminance,
    /// The mean of the channels (two or more than three channels).
    mean,
};

/// What the process does with an image: the measured and derived numbers, for the CPU and the
/// device alike.
struct AdaptiveStretchPlan {
    /// The numbers reported to the caller (starbench/stretch_curve.h).
    DetailPreservingSettings settings;
    StretchBrightness brightness = StretchBrightness::sample;
    /// 1 / (1 - black point).
    double scale = 1.0;
    /// The noise width after the black point, s_n = w / (1 - b).
    double noise = 0.0;
    /// sigma_0, h and a of the semi-saturation sigma(A) = sigma_0 + h A^2 / (A + a).
    double sigma_zero = 0.0;
    double protection = 0.0;
    double knee = 0.0;
    double saturation = 1.0;
    std::size_t layers = 5;
    /// Whether some pixel has a brightness that is not finite (NaN or infinite samples).
    bool masked = false;
};

/// Measures the image and derives the plan (the steps 1 to 4 of detail_preserving_stretch.cpp).
/// Throws ProcessError where the process refuses the image; the messages go to the context.
[[nodiscard]] AdaptiveStretchPlan adaptive_stretch_plan(const Image& image,
                                                        const ParameterSet& parameters,
                                                        const ExecutionContext& context);

/// The result on the CPU, computed in tiles whose padded rectangles hold at most
/// max_padded_pixels pixels (0 chooses the size). The result does not depend on the tile size
/// nor on the number of threads.
[[nodiscard]] Image adaptive_stretch_on_cpu(const Image& input, const AdaptiveStretchPlan& plan,
                                            const ExecutionContext& context,
                                            std::size_t max_padded_pixels = 0);

/// The result on the device context.gpu.device (not null), in tiles, in 32-bit floating point.
/// Requires plan.masked to be false and plan.settings.unchanged to be false.
[[nodiscard]] Image adaptive_stretch_on_gpu(const Image& input, const AdaptiveStretchPlan& plan,
                                            const ExecutionContext& context);

/// The pixels of input the result of a pixel depends on, on each side: the reach of the
/// smoothings of the layers, 2 (2^layers - 1).
[[nodiscard]] std::size_t adaptive_stretch_margin(std::size_t layers);

/// The widths of the gate of the scale selection, for a step to brighter surroundings and to
/// darker ones, and the significance of a difference in noise widths of its layer.
inline constexpr double gate_to_brighter = 0.05;
inline constexpr double gate_to_darker = 0.5;
inline constexpr double gate_significance = 3.0;

/// The largest difference allowed between a sample on a GPU device and on the CPU (the bound is
/// derived in detail_preserving_stretch.cpp).
inline constexpr double adaptive_stretch_gpu_tolerance = 2e-5;

} // namespace starbench::detail
