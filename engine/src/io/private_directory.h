// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <system_error>

#ifndef _WIN32
#include <cerrno>
#include <sys/stat.h>
#endif

namespace starbench::detail {

/// Create a new directory for image samples. Never reuse an existing path. On POSIX the
/// directory must be private from the first instant, even under a shared temporary folder.
/// On Windows inherit the access controls of the selected parent.
[[nodiscard]] inline bool create_private_directory(const std::filesystem::path& path,
                                                   std::error_code& error) {
#ifdef _WIN32
    if (std::filesystem::create_directory(path, error)) {
        return true;
    }
    if (!error) {
        error = std::make_error_code(std::errc::file_exists);
    }
#else
    if (::mkdir(path.c_str(), 0700) == 0) {
        error.clear();
        return true;
    }
    error.assign(errno, std::generic_category());
#endif
    return false;
}

} // namespace starbench::detail
