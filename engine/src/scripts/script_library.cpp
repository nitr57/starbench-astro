// SPDX-License-Identifier: GPL-3.0-or-later

// The script folder, the processes made of its scripts, and the user's allowances of scripts
// (starbench/scripts.h).

#include "external/json.h"
#include "external/sha256.h"
#include "scripts/script_internal.h"

#include <starbench/external_tool_licences.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <system_error>

namespace starbench {

namespace {

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

/// The script processes. Every process ever made stays alive in made (scripts.h promises that a
/// window or a step that refers to one keeps it); current are those of the last load.
struct Library {
    std::mutex mutex;
    std::vector<std::unique_ptr<Process>> made;
    std::vector<const Process*> current;
    /// Whether load_scripts was called.
    bool loaded = false;
    std::filesystem::path approval_file = default_script_approval_file();
};

Library& library() {
    static Library holder;
    return holder;
}

// --- Allowances -------------------------------------------------------------------------------

struct Approval {
    std::string file;
    std::string sha256;
    std::string date;
};

std::mutex& approval_mutex() {
    static std::mutex mutex;
    return mutex;
}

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
                out += digits[(static_cast<unsigned char>(c) >> 4U) & 0xFU];
                out += digits[static_cast<unsigned char>(c) & 0xFU];
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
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

/// The allowances in the file; none if it does not exist. Throws ScriptError for a file that
/// cannot be read or that Starbench did not write.
std::vector<Approval> read_approvals(const std::filesystem::path& file) {
    std::error_code error;
    if (file.empty() || !std::filesystem::exists(file, error)) {
        return {};
    }
    std::ifstream stream(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(stream)),
                           std::istreambuf_iterator<char>());
    const std::optional<detail::JsonValue> document = detail::parse_json(text);
    const detail::JsonValue* list =
        document ? document->member("approvals") : static_cast<const detail::JsonValue*>(nullptr);
    if (list == nullptr || list->array() == nullptr) {
        throw ScriptError("The file of allowed scripts, " + path_text(file) +
                          ", is not one Starbench wrote; remove it to start afresh.");
    }
    std::vector<Approval> approvals;
    for (const detail::JsonValue& entry : *list->array()) {
        const auto text_of = [&](std::string_view name) -> std::string {
            const detail::JsonValue* member = entry.member(name);
            return member != nullptr && member->string() != nullptr ? *member->string()
                                                                    : std::string();
        };
        Approval approval{text_of("file"), text_of("sha256"), text_of("date")};
        if (!approval.file.empty() && approval.sha256.size() == 64) {
            approvals.push_back(std::move(approval));
        }
    }
    return approvals;
}

void write_approvals(const std::filesystem::path& file, const std::vector<Approval>& approvals) {
    const auto failed = [&](const std::string& reason) {
        return ScriptError("The file of allowed scripts, " + path_text(file) +
                           ", cannot be written: " + reason + ".");
    };
    std::error_code error;
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path(), error);
        if (error) {
            throw failed(error.message());
        }
    }
    std::string text = "{\n  \"format\": 1,\n  \"approvals\": [";
    for (std::size_t i = 0; i < approvals.size(); ++i) {
        text += i == 0 ? "\n" : ",\n";
        text += "    {\"file\": " + json_string(approvals[i].file) +
                ", \"sha256\": " + json_string(approvals[i].sha256) +
                ", \"date\": " + json_string(approvals[i].date) + "}";
    }
    text += approvals.empty() ? "]\n}\n" : "\n  ]\n}\n";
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

/// ScriptSource::sha256 of a script with the text and the modules. Without modules it is that of
/// the text, so that an allowance of a script without any stays valid. The list begins with words
/// that are no Python, so that no text of a script is one.
std::string checksum_of(std::string_view text, const std::vector<ScriptModule>& modules) {
    std::string sha256 = detail::sha256_hex(text);
    if (modules.empty()) {
        return sha256;
    }
    std::string list = "script with modules\n" + sha256 + "\n";
    for (const ScriptModule& module : modules) {
        list += module.sha256 + " " + json_string(module.name) + "\n";
    }
    return detail::sha256_hex(list);
}

const ScriptSource& source_of(const Process& process) {
    const ScriptSource* source = script_source(process);
    if (source == nullptr) {
        throw ScriptError(process.declaration().label + " is no script.");
    }
    return *source;
}

/// The text of a script file; throws ScriptError with the reason when it cannot be read.
std::string read_script_file(const std::filesystem::path& file) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error) {
        throw ScriptError(path_text(file.filename()) + ": cannot be read: " + error.message());
    }
    if (size > detail::largest_script) {
        throw ScriptError(path_text(file.filename()) +
                          ": is larger than 1 MiB, more than a script Starbench reads");
    }
    std::ifstream stream(file, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (!stream && !stream.eof()) {
        throw ScriptError(path_text(file.filename()) + ": cannot be read");
    }
    return text;
}

} // namespace

namespace detail {

const Process* find_script_process(std::string_view identifier) {
    Library& held = library();
    {
        // Before any load, the first identifier of a script loads the default folder: the
        // command line and Python find the scripts of the program without a call of their own.
        std::unique_lock lock(held.mutex);
        if (!held.loaded && identifier.substr(0, 7) == "script_") {
            lock.unlock();
            (void)load_scripts(default_script_folder());
        }
    }
    const std::lock_guard lock(held.mutex);
    for (const Process* process : held.current) {
        if (process->declaration().identifier == identifier) {
            return process;
        }
    }
    return nullptr;
}

} // namespace detail

std::filesystem::path default_script_folder() {
    const std::filesystem::path acceptances = default_licence_acceptance_file();
    return acceptances.empty() ? std::filesystem::path() : acceptances.parent_path() / "scripts";
}

ScriptFolderScan load_scripts(const std::filesystem::path& folder) {
    ScriptFolderScan scan;
    scan.folder = folder;
    std::vector<std::filesystem::path> files;
    std::error_code error;
    // A folder that does not exist (yet) holds no scripts; that is no problem.
    std::error_code missing;
    if (!folder.empty() && std::filesystem::is_directory(folder, missing)) {
        for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end;
             it.increment(error)) {
            std::error_code kind_error;
            // Hidden files, such as the lock files of editors, are left out.
            const std::string name = path_text(it->path().filename());
            if (it->path().extension() == ".py" && name.front() != '.' &&
                it->is_regular_file(kind_error)) {
                files.push_back(it->path());
            }
        }
    }
    if (error) {
        scan.problem =
            "The script folder " + path_text(folder) + " cannot be read: " + error.message() + ".";
    }
    std::sort(files.begin(), files.end());

    Library& held = library();
    const std::lock_guard lock(held.mutex);
    std::vector<const Process*> current;
    std::set<std::string> own;
    for (const Process* process : all_processes()) {
        own.insert(process->declaration().identifier);
    }
    std::set<std::string> taken = own;
    for (const std::filesystem::path& file : files) {
        ScriptFileState state;
        state.file = file;
        try {
            std::string text = read_script_file(file);
            std::vector<ScriptModule> modules =
                detail::find_script_modules(text, file.parent_path());
            const std::string sha = checksum_of(text, modules);
            const std::string name = path_text(file.filename());
            const Process* process = nullptr;
            // A file that did not change, nor a module it imports, keeps its process.
            for (const Process* earlier : held.current) {
                const ScriptSource* source = script_source(*earlier);
                if (source != nullptr && source->file == file && source->sha256 == sha) {
                    process = earlier;
                }
            }
            if (process == nullptr) {
                ScriptHeader header = read_script_header(text, name);
                ScriptSource source{file,        std::move(text),     sha,
                                    header.kind, header.dependencies, std::move(modules)};
                std::unique_ptr<Process> made =
                    detail::make_script_process(std::move(header), std::move(source));
                process = made.get();
                held.made.push_back(std::move(made));
            }
            const std::string& identifier = process->declaration().identifier;
            if (!taken.insert(identifier).second) {
                throw ScriptError(
                    name + ": its process would have the identifier " + identifier + ", which " +
                    (own.count(identifier) != 0 ? std::string("a process of Starbench has")
                                                : std::string("another script of the folder has")) +
                    "; rename the file");
            }
            state.process = process;
            current.push_back(process);
        } catch (const ScriptError& problem) {
            state.problem = problem.what();
        } catch (const std::exception& problem) {
            state.problem = path_text(file.filename()) + ": " + problem.what();
        }
        scan.files.push_back(std::move(state));
    }
    held.current = std::move(current);
    held.loaded = true;
    return scan;
}

std::vector<const Process*> script_processes() {
    Library& held = library();
    const std::lock_guard lock(held.mutex);
    return held.current;
}

void set_script_approval_file(const std::filesystem::path& file) {
    Library& held = library();
    const std::lock_guard lock(held.mutex);
    held.approval_file = file;
}

std::filesystem::path script_approval_file() {
    Library& held = library();
    const std::lock_guard lock(held.mutex);
    return held.approval_file;
}

std::filesystem::path default_script_approval_file() {
    const std::filesystem::path acceptances = default_licence_acceptance_file();
    return acceptances.empty() ? std::filesystem::path()
                               : acceptances.parent_path() / "script-approvals.json";
}

bool script_approved(const Process& process) {
    const ScriptSource* source = script_source(process);
    if (source == nullptr) {
        return false;
    }
    const std::filesystem::path file = script_approval_file();
    const std::lock_guard lock(approval_mutex());
    try {
        const std::string name = path_text(source->file);
        const auto approvals = read_approvals(file);
        return std::any_of(approvals.begin(), approvals.end(), [&](const Approval& approval) {
            return approval.file == name && approval.sha256 == source->sha256;
        });
    } catch (const ScriptError&) {
        return false;
    }
}

void approve_script(const Process& process) {
    const ScriptSource& source = source_of(process);
    const std::filesystem::path file = script_approval_file();
    if (file.empty()) {
        throw ScriptError("Allowances of scripts cannot be kept: there is no folder for "
                          "Starbench's data (is HOME set?).");
    }
    const std::lock_guard lock(approval_mutex());
    std::vector<Approval> approvals = read_approvals(file);
    const std::string name = path_text(source.file);
    // An allowance of an earlier text of the same file is replaced.
    std::erase_if(approvals, [&](const Approval& approval) { return approval.file == name; });
    approvals.push_back({name, source.sha256, today()});
    write_approvals(file, approvals);
}

void withdraw_script_approval(const Process& process) {
    const ScriptSource& source = source_of(process);
    const std::filesystem::path file = script_approval_file();
    const std::lock_guard lock(approval_mutex());
    std::vector<Approval> approvals = read_approvals(file);
    const std::string name = path_text(source.file);
    const auto before = approvals.size();
    std::erase_if(approvals, [&](const Approval& approval) { return approval.file == name; });
    if (approvals.size() != before) {
        write_approvals(file, approvals);
    }
}

} // namespace starbench
