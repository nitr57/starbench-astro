// SPDX-License-Identifier: GPL-3.0-or-later

// Mask images: a selection as a grey image of its own, white where it selects and black where it
// protects, to be worked on as any image (blurred, curved, painted, combined with Pixel Math) and
// then attached again, as a layer's mask (Document::set_layer_mask with grey_weights) or as the
// selection (Document::set_selection). Neither function changes the document.
//
// - selection_mask_image: the selection a process that makes one (star_selection,
//   brightness_selection) would make in the document, as Document::select makes it with
//   SelectionCombination::replace, bit for bit.
// - selection_image: the selection the document has, whatever made it (a process, a shape, the
//   lasso, feathered, grown, combined), as its weights (Selection::weights).
//
// The image has the document's width and height, one channel and samples from 0 to 1. Its header
// is the document's (header keywords and astrometric solution, as result_metadata gives them for
// a result of the same pixels: the mask lies on the same sky), followed by HISTORY entries that
// say what it was made from: the process and its parameters, or the selection.

#pragma once

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <string_view>

namespace starbench {

/// The selection the process would make in the document with the parameters, as a grey image
/// (see the top of this file): the weights Document::select with SelectionCombination::replace
/// gives the document's selection, bit for bit, computed on a copy of its current state; the
/// document and its selection stay as they are. name is the image's name for the HISTORY entries.
/// Throws ProcessError for a process that makes no selection or parameters it refuses, and what
/// Document::select throws (ProcessCancelled among them).
[[nodiscard]] Image selection_mask_image(const Document& document, const Process& process,
                                         const ParameterSet& parameters, std::string_view name,
                                         const ExecutionContext& context = {});

/// The document's selection as a grey image (see the top of this file): its weights
/// (Selection::weights), so an inverted selection gives 1 minus its samples, rounded to 32-bit
/// floating point, and a selection switched off gives its weights as well. name is the image's
/// name for the HISTORY entry. Throws DocumentError when the document has no selection.
[[nodiscard]] Image selection_image(const Document& document, std::string_view name);

} // namespace starbench
