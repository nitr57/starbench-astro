// SPDX-License-Identifier: GPL-3.0-or-later

// Drizzle integration: the frames of a registration record (starbench/registration_record.h),
// as they were before registration, combined onto a finer grid than the reference's without
// interpolating them. Every pixel of a frame is shrunk about its centre to a drop, the drop is
// mapped through the frame's transformation onto the output grid, and its value is added to
// every output pixel it covers, weighted by the area they share and by the frame's weight; the
// result is the sum divided by the sum of the weights, which is kept as the weight map. Raw
// frames of a colour sensor are drizzled colour by colour straight from the mosaic. Outliers
// are found by comparing every sample of a frame with a robust first result mapped back into
// the frame. A. S. Fruchter and R. N. Hook, "Drizzle: A Method for the Linear Reconstruction of
// Undersampled Images", PASP 114 (2002) 144, is the method. A Gaussian and a round drop with a
// sharp edge as options are in the documentation of AstroDrizzle (Space Telescope Science
// Institute, https://drizzlepac.readthedocs.io/en/deployment/astrodrizzle.html); their widths are
// Starbench's choice. docs/procedures/drizzle_integration.md gives the geometry, the kernels, the
// rejection, the memory and the accuracy.

#pragma once

#include <starbench/image.h>
#include <starbench/integration.h>
#include <starbench/process.h>
#include <starbench/registration_record.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The shape of a drop.
enum class DrizzleKernel {
    /// The pixel's square, shrunk by the drop shrink, mapped by its corners: the area it shares
    /// with each output pixel, computed exactly. The method of the paper.
    square,
    /// The whole drop into the output pixel that holds the image of the pixel's centre: no
    /// spreading at all, for many well-dithered frames at scale 1 or close to it.
    point,
    /// A circular Gaussian with the second moment of the square drop (sigma = drop shrink /
    /// sqrt(12) frame pixels), sampled at the output pixels' centres within 3 sigma and scaled to
    /// the square drop's area: smoother than the square, for few frames.
    gaussian,
    /// A disc of the square drop's area (radius drop shrink / sqrt(pi) frame pixels), mapped by
    /// the local linear map of the pixel's transformation (from the images of the drop's
    /// corners, as for the Gaussian) to an ellipse: the area it shares with each output pixel,
    /// computed exactly for that ellipse. Round like the Gaussian, sharp-edged like the square,
    /// and covering as much as the square, so the weight map stays comparable.
    circular,
};

[[nodiscard]] std::string_view identifier(DrizzleKernel kernel) noexcept;
[[nodiscard]] std::optional<DrizzleKernel> drizzle_kernel_from(std::string_view text);
[[nodiscard]] std::vector<std::string_view> drizzle_kernel_identifiers();

/// The credits of Drizzle Integration (starbench/credit.h), ideas of Seti Astro Suite Pro's
/// stacking: those of Integration for the area the frames cover, with the drizzled result cropped
/// alike, and an ordinary integration first for the rejection with each frame's own pattern.
[[nodiscard]] std::vector<Credit> drizzle_credits();

/// The range of the output scale.
inline constexpr double least_drizzle_scale = 1.0;
inline constexpr double largest_drizzle_scale = 4.0;

struct DrizzleOptions {
    /// Output pixels per reference pixel along each axis, from 1 to 4; fractions are allowed.
    double scale = 2.0;
    /// The side of a drop as a share of a frame pixel's side, above 0 and at most 1. Smaller drops
    /// keep more of the resolution and need more frames and dithers to cover every output pixel.
    double drop_shrink = 0.8;
    DrizzleKernel kernel = DrizzleKernel::square;
    /// The integration's options for what drizzle shares with it: both normalisations, the scale
    /// estimator, the weights, the reference of the highest weight, the rejection with its
    /// limits and sides, the range rejection, the area all frames cover (its share, and whether
    /// the result and the weight map are cropped to it), the memory budget and the temporary
    /// directory. With open frames or memory-only output the resampled frames for rejection
    /// stay in memory if they fit in half the budget. Otherwise they use temporary files.
    /// The reference is the record's reference frame unless reference_highest_weight;
    /// combination must be average and region empty; no local normalisation, whose data are made
    /// for the registered frames on the reference's grid while drizzle works on the frames as they
    /// were taken; rejection_maps and evaluate_noise do not
    /// apply. Drizzle starts from winsorised sigma clipping and the MAD as the scale estimator.
    IntegrationOptions integration = [] {
        IntegrationOptions options;
        options.rejection = IntegrationRejection::winsorised_sigma_clipping;
        options.scale_estimator = ScaleEstimator::mad;
        return options;
    }();
    /// How far a sample may differ from the first result beyond its noise before it is rejected,
    /// as a share of what the first result's shape there allows: its change across the sample's
    /// pixel (what a shift by a share of a pixel gives) plus its curvature, the Laplacian, times
    /// the larger of a sample's area and the stars' variance (what a change of the stars' width
    /// between frames, or the offset at which a pixel samples an undersampled star, gives). The
    /// curvature term allows the variance of the stars' profile to change by 2 x
    /// rejection_tolerance times itself (4 x for the mosaic of a colour sensor): 0.8 keeps the
    /// cores of stars whose FWHM varies by 30 % about its mean from frame to frame. The stars'
    /// variance comes from the median FWHM of the record's frames (DrizzleReport::rejection_fwhm).
    /// 0 or more.
    double rejection_tolerance = 0.8;
    /// Whether the neighbours of a rejected sample are rejected too where they deviate by more
    /// than half the limits: the edges of trails and of cosmic-ray hits.
    bool grow_rejection = true;
    /// Whether the weight map is returned.
    bool weight_map = true;
};

/// What happened to one frame of the record.
struct DrizzledFrame {
    /// The path the record names, and the file read (empty if none was found).
    std::filesystem::path recorded;
    std::filesystem::path path;
    bool is_reference = false;
    /// False for a frame left out: by the record, a missing or unfitting file, or the minimum
    /// weight. reason says why.
    bool included = false;
    std::string reason;
    /// Whether the frame is raw data of a colour filter array, and its pattern.
    bool mosaic = false;
    std::string pattern;
    /// Per output channel (the colours of a mosaic): the frame's statistics, noise, weight and
    /// output normalisation as integrate_frames measures them.
    std::vector<double> location;
    std::vector<double> scale;
    std::vector<double> noise;
    NoiseSource noise_source = NoiseSource::none;
    std::vector<double> weight;
    std::vector<double> output_offset;
    std::vector<double> output_scale;
    std::vector<double> output_reference;
    /// Per output channel: samples rejected below and above the first result.
    std::vector<std::uint64_t> rejected_low;
    std::vector<std::uint64_t> rejected_high;
    /// Samples that did not count: not finite, beyond 2^100 as read or normalised, normalised
    /// with a drop on one pixel beyond 2^100 (the sample, at least 1, times the frame's weight
    /// and the most of a drop one pixel can take, 1 for a point, a square or a disc and the
    /// larger of 1 and the drop's area on the output for a Gaussian: such drops could overflow
    /// the sums), or
    /// left out by the range rejection. Of these only the samples beyond 2^100 as read (and
    /// those the range rejection leaves out) are left out of the frame's statistics too.
    std::uint64_t unusable_samples = 0;
    /// Samples whose drop reached the output grid.
    std::uint64_t dropped_samples = 0;
};

struct DrizzleReport {
    DrizzleOptions options;
    /// The record's reference and size; reference_image the name of the open image of a program
    /// that was the reference (RegistrationRecord::reference_image), with reference_path empty.
    std::filesystem::path reference_path;
    std::string reference_image;
    std::size_t reference_width = 0;
    std::size_t reference_height = 0;
    /// The frame the others are normalised to (an index into frames), and the frames drizzled.
    std::size_t reference = 0;
    std::size_t included = 0;
    std::vector<DrizzledFrame> frames;
    /// Whether the frames were drizzled from their colour mosaics into red, green and blue.
    bool colour_mosaic = false;
    /// The result's size.
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    /// Per channel: output pixels that no drop reached (they are NaN with weight 0), and their
    /// share of all output pixels.
    std::vector<std::uint64_t> empty_pixels;
    std::vector<double> empty_share;
    /// Per channel: the median weight of the output pixels that have one.
    std::vector<double> median_weight;
    /// Per channel over all frames: samples rejected below and above the first result.
    std::vector<std::uint64_t> rejected_low;
    std::vector<std::uint64_t> rejected_high;
    /// Whether a first result was made for the rejection, and the disk it took meanwhile.
    bool first_pass = false;
    /// The FWHM of the stars (frame pixels) that scales the rejection's curvature term
    /// (DrizzleOptions::rejection_tolerance): the median (of an even count the mean of the two
    /// middle ones) of the median FWHM the record gives for the frames drizzled; NaN without
    /// rejection or where the record gives none, and the term is then scaled by a sample's area
    /// alone.
    double rejection_fwhm = std::numeric_limits<double>::quiet_NaN();
    std::uint64_t temporary_bytes = 0;
    /// Where the first result was combined, as IntegrationReport gives it: the GPU device of the
    /// context (GpuExecution::device) if it combined any of its rows, how many (of
    /// reference_height), the pixels of them left to the CPU, and why the CPU did the rest. Empty
    /// and 0 without a first result; everything else runs on the CPU.
    std::string device;
    std::size_t device_rows = 0;
    std::uint64_t device_cpu_pixels = 0;
    std::string device_note;
    /// The area all frames cover on the output grid, from the frames' transformations: the
    /// output pixels whose centre lies within a frame's drops count for that frame
    /// (IntegrationOptions::common_area_share of DrizzleOptions::integration); the frames of its
    /// LimitingFrame entries are indices into frames. Whether the result and the weight map
    /// were cropped to it (IntegrationOptions::crop_to_common_area).
    CommonArea common_area;
    bool cropped_to_common_area = false;
    /// Remarks: frames left out, empty output pixels, settings that differ from the reference's.
    std::vector<std::string> warnings;
};

struct Drizzle {
    /// 32-bit floating point of report.width x report.height x report.channels, with the
    /// reference frame's header: its astrometric solution and pixel size scaled to the output
    /// grid, no pattern of a colour filter array, NCOMBINE and HISTORY entries.
    Image image;
    /// With DrizzleOptions::weight_map: the sum of the weights of every output pixel and
    /// channel, in units of the reference frame's weight times the share of the pixel covered.
    std::optional<Image> weight_map;
    DrizzleReport report;
};

/// The bytes drizzle_frames holds at once besides what it reads: the sums and the weights of the
/// output (whose storage becomes the result and the weight map), the first result with the spread
/// of its kept samples, and the frame worked on with its masks.
[[nodiscard]] std::size_t drizzle_memory(std::size_t reference_width, std::size_t reference_height,
                                         std::size_t frame_width, std::size_t frame_height,
                                         std::size_t frame_channels, bool mosaic,
                                         const DrizzleOptions& options);

/// Where the frame a record names is: the path as the record has it if it exists, else, for a
/// relative path, the same path from the folder of the record; empty if neither exists.
[[nodiscard]] std::filesystem::path find_recorded_frame(const std::filesystem::path& recorded,
                                                        const std::filesystem::path& folder);

/// Drizzles the frames of a record (see DrizzleOptions and
/// docs/procedures/drizzle_integration.md). record_folder is where relative paths of the record are
/// looked for besides the working directory. Frames the record marks as failed, rejected or not
/// started, files that are missing, cannot be read, have another size than the record says or
/// another kind than the reference (channels, colour mosaic or not) are left out with the reason.
/// Frames are read one at a time; the result is the same, bit for bit, for every number of threads
/// and memory budget.
///
/// Throws ParameterError for invalid options, ProcessError when no frame is left or a frame
/// cannot be normalised or weighted, ImageIoError when a file fails while it is read, and
/// ProcessCancelled; temporary files are removed in every case. Progress runs from 0 to 1.
[[nodiscard]] Drizzle drizzle_frames(const RegistrationRecord& record,
                                     const std::filesystem::path& record_folder,
                                     const DrizzleOptions& options = {},
                                     const ExecutionContext& context = {});

/// drizzle_frames with the record read from its file (read_registration_record), relative paths
/// looked for in its folder too.
[[nodiscard]] Drizzle drizzle_frames(const std::filesystem::path& record_file,
                                     const DrizzleOptions& options = {},
                                     const ExecutionContext& context = {});

} // namespace starbench
