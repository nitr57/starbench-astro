// SPDX-License-Identifier: GPL-3.0-or-later

#include "io/binary_file.h"

#include "external/sha256.h"
#include "io/format.h"
#include "io/save_progress.h"

#include <starbench/process.h>

#include <algorithm>
#include <cerrno>
#include <ios>
#include <limits>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include <string_view>

namespace starbench::detail {

namespace {

// Gives a clearer message than a failed open for the common cases.
void check_readable_file(const std::filesystem::path& path) {
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (status.type() == std::filesystem::file_type::not_found) {
        throw FormatError("the file does not exist");
    }
    if (status.type() == std::filesystem::file_type::directory) {
        throw FormatError("this is a directory, not a file");
    }
}

constexpr auto max_stream_size =
    static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max());

} // namespace

InputFile::InputFile(const std::filesystem::path& path) {
    check_readable_file(path);
    stream_.open(path, std::ios::in | std::ios::binary);
    if (!stream_) {
        throw FormatError("cannot open the file for reading");
    }
    stream_.seekg(0, std::ios::end);
    const std::streamoff end = stream_.tellg();
    if (!stream_ || end < 0) {
        throw FormatError("cannot determine the size of the file");
    }
    size_ = static_cast<std::uint64_t>(end);
    stream_.seekg(0, std::ios::beg);
}

#ifdef _WIN32
void InputFile::CloseHandle::operator()(void* handle) const noexcept { ::CloseHandle(handle); }
#endif

InputFile InputFile::retained(const std::filesystem::path& path) {
#ifdef _WIN32
    // An ordinary CRT stream on Windows would prevent replacement of the project.
    check_readable_file(path);
    InputFile input;
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        throw FormatError("cannot open the file for reading");
    input.retained_.reset(handle);
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size) || size.QuadPart < 0)
        throw FormatError("cannot determine the size of the file");
    input.size_ = static_cast<std::uint64_t>(size.QuadPart);
    return input;
#else
    return InputFile(path);
#endif
}

void InputFile::read_at(std::uint64_t offset, std::span<std::byte> out) {
    if (offset > size_ || out.size() > size_ - offset) {
        throw FormatError("unexpected end of file");
    }
    if (out.empty()) {
        return;
    }
    if (offset > max_stream_size || out.size() > max_stream_size) {
        throw FormatError("read request too large");
    }
#ifdef _WIN32
    if (retained_) {
        LARGE_INTEGER start{};
        start.QuadPart = static_cast<LONGLONG>(offset);
        if (!SetFilePointerEx(retained_.get(), start, nullptr, FILE_BEGIN))
            throw FormatError("error while seeking in the file");
        while (!out.empty()) {
            const auto part = static_cast<DWORD>(std::min<std::size_t>(out.size(), 64U << 20U));
            DWORD read = 0;
            if (!ReadFile(retained_.get(), out.data(), part, &read, nullptr) || read != part)
                throw FormatError("error while reading the file");
            out = out.subspan(read);
        }
        return;
    }
#endif
    stream_.clear();
    stream_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    stream_.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!stream_ || static_cast<std::uint64_t>(stream_.gcount()) != out.size()) {
        throw FormatError("error while reading the file");
    }
}

unsigned reading_threads() noexcept {
    return std::min(16U, std::max(1U, std::thread::hardware_concurrency()));
}

OutputFile::OutputFile(const std::filesystem::path& path) {
    stream_.open(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!stream_) {
        throw FormatError("cannot create the file");
    }
}

void OutputFile::write(std::span<const std::byte> data) {
    if (data.size() > max_stream_size) {
        throw FormatError("write request too large");
    }
    stream_.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    if (!stream_) {
        throw FormatError("error while writing the file (is the disk full?)");
    }
}

void OutputFile::close() {
    stream_.close();
    if (!stream_) {
        throw FormatError("error while finishing the file (is the disk full?)");
    }
}

namespace {

[[noreturn]] void disk_failure() {
    throw FormatError("cannot write the file to the disk (is the disk full?)");
}

#ifdef _WIN32
int open_for_flush(const std::filesystem::path& path) noexcept {
    int handle = -1;
    // The output stream can still have this file open while pieces are being flushed.
    if (_wsopen_s(&handle, path.c_str(), _O_RDWR | _O_BINARY, _SH_DENYNO, 0) != 0) {
        return -1;
    }
    return handle;
}
#endif

int system_flush(int handle) noexcept {
#ifdef _WIN32
    return _commit(handle) == 0 ? 0 : errno;
#else
    return ::fsync(handle) == 0 ? 0 : errno;
#endif
}

int system_probe(int handle) noexcept {
#if defined(__linux__)
    // On the empty file there is nothing to write: the answer only tells whether the call
    // works for this file. Without a wait it reports no error of an earlier write.
    return ::sync_file_range(handle, 0, 0, SYNC_FILE_RANGE_WRITE) == 0 ? 0 : errno;
#else
    // The wait for a piece is the flush of the whole file, which every system has.
    static_cast<void>(handle);
    return 0;
#endif
}

int system_start(int handle, std::uint64_t offset, std::uint64_t size) noexcept {
#if defined(__linux__)
    return ::sync_file_range(handle, static_cast<off64_t>(offset), static_cast<off64_t>(size),
                             SYNC_FILE_RANGE_WRITE) == 0
               ? 0
               : errno;
#else
    static_cast<void>(handle);
    static_cast<void>(offset);
    static_cast<void>(size);
    return 0;
#endif
}

int system_wait(int handle, std::uint64_t offset, std::uint64_t size) noexcept {
#if defined(__linux__)
    return ::sync_file_range(handle, static_cast<off64_t>(offset), static_cast<off64_t>(size),
                             SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE |
                                 SYNC_FILE_RANGE_WAIT_AFTER) == 0
               ? 0
               : errno;
#else
    static_cast<void>(offset);
    static_cast<void>(size);
    return system_flush(handle);
#endif
}

// The answer of the probe, asked again where a signal interrupted it, up to three times. Only
// the probe is asked again: on the empty file nothing can be lost. Once writing has begun, a
// start, a wait or the final flush that answers EINTR may have taken the mark of a failed write
// with it (a file system may report such a failure as EINTR), so that a second answer of
// success would say nothing; there it is an error like any other.
template <typename Call> int probe_answer(const Call& call) noexcept {
    int error = call();
    for (int retry = 0; error == EINTR && retry < 3; ++retry) {
        error = call();
    }
    return error;
}

} // namespace

bool not_here(int error) noexcept {
#ifdef EOPNOTSUPP
    if (error == EOPNOTSUPP) {
        return true;
    }
#endif
#ifdef ENOTSUP
    if (error == ENOTSUP) {
        return true;
    }
#endif
    return error == EINVAL || error == ENOSYS || error == ESPIPE;
}

void flush_to_disk(const std::filesystem::path& path) {
#ifdef _WIN32
    const int handle = open_for_flush(path);
    const bool flushed = handle >= 0 && _commit(handle) == 0;
    if (handle >= 0) {
        _close(handle);
    }
#else
    // fsync on any descriptor of the file asks for the file's data and size. The close is not
    // checked.
    const int handle = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    const bool flushed = handle >= 0 && ::fsync(handle) == 0;
    if (handle >= 0) {
        ::close(handle);
    }
#endif
    if (!flushed) {
        disk_failure();
    }
}

DiskCalls& disk_calls() noexcept {
    static DiskCalls calls{system_probe, system_start, system_wait, system_flush,
                           DiskPieces::piece};
    return calls;
}

DiskPieces::DiskPieces(const std::filesystem::path& path) : calls_(disk_calls()) {
#ifdef _WIN32
    handle_ = open_for_flush(path);
#else
    handle_ = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
#endif
    if (handle_ >= 0) {
        const int error = probe_answer([&] { return calls_.probe(handle_); });
        in_pieces_ = error == 0;
        if (error != 0 && !not_here(error)) {
            error_ = error;
        }
    }
}

DiskPieces::~DiskPieces() {
    // The answer of the close is not looked at: a failure that only the close reports is lost.
    if (handle_ >= 0) {
#ifdef _WIN32
        _close(handle_);
#else
        ::close(handle_);
#endif
    }
}

void DiskPieces::handed_over(std::uint64_t position) noexcept {
    const std::uint64_t size = calls_.piece;
    if (!in_pieces_ || error_ != 0) {
        // Nothing reaches the disk before the final flush, which has all that is pending.
        started_ = position;
        return;
    }
    while (position - started_ >= size) {
        // Start writing this piece without waiting.
        const int error = calls_.start(handle_, started_, size);
        if (error != 0) {
            error_ = error;
            return;
        }
        started_ += size;
    }
    // Wait for the pieces started before the last few, which the disk has had meanwhile.
    while (started_ - waited_ > lag * size) {
        const int error = calls_.wait(handle_, waited_, size);
        if (error != 0) {
            // A flush after it through this open file may no longer report it.
            error_ = error;
            return;
        }
        waited_ += size;
    }
}

void DiskPieces::check() const {
    if (error_ != 0) {
        disk_failure();
    }
}

void DiskPieces::finish(const std::filesystem::path& path) {
    check();
    if (handle_ < 0) {
        flush_to_disk(path);
    } else if (calls_.flush(handle_) != 0) {
        disk_failure();
    }
}

std::optional<std::string>
read_file_digest(const std::filesystem::path& file, std::vector<char>& buffer,
                 const std::function<void(std::uint64_t bytes)>& progress,
                 const std::atomic<bool>* cancel) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    Sha256 digest;
    std::uint64_t read = 0;
    while (stream) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            throw ProcessCancelled();
        }
        stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = stream.gcount();
        if (count > 0) {
            digest.add(std::string_view(buffer.data(), static_cast<std::size_t>(count)));
            read += static_cast<std::uint64_t>(count);
            if (progress) {
                progress(read);
            }
        }
    }
    if (!stream.eof()) {
        return std::nullopt;
    }
    return digest.hex_digest();
}

std::optional<std::string> written_file_digest(const std::filesystem::path& file,
                                               std::uint64_t bytes, SaveProgress& progress,
                                               double done, double left) {
    std::vector<char> buffer(std::size_t{1} << 20U);
    const double size = std::max(1.0, static_cast<double>(bytes));
    const double cost = size * save_cost::digest();
    return read_file_digest(
        file, buffer,
        [&](std::uint64_t read) {
            const double share = std::min(1.0, static_cast<double>(read) / size);
            progress.report(done + share * cost, left + (1.0 - share) * cost);
        },
        progress.context().cancel);
}

} // namespace starbench::detail
