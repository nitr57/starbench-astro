// SPDX-License-Identifier: GPL-3.0-or-later

// Debayering (demosaicing): the raw frame of a one-shot colour sensor, one channel in which each
// pixel saw one filter colour of a Bayer pattern, made into a colour image with red, green and
// blue at every pixel. See docs/procedures/debayer.md for the methods, the rules for the pattern
// and the literature.

#pragma once

#include <starbench/colour_filter_array.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_io.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/publication.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// How the missing colours of each pixel are found.
enum class DebayerMethod {
    /// Each cell of 2 x 2 pixels becomes one pixel of half the width and height: its red, the
    /// mean of its two greens and its blue. Nothing is interpolated.
    superpixel,
    /// The mean of the nearest pixels of each colour, weighted 2 for the four adjacent and 1 for
    /// the four diagonal ones.
    bilinear,
    /// Variable number of gradients (Chang, Cheung and Pan 1999): green is averaged along the
    /// directions whose gradients lie below a threshold, red and blue follow green by colour
    /// differences.
    vng,
    /// Ratio corrected demosaicing (L. Sanz Rodríguez 2017): green along the direction that a
    /// high-pass filter of colour differences finds smoother, weighted by gradients and corrected
    /// by local ratios, then red and blue by colour differences. The default.
    rcd,
};

[[nodiscard]] std::string_view debayer_method_identifier(DebayerMethod method) noexcept;
[[nodiscard]] std::optional<DebayerMethod> debayer_method_from_identifier(std::string_view text);

/// The credits of debayering (starbench/credit.h): the code of RCD and VNG ported from
/// librtprocess, for the window, the command line, Python and MCP.
[[nodiscard]] std::vector<Credit> debayer_credits();

/// What debayer_frames writes for each frame.
enum class DebayerOutputKind {
    /// One colour image.
    colour,
    /// Three one-channel images: the red, green and blue channels of the colour image.
    channels,
    /// Both.
    both,
};

[[nodiscard]] std::string_view debayer_output_identifier(DebayerOutputKind kind) noexcept;
[[nodiscard]] std::optional<DebayerOutputKind>
debayer_output_from_identifier(std::string_view text);

struct DebayerOptions {
    DebayerMethod method = DebayerMethod::rcd;
    /// The pattern of the top left pixel of the image as loaded (top row first); empty to read
    /// it from each frame (read_cfa_pattern: the XISF element, else BAYERPAT with XBAYROFF,
    /// YBAYROFF and the row order of the file).
    std::optional<CfaPattern> pattern;
    /// Measures the noise of each colour on its own samples before anything is interpolated and
    /// records it as NOISE00, NOISE01 and NOISE02; measures the PSF signal of the colour image as
    /// well (starbench/psf_signal.h) and records it as PSFFLXnn, PSFMFLnn, PSFMSTnn, PSFNSTnn and
    /// PSFSGNnn.
    bool measure_noise = true;
    /// Per-run open frames and result destinations (frame_io.h).
    FrameIO io = {};
};

/// What debayering one image did.
struct Debayering {
    /// The pattern used, of the top left pixel of the image as loaded.
    CfaPattern pattern;
    /// Where the pattern came from: the options, BAYERPAT, the XISF element.
    enum class PatternSource { given, bayerpat, xisf };
    PatternSource pattern_source = PatternSource::given;
    DebayerMethod method = DebayerMethod::rcd;
    /// Samples of the mosaic that were NaN or infinite: they take no part in the interpolation of
    /// their neighbours, and their pixels are NaN in every channel of the result. With superpixel
    /// a colour is NaN only where no sample of it in the cell has a value.
    std::uint64_t non_finite = 0;
    /// The noise of red, green and blue in units of the samples, measured on the samples of each
    /// colour of the mosaic (see DebayerOptions::measure_noise); for superpixel the noise of the
    /// mean of the two greens. Empty without measure_noise.
    std::vector<double> noise;
    /// Remarks that do not stop the work, such as an astrometric solution that superpixel drops.
    std::vector<std::string> warnings;
};

/// The pattern of an image for debayering: the given one, or the one its header records (file
/// describes the file it was loaded from, see read_cfa_pattern). Throws ProcessError with a
/// message for the user for an image with more than one channel, an empty one, one whose
/// header names a pattern that is not one of the four Bayer patterns (such as X-Trans), and one
/// without a pattern when none is given. image_name names it in the messages.
[[nodiscard]] std::pair<CfaPattern, Debayering::PatternSource>
debayer_pattern(const Image& mosaic, const std::optional<CfaPattern>& given,
                std::string_view image_name, const ImageFileInfo* file = nullptr);

/// Debayers a single-channel mosaic with a pattern of its top left pixel into a new image of
/// three channels (half the size for superpixel; an odd last column or row is then left out).
/// The result keeps the metadata and ICC profile of the mosaic, without BAYERPAT, XBAYROFF,
/// YBAYROFF and the old noise and PSF signal keywords; it gets HISTORY entries that name the
/// method and the pattern, and with measure_noise NOISE00 to NOISE02 and the keywords of the PSF
/// signal (DebayerOptions::measure_noise). Superpixel doubles XPIXSZ, YPIXSZ,
/// PIXSIZE1, PIXSIZE2, PIXSCALE and SCALE and removes the astrometric solution, which no longer
/// fits the pixels.
/// Throws ProcessError for an image of more than one channel or smaller than 2 x 2 pixels, and
/// ProcessCancelled, in which case nothing is returned. The result is the same with any number of
/// threads.
[[nodiscard]] Image debayer_image(const Image& mosaic, const CfaPattern& pattern,
                                  DebayerMethod method, Debayering& report,
                                  bool measure_noise = true, const ExecutionContext& context = {});

/// Where and how debayer_frames writes its results, with the rules of CalibrationOutput: a result
/// is named after its input with the suffix and the extension of the format, the channels of
/// DebayerOutputKind::channels with _R, _G and _B after the suffix; results are written under a
/// temporary name and renamed when complete; an input is never overwritten.
struct DebayerOutput {
    std::filesystem::path directory;
    std::string suffix = "_debayered";
    DebayerOutputKind kind = DebayerOutputKind::colour;
    /// FITS or XISF; empty for the input's format if it is one of them, else FITS.
    std::optional<FileFormat> format;
    /// float32 (default), uint16 or uint32.
    SampleFormat sample_format = SampleFormat::float32;
    bool overwrite = false;
    bool stop_on_error = false;
    /// Bytes for the frames debayered at once (about twelve times a mosaic each).
    std::size_t memory_budget = default_frame_memory_budget();
    BeforePublish before_publish = {};
};

struct DebayeredFrame {
    std::filesystem::path input;
    /// The files written: one, three or four (see DebayerOutputKind) for a frame debayered;
    /// for a frame that failed those written before the failure (they stay), none for one not
    /// started.
    std::vector<std::filesystem::path> outputs;
    enum class Status { debayered, failed, not_started };
    Status status = Status::not_started;
    std::string error;
    Debayering debayering;
    /// The samples outside 0 to 1 that an integer sample format of the output limited in the
    /// files written, together (SaveResult::limited of starbench/image_io.h); empty for float32.
    SampleRangeCount limited;
};

struct DebayerReport {
    std::vector<DebayeredFrame> frames;
    std::size_t debayered = 0;
    std::size_t failed = 0;
};

/// The files debayer_frames writes for one input.
[[nodiscard]] std::vector<std::filesystem::path>
debayer_output_paths(const std::filesystem::path& input, const DebayerOutput& output);

/// Debayers frame files into the output folder. Before any frame is read it refuses an empty
/// list, an invalid suffix or format, and results that would replace an input or each other
/// (ProcessError). A frame that fails (unreadable, not a mosaic, without a pattern, an existing
/// result) is reported with its message and the others go on, unless stop_on_error. Throws
/// ProcessCancelled when cancelled; the results written by then are complete files and no
/// partial file is left. The results do not depend on the threads or the budget.
[[nodiscard]] DebayerReport debayer_frames(std::span<const std::filesystem::path> frames,
                                           const DebayerOptions& options,
                                           const DebayerOutput& output,
                                           const ExecutionContext& context = {});

} // namespace starbench
