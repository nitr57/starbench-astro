// SPDX-License-Identifier: GPL-3.0-or-later

// Internal interface between the image file functions (image_io.cpp) and the format
// implementations. Not part of the public engine interface.

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/publication.h>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// No writer may replace a camera raw file, whatever its name, nor give a file the extension of
/// one, even with an explicit output format. Throws ImageIoError.
void check_destination(const std::filesystem::path& path, std::optional<FileFormat> format = {});

SaveResult save_frame(const BeforePublish& before_publish, const Image& image,
                      const std::filesystem::path& path, const SaveOptions& options = {},
                      const ExecutionContext& context = {});

/// Error thrown by format implementations. The message describes the problem without naming the
/// file; load_image, save_image and inspect_image add the file name and rethrow it as
/// ImageIoError. Any other exception derived from std::exception is converted in the same way.
class FormatError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// Number of leading bytes of a file passed to signature checks (fewer if the file is shorter).
inline constexpr std::size_t signature_size = 80;

/// Reads ranges of rows of the image in a file without reading the other rows (see
/// ImageRowReader). Made by FormatHandler::open_rows from the file's header, which is read once.
class RowAccess {
  public:
    RowAccess() = default;
    RowAccess(const RowAccess&) = delete;
    RowAccess& operator=(const RowAccess&) = delete;
    RowAccess(RowAccess&&) = delete;
    RowAccess& operator=(RowAccess&&) = delete;
    virtual ~RowAccess() = default;

    /// Reads the rows first_row to first_row + row_count - 1 of every channel, top row first as
    /// read gives them, with the samples converted exactly as read converts them, into out:
    /// channel after channel, each row_count rows of the image's width. The caller has checked the
    /// range and the size of out. Opens the file anew for each call, so that several threads may
    /// read at once. Throws FormatError.
    virtual void read(std::size_t first_row, std::size_t row_count, std::span<float> out) const = 0;
};

/// One entry of the format table.
///
/// The functions inspect, read, write, inspect_header and list are null when the format is not
/// built in; write is also null for a format that is only read (format_writable). They receive the
/// path of the file to read, or of the temporary file to write. write is only called with a
/// non-empty image and with options.sample_format one of uint8, uint16, uint32 and float32; it
/// returns the samples outside 0 to 1 that an integer format limited, counted where it converts
/// them (SaveResult::limited), nothing for float32. open_rows is null for formats whose rows are
/// never read on their own; for the others it returns null for a file whose rows cannot be read
/// without decoding the whole image (such as compressed data).
struct FormatHandler {
    FileFormat format;
    std::string_view name;
    /// Lower-case file name extensions including the dot; the first is the preferred one.
    std::span<const std::string_view> extensions;
    bool (*matches_signature)(std::span<const std::byte> head);
    /// The image at an index; formats without list hold one image and get index 0 only.
    ImageFileInfo (*inspect)(const std::filesystem::path& path, std::size_t image);
    /// Sets implausible where the samples read cannot be what the file declares (load_image).
    /// Reports the share of the image read through the context's progress, from the calling
    /// thread, and stops at its cancellation flag.
    Image (*read)(const std::filesystem::path& path, const LoadOptions& options,
                  std::optional<ImplausibleSamples>& implausible, const ExecutionContext& context);
    SampleRangeCount (*write)(const Image& image, const std::filesystem::path& path,
                              const SaveOptions& options, const ExecutionContext& context);
    std::unique_ptr<RowAccess> (*open_rows)(const std::filesystem::path& path,
                                            const LoadOptions& options);
    /// What inspect gives without the ICC profile, for inspect_image_header; null where inspect
    /// reads nothing beyond the header anyway (inspect is called and the profile dropped).
    ImageFileInfo (*inspect_header)(const std::filesystem::path& path, std::size_t image);
    /// Every image of a file that can hold several (list_images); null for formats whose files
    /// hold one image, and for those read, open_rows and inspect get image index 0 only.
    std::vector<FileImage> (*list)(const std::filesystem::path& path);
};

/// The format table.
[[nodiscard]] std::span<const FormatHandler> format_handlers() noexcept;

/// Like held_beside_image, but throws ImageIoError if a recognised file cannot be inspected.
[[nodiscard]] std::vector<LeftOut> replacement_contents(const std::filesystem::path& path);

/// Whether the name or the signature identifies a camera raw file. The file need not exist.
[[nodiscard]] bool is_raw_file(const std::filesystem::path& path);

/// For a load within a pass that reports its own progress and remarks.
inline ExecutionContext reading_context(const ExecutionContext& context) {
    ExecutionContext reading;
    reading.cancel = context.cancel;
    reading.thread_limit = context.thread_limit;
    return reading;
}

/// The library that decodes the file, by its name, and its version where another version can give
/// other samples: that of camera raw files. Empty for the other formats, and without raw support.
[[nodiscard]] std::string file_decoder(const std::filesystem::path& path);

/// Calls write with the path of a new temporary file next to target, then renames the temporary
/// file over target. If anything fails, the temporary file is removed, target is left as it was
/// and ImageIoError naming target is thrown, as for a target that check_destination refuses.
/// Without replace, the temporary file takes the name by rename_without_replacing. Used by
/// save_image; exposed for tests.
void save_through_temporary_file(const std::filesystem::path& target,
                                 const std::function<void(const std::filesystem::path&)>& write,
                                 bool replace = true);

/// Gives the file temporary the name target unless a file has that name, in one step that no
/// other writer can come between: an exclusive rename where the system offers one, else a hard
/// link. A file system that offers neither (such as FAT where the system has no exclusive rename
/// for it) gets no check-then-rename, which another writer could come between: the call fails.
/// Throws FormatError if target exists, the file system offers no such step, or the rename fails;
/// temporary is then left. exclusive_steps false stands for a file system that offers neither, for
/// tests. Exposed for tests.
void rename_without_replacing(const std::filesystem::path& temporary,
                              const std::filesystem::path& target, bool exclusive_steps = true);

} // namespace starbench::detail
