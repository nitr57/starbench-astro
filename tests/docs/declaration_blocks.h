// SPDX-License-Identifier: GPL-3.0-or-later

// The generated blocks of the documentation (docs/developer/documentation.md, "Generated
// blocks"): what the declaration of a process or of a frame command says, as Markdown between two
// marker lines of its page. generate_blocks.cpp writes and checks the pages with it.
//
// The text depends on the declaration alone: numbers are written with the fewest digits that give
// back the same value, whatever the locale, and the options of a choice that the program finds
// while it runs (ChoiceParameter::current_options) are never asked for.

#pragma once

#include <starbench/preprocessing_settings.h>
#include <starbench/process_declaration.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace starbench::docs {

/// Text of a declaration as it stands in a cell of a table: what Markdown and HTML would read as
/// markup is escaped, and a line break becomes <br>, so that a reader sees the text word for word.
[[nodiscard]] std::string cell_text(std::string_view text);

/// A value as code in a cell of a table; a line break in it ends the code and starts it anew.
[[nodiscard]] std::string cell_code(std::string_view value);

/// When the program uses a parameter, such as "`filters` is `curves`, and `camera` is `mono`": its
/// own condition and those of the parameters this names, as far as they go, so that the text holds
/// exactly where parameter_used in starbench/process.h does. Empty for a parameter without a
/// condition. Throws std::invalid_argument where a condition names no parameter of the declaration.
[[nodiscard]] std::string used_when_text(const ProcessDeclaration& declaration,
                                         const ParameterDeclaration& parameter);

/// What a page describes: a process, bridges included, or a frame command.
enum class PageOf { process, frame_command };

/// The block PARAMETERS: a table with a row for each parameter in the order of the declaration,
/// or a sentence for a declaration without parameters. The columns Section and Used when stand
/// only where a parameter has something to say there. For a frame command a paragraph above the
/// table says for which way of running it the names and the defaults hold.
[[nodiscard]] std::string parameters_block(const ProcessDeclaration& declaration, PageOf page);

/// The block GPU: what the declaration of a process says about its paths on a GPU device. When a
/// program takes which path is not in the declaration, so the page says it outside the block.
[[nodiscard]] std::string gpu_block(const ProcessDeclaration& declaration);

/// The block PREPROCESSING of a frame command: a table of its settings that act otherwise in a run
/// of Preprocessing (settings_in_run).
[[nodiscard]] std::string
preprocessing_block(std::span<const preprocessing::SettingInRun> settings);

/// The marker lines of a block, such as "<!-- BEGIN GENERATED GPU invert -->".
[[nodiscard]] std::string begin_marker(std::string_view block, std::string_view identifier);
[[nodiscard]] std::string end_marker(std::string_view block, std::string_view identifier);

/// The page with the text between the two markers of the block; nothing where the page does not
/// hold each of them once, on a line of its own, the one after the other.
[[nodiscard]] std::optional<std::string> with_block(std::string_view page, std::string_view block,
                                                    std::string_view identifier,
                                                    std::string_view text);

} // namespace starbench::docs
