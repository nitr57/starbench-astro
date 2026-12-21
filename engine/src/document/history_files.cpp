// SPDX-License-Identifier: GPL-3.0-or-later

#include "document/history_files.h"

#include "io/private_directory.h"

#include <starbench/history.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <fstream>
#include <ios>
#include <limits>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#endif
#endif

namespace starbench {

std::size_t physical_memory() noexcept {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) != 0) {
        return static_cast<std::size_t>(status.ullTotalPhys);
    }
    return 0;
#elif defined(__APPLE__)
    std::uint64_t bytes = 0;
    std::size_t size = sizeof(bytes);
    if (sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) == 0) {
        return static_cast<std::size_t>(bytes);
    }
    return 0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page_size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_size > 0) {
        return static_cast<std::size_t>(pages) * static_cast<std::size_t>(page_size);
    }
    return 0;
#endif
}

std::size_t default_history_memory_budget() noexcept {
    const std::size_t memory = physical_memory();
    return memory > 0 ? memory / 4 : std::size_t{2} << 30U;
}

namespace detail {

namespace {

constexpr std::string_view image_extension = ".raw";
constexpr std::string_view lock_extension = ".lock";

/// Most bytes passed to one read or write of a stream.
constexpr std::size_t chunk_bytes = std::size_t{64} << 20U;

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::string system_message(int code) { return std::generic_category().message(code); }

std::string unique_part() {
    std::random_device device;
    const std::uint64_t random =
        (static_cast<std::uint64_t>(device()) << 32U) ^ static_cast<std::uint64_t>(device());
#ifdef _WIN32
    const auto process = static_cast<unsigned long>(GetCurrentProcessId());
#else
    const auto process = static_cast<unsigned long>(getpid());
#endif
    std::ostringstream text;
    text << process << '-' << std::hex << random;
    return text.str();
}

/// Whether a name is one ProcessDirectory gives: the prefix, the digits of a process and the
/// hexadecimal digits of unique_part. Folders named otherwise are someone else's and are left
/// alone, whatever they begin with.
bool is_process_directory_name(std::string_view name) {
    if (!name.starts_with(process_directory_prefix)) {
        return false;
    }
    name.remove_prefix(process_directory_prefix.size());
    const std::size_t dash = name.find('-');
    if (dash == std::string_view::npos || dash == 0 || dash + 1 == name.size() ||
        name.size() - dash - 1 > 16) {
        return false;
    }
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    return std::all_of(name.begin(), name.begin() + static_cast<std::ptrdiff_t>(dash), digit) &&
           std::all_of(name.begin() + static_cast<std::ptrdiff_t>(dash) + 1, name.end(),
                       [&](char c) { return digit(c) || (c >= 'a' && c <= 'f'); });
}

bool is_image_file(const std::filesystem::path& file) {
    if (file.extension().u8string() !=
        std::u8string(image_extension.begin(), image_extension.end())) {
        return false;
    }
    const std::u8string stem = file.stem().u8string();
    return !stem.empty() && std::all_of(stem.begin(), stem.end(),
                                        [](char8_t c) { return c >= u8'0' && c <= u8'9'; });
}

/// Removes the image files in a process directory, then the directory if it is empty.
void remove_directory(const std::filesystem::path& directory) noexcept {
    try {
        std::error_code error;
        if (!std::filesystem::is_directory(directory, error)) {
            return;
        }
        std::vector<std::filesystem::path> files;
        for (auto entry = std::filesystem::directory_iterator(directory, error);
             !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
            if (is_image_file(entry->path())) {
                files.push_back(entry->path());
            }
        }
        for (const auto& file : files) {
            std::filesystem::remove(file, error);
        }
        std::filesystem::remove(directory, error);
    } catch (...) {
        // Only memory can run out here; whatever was not removed stays for a later cleanup.
    }
}

bool is_folder(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_directory(path, error);
}

} // namespace

ProcessDirectory::ProcessDirectory(const std::filesystem::path& parent) {
    std::error_code error;
    std::filesystem::create_directories(parent, error);
    if (error) {
        throw std::runtime_error("The history folder " + path_text(parent) +
                                 " cannot be created: " + error.message() + ".");
    }
    for (int attempt = 0; attempt < 16; ++attempt) {
        const std::string name = std::string(process_directory_prefix) + unique_part();
        const std::filesystem::path directory = parent / name;
        const std::filesystem::path lock = parent / (name + std::string(lock_extension));
#ifdef _WIN32
        HANDLE handle =
            CreateFileW(lock.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            const DWORD code = GetLastError();
            if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS) {
                continue;
            }
            throw std::runtime_error(
                "The history folder " + path_text(parent) +
                " cannot be used: " + std::system_category().message(static_cast<int>(code)) + ".");
        }
        lock_ = handle;
#else
        const int descriptor = ::open(lock.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (descriptor < 0) {
            const int code = errno;
            if (code == EEXIST) {
                continue;
            }
            throw std::runtime_error("The history folder " + path_text(parent) +
                                     " cannot be used: " + system_message(code) + ".");
        }
        if (::flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
            const int code = errno;
            ::close(descriptor);
            if (code == EWOULDBLOCK || code == EAGAIN) {
                // Another process took the new file for a leftover in the moment before it was
                // locked; start again with another name.
                continue;
            }
            throw std::runtime_error("The history folder " + path_text(parent) +
                                     " cannot be used, because its files cannot be locked: " +
                                     system_message(code) + ".");
        }
        struct stat opened {};
        struct stat named {};
        if (::fstat(descriptor, &opened) != 0 || ::stat(lock.c_str(), &named) != 0 ||
            opened.st_ino != named.st_ino || opened.st_dev != named.st_dev) {
            // The file was removed as a leftover before it was locked; start again.
            ::close(descriptor);
            continue;
        }
        lock_ = descriptor;
#endif
        lock_path_ = lock;
        if (!create_private_directory(directory, error)) {
            const std::string reason = error.message();
#ifdef _WIN32
            CloseHandle(static_cast<HANDLE>(lock_));
            lock_ = nullptr;
#else
            std::filesystem::remove(lock_path_, error);
            ::close(lock_);
            lock_ = -1;
#endif
            throw std::runtime_error("The history folder " + path_text(parent) +
                                     " cannot be used: " + reason + ".");
        }
        path_ = directory;
        return;
    }
    throw std::runtime_error("The history folder " + path_text(parent) +
                             " cannot be used: no new name could be found for the files of this "
                             "program in it.");
}

ProcessDirectory::~ProcessDirectory() {
    remove_directory(path_);
#ifdef _WIN32
    if (lock_ != nullptr) {
        // The file was opened to be deleted when it is closed.
        CloseHandle(static_cast<HANDLE>(lock_));
    }
#else
    if (lock_ >= 0) {
        // Removed while still locked, so that no other process can lock it in between.
        std::error_code error;
        std::filesystem::remove(lock_path_, error);
        ::close(lock_);
    }
#endif
}

std::filesystem::path ProcessDirectory::file(std::uint64_t number) const {
    return path_ / (std::to_string(number) + std::string(image_extension));
}

std::size_t remove_leftovers(const std::filesystem::path& parent) noexcept {
    std::size_t removed = 0;
    try {
        std::error_code error;
        std::set<std::string> names;
        for (auto entry = std::filesystem::directory_iterator(parent, error);
             !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
            const std::u8string file_name = entry->path().filename().u8string();
            std::string name(file_name.begin(), file_name.end());
            if (name.ends_with(lock_extension)) {
                name.resize(name.size() - lock_extension.size());
            }
            if (!is_process_directory_name(name)) {
                continue;
            }
            names.insert(name);
        }
        for (const std::string& name : names) {
            const std::filesystem::path directory =
                parent / std::filesystem::path(std::u8string(name.begin(), name.end()));
            std::filesystem::path lock = directory;
            lock += std::string(lock_extension);
#ifdef _WIN32
            HANDLE handle = CreateFileW(lock.c_str(), GENERIC_READ | DELETE, 0, nullptr,
                                        OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            if (handle == INVALID_HANDLE_VALUE) {
                const DWORD code = GetLastError();
                if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
                    // Held open by a running process.
                    continue;
                }
                // No lock file: its owner has ended.
                if (is_folder(directory)) {
                    remove_directory(directory);
                    removed += is_folder(directory) ? 0U : 1U;
                }
                continue;
            }
            const bool had_directory = is_folder(directory);
            remove_directory(directory);
            removed += had_directory && !is_folder(directory) ? 1U : 0U;
            // Deletes the lock file, which was opened to be deleted when it is closed.
            CloseHandle(handle);
#else
            const int descriptor = ::open(lock.c_str(), O_RDWR | O_CLOEXEC);
            if (descriptor < 0) {
                if (errno != ENOENT) {
                    continue;
                }
                // No lock file: its owner has ended (a running process creates its lock file
                // before its directory and removes it after).
                if (is_folder(directory)) {
                    remove_directory(directory);
                    removed += is_folder(directory) ? 0U : 1U;
                }
                continue;
            }
            if (::flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
                // Locked by a running process.
                ::close(descriptor);
                continue;
            }
            const bool had_directory = is_folder(directory);
            remove_directory(directory);
            removed += had_directory && !is_folder(directory) ? 1U : 0U;
            std::filesystem::remove(lock, error);
            ::close(descriptor);
#endif
        }
    } catch (...) {
        // Only memory can run out here; what was not removed stays for a later cleanup.
    }
    return removed;
}

void write_samples(const std::filesystem::path& file, const Image& image) {
    const auto failure = [&](const char* what, int code) {
        return std::runtime_error("the file " + path_text(file) + " " + what +
                                  (code != 0 ? ": " + system_message(code) : std::string()));
    };
    errno = 0;
    std::ofstream stream(file, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!stream) {
        throw failure("cannot be created", errno);
    }
    const auto* data = reinterpret_cast<const char*>(image.samples().data());
    std::size_t left = image.samples().size_bytes();
    while (left > 0) {
        const std::size_t part = std::min(left, chunk_bytes);
        errno = 0;
        stream.write(data, static_cast<std::streamsize>(part));
        if (!stream) {
            throw failure("cannot be written", errno);
        }
        data += part;
        left -= part;
    }
    errno = 0;
    stream.close();
    if (stream.fail()) {
        throw failure("cannot be written", errno);
    }
}

Image read_samples(const std::filesystem::path& file, std::size_t width, std::size_t height,
                   std::size_t channels) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error) {
        throw std::runtime_error("the file " + path_text(file) +
                                 " cannot be found: " + error.message());
    }
    const std::size_t expected = width * height * channels * sizeof(float);
    if (size != expected) {
        throw std::runtime_error("the file " + path_text(file) + " has " + std::to_string(size) +
                                 " bytes instead of " + std::to_string(expected));
    }
    Image image = Image::uninitialized(width, height, channels);
    errno = 0;
    std::ifstream stream(file, std::ios::in | std::ios::binary);
    if (!stream) {
        const int code = errno;
        throw std::runtime_error("the file " + path_text(file) + " cannot be opened" +
                                 (code != 0 ? ": " + system_message(code) : std::string()));
    }
    auto* data = reinterpret_cast<char*>(image.samples().data());
    std::size_t left = expected;
    while (left > 0) {
        const std::size_t part = std::min(left, chunk_bytes);
        stream.read(data, static_cast<std::streamsize>(part));
        if (static_cast<std::size_t>(stream.gcount()) != part) {
            throw std::runtime_error("the file " + path_text(file) + " ends early");
        }
        data += part;
        left -= part;
    }
    return image;
}

std::error_code remove_file(const std::filesystem::path& file) noexcept {
    std::error_code error;
    std::filesystem::remove(file, error);
    return error;
}

} // namespace detail

} // namespace starbench
