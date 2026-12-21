// SPDX-License-Identifier: GPL-3.0-or-later

#include "io/dng_mosaic.h"

#include "io/binary_file.h"
#include "io/format.h"
#include "io/lossless_jpeg.h"
#include "process/parallel.h"

#include <algorithm>
#include <memory>

namespace starbench::detail {

namespace {

constexpr std::uint32_t uncompressed = 1;
constexpr std::uint32_t jpeg = 7;

[[noreturn]] void damaged() { throw FormatError("the raw data are damaged or cut short"); }

/// The tiles or strips of a directory, from the left to the right and from the top to the bottom.
struct Blocks {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t across = 0;
    std::size_t count = 0;
};

Blocks blocks_of(const TiffDirectory& directory) {
    Blocks blocks;
    blocks.width = directory.tiled() ? directory.tile_width : directory.width;
    blocks.height = directory.tiled() ? directory.tile_height : directory.rows_per_strip;
    if (blocks.height == 0 || (!directory.tiled() && blocks.height > directory.height)) {
        blocks.height = directory.height;
    }
    if (blocks.width == 0 || blocks.height == 0 || blocks.width > 65535 || blocks.height > 65535) {
        damaged();
    }
    blocks.across = (directory.width + blocks.width - 1) / blocks.width;
    blocks.count = blocks.across * ((directory.height + blocks.height - 1) / blocks.height);
    return blocks;
}

/// The bytes of a block, at most `most`. Where the file does not tell the length, up to `most` or
/// the end of the file.
std::vector<std::byte> block_bytes(InputFile& file, const TiffDirectory& directory,
                                   std::size_t index, std::uint64_t most) {
    const std::uint64_t offset = directory.offsets[index];
    if (offset == 0 || offset >= file.size()) {
        damaged();
    }
    std::uint64_t length = std::min(most, file.size() - offset);
    if (index < directory.lengths.size() && directory.lengths[index] > 0) {
        if (directory.lengths[index] > file.size() - offset) {
            damaged();
        }
        length = std::min<std::uint64_t>(directory.lengths[index], most);
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(length));
    file.read_at(offset, bytes);
    return bytes;
}

/// More bytes than a block of compressed samples can take: a sample takes at most 16 bits for its
/// code and 16 for its difference, each byte can be followed by a zero, and the headers take less
/// than the last term.
std::uint64_t most_compressed_bytes(const Blocks& blocks) {
    return std::uint64_t{blocks.width} * blocks.height * 8 + (std::uint64_t{1} << 20U);
}

/// The part of the image a block covers.
struct Target {
    std::span<std::uint16_t> pixels;
    std::size_t pitch = 0;
    std::size_t top = 0;
    std::size_t left = 0;
    std::size_t rows = 0;
    std::size_t columns = 0;
};

void decode_jpeg(std::span<const std::byte> bytes, const Blocks& blocks, bool tiled,
                 bool long_differences, const Target& target, const ExecutionContext& context) {
    const LosslessJpeg image(bytes, long_differences);
    // The samples fill the rows of the tile one after the other, whatever the shape of the JPEG
    // image. Some writers do not fill up the tiles at the edges; then its rows must be those of
    // the tile, as their width could not be told otherwise.
    const std::uint64_t sample_count = std::uint64_t{image.row_samples()} * image.rows();
    std::size_t width = blocks.width;
    if (sample_count != std::uint64_t{width} * blocks.height &&
        (tiled || sample_count != std::uint64_t{width} * target.rows)) {
        width = image.row_samples();
        if ((width != target.columns && width != blocks.width) ||
            (image.rows() != target.rows && image.rows() != blocks.height)) {
            damaged();
        }
    }
    std::size_t y = 0;
    std::size_t x = 0;
    image.decode(context, [&](std::span<const std::uint16_t> samples) {
        while (!samples.empty()) {
            const std::size_t count = std::min(samples.size(), width - x);
            if (y < target.rows && x < target.columns) {
                const std::size_t kept = std::min(count, target.columns - x);
                std::copy_n(samples.begin(), kept,
                            target.pixels.begin() +
                                static_cast<std::ptrdiff_t>((target.top + y) * target.pitch +
                                                            target.left + x));
            }
            samples = samples.subspan(count);
            x += count;
            if (x == width) {
                x = 0;
                ++y;
            }
        }
    });
}

void unpack(std::span<const std::byte> bytes, unsigned bits, bool little_endian,
            std::size_t row_bytes, const Target& target, const ExecutionContext& context) {
    if (bytes.size() < row_bytes * target.rows) {
        damaged();
    }
    for (std::size_t y = 0; y < target.rows; ++y) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const auto row = bytes.subspan(y * row_bytes, row_bytes);
        const auto out =
            target.pixels.subspan((target.top + y) * target.pitch + target.left, target.columns);
        if (bits == 16) {
            for (std::size_t x = 0; x < out.size(); ++x) {
                const auto low = std::to_integer<unsigned>(row[2 * x + (little_endian ? 0 : 1)]);
                const auto high = std::to_integer<unsigned>(row[2 * x + (little_endian ? 1 : 0)]);
                out[x] = static_cast<std::uint16_t>(high << 8U | low);
            }
            continue;
        }
        // Other sizes are packed from the highest bit on whatever the byte order (DNG, section
        // "Compression").
        std::uint32_t held = 0;
        unsigned available = 0;
        std::size_t at = 0;
        for (std::uint16_t& value : out) {
            while (available < bits) {
                held = held << 8U | std::to_integer<std::uint32_t>(row[at++]);
                available += 8;
            }
            available -= bits;
            value = static_cast<std::uint16_t>((held >> available) & ((1U << bits) - 1U));
        }
    }
}

} // namespace

bool tiff_entry_needed(unsigned tag) noexcept {
    switch (tag) {
    case 256:
    case 257:
    case 258:
    case 259:
    case 262:
    case 273:
    case 277:
    case 278:
    case 279:
    case 322:
    case 323:
    case 324:
    case 325:
    case 33421:
    case 33422:
    case 50711:
    case 50712:
    case 50829:
    case 50974:
    case 50975:
    case 52547:
        return true;
    default:
        return false;
    }
}

void note_tiff_entry(TiffDirectory& directory, unsigned tag,
                     const std::vector<std::uint32_t>& values) {
    if (values.empty()) {
        return;
    }
    switch (tag) {
    case 256:
        directory.width = values.front();
        break;
    case 257:
        directory.height = values.front();
        break;
    case 258:
        directory.bits = values.front();
        break;
    case 259:
        directory.compression = values.front();
        break;
    case 262:
        directory.interpretation = values.front();
        break;
    case 277:
        directory.samples = values.front();
        break;
    case 278:
        directory.rows_per_strip = values.front();
        break;
    case 322:
        directory.tile_width = values.front();
        break;
    case 323:
        directory.tile_height = values.front();
        break;
    case 273:
    case 324:
        directory.offsets = values;
        break;
    case 279:
    case 325:
        directory.lengths = values;
        break;
    case 33421:
        directory.cfa_size = values;
        break;
    case 33422:
        directory.cfa = values;
        break;
    case 50711:
        directory.layout = values.front();
        break;
    case 50712:
        directory.curve = values;
        break;
    case 50974: // SubTileBlockSize
    case 50975: // RowInterleaveFactor
    case 52547: // ColumnInterleaveFactor
        if (std::any_of(values.begin(), values.end(), [](auto value) { return value != 1; })) {
            directory.raster_order = false;
        }
        break;
    case 50829:
        directory.active = values;
        break;
    default:
        break;
    }
}

bool dng_mosaic_readable(const TiffDirectory& directory) {
    return directory.samples == 1 &&
           (directory.compression == jpeg ||
            (directory.compression == uncompressed && directory.bits >= 8 && directory.bits <= 16));
}

std::vector<std::uint16_t> read_dng_mosaic(const DngPixels& pixels, unsigned max_raw_memory_mb,
                                           const ExecutionContext& context) {
    const TiffDirectory& directory = pixels.directory;
    const std::uint64_t count = std::uint64_t{directory.width} * directory.height;
    const std::uint64_t limit = std::uint64_t{max_raw_memory_mb} * 1024 * 1024;
    if (count > limit / sizeof(std::uint16_t)) {
        throw FormatError("the decoded raw image exceeds LibRaw's memory limit of " +
                          std::to_string(max_raw_memory_mb) + " MiB");
    }
    const Blocks blocks = blocks_of(directory);
    if (directory.offsets.size() < blocks.count) {
        damaged();
    }
    std::vector<std::uint16_t> result(static_cast<std::size_t>(count));
    // Each thread reads through a file of its own.
    std::vector<std::unique_ptr<InputFile>> files(parallel_slot_count(blocks.count, 1, context));
    parallel_for_slots(
        blocks.count, 1, context, [&](std::size_t slot, std::size_t begin, std::size_t end) {
            if (!files[slot]) {
                files[slot] = std::make_unique<InputFile>(pixels.path);
            }
            for (std::size_t i = begin; i < end; ++i) {
                Target target;
                target.pixels = result;
                target.pitch = directory.width;
                target.top = i / blocks.across * blocks.height;
                target.left = i % blocks.across * blocks.width;
                target.rows = std::min<std::size_t>(blocks.height, directory.height - target.top);
                target.columns = std::min<std::size_t>(blocks.width, directory.width - target.left);
                if (directory.compression == jpeg) {
                    decode_jpeg(
                        block_bytes(*files[slot], directory, i, most_compressed_bytes(blocks)),
                        blocks, directory.tiled(), pixels.long_differences, target, context);
                } else {
                    const std::size_t stride = (blocks.width * directory.bits + 7) / 8;
                    unpack(block_bytes(*files[slot], directory, i, stride * target.rows),
                           directory.bits, pixels.little_endian, stride, target, context);
                }
            }
        });
    return result;
}

DngFilters dng_filters(const TiffDirectory& directory, std::size_t row, std::size_t column) {
    DngFilters filters;
    if (directory.cfa_size.size() != 2 || directory.cfa.empty()) {
        return filters;
    }
    const std::size_t rows = directory.cfa_size[0];
    const std::size_t columns = directory.cfa_size[1];
    if (rows == 0 || columns == 0 || rows > 16 || columns > 16 ||
        rows * columns != directory.cfa.size()) {
        return filters;
    }
    // The pattern begins at the first pixel of the active area.
    const bool area = directory.active.size() == 4;
    const std::size_t top = area ? directory.active[0] % rows : 0;
    const std::size_t left = area ? directory.active[1] % columns : 0;
    filters.rows = rows;
    filters.columns = columns;
    for (std::size_t y = 0; y < rows; ++y) {
        for (std::size_t x = 0; x < columns; ++x) {
            filters.colours.push_back(directory.cfa[(row + y + rows - top) % rows * columns +
                                                    (column + x + columns - left) % columns]);
        }
    }
    return filters;
}

} // namespace starbench::detail
