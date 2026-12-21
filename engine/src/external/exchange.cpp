// SPDX-License-Identifier: GPL-3.0-or-later

#include "external/exchange.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <random>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <cerrno>
// mkdtemp: POSIX declares it in stdlib.h, macOS in unistd.h.
#include <stdlib.h>
#include <unistd.h>
#endif

namespace starbench::detail {

namespace {

std::mutex parent_mutex;
std::filesystem::path parent_override;

std::string size_text(std::size_t width, std::size_t height, std::size_t channels) {
    return std::to_string(width) + " x " + std::to_string(height) + " pixels with " +
           std::to_string(channels) + (channels == 1 ? " channel" : " channels");
}

} // namespace

std::filesystem::path exchange_parent() {
    {
        const std::lock_guard lock(parent_mutex);
        if (!parent_override.empty()) {
            return parent_override;
        }
    }
    std::error_code error;
    std::filesystem::path directory = std::filesystem::temp_directory_path(error);
    if (error) {
        throw ProcessError("There is no temporary directory for the files of external tools: " +
                           error.message());
    }
    return directory;
}

void set_exchange_parent(const std::filesystem::path& directory) {
    const std::lock_guard lock(parent_mutex);
    parent_override = directory;
}

ExchangeFolder::ExchangeFolder(std::string_view purpose) {
    const std::filesystem::path parent = exchange_parent();
    const std::string prefix = "starbench-" + std::string(purpose) + "-";
#ifdef _WIN32
    // The temporary directory of a Windows user is the user's own.
    std::random_device device;
    std::mt19937_64 random((static_cast<std::uint64_t>(device()) << 32U) ^
                           static_cast<std::uint64_t>(device()));
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::filesystem::path candidate = parent / (prefix + std::to_string(random()));
        std::error_code error;
        if (std::filesystem::create_directory(candidate, error)) {
            path_ = candidate;
            return;
        }
        if (error) {
            throw ProcessError("Could not create a temporary folder in " + parent.string() + ": " +
                               error.message());
        }
    }
    throw ProcessError("Could not create a temporary folder in " + parent.string());
#else
    // mkdtemp makes the folder with a unique name, readable by the user only, in one step.
    const std::string pattern = (parent / (prefix + "XXXXXX")).string();
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back('\0');
    if (::mkdtemp(name.data()) == nullptr) {
        throw ProcessError("Could not create a temporary folder in " + parent.string() + ": " +
                           std::generic_category().message(errno));
    }
    path_ = std::filesystem::path(name.data());
#endif
}

ExchangeFolder::~ExchangeFolder() {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
}

SampleRangeCount write_exchange_input(const Image& image, const std::filesystem::path& file,
                                      const ExchangeInput& how, std::string_view tool) {
    SaveOptions options;
    options.format = FileFormat::fits;
    options.sample_format = SampleFormat::float32;
    SampleRangeCount limited;
    try {
        if (how.limit_to_unit_range) {
            Image copy = image;
            for (float& sample : copy.samples()) {
                if (!(sample >= 0.0F && sample <= 1.0F)) {
                    limited.count(sample);
                    sample = std::isnan(sample) ? 0.0F : std::clamp(sample, 0.0F, 1.0F);
                }
            }
            save_image(copy, file, options);
        } else {
            save_image(image, file, options);
        }
    } catch (const ImageIoError& error) {
        throw ProcessError("The image could not be written for " + std::string(tool) + ": " +
                           error.what());
    }
    return limited;
}

Image read_exchange_result(const std::filesystem::path& file, const Image& input,
                           std::string_view tool, std::string_view details) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) {
        // As UTF-8, like every message: string() would be in the system's code page on Windows.
        const std::u8string name = file.filename().u8string();
        std::string message = std::string(tool) + " ended without writing its result (" +
                              std::string(name.begin(), name.end()) + ").";
        if (!details.empty()) {
            message += " " + std::string(details);
        }
        throw ProcessError(message + " The image is unchanged.");
    }
    Image result;
    try {
        result = load_image(file);
    } catch (const ImageIoError& problem) {
        throw ProcessError(std::string(tool) + " wrote a result that Starbench cannot read (" +
                           problem.what() + "). The image is unchanged.");
    }
    if (result.width() != input.width() || result.height() != input.height() ||
        result.channels() != input.channels()) {
        throw ProcessError(std::string(tool) + " returned an image of " +
                           size_text(result.width(), result.height(), result.channels()) +
                           " for an image of " +
                           size_text(input.width(), input.height(), input.channels()) +
                           "; Starbench does not use it. The image is unchanged.");
    }
    result.metadata() = input.metadata();
    return result;
}

} // namespace starbench::detail
