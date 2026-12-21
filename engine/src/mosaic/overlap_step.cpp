// SPDX-License-Identifier: GPL-3.0-or-later

#include "mosaic/overlap_step.h"

#include "multiscale/noise_estimate.h"
#include "process/parallel.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace starbench::detail {

namespace {

/// Samples of an overlap at most for the median of its difference.
constexpr std::size_t overlap_samples = std::size_t{1} << 18U;

/// The median of a list (the mean of the middle two for an even count); NaN for none.
double median_of(std::vector<double>& values) {
    if (values.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle),
                     values.end());
    const double upper = values[middle];
    if (values.size() % 2 == 1) {
        return upper;
    }
    const double lower =
        *std::max_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle));
    return (lower + upper) / 2.0;
}

} // namespace

bool field_has_data(const Image& image, std::size_t index) noexcept {
    for (std::size_t c = 0; c < image.channels(); ++c) {
        if (!std::isfinite(image.plane(c)[index])) {
            return false;
        }
    }
    return true;
}

std::vector<double> field_noise(const Image& image, const ExecutionContext& context) {
    const std::size_t count = image.plane_size();
    std::vector<std::uint8_t> usable(count);
    std::vector<double> noise;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const auto plane = image.plane(c);
        std::size_t usable_count = 0;
        for (std::size_t i = 0; i < count; ++i) {
            usable[i] = std::isfinite(plane[i]) ? 1 : 0;
            usable_count += usable[i];
        }
        const auto channels = static_cast<double>(image.channels());
        noise.push_back(usable_count == 0
                            ? 0.0
                            : noise_sigma(plane, {image.width(), image.height()}, usable,
                                          context.part(static_cast<double>(c) / channels,
                                                       static_cast<double>(c + 1) / channels)));
    }
    return noise;
}

OverlapDifference overlap_difference(const Image& first, const GridBox& first_box,
                                     std::span<const ChannelCorrection> first_correction,
                                     const Image& second, const GridBox& second_box,
                                     std::span<const ChannelCorrection> second_correction,
                                     const ExecutionContext& context) {
    const GridBox common = intersected(first_box, second_box);
    const std::size_t channels = first.channels();
    OverlapDifference overlap{
        .pixels = 0,
        .median = std::vector<double>(channels, std::numeric_limits<double>::quiet_NaN())};
    if (common.empty()) {
        return overlap;
    }
    const double area = static_cast<double>(common.width) * static_cast<double>(common.height);
    const auto stride = static_cast<std::size_t>(
        std::max(1.0, std::ceil(std::sqrt(area / static_cast<double>(overlap_samples)))));
    const auto index_in = [](const GridBox& box, std::int64_t x, std::int64_t y) {
        return static_cast<std::size_t>(y - box.top) * box.width +
               static_cast<std::size_t>(x - box.left);
    };
    const auto value = [](const Image& image, std::span<const ChannelCorrection> correction,
                          const GridBox& box, std::size_t c, std::size_t index, std::int64_t x,
                          std::int64_t y) {
        const float sample = image.plane(c)[index];
        if (correction.empty()) {
            return static_cast<double>(sample);
        }
        return static_cast<double>(corrected_sample(sample, correction[c].gain,
                                                    field_background(correction[c], box, x, y)));
    };
    // Per row: the pixels where both have data, and on the rows and columns of the stride the
    // differences, in row order.
    std::vector<std::size_t> row_pixels(common.height, 0);
    std::vector<std::vector<std::vector<double>>> row_differences(common.height);
    parallel_for(common.height, 16, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t j = begin; j < end; ++j) {
            const std::int64_t y = common.top + static_cast<std::int64_t>(j);
            const bool sampled_row = j % stride == 0;
            if (sampled_row) {
                row_differences[j].resize(channels);
            }
            for (std::size_t i = 0; i < common.width; ++i) {
                const std::int64_t x = common.left + static_cast<std::int64_t>(i);
                const std::size_t ia = index_in(first_box, x, y);
                const std::size_t ib = index_in(second_box, x, y);
                if (!field_has_data(first, ia) || !field_has_data(second, ib)) {
                    continue;
                }
                ++row_pixels[j];
                if (sampled_row && i % stride == 0) {
                    for (std::size_t c = 0; c < channels; ++c) {
                        row_differences[j][c].push_back(
                            value(first, first_correction, first_box, c, ia, x, y) -
                            value(second, second_correction, second_box, c, ib, x, y));
                    }
                }
            }
        }
    });
    for (const std::size_t pixels : row_pixels) {
        overlap.pixels += pixels;
    }
    for (std::size_t c = 0; c < channels; ++c) {
        std::vector<double> differences;
        for (const auto& row : row_differences) {
            if (!row.empty()) {
                differences.insert(differences.end(), row[c].begin(), row[c].end());
            }
        }
        overlap.median[c] = median_of(differences);
    }
    return overlap;
}

} // namespace starbench::detail
