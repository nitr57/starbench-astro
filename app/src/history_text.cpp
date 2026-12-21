// SPDX-License-Identifier: GPL-3.0-or-later

#include "history_text.h"

#include "file_io.h"
#include "source_texts.h"

#include <starbench/process.h>

#include <QCoreApplication>
#include <QStringList>

#include <string>

namespace starbench::app {

namespace {

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::HistoryText)
};

} // namespace

QString full_step_description(const HistoryStep& step) {
    QString text = to_qstring(step.description);
    if (!SourceTexts::active() || !step.process) {
        return text;
    }
    const Process* process = find_process(step.process->process);
    if (process == nullptr) {
        return text;
    }
    // A process description starts with the label, or introduces it with the selection
    // operation. A later occurrence can be a layer name or part of the user's expression.
    const QString label = to_qstring(process->declaration().label);
    const auto at = text.indexOf(label);
    if (at == 0 || (at > 0 && step.kind == StepKind::select_by_process)) {
        text.replace(at, label.size(), to_qstring(process->source_declaration().label));
    }
    return text;
}

QString step_description(const HistoryStep& step, std::size_t layer_count) {
    const QString description = full_step_description(step);
    if (layer_count != 1 || step.kind != StepKind::process || !step.process || !step.target) {
        return description;
    }
    const Process* process = find_process(step.process->process);
    if (process == nullptr) {
        return description;
    }
    // The engine writes "<label> on '<layer>'" and "<label> on the mask of '<layer>'".
    const std::string& label = process->declaration().label;
    const QString shown =
        to_qstring(SourceTexts::active() ? process->source_declaration().label : label);
    const std::string& engine = step.description;
    const auto names_layer = [&](const std::string& start) {
        return engine.size() > start.size() + 1 && engine.starts_with(start) &&
               engine.ends_with('\'');
    };
    if (step.target->part == TargetPart::pixels && names_layer(label + " on '")) {
        return shown;
    }
    if (step.target->part == TargetPart::mask && names_layer(label + " on the mask of '")) {
        return Texts::tr("%1 on the mask").arg(shown);
    }
    return description;
}

QString step_description(const Document& document, std::size_t index) {
    return step_description(document.history()[index], document.layer_count());
}

QString step_texts(const HistoryStep& step) {
    if (step.kind != StepKind::process || !step.process) {
        return {};
    }
    const Process* process = find_process(step.process->process);
    if (process == nullptr) {
        return {};
    }
    QStringList texts;
    for (const ParameterAssignment& assignment : step.process->parameters) {
        const ParameterDeclaration* parameter =
            process->declaration().find_parameter(assignment.parameter);
        if (parameter == nullptr || parameter->type() != ParameterType::text) {
            continue;
        }
        const auto* text = std::get_if<std::string>(&assignment.value);
        if (text != nullptr && ParameterValue(*text) != parameter->default_value()) {
            texts << to_qstring(*text).simplified();
        }
    }
    return texts.join(QStringLiteral("; "));
}

QString step_description_with_texts(const Document& document, std::size_t index) {
    const QString description = step_description(document, index);
    const QString texts = step_texts(document.history()[index]);
    return texts.isEmpty() ? description : description + QStringLiteral(": ") + texts;
}

QString state_location_text(const StateInfo& state) {
    switch (state.location) {
    case StateLocation::memory:
        return Texts::tr("In memory: choosing it is immediate.");
    case StateLocation::recomputed:
        // The time of the steps when they ran; reading, checking and rendering come on top.
        if (state.disk_bytes > 0) {
            return Texts::tr(
                       "Recomputed when chosen from an image on disk (%1 MB), by running again "
                       "steps that took %2 s when they ran.")
                .arg(static_cast<double>(state.disk_bytes) / 1e6, 0, 'f', 0)
                .arg(state.recompute_seconds, 0, 'f', 1);
        }
        return Texts::tr(
                   "Recomputed when chosen, by running again steps that took %1 s when they ran.")
            .arg(state.recompute_seconds, 0, 'f', 1);
    case StateLocation::disk:
        return Texts::tr("On disk: choosing it reads %1 MB back.")
            .arg(static_cast<double>(state.disk_bytes) / 1e6, 0, 'f', 0);
    case StateLocation::unavailable:
        break;
    }
    return Texts::tr(
        "No longer available: the history dropped it to stay within its memory budget, "
        "and could neither recompute it nor keep it in its folder.");
}

QString state_location_word(StateLocation location) {
    switch (location) {
    case StateLocation::memory:
        return Texts::tr("memory");
    case StateLocation::recomputed:
        return Texts::tr("recomputed");
    case StateLocation::disk:
        return Texts::tr("disk");
    case StateLocation::unavailable:
        break;
    }
    return Texts::tr("gone");
}

} // namespace starbench::app
