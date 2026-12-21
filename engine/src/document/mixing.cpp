// SPDX-License-Identifier: GPL-3.0-or-later

#include "document/mixing.h"

#include "process/parallel.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <string>

namespace starbench::detail {

namespace {

/// Pixels per block of the parallel loop: large enough that handing out blocks costs nothing
/// measurable, small enough for even work sharing and frequent progress reports.
constexpr std::size_t pixels_per_block = std::size_t{1} << 15U;

/// Samples per block of a copy: 1 MiB.
constexpr std::size_t samples_per_copy_block = std::size_t{1} << 18U;

/// A sample for a message: six significant digits are enough to recognise a value.
std::string sample_text(float value) {
    if (std::isnan(value)) {
        return "NaN";
    }
    if (std::isinf(value)) {
        return value > 0.0F ? "infinite" : "minus infinite";
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

} // namespace

void mix_images(const float* below, const float* above, float* out, std::size_t plane_size,
                std::size_t channels, const MixWeights& weights, const ExecutionContext& context) {
    parallel_for(plane_size, pixels_per_block, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const std::size_t offset = channel * plane_size;
            for (std::size_t pixel = begin; pixel < end; ++pixel) {
                const std::size_t i = offset + pixel;
                const float lower = below == nullptr ? 0.0F : below[i];
                out[i] = mix(lower, above[i], weights.at(pixel));
            }
        }
    });
}

Image copy_image(const Image& source, const ExecutionContext& context) {
    ExecutionContext copying;
    copying.cancel = context.cancel;
    copying.thread_limit = context.thread_limit;
    // Every sample is written below.
    Image copy = Image::uninitialized(source.width(), source.height(), source.channels());
    copy.metadata() = source.metadata();
    const float* from = source.samples().data();
    float* to = copy.samples().data();
    parallel_for(source.sample_count(), samples_per_copy_block, copying,
                 [&](std::size_t begin, std::size_t end) {
                     std::memcpy(to + begin, from + begin, (end - begin) * sizeof(float));
                 });
    return copy;
}

std::optional<std::string> sample_outside_unit_range(const Image& image) {
    const auto samples = image.samples();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const float value = samples[i];
        if (value >= 0.0F && value <= 1.0F) {
            continue;
        }
        const std::size_t pixel = i % image.plane_size();
        std::string where = "the sample at x " + std::to_string(pixel % image.width()) + ", y " +
                            std::to_string(pixel / image.width());
        if (image.channels() > 1) {
            where += " in channel " + std::to_string(i / image.plane_size() + 1);
        }
        return where + " is " + sample_text(value);
    }
    return std::nullopt;
}

} // namespace starbench::detail
