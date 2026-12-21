// SPDX-License-Identifier: GPL-3.0-or-later

// The display stretch of image windows: which transfer the view applies to what it shows.
//
// Rule. The display stretch is a switch of each image window that the user sets (View > Display
// Stretch, or a click on its cell in the window's bar); of what happens to the image, only a
// stretch applied to it changes the switch (below, "Stretches"). Off, the samples are shown as
// they are, clipped to 0..1. On, the state shown is brightened for the screen by the transfer
// that starbench/display.h suggests from its statistics (suggest_display_transfers, the rule of
// auto_stretch), whatever the history holds. That rule gives the identity for a background
// already at or above its target: the switch stays on and the picture is the samples as they
// are. A new window starts with the switch off; a copy of an image takes the switch of its
// source's window.
//
// Stretches. A stretch (ProcessDeclaration::stretches: Histogram Stretch, Auto Stretch and the
// other processes of the group Stretch) takes the image to the tones it is meant to be seen
// with, and the display stretch on top of it would brighten it a second time: by the rule where
// the stretch left the background below the rule's target, and always where it is set by hand.
// So a stretch applied to the pixels of the image switches the display stretch off if it is on,
// whoever applied it (a process window, an icon, Apply to the Image of the window Display
// Stretch, a script, the MCP server), and the message of the step says so. The switch-off
// belongs to that step: while the user leaves the switch alone, undoing the stretch (or going to
// any state of the history before it) switches the display stretch on again, since that state is
// the one the user looked at with it, and redoing it off again. Once the user sets the switch it
// is theirs alone again, and it is so too once a new step has replaced the stretch in the
// history. A stretch applied while the switch is off changes nothing, and neither does a stretch
// of a mask or of the selection, nor an adjustment layer of a stretch, whose effect comes and
// goes with the layer's visibility. The session keeps which step it was
// (ImageSession::set_display_stretch_switch); the choice of how the display stretch brightens
// stays as it is throughout.
//
// Automatic or set by hand. Beside the switch, each window has a choice of how it brightens
// (DisplayStretchChoice, set in the window Display Stretch, display_stretch_window.h): automatic,
// by the rule above with its settings (the background's target, the black point's distance below
// it, the channels together or each by itself; the defaults are those of the rule), so that the
// transfers follow the image as it changes; or set by hand, black point, midtone and white point
// for all channels together or for red, green and blue each, which stay as they are set whatever
// the image becomes, after a step and an undo alike. The choice is kept while the switch is off
// and comes back with it, and it is no part of the history either. A window whose choice was
// never changed brightens as before, transfer for transfer.
//
// Previews. A preview is shown with the display stretch of the document's state, the state the
// preview starts from, not with one measured on the preview's result: the same transfers as the
// image before the step, so that what the preview shows differs from the image exactly by what
// the step does, and moving a slider shows its effect instead of being evened out by a display
// stretch that follows it. After Apply the transfer is measured on the new state. A preview
// whose result shows another number of channels than the document (display_channel_count) has
// its own statistics, since the document's transfers do not fit it. Transfers set by hand are
// the same for every state anyway. The preview of a stretch applied to the image is the
// exception (ImageSession::Shown::stretch_preview): its result is shown as it is, without any
// transfer, while the switch stays on (DisplayStretch::aside), because that is the picture the
// step leaves; a preview brightened by the display stretch would show a picture that Apply
// never gives. While its first result is still computing, the image stays as it was shown.
//
// Display function of the file. An XISF file can store how its image is meant to be shown (a
// display function, starbench/image.h), which other programs write when an image is saved with
// a screen stretch on. A window of such a file starts with the display stretch on, and while it
// shows the state the file holds (ImageSession::Shown::opened_state), the display stretch is the
// stored function itself, converted to transfers (display_transfers_of, with its range
// expansion; the lightness component applies to a display of the lightness of a colour image,
// which the view does not have): the image looks as it did where it was saved. Any other state
// is shown by the rule above, since the stored function describes the file's pixels and not those
// of a changed image. A function that no transfer can show (a midtones balance of 0 or 1, or
// equal clipping points, which show nothing of the image) or that is the identity for the
// channels shown leaves the rule to decide, and so does a window whose automatic settings the
// user changed, so that the change shows.
//
// Saving. A file saved as XISF records the display stretch of the document's state
// (display_function_to_save). While that state is the one the file holds and the display
// stretch is on, it is the stored function exactly as the file had it, so that saving an
// unchanged image keeps its file's function; otherwise the transfers applied. A file saved with
// the display stretch off, or on with the identity, gets none, which the specification defines
// as the identity, so that such a file opens with the display stretch off and is written exactly
// as before. A stretch set by hand is saved as its transfers under the name hand_function_name,
// and a window of such a file starts with it set by hand again (starting_choice), for every state
// and not only the one the file holds; a stored function of another name is the file's own
// description of its pixels, as above.
//
// Channels. The rule brightens the channels of a colour image together, by one transfer (the
// default, which keeps the colour balance), or each by its own statistics, which shows the
// background of an image with a colour cast neutral: View > Stretch Channels Together, a second
// switch of each image window that the user alone sets, kept, copied and shown as the display
// stretch is, and of use for colour images only. The display function of a file does not say how
// it was made, except that a file the program saves with the channels stretched each by itself
// names its function so (per_channel_function_name). A window of such a file starts with the
// channels apart, every other window with them together, older files included. While the
// window's choice differs from the one the file's function was made with (the user changed it),
// the rule decides instead of the stored function, so that the choice shows, and Save As records
// the transfers applied. Set by hand, the same switch chooses between one transfer for all
// channels and one for each.

#pragma once

#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/statistics.h>

#include <QKeySequence>
#include <QObject>
#include <QString>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace starbench::app {

/// How the display stretch brightens while it is on.
enum class DisplayStretchKind {
    /// By the rule from the statistics of each state, with the settings of the choice.
    automatic,
    /// With black point, midtone and white point as the user set them.
    by_hand,
};

/// The display stretch of an image window as the user set it: the switch, and how it brightens
/// while it is on (see the top of this file).
struct DisplayStretchChoice {
    bool on = false;
    DisplayStretchKind kind = DisplayStretchKind::automatic;
    /// The settings of the automatic stretch.
    DisplayStretchSettings automatic{};
    /// The transfers set by hand: one for all channels together, or three for red, green and
    /// blue; each with black point, midtone and white point (low 0 and high 1), valid.
    std::vector<DisplayTransfer> by_hand{DisplayTransfer{}};

    /// Whether the channels of a colour image are brightened together: by the automatic
    /// settings, or by hand with one transfer.
    [[nodiscard]] bool linked() const noexcept;
    /// Whether the automatic settings have their defaults, the linking of the channels aside.
    [[nodiscard]] bool automatic_defaults() const noexcept;

    friend bool operator==(const DisplayStretchChoice&, const DisplayStretchChoice&) = default;
};

/// What the display stretch does with the state shown.
struct DisplayStretch {
    /// The user's switch.
    bool on = false;
    /// One transfer per shown channel when the picture is brightened; empty when the samples are
    /// shown as they are: the switch is off, or the rule gives the identity.
    std::vector<DisplayTransfer> transfers;
    /// Whether the transfers are the display function stored in the image's file.
    bool from_file = false;
    /// Whether the switch is on and the channels of a colour image are each stretched by their
    /// own statistics, or set by hand each by itself; false for a grey image, which has one
    /// channel to stretch.
    bool per_channel = false;
    /// Whether the switch is on and the transfers are set by hand.
    bool by_hand = false;
    /// The settings of the automatic stretch in use (the defaults while it is set by hand).
    DisplayStretchSettings settings{};
    /// Whether the switch is on but set aside for what is shown: the preview of a stretch, which
    /// is shown as it is (see "Previews" at the top of this file). transfers is empty then.
    bool aside = false;
};

/// The name the program gives the display function it saves for a colour image whose channels
/// are each stretched by their own statistics, so that the file opens so again.
inline constexpr const char* per_channel_function_name = "Starbench display stretch per channel";

/// The name the program gives the display function it saves for a stretch set by hand, so that
/// the file opens with it set by hand again.
inline constexpr const char* hand_function_name = "Starbench display stretch set by hand";

/// Whether a window of an image whose file has this display function (none: the file has none)
/// starts with the channels stretched together: unless it is a colour image (shown_channels 3)
/// and the function has per_channel_function_name.
[[nodiscard]] bool starts_with_linked_channels(const std::optional<DisplayFunction>& stored,
                                               std::size_t shown_channels);

/// The display stretch of a shown state: on is the user's switch, statistics those of the state
/// with its shown_channels (display_channel_count). stored are the transfers of the display
/// function of the image's file (display_transfers_of) while the state is the one the file
/// holds, otherwise empty; they are applied instead of the suggested ones unless they are all
/// the identity. linked is the window's choice of how the rule stretches the channels of a
/// colour image (DisplayStretchSettings::link_channels).
[[nodiscard]] DisplayStretch choose_display_stretch(bool on,
                                                    std::span<const ChannelStatistics> statistics,
                                                    std::size_t shown_channels,
                                                    std::span<const DisplayTransfer> stored = {},
                                                    bool linked = true);

/// The same for a window's whole choice: set by hand, its transfers for the shown channels
/// (hand_transfers) whatever the statistics, or none where they are all the identity; automatic,
/// the rule with the choice's settings, or stored as above.
[[nodiscard]] DisplayStretch choose_display_stretch(const DisplayStretchChoice& choice,
                                                    std::span<const ChannelStatistics> statistics,
                                                    std::size_t shown_channels,
                                                    std::span<const DisplayTransfer> stored = {});

/// The transfers set by hand for shown_channels (1 or 3): the one transfer for every channel, or
/// the three for red, green and blue (a grey image takes the first).
[[nodiscard]] std::vector<DisplayTransfer> hand_transfers(const DisplayStretchChoice& choice,
                                                          std::size_t shown_channels);

/// The choice set by hand that shows what stretch shows now, for shown_channels: its transfers
/// without a range expansion (low 0, high 1), the identity where it shows the samples as they
/// are; one transfer where they are all alike or the image is grey. The automatic settings are
/// kept, and the switch is on.
[[nodiscard]] DisplayStretchChoice choice_set_by_hand(const DisplayStretchChoice& choice,
                                                      const DisplayStretch& stretch,
                                                      std::size_t shown_channels);

/// Whether a window of an image whose file has this display function (none: the file has none)
/// starts with the display stretch on: when the function is there and is not the identity.
[[nodiscard]] bool starts_with_display_stretch(const std::optional<DisplayFunction>& stored);

/// The choice a window of an image whose file has this display function (none: the file has
/// none) starts with: the switch by starts_with_display_stretch; set by hand with the function's
/// transfers for one named hand_function_name (one transfer where its shown components are
/// alike); otherwise automatic with the defaults, the channels by starts_with_linked_channels.
[[nodiscard]] DisplayStretchChoice starting_choice(const std::optional<DisplayFunction>& stored,
                                                   std::size_t shown_channels);

/// The display function an XISF file saved with the display stretch of the document's state
/// records. stored is the display function of the image's file while the document's state is
/// the one the file holds, otherwise none. None while the stretch is off; stored exactly as it
/// is when it is not the identity (whether its transfers or the rule's are applied); otherwise
/// the transfers applied (display_function_of), or none when the rule gives the identity. The
/// transfers of channels stretched each by itself are named per_channel_function_name. A stretch
/// set by hand records its transfers under hand_function_name, whatever was stored; none for
/// the identity and for transfers that a display function cannot hold (a black or white point
/// outside 0..1).
[[nodiscard]] std::optional<DisplayFunction>
display_function_to_save(const DisplayStretch& stretch,
                         const std::optional<DisplayFunction>& stored);

/// The words of the cell in the image window's bar: "display stretch off", or what brightens:
/// "display stretch auto", "display stretch set by hand" or "display stretch from file" (the
/// display function of the image's file), with ", per channel" while the channels of a colour
/// image are each stretched by themselves (DisplayStretch::per_channel), since the picture then
/// does not show the colour balance of the data; "display stretch off for the preview" while
/// the preview of a stretch sets it aside (DisplayStretch::aside).
[[nodiscard]] QString display_stretch_text(const DisplayStretch& stretch);

/// The tooltip of that cell: what the switch does now, in sentences, ending with what a click
/// does and the shortcut that does the same, and that a right-click opens the window Display
/// Stretch. preview says that a preview is shown. While the switch is on it also says what a
/// stretch applied to the image does with it.
[[nodiscard]] QString display_stretch_explanation(const DisplayStretch& stretch, bool preview);

/// The shortcut of View > Display Stretch, which switches the display stretch of the active
/// image window on and off: Ctrl+A. A text field with the keyboard focus keeps it for selecting
/// its text, the layer of the process icons for selecting all icons, and a list for selecting
/// all rows (SelectAllInLists).
[[nodiscard]] QKeySequence display_stretch_shortcut();

/// Leaves Ctrl+A to a list with the keyboard focus of which several rows can be selected (the
/// frames of Preprocessing): there it selects all rows, as Qt's lists do, instead of switching
/// the display stretch. Text fields keep the key by themselves. An event filter of the
/// application.
class SelectAllInLists final : public QObject {
  public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override;
};

} // namespace starbench::app
