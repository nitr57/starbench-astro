// SPDX-License-Identifier: GPL-3.0-or-later

// The midtone transfer function with black and white point, shared by the processes that
// stretch with it (midtone_stretch, auto_stretch).

#pragma once

#include "process/parallel.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <algorithm>
#include <cstddef>
#include <span>

namespace starbench::detail {

/// Black point, white point and the midtone transfer function
///
///     f(x) = ((m - 1) x) / ((2m - 1) x - m),    0 < m < 1,
///
/// as described in the Siril documentation, "Image stretching", section "Midtone Transfer
/// Function Transformation (MTF)", equations 1 and 2 (normalisation by shadows and highlights):
/// https://siril.readthedocs.io/en/stable/processing/stretching.html
///
/// A sample v is first normalised to x = (v - black) / (white - black) and clipped to 0..1, then
/// f is applied. f(0) = 0, f(1) = 1 and f(m) = 1/2; for m = 1/2 it is the identity. On 0..1 the
/// denominator lies between -m and m - 1 and is never 0. Computed in double precision and rounded
/// once to float. NaN stays NaN.
///
/// This is the reference for the GPU implementation (midtone_transfer.comp), which computes the
/// same function in 32-bit floating point.
class MidtoneTransfer {
  public:
    /// Requires black < white and 0 < midtone < 1.
    MidtoneTransfer(double black, double midtone, double white)
        : black_(black), white_(white), scale_(1.0 / (white - black)), midtone_(midtone),
          numerator_factor_(midtone - 1.0), denominator_factor_(2.0 * midtone - 1.0) {}

    [[nodiscard]] float operator()(float sample) const {
        return static_cast<float>(unrounded(sample));
    }

    /// The transferred sample before it is rounded to float, for a display that computes
    /// further in double precision (render_display with a range expansion).
    [[nodiscard]] double unrounded(float sample) const {
        const auto value = static_cast<double>(sample);
        // Samples at or beyond the black and white points are decided by comparison rather than
        // through the scale, which is infinite when white - black is below about 1e-308. NaN fails
        // both comparisons and stays NaN.
        double x = 0.0;
        if (value >= white_) {
            x = 1.0;
        } else if (!(value <= black_)) {
            x = (value - black_) * scale_;
            // The rounded scale can take x just above 1.
            x = x > 1.0 ? 1.0 : x;
        }
        return (numerator_factor_ * x) / (denominator_factor_ * x - midtone_);
    }

    [[nodiscard]] double black() const noexcept { return black_; }
    [[nodiscard]] double midtone() const noexcept { return midtone_; }
    [[nodiscard]] double white() const noexcept { return white_; }

    /// Transfers are equal if they have the same black point, midtone and white point.
    friend bool operator==(const MidtoneTransfer& a, const MidtoneTransfer& b) noexcept {
        return a.black_ == b.black_ && a.midtone_ == b.midtone_ && a.white_ == b.white_;
    }

  private:
    double black_;
    double white_;
    double scale_;
    double midtone_;
    double numerator_factor_;
    double denominator_factor_;
};

/// Largest absolute difference between a sample transferred by MidtoneTransfer and by its GPU
/// implementation (apply_transfers_on_gpu); derived in midtone_transfer.comp.
inline constexpr double midtone_transfer_gpu_tolerance = 5e-7;

/// The midtone m for which f(x) = target, for 0 < x < 1 and 0 < target < 1.
///
/// Derivation: f(x) = t means (m - 1) x = t ((2m - 1) x - m). Collecting the terms with m,
///
///     m x - x = 2 t m x - t x - t m
///     m (x - 2 t x + t) = x - t x
///     m = x (1 - t) / (x + t - 2 t x).
///
/// The denominator is x (1 - t) + t (1 - x), the numerator plus t (1 - x); both terms are above 0
/// for x and t in 0..1, so 0 < m < 1 and the denominator of f is never 0. For x = t, m = 1/2 (the
/// identity); for x < t, m < 1/2 (the curve brightens).
[[nodiscard]] inline double midtone_for(double x, double target) {
    return x * (1.0 - target) / (x * (1.0 - target) + target * (1.0 - x));
}

/// Samples per block of the parallel loop in apply_transfers: large enough that handing out
/// blocks costs nothing measurable, small enough for frequent progress reports and a quick
/// reaction to cancellation.
inline constexpr std::size_t transfer_block_size = std::size_t{1} << 16U;

/// Writes transfers[c](sample) for every sample of channel c of input into the same place of
/// output, which must have the size of input; transfers has one entry per channel.
inline void apply_transfers(const Image& input, std::span<const MidtoneTransfer> transfers,
                            Image& output, const ExecutionContext& context) {
    const auto source = input.samples();
    const auto target = output.samples();
    const std::size_t plane_size = input.plane_size();
    parallel_for(source.size(), transfer_block_size, context,
                 [&](std::size_t begin, std::size_t end) {
                     // A block may span the end of one plane and the start of the next.
                     while (begin < end) {
                         const std::size_t channel = begin / plane_size;
                         const std::size_t stop = std::min(end, (channel + 1) * plane_size);
                         const MidtoneTransfer& transfer = transfers[channel];
                         for (std::size_t i = begin; i < stop; ++i) {
                             target[i] = transfer(source[i]);
                         }
                         begin = stop;
                     }
                 });
}

/// The GPU implementation of apply_transfers: the transfers applied to input, tile by tile, on the
/// device context.gpu.device, into a new image with the input's metadata. The transfers must have
/// black points of at least 0 and white points of at most 1. If a midtone is below 1e-9 or above
/// 0.9999, where the error bound of the kernel does not hold, the image is computed by
/// apply_transfers on the CPU instead, so that the tolerance holds for every transfer. Throws
/// GpuError if the device fails, and ProcessCancelled if cancelled between tiles.
[[nodiscard]] Image apply_transfers_on_gpu(const Image& input,
                                           std::span<const MidtoneTransfer> transfers,
                                           const ExecutionContext& context);

struct TileOperation;
[[nodiscard]] TileOperation midtone_operation(std::span<const MidtoneTransfer> values);

} // namespace starbench::detail
