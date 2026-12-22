// SPDX-License-Identifier: GPL-3.0-or-later

// The scales of radius 8 to 64 of the multiscale median transform (median_transform.h) on a GPU
// device: multiscale/disc_median.comp computes the same medians, so the result is the CPU's bit
// for bit. The other radii stay on the CPU: below 8 it takes as long as the copies to and from
// the device, and above 64 the kernel would need more memory per work group than devices offer.
//
// A run keeps one DeviceMedian for all its layers and channels, which share its buffers. The
// source and the result of a scale lie on the device whole, or in strips of rows where its
// memory or its largest buffer is too small for that.

#pragma once

#include "gpu/gpu_common.h"
#include "multiscale/median_transform.h"

#include <starbench/gpu.h>
#include <starbench/process.h>

#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace starbench::detail {

/// Whether the device computes scales of this radius: 8, 16, 32 and 64.
[[nodiscard]] constexpr bool device_takes_median_radius(std::size_t radius) noexcept {
    return radius == 8 || radius == 16 || radius == 32 || radius == 64;
}

/// The device's part in the medians of one run of a process.
class DeviceMedian {
  public:
    /// Prepares the device of context, which must not be null, for planes of the size: reserves
    /// its memory (reserve_gpu_memory), which may wait for other runs of this program, and makes
    /// the buffers, so that a process knows before its first step whether it has them. Where the
    /// device cannot take part, refusal() says why. Throws ProcessCancelled when the run is
    /// cancelled while it waits, GpuMemoryError if the device refuses the memory after all, and
    /// GpuError if it fails.
    DeviceMedian(const ExecutionContext& context, PlaneSize size);
    ~DeviceMedian();
    DeviceMedian(const DeviceMedian&) = delete;
    DeviceMedian& operator=(const DeviceMedian&) = delete;

    /// Why the device takes no part, to follow "... ran on the processor: "; empty if it does.
    [[nodiscard]] const std::string& refusal() const noexcept;

    /// Notes that the run will need the kernel of a scale. A kernel takes a few tenths of a second
    /// to compile the first time on a device, so the first scale that lacks its own compiles
    /// all those noted at once, on the threads its context allows (parallel_for).
    void prepare(std::size_t radius, MedianDiscs disc_choice);

    /// median_scale on the device, for planes of the size given to the constructor. False, with
    /// target in no particular state, where the CPU has to compute the scale: a radius the
    /// device does not take, a refusal, or a plane on which the search for a median took too
    /// many steps. Honours the cancellation of context (ProcessCancelled); throws GpuError if
    /// the device fails, and std::invalid_argument for planes of another size.
    [[nodiscard]] bool scale(std::span<const double> source, std::size_t radius,
                             std::span<double> target, const ExecutionContext& context,
                             MedianDiscs disc_choice = MedianDiscs::two_mean);

    /// For tests: the scales the device computed, and those that took too many steps; and the
    /// steps a tile of 32 x 32 samples may take, instead of the usual number.
    [[nodiscard]] std::size_t scales_computed() const noexcept;
    [[nodiscard]] std::size_t scales_given_up() const noexcept;
    void limit_steps(unsigned steps) noexcept;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

/// median_scale (median_transform.h) on the device where device is not null and takes the scale,
/// else on the CPU, with the same result. A scale the device gives up is computed on the CPU,
/// which context is told (report_processor); the progress the device reported stands then.
void median_scale_with(DeviceMedian* device, std::span<const double> source, PlaneSize size,
                       std::size_t radius, std::span<double> target, std::size_t scratch_bytes,
                       const ExecutionContext& context,
                       MedianDiscs disc_choice = MedianDiscs::two_mean);

} // namespace starbench::detail
