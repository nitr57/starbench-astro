// SPDX-License-Identifier: GPL-3.0-or-later

// The fast variants of wavelet_noise_reduction and wavelet_sharpening for previews: the starlet
// decomposition and the work on its layers on the GPU in 32-bit floating point
// (wavelet_fast.comp), with the noise of each plane measured on the CPU exactly as the reference
// measures it, so that both use the same thresholds. wavelet_fast.cpp derives the tolerances.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace starbench::detail {

/// CPU and device code use the same doubles. Missing entries have not been measured
/// (sharpness in brightness mode needs only I1, and protection alone needs the median).
struct WaveletMeasurements {
    bool masked = false;
    std::vector<std::optional<double>> sigma;
    std::vector<std::optional<double>> background;
    /// Sky noise of I1 from differences of neighbours, only for sharpening the brightness.
    std::optional<double> guard_sigma;
};

/// One lookup per run. Each CPU plane fills any missing values in place, using the
/// already converted plane, mask and progress interval of the reference decomposition.
class WaveletMeasurementRun {
  public:
    WaveletMeasurementRun(const Image& input, bool joint, const ExecutionContext& context);
    void store() const;
    WaveletMeasurements values;

  private:
    std::weak_ptr<const Image> version_;
    bool joint_;
    std::optional<std::uint64_t> fingerprint_;
    std::size_t width_;
    std::size_t height_;
};

/// The fraction removed on a plane, shared by the reference and the fast kernel's table.
/// Below 1, scaling the amount itself is Starbench's own choice.
[[nodiscard]] constexpr double wavelet_amount(double amount, double factor) {
    return factor < 1.0 ? amount * factor : 1.0 - (1.0 - amount) / factor;
}

/// The settings of wavelet_noise_reduction (see wavelet_noise_reduction.cpp).
struct FastNoiseReduction {
    double strength = 0.0;
    std::size_t scales = 0;
    double amount = 0.0;
    double falloff = 0.0;
    double colour_strength = 0.0;
    bool hard = false;
    double protection = 0.0;
    /// The brightness and colour planes of a three-channel image rather than each channel.
    bool joint = false;
};

/// The settings of wavelet_sharpening (see wavelet_sharpening.cpp).
struct FastSharpening {
    double amount = 0.0;
    std::size_t scales = 0;
    double noise_threshold = 0.0;
    double falloff = 0.0;
    double deringing = 0.0;
    /// The brightness of a three-channel image rather than each channel.
    bool joint = false;
};

/// What wavelet_noise_reduction returns for the input, computed on the device
/// context.gpu.device (not null) in 32-bit floating point, tile by tile. Throws GpuError if the
/// device fails or its tiles cannot hold the margin the scales need, and ProcessCancelled if
/// cancelled.
[[nodiscard]] Image fast_wavelet_noise_reduction_on_gpu(const Image& input,
                                                        const FastNoiseReduction& settings,
                                                        const ExecutionContext& context);

/// What wavelet_sharpening returns for the input, computed as above.
[[nodiscard]] Image fast_wavelet_sharpening_on_gpu(const Image& input,
                                                   const FastSharpening& settings,
                                                   const ExecutionContext& context);

/// The declared tolerances and outlier fractions (ProcessDeclaration::fast_gpu); wavelet_fast.cpp
/// derives the tolerances.
inline constexpr double fast_wavelet_noise_reduction_tolerance = 3e-4;
inline constexpr double fast_wavelet_noise_reduction_outliers = 1e-3;
inline constexpr double fast_wavelet_sharpening_tolerance = 1e-3;
inline constexpr double fast_wavelet_sharpening_outliers = 1e-4;

/// The largest sum of the gains of the layers (amount times falloff^j over the scales) for which
/// the error bound of the sharpening holds; wavelet_sharpening computes larger ones with the
/// reference.
inline constexpr double fast_gain_limit = 20.0;

/// Whether fast_wavelet_sharpening_on_gpu covers the settings: the sum of the gains is at most
/// fast_gain_limit.
[[nodiscard]] bool fast_sharpening_covers(const FastSharpening& settings);

} // namespace starbench::detail
