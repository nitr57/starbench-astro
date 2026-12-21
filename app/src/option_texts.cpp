// SPDX-License-Identifier: GPL-3.0-or-later

#include "option_texts.h"

#include "file_io.h"

#include <exception>

namespace starbench::app::preprocessing {

void add_option_texts(const ParameterSet& set, std::map<QString, QString>& options) {
    for (const ParameterDeclaration& parameter : set.declaration().parameters) {
        options[to_qstring(parameter.identifier)] = to_qstring(set.to_text(parameter.identifier));
    }
}

QStringList apply_option_texts(const std::map<QString, QString>& options, ParameterSet& set) {
    QStringList refused;
    for (const ParameterDeclaration& parameter : set.declaration().parameters) {
        const auto found = options.find(to_qstring(parameter.identifier));
        if (found == options.end()) {
            continue;
        }
        try {
            set.set_from_text(parameter.identifier, found->second.toStdString());
        } catch (const std::exception& error) {
            refused << QStringLiteral("%1: %2").arg(found->first, to_qstring(error.what()));
        }
    }
    return refused;
}

} // namespace starbench::app::preprocessing
