// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of the scripts (starbench/scripts.h) that the rest of the engine and the tests use.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/scripts.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// The script process with the identifier from the last load_scripts, or nullptr; find_process
/// asks it for identifiers that no process of Starbench has.
[[nodiscard]] const Process* find_script_process(std::string_view identifier);

/// The largest file of a script or a module that is read.
inline constexpr std::uintmax_t largest_script = std::uintmax_t{1} << 20U;

/// The modules in the folder of a script that its text imports, by their names, and those that
/// these import (ScriptSource::modules). Nothing is run. Found are import statements anywhere in
/// the text and import_module and __import__ with a plain string; of a package, a folder with
/// __init__.py, every module. Left out are files larger than largest_script and those that
/// cannot be read; they do not run (script_runner.py).
[[nodiscard]] std::vector<ScriptModule> find_script_modules(std::string_view text,
                                                            const std::filesystem::path& folder);

/// The process of a script whose header was read.
[[nodiscard]] std::unique_ptr<Process> make_script_process(ScriptHeader header,
                                                           ScriptSource source);

/// Writes the samples of an image as a .npy file (format version 1.0, little-endian float32 in C
/// order, shape (channels, height, width)), which numpy reads with numpy.load. Throws
/// ProcessError naming the file.
void write_npy(const Image& image, const std::filesystem::path& file);

/// Reads a .npy file that a script wrote: little-endian float32 in C order with the shape
/// (channels, height, width) of the input, or (height, width) for an input with one channel.
/// The result carries the input's metadata. Throws ProcessError, beginning with who, for a file
/// that is missing, of another form or of another shape.
[[nodiscard]] Image read_npy(const std::filesystem::path& file, const Image& input,
                             std::string_view who);

/// Seams of add_sample_scripts for the tests; empty in the program. partial_name gives the name
/// of the partial file of a sample in place of a random one, asked anew at each attempt;
/// before_install runs between the check that the final name is free and the installation of
/// the partial file under it.
struct SampleScriptSeams {
    std::function<std::filesystem::path(const std::filesystem::path& file)> partial_name;
    std::function<void(const std::filesystem::path& file)> before_install;
};
[[nodiscard]] SampleScriptSeams& sample_script_seams();

} // namespace starbench::detail
