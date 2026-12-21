// SPDX-License-Identifier: GPL-3.0-or-later

// A reduced copy of an image file for a preview: a picture of at most a few hundred pixels a side,
// read without holding the whole image where the file allows it.
//
// The copy takes every step-th row and column of the image, step being the least whole number
// that brings the longest side within PreviewOptions::longest_side; pixel (i, j) of the copy is
// pixel (i * step + (step - 1) / 2, j * step + (step - 1) / 2) of the image, the middle of its
// block. A colour mosaic (one channel with a Bayer pattern, read_cfa_pattern) is taken in cells
// of 2 x 2 pixels instead: step is even and pixel (i, j) of the copy is the mean of the cell at
// (i * step, j * step), so that the mosaic shows in grey without its pattern. The samples are
// those of load_image, unchanged: integers scaled to 0..1, floating point samples as stored (also
// outside 0..1, NaN included), and the copy carries the file's metadata (keywords and the
// display function of an XISF file).
//
// What is read. Where the rows lie in the file as they are (FITS image arrays, XISF data blocks
// attached without compression: ImageRowReader::direct; TIFF images in uncompressed strips stored
// top down), only the rows taken are read, one call per row (two for a mosaic), each opening the
// file anew: a few hundred reads of one row instead of the whole file. Any other file (compressed
// or inline XISF data, compressed or tiled TIFF) is decoded whole, with the memory of the whole
// image, and reduced; bytes_to_read and memory say what that costs before anything is read, so
// that a caller can decide whether a preview loads by itself.

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>

namespace starbench {

struct PreviewOptions {
    /// The longest side of the copy, at most; at least 1.
    std::size_t longest_side = 384;
};

namespace detail {
class RowAccess;
} // namespace detail

/// Reads the reduced copy of one file. The header is read when it is made; each read opens the
/// file anew.
class ImagePreviewReader {
  public:
    /// Reads the header of the file. Throws ImageIoError, and std::invalid_argument for a
    /// longest_side of 0.
    explicit ImagePreviewReader(const std::filesystem::path& path,
                                const PreviewOptions& options = {});
    ImagePreviewReader(ImagePreviewReader&& other) noexcept;
    ImagePreviewReader& operator=(ImagePreviewReader&& other) noexcept;
    ImagePreviewReader(const ImagePreviewReader&) = delete;
    ImagePreviewReader& operator=(const ImagePreviewReader&) = delete;
    ~ImagePreviewReader();

    /// Format, size, stored sample format and header keywords of the file.
    [[nodiscard]] const ImageFileInfo& info() const noexcept;
    /// Every step-th row and column is taken; 1 for an image within longest_side (2 for a
    /// mosaic).
    [[nodiscard]] std::size_t step() const noexcept { return step_; }
    /// Whether the image is a colour mosaic, taken in cells of 2 x 2 pixels.
    [[nodiscard]] bool mosaic() const noexcept { return mosaic_; }
    /// Whether only the rows taken are read; otherwise the whole image is decoded.
    [[nodiscard]] bool direct() const noexcept;
    /// The size of the copy.
    [[nodiscard]] std::size_t width() const noexcept { return width_; }
    [[nodiscard]] std::size_t height() const noexcept { return height_; }
    /// About how many bytes a read takes from the file: the rows taken, or the whole file.
    [[nodiscard]] std::uint64_t bytes_to_read() const noexcept;
    /// About how many bytes of memory a read holds at most: a row and the copy, or the whole
    /// image decoded.
    [[nodiscard]] std::uint64_t memory() const noexcept;

    /// Reads the copy. stop, when given, is looked at between the rows: when it is true the
    /// read ends with ProcessCancelled (a read of the whole image ends only when it is done).
    /// Throws ImageIoError if the file cannot be read or no longer holds the image it held when
    /// the reader was made.
    [[nodiscard]] Image read(const std::atomic<bool>* stop = nullptr) const;

  private:
    std::filesystem::path path_;
    std::unique_ptr<ImageRowReader> rows_;
    std::unique_ptr<detail::RowAccess> tiff_rows_;
    std::uint64_t file_size_ = 0;
    std::size_t step_ = 1;
    bool mosaic_ = false;
    std::size_t width_ = 1;
    std::size_t height_ = 1;
};

} // namespace starbench
