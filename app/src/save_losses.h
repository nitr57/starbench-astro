// SPDX-License-Identifier: GPL-3.0-or-later

// What a save loses, in the program's words and the user's language: the parts of the image its
// format does not hold (starbench/image_io.h, format_losses), and what the file that is replaced
// holds beside its image (held_beside_image) or, for a Starbench project, what this build did not
// read of it (UnreadParts). The engine words the same in English for the command line and Python.

#pragma once

#include <starbench/image_io.h>

#include <QString>
#include <QStringList>

#include <span>

namespace starbench::app {

class ImageSession;

/// One sentence for each kind of loss: what the format does not hold, with the formats that do,
/// then the keywords that are cut, renamed or written without a value.
[[nodiscard]] QStringList format_loss_texts(FileFormat format, std::span<const FormatLoss> losses);

/// Whether the two say the same to the user: the same parts and the same keywords named. How many
/// header keywords are left out does not count, since each step adds a record of its own.
[[nodiscard]] bool same_losses(std::span<const FormatLoss> a, std::span<const FormatLoss> b);

/// The sentence on what a file that was replaced held beside its image; empty for nothing.
[[nodiscard]] QString replaced_contents_text(std::span<const LeftOut> held);

/// What saving the image over the file at the path would take from the file, so that it is asked
/// about first: the parts of the image's own project that were not read (ImageSession::
/// file_unread), and with look_inside, which reads the header of the file, the layers of another
/// project, further images and tables. Empty for a file that is not there or loses nothing of that
/// kind.
[[nodiscard]] QString replacing_text(const ImageSession& session, const QString& file_path,
                                     bool look_inside);

} // namespace starbench::app
