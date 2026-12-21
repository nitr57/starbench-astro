// SPDX-License-Identifier: GPL-3.0-or-later

#include "external_tool_settings.h"

#include "file_io.h"

#include <starbench/blind_solver.h>
#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>

#include <QCoreApplication>

#include <QSettings>

#include <cmath>
#include <memory>
#include <string>

namespace starbench::app {

namespace {

QString program_key(const QString& tool) {
    return QStringLiteral("external_tools/") + tool + QStringLiteral("/program");
}

const QString time_limit_key = QStringLiteral("external_tools/time_limit");
const QString skyshot_index_key = QStringLiteral("external_tools/skyshot/index");

} // namespace

ExternalToolChoice stored_external_tools(const QSettings& store) {
    ExternalToolChoice choice;
    for (const ExternalToolDescription& tool : external_tools()) {
        const QString identifier = to_qstring(tool.identifier);
        const QString program = store.value(program_key(identifier)).toString();
        if (!program.isEmpty()) {
            choice.programs.insert(identifier, program);
        }
    }
    choice.skyshot_index = store.value(skyshot_index_key).toString();
    bool valid = false;
    const double limit = store.value(time_limit_key).toDouble(&valid);
    choice.time_limit =
        valid && std::isfinite(limit) && limit >= 0.0 ? limit : default_external_time_limit;
    return choice;
}

void store_external_tools(QSettings& store, const ExternalToolChoice& choice) {
    for (const ExternalToolDescription& tool : external_tools()) {
        const QString identifier = to_qstring(tool.identifier);
        const QString program = choice.programs.value(identifier).trimmed();
        if (program.isEmpty()) {
            store.remove(program_key(identifier));
        } else {
            store.setValue(program_key(identifier), program);
        }
    }
    if (choice.skyshot_index.trimmed().isEmpty()) {
        store.remove(skyshot_index_key);
    } else {
        store.setValue(skyshot_index_key, choice.skyshot_index.trimmed());
    }
    store.setValue(time_limit_key, choice.time_limit);
}

void apply_external_tools(const ExternalToolChoice& choice) {
    for (const ExternalToolDescription& tool : external_tools()) {
        const QString program = choice.programs.value(to_qstring(tool.identifier)).trimmed();
        set_external_tool_path(tool.identifier, to_path(program));
    }
    set_skyshot_index(to_path(choice.skyshot_index.trimmed()));
    set_external_time_limit(std::isfinite(choice.time_limit) && choice.time_limit >= 0.0
                                ? choice.time_limit
                                : default_external_time_limit);
}

std::string licence_advice() {
    return QCoreApplication::translate("starbench::app::ExternalToolsPanel",
                                       "Apply in the process window shows it for you to accept, "
                                       "as Review Agreement in Edit › Settings › External Tools "
                                       "does.")
        .toStdString();
}

void use_licence_acceptance_file(const std::filesystem::path& file) {
    set_licence_acceptance(
        {.store = file.empty() ? nullptr : std::make_shared<FileLicenceAcceptanceStore>(file),
         .how_to_accept = licence_advice()});
}

} // namespace starbench::app
