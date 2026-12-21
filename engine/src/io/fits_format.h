// SPDX-License-Identifier: GPL-3.0-or-later

// FITS reading and writing (fits_format.cpp). Internal; use load_image and save_image.

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

class RowAccess;

[[nodiscard]] bool is_fits_signature(std::span<const std::byte> head);
[[nodiscard]] ImageFileInfo inspect_fits(const std::filesystem::path& path);
/// Reports the share of the samples read through the context's progress.
[[nodiscard]] Image read_fits(const std::filesystem::path& path, const LoadOptions& options,
                              const ExecutionContext& context = {});
[[nodiscard]] SampleRangeCount write_fits(const Image& image, const std::filesystem::path& path,
                                          const SaveOptions& options,
                                          const ExecutionContext& context);
/// Row access to the image of a FITS file. Never null: the image arrays the reader accepts are
/// never compressed.
[[nodiscard]] std::unique_ptr<RowAccess> open_fits_rows(const std::filesystem::path& path,
                                                        const LoadOptions& options);

/// The records of 80 characters that write_fits writes for one keyword of an image's header
/// (several for a continued string); empty for a keyword it skips.
[[nodiscard]] std::string fits_keyword_records(const HeaderKeyword& keyword);
/// The keywords that read_fits keeps from records of 80 characters.
[[nodiscard]] std::vector<HeaderKeyword> read_fits_keyword_records(std::string_view records);

} // namespace starbench::detail
