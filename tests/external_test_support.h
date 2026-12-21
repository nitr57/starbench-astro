// SPDX-License-Identifier: GPL-3.0-or-later

// Helpers of the tests of external tools: the fake tool (fake_external_tool.cpp), environment
// variables, and processes that outlive the program that started them.
//
// Every test run turns the search for external programs off (a listener in
// external_test_support.cpp), so that no test ever starts a real tool that happens to be
// installed, and keeps the acceptances of licence agreements in memory, never in the user's file
// of acceptances. Tests point a tool at the fake tool with FakeTool.

#pragma once

#include <starbench/external_tool_licences.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::test {

/// The fake tool built with the tests.
[[nodiscard]] std::filesystem::path fake_tool_program();

/// Sets or removes an environment variable of the test process; programs started afterwards
/// inherit it.
void set_environment(const std::string& name, const std::string& value);
void unset_environment(const std::string& name);

/// Whether FakeTool accepts the licence agreement of a tool that needs acceptance.
enum class FakeLicence { accepted, not_accepted };

/// While it exists: the tool's program is the fake tool, the fake tool's options
/// (STARBENCH_FAKE_TOOL) are the given ones, the environment variable of the tool is unset, and
/// exchange folders are made in a fresh directory of their own. A tool whose licence must be
/// accepted is accepted in the test's store of acceptances unless licence says otherwise.
/// Restores all of it at the end, the acceptance withdrawn.
class FakeTool {
  public:
    FakeTool(std::string tool, std::string_view test_name, const std::string& options = {},
             FakeLicence licence = FakeLicence::accepted);
    FakeTool(const FakeTool&) = delete;
    FakeTool& operator=(const FakeTool&) = delete;
    FakeTool(FakeTool&&) = delete;
    FakeTool& operator=(FakeTool&&) = delete;
    ~FakeTool();

    /// Changes the fake tool's options.
    void set_options(const std::string& options);

    /// The directory in which exchange folders are made; empty after every run.
    [[nodiscard]] const std::filesystem::path& exchange_directory() const { return exchange_; }

    /// A directory for files the fake tool writes (counts, arguments), outside the exchange
    /// directory.
    [[nodiscard]] const std::filesystem::path& notes_directory() const { return notes_; }

  private:
    std::string tool_;
    std::filesystem::path exchange_;
    std::filesystem::path notes_;
};

/// Records the acceptance of the licence agreement of a tool as it is now, in the test's store,
/// as the user's acceptance would; for tools whose program is set.
void accept_licence(std::string_view tool);

/// While it exists, acceptances are kept in a store of its own (by default a new one in memory);
/// the store before it comes back at the end.
class LicenceStoreOfTest {
  public:
    explicit LicenceStoreOfTest(std::shared_ptr<LicenceAcceptanceStore> store = nullptr,
                                std::string how_to_accept = {});
    LicenceStoreOfTest(const LicenceStoreOfTest&) = delete;
    LicenceStoreOfTest& operator=(const LicenceStoreOfTest&) = delete;
    LicenceStoreOfTest(LicenceStoreOfTest&&) = delete;
    LicenceStoreOfTest& operator=(LicenceStoreOfTest&&) = delete;
    ~LicenceStoreOfTest();

    [[nodiscard]] LicenceAcceptanceStore& store() const { return *store_; }

  private:
    std::shared_ptr<LicenceAcceptanceStore> store_;
    LicenceAcceptanceSettings before_;
};

/// The lines of a text file; none if it does not exist.
[[nodiscard]] std::vector<std::string> file_lines(const std::filesystem::path& path);

/// Whether a process with the id is running (not ended, and on Linux and macOS not a zombie that
/// its parent has yet to reap).
[[nodiscard]] bool process_running(long long id);

/// Waits until the process has ended, at most the limit; whether it has.
[[nodiscard]] bool wait_until_ended(long long id, std::chrono::milliseconds limit);

/// Ends a process that a test left behind, if it still runs.
void end_process(long long id);

} // namespace starbench::test
