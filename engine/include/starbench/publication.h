// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <string_view>

namespace starbench {

/// Called after closing the temporary file, before renaming it to destination. May run on
/// concurrent frame workers. Throwing prevents publication.
using BeforePublish = std::function<void(const std::filesystem::path& temporary,
                                         const std::filesystem::path& destination)>;

/// Publishes a complete sidecar without replacing a file created by another writer.
/// Throws ImageIoError if the name is taken or the write fails.
void write_new_file(const std::filesystem::path& path, std::string_view contents);

} // namespace starbench
