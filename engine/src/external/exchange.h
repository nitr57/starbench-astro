// SPDX-License-Identifier: GPL-3.0-or-later

// The files that a bridge exchanges with its external program: a temporary folder of its own,
// the input written in the format the program needs, and the result read back and checked.

#pragma once

#include <starbench/image.h>
#include <starbench/sample_range.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace starbench::detail {

/// A new, empty folder in the system's temporary directory, named
/// "starbench-<purpose>-<random part>". On Linux and macOS only the user can read it; on Windows
/// it has the rights of the temporary directory, which is the user's own. It is removed with
/// everything in it when the object is destroyed, also after a failure or a cancellation; a file
/// that cannot be removed then (still open in a program that did not end) is left behind.
class ExchangeFolder {
  public:
    /// Throws ProcessError if the folder cannot be created.
    explicit ExchangeFolder(std::string_view purpose);
    ExchangeFolder(const ExchangeFolder&) = delete;
    ExchangeFolder& operator=(const ExchangeFolder&) = delete;
    ExchangeFolder(ExchangeFolder&&) = delete;
    ExchangeFolder& operator=(ExchangeFolder&&) = delete;
    ~ExchangeFolder();

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    /// A path in the folder.
    [[nodiscard]] std::filesystem::path file(std::string_view name) const { return path_ / name; }

  private:
    std::filesystem::path path_;
};

/// The directory in which exchange folders are made: the system's temporary directory, unless a
/// test chose another with set_exchange_parent.
[[nodiscard]] std::filesystem::path exchange_parent();

/// Makes exchange folders in another directory, for tests; an empty path goes back to the
/// system's temporary directory.
void set_exchange_parent(const std::filesystem::path& directory);

/// How the input is handed to a program.
struct ExchangeInput {
    /// Whether samples outside 0 to 1 are limited to that range first, and NaN set to 0, for a
    /// program that needs samples in that range.
    bool limit_to_unit_range = false;
};

/// Writes the image as a FITS file of 32-bit floating-point samples, with its header keywords.
/// Returns what limit_to_unit_range limited, counted in the same pass (SampleRangeCount: the
/// samples above 1 and below 0 with the extremes, the infinite ones and those without a value);
/// nothing without it. Throws ProcessError naming the tool if the file cannot be written.
SampleRangeCount write_exchange_input(const Image& image, const std::filesystem::path& file,
                                      const ExchangeInput& how, std::string_view tool);

/// Reads the result a program wrote and checks it: the file exists and is an image that can be
/// read, with the width, height and number of channels of the input. The result gets the
/// input's metadata (header keywords and ICC profile), since programs drop or change some of
/// them. Throws ProcessError naming the tool and what is wrong; details are added to the message
/// of a missing file (such as the program's last messages).
[[nodiscard]] Image read_exchange_result(const std::filesystem::path& file, const Image& input,
                                         std::string_view tool, std::string_view details = {});

} // namespace starbench::detail
