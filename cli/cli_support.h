// SPDX-License-Identifier: GPL-3.0-or-later

// What the commands of the command-line program share across its source files: the error of a
// wrong command line, paths from arguments, the device of --device, the flag that Ctrl-C sets and
// the star catalogue of the plate solving. Defined in main.cpp.

#pragma once

#include <starbench/gpu.h>
#include <starbench/process_declaration.h>
#include <starbench/star_catalogue.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace starbench::cli {

/// A mistake in the command line. Reported with the usage text of the command and exit code 2.
class UsageError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// The usage text of a command, as --help prints it.
void print_command_usage(std::ostream& out, std::string_view command);

/// A path from an argument (UTF-8 on Windows, the native encoding elsewhere), and back.
[[nodiscard]] std::filesystem::path path_from_argument(const std::string& argument);
[[nodiscard]] std::string path_text(const std::filesystem::path& path);

/// The GPU device of a --device value: nothing for "cpu", the device of the automatic choice for
/// "gpu", that of the index for "gpu:<index>". Throws UsageError for another value and
/// std::runtime_error, with a hint at the devices command, for a device that cannot be opened.
[[nodiscard]] std::optional<GpuDevice> device_option(std::string_view text);

/// The flag that SIGINT and SIGTERM set from now on, for ExecutionContext::cancel.
[[nodiscard]] const std::atomic<bool>* interruption_flag();

/// Whether standard error is a terminal, where progress is shown on one line that is rewritten.
[[nodiscard]] bool error_stream_is_terminal();

/// The parameters of a declaration, as describe lists them, each named by its identifier.
void write_parameters(std::ostream& out, const ProcessDeclaration& declaration);

/// The star catalogue of the plate solving as 'solve' opens it: the local folder (--local, by
/// default the downloaded catalogue), the cache (--cache, by default the standard one) and, unless
/// offline, the online services through curl, at most bulk_limit megabytes of the files of Gaia
/// DR3 for bulk download (--bulk-limit, by default as 'solve'). Throws UsageError for a wrong
/// value.
[[nodiscard]] std::unique_ptr<StarCatalogue>
command_line_catalogue(const std::optional<std::string>& local,
                       const std::optional<std::string>& cache, bool offline,
                       const std::optional<std::string>& bulk_limit);

} // namespace starbench::cli
