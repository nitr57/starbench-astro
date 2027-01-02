// SPDX-License-Identifier: GPL-3.0-or-later

// Integration: combining registered frames of equal size into one image, with normalisation
// chosen separately for the pixel rejection and for the result, frame weights, a choice of
// rejection methods and combinations, rejection maps, per-frame statistics and the noise of the
// result. See docs/procedures/integration.md for the formulas with their literature, with
// docs/methods/normalisation-model.md, docs/methods/frame-weights.md and
// docs/methods/pixel-rejection.md, and docs/developer/preprocessing.md for the memory model;
// frames/integration_pixel.h holds the arithmetic of one pixel.
//
// combine_frames (starbench/frame_combination.h) stays as it is: it makes masters with a master
// subtracted and its own automatic choice of rejection. Its sigma_clipping is the one here; its
// robust_sigma_clipping and winsorised_sigma_clipping are offered here as robust_sigma_clipping
// and robust_winsorised_sigma_clipping. Each rejects the same samples on both sides, but for two
// things: sigma_clipping here can reject every sample of a pixel, where the pass of the masters
// that would do so rejects none, and clip_low and clip_high, which the masters do not have, can
// switch a side off here.

#pragma once

#include <starbench/common_area.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_io.h>
#include <starbench/frame_weight.h>
#include <starbench/image.h>
#include <starbench/local_normalisation.h>
#include <starbench/process.h>
#include <starbench/psf_signal.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// How the kept samples of a pixel become its value.
enum class IntegrationCombination {
    /// The mean, weighted by the frame weights.
    average,
    /// The median (the mean of the two middle samples for an even number); unweighted.
    median,
    /// The smallest kept sample.
    minimum,
    /// The largest kept sample.
    maximum,
};

/// How the samples v of a frame are brought to the reference frame, channel by channel, with the
/// location m (the median) and the scale s (IntegrationOptions::scale_estimator, measured without
/// the frame's smooth background: IntegratedFrame::scale) of the frame (index i) and of the
/// reference (index 0); k = s_0 / s_i.
enum class IntegrationNormalisation {
    /// v
    none,
    /// v - m_i + m_0
    additive,
    /// v m_0 / m_i
    multiplicative,
    /// k (v - m_i) + m_0
    additive_with_scaling,
    /// k v m_0 / m_i
    multiplicative_with_scaling,
    /// The frame's local normalisation data (IntegrationOptions::local_normalisation): k (v - C)
    /// + B(x, y). Without data, an error, or with local_fallback additive_with_scaling.
    local,
};

/// How the scale of a frame is measured. Each is multiplied by a constant that makes it an
/// estimate of the standard deviation of normally distributed samples.
enum class ScaleEstimator {
    /// 1.4826 times the median absolute deviation from the median.
    mad,
    /// sqrt(pi / 2) = 1.2533 times the mean absolute deviation from the median.
    average_absolute_deviation,
    /// The square root of the biweight midvariance (Beers, Flynn and Gebhardt 1990; c = 9, all
    /// samples counted in n), divided by its value for normal samples, 1.009179.
    biweight_midvariance,
};

/// The weight of each frame in the average.
enum class IntegrationWeighting {
    /// Every frame counts alike.
    none,
    /// The exposure time: TEXPTIME (for an integration, the total of its frames), else EXPTIME,
    /// else EXPOSURE.
    exposure_time,
    /// The number in a header keyword (IntegrationOptions::weight_keyword).
    keyword,
    /// Inverse variance: 1 / (k sigma_n)^2, with sigma_n the noise of the frame and k the factor
    /// by which the output normalisation multiplies its samples.
    noise,
    /// Signal to noise: s^2 / sigma_n^2, with s the scale of the frame.
    snr,
    /// The PSF signal weight of starbench/psf_signal.h, c1 (sum f)(sum f / A) / (c2 sigma_n M*):
    /// the light of the stars measured inside their fitted profiles, times how concentrated it
    /// is, over the noise and the spread of the background, so that a frame with less light
    /// from its stars (clouds, haze, low altitude), wider stars or more noise counts less. From
    /// the frame's keywords PSFFLXnn, PSFMFLnn, PSFMSTnn, else measured (see integrate_frames).
    psf_signal,
    /// The PSF signal to noise ratio of starbench/psf_signal.h, c3 (sum f)^2 / (c4 sigma_n^2):
    /// the light of the stars squared over the noise squared.
    psf_snr,
    /// The value of IntegrationOptions::weight_formula for each channel, from the measures of the
    /// frame.
    formula,
    /// The weights stored for the frame: one per channel, else the keyword SSWEIGHT.
    stored,
};

/// What becomes of a frame whose weight overshoots: lies, in a channel, above
/// IntegrationOptions::weight_overshoot_limit times the upper quartile of the weights of the
/// frames in that channel (of at least four frames that have a weight). Such a weight is
/// abnormal rather than good (a noise keyword that does not fit, a frame of other settings, a
/// frame without sky), and would make one frame most of the result.
enum class WeightOvershoot {
    /// Every weight counts as it is.
    none,
    /// The weight of that channel becomes the median weight of the frames in the channel.
    median,
    /// The frame is left out.
    leave_out,
};

/// How outlying samples of a pixel are left out. Every method works on the samples after the
/// rejection normalisation and keeps to clip_low and clip_high.
enum class IntegrationRejection {
    none,
    /// The min_max_low lowest and min_max_high highest samples, if a sample remains; equal
    /// samples are ordered by frame.
    min_max,
    /// One pass: samples more than percentile_low times |m| below the median m, or percentile_high
    /// times |m| above it.
    percentile_clipping,
    /// Iterated: centre the median, spread the standard deviation of the kept samples. The same
    /// as combine_frames' sigma_clipping.
    sigma_clipping,
    /// Iterated: centre and spread from the samples winsorised at 1.5 spreads, recentred on the
    /// median of the winsorised samples, spread 1.134 times their standard deviation; samples
    /// more than winsorisation_cutoff spreads from the median are rejected first in every pass.
    winsorised_sigma_clipping,
    /// Iterated: spread s sqrt(m) at the median m of the kept samples (a noise proportional to
    /// the square root of the signal), with s measured once on each row of the frames from the
    /// samples of all its pixels together, so that an outlier hardly widens its own limit; a
    /// row with too few samples for s (fewer than 16 beyond one per pixel) is not clipped.
    averaged_sigma_clipping,
    /// Iterated: spread from the sensor's noise model sqrt((r / g)^2 + I / g + (S I)^2) at the
    /// median I, in data numbers.
    sensor_noise_clipping,
    /// combine_frames' robust_sigma_clipping: centre the median, spread 1.4826 times the MAD.
    robust_sigma_clipping,
    /// combine_frames' winsorised_sigma_clipping: started from the MAD, recentred on the mean of
    /// the winsorised samples.
    robust_winsorised_sigma_clipping,
    /// Iterated, from five kept samples: a straight line fitted to the sorted kept samples over
    /// their ranks by least absolute deviation; spread twice the mean absolute deviation from the
    /// line; limits linear_fit_low and linear_fit_high. For many frames whose sky level changes
    /// (a gradient that moves, a sky that brightens).
    linear_fit_clipping,
    /// The generalised extreme Studentised deviate test (Rosner 1983): up to esd_outliers of the
    /// samples, at significance esd_significance; deviations below the mean divided by
    /// esd_low_relaxation. For many frames.
    generalised_esd,
};

/// The identifiers of the methods as the command line, Python and MCP write them, such as
/// "winsorised_sigma_clipping", and back; nothing for an unknown identifier.
[[nodiscard]] std::string_view identifier(IntegrationCombination value) noexcept;
[[nodiscard]] std::string_view identifier(IntegrationNormalisation value) noexcept;
[[nodiscard]] std::string_view identifier(ScaleEstimator value) noexcept;
[[nodiscard]] std::string_view identifier(IntegrationWeighting value) noexcept;
[[nodiscard]] std::string_view identifier(IntegrationRejection value) noexcept;
[[nodiscard]] std::string_view identifier(WeightOvershoot value) noexcept;
[[nodiscard]] std::optional<IntegrationCombination> integration_combination_from(std::string_view);
[[nodiscard]] std::optional<IntegrationNormalisation>
    integration_normalisation_from(std::string_view);
[[nodiscard]] std::optional<ScaleEstimator> scale_estimator_from(std::string_view);
[[nodiscard]] std::optional<IntegrationWeighting> integration_weighting_from(std::string_view);
[[nodiscard]] std::optional<IntegrationRejection> integration_rejection_from(std::string_view);
[[nodiscard]] std::optional<WeightOvershoot> weight_overshoot_from(std::string_view);

/// All identifiers of a kind, in the order of the enumeration.
[[nodiscard]] std::vector<std::string_view> integration_combination_identifiers();
[[nodiscard]] std::vector<std::string_view> integration_normalisation_identifiers();
[[nodiscard]] std::vector<std::string_view> scale_estimator_identifiers();
[[nodiscard]] std::vector<std::string_view> integration_weighting_identifiers();
[[nodiscard]] std::vector<std::string_view> integration_rejection_identifiers();
[[nodiscard]] std::vector<std::string_view> weight_overshoot_identifiers();

/// A rectangle of the frames, in pixels, for trial runs.
struct IntegrationRegion {
    std::size_t x = 0;
    std::size_t y = 0;
    std::size_t width = 0;
    std::size_t height = 0;
};

struct IntegrationOptions {
    IntegrationCombination combination = IntegrationCombination::average;
    /// The normalisation of the samples that are combined, and of those the rejection judges.
    IntegrationNormalisation output_normalisation = IntegrationNormalisation::additive_with_scaling;
    IntegrationNormalisation rejection_normalisation =
        IntegrationNormalisation::additive_with_scaling;
    ScaleEstimator scale_estimator = ScaleEstimator::biweight_midvariance;

    /// The frame the others are normalised to and their weights are given against (weight 1):
    /// an index into the list, or, with reference_highest_weight, the frame of the highest
    /// weight (the first of equal ones; the mean over the channels of the weight against the
    /// highest one of the channel).
    std::size_t reference_frame = 0;
    bool reference_highest_weight = false;

    IntegrationWeighting weighting = IntegrationWeighting::noise;
    /// The keyword of IntegrationWeighting::keyword.
    std::string weight_keyword;
    std::string weight_formula = "psf_signal / max(fwhm, 0.1)";
    /// Optional measurements from registration, indexed by input path.
    std::map<std::filesystem::path, FrameMeasures> measures;
    /// Frames whose weight in any channel is below this fraction of the highest weight of the
    /// channel are left out. From 0 (none) to below 1.
    double minimum_weight = 0.005;
    /// The protection against weights that overshoot (WeightOvershoot), before the minimum
    /// weight; and the factor of the upper quartile above which a weight overshoots, from 2 to
    /// 1000.
    WeightOvershoot weight_overshoot = WeightOvershoot::none;
    double weight_overshoot_limit = 10.0;

    IntegrationRejection rejection = IntegrationRejection::winsorised_sigma_clipping;
    /// Limits of the sigma clipping methods, in spreads below and above the centre; positive.
    double sigma_low = 4.0;
    double sigma_high = 3.0;
    std::size_t min_max_low = 1;
    std::size_t min_max_high = 1;
    /// Limits of percentile clipping, as fractions of the median; 0 or more.
    double percentile_low = default_percentile_low;
    double percentile_high = default_percentile_high;
    /// Whether samples below (above) the centre may be rejected at all.
    bool clip_low = true;
    bool clip_high = true;
    /// The sensor of sensor_noise_clipping: gain in electrons per data number, read noise in
    /// electrons, the scale noise (a fraction of the signal, as flat-field errors give), and the
    /// data numbers that a sample of 1 stands for (65535 for 16-bit data read as 0 to 1).
    double sensor_gain = 1.0;
    /// Takes the gain from EGAIN of the frames, electrons per data number: the median of those that
    /// record it. sensor_gain counts only where none does, with a warning. The read noise is then
    /// at most sensor_read_noise and at most what the noise measured on the frames leaves beside
    /// that of the light (the median over the frames): a gain below 1 with the read noise of
    /// another sensor would take the noise of a faint sky for read noise and reject more of the
    /// stars. IntegrationReport::options says the values used, and there this says whether the gain
    /// was taken from EGAIN.
    bool sensor_gain_from_header = false;
    double sensor_read_noise = 10.0;
    double sensor_scale_noise = 0.0;
    double sensor_full_scale = 65535.0;
    /// Winsorised sigma clipping: samples more than this many spreads from the median are
    /// rejected before the winsorising of every pass; 0 for none, otherwise 1 to 50.
    double winsorisation_cutoff = 5.0;
    /// Limits of linear fit clipping, in spreads below and above the line; positive.
    double linear_fit_low = 5.0;
    double linear_fit_high = 4.0;
    /// Generalised ESD: the largest share of the samples that may be outliers (above 0 to 1), the
    /// significance of the test (above 0 to below 1) and the relaxation of low samples (1 to 10;
    /// above 1 rejects samples below the mean less readily).
    double esd_outliers = 0.3;
    double esd_significance = 0.05;
    double esd_low_relaxation = 1.0;

    /// Large-scale rejection, after the pixel rejection and separately below and above the
    /// centre: per frame and channel, the map of the samples the rejection left out on that side
    /// (1 rejected, 0 not) is smoothed by its first layers starlet layers (the B3 spline of
    /// scales 1, 2, ..., 2^(layers - 1)); where the smoothed map reaches 1/2 the rejected area is
    /// large (a trail or a cloud at least about 2^layers pixels across, where an isolated
    /// rejected pixel reaches 0.03 with 2 layers), and that area grown by growth x 2^(layers - 1)
    /// pixels in every direction (a square) is rejected on that side too: the faint edges and halo
    /// of a trail that the pixel rejection keeps. The maps and the counts include the grown area.
    /// The frames are then read twice. layers from 1 to 6, growth from 0 to 8.
    bool large_scale_low = false;
    bool large_scale_high = false;
    std::size_t large_scale_low_layers = 2;
    std::size_t large_scale_low_growth = 2;
    std::size_t large_scale_high_layers = 2;
    std::size_t large_scale_high_growth = 2;

    /// Range rejection, before everything else: samples at or below range_low_limit (at or above
    /// range_high_limit) of the frame as read are left out, and do not count in the statistics
    /// of the frames either.
    bool range_low = true;
    double range_low_limit = 0.0;
    bool range_high = false;
    double range_high_limit = 0.98;

    /// Whether the low and high rejection maps are made.
    bool rejection_maps = true;
    /// Whether the maps count the samples left out by the range rejection too (in the low map
    /// those at or below range_low_limit, in the high map those at or above range_high_limit).
    bool map_range_rejection = true;
    /// Whether the noise of the result and its noise reduction against the reference frame are
    /// estimated (and the frames' noise, where their headers do not give it): see
    /// IntegrationReport::noise.
    bool evaluate_noise = true;
    /// The area all frames cover (starbench/common_area.h): the share of the frames combined
    /// that every pixel of it has data from (a finite sample that the range rejection keeps),
    /// above 0 to 1; rounded to whole frames by required_frames. The area is found in every run
    /// from the rows of the frames as they are read, and recorded in the header of the result
    /// and of the maps (CAREAX and the others) and in the report; the samples do not change.
    double common_area_share = default_common_area_share;
    /// Whether the result and the rejection maps are cropped to that area (by Crop, which moves
    /// the astrometric solution with them). Off, the whole stack is kept and Crop can take the
    /// area later as a step of its own.
    bool crop_to_common_area = false;
    /// Only this rectangle of the frames, for a trial; nothing for the whole frames. The
    /// statistics, normalisation and weights of the frames are those of the whole frames, so the
    /// rectangle of a whole run is the same, bit for bit.
    std::optional<IntegrationRegion> region;

    /// Local normalisation (starbench/local_normalisation.h): the data of each frame, in the
    /// order of the frames (find_local_normalisation reads them from their files), or nothing.
    /// The data travel in files of their own beside the frames (or in a folder), not in the
    /// frames' headers: they are a grid of offsets per channel, made after registration for one
    /// reference, and the frames stay as registration wrote them. Where either normalisation is
    /// local, the sides whose normalisation is local are normalised locally and local_rejection
    /// and local_output do not count; otherwise, with data given, the sides local_rejection and
    /// local_output name. The rejection judges (the result combines) the samples
    /// k (v - C) + B(x, y) of each frame's data instead of those of the global normalisation;
    /// the weights then use the frame's k as the scale of its output
    /// normalisation. All data must be for frames of this size and name and be normalised to
    /// the same reference on the same grid, and hold what a file could (one value per channel,
    /// finite numbers, k above 0 everywhere in the frame); otherwise ProcessError names the
    /// frame. A frame whose data are marked invalid is left out. Data that hold a fingerprint of
    /// the samples they were made from (LocalNormalisationData::frame_fingerprint) are used also
    /// where the frame now holds other samples; a warning of the report then names the frame.
    /// A frame without data, or a normalisation local without any data, is an error, or with
    /// local_fallback the whole run is normalised globally, additive_with_scaling in place of
    /// local (the report says so); frames whose data are marked invalid are left out all the same.
    std::vector<std::shared_ptr<const LocalNormalisationData>> local_normalisation;
    bool local_rejection = true;
    bool local_output = true;
    bool local_fallback = false;

    /// As in FrameCombinationOptions: the bytes for the strips of rows read from all frames at
    /// once, and where frames whose rows cannot be read directly are decoded to.
    std::size_t memory_budget = default_frame_memory_budget();
    std::filesystem::path temporary_directory;
    /// Per-run open frames and result destinations (frame_io.h).
    FrameIO io = {};
};

/// Where the noise, or the PSF signal, of a frame came from.
enum class NoiseSource {
    /// Not needed, so not measured.
    none,
    /// The header keyword NOISEnn of the channel nn (00, 01, ...), or the keywords of the PSF
    /// signal (psf_signal_keywords).
    keyword,
    /// Measured on the frame (see integrate_frames).
    measured,
};

/// What integrate_frames found and did for one frame; the vectors hold one value per channel.
struct IntegratedFrame {
    std::filesystem::path path;
    /// False for a frame left out, by the minimum weight, for a weight that overshoots or for
    /// local normalisation data marked invalid; then it was not read for the result.
    bool included = true;
    /// The median and the scale (IntegrationOptions::scale_estimator), measured on evenly spaced
    /// rows of at most 2^21 samples per channel, finite and within the range rejection's limits.
    /// The scale is that of the samples less the frame's smooth background (interpolated
    /// between the medians of 8 cells along the longer side of the frame, cells at least 64
    /// pixels across; a frame of fewer than three cells along a side keeps a curvature), so that a
    /// gradient, which carries no signal, neither widens it nor raises the frame's weight;
    /// stars, nebulae smaller than a cell and the noise count.
    std::vector<double> location;
    std::vector<double> scale;
    /// The noise standard deviation, in sample units; NaN where noise_source is none.
    std::vector<double> noise;
    /// With sensor_noise_clipping, per channel: the noise of one pixel measured on the frame as
    /// it is (1.4826 times the median absolute deviation of the samples of the statistics rows
    /// less the smooth background, recomputed twice without those beyond 3 of it), which counts
    /// the smoothing of resampled frames; and its ratio to the sensor model's noise at the
    /// frame's median, in the frame's own units, by which the model's spreads of the frame's
    /// samples are multiplied. Empty with other rejections.
    std::vector<double> pixel_noise;
    std::vector<double> sensor_excess;
    NoiseSource noise_source = NoiseSource::none;
    /// The PSF signal (starbench/psf_signal.h), from the keywords of the frame or measured when
    /// the weights need it; empty where psf_signal_source is none. psf_signal_weight and psf_snr
    /// are the frame's PSF signal weight and PSF signal to noise ratio with its noise, as they
    /// are before they are related to the reference; empty without the PSF signal or the noise.
    PsfSignal psf_signal;
    NoiseSource psf_signal_source = NoiseSource::none;
    std::vector<double> psf_signal_weight;
    std::vector<double> psf_snr;
    /// The weight, against the reference frame's (1).
    std::vector<double> weight;
    /// Whether its weight overshot in a channel (IntegrationOptions::weight_overshoot): with
    /// WeightOvershoot::median that channel's weight is the median weight, with leave_out the
    /// frame is left out (included false).
    bool weight_overshoot = false;
    /// The two normalisations: a sample v becomes (v - offset) x scale + reference.
    std::vector<double> rejection_offset;
    std::vector<double> rejection_scale;
    std::vector<double> rejection_reference;
    std::vector<double> output_offset;
    std::vector<double> output_scale;
    std::vector<double> output_reference;
    /// Samples left out by the rejection, below and above the centre, and by the range
    /// rejection.
    std::vector<std::uint64_t> rejected_low;
    std::vector<std::uint64_t> rejected_high;
    std::vector<std::uint64_t> range_low;
    std::vector<std::uint64_t> range_high;
    /// Samples that were NaN or infinite and did not count.
    std::vector<std::uint64_t> non_finite;
    /// Left out because its local normalisation data are marked invalid.
    bool invalid_local_normalisation = false;
    std::vector<double> formula_weights;
};

struct IntegrationReport {
    IntegrationOptions options;
    /// The reference frame (an index into frames) and the number of frames combined.
    std::size_t reference = 0;
    std::size_t included = 0;
    std::vector<IntegratedFrame> frames;
    /// The rectangle integrated (the whole frames without a region).
    IntegrationRegion region;
    /// Per channel over all frames: samples rejected below and above, and by the range rejection.
    std::vector<std::uint64_t> rejected_low;
    std::vector<std::uint64_t> rejected_high;
    std::vector<std::uint64_t> range_low;
    std::vector<std::uint64_t> range_high;
    /// Pixels per channel whose every sample was rejected (see integrate_frames for their value).
    std::vector<std::uint64_t> all_rejected_pixels;
    /// Samples that were NaN or infinite and did not count.
    std::uint64_t non_finite_samples = 0;
    /// The result, per channel, measured as the frames are: location and scale. Empty without
    /// evaluate_noise.
    std::vector<double> location;
    std::vector<double> scale;
    /// The noise of the result, propagated from the noise of the frames: for the average
    /// sqrt(sum_i (w_i k_i sigma_i)^2 f_i) / sum_i w_i f_i, with w_i the weight, k_i the scale of
    /// the output normalisation (for local normalisation whose k changes across the frame, the
    /// root mean square of k(x, y) over the region), sigma_i the noise and f_i the share of the
    /// frame's samples in the region that were combined (not rejected, not range rejected, finite);
    /// for the median the same with equal weights times sqrt(pi / 2), the asymptotic efficiency of
    /// the median of normal samples; for the minimum and the maximum the measured noise
    /// (measured_noise). Recorded as NOISEnn. Empty without evaluate_noise.
    std::vector<double> noise;
    /// The noise measured on the result as on a frame (multiresolution support). Where the frames
    /// were resampled by the registration their noise is correlated from pixel to pixel, and this
    /// reads lower than the true noise. Recorded as MNOISEnn. Empty without evaluate_noise.
    std::vector<double> measured_noise;
    /// The effective noise reduction against the reference frame, sigma_ref / (k sigma), with
    /// sigma the propagated noise, k = s_ref / s the ratio of the scales of the reference frame
    /// and of the result's signal, s the mean of the frames' scales after the output
    /// normalisation, weighted for the average and with equal weights otherwise (1 for
    /// normalisations that scale; with a local k that changes across the frame, k at the middle of
    /// the region). Empty without evaluate_noise.
    std::vector<double> noise_reduction;
    /// Rows per strip, strips, and the bytes of the strip buffer, as in FrameCombinationReport:
    /// the strips are read in two buffers of half as many rows, each while the other is combined.
    std::size_t rows_per_strip = 0;
    std::size_t strip_count = 0;
    std::size_t strip_bytes = 0;
    std::size_t decoded_frames = 0;
    /// Whether local normalisation was applied for the rejection and for the result, and what
    /// its reference is (in words).
    bool local_rejection = false;
    bool local_output = false;
    std::string local_reference;
    /// Where the rejection and combination ran: the name of the context's GPU device
    /// (GpuExecution::device) if it combined any rows, empty if the CPU combined them all; the
    /// rows of the region it combined (the CPU combined the others), and the pixels of those
    /// rows it left to the CPU, which reproduces them exactly where the device's arithmetic
    /// would not (see integrate_frames). The results are the same, bit for bit, wherever they
    /// ran.
    std::string device;
    std::size_t device_rows = 0;
    std::uint64_t device_cpu_pixels = 0;
    /// Why the CPU combined all strips, or the rest of them, although the context named a GPU
    /// device: a sentence for the user. Empty otherwise.
    std::string device_note;
    /// The area all frames cover, on the grid of the region; its rectangle is empty where no
    /// pixel has data from enough frames. The frames of its LimitingFrame entries are indices
    /// into frames.
    CommonArea common_area;
    /// Whether the result and the maps were cropped to it (crop_to_common_area).
    bool cropped_to_common_area = false;
    std::vector<std::string> warnings;
};

struct Integration {
    /// 32-bit floating point, of the region's size (with crop_to_common_area, of the area all
    /// frames cover), with the reference frame's header keywords (NOISEnn replaced by the
    /// result's propagated noise, MNOISEnn by the measured one), NCOMBINE, the record of the area
    /// all frames cover (CAREAX and the others, starbench/common_area.h) and HISTORY entries that
    /// say how it was made. What held for the reference frame alone is replaced: EXPTIME is the
    /// total exposure of the frames combined and DIT the exposure of each where they all have
    /// the same (EXPOSURE removed); DATE-OBS and the other keywords of the start are those of the
    /// earliest frame, and DATE-END is the end of the last exposure, where every frame gives its
    /// DATE-OBS with a time of day (and its exposure); the PSF signal keywords (PSFFLXnn and the
    /// others) and DATE-AVG, MJD-AVG, MJD-END and TELAPSE are removed.
    Image image;
    /// With rejection_maps: per pixel and channel the fraction of the frames combined whose sample
    /// was rejected below (above) the centre, and with map_range_rejection left out by the range
    /// rejection below (above); non-finite samples do not count.
    std::optional<Image> low_rejection_map;
    std::optional<Image> high_rejection_map;
    IntegrationReport report;
};

/// The bytes integrate_frames needs besides the strip buffer: the result and the maps, and the
/// working memory of the statistics and the noise for the threads it may use.
[[nodiscard]] std::size_t integration_memory(std::size_t width, std::size_t height,
                                             std::size_t channels,
                                             const IntegrationOptions& options, unsigned threads);

/// Integrates frames of equal size and channel count (see IntegrationOptions and
/// docs/procedures/integration.md). The frames are read a strip of rows at a time
/// within the memory budget, each strip while the one before is combined on the context's
/// threads. The result is the same, bit for bit, for every memory budget and number of threads.
///
/// A pixel whose every sample is rejected takes the median of its samples that the range
/// rejection kept, after the output normalisation, or of all its finite samples if the range
/// rejection kept none; its samples count as rejected. A pixel without finite samples is NaN.
///
/// With a GPU device in the context (GpuExecution::device), the rejection and combination of each
/// strip are shared: the device takes a part of its rows, by the speeds measured on the strips
/// before, while the context's threads combine the others. The device works in chunks of rows sized
/// from its memory (at most GpuExecution::max_tile_pixels pixels each, if set), with the CPU's
/// arithmetic, so that the result, the maps and the report are the same, bit for bit, as on the
/// CPU; pixels whose values lie where the device's arithmetic would not reproduce the CPU's
/// (normalised samples of -0, or beyond 2^-200 to 2^200 in magnitude) are computed on the CPU.
/// Everything else stays on the CPU. A device that cannot do it exactly (no 64-bit floating point,
/// too little memory for one row of the frames, more than 512 frames, settings beyond that range)
/// leaves the run to the CPU, and a device that fails leaves its rows of the strip it failed in and
/// the rest to the CPU; the report says so (IntegrationReport::device_note). The device is never
/// the reason for an exception.
///
/// The noise of a frame is taken from its header keywords NOISE00, NOISE01, ... (one per
/// channel, in sample units) where every channel has one, and is otherwise measured, when the
/// weights or the evaluation of the result need it: by the multiresolution support of J.-L. Starck
/// and F. Murtagh (PASP 110 (1998) 193, multiscale/noise_estimate.h) on a band of rows in the
/// middle of the frame of at most 2^22 samples per channel. The result's noise is measured the same
/// way.
///
/// The PSF signal of a frame is taken from its header keywords (read_psf_signal) where every
/// channel has them, and is otherwise measured on the whole frame (measure_psf_signal) when the
/// weights need it; the report gives it per frame either way. Where the frames name different
/// profiles (PSFSGTYP; a frame without the keywords counts as psf_signal_profile, with which it
/// is measured), the PSF signals of another profile than psf_signal_profile are not read but
/// measured anew as those of frames without the keywords, so that estimates of different methods
/// do not mix; the caution counts them. Frames that all name one earlier profile keep their
/// values, with a caution that calibrating again writes the present one. A frame without stars
/// weighs 0 by
/// the PSF signal and is left out by the minimum weight; a channel in which no frame has stars is
/// an error with these weights. Measured on registered frames, the PSF signal and the noise are
/// those of resampled frames, so the run cautions.
///
/// Throws ImageIoError for a file that cannot be read, ParameterError for invalid options,
/// ProcessError for an empty list, frames of different sizes, frames that cannot be normalised
/// or weighted (the message names them), local normalisation data that are missing (without
/// local_fallback), are for another frame, size, reference or grid, or are all marked invalid,
/// and ProcessCancelled. Progress runs from 0 to 1.
[[nodiscard]] Integration integrate_frames(std::span<const std::filesystem::path> frames,
                                           const IntegrationOptions& options = {},
                                           const ExecutionContext& context = {});

} // namespace starbench
