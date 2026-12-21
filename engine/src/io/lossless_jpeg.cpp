// SPDX-License-Identifier: GPL-3.0-or-later

// Written from ITU-T Recommendation T.81: the markers of annex B, the Huffman codes of annexes C
// and F and the lossless mode of annex H.

#include "io/lossless_jpeg.h"

#include "io/format.h"

#include <algorithm>

namespace starbench::detail {

namespace {

constexpr unsigned start_of_image = 0xD8;
constexpr unsigned start_of_scan = 0xDA;
constexpr unsigned huffman_tables = 0xC4;
constexpr unsigned arithmetic_conditioning = 0xCC;
constexpr unsigned jpeg_extension = 0xC8;
constexpr unsigned restart_interval = 0xDD;
constexpr unsigned lossless_frame = 0xC3;

[[noreturn]] void damaged() { throw FormatError("the raw data are damaged or cut short"); }

[[noreturn]] void unsupported() {
    throw FormatError("the raw data are compressed in a way that is not supported");
}

unsigned byte_at(std::span<const std::byte> data, std::size_t at) {
    if (at >= data.size()) {
        damaged();
    }
    return std::to_integer<unsigned>(data[at]);
}

unsigned word_at(std::span<const std::byte> data, std::size_t at) {
    return byte_at(data, at) << 8U | byte_at(data, at + 1);
}

bool starts_frame(unsigned marker) {
    return marker >= 0xC0 && marker <= 0xCF && marker != huffman_tables &&
           marker != jpeg_extension && marker != arithmetic_conditioning;
}

/// Gives each segment up to the start of the scan, with its marker, to the function; returns where
/// the coded samples begin.
template <typename Receive>
std::size_t read_segments(std::span<const std::byte> data, const Receive& receive) {
    if (word_at(data, 0) != (0xFF00U | start_of_image)) {
        damaged();
    }
    std::size_t at = 2;
    while (true) {
        if (byte_at(data, at) != 0xFF) {
            damaged();
        }
        // A marker can follow fill bytes (B.1.1.2).
        while (byte_at(data, at + 1) == 0xFF) {
            ++at;
        }
        const unsigned marker = byte_at(data, at + 1);
        const std::size_t length = word_at(data, at + 2);
        if (marker == 0 || length < 2 || at + 2 + length > data.size()) {
            damaged();
        }
        receive(marker, data.subspan(at + 4, length - 2));
        at += 2 + length;
        if (marker == start_of_scan) {
            return at;
        }
    }
}

} // namespace

JpegFrame check_libraw_jpeg(std::span<const std::byte> data) {
    unsigned width = 0;
    unsigned height = 0;
    unsigned components = 0;
    unsigned precision = 0;
    bool dc_zero = false;
    read_segments(data, [&](unsigned marker, std::span<const std::byte> segment) {
        if (marker == lossless_frame) {
            precision = byte_at(segment, 0);
            height = word_at(segment, 1);
            width = word_at(segment, 3);
            components = byte_at(segment, 5);
        } else if (marker == huffman_tables) {
            // LibRaw requires DC table zero, even when the scan selects another table.
            while (!segment.empty()) {
                const unsigned table = byte_at(segment, 0);
                std::size_t size = 17;
                for (std::size_t i = 1; i <= 16; ++i) {
                    size += byte_at(segment, i);
                }
                if (size == 17 || size > segment.size()) {
                    damaged();
                }
                dc_zero = dc_zero || table == 0;
                segment = segment.subspan(size);
            }
        } else if (marker == start_of_scan) {
            const unsigned transform = byte_at(segment, 3 + 2 * byte_at(segment, 0)) & 15U;
            if (precision <= transform || precision > 16) {
                damaged();
            }
        }
    });
    if (!dc_zero || !width || !height || !components || components > 6) {
        damaged();
    }
    return {width, height, components};
}

/// The coded samples bit by bit. After the end of the data, or a marker, it gives zeros and notes
/// when they are used.
class LosslessJpeg::Bits {
  public:
    explicit Bits(std::span<const std::byte> data) : data_(data) {}

    /// The next count bits, at most 16, which stay.
    [[nodiscard]] unsigned peek(unsigned count) {
        while (available_ < count) {
            unsigned next = 0;
            if (at_ < data_.size()) {
                next = std::to_integer<unsigned>(data_[at_]);
                if (next != 0xFF) {
                    ++at_;
                } else if (at_ + 1 < data_.size() && data_[at_ + 1] == std::byte{0}) {
                    at_ += 2;
                } else {
                    next = 0;
                    made_up_ += 8;
                }
            } else {
                made_up_ += 8;
            }
            held_ = held_ << 8U | next;
            available_ += 8;
        }
        return static_cast<unsigned>(held_ >> (available_ - count)) & ((1U << count) - 1U);
    }

    void skip(unsigned count) {
        available_ -= count;
        if (available_ < made_up_) {
            damaged();
        }
    }

    [[nodiscard]] unsigned take(unsigned count) {
        const unsigned value = peek(count);
        skip(count);
        return value;
    }

    /// Goes on after the marker that must come next, before which `spare` whole bytes can be left
    /// that belong to no sample.
    void marker(unsigned expected, unsigned spare = 0) {
        unsigned left = (available_ - made_up_) / 8;
        while (byte_at(data_, at_) != 0xFF || byte_at(data_, at_ + 1) == 0) {
            at_ += byte_at(data_, at_) == 0xFF ? 2U : 1U;
            if (++left > spare) {
                break;
            }
        }
        if (left > spare || byte_at(data_, at_++) != 0xFF) {
            damaged();
        }
        while (byte_at(data_, at_) == 0xFF) {
            ++at_;
        }
        if (byte_at(data_, at_++) != expected) {
            damaged();
        }
        held_ = 0;
        available_ = 0;
        made_up_ = 0;
    }

  private:
    std::span<const std::byte> data_;
    std::size_t at_ = 0;
    std::uint64_t held_ = 0;
    unsigned available_ = 0;
    /// How many of the available bits, the last ones, are not from the data.
    unsigned made_up_ = 0;
};

void LosslessJpeg::read_tables(std::span<const std::byte> segment) {
    while (!segment.empty()) {
        const unsigned place = byte_at(segment, 0);
        // Class 0 is that of lossless data.
        if (place >= tables_.size()) {
            damaged();
        }
        Table table;
        std::array<std::size_t, 17> counts{};
        std::size_t total = 0;
        for (std::size_t length = 1; length <= 16; ++length) {
            counts[length] = byte_at(segment, length);
            total += counts[length];
        }
        if (total == 0 || 17 + total > segment.size()) {
            damaged();
        }
        table.categories.reserve(total);
        for (std::size_t i = 0; i < total; ++i) {
            const unsigned category = byte_at(segment, 17 + i);
            if (category > 16) {
                damaged();
            }
            table.categories.push_back(static_cast<std::uint8_t>(category));
        }
        // The codes of a length follow each other, after the last of the length before with a zero
        // appended (C.2).
        std::int32_t code = 0;
        std::size_t used = 0;
        for (unsigned length = 1; length <= 16; ++length) {
            code *= 2;
            table.offset[length] = static_cast<std::int32_t>(used) - code;
            for (std::size_t i = 0; i < counts[length]; ++i, ++code, ++used) {
                if (code >= std::int32_t{1} << length) {
                    damaged();
                }
                if (length <= Table::lookup_bits) {
                    const unsigned open = Table::lookup_bits - length;
                    const std::size_t first = static_cast<std::size_t>(code) << open;
                    for (std::size_t j = first; j < first + (std::size_t{1} << open); ++j) {
                        table.length[j] = static_cast<std::uint8_t>(length);
                        table.category[j] = table.categories[used];
                    }
                }
            }
            table.end[length] = code;
        }
        tables_[place] = std::move(table);
        segment = segment.subspan(17 + total);
    }
}

LosslessJpeg::LosslessJpeg(std::span<const std::byte> data, bool long_differences)
    : long_differences_(long_differences) {
    std::vector<unsigned> identifiers;
    const std::size_t begin =
        read_segments(data, [&](unsigned marker, std::span<const std::byte> segment) {
            if (marker == huffman_tables) {
                read_tables(segment);
            } else if (marker == restart_interval) {
                restart_interval_ = word_at(segment, 0);
            } else if (marker == lossless_frame) {
                precision_ = byte_at(segment, 0);
                height_ = word_at(segment, 1);
                width_ = word_at(segment, 3);
                components_ = byte_at(segment, 5);
                identifiers.clear();
                for (std::size_t c = 0; c < components_; ++c) {
                    identifiers.push_back(byte_at(segment, 6 + 3 * c));
                    if (byte_at(segment, 7 + 3 * c) != 0x11) {
                        unsupported();
                    }
                }
            } else if (starts_frame(marker)) {
                unsupported();
            } else if (marker == start_of_scan) {
                if (components_ == 0 || components_ > 4 || width_ == 0 || height_ == 0 ||
                    precision_ < 2 || precision_ > 16) {
                    damaged();
                }
                if (byte_at(segment, 0) != components_) {
                    unsupported();
                }
                for (std::size_t c = 0; c < components_; ++c) {
                    const std::size_t table = byte_at(segment, 2 + 2 * c) >> 4U;
                    if (byte_at(segment, 1 + 2 * c) != identifiers[c] || table >= tables_.size() ||
                        !tables_[table]) {
                        damaged();
                    }
                    table_of_component_.push_back(table);
                }
                predictor_ = byte_at(segment, 1 + 2 * components_);
                if (predictor_ < 1 || predictor_ > 7) {
                    damaged();
                }
                if ((byte_at(segment, 3 + 2 * components_) & 0x0FU) != 0) {
                    unsupported();
                }
            }
        });
    // Restarts come after whole rows (H.1.1).
    if (restart_interval_ % width_ != 0) {
        damaged();
    }
    coded_ = data.subspan(begin);
}

int LosslessJpeg::difference(const Table& table, Bits& bits, bool long_differences) {
    const unsigned next = bits.peek(16);
    const std::size_t beginning = next >> (16U - Table::lookup_bits);
    unsigned length = table.length[beginning];
    unsigned category = table.category[beginning];
    if (length == 0) {
        for (length = Table::lookup_bits + 1;; ++length) {
            if (length > 16) {
                damaged();
            }
            const auto code = static_cast<std::int32_t>(next >> (16U - length));
            if (code < table.end[length]) {
                category = table.categories[static_cast<std::size_t>(table.offset[length] + code)];
                break;
            }
        }
    }
    bits.skip(length);
    if (category == 0) {
        return 0;
    }
    if (category == 16 && !long_differences) {
        return 32768;
    }
    const auto value = static_cast<int>(bits.take(category));
    return value >= 1 << (category - 1) ? value : value - (1 << category) + 1;
}

void LosslessJpeg::decode(
    const ExecutionContext& context,
    const std::function<void(std::span<const std::uint16_t> row)>& receive) const {
    Bits bits(coded_);
    const std::size_t count = row_samples();
    std::vector<std::uint16_t> above(count);
    std::vector<std::uint16_t> row(count);
    const std::size_t rows_between = restart_interval_ / width_;
    for (std::size_t y = 0; y < height_; ++y) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const bool first = y == 0 || (rows_between != 0 && y % rows_between == 0);
        if (first && y != 0) {
            bits.marker(0xD0U + static_cast<unsigned>((y / rows_between - 1) % 8));
        }
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t component = i % components_;
            int predicted = 0;
            if (i < components_) {
                predicted = first ? 1 << (precision_ - 1) : above[i];
            } else if (first) {
                predicted = row[i - components_];
            } else {
                const int left = row[i - components_];
                const int up = above[i];
                const int diagonal = above[i - components_];
                switch (predictor_) {
                case 1:
                    predicted = left;
                    break;
                case 2:
                    predicted = up;
                    break;
                case 3:
                    predicted = diagonal;
                    break;
                case 4:
                    predicted = left + up - diagonal;
                    break;
                case 5:
                    predicted = left + ((up - diagonal) >> 1);
                    break;
                case 6:
                    predicted = up + ((left - diagonal) >> 1);
                    break;
                default:
                    predicted = (left + up) >> 1;
                    break;
                }
            }
            // Modulo 2^16 (H.1.2.1).
            row[i] = static_cast<std::uint16_t>(
                predicted +
                difference(*tables_[table_of_component_[component]], bits, long_differences_));
            if (row[i] >= (1U << precision_)) {
                damaged();
            }
        }
        receive(row);
        std::swap(row, above);
    }
    // Some encoders fill up the coded samples to whole words.
    constexpr unsigned word = 8;
    bits.marker(0xD9, word);
}

} // namespace starbench::detail
