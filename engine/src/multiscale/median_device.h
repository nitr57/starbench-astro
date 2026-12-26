// SPDX-License-Identifier: GPL-3.0-or-later

// The scales of the multiscale median transform (median_transform.h) on a GPU device, whose
// kernels compute the same medians, so the result is the CPU's bit for bit. Two ways:
//
// DeviceMedian is for a process that keeps its planes in the memory of the CPU. It takes the radii
// 8 to 64 (multiscale/disc_median.comp). The others stay on the CPU: below 8 it takes as long as
// the copies to and from the device, and above 64 the kernel would need more memory per work
// group than devices offer. A run keeps one object for all its layers and channels, which share
// its buffers. The source and the result of a scale lie on the device whole, or in strips of rows
// where its memory or its largest buffer is too small for that.
//
// DevicePlaneMedian is for a process that keeps its planes on the device. Without copies the radii
// 1, 2 and 4 are worth computing there too (multiscale/small_disc_median.comp).

#pragma once

#include "gpu/gpu_common.h"
#include "multiscale/median_transform.h"

#include <starbench/gpu.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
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

/// The medians of planes that lie on the device whole and stay there, with two discs.
class DevicePlaneMedian {
  public:
    /// Whether it computes scales of this radius: the powers of two from 1 to 64.
    [[nodiscard]] static constexpr bool takes(std::size_t radius) noexcept {
        return radius == 1 || radius == 2 || radius == 4 || device_takes_median_radius(radius);
    }

    /// Why the device cannot compute the medians of planes of the size, whatever its memory, to
    /// follow "... ran on the processor: "; empty if it can.
    [[nodiscard]] static std::string refusal(GpuDevice& device, PlaneSize size);

    /// The memory of the device it needs beside the planes, for scales up to the radius largest.
    [[nodiscard]] static std::uint64_t bytes(PlaneSize size, std::size_t largest);

    /// Makes its buffers, which the caller has reserved, for planes of the size and scales up to
    /// the radius largest, whose kernels the first scale compiles together. Throws
    /// std::invalid_argument where refusal gives a reason, and GpuMemoryError if the device
    /// refuses the memory.
    DevicePlaneMedian(GpuDevice& device, PlaneSize size, std::size_t largest);
    ~DevicePlaneMedian();
    DevicePlaneMedian(const DevicePlaneMedian&) = delete;
    DevicePlaneMedian& operator=(const DevicePlaneMedian&) = delete;

    /// median_scale from source into target, planes of doubles as their two words, low word
    /// first; every sample of source must be finite. False, with target in no particular state,
    /// where the CPU has to compute the scale: a radius it does not take, or a plane on which the
    /// search for a median took too many steps. Kernels submitted may still run when it returns
    /// (finish_device_work waits for them). Honours the cancellation of context
    /// (ProcessCancelled) and throws GpuError if the device fails.
    [[nodiscard]] bool scale(GpuBuffer& source, std::size_t radius, GpuBuffer& target,
                             const ExecutionContext& context);

    /// For tests: the steps a tile may take, as DeviceMedian::limit_steps.
    void limit_steps(unsigned steps) noexcept;

  private:
    /// The least radius of disc_median.comp, whose invocations share the samples of a tile.
    static constexpr std::size_t smallest_shared_radius = 8;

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
