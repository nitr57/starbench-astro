// SPDX-License-Identifier: GPL-3.0-or-later

// XISF reading and writing. Internal; use load_image and save_image.
//
// The functions are defined in xisf_format.cpp, which is compiled only when the CMake option
// STARBENCH_WITH_XISF is ON. The format table in image_io.cpp refers to them only in that case.
// The rules every format follows are described in io/format.h (FormatHandler, FormatError) and
// docs/architecture.md (section "Images").

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

class RowAccess;
struct XisfHeader;
struct XmlElement;
[[nodiscard]] ImageMetadata snapshot_metadata(const XisfHeader& header, const XmlElement& image);

/// The image at index image of the unit (LoadOptions::image), counted from 0 in file order.
[[nodiscard]] ImageFileInfo inspect_xisf(const std::filesystem::path& path, std::size_t image);
/// What inspect_xisf gives without the ICC profile, read from the header alone, so that no data
/// block of the file is read or decoded.
[[nodiscard]] ImageFileInfo inspect_xisf_header(const std::filesystem::path& path,
                                                std::size_t image);
/// Every image of the unit, with the problem of each that cannot be read (list_images).
[[nodiscard]] std::vector<FileImage> list_xisf(const std::filesystem::path& path);
/// The image; implausible is set where its floating-point samples cannot be what the file
/// declares (ImplausibleSamples), counted in the pass that reads them.
/// Reports the share of the image read through the context's progress.
[[nodiscard]] Image read_xisf(const std::filesystem::path& path, const LoadOptions& options,
                              std::optional<ImplausibleSamples>& implausible,
                              const ExecutionContext& context = {});
[[nodiscard]] SampleRangeCount write_xisf(const Image& image, const std::filesystem::path& path,
                                          const SaveOptions& options,
                                          const ExecutionContext& context);
/// The FITSKeyword elements and the DisplayFunction element of an image with the metadata, as
/// write_xisf writes them (keywords that describe the storage, invalid names and values without a
/// header representation left out), for the composite of a project file. Throws FormatError for a
/// display function outside its ranges.
[[nodiscard]] std::string xisf_metadata_elements(const ImageMetadata& metadata);
/// The compressions of data blocks the reader decodes (xisf_compressions).
[[nodiscard]] std::vector<std::string_view> xisf_compressions();
/// Row access to the image of an XISF file whose data block is attached to the file without
/// compression; null for compressed, inline or embedded data blocks.
[[nodiscard]] std::unique_ptr<RowAccess> open_xisf_rows(const std::filesystem::path& path,
                                                        const LoadOptions& options);

} // namespace starbench::detail
