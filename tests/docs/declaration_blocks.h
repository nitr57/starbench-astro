// SPDX-License-Identifier: GPL-3.0-or-later

// The generated blocks of the documentation (docs/developer/documentation.md, "Generated
// blocks"): what the declaration of a process or of a frame command says, as Markdown between two
// marker lines of its page. generate_blocks.cpp writes and checks the pages with it.
//
// The text depends on the declaration alone: numbers are written with the fewest digits that give
// back the same value, whatever the locale, and the options of a choice that the program finds
// while it runs (ChoiceParameter::current_options) are never asked for.

#pragma once

#include <starbench/process_declaration.h>

#include <optional>
#include <string>
#include <string_view>

namespace starbench::docs {

/// Text of a declaration as it stands in a cell of a table: what Markdown and HTML would read as
/// markup is escaped, and a line break becomes <br>, so that a reader sees the text word for word.
[[nodiscard]] std::string cell_text(std::string_view text);

/// A value as code in a cell of a table; a line break in it ends the code and starts it anew.
[[nodiscard]] std::string cell_code(std::string_view value);

/// When a parameter is used, such as "`curve` is `smooth` or `round`, and `invert` is `false`".
[[nodiscard]] std::string condition_text(const ParameterCondition& condition);

/// The block PARAMETERS: a table with a row for each parameter in the order of the declaration,
/// or a sentence for a declaration without parameters. The columns Section and Used when stand
/// only where a parameter has something to say there.
[[nodiscard]] std::string parameters_block(const ProcessDeclaration& declaration);

/// The block GPU: what the declaration of a process says about its paths on a GPU device.
[[nodiscard]] std::string gpu_block(const ProcessDeclaration& declaration);

/// The marker lines of a block, such as "<!-- BEGIN GENERATED GPU invert -->".
[[nodiscard]] std::string begin_marker(std::string_view block, std::string_view identifier);
[[nodiscard]] std::string end_marker(std::string_view block, std::string_view identifier);

/// The page with the text between the two markers of the block; nothing where the page does not
/// hold each of them once, on a line of its own, the one after the other.
[[nodiscard]] std::optional<std::string> with_block(std::string_view page, std::string_view block,
                                                    std::string_view identifier,
                                                    std::string_view text);

} // namespace starbench::docs
