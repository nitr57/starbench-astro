// SPDX-License-Identifier: GPL-3.0-or-later

// Words about the history of a document: the description of a step as menus, the log and the
// history panel show it, and where a state is kept.

#pragma once

#include <starbench/document.h>
#include <starbench/history.h>

#include <QString>

#include <cstddef>

namespace starbench::app {

/// The full description, using the source label for MCP and keeping actual layer names.
[[nodiscard]] QString full_step_description(const HistoryStep& step);

/// The description of a step for the user: the engine's description (HistoryStep::description),
/// without the layer while the document has a single layer, where naming it tells nothing. So
/// with one layer "Histogram Stretch on 'Image'" becomes "Histogram Stretch" and "Histogram
/// Stretch on the mask of 'Image'" becomes "Histogram Stretch on the mask"; with more layers, and
/// for steps other than processes, the description stays as it is.
[[nodiscard]] QString step_description(const HistoryStep& step, std::size_t layer_count);

/// The same for the step of a document's history at index.
[[nodiscard]] QString step_description(const Document& document, std::size_t index);

/// The texts of a process step's text parameters (such as an expression) that differ from their
/// defaults, each with its white space collapsed to single spaces, joined by "; "; empty for
/// other steps.
[[nodiscard]] QString step_texts(const HistoryStep& step);

/// The description of the step of a document's history at index with its texts, as the history
/// panel shows it: "Pixel Math: max(0, v - 0.01) * 1.2"; the description alone for a step
/// without texts.
[[nodiscard]] QString step_description_with_texts(const Document& document, std::size_t index);

/// Where a state is kept and what choosing it costs, as a sentence: "In memory: ...".
[[nodiscard]] QString state_location_text(const StateInfo& state);

/// A short word for where a state is kept: "memory", "recomputed", "disk" or "gone".
[[nodiscard]] QString state_location_word(StateLocation location);

} // namespace starbench::app
