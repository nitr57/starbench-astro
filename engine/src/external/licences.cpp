// SPDX-License-Identifier: GPL-3.0-or-later

// Licence agreements of external tools and their acceptance (starbench/external_tool_licences.h).

#include <starbench/external_tool_licences.h>

#include "external/json.h"
#include "external/sha256.h"
#include "external/tool_registry.h"

#include <starbench/external_tools.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace starbench {

namespace {

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::filesystem::path path_from_text(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::string replaced(std::string text, std::string_view marker, const std::string& value) {
    for (std::size_t at = text.find(marker); at != std::string::npos;
         at = text.find(marker, at + value.size())) {
        text.replace(at, marker.size(), value);
    }
    return text;
}

// --- The user's data folder -------------------------------------------------------------------

#if defined(_WIN32)
/// The value of an environment variable; empty if it is not set. The Microsoft runtime marks
/// _wgetenv as unsafe, so the value is copied out with _wdupenv_s; MinGW's import library of
/// msvcrt.dll has no _wdupenv_s, and there _wgetenv is used.
std::filesystem::path environment_folder(const wchar_t* name) {
#if defined(__MINGW32__)
    const wchar_t* found = _wgetenv(name);
    return found != nullptr ? std::filesystem::path(found) : std::filesystem::path();
#else
    wchar_t* value = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&value, &size, name) != 0 || value == nullptr) {
        return {};
    }
    std::filesystem::path result(value);
    std::free(value);
    return result;
#endif
}
#else
std::filesystem::path environment_folder(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0' ? std::filesystem::path(value)
                                              : std::filesystem::path();
}
#endif

/// The user's data folder of Starbench as Qt's AppDataLocation gives it for the organisation and
/// application "Starbench" (QStandardPaths documentation, Qt 6), as for the imported curves.
std::filesystem::path data_folder() {
#if defined(_WIN32)
    const std::filesystem::path base = environment_folder(L"APPDATA");
    if (base.empty()) {
        return {};
    }
    return base / "Starbench" / "Starbench";
#elif defined(__APPLE__)
    const std::filesystem::path home = environment_folder("HOME");
    if (home.empty()) {
        return {};
    }
    return home / "Library" / "Application Support" / "Starbench" / "Starbench";
#else
    std::filesystem::path base = environment_folder("XDG_DATA_HOME");
    if (base.empty() || !base.is_absolute()) {
        const std::filesystem::path home = environment_folder("HOME");
        if (home.empty()) {
            return {};
        }
        base = home / ".local" / "share";
    }
    return base / "Starbench" / "Starbench";
#endif
}

// --- The file of acceptances ------------------------------------------------------------------

std::string json_string(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                constexpr std::string_view digits = "0123456789abcdef";
                out += "\\u00";
                out += digits[(static_cast<unsigned char>(c) >> 4U) & 0xfU];
                out += digits[static_cast<unsigned char>(c) & 0xfU];
            } else {
                out += c;
            }
        }
    }
    out += '"';
    return out;
}

/// Serialises the changes of this process to the file; other processes may still write between
/// a read and a write, which leaves the last writer's list.
std::mutex& file_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<LicenceAcceptance> read_acceptances(const std::filesystem::path& file) {
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        if (error) {
            throw LicenceStoreError("The file of accepted licence agreements, " + path_text(file) +
                                    ", cannot be read: " + error.message() + ".");
        }
        return {};
    }
    std::ifstream stream(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(stream)),
                           std::istreambuf_iterator<char>());
    if (!stream && !stream.eof()) {
        throw LicenceStoreError("The file of accepted licence agreements, " + path_text(file) +
                                ", cannot be read.");
    }
    const std::optional<detail::JsonValue> document = detail::parse_json(text);
    const detail::JsonValue* list =
        document ? document->member("acceptances") : static_cast<const detail::JsonValue*>(nullptr);
    if (list == nullptr || list->array() == nullptr) {
        throw LicenceStoreError("The file of accepted licence agreements, " + path_text(file) +
                                ", is not one Starbench wrote; remove it to start afresh.");
    }
    std::vector<LicenceAcceptance> acceptances;
    for (const detail::JsonValue& entry : *list->array()) {
        const auto text_of = [&](std::string_view name) -> std::string {
            const detail::JsonValue* member = entry.member(name);
            return member != nullptr && member->string() != nullptr ? *member->string()
                                                                    : std::string();
        };
        LicenceAcceptance acceptance;
        acceptance.tool = text_of("tool");
        acceptance.fingerprint = text_of("fingerprint");
        acceptance.date = text_of("date");
        acceptance.agreement = path_from_text(text_of("agreement"));
        // An entry without its tool or fingerprint accepts nothing.
        if (!acceptance.tool.empty() && !acceptance.fingerprint.empty()) {
            acceptances.push_back(std::move(acceptance));
        }
    }
    return acceptances;
}

void write_acceptances(const std::filesystem::path& file,
                       const std::vector<LicenceAcceptance>& acceptances) {
    const auto failed = [&](const std::string& reason) {
        return LicenceStoreError("The file of accepted licence agreements, " + path_text(file) +
                                 ", cannot be written: " + reason + ".");
    };
    std::error_code error;
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path(), error);
        if (error) {
            throw failed(error.message());
        }
    }
    std::string text = "{\n  \"format\": 1,\n  \"acceptances\": [";
    for (std::size_t i = 0; i < acceptances.size(); ++i) {
        const LicenceAcceptance& acceptance = acceptances[i];
        text += i == 0 ? "\n" : ",\n";
        text += "    {\"tool\": " + json_string(acceptance.tool) +
                ", \"fingerprint\": " + json_string(acceptance.fingerprint) +
                ", \"date\": " + json_string(acceptance.date) +
                ", \"agreement\": " + json_string(path_text(acceptance.agreement)) + "}";
    }
    text += acceptances.empty() ? "]\n}\n" : "\n  ]\n}\n";
    // A new file that replaces the old one whole, so that a reader never sees half of it.
    std::filesystem::path partial = file;
    partial += ".new";
    {
        std::ofstream stream(partial, std::ios::binary | std::ios::trunc);
        stream << text;
        stream.close();
        if (!stream) {
            std::filesystem::remove(partial, error);
            throw failed("the new contents could not be written");
        }
    }
    std::filesystem::rename(partial, file, error);
    if (error) {
        std::filesystem::remove(partial, error);
        throw failed(error.message());
    }
}

// --- Settings ---------------------------------------------------------------------------------

struct SettingsHolder {
    std::mutex mutex;
    LicenceAcceptanceSettings settings;
};

SettingsHolder& settings_holder() {
    static SettingsHolder holder;
    return holder;
}

// --- Agreements -------------------------------------------------------------------------------

/// The largest file taken as an agreement.
constexpr std::uintmax_t largest_agreement = std::uintmax_t{1} << 20U;

/// A file's text or hash as long as the file stays the same.
struct CachedFile {
    std::uintmax_t size = 0;
    std::filesystem::file_time_type modified{};
    std::string text;
    std::string hash;
};

struct FileCache {
    std::mutex mutex;
    std::map<std::filesystem::path, CachedFile> files;
};

FileCache& file_cache() {
    static FileCache cache;
    return cache;
}

/// Always read the terms. A preview may reuse a program hash, never a decision to run.
CachedFile read_file(const std::filesystem::path& file, bool keep_text,
                     detail::LicenceCheck check) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error) {
        throw std::runtime_error(error.message());
    }
    const auto modified = std::filesystem::last_write_time(file, error);
    if (error) {
        throw std::runtime_error(error.message());
    }
    FileCache& cache = file_cache();
    {
        const std::lock_guard lock(cache.mutex);
        const auto found = cache.files.find(file);
        if (!keep_text && check == detail::LicenceCheck::preview && found != cache.files.end() &&
            found->second.size == size && found->second.modified == modified) {
            return found->second;
        }
    }
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("it cannot be opened");
    }
    CachedFile entry;
    entry.size = size;
    entry.modified = modified;
    if (keep_text) {
        std::string bytes((std::istreambuf_iterator<char>(stream)),
                          std::istreambuf_iterator<char>());
        if (bytes.starts_with("\xEF\xBB\xBF")) {
            bytes.erase(0, 3);
        }
        // Line ends made '\n', so that the same terms have the same fingerprint on every system.
        entry.text.reserve(bytes.size());
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            if (bytes[i] == '\r') {
                entry.text += '\n';
                if (i + 1 < bytes.size() && bytes[i + 1] == '\n') {
                    ++i;
                }
            } else {
                entry.text += bytes[i];
            }
        }
        entry.hash = detail::sha256_hex(entry.text);
    } else {
        detail::Sha256 hash;
        std::array<char, 65536> buffer{};
        while (stream) {
            stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            hash.add(std::string_view(buffer.data(), static_cast<std::size_t>(stream.gcount())));
        }
        if (stream.bad()) {
            throw std::runtime_error("it cannot be read");
        }
        entry.hash = hash.hex_digest();
    }
    if (!keep_text) {
        const std::lock_guard lock(cache.mutex);
        cache.files[file] = entry;
    }
    return entry;
}

/// A shared bin directory and its parent may contain another product's licence. Use registered
/// product names even when the executable has been renamed or reached through a symbolic link.
void find_agreement(const ExternalToolDescription& tool, ExternalToolAgreement& agreement) {
    std::error_code error;
    const auto resolved = std::filesystem::canonical(agreement.program, error);
    if (error) {
        return;
    }
    const auto folder = resolved.parent_path();
    const auto above = folder.parent_path();
    const auto search = [&](const std::filesystem::path& directory, bool specific) {
        if (directory.empty()) {
            return false;
        }
        agreement.searched.push_back(directory);
        for (const auto& name : tool.licence_file_names) {
            const auto candidate = directory / name;
            if (std::filesystem::is_regular_file(candidate, error)) {
                if (specific) {
                    agreement.file = candidate;
                } else {
                    agreement.suggestion = candidate;
                }
                return true;
            }
        }
        return false;
    };

    for (const auto& name : tool.program_names) {
        if (search(above / "share" / "licenses" / name, true) ||
            search(above / "lib" / name, true) || search(above / "share" / "doc" / name, true)) {
            return;
        }
    }
    const auto product_folder = [&](const std::filesystem::path& directory) {
        const auto name = path_text(directory.filename());
        return name == tool.name || std::find(tool.program_names.begin(), tool.program_names.end(),
                                              name) != tool.program_names.end();
    };
    const bool own_folder = product_folder(folder);
    const bool own_parent = folder.filename() == "bin" && product_folder(above);
    if ((own_folder && search(folder, true)) || (own_parent && search(above, true))) {
        return;
    }
    if (!own_folder && search(folder, false)) {
        return;
    }
    if (!own_parent) {
        search(above, false);
    }
}

std::string today() {
    const auto day = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
    const std::chrono::year_month_day date{day};
    const auto two = [](unsigned value) {
        return std::string(value < 10 ? "0" : "") + std::to_string(value);
    };
    return std::to_string(static_cast<int>(date.year())) + "-" +
           two(static_cast<unsigned>(date.month())) + "-" + two(static_cast<unsigned>(date.day()));
}

std::string advice(const ExternalToolDescription& tool, const std::string& how_to_accept) {
    const std::string text =
        how_to_accept.empty()
            ? std::string("Read and accept it in the settings of the program (External Tools), "
                          "with 'starbench-cli tools accept {tool}' on the command line, or with "
                          "starbench.accept_external_tool_licence(\"{tool}\") in Python.")
            : how_to_accept;
    return replaced(replaced(text, "{tool}", tool.identifier), "{name}", tool.name);
}

} // namespace

// --- Stores -----------------------------------------------------------------------------------

struct MemoryLicenceAcceptanceStore::State {
    mutable std::mutex mutex;
    std::map<std::string, LicenceAcceptance, std::less<>> acceptances;
};

MemoryLicenceAcceptanceStore::MemoryLicenceAcceptanceStore() : state_(std::make_unique<State>()) {}

MemoryLicenceAcceptanceStore::~MemoryLicenceAcceptanceStore() = default;

std::optional<LicenceAcceptance> MemoryLicenceAcceptanceStore::find(std::string_view tool) const {
    const std::lock_guard lock(state_->mutex);
    const auto found = state_->acceptances.find(tool);
    if (found == state_->acceptances.end()) {
        return std::nullopt;
    }
    return found->second;
}

void MemoryLicenceAcceptanceStore::record(const LicenceAcceptance& acceptance) {
    const std::lock_guard lock(state_->mutex);
    state_->acceptances[acceptance.tool] = acceptance;
}

void MemoryLicenceAcceptanceStore::withdraw(std::string_view tool) {
    const std::lock_guard lock(state_->mutex);
    const auto found = state_->acceptances.find(tool);
    if (found != state_->acceptances.end()) {
        state_->acceptances.erase(found);
    }
}

FileLicenceAcceptanceStore::FileLicenceAcceptanceStore(std::filesystem::path file)
    : file_(std::move(file)) {}

FileLicenceAcceptanceStore::~FileLicenceAcceptanceStore() = default;

std::optional<LicenceAcceptance> FileLicenceAcceptanceStore::find(std::string_view tool) const {
    const std::lock_guard lock(file_mutex());
    for (LicenceAcceptance& acceptance : read_acceptances(file_)) {
        if (acceptance.tool == tool) {
            return std::move(acceptance);
        }
    }
    return std::nullopt;
}

void FileLicenceAcceptanceStore::record(const LicenceAcceptance& acceptance) {
    const std::lock_guard lock(file_mutex());
    std::vector<LicenceAcceptance> acceptances = read_acceptances(file_);
    std::erase_if(acceptances,
                  [&](const LicenceAcceptance& each) { return each.tool == acceptance.tool; });
    acceptances.push_back(acceptance);
    write_acceptances(file_, acceptances);
}

void FileLicenceAcceptanceStore::withdraw(std::string_view tool) {
    const std::lock_guard lock(file_mutex());
    std::vector<LicenceAcceptance> acceptances = read_acceptances(file_);
    if (std::erase_if(acceptances,
                      [&](const LicenceAcceptance& each) { return each.tool == tool; }) > 0) {
        write_acceptances(file_, acceptances);
    }
}

std::filesystem::path default_licence_acceptance_file() {
    const std::filesystem::path folder = data_folder();
    return folder.empty() ? folder : folder / "licence-acceptances.json";
}

void set_licence_acceptance(LicenceAcceptanceSettings settings) {
    SettingsHolder& holder = settings_holder();
    const std::lock_guard lock(holder.mutex);
    holder.settings = std::move(settings);
}

LicenceAcceptanceSettings licence_acceptance() {
    SettingsHolder& holder = settings_holder();
    const std::lock_guard lock(holder.mutex);
    return holder.settings;
}

// --- Agreements and acceptance ------------------------------------------------------------------

namespace {

std::filesystem::path manual_choice(const std::optional<LicenceAcceptance>& saved) {
    if (saved && saved->fingerprint.starts_with("manual:")) {
        return saved->agreement;
    }
    return {};
}

ExternalToolAgreement read_agreement(const ExternalToolDescription& tool,
                                     const ExternalToolStatus& status,
                                     const std::filesystem::path& selection,
                                     detail::LicenceCheck check) {
    ExternalToolAgreement agreement;
    agreement.identifier = tool.identifier;
    if (!status.found) {
        agreement.problem = status.problem;
        return agreement;
    }
    agreement.program = status.program;
    const bool manual = !selection.empty();
    try {
        if (manual) {
            agreement.file = std::filesystem::absolute(selection);
        } else {
            find_agreement(tool, agreement);
            if (agreement.file.empty()) {
                agreement.problem = agreement.suggestion.empty()
                                        ? "No licence agreement found for " + tool.name + "."
                                        : "Cannot tell whether " + path_text(agreement.suggestion) +
                                              " belongs to " + tool.name + ".";
                agreement.problem +=
                    " Select the original agreement in Review Agreement, with tools accept " +
                    tool.identifier + " --agreement <file> or with agreement_file in Python.";
                return agreement;
            }
        }
        if (!std::filesystem::is_regular_file(agreement.file)) {
            throw std::runtime_error("not a regular file");
        }
        if (std::filesystem::file_size(agreement.file) > largest_agreement) {
            throw std::runtime_error("it is larger than a licence agreement can be");
        }
        CachedFile read = read_file(agreement.file, true, check);
        if (read.text.find_first_not_of(" \t\n") == std::string::npos ||
            read.text.find('\0') != std::string::npos || read.text.starts_with("%PDF-")) {
            throw std::runtime_error("expected a non-empty plain-text agreement");
        }
        agreement.text = std::move(read.text);
        agreement.fingerprint =
            manual ? "manual:" + read_file(status.program, false, check).hash + ":" + read.hash
                   : "sha256:" + read.hash;
    } catch (const std::runtime_error& failure) {
        agreement.problem = "The licence agreement of " + tool.name + ", " +
                            path_text(agreement.file) + ", cannot be read: " + failure.what() + ".";
    }
    return agreement;
}

ExternalToolLicence read_licence(std::string_view identifier, detail::LicenceCheck check) {
    const ExternalToolDescription& tool = detail::tool_description(identifier);
    ExternalToolLicence licence;
    licence.identifier = tool.identifier;
    if (!tool.needs_licence_acceptance) {
        licence.state = LicenceState::not_needed;
        return licence;
    }
    const auto status = external_tool_status(identifier);
    if (!status.found) {
        licence.agreement = read_agreement(tool, status, {}, check);
        licence.state = LicenceState::no_program;
        return licence;
    }
    const LicenceAcceptanceSettings settings = licence_acceptance();
    const std::string how = advice(tool, settings.how_to_accept);
    licence.state = LicenceState::not_accepted;
    if (settings.store) {
        try {
            licence.acceptance = settings.store->find(tool.identifier);
        } catch (const LicenceStoreError& failure) {
            licence.agreement = read_agreement(tool, status, {}, check);
            licence.problem = std::string(failure.what()) + " " + tool.name +
                              " runs only after its licence agreement has been accepted. " + how;
            return licence;
        }
    }
    licence.agreement = read_agreement(tool, status, manual_choice(licence.acceptance), check);
    if (!licence.agreement.problem.empty()) {
        licence.problem = licence.agreement.problem + " " + tool.name +
                          " runs only after its licence agreement has been accepted.";
        return licence;
    }
    if (!licence.acceptance) {
        licence.problem = tool.name +
                          " runs only after you have read and accepted its licence agreement, "
                          "which comes with " +
                          tool.name + "; it has not been accepted. " + how;
    } else if (licence.acceptance->fingerprint == licence.agreement.fingerprint &&
               licence.acceptance->agreement == licence.agreement.file) {
        licence.state = LicenceState::accepted;
    } else {
        licence.state = LicenceState::terms_changed;
        licence.problem = "The licence agreement of " + tool.name +
                          " has changed since you accepted it on " + licence.acceptance->date +
                          " (or the program is another copy); " + tool.name +
                          " runs again once you have read and accepted it as it is now. " + how;
    }
    return licence;
}

} // namespace

ExternalToolAgreement external_tool_agreement(std::string_view identifier,
                                              std::filesystem::path selection) {
    const auto& tool = detail::tool_description(identifier);
    const auto status = external_tool_status(identifier);
    if (status.found && selection.empty() && tool.needs_licence_acceptance) {
        if (const auto store = licence_acceptance().store) {
            selection = manual_choice(store->find(identifier));
        }
    }
    return read_agreement(tool, status, selection, detail::LicenceCheck::verify);
}

ExternalToolLicence external_tool_licence(std::string_view identifier) {
    return read_licence(identifier, detail::LicenceCheck::verify);
}

void accept_external_tool_licence(const ExternalToolAgreement& agreement) {
    const ExternalToolDescription& tool = detail::tool_description(agreement.identifier);
    if (!tool.needs_licence_acceptance) {
        throw std::invalid_argument(tool.name + " needs no acceptance of a licence agreement.");
    }
    const ExternalToolAgreement current = external_tool_agreement(
        tool.identifier,
        agreement.fingerprint.starts_with("manual:") ? agreement.file : std::filesystem::path{});
    if (current.program.empty() || current.fingerprint.empty()) {
        throw std::runtime_error(current.problem);
    }
    if (current.fingerprint != agreement.fingerprint || current.file != agreement.file) {
        throw std::runtime_error("The licence agreement of " + tool.name +
                                 " has changed since it was read (or another program of " +
                                 tool.name + " is set now); read it again before accepting it.");
    }
    const LicenceAcceptanceSettings settings = licence_acceptance();
    if (!settings.store) {
        throw LicenceStoreError("There is no place to record the acceptance of the licence "
                                "agreement of " +
                                tool.name + ".");
    }
    settings.store->record(LicenceAcceptance{.tool = tool.identifier,
                                             .fingerprint = current.fingerprint,
                                             .date = today(),
                                             .agreement = current.file});
}

void withdraw_external_tool_licence(std::string_view identifier) {
    const ExternalToolDescription& tool = detail::tool_description(identifier);
    const LicenceAcceptanceSettings settings = licence_acceptance();
    if (settings.store) {
        settings.store->withdraw(tool.identifier);
    }
}

namespace detail {

std::optional<std::string> licence_problem(std::string_view identifier, LicenceCheck check) {
    const ExternalToolLicence licence = read_licence(identifier, check);
    if (licence.state == LicenceState::not_accepted ||
        licence.state == LicenceState::terms_changed) {
        return licence.problem;
    }
    return std::nullopt;
}

} // namespace detail

} // namespace starbench
