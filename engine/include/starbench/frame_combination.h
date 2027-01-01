// SPDX-License-Identifier: GPL-3.0-or-later

// Combining a list of frames of equal size into one image: the mean of every pixel over the
// frames, after normalisation and with pixel rejection. Master bias, dark and flat frames are made
// this way. See docs/procedures/masters.md and docs/methods/pixel-rejection.md for the formulas and
// the conventions, and docs/developer/preprocessing.md for the memory model.

#pragma once

#include <starbench/frame_io.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// How samples that do not belong to the others of their pixel are rejected before the mean.
enum class FrameRejection {
    /// Chosen by the number of frames: none for 1 or 2; for 3 to 5 percentile_clipping, and
    /// min_max for frames that are not normalised (bias and dark frames, whose level is the
    /// camera's offset and says nothing about their noise); robust_sigma_clipping for 6 to 9,
    /// winsorised_sigma_clipping for 10 and more.
    automatic,
    /// Every sample counts.
    none,
    /// The min_max_low lowest and min_max_high highest samples of each pixel are left out, if
    /// at least one sample remains. Suited to few frames, where a spread cannot be measured.
    min_max,
    /// One pass: samples more than percentile_low times |m| below the median m of the pixel, or
    /// more than percentile_high times |m| above it, are left out, unless that would leave out
    /// every sample. The same arithmetic as integrate_frames' percentile_clipping. Suited to
    /// few frames whose level lies far above their noise, such as flats; the limits follow the
    /// level, not the noise, so for frames whose median is near 0 (a dark with the bias
    /// subtracted) they leave out most samples (measurements:
    /// docs/developer/recorded-figures.md, "Normalisation, weights and integration").
    percentile_clipping,
    /// Iterated: samples further than sigma_low below or sigma_high above the median of the
    /// remaining samples, in units of their standard deviation, are left out, while some are and
    /// more than three remain. The same as integrate_frames' sigma_clipping.
    sigma_clipping,
    /// As robust_sigma_clipping, with the centre and the spread measured on the samples
    /// winsorised at 1.5 standard deviations (iterated), which an outlier influences less than it
    /// does the MAD of few samples. integrate_frames calls it robust_winsorised_sigma_clipping.
    winsorised_sigma_clipping,
    /// As sigma_clipping, with the spread 1.4826 times the MAD of the remaining samples, until
    /// none is left out or fewer than three remain. With few frames the MAD varies much from
    /// pixel to pixel, so this form leaves out more good samples than sigma_clipping.
    robust_sigma_clipping,
};

/// How the frames are brought to a common level before rejection and averaging. Every frame is
/// compared with the first one, through the median and the robust standard deviation (1.4826
/// times the MAD) of each channel.
enum class FrameNormalisation {
    /// The samples are used as they are: bias and dark frames.
    none,
    /// Each frame is multiplied by the ratio of the first frame's median to its own: flat
    /// frames, whose illumination changes from frame to frame.
    multiplicative,
    /// The difference of the medians is added: frames whose background differs by an offset.
    additive,
    /// The frame's median is subtracted, its spread scaled to that of the first frame, and the
    /// first frame's median added: light frames under a changing sky.
    additive_with_scaling,
};

/// The identifier of a method as the command line and Python write it, such as
/// "winsorised_sigma_clipping", and back; nothing for an unknown identifier.
[[nodiscard]] std::string_view frame_rejection_identifier(FrameRejection rejection) noexcept;
[[nodiscard]] std::optional<FrameRejection> frame_rejection_from_identifier(std::string_view text);
[[nodiscard]] std::string_view
frame_normalisation_identifier(FrameNormalisation normalisation) noexcept;
[[nodiscard]] std::optional<FrameNormalisation>
frame_normalisation_from_identifier(std::string_view text);

/// The rejection method that FrameRejection::automatic chooses for a number of frames that are
/// normalised as given.
[[nodiscard]] FrameRejection automatic_frame_rejection(std::size_t frame_count,
                                                       FrameNormalisation normalisation) noexcept;

/// The default limits of percentile clipping, as fractions of the median: those of
/// combine_frames and of integrate_frames.
inline constexpr double default_percentile_low = 0.2;
inline constexpr double default_percentile_high = 0.1;

/// The least memory budget the frame tools take by default: 2 GiB.
inline constexpr std::size_t least_frame_memory_budget = std::size_t{2} << 30U;

/// The memory budget of the frame tools for a machine with the given physical memory in bytes:
/// a quarter of it, but at least least_frame_memory_budget (2 GiB) and at most 32 GiB; 2 GiB
/// if the physical memory is unknown (0). A budget is an estimate of what a tool holds for its
/// frames, not a limit of the process, and each tool running takes its own.
[[nodiscard]] std::size_t frame_memory_budget(std::size_t physical_memory) noexcept;

/// frame_memory_budget of this machine (see physical_memory in history.h): the default of the
/// memory budgets of combine_frames, calibrate_frames, cosmetic_correct_frames, debayer_frames,
/// register_frames, integrate_frames, drizzle_frames and normalise_frames. No result depends on it.
[[nodiscard]] std::size_t default_frame_memory_budget() noexcept;

struct FrameCombinationOptions {
    FrameRejection rejection = FrameRejection::automatic;
    FrameNormalisation normalisation = FrameNormalisation::none;

    /// Rejection limits of the sigma clipping methods, in standard deviations below and above
    /// the centre. Must be positive.
    double sigma_low = 4.0;
    double sigma_high = 3.0;

    /// Number of the lowest and the highest samples of each pixel that min_max leaves out.
    std::size_t min_max_low = 1;
    std::size_t min_max_high = 1;

    /// A master frame subtracted from every frame before anything else, such as a master bias
    /// or a master dark of the flats' exposure for flat frames. It must have the frames' size and
    /// channels; it is held in memory whole, besides the budget.
    std::optional<std::filesystem::path> subtract;

    /// Bytes for the strips of rows that are read from all frames at once. A strip holds as many
    /// rows of every frame as fit, at least one; the fewer rows, the more often each file is
    /// visited. The result does not depend on it.
    std::size_t memory_budget = default_frame_memory_budget();

    /// Where frames whose rows cannot be read directly (compressed XISF, TIFF; see
    /// ImageRowReader) are decoded to, once each, as uncompressed 32-bit samples; empty for the
    /// system's temporary directory. The files are removed once their last rows are read, or at the
    /// end after a failure or a cancellation.
    std::filesystem::path temporary_directory;

    /// Limits of percentile clipping, as fractions of the median of each pixel below and above
    /// it; 0 or more.
    double percentile_low = default_percentile_low;
    double percentile_high = default_percentile_high;
    /// Per-run open frames and result destinations (frame_io.h). A master to subtract that is a
    /// FITS file without ROWORDER and has no entry in io.row_orders is read in the order in which
    /// its hot pixels lie as in the frames, else in that in which the first frame is stored.
    FrameIO io = {};
    /// Multiplicative flat scaling uses independent medians for the four Bayer sites.
    bool cfa_sites = true;
    /// Expand coherent low and high rejection masks before averaging the flats.
    bool large_scale_flats = false;
    /// As parse_overscan in calibration.h. Applied before subtraction and statistics.
    std::string overscan;
};

/// What combine_frames found and did for one frame.
struct CombinedFrame {
    std::filesystem::path path;
    /// Statistics and normalisation are indexed by site (x % 2 + 2 * (y % 2)) for Bayer
    /// flats scaled by site, by image channel otherwise.
    /// Median and robust standard deviation (1.4826 x MAD) of each channel, after the subtraction
    /// of options.subtract. Measured on evenly spaced rows of at most 2^21 samples per channel
    /// (all rows of smaller frames).
    std::vector<double> median;
    std::vector<double> noise;
    /// The normalisation of each channel: a sample v becomes (v - offset) x scale + reference,
    /// with offset 0 and reference 0 for multiplicative normalisation and scale 1 without
    /// normalisation.
    std::vector<double> offset;
    std::vector<double> scale;
    std::vector<double> reference;
    /// Samples of this frame left out by the rejection, below and above, over all channels.
    std::uint64_t rejected_low = 0;
    std::uint64_t rejected_high = 0;
};

/// What combine_frames did.
struct FrameCombinationReport {
    /// The methods used (automatic resolved).
    FrameRejection rejection = FrameRejection::none;
    FrameNormalisation normalisation = FrameNormalisation::none;
    std::vector<CombinedFrame> frames;
    /// Samples left out below and above, per channel, over all frames.
    std::vector<std::uint64_t> rejected_low;
    std::vector<std::uint64_t> rejected_high;
    /// Samples that were NaN or infinite in a frame (after the subtraction) and did not count.
    std::uint64_t non_finite_samples = 0;
    /// The rows of every frame the budget holds and the number of strips of that many rows that
    /// cover the frames. They are read in strips of at most half as many rows, each while the
    /// one before is combined (see combine_frames).
    std::size_t rows_per_strip = 0;
    std::size_t strip_count = 0;
    /// Frames staged in temporary files for overscan or indirect reading.
    std::size_t decoded_frames = 0;
    /// Where the rejection and combination ran: the name of the context's GPU device
    /// (GpuExecution::device) if it combined any rows, empty if the CPU combined them all; the
    /// rows it combined (the CPU combined the others), and the pixels of those rows it left to the
    /// CPU, which reproduces them exactly where the device's arithmetic would not (see
    /// combine_frames). The result is the same, bit for bit, wherever it ran.
    std::string device;
    std::size_t device_rows = 0;
    std::uint64_t device_cpu_pixels = 0;
    /// Why the CPU combined all strips, or the rest of them, although the context named a GPU
    /// device: a sentence for the user. Empty otherwise.
    std::string device_note;
    /// Remarks for the user that did not stop the combination, such as frames whose exposure,
    /// temperature, gain, offset or binning differ from the first frame's.
    std::vector<std::string> warnings;
};

struct FrameCombination {
    /// The combined image, 32-bit floating point, with the first frame's header keywords and ICC
    /// profile, NCOMBINE set to the number of frames and HISTORY entries that say how it was made.
    /// Its astrometric solution follows carried_solution (starbench/result_metadata.h): the
    /// frames' when their solutions agree, as those of frames registered onto one reference do;
    /// none when they differ, which the report's warnings then say.
    /// A pixel whose samples were all NaN or infinite is NaN.
    Image image;
    FrameCombinationReport report;
};

/// Combines frames of equal size and channel count into their mean, after normalisation and
/// with pixel rejection (see FrameCombinationOptions). Frames are read a strip of rows at a time
/// within the memory budget, each strip while the one before is combined on the context's threads
/// (see docs/developer/preprocessing.md). The result is the same, bit for bit, for
/// every memory budget and number of threads.
///
/// With a GPU device in the context (GpuExecution::device), the rejection and combination of each
/// strip are shared as in integrate_frames, on its device code: the device takes rows from the
/// top of the strip while the context's threads combine from the bottom, with the arithmetic of
/// the CPU, so that the result and the report are the same, bit for bit, as on the CPU. The
/// statistics and the normalisation stay on the CPU. A device that cannot do it exactly (no
/// 64-bit floating point, too little memory for one row of the frames, more than 512 frames,
/// normalisations or limits beyond 2^-200 to 2^200 in magnitude) leaves the run to the CPU, and a
/// device that fails leaves its rows of the strip it failed in and the rest to the CPU; the report
/// says so (FrameCombinationReport::device_note). The device is never the reason for an
/// exception.
///
/// Memory: the budget for the strips, the result image, the master to subtract, about 16 MiB per
/// thread for statistics and, for frames whose rows cannot be read directly, what load_image needs
/// for one of them at a time.
///
/// Throws ImageIoError for a file that cannot be read, ProcessError for an empty list, frames of
/// different sizes or channel counts (the message names the frames), invalid options and frames
/// that cannot be normalised (a median of 0 or less for multiplicative normalisation, no spread
/// for additive_with_scaling), and ProcessCancelled. Progress runs from 0 to 1 over the decoding
/// of frames, the statistics and the strips.
[[nodiscard]] FrameCombination combine_frames(std::span<const std::filesystem::path> frames,
                                              const FrameCombinationOptions& options = {},
                                              const ExecutionContext& context = {});

} // namespace starbench
