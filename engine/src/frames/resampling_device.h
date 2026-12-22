// SPDX-License-Identifier: GPL-3.0-or-later

// The resampling of register_frames (starbench/registration.h) on a GPU device: the first pass
// of resample_frame, every pixel of the result from the frame's samples, runs in
// frames/resampling.comp with the CPU's arithmetic, so that the result is the CPU's bit for bit.
// Giving back the light the clamp changed (sampling/clamped_light.h) stays on the CPU, and so do
// reading, measuring and matching the frames, the nearest and bilinear interpolations, and frames
// whose scale reduces them by 2 or more.
//
// The frames a run works on at once share a few sets of buffers: while the kernel computes one
// frame, the samples and results of others are copied. A frame whose buffers do not fit the
// device goes there in strips of rows of the result, each with the rows of the frame it needs.

#pragma once

#include "gpu/gpu_common.h"
#include "sampling/clamped_light.h"

#include <starbench/gpu.h>
#include <starbench/registration.h>

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace starbench::detail {

/// The first pass of resample_frame for one frame, as frames/registration.cpp prepares it.
struct ResamplingPass {
    const Image* frame = nullptr;
    /// bicubic or lanczos3.
    Interpolation interpolation = Interpolation::lanczos3;
    double ringing_limit = 1.0;
    /// The matrix, and the widening of the kernel where it has no perspective.
    std::array<double, 9> matrix{};
    bool perspective = false;
    double widen_x = 1.0;
    double widen_y = 1.0;
    /// The correction of a distortion at every distortion_step-th pixel of the result, row by
    /// row; empty without one.
    std::span<const std::array<double, 2>> grid;
    std::size_t grid_columns = 0;
    /// The result, whose size is the reference's, and the light its clamp changes.
    Image* result = nullptr;
    ClampedLight* clamped = nullptr;
};

/// The spacing in pixels of the reference of the grid on which a distortion is evaluated.
inline constexpr std::size_t distortion_step = 16;

/// The most channels of a frame the device resamples.
inline constexpr std::size_t most_resampling_channels = 4;

/// The device's part in one run of register_frames. The functions may be called from several
/// threads at once, each for a frame of its own.
class DeviceResampling {
  public:
    /// Prepares the device of context, which must not be null, for a run whose frames and results
    /// have about the given size, at most at_once of them at a time, and reserves its memory
    /// (reserve_gpu_memory), which may wait for other runs of this program. Where the device
    /// cannot take part, note() says why and first_pass leaves everything to the CPU. Throws
    /// ProcessCancelled when the run is cancelled while it waits.
    DeviceResampling(const ExecutionContext& context, Interpolation interpolation,
                     std::size_t width, std::size_t height, std::size_t channels,
                     std::size_t at_once);
    ~DeviceResampling();
    DeviceResampling(const DeviceResampling&) = delete;
    DeviceResampling& operator=(const DeviceResampling&) = delete;

    /// Computes the pass: fills the result and notes the light. False if the CPU has to compute
    /// it instead, from the start and with fresh notes: the device takes no part in the run, the
    /// frame needs what the kernel does not do, or the device failed, after which it takes no
    /// further frame. Uses the threads of context and polls its cancellation.
    [[nodiscard]] bool first_pass(const ResamplingPass& pass, const ExecutionContext& context);

    /// Why the CPU did work of the run that was meant for the device, in sentences for the
    /// report; empty if it did none.
    [[nodiscard]] std::string note() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

/// What the device did of one frame (resample_frame_shared).
struct FrameOnDevice {
    /// The run's device; null for the CPU alone.
    DeviceResampling* device = nullptr;
    /// The first passes the device computed and those it left to the CPU: one per frame, or one
    /// per channel where each channel has a transformation of its own.
    std::size_t passes = 0;
    std::size_t left = 0;
};

/// resample_frame and resample_channels with the first pass on the device where it can; the
/// results are the same bit for bit.
[[nodiscard]] Image resample_frame_shared(const Image& frame, const FrameTransform& transform,
                                          std::size_t width, std::size_t height,
                                          const ResamplingOptions& options,
                                          const ExecutionContext& context, FrameOnDevice& on);
[[nodiscard]] Image resample_channels_shared(const Image& frame,
                                             std::span<const FrameTransform> transforms,
                                             std::size_t width, std::size_t height,
                                             const ResamplingOptions& options,
                                             const ExecutionContext& context, FrameOnDevice& on);

} // namespace starbench::detail
