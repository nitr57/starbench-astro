// SPDX-License-Identifier: GPL-3.0-or-later

#include "parameter_memory.h"

#include <starbench/process_declaration.h>

#include <QSettings>
#include <QString>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace starbench::app {

namespace {

constexpr std::array<std::string_view, 1> kept_processes{"annotate"};

/// The values of a process stand under "process_parameters/<process identifier>", each under the
/// identifier of its parameter in the engine's text form (ParameterSet::to_text).
QString group_of(const Process& process) {
    return QStringLiteral("process_parameters/") +
           QString::fromStdString(process.declaration().identifier);
}

QString key_of(const Process& process, const ParameterDeclaration& parameter) {
    return group_of(process) + QLatin1Char('/') + QString::fromStdString(parameter.identifier);
}

} // namespace

ParameterMemory::ParameterMemory(QSettings& store) : store_(store) {}

bool ParameterMemory::keeps(const Process& process) {
    return std::find(kept_processes.begin(), kept_processes.end(),
                     process.declaration().identifier) != kept_processes.end();
}

ParameterSet ParameterMemory::settings(const Process& process) const {
    ParameterSet parameters = process.default_parameters();
    if (!keeps(process)) {
        return parameters;
    }
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        const QString key = key_of(process, parameter);
        if (!store_.contains(key)) {
            continue;
        }
        try {
            parameters.set_from_text(parameter.identifier,
                                     store_.value(key).toString().toStdString());
        } catch (const ParameterError&) {
            // Of another version, or edited by hand: this one starts with its default.
            continue;
        }
    }
    return process.check(parameters) ? process.default_parameters() : parameters;
}

void ParameterMemory::remember(const Process& process, const ParameterSet& parameters) {
    if (!keeps(process) || process.check(parameters)) {
        return;
    }
    const ParameterSet defaults = process.default_parameters();
    ParameterSet kept = defaults;
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        const ParameterValue& value = parameters.value(parameter.identifier);
        if (!value_of_one_image(parameter, value)) {
            kept.set(parameter.identifier, value);
        }
    }
    store_.remove(group_of(process));
    if (kept == defaults) {
        return;
    }
    // All of them, also those at their defaults: a style read back alone would switch on what it
    // is meant with (ChoiceOption::also_sets), which the user may have switched off.
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        if (!value_of_one_image(parameter, parameters.value(parameter.identifier))) {
            store_.setValue(key_of(process, parameter),
                            QString::fromStdString(kept.to_text(parameter.identifier)));
        }
    }
}

} // namespace starbench::app
