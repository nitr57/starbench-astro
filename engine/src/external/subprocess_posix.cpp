// SPDX-License-Identifier: GPL-3.0-or-later

// The subprocess layer on Linux and macOS (see subprocess.h): posix_spawn with a process group of
// the program's own, pipes for its output that are read with poll on the calling thread, and
// SIGTERM, then SIGKILL, to the whole group to stop it.
//
// File descriptors. The pipes are created with close-on-exec, so other programs started at the
// same time by other threads do not inherit them. The program inherits only standard input (the
// null device), output and error: on macOS through POSIX_SPAWN_CLOEXEC_DEFAULT, on Linux with
// glibc 2.34 or newer through posix_spawn_file_actions_addclosefrom_np; with an older C library
// on Linux it also inherits descriptors that other parts of the calling process opened without
// close-on-exec.
//
// Waiting. The program's end is noticed with waitid(WNOWAIT), which leaves it unreaped: as long
// as it is a zombie, its process group cannot be taken over by another process, so that the
// signals that stop what the program left running reach only its own group. It is reaped last.

#include "external/subprocess.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <crt_externs.h>
#else
extern char** environ; // NOLINT: declared by POSIX, not by every header
#endif

namespace starbench::detail {

namespace {

using Clock = std::chrono::steady_clock;

/// How often the loop looks at cancellation and the time limit when the program is quiet.
constexpr int poll_milliseconds = 20;

/// How often on_tick is called.
constexpr std::chrono::milliseconds tick_interval{100};

/// How long output is still read after the program ended and its group was killed, for
/// processes that left the group and keep the pipes open.
constexpr auto drain_limit = std::chrono::milliseconds(1000);

[[noreturn]] void fail(const std::filesystem::path& program, std::string_view what, int error) {
    throw SubprocessError("Could not " + std::string(what) + " " + program.string() + ": " +
                          std::generic_category().message(error));
}

char** current_environment() {
#if defined(__APPLE__)
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

/// A file descriptor that is closed when it goes out of scope.
class Descriptor {
  public:
    Descriptor() = default;
    explicit Descriptor(int fd) : fd_(fd) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    Descriptor(Descriptor&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    Descriptor& operator=(Descriptor&& other) noexcept {
        if (this != &other) {
            close();
            fd_ = std::exchange(other.fd_, -1);
        }
        return *this;
    }
    ~Descriptor() { close(); }

    [[nodiscard]] int get() const noexcept { return fd_; }
    [[nodiscard]] bool open() const noexcept { return fd_ >= 0; }
    void close() noexcept {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

  private:
    int fd_ = -1;
};

struct Pipe {
    Descriptor read;
    Descriptor write;
};

Pipe make_pipe(const std::filesystem::path& program) {
    std::array<int, 2> fds{-1, -1};
#if defined(__linux__)
    if (::pipe2(fds.data(), O_CLOEXEC) != 0) {
        fail(program, "create a pipe for", errno);
    }
#else
    if (::pipe(fds.data()) != 0) {
        fail(program, "create a pipe for", errno);
    }
    for (const int fd : fds) {
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
#endif
    Pipe pipe{Descriptor(fds[0]), Descriptor(fds[1])};
    // The reading end is read without blocking, so that one quiet stream does not hold up the
    // other or the checks of cancellation.
    const int flags = ::fcntl(pipe.read.get(), F_GETFL);
    ::fcntl(pipe.read.get(), F_SETFL, flags | O_NONBLOCK);
    return pipe;
}

/// The spawn attributes and file actions, destroyed when they go out of scope.
class SpawnSetup {
  public:
    SpawnSetup() {
        ::posix_spawn_file_actions_init(&actions_);
        ::posix_spawnattr_init(&attributes_);
    }
    SpawnSetup(const SpawnSetup&) = delete;
    SpawnSetup& operator=(const SpawnSetup&) = delete;
    SpawnSetup(SpawnSetup&&) = delete;
    SpawnSetup& operator=(SpawnSetup&&) = delete;
    ~SpawnSetup() {
        ::posix_spawn_file_actions_destroy(&actions_);
        ::posix_spawnattr_destroy(&attributes_);
    }
    posix_spawn_file_actions_t actions_{};
    posix_spawnattr_t attributes_{};
};

/// The environment of the program: the inherited one without the names that are set, then the
/// variables that are set.
std::vector<std::string> environment_for(const SubprocessRequest& request) {
    std::vector<std::string> result;
    for (char** entry = current_environment(); entry != nullptr && *entry != nullptr; ++entry) {
        const std::string_view text(*entry);
        const std::string_view name = text.substr(0, text.find('='));
        const bool replaced =
            std::any_of(request.environment.begin(), request.environment.end(),
                        [&](const auto& variable) { return variable.first == name; });
        if (!replaced) {
            result.emplace_back(text);
        }
    }
    for (const auto& [name, value] : request.environment) {
        result.push_back(name + "=" + value);
    }
    return result;
}

std::vector<char*> pointers(std::vector<std::string>& texts) {
    std::vector<char*> result;
    result.reserve(texts.size() + 1);
    for (std::string& text : texts) {
        result.push_back(text.data());
    }
    result.push_back(nullptr);
    return result;
}

/// The started program until it is reaped. If it is still unreaped when this goes out of scope
/// (an exception), its group is killed and it is reaped.
class Child {
  public:
    explicit Child(pid_t pid) : pid_(pid) {}
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    Child(Child&&) = delete;
    Child& operator=(Child&&) = delete;
    ~Child() {
        if (!reaped_) {
            kill_group(SIGKILL);
            int status = 0;
            while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
            }
        }
    }

    /// Sends a signal to the program's process group, whose identifier is the program's.
    void kill_group(int signal) const noexcept {
        ::kill(-pid_, signal);
        // In case the program has not reached its own group yet.
        ::kill(pid_, signal);
    }

    /// Whether the program has ended, without reaping it.
    [[nodiscard]] bool ended() const {
        siginfo_t info{};
        while (true) {
            if (::waitid(P_PID, static_cast<id_t>(pid_), &info, WEXITED | WNOHANG | WNOWAIT) == 0) {
                return info.si_pid == pid_;
            }
            if (errno != EINTR) {
                return false;
            }
        }
    }

    /// Reaps the program; returns its wait status.
    int reap() {
        int status = 0;
        while (::waitpid(pid_, &status, 0) < 0) {
            if (errno != EINTR) {
                break;
            }
        }
        reaped_ = true;
        return status;
    }

  private:
    pid_t pid_;
    bool reaped_ = false;
};

/// One output stream of the program as it is read.
struct Reader {
    Descriptor descriptor;
    OutputStream stream;
    LineSplitter splitter;
    LineTail tail;
};

} // namespace

SubprocessResult run_subprocess(const SubprocessRequest& request) {
    if (!request.program.is_absolute()) {
        throw std::invalid_argument("run_subprocess: the program must be an absolute path, not " +
                                    request.program.string());
    }

    // Everything the spawn needs is prepared before it.
    std::vector<std::string> argument_texts{request.program.string()};
    argument_texts.insert(argument_texts.end(), request.arguments.begin(), request.arguments.end());
    std::vector<char*> argv = pointers(argument_texts);
    std::vector<std::string> environment_texts = environment_for(request);
    std::vector<char*> envp = pointers(environment_texts);

    Pipe output = make_pipe(request.program);
    Pipe error = make_pipe(request.program);

    SpawnSetup setup;
    ::posix_spawn_file_actions_addopen(&setup.actions_, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    ::posix_spawn_file_actions_adddup2(&setup.actions_, output.write.get(), STDOUT_FILENO);
    ::posix_spawn_file_actions_adddup2(&setup.actions_, error.write.get(), STDERR_FILENO);
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 34))
    ::posix_spawn_file_actions_addclosefrom_np(&setup.actions_, STDERR_FILENO + 1);
#endif
    if (!request.working_directory.empty()) {
        const std::string directory = request.working_directory.string();
#if defined(__APPLE__)
        if (__builtin_available(macOS 10.15, *)) {
            // The function without _np exists from macOS 26 only, and its SDK marks this one as
            // deprecated; this one is there on every version the program runs on.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            ::posix_spawn_file_actions_addchdir_np(&setup.actions_, directory.c_str());
#pragma clang diagnostic pop
        } else {
            throw SubprocessError("Could not start " + request.program.string() +
                                  ": a working directory needs macOS 10.15 or newer");
        }
#elif defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 29))
        ::posix_spawn_file_actions_addchdir_np(&setup.actions_, directory.c_str());
#else
        throw SubprocessError("Could not start " + request.program.string() +
                              ": this C library cannot give a program a working directory");
#endif
    }

    int flags = POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK;
#if defined(__APPLE__)
    flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
#endif
    ::posix_spawnattr_setflags(&setup.attributes_, static_cast<short>(flags));
    ::posix_spawnattr_setpgroup(&setup.attributes_, 0);
    // Signals the calling process ignores or blocks (a program with threads often blocks some)
    // are default and unblocked in the program, as if it were started from a shell.
    // The names of the signal set functions are in parentheses, because some systems also
    // define them as macros, which a "::" in front of the name would break.
    sigset_t defaults;
    (::sigfillset)(&defaults);
    (::sigdelset)(&defaults, SIGKILL);
    (::sigdelset)(&defaults, SIGSTOP);
    ::posix_spawnattr_setsigdefault(&setup.attributes_, &defaults);
    sigset_t unblocked;
    (::sigemptyset)(&unblocked);
    ::posix_spawnattr_setsigmask(&setup.attributes_, &unblocked);

    pid_t pid = 0;
    const Clock::time_point start = Clock::now();
    const int spawned = ::posix_spawn(&pid, argument_texts.front().c_str(), &setup.actions_,
                                      &setup.attributes_, argv.data(), envp.data());
    if (spawned != 0) {
        fail(request.program, "start", spawned);
    }
    Child child(pid);
    // The writing ends belong to the program now; with them closed here, the pipes report the
    // end of the output once the program and everything it started have closed theirs.
    output.write.close();
    error.write.close();

    std::array<Reader, 2> readers{
        Reader{std::move(output.read), OutputStream::standard_output,
               LineSplitter(request.line_limit), LineTail(request.kept_bytes)},
        Reader{std::move(error.read), OutputStream::standard_error,
               LineSplitter(request.line_limit), LineTail(request.kept_bytes)}};
    std::array<char, 65536> buffer{};

    // Reads what is available now from the open streams; true if anything was read.
    const auto read_available = [&] {
        bool any = false;
        for (Reader& reader : readers) {
            const auto deliver = [&](std::string_view line) {
                reader.tail.add(line);
                if (request.on_line) {
                    request.on_line(reader.stream, line);
                }
            };
            while (reader.descriptor.open()) {
                const ssize_t count = ::read(reader.descriptor.get(), buffer.data(), buffer.size());
                if (count > 0) {
                    any = true;
                    reader.splitter.add(
                        std::string_view(buffer.data(), static_cast<std::size_t>(count)), deliver);
                    continue;
                }
                if (count < 0 && errno == EINTR) {
                    continue;
                }
                if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                    break;
                }
                // The end of the stream, or an error that ends it.
                reader.splitter.finish(deliver);
                reader.descriptor.close();
            }
        }
        return any;
    };

    // Waits up to the given time for output, then reads it.
    const auto wait_for_output = [&](int milliseconds) {
        std::array<pollfd, 2> fds{};
        nfds_t count = 0;
        for (const Reader& reader : readers) {
            if (reader.descriptor.open()) {
                fds[count].fd = reader.descriptor.get();
                fds[count].events = POLLIN;
                ++count;
            }
        }
        if (count == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
            return;
        }
        const int ready = ::poll(fds.data(), count, milliseconds);
        if (ready > 0) {
            read_available();
        }
    };

    std::optional<SubprocessEnd> stopped;
    Clock::time_point terminated_at{};
    Clock::time_point last_tick = start;
    bool killed = false;
    while (!child.ended()) {
        const Clock::time_point now = Clock::now();
        if (!stopped && request.on_tick && now - last_tick >= tick_interval) {
            last_tick = now;
            request.on_tick();
        }
        if (!stopped) {
            if (request.cancel != nullptr && request.cancel->load(std::memory_order_relaxed)) {
                stopped = SubprocessEnd::cancelled;
            } else if (request.time_limit.count() > 0 && now - start >= request.time_limit) {
                stopped = SubprocessEnd::time_limit;
            }
            if (stopped) {
                child.kill_group(SIGTERM);
                terminated_at = now;
            }
        } else if (!killed && now - terminated_at >= request.termination_grace) {
            child.kill_group(SIGKILL);
            killed = true;
        }
        wait_for_output(poll_milliseconds);
    }
    const Clock::time_point ended = Clock::now();

    // Whatever the program left running in its group ends with it.
    child.kill_group(SIGKILL);
    const Clock::time_point drain_end = Clock::now() + drain_limit;
    while (std::any_of(readers.begin(), readers.end(),
                       [](const Reader& reader) { return reader.descriptor.open(); }) &&
           Clock::now() < drain_end) {
        wait_for_output(poll_milliseconds);
    }
    for (Reader& reader : readers) {
        // A stream that a process outside the group still holds open ends here.
        reader.splitter.finish([&](std::string_view line) {
            reader.tail.add(line);
            if (request.on_line) {
                request.on_line(reader.stream, line);
            }
        });
        reader.descriptor.close();
    }
    const int status = child.reap();

    SubprocessResult result;
    result.run_time = ended - start;
    if (stopped) {
        result.end = *stopped;
    } else if (WIFEXITED(status)) {
        result.end = SubprocessEnd::exited;
        result.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.end = SubprocessEnd::signalled;
        result.signal = WTERMSIG(status);
    }
    result.output_lines = readers[0].tail.lines();
    result.error_lines = readers[1].tail.lines();
    result.dropped_lines = readers[0].tail.dropped() + readers[1].tail.dropped();
    return result;
}

} // namespace starbench::detail
