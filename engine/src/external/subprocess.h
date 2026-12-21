// SPDX-License-Identifier: GPL-3.0-or-later

// Running another program as a separate process: the layer under the bridges to external tools.
//
// The program gets its arguments as a vector, never through a shell: on Linux and macOS they are
// the argv of posix_spawn, on Windows they are quoted into the command line by the rules with
// which the C runtime and CommandLineToArgvW split it again. Standard input is empty (the null
// device), standard output and standard error are read line by line on the calling thread while
// the program runs. Of the parent's file descriptors and handles, the program inherits nothing
// but these three.
//
// The program runs in a process group of its own (Linux, macOS) or a job object (Windows), so
// that everything it starts can be stopped with it. When run_subprocess returns or throws, the
// program and every process left in its group or job have ended:
// - when the program ends by itself, whatever it left running in its group or job is killed;
// - on cancellation or when the time limit is reached, the group is sent SIGTERM, and SIGKILL
//   after the grace time to whatever has not ended by then; on Windows the job is terminated at
//   once.
// A process that leaves its group on purpose (setsid, a new process group) is not reached on Linux
// and macOS; a job object on Windows keeps every process started inside it, unless it was created
// to break away.

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::detail {

/// The output streams of a program.
enum class OutputStream { standard_output, standard_error };

/// What to run and how.
struct SubprocessRequest {
    /// The program: an absolute path to an executable file. It is not searched on PATH.
    std::filesystem::path program;
    /// The arguments after the program's name, in UTF-8.
    std::vector<std::string> arguments;
    /// The working directory of the program; empty for that of the calling process.
    std::filesystem::path working_directory;
    /// Environment variables set for the program in addition to the inherited environment (and
    /// replacing inherited ones of the same name), name and value in UTF-8.
    std::vector<std::pair<std::string, std::string>> environment;
    /// The longest the program may run; zero for no limit.
    std::chrono::milliseconds time_limit{0};
    /// How long the program and its group get to end after SIGTERM before SIGKILL (Linux,
    /// macOS).
    std::chrono::milliseconds termination_grace{2000};
    /// Lines longer than this many bytes are split into lines of this length.
    std::size_t line_limit = 4096;
    /// Bytes of the last lines of each stream that the result keeps.
    std::size_t kept_bytes = 64 * 1024;
    /// Receives every line of output, without the line end, on the calling thread, as it comes.
    /// A carriage return ends a line as a line feed does. May be empty. If it throws, the program
    /// is stopped as on cancellation and the exception is passed on.
    std::function<void(OutputStream stream, std::string_view line)> on_line;
    /// Called on the calling thread about every 100 milliseconds while the program runs and has
    /// not been stopped, so that the caller can tell that it is still at work or look at its
    /// own signals. May be empty. If it throws, the program is stopped as on cancellation and
    /// the exception is passed on.
    std::function<void()> on_tick;
    /// Stops the program when another thread sets it. May be null.
    const std::atomic<bool>* cancel = nullptr;
};

/// How a program ended.
enum class SubprocessEnd {
    exited,     ///< It ended by itself with an exit code.
    signalled,  ///< It was ended by a signal it did not expect (Linux, macOS), such as a crash.
    time_limit, ///< It was stopped because it reached the time limit.
    cancelled,  ///< It was stopped because cancellation was requested.
};

struct SubprocessResult {
    SubprocessEnd end = SubprocessEnd::exited;
    /// The exit code, for a program that exited.
    int exit_code = 0;
    /// The signal, for a program ended by a signal.
    int signal = 0;
    /// The last lines of standard output and of standard error, oldest first, at most
    /// kept_bytes of each.
    std::vector<std::string> output_lines;
    std::vector<std::string> error_lines;
    /// Lines that were left out of output_lines and error_lines to keep within kept_bytes.
    std::size_t dropped_lines = 0;
    /// From the start of the program until it ended.
    std::chrono::duration<double> run_time{0.0};
};

/// The program could not be started, or the operating system failed while it ran. The message
/// names the program and the reason.
class SubprocessError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// Runs a program and waits until it and its process group (job) have ended. Throws
/// SubprocessError if it cannot be started, std::invalid_argument for a program path that is not
/// absolute, and what on_line throws.
SubprocessResult run_subprocess(const SubprocessRequest& request);

/// Splits a byte stream into lines as run_subprocess does: a line ends at a line feed, a carriage
/// return, or a carriage return and line feed together; a longer line than the limit is split.
class LineSplitter {
  public:
    explicit LineSplitter(std::size_t line_limit) : limit_(line_limit == 0 ? 1 : line_limit) {}

    /// Adds bytes and calls the function with every line they complete.
    void add(std::string_view bytes, const std::function<void(std::string_view)>& line);
    /// Calls the function with the incomplete last line, if there is one.
    void finish(const std::function<void(std::string_view)>& line);

  private:
    std::size_t limit_;
    std::string pending_;
    bool after_carriage_return_ = false;
};

/// Keeps the last lines of a stream within a number of bytes.
class LineTail {
  public:
    explicit LineTail(std::size_t kept_bytes) : limit_(kept_bytes) {}
    void add(std::string_view line);
    [[nodiscard]] std::vector<std::string> lines() const;
    [[nodiscard]] std::size_t dropped() const noexcept { return dropped_; }

  private:
    std::size_t limit_;
    std::size_t bytes_ = 0;
    std::size_t dropped_ = 0;
    std::deque<std::string> lines_;
};

/// Quotes an argument for a Windows command line so that CommandLineToArgvW and the C runtime
/// give it back unchanged. Exposed for tests on every platform.
[[nodiscard]] std::wstring quote_windows_argument(std::wstring_view argument);

} // namespace starbench::detail
