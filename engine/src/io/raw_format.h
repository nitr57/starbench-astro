// SPDX-License-Identifier: GPL-3.0-or-later

// Reading of the raw files of cameras. Internal; use load_image.
//
// The functions are defined in raw_format.cpp, which is compiled only when the CMake option
// STARBENCH_WITH_RAW is ON. The format table in image_io.cpp refers to them only in that case.
// The rules every format follows are described in io/format.h (FormatHandler, FormatError) and
// docs/architecture.md (section "Images").

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace starbench::detail {

/// The size, colour pattern and capture data of an image of a raw file, by its index. Throws
/// FormatError for a file that holds no mosaic of the sensor or that cannot be decoded (see
/// raw_format.cpp), as read_raw does.
[[nodiscard]] ImageFileInfo inspect_raw(const std::filesystem::path& path, std::size_t image = 0);

/// The exposures of the file: more than one for a series that the camera keeps in one file, such as
/// those of pixel shift.
[[nodiscard]] std::vector<FileImage> list_raw(const std::filesystem::path& path);

/// The mosaic of the visible part of the sensor: one channel, the numbers of the file divided by
/// 65535. Reports the share of the image read through the context's progress, runs on at most the
/// threads of the context and stops at its cancellation flag while it decodes.
[[nodiscard]] Image read_raw(const std::filesystem::path& path, std::size_t image = 0,
                             const ExecutionContext& context = {});

/// The library that decodes raw files and its version, "LibRaw 0.22.3-Release".
[[nodiscard]] std::string raw_decoder();

} // namespace starbench::detail
