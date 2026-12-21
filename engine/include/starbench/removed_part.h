// SPDX-License-Identifier: GPL-3.0-or-later

// What a process took out of an image, as an image of its own: the stars that a star removal
// took away, to lie as a layer above the starless image.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

namespace starbench {

/// How the part taken out goes back onto the image without it.
enum class RemovedPartForm {
    /// By adding: part = before - after. Fits a linear image, where light adds up.
    added,
    /// By screen blending, after + part - after part: part = (before - after) / (1 - after).
    /// Fits a stretched image, where a sum would run past white.
    screened,
};

/// The part a process took out of an image, from the image before and after it, in the form
/// asked for. Sample by sample, with b the sample before and a the sample after:
/// - added: b - a where b > a, otherwise 0, so that a plus the part is b up to rounding wherever
///   the process took something away;
/// - screened: (b - a) / (1 - a) where b > a and a < 1, at most 1, otherwise 0, so that screen
///   blending the part onto a gives b up to rounding wherever b is at most 1.
/// A sample that is NaN before or after gives 0. The result has the size of the images and the
/// metadata of the image after; it does not depend on the number of threads.
///
/// Throws ProcessError if the images do not have the same width, height and number of channels,
/// and ProcessCancelled if the context asks for it.
[[nodiscard]] Image removed_part(const Image& before, const Image& after, RemovedPartForm form,
                                 const ExecutionContext& context = {});

} // namespace starbench
