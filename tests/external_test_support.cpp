// SPDX-License-Identifier: GPL-3.0-or-later

#include "external_test_support.h"

#include "test_support.h"

#include "external/exchange.h"

#include <starbench/external_tools.h>

#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <signal.h>
#endif

namespace {

/// Turns the search for external programs off before any test runs, and keeps acceptances of
/// licence agreements in memory.
class ExternalToolListener : public Catch::EventListenerBase {
  public:
    using Catch::EventListenerBase::EventListenerBase;

    void testRunStarting(const Catch::TestRunInfo& /*info*/) override {
        starbench::set_external_tool_discovery(false);
        starbench::set_licence_acceptance(
            {.store = std::make_shared<starbench::MemoryLicenceAcceptanceStore>(),
             .how_to_accept = {}});
    }
};

} // namespace

CATCH_REGISTER_LISTENER(ExternalToolListener)

namespace starbench::test {

std::filesystem::path fake_tool_program() { return STARBENCH_FAKE_TOOL_PATH; }

void set_environment(const std::string& name, const std::string& value) {
#ifdef _WIN32
    ::_putenv_s(name.c_str(), value.c_str());
#else
    ::setenv(name.c_str(), value.c_str(), 1);
#endif
}

void unset_environment(const std::string& name) {
#ifdef _WIN32
    ::_putenv_s(name.c_str(), "");
#else
    ::unsetenv(name.c_str());
#endif
}

FakeTool::FakeTool(std::string tool, std::string_view test_name, const std::string& options,
                   FakeLicence licence)
    : tool_(std::move(tool)) {
    const std::filesystem::path base = fresh_directory("external-" + std::string(test_name));
    exchange_ = base / "exchange";
    notes_ = base / "notes";
    std::filesystem::create_directories(exchange_);
    std::filesystem::create_directories(notes_);
    const ExternalToolDescription* description = find_external_tool(tool_);
    if (description != nullptr) {
        unset_environment(description->environment_variable);
    }
    set_external_tool_path(tool_, fake_tool_program());
    detail::set_exchange_parent(exchange_);
    set_options(options);
    if (description != nullptr && description->needs_licence_acceptance) {
        withdraw_external_tool_licence(tool_);
        if (licence == FakeLicence::accepted) {
            accept_licence(tool_);
        }
    }
}

FakeTool::~FakeTool() {
    try {
        withdraw_external_tool_licence(tool_);
    } catch (const LicenceStoreError&) {
        // A test that spoilt its file of acceptances on purpose.
    }
    set_external_tool_path(tool_, {});
    detail::set_exchange_parent({});
    unset_environment("STARBENCH_FAKE_TOOL");
}

void FakeTool::set_options(const std::string& options) {
    if (options.empty()) {
        unset_environment("STARBENCH_FAKE_TOOL");
    } else {
        set_environment("STARBENCH_FAKE_TOOL", options);
    }
}

void accept_licence(std::string_view tool) {
    accept_external_tool_licence(external_tool_agreement(tool));
}

LicenceStoreOfTest::LicenceStoreOfTest(std::shared_ptr<LicenceAcceptanceStore> store,
                                       std::string how_to_accept)
    : store_(store ? std::move(store) : std::make_shared<MemoryLicenceAcceptanceStore>()),
      before_(licence_acceptance()) {
    set_licence_acceptance({.store = store_, .how_to_accept = std::move(how_to_accept)});
}

LicenceStoreOfTest::~LicenceStoreOfTest() { set_licence_acceptance(before_); }

std::vector<std::string> file_lines(const std::filesystem::path& path) {
    std::vector<std::string> lines;
    std::ifstream file(path, std::ios::binary);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(line);
    }
    return lines;
}

bool process_running(long long id) {
    if (id <= 0) {
        return false;
    }
#ifdef _WIN32
    HANDLE process =
        ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(id));
    if (process == nullptr) {
        return false;
    }
    DWORD code = 0;
    const bool running = ::GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    ::CloseHandle(process);
    return running;
#else
    if (::kill(static_cast<pid_t>(id), 0) != 0) {
        return errno == EPERM;
    }
#ifdef __linux__
    // A zombie still answers signals; its state in /proc tells.
    std::ifstream stat("/proc/" + std::to_string(id) + "/stat");
    std::string text;
    std::getline(stat, text);
    const auto end_of_name = text.rfind(')');
    if (end_of_name != std::string::npos && end_of_name + 2 < text.size()) {
        return text[end_of_name + 2] != 'Z';
    }
#endif
    return true;
#endif
}

bool wait_until_ended(long long id, std::chrono::milliseconds limit) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (process_running(id)) {
        if (std::chrono::steady_clock::now() >= end) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

void end_process(long long id) {
    if (!process_running(id)) {
        return;
    }
#ifdef _WIN32
    HANDLE process = ::OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(id));
    if (process != nullptr) {
        ::TerminateProcess(process, 1);
        ::CloseHandle(process);
    }
#else
    ::kill(static_cast<pid_t>(id), SIGKILL);
#endif
}

} // namespace starbench::test
