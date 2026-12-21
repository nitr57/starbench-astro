// SPDX-License-Identifier: GPL-3.0-or-later

#include "display_stretch.h"

#include <QAbstractItemView>
#include <QCoreApplication>
#include <QKeyEvent>

#include <algorithm>

namespace starbench::app {

namespace {

bool all_identity(std::span<const DisplayTransfer> transfers) {
    return std::all_of(transfers.begin(), transfers.end(),
                       [](const DisplayTransfer& t) { return t == DisplayTransfer{}; });
}

bool all_alike(std::span<const DisplayTransfer> transfers) {
    return std::all_of(transfers.begin(), transfers.end(),
                       [&](const DisplayTransfer& t) { return t == transfers.front(); });
}

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::DisplayStretch)
};

/// What a click on the cell does, and the key that does the same.
QString click_text(const QString& text) {
    return text + QStringLiteral(" (%1)").arg(
                      display_stretch_shortcut().toString(QKeySequence::NativeText));
}

} // namespace

QKeySequence display_stretch_shortcut() { return QKeySequence(Qt::CTRL | Qt::Key_A); }

bool SelectAllInLists::eventFilter(QObject* watched, QEvent* event) {
    // Before a shortcut runs, the widget with the focus is asked whether it wants the key.
    if (event->type() != QEvent::ShortcutOverride) {
        return false;
    }
    const auto* list = qobject_cast<const QAbstractItemView*>(watched);
    if (list == nullptr || !static_cast<QKeyEvent*>(event)->matches(QKeySequence::SelectAll)) {
        return false;
    }
    const QAbstractItemView::SelectionMode mode = list->selectionMode();
    if (mode != QAbstractItemView::ExtendedSelection && mode != QAbstractItemView::MultiSelection) {
        return false;
    }
    event->accept();
    return true;
}

bool DisplayStretchChoice::linked() const noexcept {
    return kind == DisplayStretchKind::automatic ? automatic.link_channels : by_hand.size() <= 1;
}

bool DisplayStretchChoice::automatic_defaults() const noexcept {
    const DisplayStretchSettings defaults{};
    return automatic.background_target == defaults.background_target &&
           automatic.shadow_clipping == defaults.shadow_clipping;
}

DisplayStretch choose_display_stretch(bool on, std::span<const ChannelStatistics> statistics,
                                      std::size_t shown_channels,
                                      std::span<const DisplayTransfer> stored, bool linked) {
    DisplayStretchChoice choice;
    choice.on = on;
    choice.automatic.link_channels = linked;
    return choose_display_stretch(choice, statistics, shown_channels, stored);
}

DisplayStretch choose_display_stretch(const DisplayStretchChoice& choice,
                                      std::span<const ChannelStatistics> statistics,
                                      std::size_t shown_channels,
                                      std::span<const DisplayTransfer> stored) {
    if (!choice.on) {
        return {};
    }
    // A grey image has one channel: linking is of no account for it.
    const bool per_channel = !choice.linked() && shown_channels == 3;
    DisplayStretch stretch{true, {}, false, per_channel};
    if (choice.kind == DisplayStretchKind::by_hand) {
        // As set, whatever the state; the statistics are not needed.
        stretch.by_hand = true;
        std::vector<DisplayTransfer> transfers = hand_transfers(choice, shown_channels);
        if (!all_identity(transfers)) {
            stretch.transfers = std::move(transfers);
        }
        return stretch;
    }
    stretch.settings = choice.automatic;
    if (stored.size() == shown_channels && !all_identity(stored)) {
        // The state the file holds, shown as the file says; its statistics are not needed.
        stretch.transfers.assign(stored.begin(), stored.end());
        stretch.from_file = true;
        return stretch;
    }
    if (statistics.empty()) {
        return stretch;
    }
    std::vector<DisplayTransfer> transfers =
        suggest_display_transfers(statistics, choice.automatic);
    transfers.resize(shown_channels);
    if (all_identity(transfers)) {
        // The engine's rule found the background already bright: the switch stays on, and the
        // picture is the samples as they are.
        return stretch;
    }
    stretch.transfers = std::move(transfers);
    return stretch;
}

std::vector<DisplayTransfer> hand_transfers(const DisplayStretchChoice& choice,
                                            std::size_t shown_channels) {
    const std::vector<DisplayTransfer>& set = choice.by_hand;
    if (set.empty()) {
        return std::vector<DisplayTransfer>(shown_channels);
    }
    if (set.size() == 1 || shown_channels != set.size()) {
        return std::vector<DisplayTransfer>(shown_channels, set.front());
    }
    return set;
}

DisplayStretchChoice choice_set_by_hand(const DisplayStretchChoice& choice,
                                        const DisplayStretch& stretch, std::size_t shown_channels) {
    DisplayStretchChoice result = choice;
    result.on = true;
    result.kind = DisplayStretchKind::by_hand;
    std::vector<DisplayTransfer> transfers = stretch.transfers;
    if (transfers.size() != shown_channels) {
        transfers.assign(shown_channels, DisplayTransfer{});
    }
    for (DisplayTransfer& transfer : transfers) {
        // A stretch set by hand has no range expansion: Histogram Stretch makes it a step.
        transfer.low = 0.0;
        transfer.high = 1.0;
    }
    if (transfers.empty() || all_alike(transfers)) {
        transfers.resize(1);
    }
    result.by_hand =
        transfers.empty() ? std::vector<DisplayTransfer>{DisplayTransfer{}} : std::move(transfers);
    return result;
}

bool starts_with_display_stretch(const std::optional<DisplayFunction>& stored) {
    return stored && !stored->identity();
}

bool starts_with_linked_channels(const std::optional<DisplayFunction>& stored,
                                 std::size_t shown_channels) {
    return shown_channels != 3 || !stored || stored->name != per_channel_function_name;
}

DisplayStretchChoice starting_choice(const std::optional<DisplayFunction>& stored,
                                     std::size_t shown_channels) {
    DisplayStretchChoice choice;
    choice.on = starts_with_display_stretch(stored);
    choice.automatic.link_channels = starts_with_linked_channels(stored, shown_channels);
    if (stored && stored->name == hand_function_name) {
        std::vector<DisplayTransfer> transfers = display_transfers_of(*stored, shown_channels);
        if (!transfers.empty()) {
            choice.kind = DisplayStretchKind::by_hand;
            if (all_alike(transfers)) {
                transfers.resize(1);
            }
            choice.by_hand = std::move(transfers);
        }
    }
    return choice;
}

std::optional<DisplayFunction>
display_function_to_save(const DisplayStretch& stretch,
                         const std::optional<DisplayFunction>& stored) {
    if (!stretch.on) {
        return std::nullopt;
    }
    if (stretch.by_hand) {
        // The transfers as set, named so that the file opens with them set by hand.
        if (stretch.transfers.empty()) {
            return std::nullopt;
        }
        const bool representable = std::all_of(
            stretch.transfers.begin(), stretch.transfers.end(),
            [](const DisplayTransfer& t) { return t.valid() && t.black >= 0.0 && t.white <= 1.0; });
        if (!representable || (stretch.transfers.size() != 1 && stretch.transfers.size() != 3)) {
            return std::nullopt;
        }
        DisplayFunction function = display_function_of(stretch.transfers);
        function.name = hand_function_name;
        return function;
    }
    if (starts_with_display_stretch(stored)) {
        // The file's own description of this state; a function the view cannot show is kept
        // too, and the rule shows the same picture again when the saved file is opened.
        return stored;
    }
    if (stretch.transfers.empty()) {
        return std::nullopt;
    }
    const bool representable =
        std::all_of(stretch.transfers.begin(), stretch.transfers.end(),
                    [](const DisplayTransfer& t) { return t.black >= 0.0 && t.white <= 1.0; });
    if (!representable) {
        // Transfers in data numbers, which a display function cannot hold.
        return std::nullopt;
    }
    DisplayFunction function = display_function_of(stretch.transfers);
    if (stretch.per_channel) {
        function.name = per_channel_function_name;
    }
    return function;
}

QString display_stretch_text(const DisplayStretch& stretch) {
    if (!stretch.on) {
        return Texts::tr("display stretch off");
    }
    if (stretch.aside) {
        return Texts::tr("display stretch off for the preview");
    }
    if (stretch.by_hand) {
        return stretch.per_channel ? Texts::tr("display stretch set by hand, per channel")
                                   : Texts::tr("display stretch set by hand");
    }
    if (stretch.from_file) {
        return stretch.per_channel ? Texts::tr("display stretch from file, per channel")
                                   : Texts::tr("display stretch from file");
    }
    return stretch.per_channel ? Texts::tr("display stretch auto, per channel")
                               : Texts::tr("display stretch auto");
}

QString display_stretch_explanation(const DisplayStretch& stretch, bool preview) {
    const QString window = Texts::tr("Right-click to adjust it in the window Display Stretch.");
    if (!stretch.on) {
        return Texts::tr("Display stretch off: the image is shown as it is.") + QLatin1Char(' ') +
               window + QLatin1Char('\n') + click_text(Texts::tr("Click to switch it on."));
    }
    QString explanation;
    if (stretch.aside) {
        // The preview of a stretch: nothing of what follows applies to the picture shown.
        return Texts::tr("Display stretch off for the preview: the preview of a stretch is shown "
                         "as the stretch leaves the image, without brightening it again. "
                         "Applying the stretch switches the display stretch off; ending the "
                         "preview shows the image with it again.") +
               QLatin1Char(' ') + window + QLatin1Char('\n') +
               click_text(Texts::tr("Click to switch it off."));
    }
    if (stretch.by_hand) {
        explanation =
            stretch.transfers.empty()
                ? Texts::tr("Display stretch set by hand to show the samples as they are.")
                : Texts::tr("Display stretch set by hand: the image is brightened for the "
                            "screen with the black point, midtone and white point set in "
                            "the window Display Stretch, which stay as they are when the "
                            "image changes; its data stay unchanged.");
    } else if (stretch.from_file) {
        explanation =
            Texts::tr("Display stretch from file: the image is brightened for the screen as the "
                      "display function saved in its file says; its data stay unchanged. "
                      "Once the image changes, the program's own display stretch takes "
                      "over.");
    } else if (stretch.transfers.empty()) {
        explanation = Texts::tr("Display stretch auto: this image needs no brightening, so it is "
                                "shown as it is.");
    } else {
        explanation =
            Texts::tr("Display stretch auto: the image is brightened for the screen by its "
                      "statistics, which it follows as it changes; its data stay "
                      "unchanged.");
    }
    if (!stretch.by_hand && !stretch.from_file) {
        const DisplayStretchSettings defaults{};
        if (stretch.settings.background_target != defaults.background_target ||
            stretch.settings.shadow_clipping != defaults.shadow_clipping) {
            explanation +=
                QLatin1Char(' ') +
                Texts::tr("Its background is brought to %1, its black point lies %2 noise widths "
                          "below it.")
                    .arg(QString::number(stretch.settings.background_target, 'f', 2),
                         QString::number(stretch.settings.shadow_clipping, 'f', 1));
        }
    }
    if (stretch.per_channel) {
        // The picture no longer shows the colour balance of the data, which must be said.
        explanation +=
            QLatin1Char(' ') + Texts::tr("Each colour channel is stretched by itself, so a "
                                         "colour cast is hidden: the colours on the screen "
                                         "are not those of the data.");
    }
    if (preview) {
        explanation +=
            QLatin1Char(' ') + Texts::tr("The preview is shown with the display stretch of "
                                         "the image before the step, so that it shows what "
                                         "the step changes.");
    }
    // A stretch applied to the image ends it, so that the result is not brightened twice.
    explanation +=
        QLatin1Char(' ') + Texts::tr("A stretch applied to the image switches it off, and "
                                     "undoing that stretch on again.");
    return explanation + QLatin1Char(' ') + window + QLatin1Char('\n') +
           click_text(Texts::tr("Click to switch it off."));
}

} // namespace starbench::app
