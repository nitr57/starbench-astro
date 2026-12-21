// SPDX-License-Identifier: GPL-3.0-or-later

// The subprocess layer under the bridges (external/subprocess.h), driven with the fake tool:
// arguments, environment and working directory reach the program unchanged; output arrives line
// by line within its limits; exit codes, signals, the time limit and cancellation; the whole
// process group ends, grandchildren included; and nothing but the standard streams is inherited.

#include "external_test_support.h"
#include "test_support.h"

#include "external/subprocess.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::detail::LineSplitter;
using starbench::detail::LineTail;
using starbench::detail::OutputStream;
using starbench::detail::quote_windows_argument;
using starbench::detail::run_subprocess;
using starbench::detail::SubprocessEnd;
using starbench::detail::SubprocessError;
using starbench::detail::SubprocessRequest;
using starbench::detail::SubprocessResult;
using starbench::test::fake_tool_program;
using starbench::test::file_lines;

namespace {

/// A request to run the fake tool with plain actions.
SubprocessRequest fake(std::vector<std::string> actions) {
    SubprocessRequest request;
    request.program = fake_tool_program();
    request.arguments = {"--fake"};
    request.arguments.insert(request.arguments.end(), actions.begin(), actions.end());
    return request;
}

long long read_id(const std::filesystem::path& file) {
    // The grandchild's id is written before the program goes on; wait for it briefly in case the
    // program was stopped while writing it.
    for (int attempt = 0; attempt < 100; ++attempt) {
        const auto lines = file_lines(file);
        if (!lines.empty() && !lines.front().empty()) {
            return std::stoll(lines.front());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return -1;
}

} // namespace

TEST_CASE("subprocess: arguments arrive unchanged, spaces, quotes and backslashes included",
          "[external][subprocess]") {
    const std::vector<std::string> arguments{
        "plain",  "with space",  "two  spaces",    "\"quoted\"",
        "it's",   "back\\slash", "trailing\\",     "\\\\server\\x",
        "a\\\"b", "tab\there",   "semicolon;echo", "$(not expanded)",
        "`not`",  "*",           "|>&<",           "\xc3\xa9t\xc3\xa9 \xe2\x98\x85",
        "-dash",  "%PATH%"};
    SubprocessRequest request = fake({"--print-arguments"});
    request.arguments.insert(request.arguments.end(), arguments.begin(), arguments.end());
    const SubprocessResult result = run_subprocess(request);
    REQUIRE(result.end == SubprocessEnd::exited);
    CHECK(result.exit_code == 0);
    std::vector<std::string> expected{"[--print-arguments]"};
    for (const std::string& argument : arguments) {
        expected.push_back("[" + argument + "]");
    }
    CHECK(result.output_lines == expected);

    // An empty argument stays an argument.
    request = fake({"--print-arguments", "", "x"});
    CHECK(run_subprocess(request).output_lines ==
          std::vector<std::string>{"[--print-arguments]", "[]", "[x]"});
}

TEST_CASE("subprocess: environment additions, working directory and standard input",
          "[external][subprocess]") {
    starbench::test::set_environment("STARBENCH_SUBPROCESS_TEST_INHERITED", "inherited");
    starbench::test::set_environment("STARBENCH_SUBPROCESS_TEST_REPLACED", "old");
    SubprocessRequest request =
        fake({"--print-environment", "STARBENCH_SUBPROCESS_TEST_INHERITED", "--print-environment",
              "STARBENCH_SUBPROCESS_TEST_REPLACED", "--print-environment",
              "STARBENCH_SUBPROCESS_TEST_ADDED", "--print-directory"});
    request.environment = {{"STARBENCH_SUBPROCESS_TEST_REPLACED", "new value"},
                           {"STARBENCH_SUBPROCESS_TEST_ADDED", "a = b; c"}};
    const std::filesystem::path directory =
        starbench::test::fresh_directory("subprocess directory with spaces");
    request.working_directory = directory;
    const SubprocessResult result = run_subprocess(request);
    REQUIRE(result.output_lines.size() == 4);
    CHECK(result.output_lines[0] == "inherited");
    CHECK(result.output_lines[1] == "new value");
    CHECK(result.output_lines[2] == "a = b; c");
    CHECK(std::filesystem::equivalent(result.output_lines[3], directory));
    starbench::test::unset_environment("STARBENCH_SUBPROCESS_TEST_INHERITED");
    starbench::test::unset_environment("STARBENCH_SUBPROCESS_TEST_REPLACED");

    // Without a working directory, the program runs in that of the calling process.
    const SubprocessResult here = run_subprocess(fake({"--print-directory"}));
    REQUIRE(here.output_lines.size() == 1);
    CHECK(std::filesystem::equivalent(here.output_lines[0], std::filesystem::current_path()));
}

TEST_CASE("subprocess: output arrives line by line on the calling thread",
          "[external][subprocess]") {
    SubprocessRequest request = fake({"--print", "first", "--print-error", "problem", "--print-raw",
                                      "a\rb\r\nc\n\nd", "--print-raw", "unfinished"});
    std::vector<std::pair<OutputStream, std::string>> seen;
    const auto caller = std::this_thread::get_id();
    bool other_thread = false;
    request.on_line = [&](OutputStream stream, std::string_view line) {
        seen.emplace_back(stream, std::string(line));
        other_thread = other_thread || std::this_thread::get_id() != caller;
    };
    const SubprocessResult result = run_subprocess(request);
    CHECK_FALSE(other_thread);
    CHECK(result.output_lines ==
          std::vector<std::string>{"first", "a", "b", "c", "", "dunfinished"});
    CHECK(result.error_lines == std::vector<std::string>{"problem"});
    std::vector<std::string> output;
    for (const auto& [stream, line] : seen) {
        if (stream == OutputStream::standard_output) {
            output.push_back(line);
        }
    }
    CHECK(output == result.output_lines);
    CHECK(result.dropped_lines == 0);
}

TEST_CASE("subprocess: long lines are split and only the last lines are kept",
          "[external][subprocess]") {
    SubprocessRequest request = fake({"--lines", "2000", "100"});
    request.line_limit = 40;
    request.kept_bytes = 1000;
    std::size_t delivered = 0;
    request.on_line = [&](OutputStream /*stream*/, std::string_view line) {
        CHECK(line.size() <= 40);
        ++delivered;
    };
    const SubprocessResult result = run_subprocess(request);
    // Every line of 100 bytes becomes lines of 40, 40 and 20 bytes.
    CHECK(delivered == 6000);
    std::size_t bytes = 0;
    for (const std::string& line : result.output_lines) {
        bytes += line.size() + 1;
    }
    CHECK(bytes <= 1000);
    CHECK(result.output_lines.size() + result.dropped_lines == 6000);
    REQUIRE_FALSE(result.output_lines.empty());
    // The last line of 100 bytes ('a' + 1999 % 26) ends the output.
    CHECK(result.output_lines.back() == std::string(20, static_cast<char>('a' + 1999 % 26)));
}

TEST_CASE("subprocess: exit codes, crashes and programs that cannot start",
          "[external][subprocess]") {
    const SubprocessResult exited = run_subprocess(fake({"--print", "x", "--exit", "7"}));
    CHECK(exited.end == SubprocessEnd::exited);
    CHECK(exited.exit_code == 7);
    CHECK(exited.output_lines == std::vector<std::string>{"x"});

    const SubprocessResult crashed = run_subprocess(fake({"--crash"}));
#ifdef _WIN32
    CHECK(crashed.end == SubprocessEnd::exited);
    CHECK(crashed.exit_code != 0);
#else
    CHECK(crashed.end == SubprocessEnd::signalled);
    CHECK(crashed.signal == SIGABRT);
#endif

    SubprocessRequest missing;
    missing.program = std::filesystem::absolute(
        starbench::test::fresh_directory("subprocess-missing") / "no-such-program");
    CHECK_THROWS_MATCHES(run_subprocess(missing), SubprocessError,
                         MessageMatches(ContainsSubstring("no-such-program")));

    SubprocessRequest relative;
    relative.program = "fake_external_tool";
    CHECK_THROWS_AS(run_subprocess(relative), std::invalid_argument);

    SubprocessRequest bad_directory = fake({});
    bad_directory.working_directory =
        starbench::test::fresh_directory("subprocess-missing") / "no-such-directory";
    CHECK_THROWS_AS(run_subprocess(bad_directory), SubprocessError);
}

TEST_CASE("subprocess: the time limit stops the program and everything it started",
          "[external][subprocess]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("subprocess-limit");
    const std::filesystem::path id_file = directory / "grandchild";
    SubprocessRequest request =
        fake({"--grandchild", id_file.string(), "--print", "started", "--sleep", "30000"});
    request.time_limit = std::chrono::milliseconds(500);
    const auto start = std::chrono::steady_clock::now();
    const SubprocessResult result = run_subprocess(request);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    CHECK(result.end == SubprocessEnd::time_limit);
    CHECK(result.output_lines == std::vector<std::string>{"started"});
    CHECK(elapsed < std::chrono::seconds(10));
    CHECK(result.run_time.count() >= 0.4);
    const long long grandchild = read_id(id_file);
    CHECK(grandchild > 0);
    CHECK(starbench::test::wait_until_ended(grandchild, std::chrono::seconds(5)));
    starbench::test::end_process(grandchild);
}

TEST_CASE("subprocess: cancellation stops the program and its grandchild",
          "[external][subprocess]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("subprocess-cancel");
    const std::filesystem::path id_file = directory / "grandchild";
    SubprocessRequest request =
        fake({"--grandchild", id_file.string(), "--print", "started", "--sleep", "30000"});
    std::atomic<bool> cancel{false};
    request.cancel = &cancel;
    // Cancel from another thread once the program has started its grandchild.
    std::thread canceller([&] {
        read_id(id_file);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        cancel = true;
    });
    const auto start = std::chrono::steady_clock::now();
    const SubprocessResult result = run_subprocess(request);
    canceller.join();
    CHECK(result.end == SubprocessEnd::cancelled);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    const long long grandchild = read_id(id_file);
    CHECK(grandchild > 0);
    CHECK(starbench::test::wait_until_ended(grandchild, std::chrono::seconds(5)));
    starbench::test::end_process(grandchild);

    // A program cancelled before it starts its work is stopped all the same.
    std::atomic<bool> at_once{true};
    SubprocessRequest early = fake({"--sleep", "30000"});
    early.cancel = &at_once;
    CHECK(run_subprocess(early).end == SubprocessEnd::cancelled);
}

TEST_CASE("subprocess: a program that ignores the request to end is killed after the grace time",
          "[external][subprocess]") {
    SubprocessRequest request = fake({"--ignore-term", "--print", "ready", "--sleep", "30000"});
    request.termination_grace = std::chrono::milliseconds(300);
    std::atomic<bool> cancel{false};
    request.cancel = &cancel;
    request.on_line = [&](OutputStream /*stream*/, std::string_view line) {
        if (line == "ready") {
            cancel = true;
        }
    };
    const auto start = std::chrono::steady_clock::now();
    const SubprocessResult result = run_subprocess(request);
    CHECK(result.end == SubprocessEnd::cancelled);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
}

TEST_CASE("subprocess: what a program leaves running ends with it", "[external][subprocess]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("subprocess-left");
    const std::filesystem::path id_file = directory / "grandchild";
    // The grandchild keeps the output pipes open; the layer neither waits for it nor lets it
    // live on.
    const auto start = std::chrono::steady_clock::now();
    const SubprocessResult result =
        run_subprocess(fake({"--grandchild", id_file.string(), "--exit", "0"}));
    CHECK(result.end == SubprocessEnd::exited);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    const long long grandchild = read_id(id_file);
    CHECK(grandchild > 0);
    CHECK(starbench::test::wait_until_ended(grandchild, std::chrono::seconds(5)));
    starbench::test::end_process(grandchild);
}

TEST_CASE("subprocess: an exception from the line handler stops the program",
          "[external][subprocess]") {
    SubprocessRequest request = fake({"--print", "stop here", "--sleep", "30000"});
    request.on_line = [](OutputStream /*stream*/, std::string_view line) {
        if (line == "stop here") {
            throw std::runtime_error("handler failed");
        }
    };
    const auto start = std::chrono::steady_clock::now();
    CHECK_THROWS_MATCHES(run_subprocess(request), std::runtime_error,
                         MessageMatches(ContainsSubstring("handler failed")));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
}

TEST_CASE("subprocess: the tick comes while the program is quiet", "[external][subprocess]") {
    SubprocessRequest request = fake({"--sleep", "450"});
    int ticks = 0;
    request.on_tick = [&] { ++ticks; };
    CHECK(run_subprocess(request).end == SubprocessEnd::exited);
    CHECK(ticks >= 2);
    CHECK(ticks <= 6);

    // An exception from the tick stops the program like cancellation.
    SubprocessRequest stopped = fake({"--sleep", "30000"});
    stopped.on_tick = [] { throw std::runtime_error("tick failed"); };
    CHECK_THROWS_MATCHES(run_subprocess(stopped), std::runtime_error,
                         MessageMatches(ContainsSubstring("tick failed")));
}

#ifndef _WIN32
TEST_CASE("subprocess: the program inherits no file descriptor but the standard ones",
          "[external][subprocess]") {
    // A descriptor opened without close-on-exec, as a library might.
    const std::filesystem::path file =
        starbench::test::fresh_directory("subprocess-descriptors") / "open";
    starbench::test::write_file(file, "x");
    const int descriptor = ::open(file.c_str(), O_RDONLY);
    REQUIRE(descriptor > 2);
    const SubprocessResult result = run_subprocess(fake({"--print-descriptors"}));
    ::close(descriptor);
    CHECK(result.output_lines == std::vector<std::string>{"end"});
}
#endif

TEST_CASE("subprocess: lines are split at line feeds, carriage returns and the limit",
          "[external][subprocess]") {
    LineSplitter splitter(4);
    std::vector<std::string> lines;
    const auto collect = [&](std::string_view line) { lines.emplace_back(line); };
    splitter.add("ab\r", collect);
    splitter.add("\ncd\n\nefghij", collect);
    splitter.add("\r\r\n", collect);
    splitter.finish(collect);
    splitter.add("k", collect);
    splitter.finish(collect);
    CHECK(lines == std::vector<std::string>{"ab", "cd", "", "efgh", "ij", "", "k"});

    LineTail tail(10);
    for (const char* line : {"1234", "5678", "90"}) {
        tail.add(line);
    }
    CHECK(tail.lines() == std::vector<std::string>{"5678", "90"});
    CHECK(tail.dropped() == 1);
}

TEST_CASE("subprocess: Windows arguments are quoted so that the C runtime splits them back",
          "[external][subprocess]") {
    CHECK(quote_windows_argument(L"plain") == L"plain");
    CHECK(quote_windows_argument(L"") == L"\"\"");
    CHECK(quote_windows_argument(L"with space") == L"\"with space\"");
    CHECK(quote_windows_argument(L"say \"hi\"") == L"\"say \\\"hi\\\"\"");
    CHECK(quote_windows_argument(L"C:\\dir\\") == L"C:\\dir\\");
    CHECK(quote_windows_argument(L"C:\\my dir\\") == L"\"C:\\my dir\\\\\"");
    CHECK(quote_windows_argument(L"a\\\"b") == L"\"a\\\\\\\"b\"");
    CHECK(quote_windows_argument(L"\\\\server\\share") == L"\\\\server\\share");
    CHECK(quote_windows_argument(L"tab\there") == L"\"tab\there\"");
}
