// SPDX-License-Identifier: GPL-3.0-or-later

// TIFF reading and writing through libtiff (4.5.0 or newer).
//
// Sources: TIFF Revision 6.0 (Adobe Developers Association, 1992-06-03), the BigTIFF design
// description (AWare Systems), the ICC specification ICC.1 (embedding of profiles in TIFF, tag
// 34675) and libtiff's documentation. libtiff decodes the file structure, the compressions and the
// predictors, and swaps the byte order; this file decides which images are accepted and how their
// samples become an Image. Sections of TIFF 6.0 used:
//
//   2              image file header and directories (through libtiff); BigTIFF uses the same
//                  layout with 64-bit offsets
//   3, 4, 6        bilevel, greyscale and RGB images and their required fields
//   5, 16, 21, 23  palette, CMYK, YCbCr and CIE L*a*b* images: recognised and refused
//   8              BitsPerSample, Compression, ExtraSamples (extra components follow the colour
//                  components), Orientation, PhotometricInterpretation, PlanarConfiguration,
//                  ResolutionUnit, RowsPerStrip, SamplesPerPixel, StripByteCounts, StripOffsets,
//                  XResolution, YResolution
//   7, 8           strips: the recommended strip size of about 8 KB is a 1992 figure; the writer
//                  uses larger strips (see strip_target_bytes)
//   15             tiles: TileWidth, TileLength, TileOffsets, TileByteCounts; tiles at the right
//                  and bottom edges are padded to full size
//   19             SampleFormat; the value 4 ("undefined") is read as unsigned integers, as the
//                  section recommends
//
// A whole image is read by several threads (see TiffReading in tiff_format.h): uncompressed strips
// and tiles from their offsets in the file, compressed ones decoded by libtiff through a handle per
// thread. Only compressed strips or tiles too large for several to be held at once are read row by
// row (or tile by tile) through one handle on the calling thread.
//
// Rules shared with the other formats are in io/format.h and docs/architecture.md ("Images").

#include "io/tiff_format.h"

#include "io/binary_file.h"
#include "io/format.h"
#include "io/sample_conversion.h"
#include "process/parallel.h"

#include <tiffio.h>

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if !defined(TIFFLIB_AT_LEAST)
#error "TIFF support needs libtiff 4.5.0 or newer"
#elif !TIFFLIB_AT_LEAST(4, 5, 0)
#error "TIFF support needs libtiff 4.5.0 or newer"
#endif

namespace starbench::detail {

namespace {

// Strips written are about this large (whole rows, at least one row).
constexpr std::uint64_t strip_target_bytes = std::uint64_t{256} * 1024;

// A classic TIFF file addresses its content with 32-bit offsets, so it cannot exceed 4 GiB.
constexpr std::uint64_t classic_tiff_limit = std::numeric_limits<std::uint32_t>::max();

// Plausibility of compressed data: the decoded size of the strips or tiles may be at most this
// many times their stored size (plus decoded_size_slack, for tiny images). PackBits expands at
// most 64 times (128 bytes from 2), Deflate at most about 1032 times, LZW with codes of up to 12
// bits about 1400 times. Other compressions have no such small bound; they get a far larger one
// that still keeps a small file from declaring gigabytes of pixels.
constexpr std::uint64_t bounded_compression_ratio = 4096;
constexpr std::uint64_t other_compression_ratio = 65536;
constexpr std::uint64_t decoded_size_slack = std::uint64_t{1} << 20;

// libtiff's own allocations (directory arrays, buffers for compressed strips) may be at most this
// large plus four times the file size: everything libtiff legitimately allocates while reading
// comes from the file, and a classic TIFF stores strip offsets in 4 bytes that libtiff holds in 8.
constexpr std::uint64_t library_allocation_slack = std::uint64_t{64} << 20;

// Library messages kept per file; a damaged file can produce very many.
constexpr std::size_t max_kept_messages = 8;

// --- Library messages -------------------------------------------------------------------------

// Collects libtiff's errors and warnings for one file instead of printing them. libtiff calls the
// handlers registered with TIFFOpenOptions for this file only (per-handle handlers, libtiff 4.5.0
// and newer), so no global state is involved and several files can be read at the same time.
class LibraryMessages {
  public:
    explicit LibraryMessages(std::string file_name) : file_name_(std::move(file_name)) {}

    void add(TIFF* tif, bool error, const char* format, va_list arguments) noexcept {
        try {
            auto& list = error ? errors_ : warnings_;
            if (list.size() >= max_kept_messages) {
                return;
            }
            std::string text = clean(tif, format_message(format, arguments));
            if (!text.empty() && std::find(list.begin(), list.end(), text) == list.end()) {
                list.push_back(std::move(text));
            }
        } catch (...) {
            // Out of memory while recording a message: the message is lost, nothing else.
        }
    }

    [[nodiscard]] bool has_errors() const noexcept { return !errors_.empty(); }

    // Throws FormatError with what and the details libtiff gave, preferring errors to warnings.
    [[noreturn]] void fail(std::string_view what) const {
        std::string message(what);
        const auto& details = errors_.empty() ? warnings_ : errors_;
        for (std::size_t i = 0; i < details.size() && i < 3; ++i) {
            message += i == 0 ? ": " : "; ";
            message += details[i];
        }
        throw FormatError(message);
    }

    // Throws if libtiff reported an error, even if the call that caused it claimed success.
    void check(std::string_view what) const {
        if (has_errors()) {
            fail(what);
        }
    }

  private:
    static std::string format_message(const char* format, va_list arguments) {
        if (format == nullptr) {
            return {};
        }
        std::array<char, 1024> buffer{};
        const int length = std::vsnprintf(buffer.data(), buffer.size(), format, arguments);
        if (length < 0) {
            return {};
        }
        return std::string(buffer.data(),
                           std::min(static_cast<std::size_t>(length), buffer.size() - 1));
    }

    // libtiff often starts its messages with "<file name>: ". The caller adds the name to the
    // final error, so it is removed here, and so are other mentions of it unless the name is so
    // short that it could be part of ordinary words.
    std::string clean(TIFF* tif, std::string text) const {
        const std::array<std::string, 2> names{file_name_,
                                               tif != nullptr && TIFFFileName(tif) != nullptr
                                                   ? std::string(TIFFFileName(tif))
                                                   : std::string()};
        const auto erase_all = [&text](const std::string& pattern) {
            for (auto position = text.find(pattern); position != std::string::npos;
                 position = text.find(pattern, position)) {
                text.erase(position, pattern.size());
            }
        };
        for (const auto& name : names) {
            if (!name.empty()) {
                erase_all(name + ": ");
            }
            if (name.size() >= 4) {
                erase_all(name);
            }
        }
        const auto begin = text.find_first_not_of(" :");
        const auto end = text.find_last_not_of(" .\n");
        return begin == std::string::npos ? std::string() : text.substr(begin, end - begin + 1);
    }

    std::string file_name_;
    std::vector<std::string> errors_;
    std::vector<std::string> warnings_;
};

int on_library_error(TIFF* tif, void* user_data, const char* /*module*/, const char* format,
                     va_list arguments) {
    static_cast<LibraryMessages*>(user_data)->add(tif, true, format, arguments);
    return 1; // handled: libtiff does not call its global handlers, which print to stderr
}

int on_library_warning(TIFF* tif, void* user_data, const char* /*module*/, const char* format,
                       va_list arguments) {
    static_cast<LibraryMessages*>(user_data)->add(tif, false, format, arguments);
    return 1;
}

// --- Opening files ----------------------------------------------------------------------------

struct TiffCloser {
    void operator()(TIFF* tif) const noexcept { TIFFClose(tif); }
};
using TiffPointer = std::unique_ptr<TIFF, TiffCloser>;

struct OpenOptionsDeleter {
    void operator()(TIFFOpenOptions* options) const noexcept { TIFFOpenOptionsFree(options); }
};

// The name libtiff knows the file by, for removing it from messages. On Windows libtiff converts
// the wide-character name itself; the name is then taken from the TIFF handle.
std::string library_file_name(const std::filesystem::path& path) {
#ifdef _WIN32
    static_cast<void>(path);
    return {};
#else
    return path.string();
#endif
}

// Opens a file with libtiff. messages must outlive the returned handle. max_allocation limits
// libtiff's single allocations; 0 leaves libtiff's default.
TiffPointer open_tiff(const std::filesystem::path& path, const char* mode,
                      LibraryMessages& messages, std::uint64_t max_allocation) {
    const std::unique_ptr<TIFFOpenOptions, OpenOptionsDeleter> options(TIFFOpenOptionsAlloc());
    if (!options) {
        throw std::bad_alloc();
    }
    TIFFOpenOptionsSetErrorHandlerExtR(options.get(), &on_library_error, &messages);
    TIFFOpenOptionsSetWarningHandlerExtR(options.get(), &on_library_warning, &messages);
    if (max_allocation > 0) {
        const auto limit = static_cast<tmsize_t>(std::min<std::uint64_t>(
            max_allocation, static_cast<std::uint64_t>(std::numeric_limits<tmsize_t>::max())));
        TIFFOpenOptionsSetMaxSingleMemAlloc(options.get(), limit);
    }
#ifdef _WIN32
    // Wide-character open, so that file names outside the active code page work.
    TIFF* tif = TIFFOpenWExt(path.c_str(), mode, options.get());
#else
    TIFF* tif = TIFFOpenExt(path.c_str(), mode, options.get());
#endif
    if (tif == nullptr) {
        messages.fail(mode[0] == 'r' ? "cannot read the TIFF file" : "cannot create the file");
    }
    return TiffPointer(tif);
}

std::uint64_t checked_add(std::uint64_t a, std::uint64_t b) {
    if (b > std::numeric_limits<std::uint64_t>::max() - a) {
        throw FormatError("the file declares an image that is too large");
    }
    return a + b;
}

std::uint64_t checked_multiply(std::uint64_t a, std::uint64_t b) {
    if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) {
        throw FormatError("the file declares an image that is too large");
    }
    return a * b;
}

std::size_t to_size(std::uint64_t value) {
    if (value > std::numeric_limits<std::size_t>::max()) {
        throw FormatError("the image is too large for this system");
    }
    return static_cast<std::size_t>(value);
}

struct OpenedForReading {
    std::uint64_t file_size = 0;
    TiffPointer tif;
};

OpenedForReading open_for_reading(const std::filesystem::path& path, LibraryMessages& messages) {
    OpenedForReading opened;
    {
        // Reports a missing file or a directory as the other formats do, and gives the size.
        const InputFile file(path);
        opened.file_size = file.size();
    }
    const std::uint64_t max_allocation =
        checked_add(checked_multiply(opened.file_size, 4), library_allocation_slack);
    // "m": no memory mapping, so that a file cut short while it is read gives an error, not a
    // crash.
    opened.tif = open_tiff(path, "rm", messages, max_allocation);
    return opened;
}

// --- Image description ------------------------------------------------------------------------

enum class SampleKind { unsigned_integer, signed_integer, floating_point };

struct Layout {
    std::uint32_t stored_width = 0;
    std::uint32_t stored_height = 0;
    std::uint16_t bits = 0;
    std::uint16_t samples_per_pixel = 0;
    // The first colour_channels samples of a pixel are read; the remaining ones (ExtraSamples,
    // such as alpha) are ignored.
    std::uint16_t colour_channels = 0;
    std::uint16_t compression = COMPRESSION_NONE;
    // FillOrder (TIFF 6.0 section 8): 2 stores the bits of each byte in reverse order. libtiff
    // reverses them back; the reading from offsets in the file takes only files with 1.
    std::uint16_t fill_order = FILLORDER_MSB2LSB;
    std::uint16_t orientation = ORIENTATION_TOPLEFT;
    SampleKind kind = SampleKind::unsigned_integer;
    SampleFormat sample_format = SampleFormat::uint8;
    bool min_is_white = false;
    bool separate_planes = false; // PlanarConfiguration 2 with more than one sample
    bool tiled = false;
    std::uint32_t tile_width = 0;
    std::uint32_t tile_height = 0;
    std::uint32_t rows_per_strip = 0;
    // Size of the image as shown, after applying the orientation.
    std::size_t width = 0;
    std::size_t height = 0;

    [[nodiscard]] std::size_t bytes_per_sample() const noexcept { return bits / 8U; }
    // Samples per pixel within one strip or tile.
    [[nodiscard]] std::size_t samples_per_strile_pixel() const noexcept {
        return separate_planes ? 1 : samples_per_pixel;
    }
    // Bytes of one stored row of a strip, or of a tile (including the padding of edge tiles).
    [[nodiscard]] std::uint64_t strile_row_bytes() const noexcept {
        return std::uint64_t{tiled ? tile_width : stored_width} * samples_per_strile_pixel() *
               bytes_per_sample();
    }

    bool operator==(const Layout&) const = default;
};

std::string photometric_name(std::uint16_t photometric) {
    switch (photometric) {
    case PHOTOMETRIC_PALETTE:
        return "palette colour";
    case PHOTOMETRIC_MASK:
        return "transparency mask";
    case PHOTOMETRIC_SEPARATED:
        return "separated (CMYK)";
    case PHOTOMETRIC_YCBCR:
        return "YCbCr";
    case PHOTOMETRIC_CIELAB:
        return "CIE L*a*b*";
    case PHOTOMETRIC_ICCLAB:
        return "ICC L*a*b*";
    case PHOTOMETRIC_ITULAB:
        return "ITU L*a*b*";
    case PHOTOMETRIC_CFA:
        return "colour filter array";
    case PHOTOMETRIC_LOGL:
        return "LogL";
    case PHOTOMETRIC_LOGLUV:
        return "LogLuv";
    case 34892:
        return "linear raw";
    default:
        return "unknown";
    }
}

// "JPEG (7)" for compressions libtiff knows by name, "65000" otherwise.
std::string compression_name(std::uint16_t compression) {
    const TIFFCodec* codec = TIFFFindCODEC(compression);
    if (codec == nullptr || codec->name == nullptr) {
        return std::to_string(compression);
    }
    return std::string(codec->name) + " (" + std::to_string(compression) + ")";
}

std::string_view kind_name(SampleKind kind) {
    switch (kind) {
    case SampleKind::unsigned_integer:
        return "unsigned integer";
    case SampleKind::signed_integer:
        return "signed integer";
    case SampleKind::floating_point:
        return "floating-point";
    }
    return "unknown";
}

SampleFormat sample_format_of(SampleKind kind, std::uint16_t bits) {
    switch (kind) {
    case SampleKind::unsigned_integer:
        return bits == 8    ? SampleFormat::uint8
               : bits == 16 ? SampleFormat::uint16
               : bits == 32 ? SampleFormat::uint32
                            : SampleFormat::uint64;
    case SampleKind::signed_integer:
        return bits == 8    ? SampleFormat::int8
               : bits == 16 ? SampleFormat::int16
               : bits == 32 ? SampleFormat::int32
                            : SampleFormat::int64;
    case SampleKind::floating_point:
        return bits == 32 ? SampleFormat::float32 : SampleFormat::float64;
    }
    return SampleFormat::float32;
}

template <typename T> T defaulted_field(TIFF* tif, std::uint32_t tag, T fallback) {
    T value = fallback;
    if (TIFFGetFieldDefaulted(tif, tag, &value) == 0) {
        return fallback;
    }
    return value;
}

Layout describe_layout(TIFF* tif) {
    Layout layout;
    if (TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &layout.stored_width) == 0 ||
        TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &layout.stored_height) == 0) {
        throw FormatError("the image width or height is missing");
    }
    if (layout.stored_width == 0 || layout.stored_height == 0) {
        throw FormatError("the image has no pixels (width or height is 0)");
    }
    const auto depth = defaulted_field<std::uint32_t>(tif, TIFFTAG_IMAGEDEPTH, 1);
    if (depth > 1) {
        throw FormatError("three-dimensional images (ImageDepth " + std::to_string(depth) +
                          ") are not supported");
    }

    std::uint16_t photometric = 0;
    if (TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photometric) == 0) {
        throw FormatError("the PhotometricInterpretation tag is missing");
    }
    switch (photometric) {
    case PHOTOMETRIC_MINISWHITE:
        layout.min_is_white = true;
        layout.colour_channels = 1;
        break;
    case PHOTOMETRIC_MINISBLACK:
        layout.colour_channels = 1;
        break;
    case PHOTOMETRIC_RGB:
        layout.colour_channels = 3;
        break;
    default:
        throw FormatError("the photometric interpretation " + photometric_name(photometric) + " (" +
                          std::to_string(photometric) +
                          ") is not supported; only greyscale (MinIsBlack, MinIsWhite) and RGB "
                          "images are");
    }

    layout.bits = defaulted_field<std::uint16_t>(tif, TIFFTAG_BITSPERSAMPLE, 1);
    const auto sample_format =
        defaulted_field<std::uint16_t>(tif, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT);
    switch (sample_format) {
    case SAMPLEFORMAT_UINT:
    case SAMPLEFORMAT_VOID: // TIFF 6.0 section 19: treat as unsigned integers
        layout.kind = SampleKind::unsigned_integer;
        break;
    case SAMPLEFORMAT_INT:
        layout.kind = SampleKind::signed_integer;
        break;
    case SAMPLEFORMAT_IEEEFP:
        layout.kind = SampleKind::floating_point;
        break;
    case SAMPLEFORMAT_COMPLEXINT:
    case SAMPLEFORMAT_COMPLEXIEEEFP:
        throw FormatError("complex-valued samples (SampleFormat " + std::to_string(sample_format) +
                          ") are not supported");
    default:
        throw FormatError("unknown SampleFormat value " + std::to_string(sample_format));
    }
    const bool valid_bits =
        layout.kind == SampleKind::floating_point
            ? layout.bits == 32 || layout.bits == 64
            : layout.bits == 8 || layout.bits == 16 || layout.bits == 32 || layout.bits == 64;
    if (!valid_bits) {
        throw FormatError(std::to_string(layout.bits) + "-bit " +
                          std::string(kind_name(layout.kind)) +
                          " samples are not supported; supported are 8, 16, 32 and 64-bit "
                          "integers and 32 and 64-bit floating point");
    }
    layout.sample_format = sample_format_of(layout.kind, layout.bits);
    if (layout.min_is_white && layout.kind == SampleKind::signed_integer) {
        throw FormatError("MinIsWhite images with signed integer samples are not supported");
    }

    layout.samples_per_pixel = defaulted_field<std::uint16_t>(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    if (layout.samples_per_pixel < layout.colour_channels) {
        throw FormatError("the image has " + std::to_string(layout.samples_per_pixel) +
                          " samples per pixel, too few for its photometric interpretation");
    }

    const auto planar =
        defaulted_field<std::uint16_t>(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    if (planar != PLANARCONFIG_CONTIG && planar != PLANARCONFIG_SEPARATE) {
        throw FormatError("invalid PlanarConfiguration value " + std::to_string(planar));
    }
    layout.separate_planes = planar == PLANARCONFIG_SEPARATE && layout.samples_per_pixel > 1;

    layout.orientation =
        defaulted_field<std::uint16_t>(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    if (layout.orientation < ORIENTATION_TOPLEFT || layout.orientation > ORIENTATION_LEFTBOT) {
        throw FormatError("invalid Orientation value " + std::to_string(layout.orientation));
    }
    // Orientations 5 to 8 store columns as rows (TIFF 6.0 section 8, Orientation).
    const bool transposed = layout.orientation >= ORIENTATION_LEFTTOP;
    layout.width = transposed ? layout.stored_height : layout.stored_width;
    layout.height = transposed ? layout.stored_width : layout.stored_height;

    layout.tiled = TIFFIsTiled(tif) != 0;
    if (layout.tiled) {
        if (TIFFGetField(tif, TIFFTAG_TILEWIDTH, &layout.tile_width) == 0 ||
            TIFFGetField(tif, TIFFTAG_TILELENGTH, &layout.tile_height) == 0 ||
            layout.tile_width == 0 || layout.tile_height == 0) {
            throw FormatError("invalid tile size");
        }
    } else {
        layout.rows_per_strip = defaulted_field<std::uint32_t>(
            tif, TIFFTAG_ROWSPERSTRIP, std::numeric_limits<std::uint32_t>::max());
        if (layout.rows_per_strip == 0) {
            throw FormatError("invalid RowsPerStrip value 0");
        }
        layout.rows_per_strip = std::min(layout.rows_per_strip, layout.stored_height);
    }

    layout.fill_order = defaulted_field<std::uint16_t>(tif, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);
    layout.compression = defaulted_field<std::uint16_t>(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    if (TIFFIsCODECConfigured(layout.compression) == 0) {
        const bool known = TIFFFindCODEC(layout.compression) != nullptr;
        throw FormatError(std::string(known ? "the compression " : "the unknown compression ") +
                          compression_name(layout.compression) + " is not supported by this build");
    }
    return layout;
}

std::uint64_t compression_ratio_limit(std::uint16_t compression) {
    switch (compression) {
    case COMPRESSION_PACKBITS:
    case COMPRESSION_LZW:
    case COMPRESSION_ADOBE_DEFLATE:
    case COMPRESSION_DEFLATE:
        return bounded_compression_ratio;
    default:
        return other_compression_ratio;
    }
}

// Checks, before anything is allocated for the pixels, that the strips or tiles that will be read
// lie within the file and that their decoded size is plausible for their stored size: exactly for
// uncompressed data, within a maximum compression ratio otherwise.
void check_stored_data(TIFF* tif, const Layout& layout, std::uint64_t file_size,
                       const LibraryMessages& messages) {
    const char* const unit = layout.tiled ? "tile" : "strip";
    std::uint64_t per_plane = 0;
    if (layout.tiled) {
        const std::uint64_t across =
            (std::uint64_t{layout.stored_width} + layout.tile_width - 1) / layout.tile_width;
        const std::uint64_t down =
            (std::uint64_t{layout.stored_height} + layout.tile_height - 1) / layout.tile_height;
        per_plane = across * down;
    } else {
        per_plane = (std::uint64_t{layout.stored_height} + layout.rows_per_strip - 1) /
                    layout.rows_per_strip;
    }
    const std::uint64_t planes = layout.separate_planes ? layout.samples_per_pixel : 1;
    const std::uint64_t planes_read = layout.separate_planes ? layout.colour_channels : 1;
    if (checked_multiply(per_plane, planes) > std::numeric_limits<std::uint32_t>::max()) {
        throw FormatError(std::string("too many ") + unit + "s");
    }
    const std::uint64_t tile_size = layout.tiled ? TIFFTileSize64(tif) : 0;

    std::uint64_t decoded = 0;
    std::uint64_t stored = 0;
    for (std::uint64_t plane = 0; plane < planes_read; ++plane) {
        for (std::uint64_t i = 0; i < per_plane; ++i) {
            const auto strile = static_cast<std::uint32_t>(plane * per_plane + i);
            int error = 0;
            const std::uint64_t offset = TIFFGetStrileOffsetWithErr(tif, strile, &error);
            const std::uint64_t byte_count =
                error == 0 ? TIFFGetStrileByteCountWithErr(tif, strile, &error) : 0;
            if (error != 0) {
                messages.fail(std::string("cannot read the ") + unit + " table");
            }
            std::uint64_t expected = tile_size;
            if (!layout.tiled) {
                const auto first_row = i * layout.rows_per_strip;
                const auto rows = static_cast<std::uint32_t>(std::min<std::uint64_t>(
                    layout.rows_per_strip, layout.stored_height - first_row));
                expected = TIFFVStripSize64(tif, rows);
            }
            if (expected == 0) {
                messages.fail("the file declares an image that is too large");
            }
            if (offset > file_size || byte_count > file_size - offset) {
                throw FormatError("the file is truncated or damaged: " + std::string(unit) + " " +
                                  std::to_string(strile) + " extends beyond the end of the file");
            }
            if (layout.compression == COMPRESSION_NONE && byte_count < expected) {
                throw FormatError("the file is truncated or damaged: " + std::string(unit) + " " +
                                  std::to_string(strile) + " holds " + std::to_string(byte_count) +
                                  " bytes instead of " + std::to_string(expected));
            }
            decoded = checked_add(decoded, expected);
            stored = checked_add(stored, byte_count);
        }
    }
    messages.check(std::string("cannot read the ") + unit + " table");
    if (layout.compression != COMPRESSION_NONE) {
        // Strips or tiles that overlap cannot hold more than the whole file.
        stored = std::min(stored, file_size);
        const std::uint64_t limit =
            checked_add(checked_multiply(stored, compression_ratio_limit(layout.compression)),
                        decoded_size_slack);
        if (decoded > limit) {
            throw FormatError("the file is damaged: it declares " + std::to_string(decoded) +
                              " bytes of pixel data in only " + std::to_string(stored) +
                              " bytes of compressed data");
        }
    }
}

std::vector<std::byte> read_icc_profile(TIFF* tif) {
    std::uint32_t size = 0;
    void* data = nullptr;
    if (TIFFGetField(tif, TIFFTAG_ICCPROFILE, &size, &data) == 0 || data == nullptr || size == 0) {
        return {};
    }
    const auto* bytes = static_cast<const std::byte*>(data);
    return std::vector<std::byte>(bytes, bytes + size);
}

// --- Sample conversion ------------------------------------------------------------------------

// Where the samples of a stored row land in a plane of the image (TIFF 6.0 section 8,
// Orientation): index(x, y) is the position of stored column x of stored row y, and consecutive
// samples of a stored row are step() apart.
class Placement {
  public:
    explicit Placement(const Layout& layout)
        : width_(static_cast<std::ptrdiff_t>(layout.width)),
          last_x_(static_cast<std::ptrdiff_t>(layout.stored_width) - 1),
          last_y_(static_cast<std::ptrdiff_t>(layout.stored_height) - 1),
          orientation_(layout.orientation) {}

    [[nodiscard]] std::ptrdiff_t index(std::ptrdiff_t x, std::ptrdiff_t y) const noexcept {
        std::ptrdiff_t column = x;
        std::ptrdiff_t row = y;
        switch (orientation_) {
        case ORIENTATION_TOPRIGHT: // row 0 at the top, column 0 at the right
            column = last_x_ - x;
            break;
        case ORIENTATION_BOTRIGHT: // row 0 at the bottom, column 0 at the right
            column = last_x_ - x;
            row = last_y_ - y;
            break;
        case ORIENTATION_BOTLEFT: // row 0 at the bottom, column 0 at the left
            row = last_y_ - y;
            break;
        case ORIENTATION_LEFTTOP: // row 0 at the left, column 0 at the top
            column = y;
            row = x;
            break;
        case ORIENTATION_RIGHTTOP: // row 0 at the right, column 0 at the top
            column = last_y_ - y;
            row = x;
            break;
        case ORIENTATION_RIGHTBOT: // row 0 at the right, column 0 at the bottom
            column = last_y_ - y;
            row = last_x_ - x;
            break;
        case ORIENTATION_LEFTBOT: // row 0 at the left, column 0 at the bottom
            column = y;
            row = last_x_ - x;
            break;
        default: // ORIENTATION_TOPLEFT
            break;
        }
        return row * width_ + column;
    }

    [[nodiscard]] std::ptrdiff_t step() const noexcept { return index(1, 0) - index(0, 0); }

  private:
    std::ptrdiff_t width_;
    std::ptrdiff_t last_x_;
    std::ptrdiff_t last_y_;
    std::uint16_t orientation_;
};

template <typename T> float decode_unsigned(T value, bool invert) noexcept {
    // MinIsWhite: 0 is white (TIFF 6.0 section 3), so the value is inverted.
    const T stored = invert ? static_cast<T>(std::numeric_limits<T>::max() - value) : value;
    if constexpr (sizeof(T) <= 4) {
        return normalize<T>(stored);
    } else {
        return static_cast<float>(static_cast<double>(stored) / full_scale<T>);
    }
}

// Signed integers are divided by the full range of the type, as FITS data are
// (docs/architecture.md, "Images"), and can give values from about -0.5 to 0.5.
template <typename T> float decode_signed(T value) noexcept {
    return static_cast<float>(static_cast<double>(value) / full_scale<std::make_unsigned_t<T>>);
}

// Floating-point samples are taken as stored. MinIsWhite inverts them within the nominal range
// 0 to 1.
template <typename T> float decode_floating(T value, bool invert) noexcept {
    return static_cast<float>(invert ? T{1} - value : value);
}

template <typename T, typename Decode>
void decode_run(const std::byte* source, std::size_t source_stride, float* plane,
                std::ptrdiff_t start, std::ptrdiff_t step, std::size_t count, Decode decode) {
    std::ptrdiff_t index = start;
    for (std::size_t i = 0; i < count; ++i) {
        T value{};
        std::memcpy(&value, source + i * source_stride, sizeof(T));
        plane[index] = decode(value);
        index += step;
    }
}

// Converts count samples, source_stride bytes apart, in the byte order of this machine (libtiff
// has swapped them), into plane[start], plane[start + step], ...
void decode_samples(const Layout& layout, const std::byte* source, std::size_t source_stride,
                    float* plane, std::ptrdiff_t start, std::ptrdiff_t step, std::size_t count) {
    const bool invert = layout.min_is_white;
    const auto run = [&](auto type_tag, auto decode) {
        using T = typename decltype(type_tag)::type;
        decode_run<T>(source, source_stride, plane, start, step, count, decode);
    };
    switch (layout.sample_format) {
    case SampleFormat::uint8:
        run(std::type_identity<std::uint8_t>{},
            [invert](std::uint8_t v) { return decode_unsigned(v, invert); });
        break;
    case SampleFormat::uint16:
        run(std::type_identity<std::uint16_t>{},
            [invert](std::uint16_t v) { return decode_unsigned(v, invert); });
        break;
    case SampleFormat::uint32:
        run(std::type_identity<std::uint32_t>{},
            [invert](std::uint32_t v) { return decode_unsigned(v, invert); });
        break;
    case SampleFormat::uint64:
        run(std::type_identity<std::uint64_t>{},
            [invert](std::uint64_t v) { return decode_unsigned(v, invert); });
        break;
    case SampleFormat::int8:
        run(std::type_identity<std::int8_t>{}, [](std::int8_t v) { return decode_signed(v); });
        break;
    case SampleFormat::int16:
        run(std::type_identity<std::int16_t>{}, [](std::int16_t v) { return decode_signed(v); });
        break;
    case SampleFormat::int32:
        run(std::type_identity<std::int32_t>{}, [](std::int32_t v) { return decode_signed(v); });
        break;
    case SampleFormat::int64:
        run(std::type_identity<std::int64_t>{}, [](std::int64_t v) { return decode_signed(v); });
        break;
    case SampleFormat::float32:
        run(std::type_identity<float>{}, [invert](float v) { return decode_floating(v, invert); });
        break;
    case SampleFormat::float64:
        run(std::type_identity<double>{},
            [invert](double v) { return decode_floating(v, invert); });
        break;
    }
}

// Converts the colour samples of one stored row segment of `count` pixels starting at stored
// pixel (x, y). source points to the first sample of that pixel in a strip or tile of `plane`
// (the sample index for separate planes; ignored otherwise).
void place_segment(const Layout& layout, const Placement& placement, Image& image,
                   const std::byte* source, std::uint16_t plane, std::uint32_t x, std::uint32_t y,
                   std::size_t count) {
    const std::size_t bytes = layout.bytes_per_sample();
    const std::ptrdiff_t start =
        placement.index(static_cast<std::ptrdiff_t>(x), static_cast<std::ptrdiff_t>(y));
    if (layout.separate_planes) {
        decode_samples(layout, source, bytes, image.plane(plane).data(), start, placement.step(),
                       count);
        return;
    }
    const std::size_t pixel_bytes = layout.samples_per_pixel * bytes;
    for (std::uint16_t channel = 0; channel < layout.colour_channels; ++channel) {
        decode_samples(layout, source + channel * bytes, pixel_bytes, image.plane(channel).data(),
                       start, placement.step(), count);
    }
}

// --- Reading pixels ---------------------------------------------------------------------------

// Strips are read one row at a time, so that a strip holding the whole image needs no buffer of
// that size. Compressed strips are decoded sequentially within each plane, as libtiff requires.
void read_strips(TIFF* tif, const Layout& layout, Image& image, const LibraryMessages& messages,
                 const ExecutionContext& progress) {
    const std::uint64_t row_bytes =
        checked_multiply(std::uint64_t{layout.stored_width},
                         layout.samples_per_strile_pixel() * layout.bytes_per_sample());
    const std::uint64_t scanline_size = TIFFScanlineSize64(tif);
    if (scanline_size < row_bytes) {
        messages.fail("inconsistent row size");
    }
    std::vector<std::byte> row(to_size(scanline_size));
    const Placement placement(layout);
    const std::uint16_t passes = layout.separate_planes ? layout.colour_channels : 1;
    const double rows = static_cast<double>(passes) * static_cast<double>(layout.stored_height);
    for (std::uint16_t plane = 0; plane < passes; ++plane) {
        for (std::uint32_t y = 0; y < layout.stored_height; ++y) {
            if (progress.cancel_requested()) {
                throw ProcessCancelled();
            }
            if (TIFFReadScanline(tif, row.data(), y, plane) < 0) {
                messages.fail("cannot read row " + std::to_string(y));
            }
            messages.check("cannot read row " + std::to_string(y));
            place_segment(layout, placement, image, row.data(), plane, 0, y, layout.stored_width);
            if (y % 64 == 63) {
                progress.report_progress(
                    (static_cast<double>(plane) * layout.stored_height + y + 1) / rows);
            }
        }
    }
}

void read_tiles(TIFF* tif, const Layout& layout, Image& image, const LibraryMessages& messages,
                const ExecutionContext& progress) {
    const std::uint64_t tile_row_bytes =
        checked_multiply(std::uint64_t{layout.tile_width},
                         layout.samples_per_strile_pixel() * layout.bytes_per_sample());
    const std::uint64_t tile_size = TIFFTileSize64(tif);
    if (tile_size < checked_multiply(tile_row_bytes, layout.tile_height)) {
        messages.fail("inconsistent tile size");
    }
    std::vector<std::byte> tile(to_size(tile_size));
    const Placement placement(layout);
    const std::uint16_t passes = layout.separate_planes ? layout.colour_channels : 1;
    const double all_rows = static_cast<double>(passes) * static_cast<double>(layout.stored_height);
    for (std::uint16_t plane = 0; plane < passes; ++plane) {
        for (std::uint64_t top = 0; top < layout.stored_height; top += layout.tile_height) {
            if (progress.cancel_requested()) {
                throw ProcessCancelled();
            }
            progress.report_progress(
                (static_cast<double>(plane) * layout.stored_height + static_cast<double>(top)) /
                all_rows);
            for (std::uint64_t left = 0; left < layout.stored_width; left += layout.tile_width) {
                const auto x = static_cast<std::uint32_t>(left);
                const auto y = static_cast<std::uint32_t>(top);
                const std::uint32_t index = TIFFComputeTile(tif, x, y, 0, plane);
                const tmsize_t read = TIFFReadEncodedTile(tif, index, tile.data(),
                                                          static_cast<tmsize_t>(tile.size()));
                if (read < 0 || static_cast<std::uint64_t>(read) != tile.size()) {
                    messages.fail("cannot read tile " + std::to_string(index));
                }
                messages.check("cannot read tile " + std::to_string(index));
                const auto rows = static_cast<std::uint32_t>(
                    std::min<std::uint64_t>(layout.tile_height, layout.stored_height - top));
                const auto columns = static_cast<std::size_t>(
                    std::min<std::uint64_t>(layout.tile_width, layout.stored_width - left));
                for (std::uint32_t r = 0; r < rows; ++r) {
                    place_segment(layout, placement, image,
                                  tile.data() + static_cast<std::size_t>(r * tile_row_bytes), plane,
                                  x, y + r, columns);
                }
            }
        }
    }
}

// --- Reading pixels with several threads ------------------------------------------------------

// What one thread reads or decodes at a time, in bytes of stored samples.
constexpr std::uint64_t load_block_bytes = std::uint64_t{4} << 20;

// The strips or tiles that the threads decode at once take together at most this fraction of the
// memory of the image (or load_block_bytes, for small images), so that decoding a large image
// does not need as much memory again.
constexpr std::uint64_t decoded_share_of_image = 8;

// The strips or tiles holding colour samples: all of them for contiguous samples, those of the
// first colour_channels planes for separate planes. Their indices run from 0 to count, plane after
// plane, as in the file (TIFF 6.0 sections 8 and 15).
struct Striles {
    std::uint64_t per_plane = 0;
    std::uint64_t across = 0; // tiles in a row of tiles
    std::uint64_t count = 0;
};

Striles striles_of(const Layout& layout) {
    Striles striles;
    if (layout.tiled) {
        striles.across =
            (std::uint64_t{layout.stored_width} + layout.tile_width - 1) / layout.tile_width;
        const std::uint64_t down =
            (std::uint64_t{layout.stored_height} + layout.tile_height - 1) / layout.tile_height;
        striles.per_plane = striles.across * down;
    } else {
        striles.per_plane = (std::uint64_t{layout.stored_height} + layout.rows_per_strip - 1) /
                            layout.rows_per_strip;
    }
    striles.count = striles.per_plane * (layout.separate_planes ? layout.colour_channels : 1U);
    return striles;
}

// The stored pixels a strip or tile holds: `rows` rows of `columns` pixels from stored pixel
// (left, top), of sample plane `plane` for separate planes.
struct Region {
    std::uint16_t plane = 0;
    std::uint32_t left = 0;
    std::uint32_t top = 0;
    std::uint32_t rows = 0;
    std::size_t columns = 0;
};

Region region_of(const Layout& layout, const Striles& striles, std::uint64_t index) {
    Region region;
    region.plane = static_cast<std::uint16_t>(index / striles.per_plane);
    const std::uint64_t within = index % striles.per_plane;
    std::uint64_t top = 0;
    std::uint64_t left = 0;
    std::uint64_t rows = layout.rows_per_strip;
    std::uint64_t columns = layout.stored_width;
    if (layout.tiled) {
        top = within / striles.across * layout.tile_height;
        left = within % striles.across * layout.tile_width;
        rows = layout.tile_height;
        columns = std::min<std::uint64_t>(layout.tile_width, layout.stored_width - left);
    } else {
        top = within * layout.rows_per_strip;
    }
    region.left = static_cast<std::uint32_t>(left);
    region.top = static_cast<std::uint32_t>(top);
    region.rows = static_cast<std::uint32_t>(std::min(rows, layout.stored_height - top));
    region.columns = static_cast<std::size_t>(columns);
    return region;
}

// Converts `rows` stored rows of a region, from its row first_row on, that lie row_bytes apart
// in data.
void place_rows(const Layout& layout, const Placement& placement, Image& image,
                const std::byte* data, std::uint64_t row_bytes, const Region& region,
                std::uint32_t first_row, std::uint32_t rows) {
    for (std::uint32_t r = 0; r < rows; ++r) {
        place_segment(layout, placement, image, data + static_cast<std::size_t>(r * row_bytes),
                      region.plane, region.left, region.top + first_row + r, region.columns);
    }
}

template <typename U> void swap_bytes_of(std::span<std::byte> data) {
    for (std::size_t i = 0; i + sizeof(U) <= data.size(); i += sizeof(U)) {
        U value{};
        std::memcpy(&value, data.data() + i, sizeof(U));
        U swapped = 0;
        for (std::size_t b = 0; b < sizeof(U); ++b) {
            swapped = static_cast<U>((static_cast<std::uint64_t>(swapped) << 8U) | (value & 0xFFU));
            value = static_cast<U>(value >> 8U);
        }
        std::memcpy(data.data() + i, &swapped, sizeof(U));
    }
}

// Brings samples of the given size stored in the other byte order into that of this computer.
void swap_sample_bytes(std::span<std::byte> data, std::size_t sample_bytes) {
    switch (sample_bytes) {
    case 2:
        swap_bytes_of<std::uint16_t>(data);
        break;
    case 4:
        swap_bytes_of<std::uint32_t>(data);
        break;
    case 8:
        swap_bytes_of<std::uint64_t>(data);
        break;
    default:
        break;
    }
}

// Uncompressed strips or tiles, read from their offsets in the file by several threads at once,
// each through a file of its own, a few MiB of rows at a time. Rows of a strip or tile lie one
// after the other, strile_row_bytes apart (TIFF 6.0 sections 7 and 15), so a strip holding the
// whole image is read in parts. Samples are swapped to the byte order of this computer where the
// file has the other one, and converted as libtiff's rows are. Rows of 32-bit floating point
// samples in the byte order of this computer that are rows of a plane of the image as well
// (one sample per pixel in the strip, Orientation 1, MinIsBlack) are read straight into the image.
void read_from_offsets(const std::filesystem::path& path, std::uint64_t file_size, TIFF* tif,
                       const Layout& layout, Image& image, const LibraryMessages& messages,
                       const ExecutionContext& progress) {
    const Striles striles = striles_of(layout);
    std::vector<std::uint64_t> offsets(to_size(striles.count));
    for (std::uint64_t index = 0; index < striles.count; ++index) {
        int error = 0;
        offsets[index] = TIFFGetStrileOffsetWithErr(tif, static_cast<std::uint32_t>(index), &error);
        if (error != 0) {
            messages.fail(std::string("cannot read the ") + (layout.tiled ? "tile" : "strip") +
                          " table");
        }
    }
    const bool swapped = TIFFIsByteSwapped(tif) != 0;
    const bool straight = !layout.tiled && layout.sample_format == SampleFormat::float32 &&
                          !swapped && !layout.min_is_white &&
                          layout.samples_per_strile_pixel() == 1 &&
                          layout.orientation == ORIENTATION_TOPLEFT;

    // The work is split into parts of a strip or tile of at most rows_per_part rows each; part p
    // of strip or tile i has the index i * parts_per_strile + p (parts beyond the last row of a
    // shorter strip or tile are empty).
    const std::uint64_t row_bytes = layout.strile_row_bytes();
    const std::uint64_t strile_rows = layout.tiled ? layout.tile_height : layout.rows_per_strip;
    const std::uint64_t rows_per_part =
        std::min(strile_rows, std::max<std::uint64_t>(1, load_block_bytes / row_bytes));
    const std::uint64_t parts_per_strile = (strile_rows + rows_per_part - 1) / rows_per_part;
    const std::uint64_t part_bytes = rows_per_part * row_bytes;
    const auto parts_per_block =
        static_cast<std::size_t>(std::max<std::uint64_t>(1, load_block_bytes / part_bytes));
    const Placement placement(layout);

    ExecutionContext context;
    context.thread_limit = reading_threads();
    context.progress = progress.progress;
    context.cancel = progress.cancel;
    parallel_for(to_size(checked_multiply(striles.count, parts_per_strile)), parts_per_block,
                 context, [&](std::size_t begin, std::size_t end) {
                     InputFile file(path);
                     if (file.size() != file_size) {
                         throw FormatError("the file changed while it was being read");
                     }
                     std::vector<std::byte> buffer;
                     for (std::size_t part = begin; part < end; ++part) {
                         const std::uint64_t index = part / parts_per_strile;
                         const Region region = region_of(layout, striles, index);
                         const std::uint64_t first = part % parts_per_strile * rows_per_part;
                         if (first >= region.rows) {
                             continue;
                         }
                         const auto rows = static_cast<std::uint32_t>(
                             std::min<std::uint64_t>(rows_per_part, region.rows - first));
                         const std::uint64_t offset = offsets[index] + first * row_bytes;
                         if (straight) {
                             const auto target = image.plane(region.plane)
                                                     .subspan((region.top + first) * layout.width,
                                                              rows * layout.width);
                             file.read_at(offset, std::as_writable_bytes(target));
                             continue;
                         }
                         buffer.resize(to_size(part_bytes));
                         const auto bytes =
                             std::span<std::byte>(buffer).first(to_size(rows * row_bytes));
                         file.read_at(offset, bytes);
                         if (swapped) {
                             swap_sample_bytes(bytes, layout.bytes_per_sample());
                         }
                         place_rows(layout, placement, image, bytes.data(), row_bytes, region,
                                    static_cast<std::uint32_t>(first), rows);
                     }
                 });
}

// Strips or tiles decoded by libtiff, several at once: each thread opens the file with a handle
// of its own (a libtiff handle must not be used by two threads) and decodes whole strips or tiles,
// which libtiff allows in any order. A strip or tile is held decoded until it is converted, so
// that at most `threads` of them are held at once.
void decode_in_parallel(const std::filesystem::path& path, std::uint64_t file_size,
                        const Layout& layout, std::uint64_t strile_size, unsigned threads,
                        Image& image, const ExecutionContext& progress) {
    const Striles striles = striles_of(layout);
    const std::uint64_t row_bytes = layout.strile_row_bytes();
    const auto striles_per_block =
        static_cast<std::size_t>(std::max<std::uint64_t>(1, load_block_bytes / strile_size));
    const Placement placement(layout);
    const char* const unit = layout.tiled ? "tile" : "strip";

    ExecutionContext context;
    context.thread_limit = threads;
    context.progress = progress.progress;
    context.cancel = progress.cancel;
    parallel_for(to_size(striles.count), striles_per_block, context,
                 [&](std::size_t begin, std::size_t end) {
                     LibraryMessages messages(library_file_name(path));
                     const OpenedForReading opened = open_for_reading(path, messages);
                     TIFF* const tif = opened.tif.get();
                     if (opened.file_size != file_size || describe_layout(tif) != layout) {
                         throw FormatError("the file changed while it was being read");
                     }
                     messages.check("cannot read the TIFF directory");
                     std::vector<std::byte> buffer(to_size(strile_size));
                     for (std::size_t index = begin; index < end; ++index) {
                         const Region region = region_of(layout, striles, index);
                         const std::uint64_t expected =
                             layout.tiled ? strile_size : TIFFVStripSize64(tif, region.rows);
                         if (expected == 0 || expected > buffer.size()) {
                             messages.fail(std::string("inconsistent ") + unit + " size");
                         }
                         const auto strile = static_cast<std::uint32_t>(index);
                         const auto size = static_cast<tmsize_t>(expected);
                         const tmsize_t read =
                             layout.tiled ? TIFFReadEncodedTile(tif, strile, buffer.data(), size)
                                          : TIFFReadEncodedStrip(tif, strile, buffer.data(), size);
                         const std::string what =
                             std::string("cannot read ") + unit + " " + std::to_string(strile);
                         if (read != size) {
                             messages.fail(what);
                         }
                         messages.check(what);
                         place_rows(layout, placement, image, buffer.data(), row_bytes, region, 0,
                                    region.rows);
                     }
                 });
}

// How many threads decode at once so that the strips or tiles they hold stay within their share
// of the image's memory; 0 if not even one fits.
unsigned decoding_threads(const Layout& layout, std::uint64_t strile_size) {
    const std::uint64_t image_bytes = checked_multiply(
        checked_multiply(layout.width, layout.height), layout.colour_channels * sizeof(float));
    const std::uint64_t budget = std::max(image_bytes / decoded_share_of_image, load_block_bytes);
    return static_cast<unsigned>(std::min<std::uint64_t>(
        reading_threads(), budget / std::max<std::uint64_t>(1, strile_size)));
}

TiffReading default_reading(const Layout& layout, unsigned threads) {
    if (layout.compression == COMPRESSION_NONE && layout.fill_order == FILLORDER_MSB2LSB) {
        return TiffReading::from_offsets;
    }
    return threads > 0 ? TiffReading::decoded_in_parallel : TiffReading::sequential;
}

// The size of the largest strip or tile, decoded.
std::uint64_t strile_size_of(TIFF* tif, const Layout& layout) {
    return layout.tiled ? TIFFTileSize64(tif) : TIFFStripSize64(tif);
}

// --- Writing ----------------------------------------------------------------------------------

struct StoredFormat {
    std::uint16_t bits = 0;
    std::uint16_t sample_format = SAMPLEFORMAT_UINT;
};

StoredFormat stored_format_for(SampleFormat format) {
    switch (format) {
    case SampleFormat::uint8:
        return {8, SAMPLEFORMAT_UINT};
    case SampleFormat::uint16:
        return {16, SAMPLEFORMAT_UINT};
    case SampleFormat::uint32:
        return {32, SAMPLEFORMAT_UINT};
    case SampleFormat::float32:
        return {32, SAMPLEFORMAT_IEEEFP};
    default:
        throw FormatError("TIFF files cannot be written with samples as " +
                          std::string(sample_format_name(format)));
    }
}

template <typename T, typename Encode>
void encode_rows(const Image& image, std::size_t first_row, std::size_t rows, std::byte* target,
                 Encode encode) {
    const std::size_t width = image.width();
    const std::size_t channels = image.channels();
    for (std::size_t channel = 0; channel < channels; ++channel) {
        const auto plane = image.plane(channel).subspan(first_row * width, rows * width);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const T value = encode(plane[i]);
            std::memcpy(target + (i * channels + channel) * sizeof(T), &value, sizeof(T));
        }
    }
}

/// Converts the rows for the file, counting in limited the samples an integer format limits.
void encode_strip(const Image& image, SampleFormat format, std::size_t first_row, std::size_t rows,
                  std::byte* target, SampleRangeCount& limited) {
    switch (format) {
    case SampleFormat::uint8:
        encode_rows<std::uint8_t>(image, first_row, rows, target, [&limited](float v) {
            return quantize_counted<std::uint8_t>(v, limited);
        });
        break;
    case SampleFormat::uint16:
        encode_rows<std::uint16_t>(image, first_row, rows, target, [&limited](float v) {
            return quantize_counted<std::uint16_t>(v, limited);
        });
        break;
    case SampleFormat::uint32:
        encode_rows<std::uint32_t>(image, first_row, rows, target, [&limited](float v) {
            return quantize_counted<std::uint32_t>(v, limited);
        });
        break;
    default:
        encode_rows<float>(image, first_row, rows, target, [](float v) { return v; });
        break;
    }
}

template <typename... Values>
void set_field(TIFF* tif, const LibraryMessages& messages, std::uint32_t tag, Values... values) {
    if (TIFFSetField(tif, tag, values...) == 0) {
        messages.fail("cannot set TIFF tag " + std::to_string(tag));
    }
}

} // namespace

// --- Format functions -------------------------------------------------------------------------

ImageFileInfo inspect_tiff(const std::filesystem::path& path) {
    LibraryMessages messages(library_file_name(path));
    const OpenedForReading opened = open_for_reading(path, messages);
    TIFF* const tif = opened.tif.get();
    // Errors libtiff reported while reading the directory are raised after describe_layout, so
    // that content this reader does not support is named as such first.
    const Layout layout = describe_layout(tif);
    messages.check("cannot read the TIFF directory");
    check_stored_data(tif, layout, opened.file_size, messages);

    ImageFileInfo info;
    info.format = FileFormat::tiff;
    info.width = layout.width;
    info.height = layout.height;
    info.channels = layout.colour_channels;
    info.sample_format = layout.sample_format;
    // TIFF has no header keywords; the ICC profile is the only metadata kept.
    info.metadata.icc_profile = read_icc_profile(tif);
    messages.check("cannot read the TIFF directory");
    // The further pages, by their directories alone. A page marked as a reduced copy
    // (NewSubfileType, TIFF 6.0 section 8) is no image of its own. libtiff ends the walk at a
    // directory it cannot read and at a loop; the image read above is good all the same.
    constexpr std::size_t most_pages = 65535;
    std::size_t previews = 0;
    for (std::size_t page = 1; page < most_pages && TIFFReadDirectory(tif) != 0; ++page) {
        const auto kind = defaulted_field<std::uint32_t>(tif, TIFFTAG_SUBFILETYPE, 0);
        if ((kind & FILETYPE_REDUCEDIMAGE) != 0) {
            ++previews;
        } else {
            ++info.image_count;
        }
    }
    const auto left_out = [&info](LeftOutKind kind, std::size_t count) {
        if (count > 0) {
            info.left_out.push_back({kind, count});
        }
    };
    left_out(LeftOutKind::images, info.image_count - 1);
    left_out(LeftOutKind::previews, previews);
    left_out(LeftOutKind::channels, layout.samples_per_pixel - layout.colour_channels);
    return info;
}

namespace {

// Reads the image in the given way, or in the way chosen for the file if there is none.
Image read_tiff_in(const std::filesystem::path& path, std::optional<TiffReading> reading,
                   const ExecutionContext& progress) {
    LibraryMessages messages(library_file_name(path));
    const OpenedForReading opened = open_for_reading(path, messages);
    TIFF* const tif = opened.tif.get();
    // Errors libtiff reported while reading the directory are raised after describe_layout, so
    // that content this reader does not support is named as such first.
    const Layout layout = describe_layout(tif);
    messages.check("cannot read the TIFF directory");
    check_stored_data(tif, layout, opened.file_size, messages);

    const std::uint64_t strile_size = strile_size_of(tif, layout);
    const unsigned threads = decoding_threads(layout, strile_size);
    const TiffReading chosen = default_reading(layout, threads);
    if (reading == TiffReading::from_offsets && chosen != TiffReading::from_offsets) {
        throw std::invalid_argument("the TIFF file is not read from offsets");
    }

    std::vector<std::byte> icc_profile = read_icc_profile(tif);
    // Every stored pixel lands on one pixel of the image, so every sample is written.
    Image image = Image::uninitialized(layout.width, layout.height, layout.colour_channels);
    switch (reading.value_or(chosen)) {
    case TiffReading::from_offsets:
        read_from_offsets(path, opened.file_size, tif, layout, image, messages, progress);
        break;
    case TiffReading::decoded_in_parallel:
        decode_in_parallel(path, opened.file_size, layout, strile_size, std::max(threads, 1U),
                           image, progress);
        break;
    case TiffReading::sequential:
        if (layout.tiled) {
            read_tiles(tif, layout, image, messages, progress);
        } else {
            read_strips(tif, layout, image, messages, progress);
        }
        break;
    }
    image.metadata().icc_profile = std::move(icc_profile);
    return image;
}

} // namespace

// The row order is given by the Orientation tag, so options.default_row_order (for files that do
// not record it) does not apply.
Image read_tiff(const std::filesystem::path& path, const LoadOptions& /*options*/,
                const ExecutionContext& context) {
    return read_tiff_in(path, std::nullopt, context);
}

TiffReading tiff_reading(const std::filesystem::path& path) {
    LibraryMessages messages(library_file_name(path));
    const OpenedForReading opened = open_for_reading(path, messages);
    TIFF* const tif = opened.tif.get();
    const Layout layout = describe_layout(tif);
    messages.check("cannot read the TIFF directory");
    check_stored_data(tif, layout, opened.file_size, messages);
    return default_reading(layout, decoding_threads(layout, strile_size_of(tif, layout)));
}

Image read_tiff_as(const std::filesystem::path& path, TiffReading reading) {
    return read_tiff_in(path, reading, {});
}

namespace {

// Rows of uncompressed strips stored top down, read from their offsets: row y of plane p lies in
// strip p * strips_per_plane + y / RowsPerStrip, (y % RowsPerStrip) rows of strile_row_bytes
// after its start (TIFF 6.0 sections 7 and 8).
class TiffRows final : public RowAccess {
  public:
    TiffRows(std::filesystem::path path, std::uint64_t file_size, const Layout& layout,
             std::vector<std::uint64_t> offsets, bool swapped)
        : path_(std::move(path)), file_size_(file_size), layout_(layout),
          offsets_(std::move(offsets)), swapped_(swapped) {}

    void read(std::size_t first_row, std::size_t row_count, std::span<float> out) const override {
        InputFile file(path_);
        if (file.size() != file_size_) {
            throw FormatError("the file changed while it was being read");
        }
        const std::uint64_t row_bytes = layout_.strile_row_bytes();
        const std::uint64_t per_plane =
            (std::uint64_t{layout_.stored_height} + layout_.rows_per_strip - 1) /
            layout_.rows_per_strip;
        const std::size_t bytes = layout_.bytes_per_sample();
        const std::size_t width = layout_.width;
        std::vector<std::byte> row(to_size(row_bytes));
        const std::uint16_t passes = layout_.separate_planes ? layout_.colour_channels : 1;
        for (std::uint16_t plane = 0; plane < passes; ++plane) {
            for (std::size_t r = 0; r < row_count; ++r) {
                const std::uint64_t y = first_row + r;
                const std::uint64_t strip = plane * per_plane + y / layout_.rows_per_strip;
                file.read_at(offsets_[to_size(strip)] + y % layout_.rows_per_strip * row_bytes,
                             row);
                if (swapped_) {
                    swap_sample_bytes(row, bytes);
                }
                if (layout_.separate_planes) {
                    decode_samples(layout_, row.data(), bytes,
                                   out.data() + (plane * row_count + r) * width, 0, 1, width);
                    continue;
                }
                const std::size_t pixel_bytes = layout_.samples_per_pixel * bytes;
                for (std::uint16_t channel = 0; channel < layout_.colour_channels; ++channel) {
                    decode_samples(layout_, row.data() + channel * bytes, pixel_bytes,
                                   out.data() + (channel * row_count + r) * width, 0, 1, width);
                }
            }
        }
    }

  private:
    std::filesystem::path path_;
    std::uint64_t file_size_;
    Layout layout_;
    std::vector<std::uint64_t> offsets_;
    bool swapped_;
};

} // namespace

std::unique_ptr<RowAccess> open_tiff_rows(const std::filesystem::path& path) {
    LibraryMessages messages(library_file_name(path));
    const OpenedForReading opened = open_for_reading(path, messages);
    TIFF* const tif = opened.tif.get();
    const Layout layout = describe_layout(tif);
    messages.check("cannot read the TIFF directory");
    check_stored_data(tif, layout, opened.file_size, messages);
    if (layout.tiled || layout.compression != COMPRESSION_NONE ||
        layout.fill_order != FILLORDER_MSB2LSB || layout.orientation != ORIENTATION_TOPLEFT ||
        layout.rows_per_strip == 0) {
        return nullptr;
    }
    const Striles striles = striles_of(layout);
    std::vector<std::uint64_t> offsets(to_size(striles.count));
    for (std::uint64_t index = 0; index < striles.count; ++index) {
        int error = 0;
        offsets[to_size(index)] =
            TIFFGetStrileOffsetWithErr(tif, static_cast<std::uint32_t>(index), &error);
        if (error != 0) {
            messages.fail("cannot read the strip table");
        }
    }
    return std::make_unique<TiffRows>(path, opened.file_size, layout, std::move(offsets),
                                      TIFFIsByteSwapped(tif) != 0);
}

// Writes one image: contiguous samples (PlanarConfiguration 1), MinIsBlack for one channel and RGB
// for three, uncompressed strips, Orientation 1 (top-left). Header keywords have no place in TIFF
// and are not written; the ICC profile is. Images with 2 or more than 3 channels are refused rather
// than written with ExtraSamples, because the reader ignores extra samples and the channels would
// be lost without notice.
SampleRangeCount write_tiff(const Image& image, const std::filesystem::path& path,
                            const SaveOptions& options, const ExecutionContext& context) {
    const std::size_t channels = image.channels();
    if (channels != 1 && channels != 3) {
        throw FormatError("TIFF files hold greyscale (1 channel) or RGB (3 channels) images; this "
                          "image has " +
                          std::to_string(channels) + " channels");
    }
    if (image.width() > std::numeric_limits<std::uint32_t>::max() ||
        image.height() > std::numeric_limits<std::uint32_t>::max()) {
        throw FormatError("the image is too large for a TIFF file");
    }
    const auto& icc_profile = image.metadata().icc_profile;
    if (icc_profile.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw FormatError("the ICC profile is too large for a TIFF file");
    }
    const StoredFormat stored = stored_format_for(options.sample_format);
    const std::size_t bytes_per_sample = stored.bits / 8U;

    // The image is in memory, so these sizes cannot overflow.
    const std::uint64_t row_bytes = std::uint64_t{image.width()} * channels * bytes_per_sample;
    const std::uint64_t rows_per_strip =
        std::clamp<std::uint64_t>(strip_target_bytes / row_bytes, 1, image.height());
    const std::uint64_t strips = (image.height() + rows_per_strip - 1) / rows_per_strip;
    const std::uint64_t data_bytes = row_bytes * image.height();
    // Header, directory, strip tables and ICC profile, generously.
    const std::uint64_t other_bytes = icc_profile.size() + strips * 16 + 65536;
    const bool big_tiff = data_bytes + other_bytes > classic_tiff_limit;

    LibraryMessages messages(library_file_name(path));
    TiffPointer handle = open_tiff(path, big_tiff ? "w8" : "w", messages, 0);
    TIFF* const tif = handle.get();

    set_field(tif, messages, TIFFTAG_IMAGEWIDTH, static_cast<std::uint32_t>(image.width()));
    set_field(tif, messages, TIFFTAG_IMAGELENGTH, static_cast<std::uint32_t>(image.height()));
    set_field(tif, messages, TIFFTAG_SAMPLESPERPIXEL, static_cast<int>(channels));
    set_field(tif, messages, TIFFTAG_BITSPERSAMPLE, static_cast<int>(stored.bits));
    set_field(tif, messages, TIFFTAG_SAMPLEFORMAT, static_cast<int>(stored.sample_format));
    set_field(tif, messages, TIFFTAG_PHOTOMETRIC,
              channels == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB);
    set_field(tif, messages, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    set_field(tif, messages, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    set_field(tif, messages, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    set_field(tif, messages, TIFFTAG_ROWSPERSTRIP, static_cast<std::uint32_t>(rows_per_strip));
    // Required by TIFF 6.0 (sections 3, 4 and 6). An image has no physical size: square pixels,
    // no unit.
    set_field(tif, messages, TIFFTAG_RESOLUTIONUNIT, RESUNIT_NONE);
    set_field(tif, messages, TIFFTAG_XRESOLUTION, 1.0);
    set_field(tif, messages, TIFFTAG_YRESOLUTION, 1.0);
    if (!icc_profile.empty()) {
        set_field(tif, messages, TIFFTAG_ICCPROFILE, static_cast<std::uint32_t>(icc_profile.size()),
                  icc_profile.data());
    }

    std::vector<std::byte> buffer(static_cast<std::size_t>(rows_per_strip * row_bytes));
    SampleRangeCount limited;
    for (std::uint64_t strip = 0; strip < strips; ++strip) {
        const std::uint64_t first_row = strip * rows_per_strip;
        const std::uint64_t rows =
            std::min<std::uint64_t>(rows_per_strip, image.height() - first_row);
        encode_strip(image, options.sample_format, static_cast<std::size_t>(first_row),
                     static_cast<std::size_t>(rows), buffer.data(), limited);
        const auto size = static_cast<tmsize_t>(rows * row_bytes);
        if (TIFFWriteEncodedStrip(tif, static_cast<std::uint32_t>(strip), buffer.data(), size) !=
            size) {
            messages.fail("cannot write the image data");
        }
        messages.check("cannot write the image data");
        context.report_progress(static_cast<double>(first_row + rows) /
                                static_cast<double>(image.height()));
    }
    if (TIFFFlush(tif) == 0) {
        messages.fail("cannot write the TIFF directory");
    }
    handle.reset(); // TIFFClose
    messages.check("cannot finish the file");
    return limited;
}

} // namespace starbench::detail
