// SPDX-License-Identifier: GPL-3.0-or-later

// Colour profiles in the program. Starbench shows every colour image as sRGB. An image whose ICC
// profile says otherwise (starbench/colour_profile.h) looks wrong, and the program says so, in
// the console and the status line. It converts nothing by itself.
//
// Only an image that is stretched already is offered for conversion with the process Convert to
// sRGB: the tone curve of a profile does not fit linear data. The offer is one message box for
// all images that arrive while it is open (ColourProfileOffer). It is made for images opened as a
// file, not for a project or an image that a workspace brings back, whose user has answered it
// before, and not for an image the assistant opened, which gets the note in its answer.
//
// The name of a profile comes from the file: every text here is plain text.

#pragma once

#include <starbench/colour_profile.h>
#include <starbench/image.h>
#include <starbench/statistics.h>

#include <QObject>
#include <QPointer>
#include <QString>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

class QAbstractButton;
class QMessageBox;

namespace starbench::app {

class ImageSession;
class MainWindow;

/// The colour profile of an image that is not sRGB, and what it means for the image.
struct ForeignProfile {
    enum class Case {
        /// The profile can be converted, and the image is stretched: it is offered.
        stretched,
        /// The profile can be converted, but the image looks linear.
        linear,
        /// The profile can be converted, but the samples are data numbers, which the process
        /// refuses (starbench/data_numbers.h).
        data_numbers,
        /// The profile cannot be converted.
        not_convertible,
    };
    ColourProfile profile;
    Case kind = Case::not_convertible;
};

/// The profile of an image that is not sRGB; nothing for an image without a profile, with sRGB,
/// or with fewer than 3 channels. It reads the bytes of the profile and the statistics that were
/// measured for the display, never the samples: stretched is an image that the automatic display
/// stretch would leave as it is because its median is at the target or above
/// (suggest_display_transfers), not one whose median is 0 or below.
[[nodiscard]] std::optional<ForeignProfile>
foreign_profile(const ImageMetadata& metadata, std::size_t channels,
                std::span<const ChannelStatistics> statistics);
/// The same for the state of a session's document.
[[nodiscard]] std::optional<ForeignProfile> foreign_profile(const ImageSession& session);

/// The note on an image that was opened: that its profile is not sRGB, and what follows.
[[nodiscard]] QString foreign_profile_note(const QString& image, const ForeignProfile& foreign);

/// The warning of an export to a file that says sRGB (ExportResult::foreign_profile): as
/// export_profile_warning of the engine, in the language of the program.
[[nodiscard]] QString export_profile_text(const ColourProfile& profile);

/// The message box that offers to convert the images just opened.
class ColourProfileOffer : public QObject {
    Q_OBJECT

  public:
    /// For the images of window, which must outlive this object.
    explicit ColourProfileOffer(MainWindow& window);

    /// Offers to convert the image: in the box that is open, or in a new one. Its button applies
    /// Convert to sRGB with its defaults to every image named, as a step of the history of each,
    /// whichever image is active by then. An image that was closed is left out, and so is one
    /// that no longer has the profile it was named with.
    void add(ImageSession& session, const ColourProfile& profile);

  private:
    struct Entry {
        QPointer<ImageSession> session;
        /// The profile the image was named with: its bytes and its name.
        std::vector<std::byte> bytes;
        QString profile;
    };

    /// The text for the images that are still open; without one, the box closes.
    void update_text();
    void finished(const QAbstractButton* clicked);

    MainWindow& window_;
    QPointer<QMessageBox> box_;
    QAbstractButton* convert_ = nullptr;
    std::vector<Entry> entries_;
};

} // namespace starbench::app
