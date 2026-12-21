// SPDX-License-Identifier: GPL-3.0-or-later

// What saving to integer samples limited (SampleRangeFindings::Kind::stored,
// starbench/sample_range.h), in the program's words and the user's language: for the message of
// File › Save, Save As and Export and for the rows of the windows that write frames.

#pragma once

#include <starbench/sample_range.h>

#include <QString>

namespace starbench::app {

/// The caution of a file whose integer samples limited count: how many samples lay above 1,
/// below 0, were infinite or had no value, with the highest and lowest, that they were limited,
/// and that a floating-point format keeps them. Empty where count is empty.
[[nodiscard]] QString saved_samples_message(const SampleRangeCount& count);

} // namespace starbench::app
