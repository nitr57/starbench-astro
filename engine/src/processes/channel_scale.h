// SPDX-License-Identifier: GPL-3.0-or-later

// A factor and an offset per channel on the GPU (channel_scale.comp), shared by colour_balance,
// the correction step of neutral_background, invert and linear_fit. The results equal the CPU loops
// of those processes bit for bit; channel_scale.comp explains why. The fast variant for previews
// (channel_scale_fast.comp) computes in 32-bit floating point and keeps infinities as they are,
// which is right for factors above 0 only.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <span>

namespace starbench::detail {

/// What happens to the samples v of one channel.
struct ChannelScale {
    enum class Form {
        copy,         ///< the bits as they are
        scale,        ///< float_result(double(v) * factor)
        scale_offset, ///< float_result(double(v) * factor + offset)
    };
    Form form = Form::copy;
    double factor = 1.0;
    double offset = 0.0;
};

/// Applies scales[c] to every sample of channel c of input on the device context.gpu.device
/// (not null), tile by tile, into a new image with the input's metadata. scales has one entry
/// per channel. Throws GpuError if the device fails, and ProcessCancelled if cancelled between
/// tiles.
[[nodiscard]] Image scale_channels_on_gpu(const Image& input, std::span<const ChannelScale> scales,
                                          const ExecutionContext& context);

/// The fast variant of scale_channels_on_gpu for previews, in 32-bit floating point
/// (channel_scale_fast.comp): within fast_channel_scale_tolerance of the CPU loops for samples
/// from 0 to 1. If a channel has a factor above 4 or an offset beyond 1, where that bound does
/// not hold, the image is computed by scale_channels_on_gpu instead.
[[nodiscard]] Image fast_scale_channels_on_gpu(const Image& input,
                                               std::span<const ChannelScale> scales,
                                               const ExecutionContext& context);

inline constexpr double fast_channel_scale_tolerance = 2e-6;

struct TileOperation;
[[nodiscard]] TileOperation channel_scale_operation(std::span<const ChannelScale> values);

} // namespace starbench::detail
