// SPDX-License-Identifier: GPL-3.0-or-later

// What a floating window of the workspace shows in its title bar in place of its title: a
// readout at the left and cells at the right, against the buttons of the bar. The image windows
// (image_window.h) show this; other floating windows show their title.
//
// The title bar of a QMdiSubWindow is drawn by the style and cannot hold widgets. The widget of
// the sub window publishes its contents through TitleBarSource; the style draws them into the
// room of the title (the label of the bar) with the colours of the bar, and everything else of
// the bar (the fill, the frame, the accent line of the active window, the buttons) as for any
// floating window. The window keeps its title as a property: lists of windows, messages and the
// tools of the MCP server read it, and the bar shows it while the window is minimised or shaded,
// where the contents are hidden (a minimised image window shows a picture of its image below the
// bar instead, minimised_windows.h).
//
// Layout. The readout keeps the room of its least text (the position of a pixel and one
// sample); the cells stand at the right, divided by lines, each as wide as its text, or as its
// least text when that is wider, so that numbers keep their room as they change. When the label
// is too narrow for all of them, whole cells give way by their rank, the lowest first; a cell is
// shown whole or not at all (a cell with a widest share is cut at its start instead). The readout
// takes what is left, field after field, and what does not fit is cut at its end. Nothing is
// drawn outside the label, so the buttons are never covered. The selection status can shrink
// to its symbol and takes precedence over the minimum readout width.
//
// Colours (style.h). In the active window the readout's values in text_colour() and the cells
// and the readout's prompt in secondary_text_colour(); in an inactive window the values in
// secondary_text_colour() and the rest in muted_text_colour(). All of them have at least 4.5:1
// against title_bar_colour(). The display stretch and selection switches use the accent fill
// while on, with text and symbols in on_accent_colour().
//
// Symbols. The title bar of a process window, floating or minimised, shows the symbol of its
// process (process_symbols.h) before its title, as the process list does: 16 pixels at the
// bar's left inset in the grey of quiet text, the title after it. The window names it with the
// property title_symbol_property; a window without one shows its title alone.

#pragma once

#include <QObject>
#include <QRect>
#include <QString>

#include <cstddef>
#include <utility>
#include <vector>

class QFontMetrics;
class QPainter;
class QWidget;

namespace starbench::app {

/// A field of the readout, and the text whose room it keeps (see TitleBarCell::least).
struct TitleBarField {
    QString text;
    QString least;
};

/// The selection status on the image frame is independent of the overlay.
enum class TitleSelection { none, on, inverted, off, preview };

/// A cell right of the readout.
struct TitleBarCell {
    QString text;
    /// A text as wide as the cell must be at least, so that it keeps its width while numbers
    /// change (its digits count as the widest digit).
    QString least;
    /// Cells give way in the order of their rank, lowest first.
    int rank = 0;
    /// The tooltip; the text if empty.
    QString tip;
    /// The cell is never wider than this share of the label; a longer text is cut at its start,
    /// so that its end, the latest news, stays.
    double widest_share = 1.0;
    /// A click on the cell does something (the window says what).
    bool clickable = false;
    TitleSelection selection = TitleSelection::none;
    /// The switch is on, including an automatic stretch whose transfer is the identity.
    bool checked = false;
};

/// During a tutorial the display stretch cell can keep its place even between prompts.
enum class TitleButtonGuide { none, keep_visible, highlight };

struct TitleBarContents {
    /// The readout: its fields from left to right; values is false for a prompt.
    std::vector<TitleBarField> readout;
    bool values = false;
    std::vector<TitleBarCell> cells;
    /// The index of the clickable cell under the pointer, or -1.
    int hovered = -1;
    TitleButtonGuide button_guide = TitleButtonGuide::none;
};

/// Where the contents go in a label rectangle.
struct TitleBarLayout {
    /// The cells shown, from left to right: their index in TitleBarContents::cells and their
    /// rectangle.
    std::vector<std::pair<std::size_t, QRect>> cells;
    /// The room of the readout, from the left of the label to the first cell.
    QRect readout;
    /// Whether the readout does not fit whole into its room.
    bool readout_cut = false;
};

[[nodiscard]] TitleBarLayout lay_out_title_bar(const TitleBarContents& contents,
                                               const QFontMetrics& metrics, const QRect& label);

/// Draws the contents into the label of a title bar, with the painter's font; active says
/// whether the window is the active one.
void paint_title_bar(QPainter& painter, const TitleBarContents& contents, const QRect& label,
                     bool active);

/// The width of a text in which every digit takes the room of the widest digit, and one pixel
/// for the fractional advances: a number keeps its room when its digits change.
[[nodiscard]] int steady_width(const QFontMetrics& metrics, const QString& text);

/// A widget in a floating window that shows its contents in the window's title bar.
class TitleBarSource {
  public:
    TitleBarSource() = default;
    virtual ~TitleBarSource() = default;
    TitleBarSource(const TitleBarSource&) = delete;
    TitleBarSource& operator=(const TitleBarSource&) = delete;
    TitleBarSource(TitleBarSource&&) = delete;
    TitleBarSource& operator=(TitleBarSource&&) = delete;

    [[nodiscard]] virtual const TitleBarContents& title_bar_contents() const = 0;
};

/// The contents the widget of a floating window (a QMdiSubWindow) shows in its title bar, or
/// null for any other widget and for a window whose widget shows its title.
[[nodiscard]] const TitleBarContents* title_bar_contents_of(const QWidget* sub_window);

/// The property of a window, or of the widget of a QMdiSubWindow, that holds the identifier of
/// the process symbol its title bar shows before its title.
inline constexpr const char* title_symbol_property = "starbench_title_symbol";

/// The identifier of the process symbol the window's title bar shows, or empty for none.
[[nodiscard]] QString title_symbol_of(const QWidget* window);

} // namespace starbench::app

Q_DECLARE_INTERFACE(starbench::app::TitleBarSource, "org.starbench.TitleBarSource")
