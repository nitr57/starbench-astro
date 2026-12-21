// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/process_sequence.h"

#include "starbench/document.h"

#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace starbench {

ProcessStep ProcessStep::from_parameters(const ParameterSet& parameters, std::string label) {
    ProcessStep step;
    step.process = parameters.declaration().identifier;
    step.label = std::move(label);
    const auto& declarations = parameters.declaration().parameters;
    const auto values = parameters.values();
    step.parameters.reserve(declarations.size());
    for (std::size_t i = 0; i < declarations.size(); ++i) {
        step.parameters.push_back(ParameterAssignment{declarations[i].identifier, values[i]});
    }
    return step;
}

ParameterSet ProcessStep::parameter_set(const Process& for_process) const {
    if (for_process.declaration().identifier != process) {
        throw ParameterError("the parameters belong to " + process + ", not to " +
                             for_process.declaration().identifier);
    }
    // A step stored before a parameter existed means what it meant then.
    ParameterSet set = for_process.stored_parameters();
    for (const ParameterAssignment& assignment : parameters) {
        set.set(assignment.parameter, assignment.value);
    }
    return set;
}

ProcessSequence process_sequence(std::span<const HistoryStep> steps) {
    ProcessSequence sequence;
    for (const HistoryStep& step : steps) {
        if (step.replayable && step.process) {
            sequence.steps.push_back(*step.process);
        }
    }
    return sequence;
}

} // namespace starbench
