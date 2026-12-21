// SPDX-License-Identifier: GPL-3.0-or-later

// Raw files of a camera for the tests: DNG files built byte by byte from the DNG Specification
// 1.4, TIFF 6.0, section 2, and ITU-T Recommendation T.81, annex H. They hold made-up samples of a
// made-up camera.

#pragma once

#include "test_support.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::test {

/// How lossless_jpeg compresses.
struct JpegOptions {
    /// The components the samples of a row are dealt to in turn.
    std::uint32_t components = 2;
    unsigned predictor = 1;
    /// The rows between restart markers; 0 for none.
    std::uint32_t restart_rows = 0;
};

/// Samples of 16 bits as lossless JPEG data, rows of width samples.
inline std::string lossless_jpeg(const std::vector<std::uint16_t>& samples, std::uint32_t width,
                                 const JpegOptions& options = {}) {
    const std::uint32_t components = options.components;
    const auto height = static_cast<std::uint32_t>(samples.size() / width);
    const std::uint32_t columns = width / components;
    std::string out;
    const auto bytes = [&](std::initializer_list<std::uint32_t> values) {
        for (const std::uint32_t value : values) {
            out.push_back(static_cast<char>(value & 0xFFU));
        }
    };
    const auto word = [&](std::uint32_t value) { bytes({value >> 8U, value}); };
    bytes({0xFF, 0xD8});
    // A code for each category from 0 to 16: 14 of 4 bits and one each of 5, 6 and 10 bits, the
    // last longer than those a decoder looks up at once.
    bytes({0xFF, 0xC4});
    word(2 + 1 + 16 + 17);
    bytes({0, 0, 0, 0, 14, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0});
    const auto code_of = [](std::uint32_t category) -> std::pair<std::uint32_t, unsigned> {
        if (category < 14) {
            return {category, 4};
        }
        // 14 codes of 4 bits end at 1110; those of 5, 6 and 10 bits follow.
        return category == 14   ? std::pair{0b11100U, 5U}
               : category == 15 ? std::pair{0b111010U, 6U}
                                : std::pair{0b1110110000U, 10U};
    };
    for (std::uint32_t category = 0; category <= 16; ++category) {
        bytes({category});
    }
    if (options.restart_rows > 0) {
        bytes({0xFF, 0xDD});
        word(4);
        word(options.restart_rows * columns);
    }
    bytes({0xFF, 0xC3});
    word(8 + 3 * components);
    bytes({16});
    word(height);
    word(columns);
    bytes({components});
    for (std::uint32_t c = 0; c < components; ++c) {
        bytes({c, 0x11, 0});
    }
    bytes({0xFF, 0xDA});
    word(6 + 2 * components);
    bytes({components});
    for (std::uint32_t c = 0; c < components; ++c) {
        bytes({c, 0});
    }
    bytes({options.predictor, 0, 0});

    std::uint64_t held = 0;
    unsigned count = 0;
    const auto flush = [&] {
        while (count >= 8) {
            const auto byte = static_cast<std::uint32_t>(held >> (count - 8)) & 0xFFU;
            bytes({byte});
            if (byte == 0xFF) {
                bytes({0});
            }
            count -= 8;
        }
        held &= (std::uint64_t{1} << count) - 1;
    };
    const auto put = [&](std::uint32_t value, unsigned length) {
        held = held << length | value;
        count += length;
        flush();
    };
    const auto pad = [&] {
        if (count > 0) {
            put((1U << (8 - count)) - 1U, 8 - count);
        }
    };
    for (std::uint32_t y = 0; y < height; ++y) {
        const bool first = y == 0 || (options.restart_rows > 0 && y % options.restart_rows == 0);
        if (first && y > 0) {
            pad();
            bytes({0xFF, 0xD0 + (y / options.restart_rows - 1) % 8});
        }
        const auto at = [&](std::uint32_t row, std::uint32_t x) {
            return static_cast<int>(samples[std::size_t{row} * width + x]);
        };
        for (std::uint32_t x = 0; x < width; ++x) {
            int predicted = 0;
            if (x < components) {
                predicted = first ? 32768 : at(y - 1, x);
            } else if (first) {
                predicted = at(y, x - components);
            } else {
                const int left = at(y, x - components);
                const int up = at(y - 1, x);
                const int diagonal = at(y - 1, x - components);
                const std::array<int, 8> predictions{0,
                                                     left,
                                                     up,
                                                     diagonal,
                                                     left + up - diagonal,
                                                     left + ((up - diagonal) >> 1),
                                                     up + ((left - diagonal) >> 1),
                                                     (left + up) >> 1};
                predicted = predictions[options.predictor];
            }
            // The difference modulo 2^16, from -32767 to 32768.
            int difference = (at(y, x) - predicted) & 0xFFFF;
            if (difference > 32768) {
                difference -= 65536;
            }
            std::uint32_t category = 0;
            while ((std::abs(difference) >> category) != 0) {
                ++category;
            }
            const auto [code, length] = code_of(category);
            put(code, length);
            if (category > 0 && category < 16) {
                put(static_cast<std::uint32_t>(difference > 0 ? difference
                                                              : difference + (1 << category) - 1),
                    category);
            }
        }
    }
    pad();
    bytes({0xFF, 0xD9});
    return out;
}

/// What the raw file holds. The defaults are a 14-bit camera with a Bayer pattern.
struct RawFile {
    std::uint32_t width = 80;
    std::uint32_t height = 64;
    /// The visible area: its first row and column and the ones after its last.
    std::uint32_t top = 2;
    std::uint32_t left = 4;
    std::uint32_t bottom = 61;
    std::uint32_t right = 78;
    /// The colours of the filters from the first pixel of the visible area on, row by row; empty
    /// for a sensor without filters (a linear DNG of one channel).
    std::string pattern = "RGGB";
    std::uint16_t pattern_rows = 2;
    std::uint16_t pattern_columns = 2;
    /// 1, or 3 for an image that is already developed (a linear DNG).
    std::uint16_t channels = 1;
    std::string make = "Teststar";
    std::string model = "Mosaic 14";
    /// Exposure in seconds, as a fraction.
    std::uint32_t exposure = 120;
    std::uint32_t exposure_divisor = 1;
    std::uint16_t iso = 1600;
    /// The f-number times ten and the focal length in mm; 0 for a telescope.
    std::uint32_t f_number_tenths = 28;
    std::uint32_t focal_length = 135;
    /// Exif date and time of the camera's clock and its offset from UTC; empty for none.
    std::string taken = "2026:12:19 23:17:47";
    std::string offset = "+01:00";
    std::uint16_t orientation = 1;
    /// Added to every sample.
    std::uint16_t level = 2048;
    std::uint16_t white = 16383;
    /// Above 0: tiles of this size in lossless JPEG data, instead of one uncompressed strip.
    std::uint32_t tile_width = 0;
    std::uint32_t tile_height = 0;
    JpegOptions jpeg;
    std::uint32_t jpeg_row_samples = 0;
    bool pad_tiles = true;
    bool omit_compression = false;
    bool dng = true;
    /// Panasonic RawFormat, for a file with an RW2 header.
    std::uint16_t rw2_format = 0;
    std::uint16_t bits = 16;
    std::vector<std::uint16_t> curve;
    std::vector<std::pair<std::uint16_t, std::vector<std::uint32_t>>> extra_tags;
    /// Above 0: uncompressed strips of so many rows with so many other bytes between them.
    std::uint32_t rows_per_strip = 0;
    std::uint32_t strip_gap = 0;
    /// The number of the compression (tag 259) instead of that of the pixels written; 0 for that.
    std::uint16_t compression = 0;
    /// Exif DateTimeDigitized and TIFF DateTime; empty for none.
    std::string digitized;
    std::string changed;
    /// The samples of the sensor, row by row, instead of the made-up ones.
    std::vector<std::uint16_t> samples;
    /// The exposures of the file; each adds this to the samples of the one before.
    std::uint32_t images = 1;
    static constexpr std::uint16_t image_step = 500;
};

/// The sample of the sensor at a row and column of an image, below 2^14.
inline std::uint16_t raw_sample(const RawFile& raw, std::uint32_t row, std::uint32_t column,
                                std::uint32_t image = 0) {
    if (!raw.samples.empty()) {
        return raw.samples[std::size_t{row} * raw.width + column];
    }
    return static_cast<std::uint16_t>(raw.level + (row * 131 + column * 17) % 9000 +
                                      image * RawFile::image_step);
}

/// The file as it is read: the visible area of a Bayer sensor begins at an even row and column of
/// the sensor, one later than the file says if that is odd, and its pattern with it.
inline RawFile as_read(RawFile raw) {
    if (raw.pattern.size() != 4) {
        return raw;
    }
    if (raw.top % 2 != 0) {
        ++raw.top;
        raw.pattern = raw.pattern.substr(2) + raw.pattern.substr(0, 2);
    }
    if (raw.left % 2 != 0) {
        ++raw.left;
        std::swap(raw.pattern[0], raw.pattern[1]);
        std::swap(raw.pattern[2], raw.pattern[3]);
    }
    return raw;
}

/// The bytes of the DNG file.
inline std::string raw_bytes(const RawFile& first, const std::vector<RawFile>& following = {}) {
    const auto put = [](std::string& out, std::uint32_t value, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) {
            out.push_back(static_cast<char>((value >> (8 * i)) & 0xFFU));
        }
    };
    struct Entry {
        std::uint16_t tag;
        std::uint16_t type;
        std::uint32_t count;
        std::string value;
    };
    const auto shorts = [&](std::uint16_t tag, const std::vector<std::uint16_t>& values) {
        Entry entry{tag, 3, static_cast<std::uint32_t>(values.size()), {}};
        for (const std::uint16_t value : values) {
            put(entry.value, value, 2);
        }
        return entry;
    };
    const auto longs = [&](std::uint16_t tag, const std::vector<std::uint32_t>& values) {
        Entry entry{tag, 4, static_cast<std::uint32_t>(values.size()), {}};
        for (const std::uint32_t value : values) {
            put(entry.value, value, 4);
        }
        return entry;
    };
    const auto rationals = [&](std::uint16_t tag, std::uint16_t type,
                               const std::vector<std::pair<std::uint32_t, std::uint32_t>>& values) {
        Entry entry{tag, type, static_cast<std::uint32_t>(values.size()), {}};
        for (const auto& [numerator, denominator] : values) {
            put(entry.value, numerator, 4);
            put(entry.value, denominator, 4);
        }
        return entry;
    };
    const auto text = [](std::uint16_t tag, const std::string& value) {
        return Entry{tag, 2, static_cast<std::uint32_t>(value.size() + 1), value + '\0'};
    };
    const auto bytes = [](std::uint16_t tag, const std::string& value) {
        return Entry{tag, 1, static_cast<std::uint32_t>(value.size()), value};
    };
    // A directory at an offset: its entries in the order of their tags, then the values that do
    // not fit into them.
    const auto directory = [&](std::vector<Entry> entries, std::size_t at) {
        std::sort(entries.begin(), entries.end(),
                  [](const Entry& a, const Entry& b) { return a.tag < b.tag; });
        std::string out;
        std::string values;
        const std::size_t values_at = at + 2 + entries.size() * 12 + 4;
        put(out, static_cast<std::uint32_t>(entries.size()), 2);
        for (Entry& entry : entries) {
            put(out, entry.tag, 2);
            put(out, entry.type, 2);
            put(out, entry.count, 4);
            if (entry.value.size() <= 4) {
                entry.value.resize(4, '\0');
                out += entry.value;
                continue;
            }
            put(out, static_cast<std::uint32_t>(values_at + values.size()), 4);
            values += entry.value;
            if (values.size() % 2 != 0) {
                values.push_back('\0');
            }
        }
        put(out, 0, 4);
        return out + values;
    };

    std::vector<Entry> exif;
    exif.push_back(rationals(33434, 5, {{first.exposure, first.exposure_divisor}}));
    exif.push_back(shorts(34855, {first.iso}));
    if (first.f_number_tenths > 0) {
        exif.push_back(rationals(33437, 5, {{first.f_number_tenths, 10}}));
    }
    if (first.focal_length > 0) {
        exif.push_back(rationals(37386, 5, {{first.focal_length, 1}}));
    }
    if (!first.taken.empty()) {
        exif.push_back(text(36867, first.taken));
    }
    if (!first.digitized.empty()) {
        exif.push_back(text(36868, first.digitized));
    }
    if (!first.offset.empty()) {
        exif.push_back(text(36881, first.offset));
    }

    // The pixels of an image: its blocks, tiles or strips.
    const auto blocks_of = [&](const RawFile& raw, std::uint32_t image) {
        std::vector<std::string> blocks;
        if (raw.tile_width > 0) {
            for (std::uint32_t top = 0; top < raw.height; top += raw.tile_height) {
                for (std::uint32_t left = 0; left < raw.width; left += raw.tile_width) {
                    std::vector<std::uint16_t> samples;
                    for (std::uint32_t row = top; row < top + raw.tile_height; ++row) {
                        for (std::uint32_t column = left; column < left + raw.tile_width;
                             ++column) {
                            if (!raw.pad_tiles && (row >= raw.height || column >= raw.width)) {
                                continue;
                            }
                            // Tiles at the edge are filled up.
                            samples.push_back(raw_sample(raw, std::min(row, raw.height - 1),
                                                         std::min(column, raw.width - 1), image));
                        }
                    }
                    if (raw.compression == 1) {
                        std::string block;
                        for (auto sample : samples) {
                            put(block, sample, 2);
                        }
                        blocks.push_back(std::move(block));
                    } else {
                        const auto width = raw.pad_tiles
                                               ? raw.tile_width
                                               : std::min(raw.tile_width, raw.width - left);
                        blocks.push_back(lossless_jpeg(
                            samples, raw.jpeg_row_samples > 0 ? raw.jpeg_row_samples : width,
                            raw.jpeg));
                    }
                }
            }
            return blocks;
        }
        const std::uint32_t rows = raw.rows_per_strip > 0 ? raw.rows_per_strip : raw.height;
        for (std::uint32_t top = 0; top < raw.height; top += rows) {
            std::string block;
            for (std::uint32_t row = top; row < std::min(top + rows, raw.height); ++row) {
                for (std::uint32_t column = 0; column < raw.width; ++column) {
                    for (std::uint16_t channel = 0; channel < raw.channels; ++channel) {
                        put(block, raw_sample(raw, row, column, image), 2);
                    }
                }
            }
            blocks.push_back(std::move(block));
        }
        return blocks;
    };

    constexpr std::size_t exif_at = 8;
    const std::string exif_bytes = directory(exif, exif_at);
    // The directory of an image at `at`, its blocks from `pixels_at` on; the next directory at
    // `next`, 0 for none.
    const auto image_directory = [&](const RawFile& raw, std::size_t at,
                                     const std::vector<std::string>& blocks, std::size_t pixels_at,
                                     std::size_t next) {
        std::vector<std::uint32_t> offsets;
        std::vector<std::uint32_t> lengths;
        for (const std::string& block : blocks) {
            offsets.push_back(static_cast<std::uint32_t>(pixels_at));
            lengths.push_back(static_cast<std::uint32_t>(block.size()));
            pixels_at += block.size() + raw.strip_gap;
        }
        std::vector<Entry> entries{
            longs(254, {0}),
            longs(256, {raw.width}),
            longs(257, {raw.height}),
            shorts(258, std::vector<std::uint16_t>(raw.channels, raw.bits)),
            // CFA or LinearRaw.
            shorts(262, {static_cast<std::uint16_t>(raw.pattern.empty() ? 34892 : 32803)}),
            text(271, raw.make),
            text(272, raw.model),
            shorts(274, {raw.orientation}),
            shorts(277, {raw.channels}),
            longs(34665, {static_cast<std::uint32_t>(exif_at)}),
            text(50708, raw.make + " " + raw.model),
            shorts(50714, std::vector<std::uint16_t>(raw.channels, raw.level)),
            shorts(50717, std::vector<std::uint16_t>(raw.channels, raw.white)),
            longs(50829, {raw.top, raw.left, raw.bottom, raw.right}),
        };
        if (raw.dng) {
            entries.push_back(bytes(50706, std::string("\x01\x04\x00\x00", 4)));
        }
        if (raw.rw2_format != 0) {
            entries.push_back(bytes(1, "0100"));
            entries.push_back(shorts(10, {raw.bits}));
            entries.push_back(shorts(45, {raw.rw2_format}));
            entries.push_back(shorts(66, {1})); // One stripe.
        }
        if (!raw.omit_compression) {
            entries.push_back(
                shorts(259, {static_cast<std::uint16_t>(raw.compression > 0  ? raw.compression
                                                        : raw.tile_width > 0 ? 7
                                                                             : 1)}));
        }
        if (!raw.curve.empty()) {
            entries.push_back(shorts(50712, raw.curve));
        }
        for (const auto& [tag, values] : raw.extra_tags) {
            entries.push_back(longs(tag, values));
        }
        if (!raw.changed.empty()) {
            entries.push_back(text(306, raw.changed));
        }
        if (raw.tile_width > 0) {
            entries.push_back(longs(322, {raw.tile_width}));
            entries.push_back(longs(323, {raw.tile_height}));
            entries.push_back(longs(324, offsets));
            entries.push_back(longs(325, lengths));
        } else {
            entries.push_back(longs(raw.rw2_format != 0 ? 280 : 273, offsets));
            entries.push_back(
                longs(278, {raw.rows_per_strip > 0 ? raw.rows_per_strip : raw.height}));
            entries.push_back(longs(279, lengths));
        }
        if (raw.channels == 3 || !raw.pattern.empty()) {
            // The identity: the camera sees the primaries of CIE XYZ.
            entries.push_back(rationals(
                50721, 10,
                {{1, 1}, {0, 1}, {0, 1}, {0, 1}, {1, 1}, {0, 1}, {0, 1}, {0, 1}, {1, 1}}));
            entries.push_back(shorts(50778, {21}));
        }
        if (!raw.pattern.empty()) {
            std::string colours;
            for (const char colour : raw.pattern) {
                colours.push_back(colour == 'R' ? '\0' : colour == 'G' ? '\1' : '\2');
            }
            entries.push_back(shorts(33421, {raw.pattern_rows, raw.pattern_columns}));
            entries.push_back(bytes(33422, colours));
        }
        const std::size_t link = 2 + entries.size() * 12;
        std::string made = directory(entries, at);
        for (std::size_t i = 0; i < 4; ++i) {
            made[link + i] = static_cast<char>((next >> (8 * i)) & 0xFFU);
        }
        return made;
    };

    std::string out(first.rw2_format != 0 ? "IIU\0" : "II*\0", 4);
    put(out, static_cast<std::uint32_t>(exif_at + exif_bytes.size()), 4);
    out += exif_bytes;
    const auto images = following.empty() ? first.images : 1 + following.size();
    for (std::uint32_t image = 0; image < images; ++image) {
        const auto& raw = following.empty() || image == 0 ? first : following[image - 1];
        const std::vector<std::string> blocks = blocks_of(raw, image);
        const std::size_t at = out.size();
        const std::size_t pixels_at = at + image_directory(raw, at, blocks, 0, 0).size();
        std::size_t end = pixels_at;
        for (const std::string& block : blocks) {
            end += block.size() + raw.strip_gap;
        }
        end += end % 2;
        out += image_directory(raw, at, blocks, pixels_at, image + 1 < images ? end : 0);
        for (const std::string& block : blocks) {
            out += block;
            out.append(raw.strip_gap, '\x5A');
        }
        out.resize(end, '\0');
    }
    return out;
}

/// Writes the DNG file.
inline void write_raw(const std::filesystem::path& path, const RawFile& raw = {}) {
    write_file(path, raw_bytes(raw));
}

} // namespace starbench::test
