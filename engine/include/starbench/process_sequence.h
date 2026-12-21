// SPDX-License-Identifier: GPL-3.0-or-later

// Sequences of process steps, for replay: taken from the history of one document and applied to
// another (Document::replay in document.h).
//
// A sequence is plain data: process identifiers, labels and parameter values, and for steps that
// made or changed the selection what they did with it, nothing that refers to a document, a layer
// or an object in memory. Everything in it can be written to a file and
// read back exactly (parameter values through ParameterSet::to_text and set_from_text).

#pragma once

#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The value of one parameter, by the parameter's identifier.
struct ParameterAssignment {
    std::string parameter;
    ParameterValue value;

    friend bool operator==(const ParameterAssignment&, const ParameterAssignment&) = default;
};

/// What a step did with the model its process fits to the image (Process::fitted_model, the
/// background of Gradient Removal) besides the correction; see Document::apply_keeping_model.
enum class ModelKept {
    /// Nothing: the step corrected the target.
    none,
    /// The step corrected the target and gave the model as an image of its own, which the
    /// caller keeps; a replay corrects the target only, since a document has no other image.
    separate_image,
    /// The target stayed as it was; a new pixel layer above it holds the correction layer with
    /// the blend mode that turns the composite into the corrected image.
    layer,
};

/// One process step: which process, with which parameters.
struct ProcessStep {
    /// Identifier of the process (ProcessDeclaration::identifier).
    std::string process;

    /// Text that describes the step to the user, such as "Histogram Stretch on 'Image'". Not used
    /// when the step is applied.
    std::string label;

    /// Parameter values. When the step is applied, parameters that are not listed keep the
    /// values a stored set stands for without them (stored_defaults): their defaults, but for a
    /// choice whose default changed the option it had before (ChoiceParameter::stored_default).
    std::vector<ParameterAssignment> parameters;

    /// For a step that made the selection from the result of the process on the image
    /// (Document::select; the process makes a selection): how the result was combined with the
    /// selection. Empty for every other step.
    std::optional<SelectionCombination> selection_combination;

    /// Whether the process acted on the weights of the selection rather than on the image
    /// (Document::apply_to_selection, such as feathering the selection).
    bool on_selection = false;

    /// For a step of a process that fits a model: what it did with the model
    /// (Document::apply_keeping_model). A replay lays the correction as a layer again where it
    /// is ModelKept::layer.
    ModelKept kept_model = ModelKept::none;

    /// Whether the process acted on the pixels of every pixel layer at once
    /// (Document::apply_to_all_layers). A replay applies it to every pixel layer again.
    bool all_layers = false;

    /// A step with every value of a parameter set, in the order of the declaration.
    [[nodiscard]] static ProcessStep from_parameters(const ParameterSet& parameters,
                                                     std::string label);

    /// The parameter set for the process: its stored defaults with the listed values set. Throws
    /// ParameterError if the process's identifier is not this step's process, a parameter does
    /// not exist or a value is not allowed (ParameterSet::set). Conditions that involve several
    /// parameters are not checked here (Process::check).
    [[nodiscard]] ParameterSet parameter_set(const Process& for_process) const;

    friend bool operator==(const ProcessStep&, const ProcessStep&) = default;
};

/// Process steps to be applied one after the other.
struct ProcessSequence {
    std::vector<ProcessStep> steps;

    friend bool operator==(const ProcessSequence&, const ProcessSequence&) = default;
};

/// Finds the process for an identifier, or returns nullptr. An empty function stands for
/// find_process, which searches the process list.
using ProcessResolver = std::function<const Process*(std::string_view identifier)>;

} // namespace starbench
