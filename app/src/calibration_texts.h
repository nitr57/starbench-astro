// SPDX-License-Identifier: GPL-3.0-or-later

// The remarks and failures of a calibration (calibrate_frames, starbench/calibration.h) in the
// calibration window's words and the user's language. The engine writes its messages in English,
// from forms it publishes (calibration_message_forms): a fixed text with numbered values. Each
// form has a text of the window's here, under the context "starbench::app::CalibrationMessages",
// for lupdate: the reason first, then the values, without the path of the light, which the row
// above names; values that are paths become file names, and sizes "32 × 24". A message of no
// known form (a file that cannot be read, say) is shown as the engine wrote it, without the
// light's path in front. The MCP tool keeps the engine's English.

#pragma once

#include <QString>

#include <string>
#include <string_view>

namespace starbench::app::calibration {

/// The message in the window's words. subject is the light's path as the engine put it in front
/// of the message ("<path>: ..." or "<path> is ..."), or empty for a message about the masters.
[[nodiscard]] QString message_text(const std::string& message, const std::string& subject = {});

/// Whether the window has a text for the form (for the test that every form has one).
[[nodiscard]] bool has_message_text(std::string_view form);

/// The number of forms the window has texts for.
[[nodiscard]] std::size_t message_text_count();

} // namespace starbench::app::calibration
