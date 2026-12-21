// SPDX-License-Identifier: GPL-3.0-or-later

// TIFF reading and writing. Internal; use load_image and save_image.
//
// The functions are defined in tiff_format.cpp, which is compiled only when the CMake option
// STARBENCH_WITH_TIFF is ON. The format table in image_io.cpp refers to them only in that case.
// The rules every format follows are described in io/format.h (FormatHandler, FormatError) and
// docs/architecture.md (section "Images").

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <filesystem>
#include <memory>

namespace starbench::detail {

class RowAccess;

[[nodiscard]] ImageFileInfo inspect_tiff(const std::filesystem::path& path);
/// Reports the share of the image read through the context's progress.
[[nodiscard]] Image read_tiff(const std::filesystem::path& path, const LoadOptions& options,
                              const ExecutionContext& context = {});
[[nodiscard]] SampleRangeCount write_tiff(const Image& image, const std::filesystem::path& path,
                                          const SaveOptions& options,
                                          const ExecutionContext& context);

/// The ways read_tiff reads the pixels. Each gives the same samples, bit for bit.
enum class TiffReading {
    /// Uncompressed strips or tiles (FillOrder 1): several threads read them at their offsets in
    /// the file, each through a file of its own, and convert them.
    from_offsets,
    /// libtiff decodes the strips or tiles, several at once, each thread through a libtiff handle
    /// of its own.
    decoded_in_parallel,
    /// libtiff reads row by row (strips) or tile by tile on the calling thread.
    sequential,
};

/// The way read_tiff reads the file. Throws FormatError as read_tiff does.
[[nodiscard]] TiffReading tiff_reading(const std::filesystem::path& path);

/// Reads the file as read_tiff does, but in the given way, so that tests can compare the ways.
/// decoded_in_parallel and sequential apply to every file read_tiff reads; from_offsets only to
/// those read_tiff reads that way (std::invalid_argument otherwise).
[[nodiscard]] Image read_tiff_as(const std::filesystem::path& path, TiffReading reading);

/// Row access to the image of a TIFF file whose rows lie in the file as they are shown:
/// uncompressed strips (FillOrder 1, Orientation 1, not tiled). Null for any other file, which
/// is decoded whole. Each row is read from its offset and converted as read_tiff converts it, bit
/// for bit. Not in the format table, so that ImageRowReader keeps decoding TIFF files whole as
/// its callers expect; the preview of image_preview.h reads strips through it.
[[nodiscard]] std::unique_ptr<RowAccess> open_tiff_rows(const std::filesystem::path& path);

} // namespace starbench::detail
