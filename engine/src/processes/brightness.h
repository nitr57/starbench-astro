// SPDX-License-Identifier: GPL-3.0-or-later

// The brightness of each pixel, as the processes that make a selection measure it.

#pragma once

#include "process/float_result.h"
#include "process/parallel.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

namespace starbench::detail {

/// The luminance weights of red, green and blue of Recommendation ITU-R BT.709-6 (2015), item
/// 3.2.
inline constexpr double luminance_red = 0.2126;
inline constexpr double luminance_green = 0.7152;
inline constexpr double luminance_blue = 0.0722;

/// The brightness of every pixel: the sample of a single-channel image, the first sample of an
/// image with two channels, and for three or more channels the luminance of the first three as
/// red, green and blue (luminance_red etc.), in double precision, rounded once. Each sample goes
/// through transfer first, if it is given (per channel: transfer(channel, sample)). NaN and
/// infinities pass through the arithmetic as IEEE 754 says (a NaN in any channel gives NaN).
[[nodiscard]] inline std::vector<float>
brightness_plane(const Image& image, const ExecutionContext& context,
                 const std::function<float(std::size_t, float)>& transfer = {}) {
    const std::size_t count = image.plane_size();
    std::vector<float> plane(count);
    const bool colour = image.channels() >= 3;
    const auto at = [&](std::size_t channel, std::size_t i) {
        const float sample = image.plane(channel)[i];
        return static_cast<double>(transfer ? transfer(channel, sample) : sample);
    };
    constexpr std::size_t samples_per_block = std::size_t{1} << 16U;
    parallel_for(count, samples_per_block, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            plane[i] = colour ? float_result(luminance_red * at(0, i) + luminance_green * at(1, i) +
                                             luminance_blue * at(2, i))
                              : static_cast<float>(at(0, i));
        }
    });
    return plane;
}

} // namespace starbench::detail
