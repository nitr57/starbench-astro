// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of masked_stretch for an image of one channel, each distinct sample once. With one
// channel a pixel's protection is its own value, so its result depends on its own sample alone:
// the steps of every distinct bit pattern of the samples are computed once, along the same path
// of the processor as for the whole image (masked_steps_pixels), and every pixel takes the
// result of its pattern. The result is therefore the steps' bit for bit, also for NaN of every
// payload, the infinities, both zeros and values outside 0 to 1, which are patterns like any
// other. It pays where the image has far fewer distinct samples than pixels, as data of 8 or 16
// bits has (at most 256 or 65 536), and the more so the more steps; an image of 32-bit floating
// point may have nearly as many as pixels, and is then computed pixel by pixel.

#pragma once

#include "processes/masked_stretch.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>

namespace starbench::detail {

/// How masked_steps_by_value decided, for tests and measurements.
enum class MaskedTableChoice {
    /// The image has more than one channel, or too few pixels or steps for a table to matter.
    not_tried,
    /// The sample of the pixels showed too few repeated values for the table to pay.
    sample_refused,
    /// The table held the pattern of every pixel.
    taken,
    /// The table was full before it held every pattern; the pixels of the others were computed
    /// one by one.
    taken_with_rest,
};

/// Most distinct samples a table holds (at most a quarter of the pixels as well); the pixels of
/// further patterns are computed one by one.
inline constexpr std::size_t masked_table_largest = std::size_t{1} << 18U;

/// Pixels of the sample that decides whether a table pays: the pixels i * P / masked_table_sample
/// of an image of P pixels, for i from 0, or all pixels of a smaller image.
inline constexpr std::size_t masked_table_sample = std::size_t{1} << 15U;

/// The steps of the chain for every pixel of input, a one-channel image, written to output (of
/// the input's size), with each distinct sample computed once along path (one of
/// masked_steps_paths()), if that pays: a sample of the pixels says which share of them repeat a
/// value, and the table is taken if the steps that share saves outweigh the cost of the table.
/// Returns false, with output unchanged, if the table does not pay or the image has more than one
/// channel; the caller then computes the pixels one by one. The result is that of
/// masked_steps_pixels for all pixels along the same path, bit for bit, whatever the threads of
/// the context. Progress is reported only once the table is taken, so that a caller that computes
/// the pixels instead reports from 0. Throws ProcessCancelled when cancelled.
[[nodiscard]] bool masked_steps_by_value(const MaskedChain& chain, const Image& input,
                                         Image& output, MaskedStepsPath path,
                                         const ExecutionContext& context);

/// For tests: how the last call of masked_steps_by_value on any thread decided.
[[nodiscard]] MaskedTableChoice last_masked_table_choice() noexcept;

} // namespace starbench::detail
