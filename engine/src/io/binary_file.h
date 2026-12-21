// SPDX-License-Identifier: GPL-3.0-or-later

// Small wrappers around file streams for the format implementations. They take
// std::filesystem::path, so non-ASCII file names work on every platform, and report failures as
// FormatError.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench::detail {

/// A file opened for reading at arbitrary offsets.
class InputFile {
  public:
    /// Opens the file. Throws FormatError if it cannot be opened.
    explicit InputFile(const std::filesystem::path& path);

    /// Keep reading the original file even when the application replaces its path on save.
    [[nodiscard]] static InputFile retained(const std::filesystem::path& path);

    /// Size of the file in bytes.
    [[nodiscard]] std::uint64_t size() const noexcept { return size_; }

    /// Reads out.size() bytes starting at offset. Throws FormatError if the file ends before or the
    /// read fails.
    void read_at(std::uint64_t offset, std::span<std::byte> out);

  private:
#ifdef _WIN32
    InputFile() = default;
    struct CloseHandle {
        void operator()(void* handle) const noexcept;
    };
    std::unique_ptr<void, CloseHandle> retained_;
#endif
    std::ifstream stream_;
    std::uint64_t size_ = 0;
};

/// The most threads that read one file at once when a whole image is loaded, each through a
/// file of its own: the number of cores, but at most 16, since beyond that the memory of the
/// computer limits the speed, not its cores.
[[nodiscard]] unsigned reading_threads() noexcept;

/// A file created (or truncated) for writing.
class OutputFile {
  public:
    /// Creates the file. Throws FormatError if it cannot be created.
    explicit OutputFile(const std::filesystem::path& path);

    /// Appends data. Throws FormatError if writing fails.
    void write(std::span<const std::byte> data);

    /// Flushes and closes the file. Throws FormatError if that fails. Must be called after the last
    /// write; destroying an OutputFile without close() discards errors.
    void close();

  private:
    std::ofstream stream_;
};

/// Asks the system to write what it holds of the closed file at path to the disk and waits
/// (fsync, or _commit on Windows), so that a rename that follows does not leave an empty or
/// partial file under the new name after a power cut where the system keeps that promise: on
/// some systems this call does not reach the device's own cache, and it does not make the
/// rename itself durable (the folder is not flushed). The descriptor it opens for the call is
/// closed without a look at the answer of the close. Throws FormatError if the call fails.
void flush_to_disk(const std::filesystem::path& path);

/// What DiskPieces asks of the system, each call on a descriptor of the file; each returns 0
/// or the error number of its failure. Tests replace them (and the size of a piece) to see the
/// calls and to make them fail.
struct DiskCalls {
    /// Asks, while the file is still empty, whether the system can write parts of it to the
    /// disk; an answer of not_here says that it cannot.
    int (*probe)(int handle) noexcept;
    /// Asks the system to start writing size bytes from offset to the disk without waiting
    /// (sync_file_range on Linux); may do nothing.
    int (*start)(int handle, std::uint64_t offset, std::uint64_t size) noexcept;
    /// Asks the system to write size bytes from offset to the disk and waits until that writing
    /// is done (sync_file_range on Linux, which promises nothing about the file's metadata or
    /// the device's own cache), or flushes the whole file where the system has no call for a
    /// part.
    int (*wait)(int handle, std::uint64_t offset, std::uint64_t size) noexcept;
    /// Flushes the whole file and waits (fsync or the system's equivalent), as flush_to_disk
    /// does.
    int (*flush)(int handle) noexcept;
    /// The size of a piece.
    std::uint64_t piece;
};

/// The calls each DiskPieces made from now on uses; the system's by default.
[[nodiscard]] DiskCalls& disk_calls() noexcept;

/// Whether an answer of DiskCalls::probe says that the system cannot write parts of the file
/// (EINVAL, ENOSYS, EOPNOTSUPP or ENOTSUP, ESPIPE).
[[nodiscard]] bool not_here(int error) noexcept;

/// Passes a file to the disk piece by piece while it is written, so that the wait for the disk
/// is spread over the writing rather than all at the end; the final flush (finish) is the call
/// flush_to_disk makes, and promises what it promises. What the writer has handed to the
/// system goes on to the disk in pieces of `piece` bytes. On Linux the writing of each piece
/// is started without waiting (sync_file_range), and the writer waits for the piece before
/// it, so that the disk writes one piece while the next is made; these calls start and wait
/// for the writing of the range's data and promise nothing about the file's metadata or the
/// device's own cache. Elsewhere the wait for a piece is the flush of the whole file, and a
/// start does nothing. Where the file does not go to the disk in pieces, the system may still
/// write parts of it on its own before the final flush.
///
/// Before anything is written, the probe asks whether the system can write parts of this file;
/// where it answers that it cannot (not_here), nothing is passed on before the final flush,
/// and any other failure of the probe is kept as an error. A probe interrupted by a signal
/// (EINTR) is asked again, up to three times: on the empty file nothing can be lost. Outside
/// Linux the probe says yes. After that, every failed start, wait or final flush is an error
/// of the disk, EINTR included: an error number seen in the middle of the writing cannot tell
/// a missing call or an interruption from a failed write. The error is kept for check and
/// finish, and no piece is passed on after it, because the system keeps the mark of a failed
/// write to the disk with the open file (shared by the duplicates of its descriptor), and a
/// call that reports it may take it, so that a flush after it, or the same call asked again,
/// through the same open file no longer reports it. The descriptor is closed without a look at
/// the answer of the close.
class DiskPieces {
  public:
    /// The size of a piece by default. Measured with project files of 0.3 to 6 GB on a
    /// solid-state disk: with pieces of 16, 64 and 256 MiB the writing and the final flush take
    /// as long together as one flush at the end did, within the spread of the measurement
    /// (about 5 %); 64 MiB leaves the final flush a short wait with few calls.
    static constexpr std::uint64_t piece = std::uint64_t{64} << 20U;
    /// The pieces the disk may still be writing while the writer goes on.
    static constexpr std::uint64_t lag = 1;

    /// Opens a second handle on the file at path, which the writer has just created and not
    /// written to yet, and asks the probe through it. Without a handle (the file cannot be
    /// opened again) nothing is passed on before the final flush either.
    explicit DiskPieces(const std::filesystem::path& path);
    ~DiskPieces();
    DiskPieces(const DiskPieces&) = delete;
    DiskPieces& operator=(const DiskPieces&) = delete;

    /// The size of this object's pieces (disk_calls when it was made).
    [[nodiscard]] std::uint64_t piece_size() const noexcept { return calls_.piece; }
    /// Whether the file goes to the disk in pieces while it is written; where it does not, the
    /// final flush has all of it.
    [[nodiscard]] bool in_pieces() const noexcept { return in_pieces_; }

    /// Tells that the writer has handed the file's bytes up to position to the system (a
    /// stream flushed). Each piece completed since passes to the disk. A failure is kept for
    /// check; no piece is passed on after one.
    void handed_over(std::uint64_t position) noexcept;

    /// Throws FormatError, as flush_to_disk does, if the probe, a start or a wait failed.
    void check() const;

    /// Writes what the system holds of the file, which the writer has closed, to the disk and
    /// waits (flush_to_disk with this object's descriptor, or with the path where it has
    /// none). Throws FormatError if that or a call before failed.
    void finish(const std::filesystem::path& path);

    /// The bytes up to position after the end of the last piece a wait succeeded for: an
    /// estimate of what the final flush still writes. It does not count bytes written again
    /// before position (the header a writer writes last, at the start of the file).
    [[nodiscard]] std::uint64_t pending(std::uint64_t position) const noexcept {
        return position - waited_;
    }
    /// The bytes handed over whose writing to the disk has not been started.
    [[nodiscard]] std::uint64_t unstarted(std::uint64_t position) const noexcept {
        return position - started_;
    }

  private:
    DiskCalls calls_;
    /// A descriptor of the file; -1 for none.
    int handle_ = -1;
    /// Whether the probe said that the system writes parts of the file.
    bool in_pieces_ = false;
    /// Where the piece whose writing was started last ends, and where the last piece waited for
    /// ends; only a successful wait moves the latter.
    std::uint64_t started_ = 0;
    std::uint64_t waited_ = 0;
    /// The error number of the probe, start or wait that failed; 0 for none.
    int error_ = 0;
};

/// The SHA-256 of a file's content in lower-case hexadecimal, read in pieces of the buffer's
/// size from the start; none where the file cannot be opened or read to its end. progress, if
/// set, hears the bytes read so far after each piece; cancel, if set, is polled before each
/// piece and ProcessCancelled thrown when it is. preprocessing::frame_digest gives this
/// digest.
[[nodiscard]] std::optional<std::string>
read_file_digest(const std::filesystem::path& file, std::vector<char>& buffer,
                 const std::function<void(std::uint64_t bytes)>& progress = {},
                 const std::atomic<bool>* cancel = nullptr);

} // namespace starbench::detail
