// SPDX-License-Identifier: GPL-3.0-or-later

// What the MCP server says about processes and images, generated from the engine: the
// description of a process and the JSON Schema of its parameters from its declaration
// (starbench/process_declaration.h), parameter sets read from JSON with the engine's own checks
// and messages, and statistics as JSON. Nothing here names a particular process.

#pragma once

#include <starbench/process.h>
#include <starbench/statistics.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <span>
#include <variant>
#include <vector>

namespace starbench::app {

/// A value of a parameter as JSON: a boolean, a number, the identifier of an option, a text, or
/// the points of a point list as an array of [x, y] pairs.
[[nodiscard]] QJsonValue mcp_parameter_value(const ParameterValue& value);

/// The JSON Schema (2020-12) of one parameter: type, title, description (help text and unit),
/// default, minimum and maximum, or the identifiers of the options. A point list is an array of
/// [x, y] pairs with the fewest and most points (minItems, maxItems) and the ranges of x and y,
/// or the same points as text (anyOf); a text is a string with maxLength. Both carry the
/// declaration's examples.
[[nodiscard]] QJsonObject mcp_parameter_schema(const ParameterDeclaration& parameter);

/// The JSON Schema of the parameters of a process: an object with one property per parameter,
/// none required (omitted ones keep their defaults), no others allowed.
[[nodiscard]] QJsonObject mcp_parameters_schema(const ProcessDeclaration& declaration);

/// Credits (starbench/credit.h) as JSON: per credit its kind ("method", "idea", "defaults",
/// "code", "data"), work, program, author, licence, address, part, and text, the whole credit in
/// one line with its licence and address.
[[nodiscard]] QJsonArray mcp_credits(const std::vector<Credit>& credits);

/// The same as sentences, each after a space, for the description of a tool.
[[nodiscard]] QString mcp_credits_text(const std::vector<Credit>& credits);

/// The whole declaration of a process as JSON: identifier, label, summary, description, credits,
/// whether
/// it keeps the size, its GPU implementation and tolerance, and every parameter with type,
/// default, range, step, scale, unit, decimals, help and options; for point lists the fewest and
/// most points, the ranges of x and y, the decimals, how the points are joined (curve; with
/// curve_choice the choice parameter that chooses it and the curve of each of its options), for
/// one of several curves a process applies one after another its place in that order (stage),
/// and the examples; for texts the most bytes, the examples and the reference of the names the text
/// can use; with the JSON Schema of the parameters.
[[nodiscard]] QJsonObject mcp_process_description(const ProcessDeclaration& declaration);

/// How much of a declaration mcp_process_description gives.
enum class McpDetail {
    /// Only what a call needs to set the parameters: per parameter the identifier, label, type,
    /// default, range and unit, the identifiers of the options (only their count above
    /// mcp_listed_options, with the way to list them), the most bytes of a text with the count of
    /// its reference, and when it is used.
    compact,
    /// Everything, as described above.
    full,
};

/// A choice with more options than this lists only their count in the compact description.
inline constexpr qsizetype mcp_listed_options = 12;

/// The description at the detail; full is mcp_process_description(declaration). Both give per
/// parameter when it is used (used_when: the parameter and options or on/off its use depends on,
/// with all and any as in ParameterCondition), where it has a condition.
[[nodiscard]] QJsonObject mcp_process_description(const ProcessDeclaration& declaration,
                                                  McpDetail detail);

/// The choices of one parameter, for describe_process's choices_of: the options of a choice
/// (identifier, label, help, group), or the reference of a text (group, usage, help) with its
/// examples, those whose texts hold filter (without regard to case; all for an empty filter).
/// Why there are none to list: a parameter the process does not have or one of another type.
[[nodiscard]] std::variant<QJsonObject, QString>
mcp_parameter_choices(const ProcessDeclaration& declaration, const QString& parameter,
                      const QString& filter);

/// A parameter set of the process from a JSON object of values by identifier (the defaults for
/// the others), checked by the engine: every value with ParameterSet::set, the set with
/// Process::check. Point lists are read as arrays of [x, y] pairs or as the text the command
/// line takes. The set, or the engine's message (a problem at a place in a text begins with the
/// text's identifier when the message does not name it).
[[nodiscard]] std::variant<ParameterSet, QString> mcp_parameters_from(const Process& process,
                                                                      const QJsonValue& values);

/// The same for the options of a window that are declared as parameters (such as
/// star_alignment_declaration), checked value by value with ParameterSet::set only.
[[nodiscard]] std::variant<ParameterSet, QString>
mcp_parameters_from(const ProcessDeclaration& declaration, const QJsonObject& values);

/// The values of a parameter set as a JSON object by identifier.
[[nodiscard]] QJsonObject mcp_parameter_values(const ParameterSet& parameters);

/// The statistics of each channel as JSON; values without a number (NaN) as null. The statistics
/// that are computed only on request (average_deviation, biweight_midvariance, noise, and
/// minimum_position and maximum_position as [x, y]) are members only if computed says so.
[[nodiscard]] QJsonArray mcp_statistics(std::span<const ChannelStatistics> statistics,
                                        const StatisticsSet& computed = {});

/// A double as JSON: null for NaN and infinities, which JSON cannot hold.
[[nodiscard]] QJsonValue mcp_number(double value);

} // namespace starbench::app
