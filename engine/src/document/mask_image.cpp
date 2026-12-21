// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/mask_image.h>

#include <starbench/layer.h>
#include <starbench/result_metadata.h>

#include <span>
#include <string>
#include <utility>
#include <variant>

namespace starbench {

namespace {

void add_history(Image& image, std::string entry) {
    image.metadata().keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
}

/// The document's header keywords and astrometric solution, for a result of its pixels.
ImageMetadata document_header(const Document& document) {
    const MetadataSource source{&document.metadata(), {}, document.width(), document.height()};
    return result_metadata(std::span(&source, 1), document.width(), document.height()).metadata;
}

} // namespace

Image selection_mask_image(const Document& document, const Process& process,
                           const ParameterSet& parameters, std::string_view name,
                           const ExecutionContext& context) {
    const ProcessDeclaration& declaration = process.declaration();
    if (!declaration.makes_selection) {
        throw ProcessError(declaration.label +
                           ": this process does not make a selection, so it gives no mask image.");
    }
    // Made as the selection is made, on a copy: the weights are those the selection would get.
    Document copy = document.copy_of_current_state();
    copy.select(process, parameters, SelectionCombination::replace, context);
    Image mask = *copy.selection()->image();
    mask.metadata() = document_header(document);
    add_history(mask, "Starbench " + declaration.identifier + ": the selection of " +
                          std::string(name) + " as a mask image");
    std::string values;
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        if (!values.empty()) {
            values += ", ";
        }
        values += parameter.identifier + "=" + parameters.to_text(parameter.identifier);
    }
    if (!values.empty()) {
        add_history(mask, "Starbench " + declaration.identifier + " parameters: " + values);
    }
    return mask;
}

Image selection_image(const Document& document, std::string_view name) {
    const std::optional<Selection>& selection = document.selection();
    if (!selection) {
        throw DocumentError(std::string(name) +
                            " has no selection to give as an image. Make a selection first.");
    }
    Image weights = selection->weights();
    weights.metadata() = document_header(document);
    std::string entry = "Starbench: the selection of " + std::string(name) + " as a mask image";
    if (selection->inverted()) {
        entry += ", inverted";
    }
    if (!selection->enabled()) {
        entry += " (switched off there)";
    }
    add_history(weights, std::move(entry));
    return weights;
}

} // namespace starbench
