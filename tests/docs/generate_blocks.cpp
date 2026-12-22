// SPDX-License-Identifier: GPL-3.0-or-later

// Writes and checks the generated blocks of the pages of processes and frame commands
// (declaration_blocks.h), from the declarations the engine holds.
//
// Usage: generate_blocks --write|--check|--coverage <root of the repository>
//
//   --write     writes the blocks into the pages; pages that hold them already stay untouched
//   --check     the test docs.parameters: every page holds what --write would write
//   --coverage  the test docs.process_coverage: every process and every frame command has its
//               page, with its title and its markers, in the index of the folder, and no page of
//               docs/processes/ and no page of docs/procedures/ with generated blocks stands for a
//               process or a frame command that does not exist
//
// Exit status 1 for problems, which are printed as "file: message", 2 for a wrong call.

#include "declaration_blocks.h"

#include <starbench/frame_commands.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/process.h>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using starbench::ProcessDeclaration;

constexpr std::string_view update_command =
    "to update the pages, build the target update_documentation: cmake --build <build folder> "
    "--target update_documentation";

struct Subject {
    const ProcessDeclaration* declaration;
    bool frame_command;

    [[nodiscard]] std::string folder() const {
        return frame_command ? "docs/procedures/" : "docs/processes/";
    }
    [[nodiscard]] std::string page() const { return folder() + declaration->identifier + ".md"; }
    /// The declarations of frame commands say nothing about the GPU, and those of bridges nothing
    /// about the GPU the outside program uses, so their pages have no such block.
    [[nodiscard]] bool has_gpu_block() const {
        return !frame_command && declaration->external_tool.empty();
    }
    /// The settings that act otherwise in a run of Preprocessing; the page of a frame command
    /// without any has no block for them.
    [[nodiscard]] std::span<const starbench::preprocessing::SettingInRun> settings_in_run() const {
        const auto process =
            starbench::preprocessing::process_from_identifier(declaration->identifier);
        return frame_command && process ? starbench::preprocessing::settings_in_run(*process)
                                        : std::span<const starbench::preprocessing::SettingInRun>{};
    }
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> blocks() const {
        std::vector<std::pair<std::string, std::string>> all{
            {"PARAMETERS",
             starbench::docs::parameters_block(*declaration,
                                               frame_command
                                                   ? starbench::docs::PageOf::frame_command
                                                   : starbench::docs::PageOf::process)}};
        if (has_gpu_block()) {
            all.emplace_back("GPU", starbench::docs::gpu_block(*declaration));
        }
        if (!settings_in_run().empty()) {
            all.emplace_back("PREPROCESSING",
                             starbench::docs::preprocessing_block(settings_in_run()));
        }
        return all;
    }
};

std::vector<Subject> subjects() {
    std::vector<Subject> all;
    for (const starbench::Process* process : starbench::all_processes()) {
        all.push_back({&process->source_declaration(), false});
    }
    for (const ProcessDeclaration* declaration : starbench::frame_command_declarations()) {
        all.push_back({declaration, true});
    }
    return all;
}

std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error(path.generic_string() + " cannot be read");
    }
    std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    std::erase(text, '\r'); // a checkout with the line ends of Windows
    return text;
}

void write(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    file.close();
    if (!file) {
        throw std::runtime_error(path.generic_string() + " cannot be written");
    }
}

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        lines.push_back(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return lines;
}

/// The lines in which the page differs from the wanted one, those equal at both ends left out.
void print_difference(std::string_view page, std::string_view wanted) {
    std::vector<std::string_view> old_lines = lines_of(page);
    std::vector<std::string_view> new_lines = lines_of(wanted);
    std::size_t first = 0;
    while (!old_lines.empty() && !new_lines.empty() && old_lines.back() == new_lines.back()) {
        old_lines.pop_back();
        new_lines.pop_back();
    }
    while (first < old_lines.size() && first < new_lines.size() &&
           old_lines[first] == new_lines[first]) {
        ++first;
    }
    std::cout << "  from line " << first + 1 << ":\n";
    for (std::size_t i = first; i < old_lines.size(); ++i) {
        std::cout << "  - " << old_lines[i] << '\n';
    }
    for (std::size_t i = first; i < new_lines.size(); ++i) {
        std::cout << "  + " << new_lines[i] << '\n';
    }
}

/// --write and --check; the number of problems.
int blocks(const fs::path& root, bool writes) {
    int problems = 0;
    int changed = 0;
    for (const Subject& subject : subjects()) {
        const fs::path path = root / subject.page();
        const auto problem = [&](const std::string& message) {
            std::cout << subject.page() << ": " << message << '\n';
            ++problems;
        };
        if (!fs::is_regular_file(path)) {
            problem("the page does not exist (docs.process_coverage says what to create)");
            continue;
        }
        const std::string page = read(path);
        std::string wanted = page;
        bool complete = true;
        for (const auto& [block, text] : subject.blocks()) {
            if (auto filled = starbench::docs::with_block(
                    wanted, block, subject.declaration->identifier, text)) {
                wanted = std::move(*filled);
            } else {
                problem("does not hold the markers of the block " + block + " once and in order");
                complete = false;
            }
        }
        if (!complete || wanted == page) {
            continue;
        }
        if (writes) {
            write(path, wanted);
            ++changed;
        } else {
            problem("a generated block does not say what the declaration says");
            print_difference(page, wanted);
        }
    }
    if (writes) {
        std::cout << changed << " pages written\n";
    } else if (problems > 0) {
        std::cout << update_command << '\n';
    }
    return problems;
}

/// --coverage; the number of problems.
int coverage(const fs::path& root) {
    int problems = 0;
    const auto problem = [&](const std::string& page, const std::string& message) {
        std::cout << page << ": " << message << '\n';
        ++problems;
    };
    std::set<std::string> pages;
    for (const Subject& subject : subjects()) {
        const ProcessDeclaration& declaration = *subject.declaration;
        const std::string page = subject.page();
        pages.insert(page);
        if (!fs::is_regular_file(root / page)) {
            std::string template_name = "docs/developer/templates/process.md";
            if (subject.frame_command) {
                template_name += " (the variant for a preprocessing command)";
            } else if (!declaration.external_tool.empty()) {
                template_name = "docs/developer/templates/bridge.md";
            }
            problem(page, "\"" + declaration.label + "\" has no page; create it from " +
                              template_name + ", add it to " + subject.folder() +
                              "README.md and build the target update_documentation");
            continue;
        }
        const std::string text = read(root / page);
        if (text.find("\n# " + declaration.label + "\n") == std::string::npos) {
            problem(page, "the title is not the label of the declaration, \"" + declaration.label +
                              "\"");
        }
        for (const std::string block : {"PARAMETERS", "GPU", "PREPROCESSING"}) {
            const bool holds = starbench::docs::with_block(text, block, declaration.identifier, "")
                                   .has_value();
            const bool wanted = block == "GPU"             ? subject.has_gpu_block()
                                : block == "PREPROCESSING" ? !subject.settings_in_run().empty()
                                                           : true;
            if (wanted && !holds) {
                problem(page, "does not hold the lines " +
                                  starbench::docs::begin_marker(block, declaration.identifier) +
                                  " and " +
                                  starbench::docs::end_marker(block, declaration.identifier) +
                                  " once and in this order");
            } else if (holds && !wanted) {
                problem(page, block == "GPU"
                                  ? "holds the markers of the block GPU, which pages of frame "
                                    "commands and bridges do not have"
                                  : "holds the markers of the block " + block +
                                        ", for which there is nothing to say");
            }
        }
        const std::string index = subject.folder() + "README.md";
        if (read(root / index).find("](" + declaration.identifier + ".md)") == std::string::npos) {
            problem(index, "does not link to " + page);
        }
    }
    for (const std::string folder : {"docs/processes/", "docs/procedures/"}) {
        for (const auto& entry : fs::directory_iterator(root / folder)) {
            const std::string name = entry.path().filename().string();
            const std::string stem = entry.path().stem().string();
            if (entry.path().extension() != ".md" || name == "README.md" ||
                pages.contains(folder + name)) {
                continue;
            }
            if (folder == "docs/processes/") {
                problem(folder + name, "there is no process \"" + stem +
                                           "\" in engine/src/processes/registry.cpp; remove or "
                                           "rename the page");
            } else if (read(entry.path()).find("<!-- BEGIN GENERATED ") != std::string::npos) {
                // The other pages of this folder describe procedures without a declaration.
                problem(folder + name, "holds a generated block, but frame_command_declarations() "
                                       "in engine/src/frames/frame_commands.cpp has no \"" +
                                           stem + "\"; remove or rename the page");
            }
        }
    }
    return problems;
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string_view> arguments(argv + 1, argv + argc);
    if (arguments.size() != 2 || (arguments[0] != "--write" && arguments[0] != "--check" &&
                                  arguments[0] != "--coverage")) {
        std::cerr << "Usage: generate_blocks --write|--check|--coverage <root of the repository>\n";
        return 2;
    }
    try {
        const fs::path root(arguments[1]);
        const int problems =
            arguments[0] == "--coverage" ? coverage(root) : blocks(root, arguments[0] == "--write");
        std::cout << problems << (problems == 1 ? " problem\n" : " problems\n");
        return problems == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "generate_blocks: " << error.what() << '\n';
        return 1;
    }
}
