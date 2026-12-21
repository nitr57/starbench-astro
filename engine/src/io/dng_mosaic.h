// SPDX-License-Identifier: GPL-3.0-or-later

// The mosaic of DNG files (DNG Specification 1.7, TIFF 6.0). Internal; used by raw_format.cpp.
//
// LibRaw opens a DNG file and tells what it holds. Its decoders, however, leave the pixels of a
// damaged tile undefined without an error, put the samples of lossless JPEG tiles with several
// components in wrong places where the image is as wide as that many tiles, and read uncompressed
// strips as if they followed each other in the file. The pixels of such files are therefore
// decoded here, each tile or strip checked to be whole.

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace starbench::detail {

/// What a TIFF directory says of its image: the values of the entries named.
struct TiffDirectory {
    std::uint32_t width = 0;             // 256, ImageWidth
    std::uint32_t height = 0;            // 257, ImageLength
    std::uint32_t bits = 0;              // 258, BitsPerSample (the first)
    std::uint32_t compression = 1;       // 259
    std::uint32_t interpretation = 0;    // 262, PhotometricInterpretation
    std::uint32_t samples = 1;           // 277, SamplesPerPixel
    std::uint32_t rows_per_strip = 0;    // 278
    std::uint32_t tile_width = 0;        // 322
    std::uint32_t tile_height = 0;       // 323, TileLength
    std::uint64_t offsets_at = 0;        // Position of the TileOffsets array
    std::vector<std::uint32_t> offsets;  // 273, StripOffsets, or 324, TileOffsets
    std::vector<std::uint32_t> lengths;  // 279, StripByteCounts, or 325, TileByteCounts
    std::vector<std::uint32_t> cfa_size; // 33421, CFARepeatPatternDim: rows, columns
    std::vector<std::uint32_t> cfa;      // 33422, CFAPattern
    std::uint32_t layout = 1;            // 50711, CFALayout
    std::vector<std::uint32_t> curve;    // 50712, LinearizationTable
    bool raster_order = true;            // 50974, 50975 and 52547
    std::vector<std::uint32_t> active;   // 50829, ActiveArea: top, left, bottom, right

    [[nodiscard]] bool tiled() const noexcept { return tile_width > 0 && tile_height > 0; }
};

/// Takes the value of an entry that TiffDirectory holds; every other tag is left out.
void note_tiff_entry(TiffDirectory& directory, unsigned tag,
                     const std::vector<std::uint32_t>& values);

/// Whether note_tiff_entry takes the tag.
[[nodiscard]] bool tiff_entry_needed(unsigned tag) noexcept;

struct DngPixels {
    std::filesystem::path path;
    TiffDirectory directory;
    /// Whether the file holds numbers with the least byte first.
    bool little_endian = true;
    /// DNG version 1.0 (LosslessJpeg).
    bool long_differences = false;
};

/// One sample per pixel, uncompressed or in lossless JPEG data.
[[nodiscard]] bool dng_mosaic_readable(const TiffDirectory& directory);

/// The numbers of all pixels of the sensor, row by row, as the file holds them. Throws FormatError
/// unless each tile or strip is whole and the sensor fits in LibRaw's memory limit.
[[nodiscard]] std::vector<std::uint16_t> read_dng_mosaic(const DngPixels& pixels,
                                                         unsigned max_raw_memory_mb,
                                                         const ExecutionContext& context);

/// The colours of the filters, as their numbers in the CFAPattern entry, row by row for a
/// pattern of `rows` rows, from a pixel of the sensor on; empty where the directory gives none.
struct DngFilters {
    std::size_t rows = 0;
    std::size_t columns = 0;
    std::vector<std::uint32_t> colours;
};
[[nodiscard]] DngFilters dng_filters(const TiffDirectory& directory, std::size_t row,
                                     std::size_t column);

} // namespace starbench::detail
