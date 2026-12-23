// SPDX-License-Identifier: GPL-3.0-or-later

// Scripts of the user that declare processes.
//
// A script is one Python file. At its top, an inline metadata block of PEP 723 ("# /// script"
// up to "# ///", TOML in comment lines) holds a table [tool.starbench] that declares the process:
// its label, summary and parameters, the same things a process of Starbench declares
// (process_declaration.h). Below it the script defines
//
//     def process(image, parameters, context): ... return result
//
// where image is a numpy array of float32 with the shape (channels, height, width), parameters a
// dict from the parameters' identifiers to their values, and context gives progress(fraction),
// message(text) and keywords (the header keywords, name to value). The result is an array of the
// same shape (a single-channel image may also come back as (height, width)).
//
// Starbench reads the block without running the script (read_script_header) and makes a process
// of it (load_scripts), which the program lists among its processes with a window generated from
// the declaration, as for its own processes. The process runs the script in a separate process
// with the user's own Python (the external tool "python" of external_tools.h), never inside
// Starbench, and exchanges the pixels as .npy files in a temporary folder that only the user can
// read. Starbench never installs Python or a package and never reaches the network for a script;
// a missing package is reported with what to install.
//
// Scripts written for Siril's Python module (sirilpy) are scripts too: a file that imports
// sirilpy runs with a stand-in of that module that Starbench writes beside it, which serves the
// image's pixels and header, progress and log messages, and refuses every other call by its name
// (see "Scripts" in docs/architecture.md). Such a script needs no block; its label comes from the
// file name.
//
// Trust. A script is a program that runs with the user's rights. It runs only once the user has
// allowed that file with that content (approve_script, which the program asks for after showing
// the whole text); a changed file must be allowed again. The modules that the script imports from
// its own folder are part of it (ScriptSource::modules): they are shown with it, a change of one
// needs a new allowance, and any other file of the folder is refused when it is imported.
// Allowances are kept in a small file of the user's (default_script_approval_file); without one
// nothing is allowed.
//
// History. A script's result can differ when it runs again (another Python, another numpy, a
// changed file), so a script process is not repeatable (ProcessDeclaration::repeatable): a
// document keeps the result of its step and never computes it again. The step's description names
// the script's file and version, the first eight hexadecimal digits of the SHA-256 of what ran
// (ScriptSource::sha256).
//
// Threads. Every function may be called from any thread. The processes load_scripts makes live as
// long as the program, also after the folder is loaded again: a window or a step that refers to
// an earlier version keeps a valid process, which runs that earlier text.

#pragma once

#include <starbench/process.h>

#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The version of the script interface that this Starbench offers: the highest value of the key
/// "api" of [tool.starbench] that it accepts.
inline constexpr int script_interface_version = 1;

/// A script's block cannot be read, or an allowance cannot be recorded. The message says what is
/// wrong, with the file and the line where it is.
class ScriptError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// How a script talks to Starbench.
enum class ScriptKind {
    /// Through the function process(image, parameters, context) of this interface.
    starbench,
    /// Through Siril's Python module, which Starbench stands in for.
    siril,
};

/// What a script's block declares, read without running it.
struct ScriptHeader {
    /// The process: identifier "script_" and the file name as snake_case (script_identifier),
    /// the declared label, summary, description and parameters, keeps_size, not repeatable, and
    /// the script's file in ProcessDeclaration::script.
    ProcessDeclaration declaration;
    ScriptKind kind = ScriptKind::starbench;
    /// The packages of the key "dependencies" of the block, as written there.
    std::vector<std::string> dependencies;
};

/// The identifier of the process of a script file: "script_" followed by the file name without
/// its extension, in lower case, with every run of other characters than letters and digits made
/// one underscore and none at its ends, such as "script_local_contrast" for "Local-Contrast.py";
/// nothing if no letter or digit is left.
[[nodiscard]] std::optional<std::string> script_identifier(std::string_view file_name);

/// Reads the block of a script. file_name names the file in messages and gives the identifier.
/// Throws ScriptError, "<file>, line <n>: <problem>", for a block that is missing or cannot be
/// read, a newer interface version than script_interface_version, and a declaration that breaks
/// the rules of process_declaration.h (a missing label, a range whose minimum lies above its
/// maximum, a default outside it, an identifier that is not snake_case or is used twice, a
/// choice without options).
[[nodiscard]] ScriptHeader read_script_header(std::string_view text, std::string_view file_name);

/// A module in the folder of a script that the script, or a module it imports, may import.
struct ScriptModule {
    /// The name it is imported by, such as "tools.curves".
    std::string name;
    std::filesystem::path file;
    /// The text that was read and that runs.
    std::string text;
    /// The SHA-256 of the text in lower-case hexadecimal.
    std::string sha256;
};

/// The script behind a process that load_scripts made.
struct ScriptSource {
    std::filesystem::path file;
    /// The text that was read and that the process runs.
    std::string text;
    /// The SHA-256 in lower-case hexadecimal of the text; for a script with modules, of a list
    /// of the SHA-256 of the text and the name and SHA-256 of each module.
    std::string sha256;
    ScriptKind kind = ScriptKind::starbench;
    std::vector<std::string> dependencies;
    /// The modules of its folder that it imports, in the order of their names.
    std::vector<ScriptModule> modules;

    /// The first eight hexadecimal digits of the SHA-256: the version named in the history.
    [[nodiscard]] std::string version() const { return sha256.substr(0, 8); }
};

/// The script of a process; nullptr for a process that no script declares.
[[nodiscard]] const ScriptSource* script_source(const Process& process);

/// One file of a script folder as load_scripts found it.
struct ScriptFileState {
    std::filesystem::path file;
    /// Its process; nullptr where the file declares none.
    const Process* process = nullptr;
    /// Why the file declares no process ("<file>, line <n>: <problem>"); empty for a process.
    std::string problem;
};

/// What load_scripts found.
struct ScriptFolderScan {
    std::filesystem::path folder;
    /// The files ending in .py, in the order of their names.
    std::vector<ScriptFileState> files;
    /// Why the folder could not be read; empty when it could, also when it does not exist.
    std::string problem;
};

/// The folder of the user's scripts: "scripts" in Starbench's folder for user data
/// ($XDG_DATA_HOME/Starbench/Starbench/scripts on Linux, ~/Library/Application
/// Support/Starbench/Starbench/scripts on macOS, %APPDATA%\Starbench\Starbench\scripts on
/// Windows); empty if that folder cannot be named.
[[nodiscard]] std::filesystem::path default_script_folder();

/// Reads the files ending in .py directly in the folder (not in folders below it, none whose name
/// begins with a dot, and none larger than 1 MiB) and makes the processes of those that declare
/// one, which then are the script processes (script_processes, find_process). Replaces the
/// processes of an earlier call; a file that did not change, nor a module it imports, keeps its
/// process. A file whose
/// identifier another file of the folder took first, or one of Starbench's own processes has,
/// declares none.
ScriptFolderScan load_scripts(const std::filesystem::path& folder);

/// The processes of the scripts of the last load_scripts, in the order of their files' names.
/// Until load_scripts is first called, find_process loads default_script_folder() when it is
/// asked for an identifier that begins with "script_", so that the command line and Python
/// apply the user's scripts by their identifiers as the program does.
[[nodiscard]] std::vector<const Process*> script_processes();

/// The file where allowances are kept: default_script_approval_file() in the program, the command
/// line and Python, another one in tests. An empty path keeps none, and nothing is allowed.
void set_script_approval_file(const std::filesystem::path& file);
[[nodiscard]] std::filesystem::path script_approval_file();

/// "script-approvals.json" in Starbench's folder for user data (see default_script_folder);
/// empty if that folder cannot be named.
[[nodiscard]] std::filesystem::path default_script_approval_file();

/// Whether the user has allowed the script of the process to run: its file with exactly its
/// text and the texts of its modules. False for a process that no script declares.
[[nodiscard]] bool script_approved(const Process& process);

/// Records that the user allowed the script of the process, after they saw its text and those of
/// its modules. Throws
/// ScriptError if the process is no script's or the allowance cannot be written.
void approve_script(const Process& process);

/// Removes the allowances of the script's file. Throws ScriptError as approve_script does.
void withdraw_script_approval(const Process& process);

/// A sample script that comes with Starbench: a file of scripts/samples in the source tree,
/// carried in the program as text. Samples are offered to be copied into the script folder
/// (add_sample_scripts), where they are scripts like any other: allowed by no one in advance,
/// so the user is asked before one runs the first time.
struct SampleScript {
    /// The file name, such as "finishing.py".
    std::string_view file_name;
    /// The whole text of the file.
    std::string_view text;
};

/// The sample scripts, in the order of their file names.
[[nodiscard]] std::span<const SampleScript> sample_scripts();

/// What add_sample_scripts did with each sample, by file name.
struct SampleScriptsAdded {
    /// Written into the folder.
    std::vector<std::string> added;
    /// Already in the folder with the same text.
    std::vector<std::string> present;
    /// A file of that name with another text is in the folder (the user's own, or an edited
    /// sample); it is left as it is.
    std::vector<std::string> kept;
};

/// Copies the sample scripts into the folder, which is made if it is missing. Never replaces a
/// file and records no allowance. Throws ScriptError, with the file and the reason, when the
/// folder cannot be made or a file cannot be written; the samples written before stay.
SampleScriptsAdded add_sample_scripts(const std::filesystem::path& folder);

} // namespace starbench
