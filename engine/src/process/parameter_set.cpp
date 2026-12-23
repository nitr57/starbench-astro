// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/process.h"

#include "text/number_text.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

std::string quoted(std::string_view text) { return "'" + std::string(text) + "'"; }

std::string joined_identifiers(const ProcessDeclaration& declaration) {
    std::string list;
    for (const auto& parameter : declaration.parameters) {
        list += list.empty() ? "" : ", ";
        list += parameter.identifier;
    }
    return list;
}

/// The identifiers of the options; of a long list (more than 24, such as the curves of cameras
/// and filters) the first 20 and how many more there are.
std::string option_list(const std::vector<ChoiceOption>& options) {
    constexpr std::size_t longest = 24;
    constexpr std::size_t shown = 20;
    std::string list;
    for (std::size_t i = 0; i < options.size(); ++i) {
        if (options.size() > longest && i == shown) {
            list += " and " + detail::integer_text(static_cast<std::int64_t>(options.size() - i)) +
                    " more";
            break;
        }
        list += list.empty() ? "" : ", ";
        list += options[i].identifier;
    }
    return list;
}

/// The name of the kind of a value, for messages: the parameter type it belongs to, or "text"
/// for a string, which choice and text parameters share.
std::string type_name_of(const ParameterValue& value) {
    switch (value.index()) {
    case 0:
        return "boolean";
    case 1:
        return "integer";
    case 2:
        return "real";
    case 3:
        return "text";
    default:
        return "point_list";
    }
}

/// The alternative of ParameterValue that holds the values of a parameter type.
std::size_t value_index(ParameterType type) {
    switch (type) {
    case ParameterType::boolean:
        return 0;
    case ParameterType::integer:
        return 1;
    case ParameterType::real:
        return 2;
    case ParameterType::choice:
    case ParameterType::text:
        return 3;
    case ParameterType::point_list:
        return 4;
    }
    return 0;
}

void check_value_type(const ParameterDeclaration& parameter, const ParameterValue& value) {
    if (value.index() != value_index(parameter.type())) {
        throw ParameterError(parameter.identifier,
                             "expects a value of type " +
                                 std::string(parameter_type_name(parameter.type())) +
                                 ", got one of type " + type_name_of(value));
    }
}

std::string count_text(std::size_t count) {
    return detail::integer_text(static_cast<std::int64_t>(count));
}

/// "point 3", counted from 1 as a user counts.
std::string point_name(std::size_t index) { return "point " + count_text(index + 1); }

/// Throws ParameterError unless the points fit the declaration: their number, finite coordinates
/// within the ranges, x strictly increasing.
void validate_points(const ParameterDeclaration& parameter, const PointListParameter& details,
                     const PointList& points) {
    const auto points_text = [](std::size_t count) {
        return count_text(count) + (count == 1 ? " point" : " points");
    };
    if (points.size() < details.minimum_count) {
        throw ParameterError(parameter.identifier, "the list has " + points_text(points.size()) +
                                                       "; it needs at least " +
                                                       points_text(details.minimum_count));
    }
    if (points.size() > details.maximum_count) {
        throw ParameterError(parameter.identifier,
                             "the list has " + points_text(points.size()) + "; at most " +
                                 points_text(details.maximum_count) + " are allowed");
    }
    const auto check_coordinate = [&](std::size_t index, const char* name, double value,
                                      double minimum, double maximum) {
        if (!std::isfinite(value)) {
            throw ParameterError(parameter.identifier, point_name(index) + ": " + name +
                                                           " must be a finite number, between " +
                                                           detail::shortest_real_text(minimum) +
                                                           " and " +
                                                           detail::shortest_real_text(maximum));
        }
        if (value < minimum || value > maximum) {
            throw ParameterError(
                parameter.identifier,
                point_name(index) + ": " + name + " = " + detail::shortest_real_text(value) +
                    " is outside the allowed range " + detail::shortest_real_text(minimum) +
                    " to " + detail::shortest_real_text(maximum));
        }
    };
    for (std::size_t i = 0; i < points.size(); ++i) {
        check_coordinate(i, "x", points[i].x, details.x_minimum, details.x_maximum);
        check_coordinate(i, "y", points[i].y, details.y_minimum, details.y_maximum);
        if (i > 0 && !(points[i].x > points[i - 1].x)) {
            throw ParameterError(parameter.identifier,
                                 point_name(i) +
                                     " (x = " + detail::shortest_real_text(points[i].x) +
                                     ") must lie to the right of " + point_name(i - 1) +
                                     " (x = " + detail::shortest_real_text(points[i - 1].x) +
                                     "): x must increase from point to point");
        }
    }
}

/// The length in bytes of the UTF-8 sequence that starts at text[i], or 0 if no valid sequence
/// starts there (RFC 3629, section 4: no overlong forms, no surrogates, nothing above U+10FFFF).
std::size_t utf8_sequence_length(std::string_view text, std::size_t i) {
    const auto byte = [&](std::size_t k) { return static_cast<unsigned char>(text[k]); };
    const unsigned char lead = byte(i);
    if (lead < 0x80) {
        return 1;
    }
    std::size_t length = 0;
    unsigned char low = 0x80;
    unsigned char high = 0xBF;
    if (lead >= 0xC2 && lead <= 0xDF) {
        length = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
        low = lead == 0xE0 ? 0xA0 : 0x80;
        high = lead == 0xED ? 0x9F : 0xBF;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        length = 4;
        low = lead == 0xF0 ? 0x90 : 0x80;
        high = lead == 0xF4 ? 0x8F : 0xBF;
    } else {
        return 0;
    }
    if (i + length > text.size() || byte(i + 1) < low || byte(i + 1) > high) {
        return 0;
    }
    for (std::size_t k = 2; k < length; ++k) {
        if (byte(i + k) < 0x80 || byte(i + k) > 0xBF) {
            return 0;
        }
    }
    return length;
}

/// Throws ParameterError unless the text fits the declaration: its length, valid UTF-8, no
/// control characters besides tab, line feed and carriage return.
void validate_text(const ParameterDeclaration& parameter, const TextParameter& details,
                   std::string_view text) {
    if (text.size() > details.maximum_length) {
        throw ParameterError(parameter.identifier,
                             "the text is too long: " + count_text(text.size()) +
                                 " bytes, at most " + count_text(details.maximum_length) +
                                 " are allowed");
    }
    std::size_t character = 0;
    for (std::size_t i = 0; i < text.size(); ++character) {
        const std::size_t length = utf8_sequence_length(text, i);
        const std::string where = " at character " + count_text(character + 1);
        if (length == 0) {
            throw ParameterError(parameter.identifier, "the text is not valid UTF-8" + where);
        }
        const auto c = static_cast<unsigned char>(text[i]);
        if ((c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7F) {
            throw ParameterError(parameter.identifier,
                                 "the text holds a control character (code " + count_text(c) + ")" +
                                     where + "; only tabs and line breaks are allowed");
        }
        i += length;
    }
}

std::string lower_ascii(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return result;
}

/// Throws ParameterError unless the value has the parameter's type and lies within its range.
void validate(const ParameterDeclaration& parameter, const ParameterValue& value) {
    check_value_type(parameter, value);
    std::visit(
        [&]([[maybe_unused]] const auto& details) {
            using Kind = std::decay_t<decltype(details)>;
            if constexpr (std::is_same_v<Kind, IntegerParameter>) {
                const auto number = std::get<std::int64_t>(value);
                if (number < details.minimum || number > details.maximum) {
                    throw ParameterError(parameter.identifier,
                                         detail::integer_text(number) +
                                             " is outside the allowed range " +
                                             detail::integer_text(details.minimum) + " to " +
                                             detail::integer_text(details.maximum));
                }
            } else if constexpr (std::is_same_v<Kind, RealParameter>) {
                const auto number = std::get<double>(value);
                if (details.minimum_positive > 0.0 &&
                    (!std::isfinite(number) || number < details.minimum ||
                     number > details.maximum ||
                     (number > 0.0 && number < details.minimum_positive))) {
                    throw ParameterError(parameter.identifier,
                                         detail::shortest_real_text(number) +
                                             " is not allowed (use 0 or a real number from " +
                                             detail::shortest_real_text(details.minimum_positive) +
                                             " to " + detail::shortest_real_text(details.maximum) +
                                             ")");
                }
                if (!std::isfinite(number)) {
                    throw ParameterError(parameter.identifier,
                                         "the value must be a finite number, between " +
                                             detail::shortest_real_text(details.minimum) + " and " +
                                             detail::shortest_real_text(details.maximum));
                }
                if (number < details.minimum || number > details.maximum) {
                    throw ParameterError(parameter.identifier,
                                         detail::shortest_real_text(number) +
                                             " is outside the allowed range " +
                                             detail::shortest_real_text(details.minimum) + " to " +
                                             detail::shortest_real_text(details.maximum));
                }
            } else if constexpr (std::is_same_v<Kind, ChoiceParameter>) {
                const auto& identifier = std::get<std::string>(value);
                const std::vector<ChoiceOption> options = choice_options(details);
                for (const auto& option : options) {
                    if (option.identifier == identifier) {
                        return;
                    }
                }
                if (details.unlisted_option && details.unlisted_option(identifier)) {
                    return;
                }
                if (details.current_options) {
                    // The options of such a choice change: the value may name one that is gone.
                    std::string problem = quoted(identifier) +
                                          " is not available; the options now are " +
                                          option_list(options);
                    if (!details.unavailable_help.empty()) {
                        problem += ". " + details.unavailable_help;
                    }
                    throw ParameterError(parameter.identifier, problem);
                }
                throw ParameterError(parameter.identifier, quoted(identifier) +
                                                               " is not one of the options " +
                                                               option_list(options));
            } else if constexpr (std::is_same_v<Kind, PointListParameter>) {
                validate_points(parameter, details, std::get<PointList>(value));
            } else if constexpr (std::is_same_v<Kind, TextParameter>) {
                validate_text(parameter, details, std::get<std::string>(value));
            }
        },
        parameter.kind);
}

std::string_view trimmed(std::string_view text) {
    const auto blank = [](char c) { return c == ' ' || c == '\t'; };
    while (!text.empty() && blank(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && blank(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/// Points from their text, "x,y; x,y; ...". Only the form is checked here; validate checks the
/// number of points, the ranges and the order.
std::vector<Point> points_from_text(const ParameterDeclaration& parameter, std::string_view text) {
    const std::string form =
        "; write each point as x,y with '.' as the decimal separator and put ';' between the "
        "points, such as 0,0; 0.5,0.6; 1,1";
    std::vector<Point> points;
    if (trimmed(text).empty()) {
        return points;
    }
    std::size_t start = 0;
    while (true) {
        const std::size_t end = std::min(text.find(';', start), text.size());
        const std::string_view item = trimmed(text.substr(start, end - start));
        const std::string name = point_name(points.size());
        const std::size_t comma = item.find(',');
        if (comma == std::string_view::npos ||
            item.find(',', comma + 1) != std::string_view::npos) {
            throw ParameterError(parameter.identifier,
                                 name + " (" + quoted(item) + ") is not of the form x,y" + form);
        }
        const auto x = detail::parse_real(trimmed(item.substr(0, comma)));
        const auto y = detail::parse_real(trimmed(item.substr(comma + 1)));
        if (!x || !y) {
            throw ParameterError(parameter.identifier,
                                 name + " (" + quoted(item) + ") is not two numbers" + form);
        }
        points.push_back(Point{*x, *y});
        if (end == text.size()) {
            return points;
        }
        start = end + 1;
    }
}

ParameterValue value_from_text(const ParameterDeclaration& parameter, std::string_view text) {
    switch (parameter.type()) {
    case ParameterType::boolean: {
        const std::string word = lower_ascii(text);
        if (word == "true" || word == "yes" || word == "on" || word == "1") {
            return true;
        }
        if (word == "false" || word == "no" || word == "off" || word == "0") {
            return false;
        }
        throw ParameterError(parameter.identifier,
                             quoted(text) + " is not a boolean value; use true or false");
    }
    case ParameterType::integer:
        if (const auto number = detail::parse_integer(text)) {
            return *number;
        }
        throw ParameterError(parameter.identifier,
                             quoted(text) + " is not a whole number, such as 3 or -12");
    case ParameterType::real:
        if (const auto number = detail::parse_real(text)) {
            return *number;
        }
        throw ParameterError(parameter.identifier,
                             quoted(text) +
                                 " is not a number; write numbers like 0.25, 3 or 1e-7, with '.' "
                                 "as the decimal separator");
    case ParameterType::choice:
    case ParameterType::text:
        return std::string(text);
    case ParameterType::point_list:
        return points_from_text(parameter, text);
    }
    throw ParameterError(parameter.identifier, "unknown parameter type");
}

/// The former option of a choice parameter that the value names, or nullptr.
const FormerChoiceOption* former_option(const ParameterDeclaration& parameter,
                                        const ParameterValue& value) {
    const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind);
    const auto* identifier = std::get_if<std::string>(&value);
    if (choice == nullptr || identifier == nullptr) {
        return nullptr;
    }
    for (const FormerChoiceOption& former : choice->former_options) {
        if (former.identifier == *identifier) {
            return &former;
        }
    }
    return nullptr;
}

} // namespace

ParameterError::ParameterError(std::string_view parameter, std::string_view problem)
    : ProcessError(std::string(parameter) + ": " + std::string(problem)), parameter_(parameter),
      problem_(problem) {}

ParameterError::ParameterError(std::string_view problem)
    : ProcessError(std::string(problem)), problem_(problem) {}

ProcessCancelled::ProcessCancelled() : ProcessError("the process was cancelled") {}

ParameterSet::ParameterSet(const ProcessDeclaration& declaration)
    : declaration_(&declaration), given_(declaration.parameters.size(), false) {
    values_.reserve(declaration.parameters.size());
    for (const auto& parameter : declaration.parameters) {
        values_.push_back(parameter.default_value());
    }
}

std::size_t ParameterSet::index_of(std::string_view identifier) const {
    const auto& parameters = declaration_->parameters;
    for (std::size_t i = 0; i < parameters.size(); ++i) {
        if (parameters[i].identifier == identifier) {
            return i;
        }
    }
    const std::string known = joined_identifiers(*declaration_);
    throw ParameterError(identifier, "no such parameter in " + declaration_->identifier +
                                         (known.empty() ? " (it has no parameters)"
                                                        : " (parameters: " + known + ")"));
}

ParameterSet stored_defaults(const ProcessDeclaration& declaration) {
    ParameterSet set(declaration);
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind);
        if (choice != nullptr && !choice->stored_default.empty()) {
            set.set(parameter.identifier, choice->stored_default);
        }
        const auto* flag = std::get_if<BooleanParameter>(&parameter.kind);
        if (flag != nullptr && flag->stored_default) {
            set.set(parameter.identifier, *flag->stored_default);
        }
    }
    return set;
}

const ParameterValue& ParameterSet::value(std::string_view identifier) const {
    return values_[index_of(identifier)];
}

namespace {

template <typename T>
const T& typed_value(const ParameterSet& set, std::string_view identifier, ParameterType type) {
    const ParameterValue& value = set.value(identifier);
    // Choice and text parameters both hold strings: the declared type decides.
    const ParameterType declared = set.declaration().find_parameter(identifier)->type();
    if (declared == type) {
        return std::get<T>(value);
    }
    throw ParameterError(identifier, "the parameter is of type " +
                                         std::string(parameter_type_name(declared)) + ", not " +
                                         std::string(parameter_type_name(type)));
}

} // namespace

bool ParameterSet::boolean(std::string_view identifier) const {
    return typed_value<bool>(*this, identifier, ParameterType::boolean);
}

std::int64_t ParameterSet::integer(std::string_view identifier) const {
    return typed_value<std::int64_t>(*this, identifier, ParameterType::integer);
}

double ParameterSet::real(std::string_view identifier) const {
    return typed_value<double>(*this, identifier, ParameterType::real);
}

const std::string& ParameterSet::choice(std::string_view identifier) const {
    return typed_value<std::string>(*this, identifier, ParameterType::choice);
}

const PointList& ParameterSet::points(std::string_view identifier) const {
    return typed_value<PointList>(*this, identifier, ParameterType::point_list);
}

const std::string& ParameterSet::text(std::string_view identifier) const {
    return typed_value<std::string>(*this, identifier, ParameterType::text);
}

void ParameterSet::set(std::string_view identifier, const ParameterValue& value) {
    const std::size_t index = index_of(identifier);
    if (const FormerChoiceOption* former = former_option(declaration_->parameters[index], value)) {
        set_former_option(index, *former);
        return;
    }
    validate(declaration_->parameters[index], value);
    validate_option_companions(index, value);
    values_[index] = value;
    mark_given(index);
    set_option_companions(index);
}

void ParameterSet::set_from_text(std::string_view identifier, std::string_view text) {
    const std::size_t index = index_of(identifier);
    const ParameterDeclaration& parameter = declaration_->parameters[index];
    ParameterValue value = value_from_text(parameter, text);
    if (const FormerChoiceOption* former = former_option(parameter, value)) {
        set_former_option(index, *former);
        return;
    }
    validate(parameter, value);
    validate_option_companions(index, value);
    values_[index] = std::move(value);
    mark_given(index);
    set_option_companions(index);
}

void ParameterSet::set_former_option(std::size_t index, const FormerChoiceOption& former) {
    // Every value is checked on a copy first, so that the set changes as a whole or not at all.
    std::vector<ParameterValue> values = values_;
    const ParameterValue read_as(former.read_as);
    validate(declaration_->parameters[index], read_as);
    values[index] = read_as;
    std::vector<std::size_t> others;
    for (const auto& [other, value] : former.also_sets) {
        const std::size_t other_index = index_of(other);
        validate(declaration_->parameters[other_index], value);
        values[other_index] = value;
        others.push_back(other_index);
    }
    values_ = std::move(values);
    mark_given(index);
    for (const std::size_t other : others) {
        mark_given(other);
    }
}

void ParameterSet::validate_option_companions(std::size_t index,
                                              const ParameterValue& value) const {
    const auto* choice = std::get_if<ChoiceParameter>(&declaration_->parameters[index].kind);
    if (choice == nullptr || choice->current_options) {
        return;
    }
    const std::string& chosen = std::get<std::string>(value);
    for (const ChoiceOption& option : choice->options) {
        if (option.identifier == chosen) {
            for (const auto& [other, companion] : option.also_sets) {
                validate(declaration_->parameters[index_of(other)], companion);
            }
            return;
        }
    }
}

void ParameterSet::set_option_companions(std::size_t index) {
    const auto* choice = std::get_if<ChoiceParameter>(&declaration_->parameters[index].kind);
    if (choice == nullptr || choice->current_options) {
        return;
    }
    const std::string& chosen = std::get<std::string>(values_[index]);
    for (const ChoiceOption& option : choice->options) {
        if (option.identifier != chosen) {
            continue;
        }
        // A parameter given keeps its value.
        for (const auto& [other, value] : option.also_sets) {
            const std::size_t other_index = index_of(other);
            if (!given_[other_index]) {
                values_[other_index] = value;
            }
        }
        return;
    }
}

void ParameterSet::mark_given(std::size_t index) {
    given_[index] = true;
    const std::string& identifier = declaration_->parameters[index].identifier;
    for (std::size_t k = 0; k < declaration_->parameters.size(); ++k) {
        if (given_[k]) {
            continue;
        }
        const auto* choice = std::get_if<ChoiceParameter>(&declaration_->parameters[k].kind);
        if (choice == nullptr) {
            continue;
        }
        for (const ImpliedOption& implied : choice->implied_by) {
            if (std::find(implied.by.begin(), implied.by.end(), identifier) != implied.by.end()) {
                // Implied, not given: a choice given afterwards still wins.
                const ParameterValue option(implied.option);
                validate(declaration_->parameters[k], option);
                values_[k] = option;
                break;
            }
        }
    }
}

std::string ParameterSet::to_text(std::string_view identifier) const {
    const std::size_t index = index_of(identifier);
    return parameter_value_text(declaration_->parameters[index], values_[index]);
}

std::string parameter_value_text(const ParameterDeclaration& parameter,
                                 const ParameterValue& value) {
    check_value_type(parameter, value);
    return parameter_value_text(value);
}

std::string parameter_value_text(const ParameterValue& value) {
    return std::visit(
        [](const auto& v) -> std::string {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, bool>) {
                return v ? "true" : "false";
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return detail::integer_text(v);
            } else if constexpr (std::is_same_v<T, double>) {
                return detail::shortest_real_text(v);
            } else if constexpr (std::is_same_v<T, std::string>) {
                return v;
            } else {
                std::string text;
                for (const Point& point : v) {
                    text += text.empty() ? "" : "; ";
                    text += detail::shortest_real_text(point.x) + "," +
                            detail::shortest_real_text(point.y);
                }
                return text;
            }
        },
        value);
}

namespace {

bool used_at_depth(const ParameterDeclaration& parameter, const ParameterSet& parameters,
                   std::size_t depth);

/// Whether the condition holds. Each test names a parameter declared before the one it governs,
/// so a chain of tests is never longer than the parameters; depth guards against a declaration
/// that breaks the rule.
bool met_at_depth(const ParameterCondition& condition, const ParameterSet& parameters,
                  std::size_t depth) {
    if (depth > parameters.declaration().parameters.size()) {
        return true;
    }
    const auto holds = [&](const ParameterCondition& other) {
        return met_at_depth(other, parameters, depth + 1);
    };
    if (!std::all_of(condition.all.begin(), condition.all.end(), holds)) {
        return false;
    }
    const ParameterDeclaration* governing =
        parameters.declaration().find_parameter(condition.parameter);
    if (governing == nullptr) {
        throw ParameterError(condition.parameter, "there is no such parameter");
    }
    bool own = false;
    if (governing->type() == ParameterType::boolean) {
        own = parameters.boolean(condition.parameter) == condition.when_on;
    } else {
        const std::string& chosen = parameters.choice(condition.parameter);
        own = std::find(condition.options.begin(), condition.options.end(), chosen) !=
              condition.options.end();
    }
    if (own && used_at_depth(*governing, parameters, depth + 1)) {
        return true;
    }
    return std::any_of(condition.any.begin(), condition.any.end(), holds);
}

bool used_at_depth(const ParameterDeclaration& parameter, const ParameterSet& parameters,
                   std::size_t depth) {
    return !parameter.used_when || met_at_depth(*parameter.used_when, parameters, depth);
}

} // namespace

bool condition_met(const ParameterCondition& condition, const ParameterSet& parameters) {
    return met_at_depth(condition, parameters, 0);
}

bool parameter_used(const ParameterDeclaration& parameter, const ParameterSet& parameters) {
    return used_at_depth(parameter, parameters, 0);
}

bool pointwise_with(const ParameterSet& parameters) {
    const ProcessDeclaration& declaration = parameters.declaration();
    return declaration.pointwise &&
           std::none_of(declaration.measures_image_when.begin(),
                        declaration.measures_image_when.end(),
                        [&](const ParameterCondition& condition) {
                            return condition_met(condition, parameters);
                        }) &&
           !(declaration.measures_image_with && declaration.measures_image_with(parameters));
}

bool keeps_linearity_with(const ParameterSet& parameters) {
    const ProcessDeclaration& declaration = parameters.declaration();
    return declaration.keeps_linearity &&
           !(declaration.changes_linearity_with && declaration.changes_linearity_with(parameters));
}

ReducedPreview reduced_preview_with(const ParameterSet& parameters) {
    const ReducedPreview declared = parameters.declaration().reduced_preview;
    if (declared == ReducedPreview::exact) {
        return pointwise_with(parameters) ? ReducedPreview::exact : ReducedPreview::full;
    }
    if (declared != ReducedPreview::scaled) {
        return ReducedPreview::full;
    }
    const auto& full_with = parameters.declaration().previewed_full_with;
    return full_with && full_with(parameters) ? ReducedPreview::full : ReducedPreview::scaled;
}

ParameterSet reduced_parameters(const ParameterSet& parameters, double factor) {
    ParameterSet result = parameters;
    if (!(factor > 1.0)) {
        return result;
    }
    for (const ParameterDeclaration& parameter : parameters.declaration().parameters) {
        if (parameter.scaling != PixelScaling::length) {
            continue;
        }
        if (const auto* real = std::get_if<RealParameter>(&parameter.kind)) {
            const double value = parameters.real(parameter.identifier) / factor;
            result.set(parameter.identifier, std::clamp(value, real->minimum, real->maximum));
        } else if (const auto* integer = std::get_if<IntegerParameter>(&parameter.kind)) {
            const double value =
                static_cast<double>(parameters.integer(parameter.identifier)) / factor;
            const auto rounded = static_cast<std::int64_t>(
                std::llround(std::clamp(value, static_cast<double>(integer->minimum),
                                        static_cast<double>(integer->maximum))));
            result.set(parameter.identifier, rounded);
        }
    }
    return result;
}

double largest_reduction(const ParameterSet& parameters) {
    // A few units in the last place of the quotient: 1.5 / 0.75 and the like stay whole, a value
    // farther below a whole factor does not reach it.
    constexpr double rounding = 4.0 * std::numeric_limits<double>::epsilon();
    double result = std::numeric_limits<double>::infinity();
    for (const ParameterDeclaration& parameter : parameters.declaration().parameters) {
        if (parameter.scaling != PixelScaling::length || !(parameter.shortest_reduced > 0.0)) {
            continue;
        }
        double value = 0.0;
        if (std::holds_alternative<RealParameter>(parameter.kind)) {
            value = parameters.real(parameter.identifier);
        } else if (std::holds_alternative<IntegerParameter>(parameter.kind)) {
            value = static_cast<double>(parameters.integer(parameter.identifier));
        } else {
            continue;
        }
        result = std::min(result, value / parameter.shortest_reduced * (1.0 + rounding));
    }
    return result;
}

bool operator==(const ParameterSet& a, const ParameterSet& b) {
    return a.declaration_->identifier == b.declaration_->identifier && a.values_ == b.values_;
}

} // namespace starbench
