// SPDX-License-Identifier: GPL-3.0-or-later

// The parts the declarations of the frame commands (starbench/frame_commands.h) are built of.

#pragma once

#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <optional>
#include <string>
#include <vector>

namespace starbench::detail {

[[nodiscard]] ChoiceOption command_option(std::string identifier, std::string label,
                                          std::string help);

[[nodiscard]] ParameterDeclaration command_parameter(std::string identifier, std::string label,
                                                     std::string help, ParameterKind kind,
                                                     std::string group, bool advanced = false);

/// Used while the choice has one of the options.
[[nodiscard]] ParameterCondition command_condition(std::string choice,
                                                   std::vector<std::string> options);

/// Adds the section Output of Cosmetic Correction and Debayer: file_format, sample_format,
/// overwrite and stop_on_error.
void add_frame_output_parameters(ProcessDeclaration& declaration);
/// The file format of the results (none: as the frame is) and their samples, from those
/// parameters.
[[nodiscard]] std::optional<FileFormat> frame_output_format(const ParameterSet& parameters);
[[nodiscard]] SampleFormat frame_output_sample_format(const ParameterSet& parameters);

/// The declaration of Drizzle Integration with its own texts passed through translate (called
/// with "drizzle_integration") and the parameters it takes over from Integration's declaration
/// passed through it as Integration's (called with "integration"); the English one with an empty
/// translate.
[[nodiscard]] ProcessDeclaration
make_drizzle_integration_declaration(const DeclarationTranslator& translate);

} // namespace starbench::detail
