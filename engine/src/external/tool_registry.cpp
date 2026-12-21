// SPDX-License-Identifier: GPL-3.0-or-later

// The registry of external tools: their descriptions, the paths that are set, finding the
// programs, probing their versions and the time limit of bridges (see
// starbench/external_tools.h).

#include "external/tool_registry.h"

#include "external/json.h"
#include "external/subprocess.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <cwchar>
#else
#include <unistd.h>
#endif

namespace starbench {

namespace {

/// How a tool tells its version.
struct VersionProbe {
    std::vector<std::string> arguments;
    /// Reads the version, notes and facts from the program's output (standard output, then
    /// standard error).
    std::function<void(const std::vector<std::string>& lines, ExternalToolStatus& status,
                       std::map<std::string, std::string>& facts)>
        read;
};

struct ToolDefinition {
    ExternalToolDescription description;
    VersionProbe probe;
};

bool is_digit(char c) { return c >= '0' && c <= '9'; }

/// The first word of the lines that looks like a version number: digits with at least one dot,
/// optionally after a 'v', such as "2.6.2" in "StarNet2 v2.6.2".
std::optional<std::string> first_version_word(const std::vector<std::string>& lines) {
    for (const std::string& line : lines) {
        std::size_t position = 0;
        while (position < line.size()) {
            const std::size_t start = line.find_first_not_of(" \t,;:()[]", position);
            if (start == line.npos) {
                break;
            }
            const std::size_t end = std::min(line.find_first_of(" \t,;:()[]", start), line.size());
            std::string_view word(line.data() + start, end - start);
            if (!word.empty() && (word.front() == 'v' || word.front() == 'V')) {
                word.remove_prefix(1);
            }
            const bool numeric = !word.empty() && is_digit(word.front()) &&
                                 word.find('.') != word.npos &&
                                 std::all_of(word.begin(), word.end(), [](char c) {
                                     return is_digit(c) || c == '.' || c == '-' || c == '+' ||
                                            (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
                                 });
            if (numeric) {
                return std::string(word);
            }
            position = end;
        }
    }
    return std::nullopt;
}

void read_plain_version(const std::vector<std::string>& lines, ExternalToolStatus& status,
                        std::map<std::string, std::string>& /*facts*/) {
    status.version = first_version_word(lines);
}

void read_graxpert_version(const std::vector<std::string>& lines, ExternalToolStatus& status,
                           std::map<std::string, std::string>& facts) {
    // "GraXpert version: 4.0.0 release: Charon"; the line can come after log messages.
    for (const std::string& line : lines) {
        const auto found = line.find("GraXpert version:");
        if (found != line.npos) {
            status.version =
                first_version_word({line.substr(found + std::string_view("GraXpert").size())});
            if (status.version) {
                return;
            }
        }
    }
    read_plain_version(lines, status, facts);
}

/// A model version of the RC-Astro tools as text: a whole number ("5"), or a whole number and
/// one decimal digit for a bugfix release ("3.1"); nothing for a number of another form.
std::optional<std::string> model_version_text(double number) {
    const double tenths = std::round(number * 10.0);
    if (!std::isfinite(number) || number <= 0.0 || number >= 1000.0 ||
        std::abs(number * 10.0 - tenths) > 1e-6) {
        return std::nullopt;
    }
    const auto whole = static_cast<long>(tenths) / 10;
    const auto digit = static_cast<long>(tenths) % 10;
    return std::to_string(whole) + (digit == 0 ? std::string() : "." + std::to_string(digit));
}

void read_rc_astro_products(const std::vector<std::string>& lines, ExternalToolStatus& status,
                            std::map<std::string, std::string>& facts) {
    // The products document of "rc-astro --json": one JSON document on standard output. Per
    // product the licence, and the model versions it covers (mlVersions, numbers, newest first),
    // kept as "ml_versions:<key>", the versions' texts separated by commas.
    std::string text;
    for (const std::string& line : lines) {
        text += line;
        text += '\n';
        if (const auto document = detail::parse_json(text)) {
            if (const auto* version = document->member("cliVersion");
                version != nullptr && version->string() != nullptr) {
                status.version = *version->string();
            }
            const auto* products = document->member("products");
            if (products == nullptr || products->array() == nullptr) {
                return;
            }
            for (const detail::JsonValue& product : *products->array()) {
                const auto* key = product.member("key");
                const auto* name = product.member("displayName");
                const auto* license = product.member("license");
                if (key == nullptr || key->string() == nullptr || license == nullptr) {
                    continue;
                }
                const std::string& id = *key->string();
                const std::string shown =
                    name != nullptr && name->string() != nullptr ? *name->string() : id;
                const auto* valid = license->member("valid");
                const auto* message = license->member("message");
                const bool usable = valid != nullptr && valid->boolean().value_or(false);
                facts["license_valid:" + id] = usable ? "true" : "false";
                if (message != nullptr && message->string() != nullptr) {
                    facts["license_message:" + id] = *message->string();
                    status.notes.push_back(shown + ": " + *message->string());
                }
                if (const auto* versions = product.member("mlVersions");
                    versions != nullptr && versions->array() != nullptr) {
                    std::string list;
                    for (const detail::JsonValue& version : *versions->array()) {
                        const auto number = version.number();
                        const auto shown_version =
                            number ? model_version_text(*number) : std::nullopt;
                        if (shown_version &&
                            ("," + list + ",").find("," + *shown_version + ",") == list.npos) {
                            list += (list.empty() ? "" : ",") + *shown_version;
                        }
                    }
                    facts["ml_versions:" + id] = list;
                }
            }
            return;
        }
    }
    read_plain_version(lines, status, facts);
}

#if defined(_WIN32)
/// The value of an environment variable; empty if it is not set. The Microsoft runtime marks
/// _wgetenv as unsafe, so the value is copied out with _wdupenv_s; MinGW's import library of
/// msvcrt.dll has no _wdupenv_s, and there _wgetenv is used.
std::wstring wide_environment(const wchar_t* name) {
#if defined(__MINGW32__)
    const wchar_t* found = _wgetenv(name);
    return found != nullptr ? std::wstring(found) : std::wstring();
#else
    wchar_t* value = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&value, &size, name) != 0 || value == nullptr) {
        return {};
    }
    std::wstring result(value);
    std::free(value);
    return result;
#endif
}
#endif

std::vector<ToolDefinition> make_definitions() {
    std::vector<ToolDefinition> tools;
    // The names of the agreement in the packages of the tools that need acceptance, and their
    // common variants in other spellings.
    const std::vector<std::string> licence_file_names = {"LICENSE.txt", "LICENSE", "license.txt",
                                                         "LICENCE.txt"};
#if defined(_WIN32)
    const std::filesystem::path program_files = [] {
        const std::wstring value = wide_environment(L"ProgramFiles");
        return std::filesystem::path(value.empty() ? std::wstring(L"C:\\Program Files") : value);
    }();
#endif

    ExternalToolDescription graxpert;
    graxpert.identifier = "graxpert";
    graxpert.name = "GraXpert";
    graxpert.origin =
        "GraXpert is free, open-source software (GPL-3.0) of its own authors, not part of "
        "Starbench. Download it from graxpert.com. Its AI models are not included either: "
        "GraXpert downloads them from its own server when it first needs them, and it contacts "
        "that server whenever it starts, also when it is only asked for its version.";
    graxpert.website = "https://graxpert.com";
    graxpert.environment_variable = "STARBENCH_GRAXPERT";
#if defined(_WIN32)
    graxpert.program_names = {"GraXpert-win64", "GraXpert"};
    graxpert.usual_locations = {program_files / "GraXpert" / "GraXpert.exe"};
#elif defined(__APPLE__)
    graxpert.program_names = {"GraXpert"};
    graxpert.usual_locations = {"/Applications/GraXpert.app/Contents/MacOS/GraXpert"};
#else
    graxpert.program_names = {"GraXpert", "graxpert", "GraXpert-linux"};
    graxpert.usual_locations = {"/opt/GraXpert/GraXpert"};
#endif
    tools.push_back({graxpert, VersionProbe{{"-v"}, read_graxpert_version}});

    ExternalToolDescription starnet;
    starnet.identifier = "starnet";
    starnet.name = "StarNet2";
    starnet.origin =
        "StarNet2 is free software of its own author, distributed as a program without source "
        "code, not part of Starbench. Download the command-line package (StarNet2 2.6 or newer, "
        "the program starnet2) from starnetastro.com.";
    starnet.website = "https://starnetastro.com/cli-tools/starnet/";
    starnet.environment_variable = "STARBENCH_STARNET";
    starnet.program_names = {"starnet2"};
#if defined(_WIN32)
    starnet.usual_locations = {program_files / "StarNet2" / "bin" / "starnet2.exe"};
#elif defined(__APPLE__)
    starnet.usual_locations = {"/usr/local/bin/starnet2"};
#else
    starnet.usual_locations = {"/usr/bin/starnet2", "/usr/local/bin/starnet2"};
#endif
    // Its licence lets another program run it only after the user has accepted the agreement
    // that comes with it, as LICENSE.txt beside the program.
    starnet.needs_licence_acceptance = true;
    starnet.licence_file_names = licence_file_names;
    tools.push_back({starnet, VersionProbe{{"--version"}, read_plain_version}});

    ExternalToolDescription siril;
    siril.identifier = "siril";
    siril.name = "Siril";
    siril.origin = "Siril is free, open-source software (GPL-3.0) of the Siril team, not part of "
                   "Starbench. Download it from siril.org; Starbench runs its command-line "
                   "program siril-cli.";
    siril.website = "https://siril.org";
    siril.environment_variable = "STARBENCH_SIRIL";
    siril.program_names = {"siril-cli"};
#if defined(_WIN32)
    siril.usual_locations = {program_files / "Siril" / "bin" / "siril-cli.exe"};
#elif defined(__APPLE__)
    siril.usual_locations = {"/Applications/Siril.app/Contents/MacOS/siril-cli"};
#else
    siril.usual_locations = {"/usr/bin/siril-cli", "/usr/local/bin/siril-cli"};
#endif
    tools.push_back({siril, VersionProbe{{"--version"}, read_plain_version}});

    ExternalToolDescription rc_astro;
    rc_astro.identifier = "rc_astro";
    rc_astro.name = "RC-Astro";
    rc_astro.origin =
        "The RC-Astro tools (StarXTerminator, NoiseXTerminator, BlurXTerminator) are commercial "
        "software of RC Astro, LLC, not part of Starbench; each needs a licence of its own. "
        "Starbench runs their command-line program rc-astro, available from rc-astro.com, which "
        "downloads its AI models when it first needs them.";
    rc_astro.website = "https://www.rc-astro.com";
    rc_astro.environment_variable = "STARBENCH_RC_ASTRO";
    rc_astro.program_names = {"rc-astro"};
#if defined(_WIN32)
    rc_astro.usual_locations = {program_files / "RC-Astro" / "CLI" / "rc-astro.exe"};
#elif defined(__APPLE__)
    rc_astro.usual_locations = {"/Applications/RC-Astro/CLI/rc-astro"};
#else
    rc_astro.usual_locations = {"/opt/rc-astro/rc-astro"};
#endif
    tools.push_back({rc_astro, VersionProbe{{"--json"}, read_rc_astro_products}});

    ExternalToolDescription deepsnr;
    deepsnr.identifier = "deepsnr";
    deepsnr.name = "DeepSNR";
    deepsnr.origin =
        "DeepSNR is free software of the author of StarNet2, distributed as a program without "
        "source code under a licence of its own, not part of Starbench. Download the "
        "command-line package (the program deepsnr, with its two model files) from "
        "starnetastro.com.";
    deepsnr.website = "https://starnetastro.com";
    deepsnr.environment_variable = "STARBENCH_DEEPSNR";
    deepsnr.program_names = {"deepsnr"};
#if !defined(_WIN32) && !defined(__APPLE__)
    // Where its installer puts the program, and where its README puts it for an installation by
    // hand. Its README describes no places on the other systems; PATH and the setting serve there.
    deepsnr.usual_locations = {"/usr/bin/deepsnr", "/usr/local/bin/deepsnr"};
#endif
    // The same terms as StarNet2's under its own name.
    deepsnr.needs_licence_acceptance = true;
    deepsnr.licence_file_names = licence_file_names;
    tools.push_back({deepsnr, VersionProbe{{"--version"}, read_plain_version}});

    // The blind solver of the plate solver (starbench/blind_solver.h); no bridge runs it.
    ExternalToolDescription skyshot;
    skyshot.identifier = "skyshot";
    skyshot.name = "Skyshot";
    skyshot.origin =
        "Skyshot is a free, open-source blind plate solver (Apache-2.0) of its own author, not "
        "part of Starbench. Build its program skyshot from its source code on github.com "
        "(cargo build --release) and download its index from skyshot.app; Starbench runs it, "
        "without the network, to find the position of an image whose header has none.";
    skyshot.website = "https://github.com/ashtree74/skyshot-solver";
    skyshot.environment_variable = "STARBENCH_SKYSHOT";
    skyshot.program_names = {"skyshot"};
    // Where cargo install and cargo build put it; its project publishes no installer.
#if defined(_WIN32)
    if (const std::wstring home = wide_environment(L"USERPROFILE"); !home.empty()) {
        skyshot.usual_locations = {std::filesystem::path(home) / ".cargo" / "bin" / "skyshot.exe"};
    }
#else
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        skyshot.usual_locations = {std::filesystem::path(home) / ".cargo" / "bin" / "skyshot"};
    }
#endif
    tools.push_back({skyshot, VersionProbe{{"--version"}, read_plain_version}});

    // The Python in which the user's scripts run (starbench/scripts.h); no bridge runs it.
    ExternalToolDescription python;
    python.identifier = "python";
    python.name = "Python";
    python.origin =
        "Python is free software of the Python Software Foundation, not part of Starbench. "
        "Your scripts run in it, with the packages you installed for it; they need at least "
        "numpy. Install Python 3 from python.org or with your system's packages.";
    python.website = "https://www.python.org";
    python.environment_variable = "STARBENCH_PYTHON";
#if defined(_WIN32)
    // "python3.exe" in the folder WindowsApps is a stand-in that opens the Store; the installer of
    // python.org puts python.exe on PATH.
    python.program_names = {"python"};
#else
    python.program_names = {"python3", "python"};
#endif
#if defined(__APPLE__)
    python.usual_locations = {"/opt/homebrew/bin/python3", "/usr/local/bin/python3",
                              "/usr/bin/python3"};
#elif !defined(_WIN32)
    python.usual_locations = {"/usr/bin/python3", "/usr/local/bin/python3"};
#endif
    tools.push_back({python, VersionProbe{{"--version"}, read_plain_version}});
    return tools;
}

const std::vector<ToolDefinition>& definitions() {
    static const std::vector<ToolDefinition> tools = make_definitions();
    return tools;
}

const std::vector<ExternalToolDescription>& descriptions() {
    static const std::vector<ExternalToolDescription> list = [] {
        std::vector<ExternalToolDescription> result;
        for (const ToolDefinition& tool : definitions()) {
            result.push_back(tool.description);
        }
        return result;
    }();
    return list;
}

const ToolDefinition& definition(std::string_view identifier) {
    for (const ToolDefinition& tool : definitions()) {
        if (tool.description.identifier == identifier) {
            return tool;
        }
    }
    throw std::invalid_argument("There is no external tool \"" + std::string(identifier) + "\".");
}

/// What a probe learnt about one program file, as long as the file stays the same.
struct Probe {
    std::filesystem::path program;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type modified{};
    std::optional<std::string> version;
    std::vector<std::string> notes;
    std::string problem;
    std::map<std::string, std::string> facts;
};

struct Registry {
    std::mutex mutex;
    std::map<std::string, std::filesystem::path, std::less<>> settings;
    std::map<std::string, Probe, std::less<>> probes;
    std::optional<bool> discovery;
    std::atomic<double> time_limit{default_external_time_limit};
};

Registry& registry() {
    static Registry instance;
    return instance;
}

std::optional<std::filesystem::path> environment_path(const std::string& variable) {
#ifdef _WIN32
    const std::wstring name(variable.begin(), variable.end());
    const std::wstring value = wide_environment(name.c_str());
    if (value.empty()) {
        return std::nullopt;
    }
    return std::filesystem::path(value);
#else
    const char* value = std::getenv(variable.c_str());
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    return std::filesystem::path(value);
#endif
}

bool discovery_on(Registry& state) {
    // Called with the mutex held.
    if (!state.discovery) {
        const auto value = environment_path("STARBENCH_EXTERNAL_TOOL_DISCOVERY");
        state.discovery = !(value && value->string() == "0");
    }
    return *state.discovery;
}

bool executable(const std::filesystem::path& program) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(program, error)) {
        return false;
    }
#ifdef _WIN32
    return true;
#else
    return ::access(program.c_str(), X_OK) == 0;
#endif
}

std::vector<std::filesystem::path> search_path_directories() {
    std::vector<std::filesystem::path> directories;
#ifdef _WIN32
    const wchar_t separator = L';';
    const std::wstring text = wide_environment(L"PATH");
    if (text.empty()) {
        return directories;
    }
#else
    const char* value = std::getenv("PATH");
    const char separator = ':';
    if (value == nullptr) {
        return directories;
    }
    const std::string text(value);
#endif
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(separator, start), text.size());
        if (end > start) {
            directories.emplace_back(text.substr(start, end - start));
        }
        start = end + 1;
    }
    return directories;
}

std::string where_to_set(const ExternalToolDescription& tool) {
    return "set the path of its program in the settings of the program (External Tools), with "
           "--external-tool " +
           tool.identifier +
           "=<program> on the command line, with "
           "starbench.set_external_tool_path(\"" +
           tool.identifier + "\", <program>) in Python, or in the environment variable " +
           tool.environment_variable + ".";
}

ExternalToolStatus find_program(const ExternalToolDescription& tool,
                                const std::filesystem::path& setting, bool discovery) {
    ExternalToolStatus status;
    status.identifier = tool.identifier;
    const auto take = [&](const std::filesystem::path& program, ExternalToolSource source) {
        std::error_code error;
        status.program = std::filesystem::absolute(program, error);
        if (error) {
            status.program = program;
        }
        status.source = source;
        status.found = executable(status.program);
        return status.found;
    };
    if (!setting.empty()) {
        if (!take(setting, ExternalToolSource::setting)) {
            status.problem = "The program set for " + tool.name + ", " + setting.string() +
                             ", is not an executable file. Install " + tool.name + " from " +
                             tool.website + " (it is not part of Starbench) and " +
                             where_to_set(tool);
        }
        return status;
    }
    if (const auto from_environment = environment_path(tool.environment_variable)) {
        if (!take(*from_environment, ExternalToolSource::environment)) {
            status.problem = "The environment variable " + tool.environment_variable + " names " +
                             from_environment->string() + " for " + tool.name +
                             ", which is not an executable file. Install " + tool.name + " from " +
                             tool.website + " (it is not part of Starbench) and " +
                             where_to_set(tool);
        }
        return status;
    }
    if (discovery) {
        for (const std::filesystem::path& directory : search_path_directories()) {
            for (const std::string& name : tool.program_names) {
#ifdef _WIN32
                const std::filesystem::path candidate = directory / (name + ".exe");
                if (directory.filename() == "WindowsApps") {
                    // Windows' stand-ins there open the Store instead of running a program.
                    continue;
                }
#else
                const std::filesystem::path candidate = directory / name;
#endif
                if (executable(candidate)) {
                    take(candidate, ExternalToolSource::search_path);
                    return status;
                }
            }
        }
        for (const std::filesystem::path& candidate : tool.usual_locations) {
            if (executable(candidate)) {
                take(candidate, ExternalToolSource::usual_location);
                return status;
            }
        }
    }
    status.program.clear();
    status.source = ExternalToolSource::none;
    status.problem = tool.name + " was not found" +
                     (discovery ? std::string() : " (the search for it is off)") +
                     ". It is not part of Starbench: install it from " + tool.website + ", then " +
                     where_to_set(tool);
    return status;
}

/// Whether the probe is of the program that was found, and the file has not changed since.
bool probe_matches(const Probe* probe, const ExternalToolStatus& status) {
    if (probe == nullptr || !status.found || probe->program != status.program) {
        return false;
    }
    std::error_code error;
    const auto size = std::filesystem::file_size(status.program, error);
    if (error) {
        return false;
    }
    const auto modified = std::filesystem::last_write_time(status.program, error);
    return !error && size == probe->size && modified == probe->modified;
}

/// Adds what the last probe of the program learnt, if the program is still the same file.
void add_probe(const Probe* probe, ExternalToolStatus& status) {
    if (!probe_matches(probe, status)) {
        return;
    }
    status.version = probe->version;
    status.notes = probe->notes;
    status.probe_problem = probe->problem;
}

const Probe* current_probe(Registry& state, std::string_view identifier) {
    const auto found = state.probes.find(identifier);
    return found == state.probes.end() ? nullptr : &found->second;
}

} // namespace

std::span<const ExternalToolDescription> external_tools() { return descriptions(); }

const ExternalToolDescription* find_external_tool(std::string_view identifier) {
    for (const ExternalToolDescription& tool : descriptions()) {
        if (tool.identifier == identifier) {
            return &tool;
        }
    }
    return nullptr;
}

void set_external_tool_path(std::string_view identifier, const std::filesystem::path& program) {
    const ToolDefinition& tool = definition(identifier);
    Registry& state = registry();
    const std::lock_guard lock(state.mutex);
    if (program.empty()) {
        state.settings.erase(tool.description.identifier);
    } else {
        state.settings[tool.description.identifier] = program;
    }
}

std::filesystem::path external_tool_path(std::string_view identifier) {
    const ToolDefinition& tool = definition(identifier);
    Registry& state = registry();
    const std::lock_guard lock(state.mutex);
    const auto found = state.settings.find(tool.description.identifier);
    return found == state.settings.end() ? std::filesystem::path() : found->second;
}

void set_external_tool_discovery(bool on) {
    Registry& state = registry();
    const std::lock_guard lock(state.mutex);
    state.discovery = on;
}

bool external_tool_discovery() {
    Registry& state = registry();
    const std::lock_guard lock(state.mutex);
    return discovery_on(state);
}

ExternalToolStatus external_tool_status(std::string_view identifier) {
    const ToolDefinition& tool = definition(identifier);
    Registry& state = registry();
    std::filesystem::path setting;
    bool discovery = true;
    {
        const std::lock_guard lock(state.mutex);
        const auto found = state.settings.find(identifier);
        if (found != state.settings.end()) {
            setting = found->second;
        }
        discovery = discovery_on(state);
    }
    // Looking at the disk happens without the lock.
    ExternalToolStatus status = find_program(tool.description, setting, discovery);
    const std::lock_guard lock(state.mutex);
    add_probe(current_probe(state, identifier), status);
    return status;
}

ExternalToolStatus probe_external_tool(std::string_view identifier,
                                       const std::atomic<bool>* cancel) {
    const ToolDefinition& tool = definition(identifier);
    ExternalToolStatus status = external_tool_status(identifier);
    if (!status.found) {
        return status;
    }
    status.version.reset();
    status.notes.clear();
    status.probe_problem.clear();
    // Asking for the version runs the program too, which such a licence allows only after
    // acceptance.
    if (auto problem = detail::licence_problem(identifier)) {
        status.probe_problem = std::move(*problem);
        return status;
    }

    Probe probe;
    probe.program = status.program;
    std::error_code error;
    probe.size = std::filesystem::file_size(status.program, error);
    probe.modified = std::filesystem::last_write_time(status.program, error);

    detail::SubprocessRequest request;
    request.program = status.program;
    request.arguments = tool.probe.arguments;
    request.time_limit = std::chrono::minutes(2);
    request.cancel = cancel;
    try {
        const detail::SubprocessResult result = detail::run_subprocess(request);
        std::vector<std::string> lines = result.output_lines;
        lines.insert(lines.end(), result.error_lines.begin(), result.error_lines.end());
        if (result.end == detail::SubprocessEnd::cancelled) {
            status.probe_problem =
                "The version check of " + tool.description.name + " was cancelled.";
        } else if (result.end == detail::SubprocessEnd::time_limit) {
            status.probe_problem =
                tool.description.name + " did not answer the version check within two minutes.";
        } else {
            std::map<std::string, std::string> facts;
            tool.probe.read(lines, status, facts);
            probe.facts = std::move(facts);
            if (!status.version) {
                status.probe_problem = tool.description.name + " ran, but did not tell its "
                                                               "version";
                status.probe_problem +=
                    result.end == detail::SubprocessEnd::exited && result.exit_code != 0
                        ? " (exit code " + std::to_string(result.exit_code) + ")."
                        : ".";
            }
        }
    } catch (const detail::SubprocessError& failure) {
        status.probe_problem = failure.what();
    }
    probe.version = status.version;
    probe.notes = status.notes;
    probe.problem = status.probe_problem;

    Registry& state = registry();
    const std::lock_guard lock(state.mutex);
    state.probes[std::string(identifier)] = std::move(probe);
    return status;
}

void set_external_time_limit(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) {
        throw std::invalid_argument("The time limit of external tools must be 0 (none) or a "
                                    "positive number of seconds.");
    }
    registry().time_limit.store(seconds);
}

double external_time_limit() { return registry().time_limit.load(); }

namespace detail {

const ExternalToolDescription& tool_description(std::string_view identifier) {
    return definition(identifier).description;
}

std::optional<std::string> probed_fact(std::string_view identifier, std::string_view key) {
    ExternalToolStatus status = external_tool_status(identifier);
    Registry& state = registry();
    const std::lock_guard lock(state.mutex);
    const Probe* probe = current_probe(state, identifier);
    if (!probe_matches(probe, status)) {
        return std::nullopt;
    }
    const auto found = probe->facts.find(std::string(key));
    if (found == probe->facts.end()) {
        return std::nullopt;
    }
    return found->second;
}

} // namespace detail

} // namespace starbench
