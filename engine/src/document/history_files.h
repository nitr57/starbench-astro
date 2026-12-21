// SPDX-License-Identifier: GPL-3.0-or-later

// The files of history storages (see starbench/history.h, "Files"): the locked directory of a
// process, the removal of directories that crashed runs left behind, and the raw files of images.
// This is the only part of the document model that depends on the operating system.

#pragma once

#include <starbench/image.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <system_error>

namespace starbench::detail {

/// Every process directory's name starts with this; its lock file has the same name with
/// ".lock" appended.
inline constexpr std::string_view process_directory_prefix = "starbench-history-";

/// The directory of this process inside a history directory, locked while it exists, so that
/// no other process takes it for a leftover of a crashed run.
///
/// How a running process is told from a crashed one: before the directory is created, its lock
/// file is created exclusively and locked, on Linux and macOS with flock (the lock belongs to the
/// open file and is released when the process ends in any way), on Windows by keeping the file
/// open without sharing and with deletion on close. Another process that can lock the file, or
/// finds a directory without its lock file, knows that its owner has ended. On Linux and macOS,
/// a process that loses the race between creating and locking its lock file to such a cleanup
/// notices it (the file it locked is no longer the one at the path) and starts again with a new
/// name.
class ProcessDirectory {
  public:
    /// Creates the directory, and parent if it does not exist. Throws std::runtime_error with a
    /// message for the user if it cannot.
    explicit ProcessDirectory(const std::filesystem::path& parent);

    /// Removes the image files in the directory, the directory and the lock file. Never throws.
    ~ProcessDirectory();

    ProcessDirectory(const ProcessDirectory&) = delete;
    ProcessDirectory& operator=(const ProcessDirectory&) = delete;
    ProcessDirectory(ProcessDirectory&&) = delete;
    ProcessDirectory& operator=(ProcessDirectory&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    /// The file with this number: "<number>.raw".
    [[nodiscard]] std::filesystem::path file(std::uint64_t number) const;

  private:
    std::filesystem::path path_;
    std::filesystem::path lock_path_;
#ifdef _WIN32
    void* lock_ = nullptr;
#else
    int lock_ = -1;
#endif
};

/// Removes from parent the process directories whose owner has ended (see ProcessDirectory) and
/// their lock files. Inside such a directory only image files are removed; a directory that
/// holds anything else stays. Never throws. Returns the number of directories removed.
std::size_t remove_leftovers(const std::filesystem::path& parent) noexcept;

/// Writes the samples of the image to the file, raw, in the machine's byte order. Throws
/// std::runtime_error with the reason if that fails; the file may then exist in part.
void write_samples(const std::filesystem::path& file, const Image& image);

/// Reads an image of this size that write_samples wrote. Throws std::runtime_error with the
/// reason if the file is missing, has another size or cannot be read in full.
[[nodiscard]] Image read_samples(const std::filesystem::path& file, std::size_t width,
                                 std::size_t height, std::size_t channels);

/// Removes a file. Returns the error, or none if the file is gone (also if it was not there).
/// Never throws.
std::error_code remove_file(const std::filesystem::path& file) noexcept;

} // namespace starbench::detail
