// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/process_declaration.h"

#include <algorithm>
#include <type_traits>
#include <utility>

namespace starbench {

static_assert(std::is_same_v<std::variant_alternative_t<0, ParameterValue>, bool>);
static_assert(std::is_same_v<std::variant_alternative_t<1, ParameterValue>, std::int64_t>);
static_assert(std::is_same_v<std::variant_alternative_t<2, ParameterValue>, double>);
static_assert(std::is_same_v<std::variant_alternative_t<3, ParameterValue>, std::string>);
static_assert(std::is_same_v<std::variant_alternative_t<4, ParameterValue>, PointList>);
static_assert(std::is_same_v<std::variant_alternative_t<0, ParameterKind>, BooleanParameter>);
static_assert(std::is_same_v<std::variant_alternative_t<1, ParameterKind>, IntegerParameter>);
static_assert(std::is_same_v<std::variant_alternative_t<2, ParameterKind>, RealParameter>);
static_assert(std::is_same_v<std::variant_alternative_t<3, ParameterKind>, ChoiceParameter>);
static_assert(std::is_same_v<std::variant_alternative_t<4, ParameterKind>, PointListParameter>);
static_assert(std::is_same_v<std::variant_alternative_t<5, ParameterKind>, TextParameter>);
static_assert(static_cast<std::size_t>(ParameterType::boolean) == 0 &&
              static_cast<std::size_t>(ParameterType::integer) == 1 &&
              static_cast<std::size_t>(ParameterType::real) == 2 &&
              static_cast<std::size_t>(ParameterType::choice) == 3 &&
              static_cast<std::size_t>(ParameterType::point_list) == 4 &&
              static_cast<std::size_t>(ParameterType::text) == 5);

PointList::PointList() noexcept = default;
PointList::PointList(std::initializer_list<Point> points) : points_(points) {}
PointList::PointList(std::vector<Point> points) noexcept : points_(std::move(points)) {}
PointList::PointList(const PointList& other) = default;
PointList::PointList(PointList&& other) noexcept = default;
PointList& PointList::operator=(const PointList& other) = default;
PointList& PointList::operator=(PointList&& other) noexcept = default;
PointList::~PointList() = default;

ParameterType ParameterDeclaration::type() const noexcept {
    return static_cast<ParameterType>(kind.index());
}

ParameterValue ParameterDeclaration::default_value() const {
    return std::visit([](const auto& details) { return ParameterValue(details.default_value); },
                      kind);
}

ParameterDeclaration of_one_image(ParameterDeclaration parameter) {
    parameter.of_image = true;
    return parameter;
}

bool value_of_one_image(const ParameterDeclaration& parameter, const ParameterValue& value) {
    return parameter.of_image || (parameter.of_image_when && parameter.of_image_when(value));
}

const ParameterDeclaration*
ProcessDeclaration::find_parameter(std::string_view parameter_identifier) const {
    const auto found = std::find_if(parameters.begin(), parameters.end(),
                                    [&](const ParameterDeclaration& parameter) {
                                        return parameter.identifier == parameter_identifier;
                                    });
    return found == parameters.end() ? nullptr : &*found;
}

std::vector<ChoiceOption> choice_options(const ChoiceParameter& choice) {
    return choice.current_options ? choice.current_options() : choice.options;
}

bool option_offered(const ChoiceOption& option) noexcept {
    return option.offer != OptionOffer::hidden;
}

std::string_view parameter_type_name(ParameterType type) noexcept {
    switch (type) {
    case ParameterType::boolean:
        return "boolean";
    case ParameterType::integer:
        return "integer";
    case ParameterType::real:
        return "real";
    case ParameterType::choice:
        return "choice";
    case ParameterType::point_list:
        return "point_list";
    case ParameterType::text:
        return "text";
    }
    return "unknown";
}

namespace {

void translate_text(std::string& text, std::string_view process,
                    const DeclarationTranslator& translate) {
    if (!text.empty()) {
        text = translate(process, text);
    }
}

} // namespace

ProcessDeclaration translated_declaration(ProcessDeclaration declaration,
                                          const DeclarationTranslator& translate) {
    const std::string process = declaration.identifier;
    const auto text = [&](std::string& value) { translate_text(value, process, translate); };
    text(declaration.label);
    text(declaration.summary);
    text(declaration.description);
    for (ParameterDeclaration& parameter : declaration.parameters) {
        text(parameter.label);
        text(parameter.help);
        text(parameter.group);
        std::visit(
            [&](auto& kind) {
                using Kind = std::decay_t<decltype(kind)>;
                if constexpr (std::is_same_v<Kind, IntegerParameter> ||
                              std::is_same_v<Kind, RealParameter>) {
                    text(kind.unit);
                } else if constexpr (std::is_same_v<Kind, ChoiceParameter>) {
                    for (ChoiceOption& option : kind.options) {
                        text(option.label);
                        text(option.help);
                        text(option.group);
                    }
                    text(kind.unavailable_help);
                } else if constexpr (std::is_same_v<Kind, TextParameter>) {
                    for (TextReference& entry : kind.reference) {
                        text(entry.group);
                        text(entry.help);
                    }
                }
            },
            parameter.kind);
    }
    for (std::string& group : declaration.folded_groups) {
        text(group);
    }
    return declaration;
}

} // namespace starbench
