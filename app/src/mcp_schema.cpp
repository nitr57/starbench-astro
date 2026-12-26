// SPDX-License-Identifier: GPL-3.0-or-later

#include "mcp_schema.h"

#include "file_io.h"

#include <QJsonDocument>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

namespace starbench::app {

namespace {

/// The largest integer a JSON number (a double) holds exactly.
constexpr double largest_exact_integer = 9007199254740991.0;

QString scale_name(ControlScale scale) {
    return scale == ControlScale::logarithmic ? QStringLiteral("logarithmic")
                                              : QStringLiteral("linear");
}

QString type_name(const ParameterDeclaration& parameter) {
    return to_qstring(parameter_type_name(parameter.type()));
}

QString curve_name(PointCurve curve) {
    switch (curve) {
    case PointCurve::monotone_cubic:
        return QStringLiteral("monotone_cubic");
    case PointCurve::akima_cubic:
        return QStringLiteral("akima_cubic");
    case PointCurve::natural_cubic:
        return QStringLiteral("natural_cubic");
    case PointCurve::straight:
        break;
    }
    return QStringLiteral("straight");
}

/// "0" or "1.5": a number as the engine writes it.
QString number_text(double value) {
    return to_qstring(parameter_value_text(ParameterValue(value)));
}

/// The examples of a point list or text parameter as JSON values.
QJsonArray example_values(const ParameterDeclaration& parameter) {
    QJsonArray examples;
    if (const auto* points = std::get_if<PointListParameter>(&parameter.kind)) {
        for (const PointList& example : points->examples) {
            examples.append(mcp_parameter_value(ParameterValue(example)));
        }
    } else if (const auto* text = std::get_if<TextParameter>(&parameter.kind)) {
        for (const std::string& example : text->examples) {
            examples.append(to_qstring(example));
        }
    }
    return examples;
}

/// A point list from JSON: an array of [x, y] pairs of numbers; or the message why it is none.
std::variant<PointList, QString> points_from(const QJsonArray& array) {
    std::vector<Point> points;
    for (qsizetype i = 0; i < array.size(); ++i) {
        const QJsonArray pair = array.at(i).toArray();
        if (!array.at(i).isArray() || pair.size() != 2 || !pair.at(0).isDouble() ||
            !pair.at(1).isDouble()) {
            return QStringLiteral("point %1 is not a pair [x, y] of numbers").arg(i + 1);
        }
        points.push_back(Point{pair.at(0).toDouble(), pair.at(1).toDouble()});
    }
    return PointList(std::move(points));
}

/// The help text with the unit, for the description of a schema.
QString parameter_text(const ParameterDeclaration& parameter) {
    QString text = to_qstring(parameter.help);
    const auto add_unit = [&](const std::string& unit) {
        if (!unit.empty()) {
            text += QStringLiteral(" Unit: %1.").arg(to_qstring(unit));
        }
    };
    if (const auto* integer = std::get_if<IntegerParameter>(&parameter.kind)) {
        add_unit(integer->unit);
    } else if (const auto* real = std::get_if<RealParameter>(&parameter.kind)) {
        add_unit(real->unit);
    } else if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
        QStringList options;
        for (const ChoiceOption& option : choice_options(*choice)) {
            if (!option_offered(option)) {
                continue;
            }
            const QString label = option.group.empty()
                                      ? to_qstring(option.label)
                                      : QStringLiteral("%1: %2").arg(to_qstring(option.group),
                                                                     to_qstring(option.label));
            options << QStringLiteral("\"%1\" (%2): %3")
                           .arg(to_qstring(option.identifier), label, to_qstring(option.help));
        }
        text += QStringLiteral(" Options: ") + options.join(QStringLiteral("; "));
    } else if (const auto* points = std::get_if<PointListParameter>(&parameter.kind)) {
        text += QStringLiteral(" Points as an array of [x, y] pairs, %1 to %2 of them, x from %3 "
                               "to %4 and increasing from point to point, y from %5 to %6; also "
                               "accepted as text, such as \"0,0; 0.5,0.6; 1,1\".")
                    .arg(points->minimum_count)
                    .arg(points->maximum_count)
                    .arg(number_text(points->x_minimum), number_text(points->x_maximum),
                         number_text(points->y_minimum), number_text(points->y_maximum));
    } else if (const auto* written = std::get_if<TextParameter>(&parameter.kind)) {
        text += QStringLiteral(" At most %1 bytes of UTF-8.").arg(written->maximum_length);
        if (!written->reference.empty()) {
            text += QStringLiteral(" describe_process lists the names and functions it can use.");
        }
    }
    if (parameter.advanced) {
        text += QStringLiteral(" (Fine tuning: most images need the default.)");
    }
    return text;
}

} // namespace

QJsonValue mcp_number(double value) {
    return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

QJsonValue mcp_parameter_value(const ParameterValue& value) {
    return std::visit(
        [](const auto& held) -> QJsonValue {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<Held, bool>) {
                return held;
            } else if constexpr (std::is_same_v<Held, std::int64_t>) {
                return static_cast<qint64>(held);
            } else if constexpr (std::is_same_v<Held, double>) {
                return mcp_number(held);
            } else if constexpr (std::is_same_v<Held, std::string>) {
                return to_qstring(held);
            } else {
                // A point list as an array of [x, y] pairs.
                QJsonArray points;
                for (const Point& point : held) {
                    points.append(QJsonArray{mcp_number(point.x), mcp_number(point.y)});
                }
                return points;
            }
        },
        value);
}

QJsonObject mcp_parameter_schema(const ParameterDeclaration& parameter) {
    QJsonObject schema{{QStringLiteral("title"), to_qstring(parameter.label)},
                       {QStringLiteral("description"), parameter_text(parameter)},
                       {QStringLiteral("default"), mcp_parameter_value(parameter.default_value())}};
    if (std::holds_alternative<BooleanParameter>(parameter.kind)) {
        schema.insert(QStringLiteral("type"), QStringLiteral("boolean"));
    } else if (const auto* integer = std::get_if<IntegerParameter>(&parameter.kind)) {
        schema.insert(QStringLiteral("type"), QStringLiteral("integer"));
        schema.insert(QStringLiteral("minimum"), static_cast<qint64>(integer->minimum));
        schema.insert(QStringLiteral("maximum"), static_cast<qint64>(integer->maximum));
    } else if (const auto* real = std::get_if<RealParameter>(&parameter.kind)) {
        schema.insert(QStringLiteral("type"), QStringLiteral("number"));
        schema.insert(QStringLiteral("minimum"), mcp_number(real->minimum));
        schema.insert(QStringLiteral("maximum"), mcp_number(real->maximum));
        if (real->minimum_positive > 0.0) {
            schema.insert(
                QStringLiteral("anyOf"),
                QJsonArray{QJsonObject{{QStringLiteral("const"), 0}},
                           QJsonObject{{QStringLiteral("minimum"), real->minimum_positive}}});
        }
    } else if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
        schema.insert(QStringLiteral("type"), QStringLiteral("string"));
        QJsonArray options;
        for (const ChoiceOption& option : choice_options(*choice)) {
            options.append(to_qstring(option.identifier));
        }
        schema.insert(QStringLiteral("enum"), options);
    } else if (const auto* points = std::get_if<PointListParameter>(&parameter.kind)) {
        const QJsonObject x{{QStringLiteral("type"), QStringLiteral("number")},
                            {QStringLiteral("minimum"), mcp_number(points->x_minimum)},
                            {QStringLiteral("maximum"), mcp_number(points->x_maximum)}};
        const QJsonObject y{{QStringLiteral("type"), QStringLiteral("number")},
                            {QStringLiteral("minimum"), mcp_number(points->y_minimum)},
                            {QStringLiteral("maximum"), mcp_number(points->y_maximum)}};
        const QJsonObject pair{{QStringLiteral("type"), QStringLiteral("array")},
                               {QStringLiteral("prefixItems"), QJsonArray{x, y}},
                               {QStringLiteral("items"), false},
                               {QStringLiteral("minItems"), 2},
                               {QStringLiteral("maxItems"), 2}};
        const QJsonObject array{
            {QStringLiteral("type"), QStringLiteral("array")},
            {QStringLiteral("items"), pair},
            {QStringLiteral("minItems"), static_cast<qint64>(points->minimum_count)},
            {QStringLiteral("maxItems"), static_cast<qint64>(points->maximum_count)}};
        const QJsonObject text{
            {QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("description"),
             QStringLiteral("The same points as text: x,y pairs separated by ';'.")}};
        schema.insert(QStringLiteral("anyOf"), QJsonArray{array, text});
        schema.insert(QStringLiteral("examples"), example_values(parameter));
    } else if (const auto* text = std::get_if<TextParameter>(&parameter.kind)) {
        schema.insert(QStringLiteral("type"), QStringLiteral("string"));
        schema.insert(QStringLiteral("maxLength"), static_cast<qint64>(text->maximum_length));
        schema.insert(QStringLiteral("examples"), example_values(parameter));
    }
    return schema;
}

QJsonObject mcp_parameters_schema(const ProcessDeclaration& declaration) {
    QJsonObject properties;
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        properties.insert(to_qstring(parameter.identifier), mcp_parameter_schema(parameter));
    }
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                       {QStringLiteral("properties"), properties},
                       {QStringLiteral("additionalProperties"), false}};
}

QJsonArray mcp_credits(const std::vector<Credit>& credits) {
    QJsonArray list;
    for (const Credit& credit : credits) {
        list.append(QJsonObject{{QStringLiteral("kind"), to_qstring(credit_kind_name(credit.kind))},
                                {QStringLiteral("work"), to_qstring(credit.work)},
                                {QStringLiteral("program"), to_qstring(credit.program)},
                                {QStringLiteral("author"), to_qstring(credit.author)},
                                {QStringLiteral("licence"), to_qstring(credit.licence)},
                                {QStringLiteral("address"), to_qstring(credit.address)},
                                {QStringLiteral("part"), to_qstring(credit.part)},
                                {QStringLiteral("text"), to_qstring(credit_full_text(credit))}});
    }
    return list;
}

QString mcp_credits_text(const std::vector<Credit>& credits) {
    QString text;
    for (const Credit& credit : credits) {
        text += QLatin1Char(' ') + to_qstring(credit_full_text(credit)) + QLatin1Char('.');
    }
    return text;
}

namespace {

/// A condition of use as JSON: {"parameter", "options"} for a choice or {"parameter", "on"} for
/// a boolean, with "all" and "any" where it has them.
QJsonObject condition_json(const ParameterCondition& condition) {
    QJsonObject json{{QStringLiteral("parameter"), to_qstring(condition.parameter)}};
    if (condition.options.empty()) {
        json.insert(QStringLiteral("on"), condition.when_on);
    } else {
        QJsonArray options;
        for (const std::string& option : condition.options) {
            options.append(to_qstring(option));
        }
        json.insert(QStringLiteral("options"), options);
    }
    const auto list = [](const std::vector<ParameterCondition>& conditions) {
        QJsonArray array;
        for (const ParameterCondition& each : conditions) {
            array.append(condition_json(each));
        }
        return array;
    };
    if (!condition.all.empty()) {
        json.insert(QStringLiteral("all"), list(condition.all));
    }
    if (!condition.any.empty()) {
        json.insert(QStringLiteral("any"), list(condition.any));
    }
    return json;
}

/// The options of a choice that are offered.
std::vector<ChoiceOption> offered_options(const ChoiceParameter& choice) {
    std::vector<ChoiceOption> offered;
    for (const ChoiceOption& option : choice_options(choice)) {
        if (option_offered(option)) {
            offered.push_back(option);
        }
    }
    return offered;
}

/// One parameter in the compact description.
QJsonObject compact_parameter(const ParameterDeclaration& parameter) {
    QJsonObject entry{{QStringLiteral("identifier"), to_qstring(parameter.identifier)},
                      {QStringLiteral("label"), to_qstring(parameter.label)},
                      {QStringLiteral("type"), type_name(parameter)},
                      {QStringLiteral("default"), mcp_parameter_value(parameter.default_value())}};
    const auto unit = [&entry](const std::string& text) {
        if (!text.empty()) {
            entry.insert(QStringLiteral("unit"), to_qstring(text));
        }
    };
    if (const auto* integer = std::get_if<IntegerParameter>(&parameter.kind)) {
        entry.insert(QStringLiteral("minimum"), static_cast<qint64>(integer->minimum));
        entry.insert(QStringLiteral("maximum"), static_cast<qint64>(integer->maximum));
        unit(integer->unit);
    } else if (const auto* real = std::get_if<RealParameter>(&parameter.kind)) {
        entry.insert(QStringLiteral("minimum"), mcp_number(real->minimum));
        entry.insert(QStringLiteral("maximum"), mcp_number(real->maximum));
        if (real->minimum_positive > 0.0) {
            entry.insert(QStringLiteral("minimum_positive"), mcp_number(real->minimum_positive));
        }
        unit(real->unit);
    } else if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
        const std::vector<ChoiceOption> options = offered_options(*choice);
        if (static_cast<qsizetype>(options.size()) <= mcp_listed_options) {
            QJsonArray identifiers;
            for (const ChoiceOption& option : options) {
                identifiers.append(to_qstring(option.identifier));
            }
            entry.insert(QStringLiteral("options"), identifiers);
        } else {
            entry.insert(QStringLiteral("options_count"), static_cast<qint64>(options.size()));
        }
    } else if (const auto* points = std::get_if<PointListParameter>(&parameter.kind)) {
        entry.insert(QStringLiteral("minimum_count"), static_cast<qint64>(points->minimum_count));
        entry.insert(QStringLiteral("maximum_count"), static_cast<qint64>(points->maximum_count));
        entry.insert(QStringLiteral("x_range"),
                     QJsonArray{mcp_number(points->x_minimum), mcp_number(points->x_maximum)});
        entry.insert(QStringLiteral("y_range"),
                     QJsonArray{mcp_number(points->y_minimum), mcp_number(points->y_maximum)});
    } else if (const auto* text = std::get_if<TextParameter>(&parameter.kind)) {
        entry.insert(QStringLiteral("maximum_length"), static_cast<qint64>(text->maximum_length));
        if (!text->reference.empty()) {
            entry.insert(QStringLiteral("reference_count"),
                         static_cast<qint64>(text->reference.size()));
        }
    }
    if (parameter.used_when) {
        entry.insert(QStringLiteral("used_when"), condition_json(*parameter.used_when));
    }
    return entry;
}

} // namespace

QJsonObject mcp_process_description(const ProcessDeclaration& declaration, McpDetail detail) {
    if (detail == McpDetail::full) {
        return mcp_process_description(declaration);
    }
    QJsonArray parameters;
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        parameters.append(compact_parameter(parameter));
    }
    return QJsonObject{{QStringLiteral("identifier"), to_qstring(declaration.identifier)},
                       {QStringLiteral("label"), to_qstring(declaration.label)},
                       {QStringLiteral("summary"), to_qstring(declaration.summary)},
                       {QStringLiteral("keeps_size"), declaration.keeps_size},
                       {QStringLiteral("every_layer"), declaration.every_layer},
                       {QStringLiteral("gpu"), declaration.gpu.has_value()},
                       {QStringLiteral("detail"), QStringLiteral("compact")},
                       {QStringLiteral("parameters"), parameters}};
}

std::variant<QJsonObject, QString> mcp_parameter_choices(const ProcessDeclaration& declaration,
                                                         const QString& parameter,
                                                         const QString& filter) {
    const ParameterDeclaration* found = declaration.find_parameter(parameter.toStdString());
    if (found == nullptr) {
        QStringList known;
        for (const ParameterDeclaration& candidate : declaration.parameters) {
            known << to_qstring(candidate.identifier);
        }
        return QStringLiteral("%1 has no parameter \"%2\"; its parameters are: %3.")
            .arg(to_qstring(declaration.identifier), parameter,
                 known.isEmpty() ? QStringLiteral("none") : known.join(QStringLiteral(", ")));
    }
    const auto matches = [&filter](std::initializer_list<QString> texts) {
        return filter.isEmpty() ||
               std::any_of(texts.begin(), texts.end(), [&filter](const QString& text) {
                   return text.contains(filter, Qt::CaseInsensitive);
               });
    };
    QJsonObject result{{QStringLiteral("process"), to_qstring(declaration.identifier)},
                       {QStringLiteral("parameter"), parameter},
                       {QStringLiteral("filter"), filter}};
    if (const auto* choice = std::get_if<ChoiceParameter>(&found->kind)) {
        const std::vector<ChoiceOption> options = offered_options(*choice);
        QJsonArray listed;
        for (const ChoiceOption& option : options) {
            const QString identifier = to_qstring(option.identifier);
            const QString label = to_qstring(option.label);
            const QString help = to_qstring(option.help);
            const QString group = to_qstring(option.group);
            if (!matches({identifier, label, help, group})) {
                continue;
            }
            QJsonObject entry{{QStringLiteral("identifier"), identifier},
                              {QStringLiteral("label"), label},
                              {QStringLiteral("help"), help}};
            if (!group.isEmpty()) {
                entry.insert(QStringLiteral("group"), group);
            }
            listed.append(entry);
        }
        result.insert(QStringLiteral("count"), static_cast<qint64>(options.size()));
        result.insert(QStringLiteral("options"), listed);
        return result;
    }
    if (const auto* text = std::get_if<TextParameter>(&found->kind)) {
        QJsonArray listed;
        for (const TextReference& item : text->reference) {
            const QString group = to_qstring(item.group);
            const QString usage = to_qstring(item.usage);
            const QString help = to_qstring(item.help);
            if (matches({group, usage, help})) {
                listed.append(QJsonObject{{QStringLiteral("group"), group},
                                          {QStringLiteral("usage"), usage},
                                          {QStringLiteral("help"), help}});
            }
        }
        result.insert(QStringLiteral("count"), static_cast<qint64>(text->reference.size()));
        result.insert(QStringLiteral("reference"), listed);
        result.insert(QStringLiteral("examples"), example_values(*found));
        return result;
    }
    return QStringLiteral("%1 of %2 is a %3, which has no choices to list; choices_of takes a "
                          "choice or a text with a reference.")
        .arg(parameter, to_qstring(declaration.identifier), type_name(*found));
}

QJsonObject mcp_process_description(const ProcessDeclaration& declaration) {
    QJsonArray parameters;
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        QJsonObject entry{
            {QStringLiteral("identifier"), to_qstring(parameter.identifier)},
            {QStringLiteral("label"), to_qstring(parameter.label)},
            {QStringLiteral("help"), to_qstring(parameter.help)},
            {QStringLiteral("type"), type_name(parameter)},
            {QStringLiteral("advanced"), parameter.advanced},
            {QStringLiteral("group"), to_qstring(parameter.group)},
            {QStringLiteral("default"), mcp_parameter_value(parameter.default_value())}};
        if (parameter.used_when) {
            entry.insert(QStringLiteral("used_when"), condition_json(*parameter.used_when));
        }
        if (const auto* integer = std::get_if<IntegerParameter>(&parameter.kind)) {
            entry.insert(QStringLiteral("minimum"), static_cast<qint64>(integer->minimum));
            entry.insert(QStringLiteral("maximum"), static_cast<qint64>(integer->maximum));
            entry.insert(QStringLiteral("step"), static_cast<qint64>(integer->step));
            entry.insert(QStringLiteral("scale"), scale_name(integer->scale));
            entry.insert(QStringLiteral("unit"), to_qstring(integer->unit));
        } else if (const auto* real = std::get_if<RealParameter>(&parameter.kind)) {
            entry.insert(QStringLiteral("minimum"), mcp_number(real->minimum));
            entry.insert(QStringLiteral("maximum"), mcp_number(real->maximum));
            if (real->minimum_positive > 0.0) {
                entry.insert(QStringLiteral("minimum_positive"),
                             mcp_number(real->minimum_positive));
            }
            entry.insert(QStringLiteral("step"), mcp_number(real->step));
            entry.insert(QStringLiteral("scale"), scale_name(real->scale));
            entry.insert(QStringLiteral("unit"), to_qstring(real->unit));
            entry.insert(QStringLiteral("decimals"), real->decimals);
        } else if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
            QJsonArray options;
            for (const ChoiceOption& option : choice_options(*choice)) {
                if (!option_offered(option)) {
                    continue;
                }
                QJsonObject entry_option{
                    {QStringLiteral("identifier"), to_qstring(option.identifier)},
                    {QStringLiteral("label"), to_qstring(option.label)},
                    {QStringLiteral("help"), to_qstring(option.help)}};
                if (!option.group.empty()) {
                    entry_option.insert(QStringLiteral("group"), to_qstring(option.group));
                }
                if (option.offer == OptionOffer::on_request) {
                    entry_option.insert(QStringLiteral("unusual"), true);
                }
                options.append(entry_option);
            }
            entry.insert(QStringLiteral("options"), options);
        } else if (const auto* points = std::get_if<PointListParameter>(&parameter.kind)) {
            entry.insert(QStringLiteral("minimum_count"),
                         static_cast<qint64>(points->minimum_count));
            entry.insert(QStringLiteral("maximum_count"),
                         static_cast<qint64>(points->maximum_count));
            entry.insert(QStringLiteral("x_minimum"), mcp_number(points->x_minimum));
            entry.insert(QStringLiteral("x_maximum"), mcp_number(points->x_maximum));
            entry.insert(QStringLiteral("y_minimum"), mcp_number(points->y_minimum));
            entry.insert(QStringLiteral("y_maximum"), mcp_number(points->y_maximum));
            entry.insert(QStringLiteral("decimals"), points->decimals);
            entry.insert(QStringLiteral("curve"), curve_name(points->curve));
            if (points->curve_choice) {
                // The choice parameter that chooses the curve, and the curve of each option.
                QJsonObject curves;
                for (const auto& [option, curve] : points->curve_choice->curves) {
                    curves.insert(to_qstring(option), curve_name(curve));
                }
                entry.insert(QStringLiteral("curve_choice"),
                             QJsonObject{{QStringLiteral("parameter"),
                                          to_qstring(points->curve_choice->parameter)},
                                         {QStringLiteral("curves"), curves}});
            }
            if (points->stage) {
                // One of several curves applied one after another: its place in that order.
                entry.insert(QStringLiteral("stage"), *points->stage);
            }
            entry.insert(QStringLiteral("examples"), example_values(parameter));
        } else if (const auto* text = std::get_if<TextParameter>(&parameter.kind)) {
            entry.insert(QStringLiteral("maximum_length"),
                         static_cast<qint64>(text->maximum_length));
            entry.insert(QStringLiteral("examples"), example_values(parameter));
            QJsonArray reference;
            for (const TextReference& item : text->reference) {
                reference.append(QJsonObject{{QStringLiteral("group"), to_qstring(item.group)},
                                             {QStringLiteral("usage"), to_qstring(item.usage)},
                                             {QStringLiteral("help"), to_qstring(item.help)}});
            }
            entry.insert(QStringLiteral("reference"), reference);
        }
        parameters.append(entry);
    }
    QJsonValue gpu(QJsonValue::Null);
    if (declaration.gpu) {
        gpu = QJsonObject{{QStringLiteral("tolerance"), mcp_number(declaration.gpu->tolerance)}};
    }
    return QJsonObject{{QStringLiteral("identifier"), to_qstring(declaration.identifier)},
                       {QStringLiteral("label"), to_qstring(declaration.label)},
                       {QStringLiteral("summary"), to_qstring(declaration.summary)},
                       {QStringLiteral("description"), to_qstring(declaration.description)},
                       {QStringLiteral("credits"), mcp_credits(declaration.credits)},
                       {QStringLiteral("keeps_size"), declaration.keeps_size},
                       {QStringLiteral("every_layer"), declaration.every_layer},
                       {QStringLiteral("gpu"), gpu},
                       {QStringLiteral("parameters"), parameters},
                       {QStringLiteral("parameters_schema"), mcp_parameters_schema(declaration)}};
}

namespace {

/// Sets the values of object on parameters; the message of the first that does not fit, if any.
std::optional<QString> set_values(ParameterSet& parameters, const ProcessDeclaration& declaration,
                                  const QJsonObject& object) {
    for (auto entry = object.begin(); entry != object.end(); ++entry) {
        const std::string identifier = entry.key().toStdString();
        const ParameterDeclaration* parameter = declaration.find_parameter(identifier);
        if (parameter == nullptr) {
            QStringList known;
            for (const ParameterDeclaration& candidate : declaration.parameters) {
                known << to_qstring(candidate.identifier);
            }
            return QStringLiteral("%1 has no parameter \"%2\"; its parameters are: %3.")
                .arg(to_qstring(declaration.identifier), entry.key(),
                     known.isEmpty() ? QStringLiteral("none") : known.join(QStringLiteral(", ")));
        }
        const QJsonValue value = entry.value();
        const QString type = type_name(*parameter);
        const auto wrong_type = [&] {
            return QStringLiteral("%1: %2 is not a %3 value.")
                .arg(entry.key(),
                     QString::fromUtf8(QJsonDocument(QJsonArray{value})
                                           .toJson(QJsonDocument::Compact)
                                           .mid(1)
                                           .chopped(1)),
                     type);
        };
        try {
            switch (parameter->type()) {
            case ParameterType::boolean:
                if (!value.isBool()) {
                    return wrong_type();
                }
                parameters.set(identifier, value.toBool());
                break;
            case ParameterType::integer: {
                const double number = value.toDouble();
                if (!value.isDouble() || !std::isfinite(number) || std::floor(number) != number ||
                    std::abs(number) > largest_exact_integer) {
                    return wrong_type();
                }
                parameters.set(identifier, static_cast<std::int64_t>(number));
                break;
            }
            case ParameterType::real:
                if (!value.isDouble()) {
                    return wrong_type();
                }
                parameters.set(identifier, value.toDouble());
                break;
            case ParameterType::choice:
                if (!value.isString()) {
                    return wrong_type();
                }
                parameters.set(identifier, value.toString().toStdString());
                break;
            case ParameterType::point_list:
                if (value.isArray()) {
                    auto points = points_from(value.toArray());
                    if (const auto* problem = std::get_if<QString>(&points)) {
                        return QStringLiteral("%1: %2.").arg(entry.key(), *problem);
                    }
                    parameters.set(identifier, std::get<PointList>(std::move(points)));
                    break;
                }
                // Also the text the command line takes.
                if (!value.isString()) {
                    return wrong_type();
                }
                parameters.set_from_text(identifier, value.toString().toStdString());
                break;
            case ParameterType::text:
                if (!value.isString()) {
                    return wrong_type();
                }
                parameters.set_from_text(identifier, value.toString().toStdString());
                break;
            }
        } catch (const ParameterError& error) {
            return to_qstring(error.what());
        }
    }
    return std::nullopt;
}

} // namespace

std::variant<ParameterSet, QString> mcp_parameters_from(const Process& process,
                                                        const QJsonValue& values) {
    ParameterSet parameters = process.default_parameters();
    if (values.isUndefined()) {
        if (const auto problem = process.check(parameters)) {
            return to_qstring(*problem);
        }
        return parameters;
    }
    if (!values.isObject()) {
        return QStringLiteral("parameters must be an object of values by parameter identifier.");
    }
    if (auto problem = set_values(parameters, process.declaration(), values.toObject())) {
        return std::move(*problem);
    }
    try {
        // A problem at a place in a text names the parameter, as the problems of single values
        // do.
        if (const auto problem = process.check_problem(parameters)) {
            QString message = to_qstring(problem->message);
            if (problem->position) {
                const QString name = to_qstring(problem->position->parameter);
                if (!message.contains(name)) {
                    message = name + QStringLiteral(": ") + message;
                }
            }
            return message;
        }
    } catch (const ParameterError& error) {
        return to_qstring(error.what());
    }
    return parameters;
}

std::variant<ParameterSet, QString> mcp_parameters_from(const ProcessDeclaration& declaration,
                                                        const QJsonObject& values) {
    ParameterSet parameters(declaration);
    if (auto problem = set_values(parameters, declaration, values)) {
        return std::move(*problem);
    }
    return parameters;
}

QJsonObject mcp_parameter_values(const ParameterSet& parameters) {
    QJsonObject values;
    const auto& declarations = parameters.declaration().parameters;
    for (std::size_t i = 0; i < declarations.size(); ++i) {
        values.insert(to_qstring(declarations[i].identifier),
                      mcp_parameter_value(parameters.values()[i]));
    }
    return values;
}

QJsonArray mcp_statistics(std::span<const ChannelStatistics> statistics,
                          const StatisticsSet& computed) {
    QJsonArray channels;
    for (std::size_t c = 0; c < statistics.size(); ++c) {
        const ChannelStatistics& channel = statistics[c];
        QJsonObject entry{
            {QStringLiteral("channel"), static_cast<qint64>(c)},
            {QStringLiteral("finite_count"), static_cast<qint64>(channel.finite_count)},
            {QStringLiteral("non_finite_count"), static_cast<qint64>(channel.non_finite_count)},
            {QStringLiteral("minimum"), mcp_number(channel.minimum)},
            {QStringLiteral("maximum"), mcp_number(channel.maximum)},
            {QStringLiteral("mean"), mcp_number(channel.mean)},
            {QStringLiteral("standard_deviation"), mcp_number(channel.standard_deviation)},
            {QStringLiteral("median"), mcp_number(channel.median)},
            {QStringLiteral("mad"), mcp_number(channel.mad)},
            {QStringLiteral("noise_sigma"), mcp_number(channel.mad * mad_to_standard_deviation)},
            {QStringLiteral("count"), static_cast<qint64>(channel.count)},
            {QStringLiteral("out_of_range_count"), static_cast<qint64>(channel.out_of_range_count)},
            {QStringLiteral("minimum_count"), static_cast<qint64>(channel.minimum_count)},
            {QStringLiteral("maximum_count"), static_cast<qint64>(channel.maximum_count)},
            {QStringLiteral("variance"), mcp_number(channel.variance)},
        };
        if (computed.average_deviation) {
            entry.insert(QStringLiteral("average_deviation"),
                         mcp_number(channel.average_deviation));
        }
        if (computed.biweight_midvariance) {
            entry.insert(QStringLiteral("biweight_midvariance"),
                         mcp_number(channel.biweight_midvariance));
        }
        if (computed.noise) {
            entry.insert(QStringLiteral("noise"), mcp_number(channel.noise));
        }
        if (computed.extreme_positions) {
            const auto position = [](const std::optional<PixelIndex>& index) -> QJsonValue {
                if (!index) {
                    return QJsonValue::Null;
                }
                return QJsonArray{static_cast<qint64>(index->x), static_cast<qint64>(index->y)};
            };
            entry.insert(QStringLiteral("minimum_position"), position(channel.minimum_position));
            entry.insert(QStringLiteral("maximum_position"), position(channel.maximum_position));
        }
        channels.append(entry);
    }
    return channels;
}

} // namespace starbench::app
