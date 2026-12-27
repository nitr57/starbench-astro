// SPDX-License-Identifier: GPL-3.0-or-later

// Export of an image as a PNG or JPEG file for sharing (a forum, a web gallery): the one engine
// entry point behind File › Export of the program, `starbench-cli convert` to a .png or .jpg
// file, Python's save_image and the MCP tool save_image with such a file.
//
// An export is not a save: the program cannot read these files back, and they hold 8 or 16
// bits of the picture only. What is written:
//
// - **Channels.** What a display shows (display_channel_count): grey from the first channel of an
//   image with one or two channels, colour from the first three of one with three or more.
// - **Samples.** Each value in 0..1 becomes an integer of 8 or 16 bits rounded to the nearest
//   (v * 255 or v * 65535, plus 0.5, truncated); values below 0 and NaN become 0, values above
//   1 the largest. A PNG file holds 8 or 16 bits per sample, a JPEG file 8.
// - **As shown.** ExportOptions::transfers, the display transfers of the window the image is
//   shown in, are applied to every sample exactly as the display applies them (display_values
//   of starbench/display.h), so that a linear image exports as it looks on the screen.
// - **Data numbers.** Without transfers, an image whose samples are data numbers (counts of 0
//   to 65535, starbench/data_numbers.h) is divided by 65535 first, as opening a file does,
//   rather than written white: a 16-bit PNG file then holds the counts themselves.
//   ExportResult::data_numbers says so. With transfers, the display's transfers already take
//   such samples to 0..1.
// - **Size.** ExportOptions::longest_side resamples the image (after the transfers, as the display
//   reduces an image after transferring its samples) with the process resample, automatic
//   interpolation, so that its longer side has that many pixels and the shorter one follows in
//   proportion.
// - **Colour.** The samples are taken as sRGB, the engine's colour space. A PNG file carries the
//   chunks sRGB and gAMA, a colour one cHRM too (the values of the PNG specification for sRGB);
//   a JPEG file carries an ICC profile of sRGB, or of grey with the sRGB tone curve, made by the
//   engine from the numbers of IEC 61966-2-1, in APP2 markers. An image whose own ICC profile
//   says something else than sRGB is written the same way, unconverted, so that its colours
//   come out wrong: ExportResult::foreign_profile names that profile, for a warning
//   (export_profile_warning). The process convert_to_srgb converts the image.
// - **Nothing else.** No header keyword, no astrometric solution, no observer, place or date of
//   the image goes into the file: those may name people and places, which a picture for the web
//   must not carry. The only text is the program's name and version: the PNG text chunk
//   "Software", a JPEG comment.
//
// JPEG files are baseline, Huffman tables optimised, with the accurate integer DCT. Chroma is
// kept at full resolution (4:4:4) from quality jpeg_full_chroma_quality up and halved in both
// directions (4:2:0) below it: the colours of stars, a few pixels across, are what halved chroma
// spoils first, and below that quality the size of the file comes first.

#pragma once

#include <starbench/colour_profile.h>
#include <starbench/data_numbers.h>
#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sample_range.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The formats of an export.
enum class ExportFormat { png, jpeg };

/// "PNG" or "JPEG".
[[nodiscard]] std::string_view export_format_name(ExportFormat format) noexcept;

/// The export format of a file name's extension, in any letter case: .png, or .jpg and .jpeg.
[[nodiscard]] std::optional<ExportFormat>
export_format_from_extension(const std::filesystem::path& path);

/// The quality of a JPEG file unless chosen otherwise.
inline constexpr int default_jpeg_quality = 92;

/// The lowest JPEG quality at which chroma keeps full resolution (4:4:4); below it, 4:2:0.
inline constexpr int jpeg_full_chroma_quality = 90;

/// Whether a JPEG file of this quality keeps chroma at full resolution.
[[nodiscard]] constexpr bool jpeg_full_chroma(int quality) noexcept {
    return quality >= jpeg_full_chroma_quality;
}

/// The longest side an export resamples to, at most.
inline constexpr std::size_t largest_export_side = 65535;

struct ExportOptions {
    /// The format; taken from the file name's extension when not set.
    std::optional<ExportFormat> format;
    /// Bits per sample of a PNG file: 8 or 16. A JPEG file always has 8.
    int png_bits = 8;
    /// Quality of a JPEG file, 1 to 100.
    int jpeg_quality = default_jpeg_quality;
    /// The number of pixels of the longer side, 1 to largest_export_side; none keeps the size.
    std::optional<std::size_t> longest_side;
    /// The display transfers to apply ("as shown"): none, or one per shown channel
    /// (display_channel_count), each valid.
    std::vector<DisplayTransfer> transfers;
    /// Whether a file at the path is replaced. When false, the export fails if a file is there
    /// when the written file takes its name, also one that appeared while it was written, and on
    /// a file system that offers no exclusive rename and no hard links.
    bool replace_existing = true;
};

/// What an export wrote.
struct ExportResult {
    ExportFormat format = ExportFormat::png;
    std::size_t width = 0;
    std::size_t height = 0;
    /// 1 (grey) or 3 (colour).
    std::size_t channels = 0;
    /// Bits per sample.
    int bits = 8;
    /// The JPEG quality (0 for PNG).
    int quality = 0;
    /// Whether 4:4:4 was used (JPEG colour only; false otherwise).
    bool full_chroma = false;
    /// What was done to samples in data numbers (scaled() false when nothing was).
    DataNumberScaling data_numbers;
    /// The samples outside 0 to 1 that the integers of the file limited, counted in the pass
    /// that converts them: of the pixels written (export_pixels), after the transfers.
    SampleRangeCount limited;
    /// The colour profile of the exported image where it is not sRGB (convertible or not): the
    /// file says sRGB all the same, so whoever exports for a user says export_profile_warning.
    /// Nothing for an image without a profile, with an sRGB one or with fewer than 3 channels.
    std::optional<ColourProfile> foreign_profile;
};

/// What to tell the user after an export of an image with this profile
/// (ExportResult::foreign_profile): plain English sentences that name the profile and the process
/// Convert to sRGB, or say why the profile cannot be converted. Empty for an sRGB profile.
[[nodiscard]] std::string export_profile_warning(const ColourProfile& profile);

/// Why the options cannot export the image, as a sentence; empty when they can. format is the
/// format the file will have.
[[nodiscard]] std::string export_problem(const Image& image, ExportFormat format,
                                         const ExportOptions& options);

/// The pixels an export writes before they become integers: the shown channels, with the
/// transfers applied (or data numbers scaled) and resampled, without metadata. scaling, if
/// given, receives what was done to data numbers. Throws std::invalid_argument for options that
/// export_problem refuses, ProcessCancelled when cancelled.
[[nodiscard]] Image export_pixels(const Image& image, const ExportOptions& options,
                                  const ExecutionContext& context = {},
                                  DataNumberScaling* scaling = nullptr);

/// Exports the image to the file. The file is written under a temporary name in the target
/// folder and renamed over the target at the end, so that a failed export leaves an existing
/// file untouched. Where its integers limited samples (ExportResult::limited), context hears it
/// once, as save_image says (starbench/image_io.h). Throws ImageIoError (starbench/image_io.h)
/// naming the file for an unknown extension, options that export_problem refuses, an empty image
/// and a failed write; ProcessCancelled when cancelled.
ExportResult export_image(const Image& image, const std::filesystem::path& path,
                          const ExportOptions& options = {}, const ExecutionContext& context = {});

/// The ICC profile a JPEG export embeds: sRGB, or grey with the sRGB tone curve (IEC 61966-2-1),
/// as the bytes of an ICC file of version 2.4.
[[nodiscard]] std::vector<std::byte> export_icc_profile(bool grey);

} // namespace starbench
