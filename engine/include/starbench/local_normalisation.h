// SPDX-License-Identifier: GPL-3.0-or-later

// Local normalisation of registered frames: for each frame and channel a map that brings the
// frame to a reference pixel by pixel,
//
//     v' = k(x, y) (v - C) + B(x, y),
//
// with k the brightness scale of the frame against the reference (the mean ratio of the fluxes
// of the stars both show, or a plane fitted to those ratios where they change significantly
// across the frame, as under a gradient of transparency), C a bias (0), and B a smooth offset
// surface: the difference of the large-scale backgrounds of the reference and of the frame (the
// latter times k) at the normalisation scale, kept on a coarse grid of nodes and interpolated
// per pixel by a cubic B-spline. Structures larger than the scale (gradients of the sky, light
// pollution, moonlight) are matched to the reference; smaller ones (stars, galaxies, noise, a
// satellite trail) stay as they are, so that the pixel rejection of integrate_frames
// (starbench/integration.h) can judge them.
//
// The reference is an integration of the frames of the highest star signal (default), the frame
// of the highest star signal, or a file. The maps are kept in small files beside the frames or in
// a folder (docs/formats/local-normalisation.md), which integrate_frames applies for the rejection,
// the result or both. docs/architecture.md, section "Normalising frames locally", gives the
// method, every parameter and the sources, and which steps rest on public descriptions of the
// method rather than on a published algorithm.
//
//     starbench::LocalNormalisationOptions options;
//     options.output_directory = "normalisation";
//     const starbench::LocalNormalisationReport report =
//         starbench::compute_local_normalisation(frames, options);
//     starbench::IntegrationOptions integration;
//     integration.local_normalisation = starbench::find_local_normalisation(frames,
//     "normalisation"); const starbench::Integration result = starbench::integrate_frames(frames,
//     integration);

#pragma once

#include <starbench/frame_io.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/publication.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The default memory budget of normalise_frames on this machine: a quarter of the physical
/// memory, at least least_frame_memory_budget (2 GiB) and at most 32 GiB, 2 GiB where the
/// memory is unknown, as calibration_memory_budget sizes that of calibrate_frames. More frames
/// are then worked on at once.
[[nodiscard]] std::size_t default_local_normalisation_memory_budget() noexcept;

// --- The star-signal weight ------------------------------------------------------------------

/// How the star signal of a frame is measured.
struct StarSignalOptions {
    /// The radius of the photometric aperture, as a multiple of half the full width at a tenth of
    /// the maximum of the frame's stars (0.911 FWHM for a Gaussian profile). From 0.55 to 2.7.
    double growth = 1.0;
    /// The brightest stars measured, at most. From 1 to 1000000.
    std::size_t most_stars = 24576;
    /// Stars with a pixel at or above this level are left out: a share of the highest sample of
    /// the frame (saturation_relative) or a sample value. From 0 (exclusive) to 1.
    double saturation_level = 0.75;
    bool saturation_relative = true;
};

/// What measure_star_signal found, per channel.
struct StarSignal {
    /// W = (sum of F) (sum of F / A) / (noise x max(M, noise)): F the flux of a star above its
    /// local background in the aperture of area A, M the mean of the samples at or below the
    /// frame's large-scale background (256 pixels), noise the frame's noise. 0 without stars.
    std::vector<double> weight;
    std::vector<double> flux_sum;
    std::vector<double> mean_flux_sum;
    std::vector<double> noise;
    std::vector<double> background;
    /// The stars measured (usable in every channel).
    std::size_t stars = 0;
};

/// The star signal of a frame: how much light its stars bring, how concentrated it is, against
/// its noise and its background, as a weight that ranks frames of one target by quality. Throws
/// ParameterError for options outside their ranges and ProcessCancelled. The result is the same
/// with any number of threads.
[[nodiscard]] StarSignal measure_star_signal(const Image& frame,
                                             const StarSignalOptions& options = {},
                                             const ExecutionContext& context = {});

// --- The data of one frame ---------------------------------------------------------------------

/// The extension of the files of local normalisation data.
inline constexpr std::string_view local_normalisation_extension = ".sbnorm";

/// The normalisation of one frame against a reference: what its file holds.
struct LocalNormalisationData {
    /// The frame: its file name (without folders) and size.
    std::string frame;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    /// A digest of the frame's size and of the samples of the rows that integrate_frames reads
    /// for its statistics (docs/formats/local-normalisation.md), by which integrate_frames
    /// notices a frame whose samples have changed since. Empty where it is not known, as in
    /// files of a format before 2.1.
    std::string frame_fingerprint;
    /// The reference: what it is, in words, and its identity, a digest of its samples that all
    /// frames normalised to it share.
    std::string reference;
    std::string reference_identity;
    /// The normalisation scale in pixels and the nodes per scale; the grid of nodes, columns x
    /// rows cells of width / columns x height / rows pixels covering the frame, a node at the
    /// centre of each.
    std::size_t scale = 1024;
    std::size_t samples_per_scale = 8;
    std::size_t columns = 0;
    std::size_t rows = 0;
    /// A frame whose scale could not be measured, kept so that integrate_frames leaves it out;
    /// invalid_reason says why.
    bool valid = true;
    std::string invalid_reason;
    /// Per channel: the brightness scale k at the middle of the frame, the bias C, the stars k
    /// was measured from (0 where k was not measured), and the offsets B at the nodes, row after
    /// row.
    std::vector<double> brightness;
    std::vector<double> bias;
    std::vector<std::size_t> stars;
    std::vector<std::vector<double>> offsets;
    /// Per channel: the change of k per pixel along the rows (x) and down the columns (y), so
    /// that at pixel column x and row y
    ///
    ///     k(x, y) = (k + slope_y (y + 0.5 - height / 2)) + slope_x (x + 0.5 - width / 2),
    ///
    /// evaluated in this order. Empty, or 0, where k is the same everywhere (files of format 1
    /// and frames whose stars show no significant change; docs/architecture.md, "Normalising
    /// frames locally").
    std::vector<double> brightness_slope_x;
    std::vector<double> brightness_slope_y;
    /// The version of Starbench that made it.
    std::string program_version;

    /// The normalised value of a sample v at pixel (x, y) (column and row) of channel c:
    /// k(x, y) (v - C) + B(x, y), B by the cubic B-spline through the nodes. For single values;
    /// the engine evaluates whole rows at once.
    [[nodiscard]] double normalise(std::size_t c, std::size_t x, std::size_t y, double v) const;
    /// B at pixel (x, y) of channel c.
    [[nodiscard]] double offset_at(std::size_t c, std::size_t x, std::size_t y) const;
    /// k(x, y) at pixel (x, y) of channel c.
    [[nodiscard]] double brightness_at(std::size_t c, std::size_t x, std::size_t y) const;
    /// The slopes of channel c, 0 where none are given.
    [[nodiscard]] double slope_x(std::size_t c) const;
    [[nodiscard]] double slope_y(std::size_t c) const;
    /// How much k changes across the frame in channel c, as a share of k at the middle: the
    /// difference of k at the two corners of the frame where it is largest and smallest,
    /// (|slope_x| width + |slope_y| height) / k; 0 for a constant k.
    [[nodiscard]] double brightness_change(std::size_t c) const;
};

/// Where the data of a frame are kept: <folder>/<the frame's name without extension>.sbnorm,
/// with the frame's own folder if folder is empty.
[[nodiscard]] std::filesystem::path
local_normalisation_path(const std::filesystem::path& frame,
                         const std::filesystem::path& folder = {});

/// Writes the data as a file of the format of docs/formats/local-normalisation.md, under a
/// temporary name renamed at the end. Throws ProcessError, leaving a file at path as it was, for
/// data that load_local_normalisation would refuse (sizes that do not fit, numbers that are not
/// finite, k not above 0 everywhere in the frame) and if it cannot be written.
void save_local_normalisation(const LocalNormalisationData& data,
                              const std::filesystem::path& path);

/// Reads such a file. Throws ProcessError, naming the file and what is wrong, for a file that
/// cannot be read, is not of the format or of a newer major version, or does not hold what its size
/// says.
[[nodiscard]] LocalNormalisationData load_local_normalisation(const std::filesystem::path& path);

/// The data of each frame from its file in folder (beside the frame if folder is empty), null
/// for a frame without a file. Throws ProcessError for a file that is there but cannot be read.
[[nodiscard]] std::vector<std::shared_ptr<const LocalNormalisationData>>
find_local_normalisation(std::span<const std::filesystem::path> frames,
                         const std::filesystem::path& folder = {});

/// The frame normalised: every finite sample v other than 0 becomes k (v - C) + B, limited to 0
/// to 1 with truncate; NaN, infinities and 0 (no data) stay. The frame must have the data's
/// size, and the data must hold what a file could. Throws ProcessError otherwise, and
/// ProcessCancelled.
[[nodiscard]] Image apply_local_normalisation(const Image& frame,
                                              const LocalNormalisationData& data, bool truncate,
                                              const ExecutionContext& context = {});

// --- Making the data ---------------------------------------------------------------------------

/// What the frames are normalised to.
enum class NormalisationReference {
    /// An integration of the best frames by LocalNormalisationOptions::reference_criterion: a
    /// third of the frames, at least three, at most LocalNormalisationOptions::reference_frames.
    best_frames,
    /// The best frame by LocalNormalisationOptions::reference_criterion.
    best_frame,
    /// The image file LocalNormalisationOptions::reference_file, of the frames' size.
    file,
};

/// How the frames are ranked for a reference of the best frames, each measured on the frame as
/// it is; of equal measures the earlier frame ranks first.
enum class ReferenceCriterion {
    /// The star signal (measure_star_signal): the light of the stars, how concentrated it is,
    /// against the noise and the background.
    star_signal,
    /// The PSF signal weight (starbench/psf_signal.h, measure_psf_signal and psf_signal_weight
    /// with the noise the star signal measures): the light of the stars inside their fitted
    /// profiles, as Integration's weights by the PSF signal judge it.
    psf_signal_weight,
    /// The number of stars the star signal measures: the frames through the clearest sky.
    stars,
};

/// What happens to a frame whose brightness scale cannot be measured from its stars (too few
/// stars pass, or the scale is outside 0.05 to 20).
enum class UnmeasuredScale {
    /// No data are written; the frame is reported as failed.
    skip,
    /// Data marked invalid are written, so that integrate_frames leaves the frame out.
    mark_invalid,
    /// The scale is set to 1 (offsets only); the report says so.
    offsets_only,
};

/// The identifiers as the command line, Python and MCP write them, and back.
[[nodiscard]] std::string_view identifier(NormalisationReference value) noexcept;
[[nodiscard]] std::string_view identifier(UnmeasuredScale value) noexcept;
[[nodiscard]] std::string_view identifier(ReferenceCriterion value) noexcept;
[[nodiscard]] std::optional<NormalisationReference> normalisation_reference_from(std::string_view);
[[nodiscard]] std::optional<UnmeasuredScale> unmeasured_scale_from(std::string_view);
[[nodiscard]] std::optional<ReferenceCriterion> reference_criterion_from(std::string_view);
[[nodiscard]] std::vector<std::string_view> normalisation_reference_identifiers();
[[nodiscard]] std::vector<std::string_view> unmeasured_scale_identifiers();
[[nodiscard]] std::vector<std::string_view> reference_criterion_identifiers();

/// The scales offered, in pixels: the powers of two and three times the powers of two from 32 to
/// 8192.
[[nodiscard]] std::vector<std::size_t> local_normalisation_scales();
/// The offered scale nearest to the one asked for (of two equally near the smaller).
[[nodiscard]] std::size_t snapped_local_normalisation_scale(double requested);

struct LocalNormalisationOptions {
    // The model.
    /// The normalisation scale in pixels, from 32 to 8192, taken to the nearest offered scale:
    /// structures larger than it are matched to the reference, smaller ones kept. The frames
    /// must be at least twice the scale each way.
    double scale = 1024.0;
    /// Nodes per scale length: the nodes lie scale / samples_per_scale pixels apart. From 1 to 32.
    std::size_t samples_per_scale = 8;
    /// Whether the brightness is matched (k from the stars); without it k is 1 and only the
    /// offsets are matched.
    bool match_brightness = true;

    // Outliers.
    /// Whether structures that the frame shows and the reference does not (trails, clouds,
    /// stars of the frame alone) are left out of the frame's background.
    bool outlier_rejection = true;
    /// In noise widths: a frame's sample is an outlier above frame_threshold where the reference
    /// stands below reference_threshold. From 0.5 to 50.
    double frame_threshold = 3.2;
    double reference_threshold = 3.0;
    /// Samples at or below lowest_usable or at or above highest_usable take no part in the model
    /// (empty borders, dead pixels; saturated stars). 0 to 1, lowest below highest.
    double lowest_usable = 4.5e-5;
    double highest_usable = 0.85;
    /// Median radius (0 to 4) for suppressing hot pixels before outlier detection.
    std::size_t hot_pixel_radius = 2;
    /// The spacing in pixels of the samples of the background, which also fill the places left
    /// out. From 8 to 64.
    std::size_t fill_spacing = 32;

    // The brightness scale.
    /// Stars whose flux is below this signal-to-noise ratio in the reference or the frame are
    /// left out. From 1 to 1000.
    double faintest_star_snr = 40.0;
    /// The ratio rejection's limit of robust Chauvenet rejection (0.5 is Chauvenet's criterion).
    /// From 0.01 to 1.
    double rejection_limit = 0.3;
    /// The aperture, the brightest stars and the saturation, as for the star signal. The ratios
    /// are corrected for the share of each star's light outside the aperture, which differs
    /// between a frame and the reference of other seeing: by single stars measured again in 2.5
    /// FWHMs (docs/architecture.md, "Normalising frames locally"); the star signal is not.
    StarSignalOptions stars;
    /// The fewest stars from which the scale is measured (and at least 10 for a plane of the
    /// scale). From 3 to 1000.
    std::size_t least_stars = 10;
    UnmeasuredScale unmeasured_scale = UnmeasuredScale::skip;

    // The reference.
    NormalisationReference reference = NormalisationReference::best_frames;
    /// How the best frames are found.
    ReferenceCriterion reference_criterion = ReferenceCriterion::star_signal;
    /// The most frames integrated into the reference. From 3 to 1000.
    std::size_t reference_frames = 20;
    std::filesystem::path reference_file;
    /// Where the reference used is written as an image (FITS or XISF by the extension); empty
    /// for nowhere. Never one of the frames, not even with overwrite.
    std::filesystem::path reference_output;

    // The outputs.
    /// The folder of the data files; empty: beside each frame.
    std::filesystem::path output_directory;
    /// Whether the normalised frames are written too, into output_directory (beside each frame
    /// if it is empty), named as normalised_path says; limited to 0
    /// to 1 with truncate.
    bool write_normalised_frames = false;
    std::string normalised_suffix = "_n";
    bool truncate = true;
    /// Replace files that exist; without it a frame whose file exists fails.
    bool overwrite = false;

    /// The bytes for frames held at once (the reference, and each frame worked on whole), and
    /// where frames are decoded for the integration of the reference; by default sized by the
    /// machine (default_local_normalisation_memory_budget).
    std::size_t memory_budget = default_local_normalisation_memory_budget();
    std::filesystem::path temporary_directory;
    BeforePublish before_publish = {};
    /// Per-run open frames and result destinations (frame_io.h).
    FrameIO io = {};
};

/// Where the normalised frame is written (LocalNormalisationOptions::write_normalised_frames): in
/// the output directory, else the frame's own folder, the frame's name with the suffix and its
/// extension, or .fits for a frame of a format that is only read (camera raw).
[[nodiscard]] std::filesystem::path normalised_path(const std::filesystem::path& frame,
                                                    const LocalNormalisationOptions& options);

/// What became of a frame.
enum class NormalisationStatus {
    normalised,
    /// Data marked invalid were written (UnmeasuredScale::mark_invalid).
    invalid,
    /// No data file was written, and one there from before is kept; message says why. The data
    /// file replaces an earlier one only once the normalised frame is written too, so a frame
    /// whose normalised frame cannot be written keeps the earlier pair. Where the data file
    /// cannot be put in place after the normalised frame was written, that normalised frame is
    /// removed again (one of an earlier run that it replaced is gone too); only if it cannot be
    /// removed is it there alone, normalised_file names it and aperture_corrected says what its
    /// scale holds.
    failed,
};

struct NormalisedFrame {
    std::filesystem::path path;
    NormalisationStatus status = NormalisationStatus::failed;
    /// Why it failed or is invalid; empty otherwise.
    std::string message;
    /// The measure of the reference criterion (the mean over the channels against the highest
    /// of the frames; for ReferenceCriterion::stars the stars against the most), where it was
    /// measured for choosing the reference; NaN otherwise.
    double weight = 0.0;
    /// Per channel: k at the middle of the frame, its change across the frame
    /// (LocalNormalisationData::brightness_change; 0 where k is the same everywhere), the stars
    /// it came from (0 where it was not measured), and the smallest, median and largest offset
    /// at the nodes.
    std::vector<double> brightness;
    std::vector<double> brightness_change;
    std::vector<std::size_t> stars;
    /// Per channel, the aperture correction of k: the factor measured on single stars in the wide
    /// aperture (NaN where it could not be measured or k was not), its relative standard error,
    /// and whether k was multiplied by it: only a factor that differs from 1 by more than three
    /// of its standard errors and lies within what the stars' profiles allow is applied, and
    /// none where k falls back to 1 (UnmeasuredScale::offsets_only) or the frame failed (but
    /// for a normalised frame that stays, see NormalisationStatus::failed).
    std::vector<double> aperture_correction;
    std::vector<double> aperture_correction_error;
    std::vector<bool> aperture_corrected;
    std::vector<double> offset_low;
    std::vector<double> offset_median;
    std::vector<double> offset_high;
    /// The share of the frame's usable samples left out as outliers, per channel.
    std::vector<double> outliers;
    /// The files written; empty where none was.
    std::filesystem::path data_file;
    std::filesystem::path normalised_file;
    std::vector<std::string> warnings;
    /// The data, also when no file was written for them.
    std::shared_ptr<const LocalNormalisationData> data;
};

struct LocalNormalisationReport {
    LocalNormalisationOptions options;
    /// The scale used (snapped), the node spacing and the grid.
    std::size_t scale = 0;
    std::size_t columns = 0;
    std::size_t rows = 0;
    /// The reference in words and its identity; for best_frames the frames it was integrated
    /// from (indices into the list, best first); the file written or read, if any.
    std::string reference;
    std::string reference_identity;
    std::vector<std::size_t> reference_frames;
    std::filesystem::path reference_file;
    /// The rows of the reference, and where that of best_frames was combined, as
    /// IntegrationReport gives it: the GPU device of the context (GpuExecution::device) if it
    /// combined any of its rows, how many, the pixels of them left to the CPU, and why the CPU did
    /// the rest. Empty and 0 for the other references; everything else runs on the CPU.
    std::size_t reference_height = 0;
    std::string device;
    std::size_t device_rows = 0;
    std::uint64_t device_cpu_pixels = 0;
    std::string device_note;
    /// The stars of the reference that the scales are measured at.
    std::size_t reference_stars = 0;
    std::vector<NormalisedFrame> frames;
    std::size_t normalised = 0;
    std::size_t invalid = 0;
    std::size_t failed = 0;
    std::vector<std::string> warnings;
};

/// The bytes compute_local_normalisation holds per frame worked on whole, besides the frame.
[[nodiscard]] std::size_t local_normalisation_frame_memory(std::size_t width, std::size_t height,
                                                           std::size_t channels);

/// Normalises registered frames of equal size locally to a reference (see the top of this file
/// and LocalNormalisationOptions) and writes their data files, and with
/// write_normalised_frames the normalised frames. Frames are worked on whole, as many at once as
/// the memory budget holds besides the reference, at least one; every result depends only on its
/// frame and the reference, so neither the budget nor the threads change a bit of it.
///
/// A frame that cannot be read, has another size or whose file exists without overwrite fails
/// alone, as does one whose scale cannot be measured (by unmeasured_scale); the others go on.
/// A normalised frame of an earlier run that stays beside newer data is named in the warnings.
/// Throws ParameterError for invalid options, two frames whose files would be the same or a file
/// that would replace a frame,
/// ProcessError for an empty list, frames smaller than twice the scale, a reference that cannot
/// be made or read or of another size, and ProcessCancelled; the files written before a
/// cancellation are complete, and no file is left half written. Progress runs from 0 to 1.
[[nodiscard]] LocalNormalisationReport
compute_local_normalisation(std::span<const std::filesystem::path> frames,
                            const LocalNormalisationOptions& options = {},
                            const ExecutionContext& context = {});

} // namespace starbench
