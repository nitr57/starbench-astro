// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace starbench::app {

inline constexpr std::uint8_t shadow_clip = 1;
inline constexpr std::uint8_t highlight_clip = 2;

struct ClipCount {
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    std::uint64_t total = 0;
};

struct Clipping {
    std::vector<ClipCount> channels;
    // At most one byte per pixel, allocated only while a warning is on.
    std::vector<std::uint8_t> mask;
};

inline bool same_shape(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels();
}

/// Compare each channel at the same pixel, before any display transfer. A pixel can lose
/// highlights in one channel and shadows in another. Non-finite samples have no level.
inline Clipping measure_clipping(const Image& image, const Image* before, bool make_mask,
                                 std::optional<std::size_t> channel = std::nullopt) {
    Clipping result;
    if (before && !same_shape(image, *before)) {
        return result;
    }
    result.channels.resize(image.channels());
    if (make_mask) {
        result.mask.resize(image.plane_size());
    }
    for (std::size_t c = 0; c < image.channels(); ++c) {
        auto& counts = result.channels[c];
        const auto values = image.plane(c);
        const auto original = before ? before->plane(c) : values;
        const bool mark = make_mask && (!channel || c == *channel);
        for (std::size_t i = 0; i < values.size(); ++i) {
            const float value = values[i];
            if (!std::isfinite(value) || (before && !std::isfinite(original[i]))) {
                continue;
            }
            ++counts.total;
            if (value <= 0.0F && (!before || original[i] > 0.0F)) {
                ++counts.low;
                if (mark) {
                    result.mask[i] |= shadow_clip;
                }
            } else if (value >= 1.0F && (!before || original[i] < 1.0F)) {
                ++counts.high;
                if (mark) {
                    result.mask[i] |= highlight_clip;
                }
            }
        }
    }
    return result;
}

/// Regular sample of the whole axis. Use each cell's centre, keeping every pixel on short axes.
inline std::vector<std::size_t> histogram_axis(std::size_t length) {
    constexpr std::size_t limit = 384;
    const auto count = length < limit ? length : limit;
    std::vector<std::size_t> axis(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto centre = (static_cast<double>(i) + 0.5) / static_cast<double>(count);
        axis[i] = static_cast<std::size_t>(centre * static_cast<double>(length));
    }
    return axis;
}

} // namespace starbench::app
