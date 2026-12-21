// SPDX-License-Identifier: GPL-3.0-or-later

// Mixing of two images by a weight per pixel, the operation behind layer opacity, layer masks and
// the selection (see the rule at the top of starbench/document.h), and the check of images that
// hold weights.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>

namespace starbench::detail {

/// below + (above - below) * weight, for 0 <= weight <= 1, exact at the ends: weight 0 gives the
/// bits of below and weight 1 the bits of above. In between, finite samples are mixed in double
/// precision and rounded once, so the result lies between them; NaN and infinities are decided
/// without arithmetic, as starbench/document.h describes.
[[nodiscard]] inline float mix(float below, float above, double weight) noexcept {
    if (weight == 0.0) {
        return below;
    }
    if (weight == 1.0) {
        return above;
    }
    if (std::isfinite(below) && std::isfinite(above)) {
        const double lower = below;
        return static_cast<float>(lower + (static_cast<double>(above) - lower) * weight);
    }
    if (std::isnan(above)) {
        return above;
    }
    if (std::isnan(below)) {
        return below;
    }
    // At least one is infinite and neither is NaN.
    if (std::isinf(above) && std::isinf(below)) {
        return above == below ? above : std::numeric_limits<float>::quiet_NaN();
    }
    return std::isinf(above) ? above : below;
}

/// The weight of each pixel: factor x value, where value is 1 without values, values[pixel], or
/// 1 - values[pixel] (in double precision) when inverted. Values lie in 0..1, factor in 0..1.
struct MixWeights {
    double factor = 1.0;
    const float* values = nullptr;
    bool inverted = false;

    [[nodiscard]] double at(std::size_t pixel) const noexcept {
        if (values == nullptr) {
            return factor;
        }
        const double value = inverted ? 1.0 - static_cast<double>(values[pixel])
                                      : static_cast<double>(values[pixel]);
        return factor * value;
    }
};

/// Mixes planar images of plane_size pixels and the given number of channels:
/// out = mix(below, above, weights.at(pixel)) for every sample. below may be null, which stands
/// for black (every sample +0). out may be the same buffer as above (mixing in place), but must
/// not overlap below otherwise. Runs with detail::parallel_for over blocks of pixels, so the
/// result does not depend on the number of threads; honours progress and cancellation as
/// parallel_for does.
void mix_images(const float* below, const float* above, float* out, std::size_t plane_size,
                std::size_t channels, const MixWeights& weights, const ExecutionContext& context);

/// A copy of an image, samples and metadata, made by the threads of the context in blocks, which
/// also spreads the first touch of the new memory over the threads. Measured for a 6224 x 4168
/// RGB image (311 MB) with 64 threads: 15 ms, against 160 ms for the copy constructor of Image.
/// Honours the cancellation flag and the thread limit; reports no progress.
[[nodiscard]] Image copy_image(const Image& source, const ExecutionContext& context);

/// Describes the first sample that is NaN or outside 0..1, as "the sample at x 3, y 7 is 1.5",
/// or returns nothing if every sample lies in 0..1. Reads every sample once (-0 counts as 0).
[[nodiscard]] std::optional<std::string> sample_outside_unit_range(const Image& image);

} // namespace starbench::detail
