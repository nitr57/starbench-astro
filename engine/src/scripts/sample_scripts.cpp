// SPDX-License-Identifier: GPL-3.0-or-later

// The sample scripts that come with Starbench (starbench/scripts.h): the files of
// scripts/samples, embedded as text (engine/CMakeLists.txt), and their copying into a script
// folder.

#include "io/format.h"
#include "kernels/finishing.py.h"
#include "scripts/script_internal.h"

#include <starbench/scripts.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <system_error>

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
#include <unistd.h>
#endif

namespace starbench {

namespace {

constexpr std::array samples{
    SampleScript{"finishing.py", kernels::finishing},
};

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

/// The text of the file, or nothing when it cannot be read.
std::optional<std::string> file_text(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    std::string text{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    if (stream.bad()) {
        return std::nullopt;
    }
    return text;
}

/// Whether something has the name: a file, a folder or a symbolic link, also one that points
/// nowhere. A name that cannot be looked at counts as there.
bool name_taken(const std::filesystem::path& file) {
    std::error_code error;
    const std::filesystem::file_status status = std::filesystem::symlink_status(file, error);
    if (error) {
        return status.type() != std::filesystem::file_type::not_found;
    }
    return std::filesystem::exists(status);
}

/// A name for the partial file that nothing in the folder has yet.
std::filesystem::path partial_name(const std::filesystem::path& file) {
    std::random_device device;
    const std::uint64_t value =
        (static_cast<std::uint64_t>(device()) << 32U) ^ static_cast<std::uint64_t>(device());
    std::array<char, 16> digits{};
    const auto end = std::to_chars(digits.data(), digits.data() + digits.size(), value, 16).ptr;
    return file.parent_path() /
           ("." + path_text(file.filename()) + "." + std::string(digits.data(), end) + ".new");
}

/// Makes the file, which must not exist (a symbolic link of that name counts), and writes the
/// text into it. False when the name is taken; throws ScriptError when the writing fails.
bool create_exclusively(const std::filesystem::path& file, std::string_view text,
                        const std::function<ScriptError(const std::string&)>& failed) {
#ifdef _WIN32
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS) {
            return false;
        }
        throw failed(std::system_category().message(static_cast<int>(code)));
    }
    bool written = true;
    std::size_t done = 0;
    while (written && done < text.size()) {
        const auto part = static_cast<DWORD>(std::min<std::size_t>(text.size() - done, 1U << 20U));
        DWORD count = 0;
        written = WriteFile(handle, text.data() + done, part, &count, nullptr) != 0 && count > 0;
        done += count;
    }
    written = CloseHandle(handle) != 0 && written;
#else
    const int descriptor =
        ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (descriptor < 0) {
        const int code = errno;
        if (code == EEXIST) {
            return false;
        }
        throw failed(std::generic_category().message(code));
    }
    bool written = true;
    std::size_t done = 0;
    while (written && done < text.size()) {
        const ::ssize_t count = ::write(descriptor, text.data() + done, text.size() - done);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        written = count > 0;
        done += written ? static_cast<std::size_t>(count) : 0;
    }
    written = ::close(descriptor) == 0 && written;
#endif
    if (!written) {
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
        throw failed("the file could not be written");
    }
    return true;
}

/// Writes the text as the new file; through a file whose name begins with a dot, which no load
/// of the folder reads, so that the folder never holds half a script. Neither file replaces
/// anything: the partial file is made only where nothing has its name, and it takes the final
/// name in one step that fails if something has that name meanwhile. False when the final name
/// was taken meanwhile; that file is left as it is.
bool write_sample_script(const std::filesystem::path& file, std::string_view text) {
    const auto failed = [&](const std::string& reason) {
        return ScriptError("The sample script " + path_text(file) +
                           " could not be written: " + reason);
    };
    std::filesystem::path partial;
    for (int attempt = 0;; ++attempt) {
        if (attempt == 16) {
            throw failed("no name for the partial file was free");
        }
        const auto& seams = detail::sample_script_seams();
        partial = seams.partial_name ? seams.partial_name(file) : partial_name(file);
        if (create_exclusively(partial, text, failed)) {
            break;
        }
    }
    if (const auto& before = detail::sample_script_seams().before_install) {
        before(file);
    }
    try {
        detail::rename_without_replacing(partial, file);
    } catch (const detail::FormatError& error) {
        std::error_code ignored;
        std::filesystem::remove(partial, ignored);
        if (name_taken(file)) {
            return false;
        }
        throw failed(error.what());
    }
    return true;
}

} // namespace

detail::SampleScriptSeams& detail::sample_script_seams() {
    static SampleScriptSeams seams;
    return seams;
}

std::span<const SampleScript> sample_scripts() { return samples; }

SampleScriptsAdded add_sample_scripts(const std::filesystem::path& folder) {
    if (folder.empty()) {
        throw ScriptError("There is no script folder to add the sample scripts to.");
    }
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) {
        throw ScriptError("The script folder " + path_text(folder) +
                          " could not be made: " + error.message());
    }
    SampleScriptsAdded result;
    for (const SampleScript& sample : samples) {
        const std::filesystem::path file = folder / sample.file_name;
        const std::string name(sample.file_name);
        if (!name_taken(file) && write_sample_script(file, sample.text)) {
            result.added.push_back(name);
            continue;
        }
        // A symbolic link is not followed: it is the user's, whatever it points to.
        std::error_code link_error;
        const std::optional<std::string> text =
            std::filesystem::is_symlink(file, link_error) ? std::nullopt : file_text(file);
        if (text && *text == sample.text) {
            result.present.push_back(name);
        } else {
            result.kept.push_back(name);
        }
    }
    return result;
}

} // namespace starbench
