// SPDX-License-Identifier: GPL-3.0-or-later

// The subprocess layer on Windows (see subprocess.h): CreateProcessW with the arguments quoted
// into the command line, the program in a job object that kills everything in it when the job
// is terminated or its handle closed, and pipes for its output that are read on the calling
// thread. The program inherits exactly its three standard handles
// (PROC_THREAD_ATTRIBUTE_HANDLE_LIST). It starts suspended and is put into the job before it
// runs, so nothing it starts escapes the job unless it asks to break away.
//
// Batch files (.bat, .cmd) are refused: CreateProcess runs them through cmd.exe, which parses the
// command line again by rules of its own, so the arguments would no longer be a plain vector.
//
// Stopping is immediate: TerminateJobObject; there is no request to end first.

#include "external/subprocess.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <cwctype>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace starbench::detail {

namespace {

using Clock = std::chrono::steady_clock;

constexpr DWORD poll_milliseconds = 20;
constexpr auto drain_limit = std::chrono::milliseconds(1000);
constexpr auto job_end_limit = std::chrono::milliseconds(5000);
constexpr auto tick_interval = std::chrono::milliseconds(100);

std::wstring widen(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int size =
        ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(),
                          size);
    return result;
}

std::string program_text(const std::filesystem::path& program) {
    const std::u8string text = program.u8string();
    return std::string(text.begin(), text.end());
}

[[noreturn]] void fail(const std::filesystem::path& program, std::string_view what, DWORD error) {
    throw SubprocessError("Could not " + std::string(what) + " " + program_text(program) + ": " +
                          std::system_category().message(static_cast<int>(error)));
}

/// A handle that is closed when it goes out of scope.
class Handle {
  public:
    Handle() = default;
    explicit Handle(HANDLE handle) : handle_(handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) {
            close();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }
    ~Handle() { close(); }

    [[nodiscard]] HANDLE get() const noexcept { return handle_; }
    [[nodiscard]] bool open() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }
    void close() noexcept {
        if (open()) {
            ::CloseHandle(handle_);
        }
        handle_ = nullptr;
    }

  private:
    HANDLE handle_ = nullptr;
};

bool same_name(std::wstring_view a, std::wstring_view b) {
    return ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                  static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

/// The environment block of the program: the inherited variables without the names that are
/// set, then the variables that are set, each ended by a null character, and one more at the end.
std::wstring environment_block(const SubprocessRequest& request) {
    std::vector<std::pair<std::wstring, std::wstring>> set;
    for (const auto& [name, value] : request.environment) {
        set.emplace_back(widen(name), widen(value));
    }
    std::wstring block;
    if (wchar_t* inherited = ::GetEnvironmentStringsW()) {
        for (const wchar_t* entry = inherited; *entry != L'\0'; entry += std::wcslen(entry) + 1) {
            const std::wstring_view text(entry);
            // Names may start with '=' (the current directories of drives, such as =C:).
            const std::size_t equals = text.find(L'=', 1);
            const std::wstring_view name = text.substr(0, equals);
            const bool replaced = std::any_of(set.begin(), set.end(), [&](const auto& variable) {
                return same_name(variable.first, name);
            });
            if (!replaced) {
                block.append(text);
                block.push_back(L'\0');
            }
        }
        ::FreeEnvironmentStringsW(inherited);
    }
    for (const auto& [name, value] : set) {
        block += name + L"=" + value;
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

/// The attribute list that names the handles the program inherits.
class InheritedHandles {
  public:
    explicit InheritedHandles(std::array<HANDLE, 3> handles) : handles_(handles) {
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        storage_.resize(size);
        list_ = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
        if (!::InitializeProcThreadAttributeList(list_, 1, 0, &size)) {
            list_ = nullptr;
            return;
        }
        if (!::UpdateProcThreadAttribute(list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                         handles_.data(), sizeof(HANDLE) * handles_.size(), nullptr,
                                         nullptr)) {
            ::DeleteProcThreadAttributeList(list_);
            list_ = nullptr;
        }
    }
    InheritedHandles(const InheritedHandles&) = delete;
    InheritedHandles& operator=(const InheritedHandles&) = delete;
    InheritedHandles(InheritedHandles&&) = delete;
    InheritedHandles& operator=(InheritedHandles&&) = delete;
    ~InheritedHandles() {
        if (list_ != nullptr) {
            ::DeleteProcThreadAttributeList(list_);
        }
    }
    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST list() const noexcept { return list_; }

  private:
    std::array<HANDLE, 3> handles_;
    std::vector<char> storage_;
    LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
};

/// The running program and its job. If the program has not been waited for when this goes out
/// of scope (an exception), the job is terminated and waited for.
class Job {
  public:
    Job(Handle job, Handle process) : job_(std::move(job)), process_(std::move(process)) {}
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
    Job(Job&&) = delete;
    Job& operator=(Job&&) = delete;
    ~Job() {
        if (!finished_) {
            terminate();
            ::WaitForSingleObject(process_.get(), INFINITE);
            wait_until_empty();
        }
    }

    [[nodiscard]] HANDLE process() const noexcept { return process_.get(); }
    void terminate() const noexcept { ::TerminateJobObject(job_.get(), 1); }

    /// Waits until no process of the job runs any more, at most job_end_limit.
    void wait_until_empty() const {
        const Clock::time_point end = Clock::now() + job_end_limit;
        while (Clock::now() < end) {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
            if (!::QueryInformationJobObject(job_.get(), JobObjectBasicAccountingInformation,
                                             &accounting, sizeof(accounting), nullptr) ||
                accounting.ActiveProcesses == 0) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    void finish() noexcept { finished_ = true; }

  private:
    Handle job_;
    Handle process_;
    bool finished_ = false;
};

struct Reader {
    Handle handle;
    OutputStream stream;
    LineSplitter splitter;
    LineTail tail;
};

} // namespace

SubprocessResult run_subprocess(const SubprocessRequest& request) {
    if (!request.program.is_absolute()) {
        throw std::invalid_argument("run_subprocess: the program must be an absolute path, not " +
                                    program_text(request.program));
    }
    std::wstring extension = request.program.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    if (extension == L".bat" || extension == L".cmd") {
        throw SubprocessError("Could not start " + program_text(request.program) +
                              ": batch files are not run, because cmd.exe would read their "
                              "arguments again; give the program itself");
    }

    const std::wstring program = request.program.wstring();
    std::wstring command_line = quote_windows_argument(program);
    for (const std::string& argument : request.arguments) {
        command_line += L' ';
        command_line += quote_windows_argument(widen(argument));
    }
    std::wstring environment = environment_block(request);
    const std::wstring directory = request.working_directory.wstring();

    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength = sizeof(inheritable);
    inheritable.bInheritHandle = TRUE;
    std::array<Reader, 2> readers{
        Reader{Handle(), OutputStream::standard_output, LineSplitter(request.line_limit),
               LineTail(request.kept_bytes)},
        Reader{Handle(), OutputStream::standard_error, LineSplitter(request.line_limit),
               LineTail(request.kept_bytes)}};
    std::array<Handle, 2> writing_ends;
    for (std::size_t i = 0; i < readers.size(); ++i) {
        HANDLE read = nullptr;
        HANDLE write = nullptr;
        if (!::CreatePipe(&read, &write, &inheritable, 0)) {
            fail(request.program, "create a pipe for", ::GetLastError());
        }
        readers[i].handle = Handle(read);
        writing_ends[i] = Handle(write);
        ::SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    }
    Handle input(::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &inheritable, OPEN_EXISTING, 0, nullptr));
    if (!input.open()) {
        fail(request.program, "open the null device for", ::GetLastError());
    }

    InheritedHandles inherited({input.get(), writing_ends[0].get(), writing_ends[1].get()});
    if (inherited.list() == nullptr) {
        fail(request.program, "prepare the handles of", ::GetLastError());
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.get();
    startup.StartupInfo.hStdOutput = writing_ends[0].get();
    startup.StartupInfo.hStdError = writing_ends[1].get();
    startup.lpAttributeList = inherited.list();

    Handle job_handle(::CreateJobObjectW(nullptr, nullptr));
    if (!job_handle.open()) {
        fail(request.program, "create a job object for", ::GetLastError());
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    ::SetInformationJobObject(job_handle.get(), JobObjectExtendedLimitInformation, &limits,
                              sizeof(limits));

    PROCESS_INFORMATION started{};
    const DWORD flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT |
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW;
    const Clock::time_point start = Clock::now();
    if (!::CreateProcessW(program.c_str(), command_line.data(), nullptr, nullptr, TRUE, flags,
                          environment.data(), directory.empty() ? nullptr : directory.c_str(),
                          &startup.StartupInfo, &started)) {
        fail(request.program, "start", ::GetLastError());
    }
    Handle thread(started.hThread);
    Handle process(started.hProcess);
    if (!::AssignProcessToJobObject(job_handle.get(), process.get())) {
        const DWORD error = ::GetLastError();
        ::TerminateProcess(process.get(), 1);
        ::WaitForSingleObject(process.get(), INFINITE);
        fail(request.program, "put into a job object", error);
    }
    Job job(std::move(job_handle), std::move(process));
    ::ResumeThread(thread.get());
    thread.close();
    // The program has its own copies of these now; closed here, the pipes report the end of the
    // output once everything in the job has closed theirs.
    for (Handle& end : writing_ends) {
        end.close();
    }
    input.close();

    std::vector<char> buffer(65536);
    const auto read_available = [&] {
        for (Reader& reader : readers) {
            const auto deliver = [&](std::string_view line) {
                reader.tail.add(line);
                if (request.on_line) {
                    request.on_line(reader.stream, line);
                }
            };
            while (reader.handle.open()) {
                DWORD available = 0;
                if (!::PeekNamedPipe(reader.handle.get(), nullptr, 0, nullptr, &available,
                                     nullptr)) {
                    // Broken pipe: every writer has closed it.
                    reader.splitter.finish(deliver);
                    reader.handle.close();
                    break;
                }
                if (available == 0) {
                    break;
                }
                DWORD count = 0;
                const DWORD wanted = std::min<DWORD>(available, static_cast<DWORD>(buffer.size()));
                if (!::ReadFile(reader.handle.get(), buffer.data(), wanted, &count, nullptr) ||
                    count == 0) {
                    reader.splitter.finish(deliver);
                    reader.handle.close();
                    break;
                }
                reader.splitter.add(std::string_view(buffer.data(), count), deliver);
            }
        }
    };

    std::optional<SubprocessEnd> stopped;
    Clock::time_point last_tick = start;
    while (::WaitForSingleObject(job.process(), poll_milliseconds) == WAIT_TIMEOUT) {
        read_available();
        if (!stopped && request.on_tick && Clock::now() - last_tick >= tick_interval) {
            last_tick = Clock::now();
            request.on_tick();
        }
        if (!stopped) {
            if (request.cancel != nullptr && request.cancel->load(std::memory_order_relaxed)) {
                stopped = SubprocessEnd::cancelled;
            } else if (request.time_limit.count() > 0 &&
                       Clock::now() - start >= request.time_limit) {
                stopped = SubprocessEnd::time_limit;
            }
            if (stopped) {
                job.terminate();
            }
        }
    }
    const Clock::time_point ended = Clock::now();
    DWORD exit_code = 0;
    ::GetExitCodeProcess(job.process(), &exit_code);

    // Whatever the program left running in its job ends with it.
    job.terminate();
    job.wait_until_empty();
    const Clock::time_point drain_end = Clock::now() + drain_limit;
    while (std::any_of(readers.begin(), readers.end(),
                       [](const Reader& reader) { return reader.handle.open(); }) &&
           Clock::now() < drain_end) {
        read_available();
        std::this_thread::sleep_for(std::chrono::milliseconds(poll_milliseconds));
    }
    for (Reader& reader : readers) {
        reader.splitter.finish([&](std::string_view line) {
            reader.tail.add(line);
            if (request.on_line) {
                request.on_line(reader.stream, line);
            }
        });
        reader.handle.close();
    }
    job.finish();

    SubprocessResult result;
    result.run_time = ended - start;
    if (stopped) {
        result.end = *stopped;
    } else {
        result.end = SubprocessEnd::exited;
        result.exit_code = static_cast<int>(exit_code);
    }
    result.output_lines = readers[0].tail.lines();
    result.error_lines = readers[1].tail.lines();
    result.dropped_lines = readers[0].tail.dropped() + readers[1].tail.dropped();
    return result;
}

} // namespace starbench::detail
