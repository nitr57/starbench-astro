// SPDX-License-Identifier: GPL-3.0-or-later

// External tools: programs of other authors that bridges run (GraXpert, StarNet, Siril, the
// command line of the RC-Astro tools and DeepSNR).
//
// Starbench neither contains nor installs these programs, nor any of their AI models. The user
// installs them and tells Starbench where they are, or Starbench finds them. A bridge is a process
// of the process list (ProcessDeclaration::external_tool names its tool) that writes the image to
// a temporary folder, runs the program there as a separate process and reads its result back.
//
// Finding a program. For each tool, the first of these that is set decides:
// 1. the path set with set_external_tool_path (the program's settings, the command line's
//    --external-tool, Python's starbench.set_external_tool_path);
// 2. the environment variable STARBENCH_<TOOL>, such as STARBENCH_GRAXPERT;
// 3. unless discovery is off: the program's usual names in the directories of PATH, then the
//    places where the tool's installers put it.
// A path that is set but names no executable file makes the tool not found, with that reason; it
// is never replaced by another program silently. Discovery is on unless the environment variable
// STARBENCH_EXTERNAL_TOOL_DISCOVERY is 0 when the engine first looks, or
// set_external_tool_discovery turns it off.
//
// Runs of tools that use the graphics card (the RC-Astro tools and GraXpert unless they are set to
// the processor, StarNet2 and DeepSNR) go one at a time in a program, first come, first served: a
// run waits for the one before it to end (ExecutionContext::waiting names it), and can be
// cancelled while it waits.
//
// Finding never runs the program. The version is learnt by running the program's version
// command (probe_external_tool), which some tools answer slowly; the answer is kept for that
// program file as long as its size and modification time stay the same.
//
// Threads. Every function may be called from any thread.

#pragma once

#include <atomic>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// What Starbench knows about an external tool, independently of this computer.
struct ExternalToolDescription {
    /// Stable snake_case identifier, such as "graxpert".
    std::string identifier;
    /// The tool's name, such as "GraXpert".
    std::string name;
    /// Where the tool comes from and under which terms, in one or two sentences for the user.
    std::string origin;
    /// The tool's web site, where it can be downloaded.
    std::string website;
    /// The environment variable that can hold the path of its program, such as
    /// "STARBENCH_GRAXPERT".
    std::string environment_variable;
    /// File names of its program that discovery looks for in the directories of PATH (on
    /// Windows with ".exe" added).
    std::vector<std::string> program_names;
    /// Full paths where the tool's installers put its program on this operating system.
    std::vector<std::filesystem::path> usual_locations;
    /// Whether the tool's licence allows Starbench to run it only after the user has read and
    /// accepted its agreement (starbench/external_tool_licences.h).
    bool needs_licence_acceptance = false;
    /// File names of the agreement that comes with the tool, in the order they are looked for;
    /// for tools that need acceptance.
    std::vector<std::string> licence_file_names;
};

/// How the program of a tool was found.
enum class ExternalToolSource {
    none,           ///< Not found.
    setting,        ///< The path set with set_external_tool_path.
    environment,    ///< The environment variable of the tool.
    search_path,    ///< A directory of the environment variable PATH.
    usual_location, ///< A place where the tool's installers put it.
};

/// What is known about a tool on this computer.
struct ExternalToolStatus {
    std::string identifier;
    /// Whether an executable program was found. Bridges of the tool can run only then.
    bool found = false;
    /// The program, when found; otherwise the path that was set and is not usable, if any.
    std::filesystem::path program;
    ExternalToolSource source = ExternalToolSource::none;
    /// When not found: why, what to install, and where to set the path, for the user.
    std::string problem;
    /// The version the program reported when it was last probed, if it was probed since it last
    /// changed, such as "4.0.0".
    std::optional<std::string> version;
    /// Further facts the probe learnt, one sentence each, such as the licence state of the
    /// RC-Astro products.
    std::vector<std::string> notes;
    /// When the last probe of this program failed: why.
    std::string probe_problem;
};

/// The tools that bridges can run, in a fixed order.
[[nodiscard]] std::span<const ExternalToolDescription> external_tools();

/// The tool with the given identifier, or nullptr.
[[nodiscard]] const ExternalToolDescription* find_external_tool(std::string_view identifier);

/// Sets the program of a tool: the path of its executable file. An empty path removes the
/// setting, so that the environment variable or discovery decide. Throws std::invalid_argument
/// for an unknown tool.
void set_external_tool_path(std::string_view identifier, const std::filesystem::path& program);

/// The path set with set_external_tool_path; empty if none. Throws std::invalid_argument for an
/// unknown tool.
[[nodiscard]] std::filesystem::path external_tool_path(std::string_view identifier);

/// Turns the search on PATH and in the usual places on or off. Paths that are set and the
/// environment variables of the tools are used either way.
void set_external_tool_discovery(bool on);
[[nodiscard]] bool external_tool_discovery();

/// Finds the program of a tool as described at the top, without running it, with the version of
/// its last probe. Throws std::invalid_argument for an unknown tool.
[[nodiscard]] ExternalToolStatus external_tool_status(std::string_view identifier);

/// Finds the program and runs its version command (at most two minutes, or until cancel is set),
/// and keeps what it learnt for external_tool_status. The status says why when the program is not
/// found or the probe failed. A tool whose licence must be accepted first
/// (starbench/external_tool_licences.h) is not run before it is; probe_problem then says so.
/// Throws std::invalid_argument for an unknown tool.
ExternalToolStatus probe_external_tool(std::string_view identifier,
                                       const std::atomic<bool>* cancel = nullptr);

/// The longest a bridge lets its program run, in seconds, before it stops the program and fails;
/// 0 means no limit.
inline constexpr double default_external_time_limit = 3600.0;

/// Sets the time limit of bridges, in seconds; 0 means no limit. Throws std::invalid_argument for
/// a negative or non-finite value.
void set_external_time_limit(double seconds);
[[nodiscard]] double external_time_limit();

class Process;
class ParameterSet;

/// Where an external tool runs its model, which it chooses itself, apart from the device chosen
/// in Starbench.
enum class ExternalToolDevice {
    processor,     ///< The processor.
    graphics_card, ///< A graphics card.
    tool_chooses,  ///< A graphics card if the tool finds a usable one, else the processor.
};

/// Where the run of an external tool with these parameters runs its model; nothing for a process
/// that runs no external tool. A run on another device than the processor waits for its turn
/// (one at a time, see above).
[[nodiscard]] std::optional<ExternalToolDevice>
external_tool_device(const Process& process, const ParameterSet& parameters);

} // namespace starbench
