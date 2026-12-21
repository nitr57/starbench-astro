// SPDX-License-Identifier: GPL-3.0-or-later

// Decoding of lossless JPEG data (ITU-T Recommendation T.81, process 14 with Huffman coding), the
// compression of the pixels in DNG files. Internal; used by dng_mosaic.cpp.

#pragma once

#include <starbench/process.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace starbench::detail {

struct JpegFrame {
    unsigned width = 0;
    unsigned height = 0;
    unsigned components = 0;

    /// Each JPEG pixel of a Sony tile covers two sensor rows and two columns.
    [[nodiscard]] bool sony_tile(std::size_t columns, std::size_t rows) const noexcept {
        return components == 4 && width * 2 >= columns && height * 2 >= rows;
    }
};

/// Check the headers that LibRaw can silently skip and give the shape of the frame.
JpegFrame check_libraw_jpeg(std::span<const std::byte> data);

/// One lossless JPEG image. The data must outlive it.
class LosslessJpeg {
  public:
    /// Reads the headers. long_differences: the data hold 16 more bits after a difference of
    /// category 16, as files of DNG version 1.0 do, against T.81 (section H.1.2.2). Throws
    /// FormatError for damaged data and for kinds of data DNG does not use (subsampling, a point
    /// transform, several scans).
    explicit LosslessJpeg(std::span<const std::byte> data, bool long_differences = false);

    /// The samples of a row, those of all components after each other for each pixel.
    [[nodiscard]] std::size_t row_samples() const noexcept { return width_ * components_; }
    [[nodiscard]] std::size_t rows() const noexcept { return height_; }

    /// Decodes the rows from the first to the last and gives each to the function. Throws
    /// FormatError if the data are damaged or end before the last sample.
    void decode(const ExecutionContext& context,
                const std::function<void(std::span<const std::uint16_t> row)>& receive) const;

  private:
    struct Table {
        static constexpr unsigned lookup_bits = 9;
        /// For each beginning of a code: its length and its category, length 0 for longer ones.
        std::array<std::uint8_t, std::size_t{1} << lookup_bits> length{};
        std::array<std::uint8_t, std::size_t{1} << lookup_bits> category{};
        /// For each length from 1 to 16 bits: one past its last code and the place of the category
        /// of code 0 of that length (it would have one).
        std::array<std::int32_t, 17> end{};
        std::array<std::int32_t, 17> offset{};
        std::vector<std::uint8_t> categories;
    };
    class Bits;

    void read_tables(std::span<const std::byte> segment);
    static int difference(const Table& table, Bits& bits, bool long_differences);

    std::span<const std::byte> coded_;
    std::array<std::optional<Table>, 4> tables_;
    std::vector<std::size_t> table_of_component_;
    std::size_t width_ = 0;
    std::size_t height_ = 0;
    std::size_t components_ = 0;
    std::size_t restart_interval_ = 0;
    unsigned precision_ = 0;
    unsigned predictor_ = 0;
    bool long_differences_ = false;
};

} // namespace starbench::detail
