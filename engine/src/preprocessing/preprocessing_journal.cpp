// SPDX-License-Identifier: GPL-3.0-or-later

#include "io/file_time_text.h"
#include <starbench/preprocessing_journal.h>

#include "external/json.h"
#include "external/sha256.h"
#include "io/binary_file.h"
#include "io/format.h"
#include "io/private_directory.h"
#include "preprocessing_journal_detail.h"
#include "preprocessing_json.h"
#include "process/parallel.h"

#include <starbench/defects.h>
#include <starbench/preprocessing_report.h>
#include <starbench/registration_record.h>
#include <starbench/version.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace starbench::preprocessing {

namespace detail {

std::filesystem::path journal_normal(const std::filesystem::path& path) {
    if (path.empty()) {
        return path;
    }
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(path, error);
    std::filesystem::path normal = (error ? path : absolute).lexically_normal();
    if (!normal.has_filename() && normal.has_relative_path()) {
        normal = normal.parent_path();
    }
    return normal;
}

std::optional<JournalFile> file_stamp(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error) || error) {
        return std::nullopt;
    }
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error) {
        return std::nullopt;
    }
    const auto time = std::filesystem::last_write_time(path, error);
    if (error) {
        return std::nullopt;
    }
    JournalFile stamp;
    stamp.size = static_cast<std::uint64_t>(size);
    stamp.time = starbench::detail::file_time_text(time.time_since_epoch().count());
    return stamp;
}

std::string utc_time_now() {
    const std::time_t seconds =
        std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm parts{};
#ifdef _WIN32
    gmtime_s(&parts, &seconds);
#else
    gmtime_r(&seconds, &parts);
#endif
    std::array<char, 32> text{};
    const std::size_t length =
        std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%SZ", &parts);
    return std::string(text.data(), length);
}

std::string own_name(std::string_view prefix) {
    std::random_device device;
    const std::uint64_t value =
        (static_cast<std::uint64_t>(device()) << 32U) ^ static_cast<std::uint64_t>(device()) ^
        static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    std::array<char, 16> digits{};
    const auto end = std::to_chars(digits.data(), digits.data() + digits.size(), value, 16).ptr;
    std::string name(prefix);
    name.append(static_cast<std::size_t>(digits.data() + digits.size() - end), '0');
    name.append(digits.data(), end);
    return name;
}

NewFile::~NewFile() {
    if (is_open()) {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        ::close(descriptor_);
#endif
    }
}

bool NewFile::is_open() const {
#ifdef _WIN32
    return handle_ != nullptr;
#else
    return descriptor_ != -1;
#endif
}

bool NewFile::create(const std::filesystem::path& file) {
#ifdef _WIN32
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS) {
            return false;
        }
        throw std::system_error(static_cast<int>(code), std::system_category());
    }
    handle_ = handle;
#else
    descriptor_ = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (descriptor_ < 0) {
        if (errno == EEXIST) {
            return false;
        }
        throw std::system_error(errno, std::generic_category());
    }
#endif
    return true;
}

void NewFile::write(std::string_view bytes) {
    while (!bytes.empty()) {
#ifdef _WIN32
        DWORD count = 0;
        const auto size = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), MAXDWORD));
        if (!WriteFile(handle_, bytes.data(), size, &count, nullptr)) {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
        }
#else
        const auto count = ::write(descriptor_, bytes.data(), bytes.size());
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category());
        }
#endif
        if (count == 0) {
            throw std::system_error(std::make_error_code(std::errc::no_space_on_device));
        }
        bytes.remove_prefix(static_cast<std::size_t>(count));
    }
}

void NewFile::flush() {
#ifdef _WIN32
    if (!FlushFileBuffers(handle_)) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
    }
#else
    while (::fsync(descriptor_) != 0) {
        if (errno != EINTR) {
            throw std::system_error(errno, std::generic_category());
        }
    }
#endif
}

void sync_directory(const std::filesystem::path& directory) {
#ifndef _WIN32
    const auto path = directory.empty() ? std::filesystem::path(".") : directory;
    const int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        throw std::system_error(errno, std::generic_category());
    }
    int error = 0;
    do {
        error = ::fsync(fd) == 0 ? 0 : errno;
    } while (error == EINTR);
    ::close(fd);
    // Some volumes accept fsync only for regular files.
    if (error && error != EINVAL && error != ENOTSUP) {
        throw std::system_error(error, std::generic_category());
    }
#else
    // Win32 has no directory fsync. The snapshot rename uses MOVEFILE_WRITE_THROUGH.
    (void)directory;
#endif
}

void NewFile::close() {
#ifdef _WIN32
    if (!CloseHandle(std::exchange(handle_, nullptr))) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
    }
#else
    if (::close(std::exchange(descriptor_, -1)) != 0) {
        throw std::system_error(errno, std::generic_category());
    }
#endif
}

bool create_new_file(const std::filesystem::path& file, std::string_view bytes) {
    bool created = false;
    try {
        NewFile output;
        created = output.create(file);
        if (created) {
            output.write(bytes);
            output.flush();
            output.close();
        }
    } catch (const std::system_error&) {
        // The handle must be closed before removal on Windows.
        if (created) {
            std::error_code ignored;
            std::filesystem::remove(file, ignored);
        }
        throw;
    }
    return created;
}

void write_complete_file(const std::filesystem::path& path, std::string_view text) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        const auto partial = path.parent_path() / own_name(".starbench-partial-");
        try {
            if (!create_new_file(partial, text)) {
                continue;
            }
        } catch (const std::system_error&) {
            break;
        }
        std::error_code error;
#ifdef _WIN32
        if (!MoveFileExW(partial.c_str(), path.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        }
#else
        std::filesystem::rename(partial, path, error);
#endif
        if (!error) {
            sync_directory(path.parent_path());
            return;
        }
        std::filesystem::remove(partial, error);
        break;
    }
    throw std::runtime_error("the file " + path.string() + " cannot be written");
}

std::optional<std::filesystem::path> create_own_folder(const std::filesystem::path& folder,
                                                       std::string_view prefix) {
    // A name taken is tried again with another number; a few tries are plenty.
    for (int attempt = 0; attempt < 8; ++attempt) {
        const std::filesystem::path made = folder / own_name(prefix);
        std::error_code error;
        if (starbench::detail::create_private_directory(made, error)) {
            return made;
        }
        if (error && error != std::errc::file_exists) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::function<void(RunPoint point, std::size_t step)> run_seam;

static bool matches(const std::map<std::filesystem::path, JournalFile>& files,
                    const std::filesystem::path& file) {
    const auto known = files.find(file);
    std::error_code error;
    if (known == files.end() ||
        !std::filesystem::is_regular_file(std::filesystem::symlink_status(file, error))) {
        return false;
    }
    const auto stamp = file_stamp(file);
    return stamp && stamp->size == known->second.size && stamp->time == known->second.time;
}

bool published_file(const Journal& journal, const std::filesystem::path& file) {
    return matches(journal.files, file);
}

bool journal_knows(const Journal& journal, const std::filesystem::path& file) {
    return published_file(journal, file) || matches(journal.found.replaced, file);
}

std::vector<std::filesystem::path> made_files(const Step& step) {
    std::vector<std::filesystem::path> files = step.outputs;
    if (!step.record.empty()) {
        files.push_back(step.record);
    }
    return files;
}

namespace {

/// What tells a file's content apart without reading it, as far as the system says: its size,
/// its times of change (of its content, and of the file itself, which no program sets back) and
/// its identity on the drive; none where it cannot be read.
std::optional<std::string> change_identity(const std::filesystem::path& file) {
#ifdef _WIN32
    HANDLE handle = CreateFileW(file.c_str(), FILE_READ_ATTRIBUTES,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }
    FILE_BASIC_INFO basic{};
    BY_HANDLE_FILE_INFORMATION information{};
    const bool read =
        GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic)) != 0 &&
        GetFileInformationByHandle(handle, &information) != 0;
    CloseHandle(handle);
    if (!read) {
        return std::nullopt;
    }
    return std::to_string(information.nFileSizeHigh) + ":" +
           std::to_string(information.nFileSizeLow) + " " +
           std::to_string(basic.LastWriteTime.QuadPart) + " " +
           std::to_string(information.dwVolumeSerialNumber) + ":" +
           std::to_string(information.nFileIndexHigh) + ":" +
           std::to_string(information.nFileIndexLow) + "|" +
           std::to_string(basic.ChangeTime.QuadPart);
#else
    struct stat status {};
    if (::stat(file.c_str(), &status) != 0) {
        return std::nullopt;
    }
#ifdef __APPLE__
    const struct timespec& modified = status.st_mtimespec;
    const struct timespec& changed = status.st_ctimespec;
#else
    const struct timespec& modified = status.st_mtim;
    const struct timespec& changed = status.st_ctim;
#endif
    return std::to_string(static_cast<long long>(status.st_size)) + " " +
           std::to_string(static_cast<long long>(modified.tv_sec)) + "." +
           std::to_string(static_cast<long long>(modified.tv_nsec)) + " " +
           std::to_string(static_cast<unsigned long long>(status.st_dev)) + ":" +
           std::to_string(static_cast<unsigned long long>(status.st_ino)) + "|" +
           std::to_string(static_cast<long long>(changed.tv_sec)) + "." +
           std::to_string(static_cast<long long>(changed.tv_nsec));
#endif
}

/// The digest of a file's content, read in blocks into the buffer; none where it cannot be read.
std::optional<std::string> read_digest(const std::filesystem::path& file,
                                       std::vector<char>& buffer) {
    return starbench::detail::read_file_digest(file, buffer);
}

/// The digests read in this program, by the file and what tells its content apart; empty for a
/// file that could not be read.
struct DigestCache {
    std::mutex mutex;
    std::map<std::pair<std::filesystem::path, std::string>, std::string> digests;
};

DigestCache& digest_cache() {
    static DigestCache cache;
    return cache;
}

} // namespace

std::map<std::filesystem::path, std::string>
content_digests(const std::vector<std::filesystem::path>& files, std::size_t memory_budget) {
    std::map<std::filesystem::path, std::string> found;
    std::vector<std::pair<std::filesystem::path, std::string>> unread;
    DigestCache& cache = digest_cache();
    {
        std::set<std::filesystem::path> seen;
        const std::lock_guard<std::mutex> lock(cache.mutex);
        for (const std::filesystem::path& file : files) {
            if (!seen.insert(file).second) {
                continue;
            }
            const std::optional<std::string> identity = change_identity(file);
            if (!identity) {
                continue;
            }
            const auto known = cache.digests.find({file, *identity});
            if (known != cache.digests.end()) {
                if (!known->second.empty()) {
                    found[file] = known->second;
                }
            } else {
                unread.emplace_back(file, *identity);
            }
        }
    }
    if (unread.empty()) {
        return found;
    }
    // A buffer of a few MiB per thread, as many threads as buffers fit into the budget.
    constexpr std::size_t buffer_bytes = std::size_t{4} << 20U;
    ExecutionContext context;
    context.thread_limit = static_cast<unsigned>(std::clamp<std::size_t>(
        memory_budget / buffer_bytes, 1, std::max(1U, std::thread::hardware_concurrency())));
    std::vector<std::optional<std::string>> digests(unread.size());
    std::vector<std::vector<char>> buffers(
        starbench::detail::parallel_slot_count(unread.size(), 1, context));
    starbench::detail::parallel_for_slots(
        unread.size(), 1, context, [&](std::size_t slot, std::size_t begin, std::size_t end) {
            std::vector<char>& buffer = buffers[slot];
            buffer.resize(buffer_bytes);
            for (std::size_t i = begin; i < end; ++i) {
                digests[i] = read_digest(unread[i].first, buffer);
            }
        });
    const std::lock_guard<std::mutex> lock(cache.mutex);
    for (std::size_t i = 0; i < unread.size(); ++i) {
        if (digests[i]) {
            found[unread[i].first] = *digests[i];
        }
        // Read again where the file changed while it was read.
        if (change_identity(unread[i].first) == unread[i].second) {
            cache.digests[unread[i]] = digests[i].value_or(std::string());
        }
    }
    return found;
}

std::vector<std::filesystem::path>
unread_contents(const std::vector<std::filesystem::path>& files) {
    std::vector<std::filesystem::path> unread;
    DigestCache& cache = digest_cache();
    std::set<std::filesystem::path> seen;
    const std::lock_guard<std::mutex> lock(cache.mutex);
    for (const std::filesystem::path& file : files) {
        if (!seen.insert(file).second) {
            continue;
        }
        const std::optional<std::string> identity = change_identity(file);
        if (identity && cache.digests.count({file, *identity}) == 0) {
            unread.push_back(file);
        }
    }
    return unread;
}

FolderLock::~FolderLock() {
#ifdef _WIN32
    if (handle_ != nullptr) {
        OVERLAPPED overlapped{};
        UnlockFileEx(static_cast<HANDLE>(handle_), 0, 1, 0, &overlapped);
        CloseHandle(static_cast<HANDLE>(handle_));
    }
#else
    if (descriptor_ >= 0) {
        // Closing the file frees its lock.
        ::close(descriptor_);
    }
#endif
}

bool FolderLock::take(const std::filesystem::path& output_folder) {
    const std::filesystem::path file = run_lock_path(output_folder);
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
#ifdef _WIN32
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
    }
    OVERLAPPED overlapped{};
    if (LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0,
                   &overlapped) == 0) {
        const DWORD code = GetLastError();
        CloseHandle(handle);
        if (code == ERROR_LOCK_VIOLATION || code == ERROR_IO_PENDING) {
            return false;
        }
        throw std::system_error(static_cast<int>(code), std::system_category());
    }
    handle_ = handle;
#else
    const int descriptor = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (descriptor < 0) {
        throw std::system_error(errno, std::generic_category());
    }
    // A lock of the file as opened here: another opening of it, also in this program, does not
    // get it while this one holds it.
    int result = -1;
    do {
        result = ::flock(descriptor, LOCK_EX | LOCK_NB);
    } while (result != 0 && errno == EINTR);
    if (result != 0) {
        const int code = errno;
        ::close(descriptor);
        if (code == EWOULDBLOCK) {
            return false;
        }
        throw std::system_error(code, std::generic_category());
    }
    descriptor_ = descriptor;
#endif
    return true;
}

} // namespace detail

namespace {

namespace fs = std::filesystem;
using detail::journal_normal;
using starbench::detail::JsonValue;
using starbench::detail::parse_json;
using starbench::detail::Sha256;

std::string utf8(const fs::path& path) {
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

/// A path as the journal writes it: relative to the output folder where it lies below it.
std::string stored(const fs::path& file, const fs::path& folder) {
    if (file.empty()) {
        return {};
    }
    const fs::path normal = journal_normal(file);
    const fs::path relative = normal.lexically_relative(journal_normal(folder));
    if (!relative.empty() && *relative.begin() != ".." && relative != ".") {
        return utf8(relative);
    }
    return utf8(normal);
}

/// A path as the journal wrote it, absolute again.
fs::path resolved(const std::string& text, const fs::path& folder) {
    if (text.empty()) {
        return {};
    }
    const fs::path path(std::u8string(text.begin(), text.end()));
    return journal_normal(path.is_absolute() ? path : folder / path);
}

std::string number_text(double value) { return preprocessing::detail::json_number(value); }

// --- Digests -------------------------------------------------------------------------------

/// Every value of the set, one per line, as set_from_text reads it; but Frame Review's "Review
/// before integrating", which says only whether the window's run stops, and bears on no result.
std::string parameters_text(const ParameterSet& parameters) {
    std::string text;
    const ProcessDeclaration& declaration = parameters.declaration();
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        if (declaration.identifier == "frame_review" && parameter.identifier == "review") {
            continue;
        }
        text += parameter.identifier + "=" + parameters.to_text(parameter.identifier) + "\n";
    }
    return text;
}

/// The settings of a process for the scopes, with whether it is on.
void add_process(std::string& text, const Settings& settings, ProcessId process,
                 const std::vector<Scope>& scopes) {
    const ProcessSettings& values = settings.of(process);
    text += "[" + std::string(process_identifier(process)) + "] " +
            (effective_on(values, scopes) ? "on" : "off") + "\n";
    try {
        text += parameters_text(effective(values, scopes));
    } catch (const ParameterError& error) {
        // A plan with a setting that does not fit has a problem and does not run.
        text += std::string("does not fit: ") + error.what() + "\n";
    }
}

/// The settings that bear on a step: those of its processes for its scope, and for a plate
/// solving the identity of its star catalogue.
std::string settings_text(const Plan& plan, const Step& step, std::string_view catalogue) {
    const Settings& settings = plan.arrangement.settings;
    const Scope group{ScopeKind::group, step.scope.key};
    const Scope target{ScopeKind::target, step.target};
    const Scope stack{ScopeKind::stack, step.scope.key};
    std::string text;
    switch (step.kind) {
    case StepKind::master:
        add_process(
            text, settings, ProcessId::masters,
            {Scope{ScopeKind::kind, std::string(frame_kind_identifier(step.frames_kind))}, group});
        break;
    case StepKind::calibration:
        add_process(text, settings, ProcessId::calibration, {group});
        add_process(text, settings, ProcessId::cosmetic_correction, {group});
        break;
    case StepKind::line_pattern:
        add_process(text, settings, ProcessId::cosmetic_correction, {group});
        break;
    case StepKind::debayer:
        add_process(text, settings, ProcessId::debayer, {group});
        break;
    case StepKind::reference:
    case StepKind::registration:
        add_process(text, settings, ProcessId::star_alignment, {target});
        break;
    case StepKind::measures:
        add_process(text, settings, ProcessId::frame_review, {stack});
        // Earlier reviews omitted their header inputs. Re-run only affected stacks.
        if (std::ranges::any_of(step.rules, [](const auto& rule) {
                return rule.on && review::from_header(rule.measure);
            })) {
            text += "header measures 1\n";
        }
        add_process(text, settings, ProcessId::star_alignment, {target});
        break;
    case StepKind::local_normalisation:
        add_process(text, settings, ProcessId::local_normalisation, {stack});
        break;
    case StepKind::integration:
        add_process(text, settings, ProcessId::integration, {stack});
        break;
    case StepKind::drizzle:
        add_process(text, settings, ProcessId::drizzle_integration, {stack});
        break;
    case StepKind::colour:
        add_process(text, settings, ProcessId::combine_channels,
                    {Scope{ScopeKind::target, step.scope.key}});
        break;
    case StepKind::plate_solve:
        add_process(text, settings, ProcessId::plate_solve,
                    {Scope{ScopeKind::target, step.scope.key}});
        text += "catalogue " + std::string(catalogue) + "\n";
        break;
    }
    return text;
}

void add_path(std::string& text, std::string_view what, const std::optional<fs::path>& path,
              const fs::path& folder) {
    if (path && !path->empty()) {
        text += std::string(what) + " " + stored(*path, folder) + "\n";
    }
}

/// What the plan made of the settings for the step: its files and what it decided for it.
std::string plan_text(const Plan& plan, const Step& step) {
    const fs::path& folder = plan.output_folder;
    std::string text = "kind " + std::string(step_kind_identifier(step.kind)) + "\n";
    text += std::string("format ") + (step.format == FileFormat::xisf ? "xisf" : "fits") + "\n";
    for (const fs::path& input : step.inputs) {
        text += "input " + stored(input, folder) + "\n";
    }
    for (const fs::path& output : step.outputs) {
        text += "output " + stored(output, folder) + "\n";
    }
    add_path(text, "folder", step.output, folder);
    add_path(text, "record", step.record, folder);
    switch (step.kind) {
    case StepKind::master:
        text += "frames " + std::string(frame_kind_identifier(step.frames_kind)) + "\n";
        add_path(text, "subtract", step.combination.subtract, folder);
        if (!step.combination.overscan.empty()) {
            text += "overscan " + step.combination.overscan + "\n";
        }
        break;
    case StepKind::calibration:
        add_path(text, "bias", step.calibration.master_bias, folder);
        add_path(text, "dark", step.calibration.master_dark, folder);
        add_path(text, "flat", step.calibration.master_flat, folder);
        add_path(text, "flat dark", step.calibration.master_flat_dark, folder);
        if (step.calibration.dark_fits) {
            text += std::string("dark fits ") + (*step.calibration.dark_fits ? "yes" : "no") + "\n";
        }
        text +=
            std::string("cosmetic ") + (step.calibration.cosmetic_correction ? "on" : "off") + "\n";
        break;
    case StepKind::registration:
        // Both the embedded part and the public registration record contain absolute paths.
        // Recreate them together on relocation, including the transforms used by drizzle.
        text += "registration root " + utf8(journal_normal(folder)) + "\n";
        add_path(text, "reference", step.registration.reference, folder);
        break;
    case StepKind::measures:
        for (const std::string& filter : step.filters) {
            text += "filter " + filter + "\n";
        }
        text += std::string("weight ") + (step.measure_weight ? "yes" : "no") + "\n";
        break;
    case StepKind::local_normalisation:
        text += "scale " + number_text(step.normalisation.scale) + "\n";
        add_path(text, "data", step.normalisation.output_directory, folder);
        for (const fs::path& light : step.left_out_by_hand) {
            text += "left out by hand " + stored(light, folder) + "\n";
        }
        break;
    case StepKind::integration:
        text +=
            std::string("automatic rejection ") + (step.automatic_rejection ? "yes" : "no") + "\n";
        text += std::string("normalised ") + (step.normalised ? "yes" : "no") + "\n";
        add_path(text, "normalisation", step.normalisation_folder, folder);
        text += std::string("colour stack ") + (step.colour_stack ? "yes" : "no") + "\n";
        for (const fs::path& light : step.left_out_by_hand) {
            text += "left out by hand " + stored(light, folder) + "\n";
        }
        break;
    case StepKind::drizzle:
        text += std::string("mosaic ") + (step.mosaic ? "yes" : "no") + "\n";
        for (const fs::path& registered : step.registered) {
            text += "registered " + stored(registered, folder) + "\n";
        }
        break;
    case StepKind::colour:
        for (const ChannelFilter filter : step.colour_filters) {
            text += "filter " + std::string(channel_filter_info(filter).identifier) + "\n";
        }
        text += "mix " + channel_mix_letters(step.colour_filters, step.mix) + "\n";
        add_path(text, "luminance", step.luminance, folder);
        for (const std::vector<fs::path>& choices : step.colour_choices) {
            text += "choices";
            for (const fs::path& choice : choices) {
                text += " " + stored(choice, folder);
            }
            text += "\n";
        }
        break;
    case StepKind::reference:
    case StepKind::line_pattern:
    case StepKind::debayer:
    case StepKind::plate_solve:
        break;
    }
    return text;
}

/// The files a step reads besides the results of other steps: its raw frames and the masters
/// given as files.
std::vector<fs::path> read_files(const Step& step) {
    std::vector<fs::path> files = step.inputs;
    const auto add = [&](const std::optional<fs::path>& path) {
        if (path && !path->empty()) {
            files.push_back(*path);
        }
    };
    if (step.kind == StepKind::master) {
        add(step.combination.subtract);
    } else if (step.kind == StepKind::calibration) {
        add(step.calibration.master_bias);
        add(step.calibration.master_dark);
        add(step.calibration.master_flat);
        add(step.calibration.master_flat_dark);
    } else if (step.kind == StepKind::registration) {
        add(step.registration.reference);
    } else if (step.kind == StepKind::colour) {
        // The stacks it chooses among: a change of any may change the choice.
        for (const std::vector<fs::path>& choices : step.colour_choices) {
            files.insert(files.end(), choices.begin(), choices.end());
        }
    }
    return files;
}

using detail::made_files;

std::string key_of(const Plan& plan, const Step& step) {
    return std::string(step_kind_identifier(step.kind)) + "|" +
           std::string(scope_kind_identifier(step.scope.kind)) + ":" + step.scope.key + "|" +
           stored(step.output, plan.output_folder);
}

/// The step that makes each file of the plan, by its normal path: the first that lists it (a
/// plate solving writes the result of another step again).
std::map<fs::path, std::size_t> producers(const Plan& plan) {
    std::map<fs::path, std::size_t> made;
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        if (plan.steps[i].kind == StepKind::plate_solve) {
            continue;
        }
        for (const fs::path& file : made_files(plan.steps[i])) {
            made.emplace(journal_normal(file), i);
        }
    }
    return made;
}

std::string sha(const std::string& text) { return starbench::detail::sha256_hex(text); }

// --- The file ------------------------------------------------------------------------------

constexpr std::array<StepState, 7> states{
    StepState::waiting, StepState::running, StepState::done,     StepState::done_with_failures,
    StepState::failed,  StepState::not_run, StepState::cancelled};

std::optional<StepState> state_from(const std::string& text) {
    for (const StepState state : states) {
        if (step_state_identifier(state) == text) {
            return state;
        }
    }
    return std::nullopt;
}

/// A reading that fails: the journal is damaged.
/// The forms of why a journal is not trusted (journal_reason_forms).
constexpr auto reason_forms = std::to_array<std::string_view>({
    "it cannot be read",
    "it is no JSON object",
    "it is of another format",
    "it is of another format version",
    "it was written by version {1} of the program",
    "it has no member {1}",
    "its member {1} is no text",
    "its member {1} is no number",
    "its member {1} is not a valid count",
    "its member {1} is no list",
    "its member {1} is no object",
    "its member {1} holds what is no path",
    "a step lacks its key, digest or state",
    "its measures are no list",
    "its publication log is invalid",
    "the lights of the finished step {1} disagree with the plan or its producers",
    "its steps or files are no list",
    "a file lacks its size",
    "a step is of a kind not known: {1}",
    "the finished step {1} lacks its files",
    "the finished step {1} lacks its reference",
    "the finished step {1} lacks the lights it kept",
    "the finished step {1} lacks the lights it integrated",
    "the finished step {1} lacks its registration record, or it cannot be read",
    "its latest run is no object",
    "it lists {1} among the files of a step, which the plan does not make in the output folder",
});

/// A journal that cannot be read: why, as a form of reason_forms with its values.
class Damaged : public std::runtime_error {
  public:
    explicit Damaged(std::string_view form, std::vector<std::string> values = {})
        : std::runtime_error(message_text(form, values)), form_(form), values_(std::move(values)) {}
    [[nodiscard]] const std::string& form() const noexcept { return form_; }
    [[nodiscard]] const std::vector<std::string>& values() const noexcept { return values_; }

  private:
    std::string form_;
    std::vector<std::string> values_;
};

/// Sets why a journal is not trusted, as a form of reason_forms with its values.
void set_reason(JournalReading& reading, std::string_view form,
                std::vector<std::string> values = {}) {
    reading.reason = message_text(form, values);
    reading.reason_form = std::string(form);
    reading.reason_values = std::move(values);
}

const JsonValue& member(const JsonValue& object, std::string_view name) {
    const JsonValue* found = object.member(name);
    if (found == nullptr) {
        throw Damaged("it has no member {1}", {std::string(name)});
    }
    return *found;
}

std::string text_of(const JsonValue& object, std::string_view name) {
    const JsonValue* found = object.member(name);
    if (found == nullptr) {
        return {};
    }
    if (const std::string* text = found->string()) {
        return *text;
    }
    throw Damaged("its member {1} is no text", {std::string(name)});
}

double number_of(const JsonValue& object, std::string_view name) {
    const JsonValue* found = object.member(name);
    if (found == nullptr || std::holds_alternative<std::nullptr_t>(found->value())) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    if (const auto number = found->number()) {
        return *number;
    }
    throw Damaged("its member {1} is no number", {std::string(name)});
}

std::size_t checked_count(double value, std::string_view name) {
    // Converting size_t::max() to double can round up to the first invalid value.
    if (!std::isfinite(value) || value < 0.0 ||
        value >= std::ldexp(1.0, std::numeric_limits<std::size_t>::digits) ||
        std::trunc(value) != value) {
        throw Damaged("its member {1} is not a valid count", {std::string(name)});
    }
    return static_cast<std::size_t>(value);
}

std::vector<fs::path> paths_of(const JsonValue& object, std::string_view name,
                               const fs::path& folder) {
    std::vector<fs::path> paths;
    const JsonValue* found = object.member(name);
    if (found == nullptr) {
        return paths;
    }
    const JsonValue::Array* items = found->array();
    if (items == nullptr) {
        throw Damaged("its member {1} is no list", {std::string(name)});
    }
    for (const JsonValue& item : *items) {
        const std::string* text = item.string();
        if (text == nullptr) {
            throw Damaged("its member {1} holds what is no path", {std::string(name)});
        }
        paths.push_back(resolved(*text, folder));
    }
    return paths;
}

void write_paths(preprocessing::detail::JsonWriter& json, std::string_view name,
                 const std::vector<fs::path>& paths, const fs::path& folder) {
    if (paths.empty()) {
        return;
    }
    json.key(name);
    json.begin_array();
    for (const fs::path& path : paths) {
        json.value(stored(path, folder));
    }
    json.end_array();
}

JournalStep step_of(const JsonValue& object, const fs::path& folder) {
    JournalStep step;
    step.key = text_of(object, "key");
    step.title = text_of(object, "title");
    step.inputs_digest = text_of(object, "inputs_digest");
    step.settings_digest = text_of(object, "settings_digest");
    step.digest = text_of(object, "digest");
    const auto state = state_from(text_of(object, "state"));
    if (step.key.empty() || step.digest.empty() || !state) {
        throw Damaged("a step lacks its key, digest or state");
    }
    step.state = *state;
    step.time = text_of(object, "time");
    step.summary = text_of(object, "summary");
    step.frames_done = checked_count(number_of(object, "frames_done"), "frames_done");
    step.frames_failed = checked_count(number_of(object, "frames_failed"), "frames_failed");
    step.outputs = paths_of(object, "outputs", folder);
    step.results = paths_of(object, "results", folder);
    step.reference = resolved(text_of(object, "reference"), folder);
    step.kept = paths_of(object, "kept", folder);
    step.left_out = paths_of(object, "left_out", folder);
    step.integrated = paths_of(object, "integrated", folder);
    if (const JsonValue* measures = object.member("measures")) {
        const JsonValue::Array* items = measures->array();
        if (items == nullptr) {
            throw Damaged("its measures are no list");
        }
        for (const JsonValue& item : *items) {
            JournalMeasures measured;
            measured.stars = number_of(item, "stars");
            // Measures for weights alone have no star count.
            if (!std::isnan(measured.stars)) {
                checked_count(measured.stars, "stars");
            }
            measured.fwhm = number_of(item, "fwhm");
            measured.eccentricity = number_of(item, "eccentricity");
            measured.background = number_of(item, "background");
            measured.noise = number_of(item, "noise");
            measured.weight = number_of(item, "weight");
            for (auto measure : review::all_measures()) {
                const auto key = review::measure_identifier(measure);
                if (review::from_header(measure) && item.member(key)) {
                    measured.header.emplace(measure, number_of(item, key));
                }
            }
            if (!step.measures.emplace(resolved(text_of(item, "file"), folder), measured).second) {
                throw Damaged(
                    "the lights of the finished step {1} disagree with the plan or its producers",
                    {step.title});
            }
        }
    }
    step.record = text_of(object, "record");
    step.catalogue = text_of(object, "catalogue");
    step.writing = paths_of(object, "writing", folder);
    step.replacing = paths_of(object, "replacing", folder);
    step.generation = text_of(object, "generation");
    if (const JsonValue* sources = object.member("sources")) {
        const JsonValue::Object* items = sources->object();
        if (items == nullptr) {
            throw Damaged("its member {1} is no object", {"sources"});
        }
        for (const auto& [key, generation] : *items) {
            const std::string* text = generation.string();
            if (text == nullptr) {
                throw Damaged("its member {1} is no text", {"sources"});
            }
            step.sources[key] = *text;
        }
    }
    return step;
}

constexpr std::array<StepKind, 12> step_kinds{
    StepKind::master,      StepKind::calibration,  StepKind::debayer,
    StepKind::reference,   StepKind::registration, StepKind::measures,
    StepKind::integration, StepKind::line_pattern, StepKind::local_normalisation,
    StepKind::drizzle,     StepKind::colour,       StepKind::plate_solve};

bool hexadecimal(std::string_view value, std::size_t length) {
    return value.size() == length &&
           value.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

bool valid_file(const JournalFile& file, bool replaced) {
    const std::string_view time(file.time);
    const auto digits = time.substr(time.starts_with('-') ? 1 : 0);
    const std::string_view key(file.step);
    const auto separator = key.find('|');
    if (separator == std::string_view::npos || key.find('\0') != std::string_view::npos) {
        return false;
    }
    const auto kind = key.substr(0, separator);
    const auto scope = key.substr(separator + 1);
    const auto colon = scope.find(':');
    return !digits.empty() && digits.find_first_not_of("0123456789") == std::string_view::npos &&
           colon != std::string_view::npos && scope_kind_from_identifier(scope.substr(0, colon)) &&
           scope.find('|', colon + 1) != std::string_view::npos &&
           std::any_of(step_kinds.begin(), step_kinds.end(),
                       [&](StepKind each) { return step_kind_identifier(each) == kind; }) &&
           hexadecimal(file.digest, 64) &&
           (replaced ? file.generation.empty() : hexadecimal(file.generation, 16));
}

/// The files of a list of the journal, by their paths: each with its size, time of change, step
/// and digest.
std::map<fs::path, JournalFile> files_of(const JsonValue& object, std::string_view name,
                                         const fs::path& folder) {
    std::map<fs::path, JournalFile> files;
    const JsonValue* list = object.member(name);
    if (list == nullptr) {
        return files;
    }
    const JsonValue::Array* items = list->array();
    if (items == nullptr) {
        throw Damaged("its member {1} is no list", {std::string(name)});
    }
    for (const JsonValue& item : *items) {
        JournalFile file;
        const double size = number_of(item, "size");
        if (!std::isfinite(size) || size < 0.0 || size >= 0x1p64 || std::trunc(size) != size) {
            throw Damaged("a file lacks its size");
        }
        file.size = static_cast<std::uint64_t>(size);
        file.time = text_of(item, "time");
        file.step = text_of(item, "step");
        file.digest = text_of(item, "digest");
        file.generation = text_of(item, "generation");
        const auto path = text_of(item, "path");
        if (path.empty() || path.find('\0') != std::string::npos ||
            !valid_file(file, name == "replaced") ||
            !files.emplace(resolved(path, folder), std::move(file)).second) {
            throw Damaged("its publication log is invalid");
        }
    }
    return files;
}

void write_files(preprocessing::detail::JsonWriter& json, std::string_view name,
                 const std::map<fs::path, JournalFile>& files, const fs::path& folder) {
    json.key(name);
    json.begin_array();
    for (const auto& [path, file] : files) {
        json.begin_object();
        json.member("path", stored(path, folder));
        json.member("size", file.size);
        json.member("time", file.time);
        json.member("step", file.step);
        json.member("digest", file.digest);
        json.member("generation", file.generation);
        json.end_object();
    }
    json.end_array();
}

/// What the run that started found, where the journal holds it.
JournalFound found_of(const JsonValue& root, const fs::path& folder) {
    JournalFound found;
    const JsonValue* object = root.member("found");
    if (object == nullptr) {
        return found;
    }
    if (object->object() == nullptr) {
        throw Damaged("its member {1} is no object", {"found"});
    }
    if (const JsonValue* make = object->member("make")) {
        const JsonValue::Array* keys = make->array();
        if (keys == nullptr) {
            throw Damaged("its member {1} is no list", {"make"});
        }
        for (const JsonValue& key : *keys) {
            const std::string* text = key.string();
            if (text == nullptr) {
                throw Damaged("its member {1} is no text", {"make"});
            }
            found.make.insert(*text);
        }
    }
    found.replaced = files_of(*object, "replaced", folder);
    return found;
}

/// A finished step must hold what its kind hands on: its files, its reference, the lights it
/// kept or took, a registration record that can be read.
void check_finished(const JournalStep& step) {
    if (step.state != StepState::done && step.state != StepState::done_with_failures) {
        return;
    }
    const std::string kind_text = step.key.substr(0, step.key.find('|'));
    const auto kind = std::find_if(step_kinds.begin(), step_kinds.end(), [&](StepKind each) {
        return step_kind_identifier(each) == kind_text;
    });
    if (kind == step_kinds.end()) {
        throw Damaged("a step is of a kind not known: {1}", {kind_text});
    }
    switch (*kind) {
    case StepKind::reference:
        if (step.reference.empty()) {
            throw Damaged("the finished step {1} lacks its reference", {step.title});
        }
        return;
    case StepKind::measures:
        if (step.kept.empty()) {
            throw Damaged("the finished step {1} lacks the lights it kept", {step.title});
        }
        return;
    case StepKind::plate_solve:
        // A solution replaces one earlier result, but still publishes its own generation.
        if (step.state != StepState::done || step.frames_done != 1 || step.frames_failed != 0 ||
            step.outputs.size() != 1 || step.results != step.outputs) {
            throw Damaged("the finished step {1} lacks its files", {step.title});
        }
        break;
    case StepKind::registration:
        try {
            if (step.record.empty() || parse_registration_record(step.record).frames.empty()) {
                throw std::runtime_error("empty");
            }
        } catch (const std::exception&) {
            throw Damaged(
                "the finished step {1} lacks its registration record, or it cannot be read",
                {step.title});
        }
        break;
    case StepKind::integration:
        if (step.integrated.empty()) {
            throw Damaged("the finished step {1} lacks the lights it integrated", {step.title});
        }
        break;
    default:
        break;
    }
    if (step.outputs.empty()) {
        throw Damaged("the finished step {1} lacks its files", {step.title});
    }
}

/// The latest run as the journal names it.
std::optional<JournalRun> run_of(const JsonValue& root) {
    const JsonValue* run = root.member("run");
    if (run == nullptr) {
        return std::nullopt;
    }
    if (run->object() == nullptr) {
        throw Damaged("its latest run is no object");
    }
    JournalRun latest;
    latest.identity = text_of(*run, "identity");
    latest.started = text_of(*run, "started");
    latest.ended = text_of(*run, "ended");
    latest.arrangement = text_of(*run, "arrangement");
    const std::string state = text_of(*run, "state");
    for (const JournalRunState each :
         {JournalRunState::running, JournalRunState::done, JournalRunState::unfinished,
          JournalRunState::cancelled, JournalRunState::waiting}) {
        if (journal_run_state_identifier(each) == state) {
            latest.state = each;
        }
    }
    if (const JsonValue* reviewed = run->member("reviewed")) {
        latest.reviewed = reviewed->boolean().value_or(false);
    }
    if (const JsonValue* stops = run->member("stops_for_review")) {
        latest.stops_for_review = stops->boolean().value_or(false);
    }
    if (const JsonValue::Array* keys =
            run->member("waiting") != nullptr ? run->member("waiting")->array() : nullptr) {
        for (const JsonValue& key : *keys) {
            if (const std::string* text = key.string()) {
                latest.waiting.push_back(*text);
            }
        }
    }
    if (const auto* accepted = run->member("accepted"); accepted && accepted->array()) {
        for (const auto& item : *accepted->array()) {
            if (item.string()) {
                latest.accepted.insert(*item.string());
            }
        }
    }
    const double seconds = number_of(*run, "seconds");
    latest.seconds = std::isfinite(seconds) && seconds > 0.0 ? seconds : 0.0;
    return latest;
}

Journal journal_of(const JsonValue& root, const fs::path& folder) {
    Journal journal;
    journal.program_version = text_of(root, "program_version");
    const JsonValue::Array* steps = member(root, "steps").array();
    const JsonValue::Array* files = member(root, "files").array();
    if (steps == nullptr || files == nullptr) {
        throw Damaged("its steps or files are no list");
    }
    for (const JsonValue& item : *steps) {
        JournalStep step = step_of(item, folder);
        check_finished(step);
        if (!hexadecimal(step.generation, 16) ||
            !journal.steps.emplace(step.key, std::move(step)).second) {
            throw Damaged("its publication log is invalid");
        }
    }
    journal.run = run_of(root);
    journal.files = files_of(root, "files", folder);
    for (const auto& [path, file] : journal.files) {
        const auto step = journal.steps.find(file.step);
        // An older publication may survive a failed attempt with a different digest.
        if (step == journal.steps.end() ||
            (step->second.generation == file.generation && step->second.digest != file.digest)) {
            throw Damaged("its publication log is invalid");
        }
    }
    journal.found = found_of(root, folder);
    journal.publishing = text_of(root, "publishing");
    if (!journal.publishing.empty()) {
        const auto& id = journal.publishing;
        if (!hexadecimal(id, 16) ||
            std::none_of(journal.steps.begin(), journal.steps.end(), [&](const auto& item) {
                return item.second.state == StepState::running && item.second.generation == id;
            })) {
            throw Damaged("its publication log is invalid");
        }
        const auto log = detail::publication_log(folder, id);
        std::error_code error;
        const auto status = fs::symlink_status(log, error);
        if (status.type() == fs::file_type::not_found) {
            return journal;
        }
        if (!fs::is_regular_file(status) || fs::hard_link_count(log, error) != 1) {
            throw Damaged("its publication log is invalid");
        }
        std::set<fs::path> seen;
        std::ifstream input(log, std::ios::binary);
        std::string line;
        while (std::getline(input, line) && !input.eof()) {
            const auto note = parse_json(line);
            if (!note || !note->object()) {
                throw Damaged("its publication log is invalid");
            }
            const auto publications = files_of(*note, "files", folder);
            if (publications.size() != 1) {
                throw Damaged("its publication log is invalid");
            }
            const auto& [path, file] = *publications.begin();
            const auto step = journal.steps.find(file.step);
            if (!seen.insert(path).second || file.generation != id || step == journal.steps.end() ||
                step->second.state != StepState::running || step->second.generation != id ||
                step->second.digest != file.digest) {
                throw Damaged("its publication log is invalid");
            }
            // A stop before rename leaves the previous publication (e.g. before plate solving).
            detail::confirm_publications(journal, publications);
        }
        if (!input.eof() || input.bad()) {
            throw Damaged("its publication log is invalid");
        }
    }
    return journal;
}

// --- Reuse ---------------------------------------------------------------------------------

/// A step of one result per light, whose lights can be made one by one.
bool per_light(const Step& step) {
    return step.kind == StepKind::calibration || step.kind == StepKind::line_pattern ||
           step.kind == StepKind::debayer;
}

/// Whether the step looks for the defects that recur, which need all the group's lights.
bool series(const Step& step) {
    if (step.kind != StepKind::calibration || step.inputs.size() < fewest_series_frames) {
        return false;
    }
    return step.calibration.cosmetic_correction ? step.calibration.cosmetic_correction->series
                                                : step.calibration.series_defects;
}

bool there(const fs::path& file) {
    std::error_code error;
    return fs::exists(file, error);
}

struct RegisteredMeasures {
    const JournalMeasures* measures;
    std::size_t fitted;
};

/// Replay all active rules against the recorded inputs, even after intermediate removal.
bool valid_review(const Step& step, const JournalStep& entry, const std::set<fs::path>& inputs,
                  const std::map<fs::path, RegisteredMeasures>& registered,
                  const std::map<fs::path, std::size_t>& fitted_stars) {
    if (entry.kept.size() != entry.frames_done ||
        entry.kept.size() + entry.left_out.size() != inputs.size()) {
        return false;
    }
    std::set<review::Measure> required;
    for (const auto& rule : step.rules) {
        if (rule.on && review::from_header(rule.measure)) {
            required.insert(rule.measure);
        }
    }
    if (!required.empty() && entry.measures.size() != inputs.size()) {
        return false;
    }
    for (const auto& [path, values] : entry.measures) {
        if (!inputs.contains(path) || (!step.measure_weight && std::isfinite(values.weight)) ||
            (required.empty() && !std::isfinite(values.weight)) ||
            values.header.size() != required.size() ||
            !std::ranges::all_of(required, [&](auto key) { return values.header.contains(key); })) {
            return false;
        }
    }
    std::vector<fs::path> ordered;
    std::vector<std::string> filters;
    for (std::size_t i = 0; i < step.inputs.size(); ++i) {
        auto path = journal_normal(step.inputs[i]);
        if (inputs.contains(path)) {
            ordered.push_back(std::move(path));
            filters.push_back(i < step.filters.size() ? step.filters[i] : std::string());
        }
    }
    if (step.rules.empty() || ordered.size() < step.least_lights) {
        return entry.kept == ordered && entry.left_out.empty();
    }
    using review::Measure;
    review::MeasureTable table;
    for (auto& column : table) {
        column.resize(ordered.size(), std::numeric_limits<double>::quiet_NaN());
    }
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        const auto found = registered.find(ordered[i]);
        if (found == registered.end()) {
            return false;
        }
        const auto& m = *found->second.measures;
        table[static_cast<std::size_t>(Measure::stars)][i] =
            fitted_stars.contains(ordered[i]) ? static_cast<double>(found->second.fitted) : m.stars;
        table[static_cast<std::size_t>(Measure::fwhm)][i] = m.fwhm;
        table[static_cast<std::size_t>(Measure::eccentricity)][i] = m.eccentricity;
        table[static_cast<std::size_t>(Measure::background)][i] = m.background;
        table[static_cast<std::size_t>(Measure::noise)][i] = m.noise;
        if (const auto row = entry.measures.find(ordered[i]); row != entry.measures.end()) {
            table[static_cast<std::size_t>(Measure::weight)][i] = row->second.weight;
            for (const auto& [measure, value] : row->second.header) {
                table[static_cast<std::size_t>(measure)][i] = value;
            }
        }
    }
    const auto grouping = review::group_frames(filters, step.per_filter);
    const auto outcome = review::apply_rules(step.rules, table, grouping);
    auto kept = entry.kept.begin();
    auto rejected = entry.left_out.begin();
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        if (kept != entry.kept.end() && *kept == ordered[i] && !outcome.rejecting[i]) {
            ++kept;
        } else if (rejected != entry.left_out.end() && *rejected == ordered[i] &&
                   outcome.rejecting[i]) {
            ++rejected;
        } else {
            return false;
        }
    }
    return kept == entry.kept.end() && rejected == entry.left_out.end();
}

/// Only compare a finished step with the producers it actually read. An older generation is
/// stale, not evidence that the journal is damaged. Check in plan order so a missing producer
/// cannot lend credibility to a consumer.
std::optional<std::string> inconsistent_step(const Plan& plan,
                                             const std::vector<StepDigest>& digests,
                                             const Journal& journal,
                                             std::map<fs::path, std::size_t>& fitted_stars) {
    const auto sources = detail::plan_sources(plan);
    const auto made = producers(plan);
    std::vector<const JournalStep*> current(plan.steps.size());
    std::set<fs::path> successful;
    std::map<fs::path, RegisteredMeasures> registered;
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        const auto& step = plan.steps[i];
        // Decide on the whole stack before any exclusions, even if review or integration
        // has yet to run. Registrations of a target are taken together or all made anew.
        if (!fitted_stars.empty() &&
            (step.kind == StepKind::measures || step.kind == StepKind::integration) &&
            std::ranges::any_of(step.inputs, [&](const auto& file) {
                return fitted_stars.contains(journal_normal(file));
            })) {
            for (const auto& file : step.inputs) {
                const auto found = registered.find(journal_normal(file));
                if (found != registered.end()) {
                    fitted_stars.emplace(found->first, found->second.fitted);
                }
            }
        }
        const auto it = journal.steps.find(digests[i].key);
        if (it == journal.steps.end() || it->second.digest != digests[i].digest) {
            continue;
        }
        const auto& entry = it->second;
        if ((entry.state != StepState::done && entry.state != StepState::done_with_failures) ||
            entry.sources.size() != sources[i].size() ||
            !std::all_of(sources[i].begin(), sources[i].end(), [&](auto k) {
                const auto source = entry.sources.find(digests[k].key);
                return current[k] && source != entry.sources.end() &&
                       source->second == current[k]->generation;
            })) {
            continue;
        }
        current[i] = &entry;
        const auto available = [&](const fs::path& path) {
            const auto file = journal_normal(path);
            return !made.contains(file) || successful.contains(file);
        };
        std::set<fs::path> inputs;
        std::map<fs::path, fs::path> pairs;
        for (std::size_t n = 0; n < step.inputs.size(); ++n) {
            const auto input = journal_normal(step.inputs[n]);
            if (available(input)) {
                inputs.insert(input);
            }
            if (n < step.outputs.size()) {
                pairs[input] = journal_normal(step.outputs[n]);
            }
        }
        const std::set<fs::path> outputs(entry.outputs.begin(), entry.outputs.end());
        if (outputs.size() != entry.outputs.size() ||
            (step.kind != StepKind::measures && (!entry.kept.empty() || !entry.left_out.empty())) ||
            (step.kind != StepKind::integration && !entry.integrated.empty()) ||
            (step.kind != StepKind::registration && !entry.record.empty()) ||
            (step.kind != StepKind::registration && step.kind != StepKind::measures &&
             !entry.measures.empty()) ||
            (step.kind != StepKind::registration && step.kind != StepKind::reference &&
             !entry.reference.empty())) {
            return step.title;
        }
        if (!std::all_of(entry.results.begin(), entry.results.end(),
                         [&](const auto& file) { return outputs.contains(file); })) {
            return step.title;
        }
        switch (step.kind) {
        case StepKind::calibration:
        case StepKind::debayer:
        case StepKind::line_pattern:
            if (outputs.size() != entry.frames_done) {
                return step.title;
            }
            for (const auto& [input, output] : pairs) {
                if (outputs.contains(output) && !available(input)) {
                    return step.title;
                }
            }
            break;
        case StepKind::reference:
            if (!inputs.contains(entry.reference)) {
                return step.title;
            }
            break;
        case StepKind::registration: {
            auto reference = step.registration.reference.value_or(fs::path{});
            for (auto k : sources[i]) {
                if (plan.steps[k].kind == StepKind::reference) {
                    reference = current[k]->reference;
                }
            }
            const auto record = parse_registration_record(entry.record);
            if (journal_normal(reference) != entry.reference || !available(reference) ||
                journal_normal(record.reference) != entry.reference ||
                record.frames.size() != inputs.size() ||
                entry.measures.size() != entry.frames_done ||
                outputs.size() != entry.frames_done + (!step.record.empty() ? 1U : 0U) ||
                (!step.record.empty() && !outputs.contains(journal_normal(step.record)))) {
                return step.title;
            }
            std::size_t count = 0;
            for (const auto& frame : record.frames) {
                const auto input = journal_normal(frame.input);
                const auto output = journal_normal(frame.output);
                if (!inputs.erase(input) || (frame.is_reference && input != entry.reference)) {
                    return step.title;
                }
                if (frame.status == RegisteredFrame::Status::registered) {
                    if (!pairs.contains(input) || pairs.at(input) != output ||
                        !outputs.contains(output) || !entry.measures.contains(output) ||
                        entry.measures.at(output).stars !=
                            static_cast<double>(frame.candidates.value_or(frame.stars))) {
                        return step.title;
                    }
                    registered.emplace(output,
                                       RegisteredMeasures{&entry.measures.at(output), frame.stars});
                    if (!frame.candidates) {
                        fitted_stars.emplace(output, frame.stars);
                    }
                    ++count;
                } else if (!output.empty()) {
                    return step.title;
                }
            }
            if (count != entry.frames_done) {
                return step.title;
            }
            break;
        }
        case StepKind::measures:
            if (!valid_review(step, entry, inputs, registered, fitted_stars)) {
                return step.title;
            }
            break;
        case StepKind::plate_solve:
            if (!outputs.contains(journal_normal(step.output))) {
                return step.title;
            }
            break;
        case StepKind::integration:
            // Each requested stack or channel is mandatory. Rejection maps are optional.
            if ((step.colour_stack && !outputs.contains(journal_normal(step.output))) ||
                !std::ranges::all_of(
                    step.channel_stacks,
                    [&](const auto& path) { return outputs.contains(journal_normal(path)); }) ||
                (!step.weights_csv.empty() &&
                 !outputs.contains(journal_normal(step.weights_csv))) ||
                entry.results != entry.outputs) {
                return step.title;
            }
            for (auto k : sources[i]) {
                if (plan.steps[k].kind == StepKind::measures) {
                    for (const auto& path : current[k]->left_out) {
                        inputs.erase(path);
                    }
                }
            }
            for (const auto& path : step.left_out_by_hand) {
                inputs.erase(journal_normal(path));
            }
            if (entry.integrated.size() != entry.frames_done) {
                return step.title;
            }
            if (!step.weighted_copies.empty()) {
                const std::set<fs::path> included(entry.integrated.begin(), entry.integrated.end());
                for (const auto& [source, copy] : step.weighted_copies) {
                    if (included.contains(journal_normal(source)) !=
                        outputs.contains(journal_normal(copy))) {
                        return step.title;
                    }
                }
            }
            for (const auto& path : entry.integrated) {
                if (!inputs.erase(path) ||
                    (step.normalised && !step.integration.local_fallback &&
                     !successful.contains(journal_normal(
                         local_normalisation_path(path, step.normalisation_folder))))) {
                    return step.title;
                }
            }
            break;
        default:
            break;
        }
        successful.insert(outputs.begin(), outputs.end());
    }
    return std::nullopt;
}

class Reuser {
  public:
    Reuser(const Plan& plan, ReusePlan& reuse) : plan_(plan), reuse_(reuse) {}

    void decide(RunStop stop) {
        const std::size_t count = plan_.steps.size();
        const Journal& journal = reuse_.journal;
        entries_.assign(count, nullptr);
        missing_.assign(count, {});
        made_ = producers(plan_);
        sources_ = detail::plan_sources(plan_);
        std::set<std::string> solvers;
        for (std::size_t i = 0; i < count; ++i) {
            if (plan_.steps[i].kind == StepKind::plate_solve) {
                solvers.insert(reuse_.digests[i].key);
            }
        }
        std::set<fs::path> removable;
        for (const Step& step : plan_.steps) {
            for (const fs::path& file : step.remove_after) {
                removable.insert(journal_normal(file));
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            const Step& step = plan_.steps[i];
            const StepDigest& digest = reuse_.digests[i];
            const auto found = journal.steps.find(digest.key);
            if (found == journal.steps.end() || found->second.digest != digest.digest) {
                continue;
            }
            const JournalStep& entry = found->second;
            if (entry.state == StepState::running) {
                // Stopped without cleaning up: what it wrote completely under this digest, of
                // the steps it reads as it read them, is taken, the rest made.
                if (per_light(step) && !series(step) && read_present(i, entry)) {
                    reuse_.steps[i] = StepReuse::complete;
                }
                continue;
            }
            if ((entry.state != StepState::done && entry.state != StepState::done_with_failures) ||
                journal.found.make.count(digest.key) > 0 || !read_present(i, entry)) {
                // Not done; or the run that started made it whatever was recorded of it; or it
                // read another execution of a step before it than the journal holds now.
                continue;
            }
            entries_[i] = &entry;
            bool changed = false;
            for (const fs::path& output : entry.outputs) {
                const auto stamp = detail::file_stamp(output);
                if (!stamp) {
                    missing_[i].push_back(output);
                    continue;
                }
                // The file as the journal knows it, written last by the step under its present
                // digest or by a plate solving of this plan after it.
                const auto known = journal.files.find(output);
                if (known == journal.files.end() || known->second.size != stamp->size ||
                    known->second.time != stamp->time ||
                    (known->second.step == digest.key &&
                     (known->second.digest != digest.digest ||
                      known->second.generation != entry.generation)) ||
                    (known->second.step != digest.key &&
                     (step.kind == StepKind::plate_solve ||
                      solvers.count(known->second.step) == 0))) {
                    changed = true;
                } else {
                    reuse_.finished[i].push_back(output);
                }
            }
            if (changed) {
                continue;
            }
            reuse_.earlier[i] = entry.time;
            if (missing_[i].empty()) {
                reuse_.steps[i] = StepReuse::take;
            } else if (std::all_of(missing_[i].begin(), missing_[i].end(),
                                   [&](const fs::path& file) { return removable.count(file); })) {
                reuse_.steps[i] = StepReuse::take_without_files;
            } else {
                remake(i);
            }
        }
        // A retry can force a whole target to register again. Check the stopped run first.
        for (std::size_t i = 0; i < count; ++i) {
            if (plan_.steps[i].kind == StepKind::measures && reuse_.steps[i] == StepReuse::take &&
                std::all_of(sources_[i].begin(), sources_[i].end(),
                            [&](auto source) { return reuse_.steps[source] == StepReuse::take; })) {
                reuse_.reviewable.insert(i);
            }
        }
        // What the steps that run read makes the steps that made it run as well, and what a step
        // that runs makes makes the steps that read it run, until nothing changes.
        for (bool changed = true; changed;) {
            changed = couple_registrations() || solve_afresh() || pass_on();
            const std::set<fs::path> wanted = demanded(stop);
            for (std::size_t i = 0; i < count; ++i) {
                if (reuse_.steps[i] != StepReuse::take_without_files) {
                    continue;
                }
                if (std::any_of(missing_[i].begin(), missing_[i].end(),
                                [&](const fs::path& file) { return wanted.count(file) > 0; })) {
                    remake(i);
                    changed = true;
                }
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (reuse_.steps[i] == StepReuse::make || reuse_.steps[i] == StepReuse::complete) {
                reuse_.earlier[i].clear();
                reuse_.finished[i].clear();
            }
            if (reuse_.steps[i] == StepReuse::complete) {
                reuse_.finished[i] = finished(i);
            }
            if (reuse_.steps[i] == StepReuse::take ||
                reuse_.steps[i] == StepReuse::take_without_files ||
                plan_.steps[i].kind == StepKind::plate_solve) {
                continue;
            }
            const std::vector<fs::path>& kept = reuse_.finished[i];
            for (const fs::path& file : made_files(plan_.steps[i])) {
                const fs::path normal = journal_normal(file);
                if (is_input(plan_.steps[i], normal) || !detail::file_stamp(normal) ||
                    detail::journal_knows(journal, normal) ||
                    std::find(kept.begin(), kept.end(), normal) != kept.end()) {
                    continue;
                }
                reuse_.unknown.push_back({i, file});
            }
        }
    }

    /// Whether the file (a normal path) is an input of the step: a light that goes on as it is.
    static bool is_input(const Step& step, const fs::path& normal) {
        return std::any_of(step.inputs.begin(), step.inputs.end(),
                           [&](const fs::path& input) { return journal_normal(input) == normal; });
    }

  private:
    /// Whether the entry of step i read the executions of the steps before it that the journal
    /// holds now: each with a generation, the one the entry recorded.
    bool read_present(std::size_t i, const JournalStep& entry) const {
        if (entry.sources.size() != sources_[i].size() || entry.generation.empty()) {
            return false;
        }
        for (const std::size_t source : sources_[i]) {
            const std::string& key = reuse_.digests[source].key;
            const auto present = reuse_.journal.steps.find(key);
            const auto read = entry.sources.find(key);
            if (present == reuse_.journal.steps.end() || present->second.generation.empty() ||
                read == entry.sources.end() || read->second != present->second.generation) {
                return false;
            }
        }
        return true;
    }

    /// Only the latest publication can prove that this execution delivered a light.
    std::vector<fs::path> finished(std::size_t i) const {
        const Step& step = plan_.steps[i];
        const StepDigest& digest = reuse_.digests[i];
        const auto found = reuse_.journal.steps.find(digest.key);
        const JournalStep* entry =
            found != reuse_.journal.steps.end() && found->second.digest == digest.digest
                ? &found->second
                : nullptr;
        std::vector<fs::path> files;
        for (const fs::path& output : step.outputs) {
            const fs::path normal = journal_normal(output);
            const auto stamp = detail::file_stamp(normal);
            const auto known = reuse_.journal.files.find(normal);
            if (stamp && entry && known != reuse_.journal.files.end() &&
                known->second.step == digest.key && known->second.digest == digest.digest &&
                known->second.generation == entry->generation &&
                known->second.size == stamp->size && known->second.time == stamp->time &&
                (entry->state == StepState::running ||
                 std::find(entry->outputs.begin(), entry->outputs.end(), normal) !=
                     entry->outputs.end())) {
                files.push_back(normal);
            }
        }
        return files;
    }

    /// The step is made: its missing lights only where it can make them one by one.
    void remake(std::size_t i) {
        const Step& step = plan_.steps[i];
        reuse_.steps[i] = per_light(step) && !series(step) ? StepReuse::complete : StepReuse::make;
    }

    /// A step that reads what a step that runs makes runs as well, whole: nothing proves that the
    /// step made the same again (the journal holds no content of results).
    bool pass_on() {
        bool changed = false;
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            if (reuse_.steps[i] == StepReuse::make) {
                continue;
            }
            for (const std::size_t source : sources_[i]) {
                const StepReuse made = reuse_.steps[source];
                if (made == StepReuse::make || made == StepReuse::complete) {
                    reuse_.steps[i] = StepReuse::make;
                    changed = true;
                    break;
                }
            }
        }
        return changed;
    }

    /// The registrations of a target are made all or none, so that its record stays whole.
    bool couple_registrations() {
        std::set<std::string> targets;
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            if (plan_.steps[i].kind == StepKind::registration &&
                reuse_.steps[i] == StepReuse::make) {
                targets.insert(plan_.steps[i].target);
            }
        }
        bool changed = false;
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            if (plan_.steps[i].kind == StepKind::registration &&
                targets.count(plan_.steps[i].target) > 0 && reuse_.steps[i] != StepReuse::make) {
                reuse_.steps[i] = StepReuse::make;
                changed = true;
            }
        }
        return changed;
    }

    /// A plate solving made again solves its result as the step before wrote it: where an
    /// earlier plate solving wrote a solution into it, that step is made again too.
    bool solve_afresh() {
        bool changed = false;
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            if (plan_.steps[i].kind != StepKind::plate_solve ||
                reuse_.steps[i] != StepReuse::make) {
                continue;
            }
            const fs::path result = journal_normal(plan_.steps[i].output);
            const auto producer = made_.find(result);
            const auto known = reuse_.journal.files.find(result);
            if (producer == made_.end() || known == reuse_.journal.files.end() ||
                known->second.step == reuse_.digests[producer->second].key ||
                reuse_.steps[producer->second] == StepReuse::make) {
                continue;
            }
            reuse_.steps[producer->second] = StepReuse::make;
            changed = true;
        }
        return changed;
    }

    /// The files that the steps that run read and that are not there.
    std::set<fs::path> demanded(RunStop stop) const {
        std::set<fs::path> wanted;
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            const StepReuse decision = reuse_.steps[i];
            if (decision != StepReuse::make && decision != StepReuse::complete) {
                continue;
            }
            const auto& step = plan_.steps[i];
            if (stop != RunStop::never &&
                (step.kind == StepKind::drizzle || step.kind == StepKind::integration ||
                 step.kind == StepKind::local_normalisation)) {
                for (const auto& measures : plan_.steps) {
                    if (measures.kind == StepKind::measures && measures.review &&
                        measures.scope.key == step.scope.key) {
                        for (const auto& light : measures.inputs) {
                            wanted.insert(journal_normal(light));
                        }
                    }
                }
            }
            for (const fs::path& file : reads(i)) {
                const fs::path normal = journal_normal(file);
                if (!there(normal)) {
                    wanted.insert(normal);
                }
            }
        }
        return wanted;
    }

    /// The files step i reads as it is to run.
    std::vector<fs::path> reads(std::size_t i) const {
        const Step& step = plan_.steps[i];
        std::vector<fs::path> files;
        if (reuse_.steps[i] == StepReuse::complete) {
            // The lights whose results are missing.
            for (std::size_t k = 0; k < step.inputs.size(); ++k) {
                if (k >= step.outputs.size() || !there(step.outputs[k])) {
                    files.push_back(step.inputs[k]);
                }
            }
        } else {
            files = step.inputs;
        }
        const std::vector<fs::path> more = read_files(step);
        files.insert(files.end(), more.begin() + static_cast<std::ptrdiff_t>(step.inputs.size()),
                     more.end());
        for (const std::size_t need : step.needs) {
            const Step& needed = plan_.steps[need];
            if (step.kind == StepKind::registration && needed.kind == StepKind::reference &&
                entries_[need] != nullptr && reuse_.steps[need] != StepReuse::make) {
                // The reference chosen in the earlier run.
                files.push_back(entries_[need]->reference);
            }
            if (step.kind == StepKind::integration &&
                needed.kind == StepKind::local_normalisation) {
                files.insert(files.end(), needed.outputs.begin(), needed.outputs.end());
            }
        }
        if (step.kind == StepKind::plate_solve) {
            files.push_back(step.output);
        }
        return files;
    }

    const Plan& plan_;
    ReusePlan& reuse_;
    std::vector<const JournalStep*> entries_;
    std::vector<std::vector<fs::path>> missing_;
    std::map<fs::path, std::size_t> made_;
    std::vector<std::vector<std::size_t>> sources_;
};

/// The files the steps read that no step makes: the raw frames and given masters.
std::vector<fs::path> raw_files(const Plan& plan, const std::map<fs::path, std::size_t>& made) {
    std::vector<fs::path> raw;
    for (const Step& step : plan.steps) {
        for (const fs::path& file : read_files(step)) {
            const fs::path normal = journal_normal(file);
            if (made.count(normal) == 0) {
                raw.push_back(normal);
            }
        }
    }
    return raw;
}

/// The key and digests of each step; catalogue gives the identity of the star catalogue of a
/// plate solving by its key.
std::vector<StepDigest>
digests_of(const Plan& plan, const std::function<std::string(const std::string&)>& catalogue) {
    const auto sources = detail::plan_sources(plan);
    std::vector<StepDigest> digests(plan.steps.size());
    const std::map<fs::path, std::size_t> made = producers(plan);
    // The digests of the content of the raw frames and given masters, read at once.
    std::map<fs::path, std::string> contents;
    if (plan.arrangement.run.compare_content) {
        contents = detail::content_digests(raw_files(plan, made), plan.arrangement.run.memory());
    }
    std::set<std::string> keys;
    const std::string program(version());
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        const Step& step = plan.steps[i];
        StepDigest& digest = digests[i];
        digest.key = key_of(plan, step);
        // Keys are unique within a plan.
        for (std::size_t n = 2; !keys.insert(digest.key).second; ++n) {
            digest.key = key_of(plan, step) + "#" + std::to_string(n);
        }
        digest.settings =
            sha(settings_text(plan, step,
                              step.kind == StepKind::plate_solve ? catalogue(digest.key) : "") +
                "\n" + plan_text(plan, step));

        std::string inputs;
        for (const fs::path& file : read_files(step)) {
            const fs::path normal = journal_normal(file);
            const auto producer = made.find(normal);
            if (producer != made.end() && producer->second < i) {

                continue;
            }
            inputs += "file " + utf8(normal);
            if (const auto stamp = detail::file_stamp(file)) {
                inputs += " " + std::to_string(stamp->size) + " " + stamp->time;
                if (plan.arrangement.run.compare_content) {
                    const auto content = contents.find(normal);
                    inputs += content != contents.end() ? " content " + content->second
                                                        : std::string(" unreadable");
                }
                if (const std::string decoder = starbench::detail::file_decoder(file);
                    !decoder.empty()) {
                    inputs += " decoded by " + decoder;
                }
                inputs += "\n";
            } else {
                inputs += " missing\n";
            }
        }
        for (const auto need : sources[i]) {
            inputs += "step " + digests[need].digest + "\n";
        }
        digest.inputs = sha(inputs);
        digest.digest =
            sha("starbench preprocessing step\nversion " + program + "\nkey " + digest.key +
                "\nsettings " + digest.settings + "\ninputs " + digest.inputs + "\n");
    }
    return digests;
}

/// Whether the path lies in the folder (both normal).
bool inside(const fs::path& path, const fs::path& folder) {
    const fs::path relative = path.lexically_relative(folder);
    return !relative.empty() && *relative.begin() != ".." && relative != ".";
}

/// A file the journal may not list (preprocessing_journal.h): one listed under the key and digest
/// of a step of the plan (among the files of its entry, as being written or replaced, among the
/// files of the runs or those the start replaces) that the step does not make; or one listed
/// otherwise, a file of an earlier plan, that lies outside the output folder and that the plan
/// does not make. None where the journal lists none.
std::optional<fs::path> foreign_file(const Plan& plan, const std::vector<StepDigest>& digests,
                                     const Journal& journal) {
    const fs::path folder = journal_normal(plan.output_folder);
    std::set<fs::path> made;
    // The files of each step of the plan, by its key and digest.
    std::map<std::pair<std::string, std::string>, std::set<fs::path>> steps;
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        std::set<fs::path>& own = steps[{digests[i].key, digests[i].digest}];
        for (const fs::path& file : made_files(plan.steps[i])) {
            own.insert(journal_normal(file));
        }
        if (plan.steps[i].kind == StepKind::plate_solve) {
            own.insert(journal_normal(plan.steps[i].output));
        }
        made.insert(own.begin(), own.end());
    }
    const auto foreign = [&](const fs::path& file, const std::string& key,
                             const std::string& digest) {
        const auto planned = steps.find({key, digest});
        if (planned != steps.end()) {
            return planned->second.count(file) == 0;
        }
        return !inside(file, folder) && made.count(file) == 0;
    };
    for (const auto& [key, entry] : journal.steps) {
        for (const std::vector<fs::path>* list :
             {&entry.outputs, &entry.writing, &entry.replacing}) {
            for (const fs::path& file : *list) {
                if (foreign(file, key, entry.digest)) {
                    return file;
                }
            }
        }
    }
    for (const auto* files : {&journal.files, &journal.found.replaced}) {
        for (const auto& [file, stamp] : *files) {
            if (foreign(file, stamp.step, stamp.digest)) {
                return file;
            }
        }
    }
    return std::nullopt;
}

} // namespace

std::vector<std::vector<std::size_t>> detail::plan_sources(const Plan& plan) {
    const std::map<fs::path, std::size_t> made = producers(plan);
    std::vector<std::vector<std::size_t>> sources(plan.steps.size());
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        std::vector<std::size_t>& found = sources[i];
        for (const std::size_t need : plan.steps[i].needs) {
            if (need < i) {
                found.push_back(need);
            }
        }
        for (const fs::path& file : read_files(plan.steps[i])) {
            const auto producer = made.find(journal_normal(file));
            if (producer != made.end() && producer->second < i) {
                found.push_back(producer->second);
            }
        }
        // The registration that writes the target's record writes the parts of the target's
        // registrations before it.
        if (plan.steps[i].kind == StepKind::registration && !plan.steps[i].record.empty()) {
            for (std::size_t k = 0; k < i; ++k) {
                if (plan.steps[k].kind == StepKind::registration &&
                    plan.steps[k].target == plan.steps[i].target) {
                    found.push_back(k);
                }
            }
        }
        std::sort(found.begin(), found.end());
        found.erase(std::unique(found.begin(), found.end()), found.end());
    }
    return sources;
}

fs::path detail::publication_log(const fs::path& folder, const std::string& generation) {
    return folder / "logs" / ("published-" + generation + ".jsonl");
}

void detail::record_publication(NewFile& log, std::map<fs::path, JournalFile>& pending,
                                const JournalStep& entry, const fs::path& folder,
                                const fs::path& temporary, const fs::path& destination) {
    auto stamp = file_stamp(temporary);
    if (!stamp) {
        throw ProcessError("Cannot read the stamp of the finished temporary file.");
    }
    stamp->step = entry.key;
    stamp->digest = entry.digest;
    stamp->generation = entry.generation;
    const auto file = journal_normal(destination);
    JsonWriter note;
    note.begin_object();
    write_files(note, "files", {{file, *stamp}}, folder);
    note.end_object();
    auto line = note.text();
    std::erase(line, '\n');
    line += '\n';
    try {
        const bool first = !log.is_open();
        if (first && !log.create(publication_log(folder, entry.generation))) {
            throw ProcessError("Cannot create the publication log.");
        }
        log.write(line);
        log.flush();
        if (first) {
            sync_directory(publication_log(folder, entry.generation).parent_path());
        }
    } catch (const std::system_error&) {
        throw ProcessError("Cannot record publication of " + utf8(destination));
    }
    pending[file] = std::move(*stamp);
}

void detail::confirm_publications(Journal& journal,
                                  const std::map<fs::path, JournalFile>& pending) {
    for (const auto& [path, file] : pending) {
        const auto stamp = file_stamp(path);
        if (stamp && stamp->time == file.time && stamp->size == file.size) {
            journal.files[path] = file;
        }
    }
}

std::optional<std::string> frame_identity(const fs::path& file) {
    return detail::change_identity(file);
}

bool same_frame_revision(std::string_view first, std::string_view second) {
    const auto end = first.find('|');
    return end != std::string_view::npos && second.find('|') == end &&
           first.substr(0, end) == second.substr(0, end);
}

std::optional<std::string> frame_digest(const fs::path& file) {
    std::vector<char> buffer(1024 * 1024);
    return detail::read_digest(file, buffer);
}

bool continues_review(const JournalRun& latest, const Arrangement& arrangement) {
    if (arrangement.run.existing != ExistingResults::skip ||
        latest.state == JournalRunState::done ||
        (latest.state != JournalRunState::waiting && !latest.reviewed)) {
        return false;
    }
    try {
        return parse_arrangement(latest.arrangement).frames == arrangement.frames;
    } catch (const ArrangementError&) {
        return false;
    }
}

fs::path journal_path(const fs::path& output_folder) {
    return output_folder / "logs" / "journal.json";
}

std::string_view journal_trust_identifier(JournalTrust trust) noexcept {
    switch (trust) {
    case JournalTrust::absent:
        return "absent";
    case JournalTrust::trusted:
        return "trusted";
    case JournalTrust::other_version:
        return "other_version";
    case JournalTrust::damaged:
        break;
    }
    return "damaged";
}

std::string_view journal_run_state_identifier(JournalRunState state) noexcept {
    switch (state) {
    case JournalRunState::running:
        return "running";
    case JournalRunState::done:
        return "done";
    case JournalRunState::unfinished:
        return "unfinished";
    case JournalRunState::waiting:
        return "waiting";
    case JournalRunState::cancelled:
        break;
    }
    return "cancelled";
}

std::string_view step_reuse_identifier(StepReuse reuse) noexcept {
    switch (reuse) {
    case StepReuse::make:
        return "make";
    case StepReuse::take:
        return "take";
    case StepReuse::take_without_files:
        return "take_without_files";
    case StepReuse::complete:
        break;
    }
    return "complete";
}

JournalReading read_journal(const fs::path& output_folder) {
    JournalReading reading;
    const fs::path file = journal_path(output_folder);
    std::error_code error;
    if (output_folder.empty() || !fs::exists(file, error)) {
        return reading;
    }
    if (!fs::is_regular_file(fs::symlink_status(file, error))) {
        reading.trust = JournalTrust::damaged;
        set_reason(reading, "it cannot be read");
        return reading;
    }
    const fs::path folder = journal_normal(output_folder);
    std::ifstream stream(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(stream)),
                           std::istreambuf_iterator<char>());
    if (!stream && !stream.eof()) {
        reading.trust = JournalTrust::damaged;
        set_reason(reading, "it cannot be read");
        return reading;
    }
    const std::optional<JsonValue> root = parse_json(text);
    if (!root || root->object() == nullptr) {
        reading.trust = JournalTrust::damaged;
        set_reason(reading, "it is no JSON object");
        return reading;
    }
    try {
        // The latest run, also where the rest is not trusted.
        reading.run = run_of(*root);
    } catch (const Damaged&) {
        reading.run.reset();
    }
    try {
        if (text_of(*root, "format") != journal_format) {
            throw Damaged("it is of another format");
        }
        const double format_version = number_of(*root, "version");
        if (format_version != static_cast<double>(journal_version)) {
            reading.trust = JournalTrust::other_version;
            set_reason(reading, "it is of another format version");
            return reading;
        }
        const std::string written_by = text_of(*root, "program_version");
        if (written_by != version()) {
            reading.trust = JournalTrust::other_version;
            set_reason(reading, "it was written by version {1} of the program",
                       {written_by.empty() ? std::string("unknown") : written_by});
            return reading;
        }
        reading.journal = journal_of(*root, folder);
        reading.trust = JournalTrust::trusted;
    } catch (const Damaged& damage) {
        reading.trust = JournalTrust::damaged;
        set_reason(reading, damage.form(), damage.values());
        reading.journal = Journal{};
    }
    return reading;
}

std::string journal_json(const Journal& journal, const fs::path& output_folder) {
    const fs::path folder = journal_normal(output_folder);
    preprocessing::detail::JsonWriter json;
    json.begin_object();
    json.member("format", journal_format);
    json.member("version", static_cast<std::int64_t>(journal_version));
    json.member("program_version", journal.program_version);
    if (!journal.publishing.empty()) {
        json.member("publishing", journal.publishing);
    }
    if (journal.run) {
        const JournalRun& run = *journal.run;
        json.key("run");
        json.begin_object();
        json.member("identity", run.identity);
        json.member("state", journal_run_state_identifier(run.state));
        json.member("started", run.started);
        json.member("ended", run.ended);
        json.member("arrangement", run.arrangement);
        if (run.reviewed) {
            json.member("reviewed", true);
        }
        if (!run.accepted.empty()) {
            json.key("accepted");
            json.begin_array();
            for (const auto& id : run.accepted) {
                json.value(id);
            }
            json.end_array();
        }
        if (run.stops_for_review) {
            json.member("stops_for_review", true);
        }
        if (!run.waiting.empty()) {
            json.key("waiting");
            json.begin_array();
            for (const std::string& key : run.waiting) {
                json.value(key);
            }
            json.end_array();
        }
        if (run.seconds > 0.0) {
            json.member("seconds", run.seconds);
        }
        json.end_object();
    }
    json.key("steps");
    json.begin_array();
    for (const auto& [key, step] : journal.steps) {
        json.begin_object();
        json.member("key", key);
        json.member("title", step.title);
        json.member("state", step_state_identifier(step.state));
        json.member("time", step.time);
        json.member("digest", step.digest);
        json.member("inputs_digest", step.inputs_digest);
        json.member("settings_digest", step.settings_digest);
        json.member("summary", step.summary);
        json.member("frames_done", static_cast<std::uint64_t>(step.frames_done));
        json.member("frames_failed", static_cast<std::uint64_t>(step.frames_failed));
        write_paths(json, "outputs", step.outputs, folder);
        write_paths(json, "results", step.results, folder);
        if (!step.reference.empty()) {
            json.member("reference", stored(step.reference, folder));
        }
        write_paths(json, "kept", step.kept, folder);
        write_paths(json, "left_out", step.left_out, folder);
        write_paths(json, "integrated", step.integrated, folder);
        if (!step.measures.empty()) {
            json.key("measures");
            json.begin_array();
            for (const auto& [file, measured] : step.measures) {
                json.begin_object();
                json.member("file", stored(file, folder));
                json.member("stars", measured.stars);
                json.member("fwhm", measured.fwhm);
                json.member("eccentricity", measured.eccentricity);
                json.member("background", measured.background);
                json.member("noise", measured.noise);
                for (const auto& [measure, value] : measured.header) {
                    json.member(review::measure_identifier(measure), value);
                }
                if (std::isfinite(measured.weight)) {
                    json.member("weight", measured.weight);
                }
                json.end_object();
            }
            json.end_array();
        }
        if (!step.record.empty()) {
            json.member("record", step.record);
        }
        if (!step.catalogue.empty()) {
            json.member("catalogue", step.catalogue);
        }
        write_paths(json, "writing", step.writing, folder);
        write_paths(json, "replacing", step.replacing, folder);
        if (!step.generation.empty()) {
            json.member("generation", step.generation);
        }
        if (!step.sources.empty()) {
            json.key("sources");
            json.begin_object();
            for (const auto& [source, generation] : step.sources) {
                json.member(source, generation);
            }
            json.end_object();
        }
        json.end_object();
    }
    json.end_array();
    const JournalFound& found = journal.found;
    if (!found.make.empty() || !found.replaced.empty()) {
        json.key("found");
        json.begin_object();
        if (!found.make.empty()) {
            json.key("make");
            json.begin_array();
            for (const std::string& key : found.make) {
                json.value(key);
            }
            json.end_array();
        }
        if (!found.replaced.empty()) {
            write_files(json, "replaced", found.replaced, folder);
        }
        json.end_object();
    }
    write_files(json, "files", journal.files, folder);
    json.end_object();
    return json.text();
}

std::vector<StepDigest> step_digests(const Plan& plan, std::string_view catalogue) {
    return digests_of(plan, [&](const std::string& /*key*/) { return std::string(catalogue); });
}

std::size_t ReusePlan::taken() const {
    return static_cast<std::size_t>(std::count_if(steps.begin(), steps.end(), [](StepReuse each) {
        return each == StepReuse::take || each == StepReuse::take_without_files;
    }));
}

std::span<const std::string_view> journal_reason_forms() { return reason_forms; }

fs::path run_lock_path(const fs::path& output_folder) {
    return output_folder / "logs" / "run.lock";
}

std::vector<fs::path> unread_contents(const Plan& plan) {
    if (!plan.arrangement.run.compare_content) {
        return {};
    }
    return detail::unread_contents(raw_files(plan, producers(plan)));
}

void read_contents(const std::vector<fs::path>& files, std::size_t memory_budget) {
    static_cast<void>(detail::content_digests(files, memory_budget));
}

bool output_folder_in_use(const fs::path& output_folder) {
    const fs::path file = run_lock_path(output_folder);
    std::error_code error;
    if (output_folder.empty() || !fs::is_regular_file(file, error)) {
        return false;
    }
#ifdef _WIN32
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    OVERLAPPED overlapped{};
    const bool locked = LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0,
                                   1, 0, &overlapped) == 0;
    if (!locked) {
        UnlockFileEx(handle, 0, 1, 0, &overlapped);
    }
    CloseHandle(handle);
    return locked;
#else
    const int descriptor = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        return false;
    }
    int result = -1;
    do {
        result = ::flock(descriptor, LOCK_EX | LOCK_NB);
    } while (result != 0 && errno == EINTR);
    const bool locked = result != 0 && errno == EWOULDBLOCK;
    // Closing the file frees a lock taken here.
    ::close(descriptor);
    return locked;
#endif
}

ReusePlan plan_reuse(const Plan& plan, const StarCatalogue* catalogue, RunStop stop) {
    ReusePlan reuse;
    reuse.skip = plan.arrangement.run.existing == ExistingResults::skip;
    reuse.steps.assign(plan.steps.size(), StepReuse::make);
    reuse.earlier.assign(plan.steps.size(), std::string());
    reuse.finished.assign(plan.steps.size(), {});
    const std::string identity = catalogue != nullptr ? catalogue->identity() : std::string();
    if (plan.output_folder.empty()) {
        reuse.digests = step_digests(plan, identity);
        return reuse;
    }
    JournalReading reading = read_journal(plan.output_folder);
    // Without the catalogue, a plate solving takes the identity its entry holds.
    reuse.digests = digests_of(plan, [&](const std::string& key) {
        if (catalogue != nullptr) {
            return identity;
        }
        const auto entry = reading.journal.steps.find(key);
        return entry != reading.journal.steps.end() ? entry->second.catalogue : std::string();
    });
    if (reading.trust == JournalTrust::trusted) {
        // A journal whose lists of files would remove what the plan does not make is damaged.
        if (const auto foreign = foreign_file(plan, reuse.digests, reading.journal)) {
            reading.trust = JournalTrust::damaged;
            set_reason(reading,
                       "it lists {1} among the files of a step, which the plan does not make in "
                       "the output folder",
                       {utf8(*foreign)});
            reading.journal = Journal{};
        } else if (auto step = inconsistent_step(plan, reuse.digests, reading.journal,
                                                 reuse.fitted_stars)) {
            // If the check found registrations without candidate counts before the mismatch,
            // their fitted counts remain in the plan. No step is taken from a damaged journal.
            reading.trust = JournalTrust::damaged;
            set_reason(
                reading,
                "the lights of the finished step {1} disagree with the plan or its producers",
                {*step});
            reading.journal = Journal{};
        }
    }
    reuse.trust = reading.trust;
    reuse.reason = std::move(reading.reason);
    reuse.reason_form = std::move(reading.reason_form);
    reuse.reason_values = std::move(reading.reason_values);
    reuse.journal = std::move(reading.journal);
    if (reuse.by_journal()) {
        Reuser(plan, reuse).decide(stop);
    } else if (reuse.skip) {
        // No result is taken: those of the plan that are there refuse the run.
        std::set<fs::path> seen;
        for (const Step& step : plan.steps) {
            if (step.kind == StepKind::plate_solve) {
                continue;
            }
            for (const fs::path& file : made_files(step)) {
                const fs::path normal = journal_normal(file);
                if (seen.insert(normal).second && !Reuser::is_input(step, normal) &&
                    detail::file_stamp(normal)) {
                    reuse.unrecorded.push_back(normal);
                }
            }
        }
    }
    return reuse;
}

} // namespace starbench::preprocessing
