// SPDX-License-Identifier: GPL-3.0-or-later

// The measurement, normalisation and weighting of the frames of integrate_frames
// (starbench/integration.h), for another integration of the same frames that uses them as they
// are: the drizzle integration (starbench/drizzle.h). docs/architecture.md, section "Integrating
// frames", gives the methods; frames/integration.cpp implements them.

#pragma once

#include "frames/frame_set.h"
#include "multiscale/plane_filters.h"

#include <starbench/image.h>
#include <starbench/integration.h>
#include <starbench/process.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench::detail {

/// Whether a sample of a frame as read takes part: finite and inside the range rejection's
/// limits.
struct SampleRange {
    bool low = false;
    double low_limit = 0.0;
    bool high = false;
    double high_limit = 1.0;

    [[nodiscard]] bool keeps(double value) const {
        return std::isfinite(value) && !(low && value <= low_limit) &&
               !(high && value >= high_limit);
    }

    /// The same limits as a closed interval of doubles: the samples that keeps() keeps are those
    /// from lower() to upper(), both inclusive.
    [[nodiscard]] double lower() const {
        return low ? std::nextafter(low_limit, std::numeric_limits<double>::infinity())
                   : -std::numeric_limits<double>::max();
    }
    [[nodiscard]] double upper() const {
        return high ? std::nextafter(high_limit, -std::numeric_limits<double>::infinity())
                    : std::numeric_limits<double>::max();
    }
};

/// The range rejection of the options.
[[nodiscard]] SampleRange sample_range(const IntegrationOptions& options);

/// The rows on which the location and scale of a frame of the size are measured, and the band
/// of rows (first row, number of rows) on which its noise is measured.
[[nodiscard]] std::vector<std::size_t> integration_statistics_rows(std::size_t width,
                                                                   std::size_t height);
[[nodiscard]] std::pair<std::size_t, std::size_t> integration_noise_band(std::size_t width,
                                                                         std::size_t height);

/// The location and the scale of one channel of a frame of width x height as integrate_frames
/// measures them (IntegratedFrame::location and scale) from the samples of its statistics rows:
/// row k of samples is row rows[k] of the frame. The location is the median of the samples the
/// range keeps; the scale is the estimator's of those samples less the frame's smooth
/// background, so that a gradient neither widens it nor raises the frame's weight. Samples the
/// range does not keep, NaN among them, do not count: NaN leaves out samples that are not to be
/// measured. values and deviations are working memory.
[[nodiscard]] std::pair<double, double>
integration_frame_statistics(std::span<const float> samples, std::span<const std::size_t> rows,
                             std::size_t width, std::size_t height, const SampleRange& range,
                             ScaleEstimator estimator, std::vector<double>& values,
                             std::vector<double>& deviations, const ExecutionContext& context);

/// The noise of a plane of width x height samples, as integrate_frames measures it (the starlet
/// estimate on the samples the range keeps); 0 if it keeps none.
[[nodiscard]] double integration_plane_noise(std::span<const float> plane, std::size_t width,
                                             std::size_t height, const SampleRange& range,
                                             const ExecutionContext& context);

/// The noise of the frames listed, from the band of rows in their middle.
void measure_integration_noise(const FrameSet& frames, const std::vector<std::size_t>& which,
                               const SampleRange& range, std::size_t memory_budget,
                               std::vector<IntegratedFrame>& results,
                               const ExecutionContext& context);

/// The keyword NOISEnn of the channel, and its value in the metadata if it is positive.
[[nodiscard]] std::string integration_noise_keyword_name(std::size_t channel);
[[nodiscard]] std::optional<double> integration_noise_keyword(const ImageMetadata& metadata,
                                                              std::size_t channel);
[[nodiscard]] bool is_integration_noise_keyword(const std::string& name);

/// Writes what the header of a combination of the frames says about the observation in place of
/// the values metadata took from one of them: EXPTIME and TEXPTIME the total exposure, DIT the
/// exposure of each where they all have the same, the start of the earliest and DATE-END the end
/// of the last; the measurements of a single frame (the PSF signal) are removed.
void write_integration_observation(ImageMetadata& metadata,
                                   std::span<const ImageMetadata* const> frames);

/// The large-scale area of a rejection mask (1 rejected, 0 not; IntegrationOptions::
/// large_scale_low): 1 where the mask smoothed by layers starlet layers reaches 1/2, grown by
/// growth x 2^(layers - 1) pixels in a square; 0 elsewhere. The context gives the threads and
/// the cancellation; the result does not depend on it.
[[nodiscard]] std::vector<std::uint8_t> large_scale_area(std::span<const std::uint8_t> rejected,
                                                         PlaneSize size, std::size_t layers,
                                                         std::size_t growth,
                                                         const ExecutionContext& context = {});

/// Whether the weights need the noise of every frame, and the PSF signal.
[[nodiscard]] bool integration_weights_need_noise(IntegrationWeighting weighting);
[[nodiscard]] bool integration_weights_need_psf_signal(IntegrationWeighting weighting);

/// The PSF signal of every frame from its keywords (read_psf_signal), where every channel has
/// them; psf_signal_source becomes keyword. Where the frames name different profiles, those of
/// another profile than psf_signal_profile are set aside, to be measured anew.
void read_integration_psf_signal(const FrameSet& frames, std::vector<IntegratedFrame>& results);

/// The PSF signal of the frames listed, measured on the whole frames as read.
void measure_integration_psf_signal(const FrameSet& frames, const std::vector<std::size_t>& which,
                                    std::size_t memory_budget,
                                    std::vector<IntegratedFrame>& results,
                                    const ExecutionContext& context);

/// Prepare the formula weights once, including when a new reference changes normalisation.
void prepare_formula_weights(const IntegrationOptions& options, const FrameSet& frames,
                             std::vector<IntegratedFrame>& results,
                             const ExecutionContext& context);

/// Sets psf_signal_weight and psf_snr of every frame that has a PSF signal and noise.
void set_integration_psf_weights(std::vector<IntegratedFrame>& results);

/// Throws ParameterError for options integrate_frames refuses, for count frames of the size.
void check_integration_options(const IntegrationOptions& options, std::size_t count,
                               std::size_t width, std::size_t height);

/// The rejection with its limits in words, such as "sigma_clipping (low 4, high 3)".
[[nodiscard]] std::string integration_rejection_text(const IntegrationOptions& options);

/// HISTORY entries for the normalisations, the scale estimator, the weights, the rejection and
/// the range rejection of the options.
[[nodiscard]] std::vector<std::string>
integration_method_history(const IntegrationOptions& options);

/// The most samples KeptSpread counts at a pixel; a pixel that keeps more counts as that many.
inline constexpr std::uint16_t most_kept_samples = 65535;

/// What integrate_frames_with_spread gives besides the result, per pixel and channel of it.
struct KeptSpread {
    /// The standard deviation of the samples the rejection kept, after the output normalisation
    /// (kept_deviation of frames/integration_pixel.h; 0 where fewer than two are kept): the
    /// spread the rejection let stand there.
    Image spread;
    /// The number of samples the rejection kept, the n that spread is made from (at most
    /// most_kept_samples); plane after plane, each row by row, as Image holds them.
    std::vector<std::uint16_t> kept;
    /// The mean of those samples, unweighted (that of kept_deviation), less the result as its
    /// float holds it; 0 where none is kept or the result is not finite. The result plus it is
    /// the mean the spread is about, which the result's own rounding (or its weights, or its
    /// median) would otherwise hide.
    Image offset;

    [[nodiscard]] std::span<const std::uint16_t> kept_plane(std::size_t c) const {
        const std::size_t plane = spread.width() * spread.height();
        return std::span<const std::uint16_t>(kept).subspan(c * plane, plane);
    }
};

/// integrate_frames, and in kept_spread, of the result's size and channels, the spread of the
/// samples the rejection kept at every pixel, their number and their mean's offset. With a GPU
/// device in the context both are the CPU's bit for bit, as the result is. Without measure_frames
/// the frames' location and scale are not measured where nothing of the result reads them (they
/// stay 0 in the report): no weights, no sensor noise clipping, no evaluation of the noise, and
/// both normalisations none or given as valid local normalisation data for every frame, as
/// drizzle's first result has them. The result and kept_spread are the same bit for bit.
[[nodiscard]] Integration integrate_frames_with_spread(std::span<const std::filesystem::path> paths,
                                                       const IntegrationOptions& options,
                                                       KeptSpread& kept_spread, bool measure_frames,
                                                       const ExecutionContext& context = {});

/// The frames' normalisations and weights against the reference.
struct FrameWeighing {
    /// The reference: options.reference_frame, or the frame of the highest weight.
    std::size_t reference = 0;
    /// The frames whose weight reaches the minimum weight, in order.
    std::vector<std::size_t> used;
    /// The reference asked for (options.reference_frame, or the first frame that takes part for
    /// reference_highest_weight), where its weight fell below the minimum weight: it is left out
    /// like any other such frame, and the frame of the highest weight is the reference instead.
    std::optional<std::size_t> replaced_reference;
};

/// Sets both normalisations, the weights and the flag included of every frame from their
/// location, scale and noise (each frame's channels as many as its location has) and the
/// headers of frames, as integrate_frames does. Throws ProcessError for a frame that cannot be
/// normalised or weighted, or where no frame reaches the minimum weight in every channel.
[[nodiscard]] FrameWeighing weigh_integration_frames(const IntegrationOptions& options,
                                                     std::vector<IntegratedFrame>& results,
                                                     const FrameSet& frames);

/// A warning for every frame whose weight overshot (IntegratedFrame::weight_overshoot), named by
/// its path in paths, saying what became of it.
[[nodiscard]] std::vector<std::string>
weight_overshoot_warnings(const IntegrationOptions& options,
                          const std::vector<IntegratedFrame>& frames,
                          std::span<const std::filesystem::path> paths);

/// Warnings for the frames used whose measured weight (noise, snr, psf_signal, psf_snr, or a
/// formula of measures) is more than 3 times the median weight of the frames used, in any channel;
/// none for fewer than three frames or other weights, which the user gives.
[[nodiscard]] std::vector<std::string>
dominant_weight_warnings(IntegrationWeighting weighting, const std::vector<IntegratedFrame>& frames,
                         const std::vector<std::size_t>& used, std::size_t channels,
                         std::span<const std::filesystem::path> paths);

/// The warning that the reference asked for is left out and which frame is the reference
/// instead (FrameWeighing::replaced_reference); none where it was not replaced.
[[nodiscard]] std::optional<std::string> replaced_reference_warning(
    const IntegrationOptions& options, const std::vector<IntegratedFrame>& frames,
    const FrameWeighing& weighing, std::span<const std::filesystem::path> paths);

/// Removes the flux calibration from the header a stack takes over from one of its frames: the
/// zero points hold for that frame, not for a mean of normalised frames. Returns the note for the
/// report; none where the header holds no flux calibration.
[[nodiscard]] std::optional<std::string> remove_frame_flux_scale(ImageMetadata& metadata);

/// The warning that the PSF signal of frames used comes from their headers and was measured with
/// an earlier profile than psf_signal_profile; none where no frame's was.
[[nodiscard]] std::optional<std::string>
earlier_profile_warning(const std::vector<IntegratedFrame>& frames,
                        const std::vector<std::size_t>& used);

} // namespace starbench::detail
