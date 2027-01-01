// SPDX-License-Identifier: GPL-3.0-or-later

// The look of the program: neutral greys of Starbench's own, drawn by a style of its own on top
// of Fusion. Areas are told apart by steps of brightness rather than by outlines; borders of
// controls are quiet and a control also differs from its surroundings by its fill. One accent
// colour marks only the active tool, the selection, previews, keyboard focus and the one primary
// button of a window. The user chooses it from two accent schemes (teal, the default, and
// violet); every tone of the accent comes from the scheme, and choosing another one restyles
// every open window at once. The user chooses the greys too, from two themes: dark, the default,
// and light. The workspace, where images are judged, is a neutral grey darker than every surface
// in both: near black in the dark theme, a mid grey in the light one.
//
// Other code takes its colours from the functions below and never writes their values itself.
// The greys have no colour cast, because people judge the colour of images in this program.

#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QString>

#include <array>
#include <cstddef>
#include <optional>
#include <span>

class QAbstractButton;
class QApplication;
class QCheckBox;
class QPainter;
class QStyle;
class QStyleOptionViewItem;

namespace starbench::app {

// --- Themes ------------------------------------------------------------------------------------

/// The themes the user chooses from (Edit › Settings › Appearance).
enum class Theme {
    dark,
    light,
};

/// The theme of a new installation.
inline constexpr Theme default_theme = Theme::dark;

/// Every grey of one theme, in one place; the functions below give them for the theme in use.
/// In the dark theme surfaces step brighter from the workspace up; in the light one they step
/// darker from the fields down to the workspace, a mid grey.
struct ThemeTones {
    QRgb workspace;
    /// What lies on the workspace: the line about opening an image, the lock-up of the program
    /// and the grey under the trace of the accent in its star.
    QRgb workspace_text;
    QRgb workspace_logo;
    QRgb workspace_logo_star;
    QRgb field;
    QRgb panel;
    QRgb bar;
    QRgb title_bar;
    QRgb control;
    QRgb hover;
    QRgb divider;
    QRgb separator;
    QRgb window_frame;
    QRgb quiet_border;
    QRgb border;
    QRgb text;
    QRgb secondary_text;
    QRgb muted_text;
    QRgb disabled_text;
    QRgb disabled_selected_text;
    QRgb selected_text;
    QRgb problem;
    /// What a row under the pointer, an alternate row and an icon under the pointer move towards:
    /// white in the dark theme, black in the light one.
    QRgb emphasis;
    /// The handle of a slider: its fill at rest, under the pointer and disabled, and its rim.
    QRgb knob;
    QRgb knob_hover;
    QRgb knob_disabled;
    QRgb knob_rim;
    QRgb knob_rim_hover;
    QRgb knob_rim_disabled;
    /// The line of no change in a plot, a yellow (guide_colour), at 3:1 or more on the fields.
    QRgb guide;
    /// The red, green and blue of channels in plots, at 3:1 or more on the fields they are drawn
    /// on.
    std::array<QRgb, 3> channels;
    /// The roles Light and Shadow of the palette, which only Qt's own drawing reads.
    QRgb palette_light;
    QRgb palette_shadow;
};

/// The greys of a theme.
[[nodiscard]] const ThemeTones& theme_tones(Theme theme);

/// The theme in use.
[[nodiscard]] Theme theme();

/// Uses another theme. With the style of the program applied (apply_style), the palette of the
/// application follows, the colours of the style that widgets were given in palettes of their own
/// and in read-only texts follow, and every widget is drawn again at once.
void set_theme(Theme theme);

/// The word a theme is stored as ("dark", "light"), and the theme of a stored word: the default
/// for a word it does not know.
[[nodiscard]] QString theme_key(Theme theme);
[[nodiscard]] Theme theme_of_key(const QString& key);

// --- Surfaces ------------------------------------------------------------------------------

/// Background of the workspace and of image views around the image: a neutral grey darker than
/// every other surface, near black in the dark theme and a mid grey in the light one.
[[nodiscard]] QColor workspace_colour();

/// Fill of fields: line edits, spin boxes, combo boxes and lists inside windows.
[[nodiscard]] QColor field_colour();

/// Background of panels, dialogs and the contents of floating windows.
[[nodiscard]] QColor panel_colour();

/// Background of the menu bar, the tool bars, the status bar, menus and headers of views.
[[nodiscard]] QColor bar_colour();

/// Title bars of the floating windows of the workspace.
[[nodiscard]] QColor title_bar_colour();

/// Fill of buttons and other controls at rest.
[[nodiscard]] QColor control_colour();

/// Fill of a control or a menu item under the pointer.
[[nodiscard]] QColor hover_colour();

// --- Lines ---------------------------------------------------------------------------------

/// The 1 px line between regions of the window (panels, bars, the workspace).
[[nodiscard]] QColor divider_colour();

/// Separators inside bars and menus, and the frame of a floating window.
[[nodiscard]] QColor separator_colour();
/// The frame of a floating window that is not the active one: brighter than a separator, so
/// that a window's extent is plain against the workspace and against a dark image beside it.
[[nodiscard]] QColor window_frame_colour();
/// The width of that frame, in pixels.
inline constexpr int window_frame_width = 2;
/// The room a tool bar leaves between its items, in pixels; the rows of the tools' options in
/// the tool bar count it in their gaps.
inline constexpr int tool_bar_item_spacing = 2;

/// Border of a control at rest. It may be below 3:1 against its surroundings, so a control also
/// differs from them by its fill.
[[nodiscard]] QColor quiet_border_colour();

/// Border of a control under the pointer, and any border that must stand out by itself: at
/// least 3:1 against panels, fields and the hover fill.
[[nodiscard]] QColor border_colour();

// --- Text ----------------------------------------------------------------------------------

/// Text and symbols: at least 4.5:1 on every surface.
[[nodiscard]] QColor text_colour();

/// Labels and inactive titles: at least 4.5:1 on every surface.
[[nodiscard]] QColor secondary_text_colour();

/// Hints, shortcuts and counts: at least 4.5:1 on the panels, bars, title bars and fields; not
/// for text on the control or hover fill.
[[nodiscard]] QColor muted_text_colour();

/// The weight of titles: the headers of panels, the titles of sections and the title of the
/// active window. Medium rather than semibold: light text on the dark greys looks heavier than it
/// is, and a title takes its rank from its brightness and size as much as from its weight.
inline constexpr QFont::Weight title_weight = QFont::Medium;

/// Text of disabled controls: at least 3:1 on the surfaces of controls.
[[nodiscard]] QColor disabled_text_colour();

/// Text that lies on the workspace itself, such as the line about opening an image: a quiet
/// grey at 4.5:1 or more on the workspace (the muted grey in the dark theme, a light grey in the
/// light one).
[[nodiscard]] QColor workspace_text_colour();

/// Text and symbols of a disabled row that is selected: at least 3:1 on the selection of panels
/// and fields (where disabled_text_colour() falls below it), and still far darker than the text
/// of an enabled selected row, so that the row does not look enabled.
[[nodiscard]] QColor disabled_selected_text_colour();

// --- Accent and states ---------------------------------------------------------------------

/// The accent schemes the user chooses from (Edit › Settings › Appearance).
enum class AccentScheme {
    teal,
    violet,
};

/// The scheme of a new installation.
inline constexpr AccentScheme default_accent_scheme = AccentScheme::teal;

/// Every tone of one accent scheme, in one place. The tints of selected rows and checked buttons
/// are the tint over the surface they lie on, at the given shares.
struct AccentTones {
    /// Fills of primary buttons, check boxes, switches and sliders; marks on images, the line of
    /// the active window, links.
    QRgb accent;
    /// Those fills under the pointer.
    QRgb hover;
    /// A primary button while it is pressed.
    QRgb pressed;
    /// Text and symbols on the three fills above.
    QRgb on_accent;
    /// Borders and rings of keyboard focus.
    QRgb focus;
    /// The muted accent: the frame of the active floating window.
    QRgb muted;
    /// The accent, the focus and the muted accent where they lie on the workspace (the frames of
    /// its windows, marks, drop frames, the focus of a process icon): at 3:1 or more on the
    /// workspace grey. In the dark theme they are the three tones above; in the light one lighter
    /// tones of the same hue, since the darker accent of the light theme is too close to the
    /// workspace's mid grey.
    QRgb workspace_accent;
    QRgb workspace_focus;
    QRgb workspace_muted;
    /// The colour mixed into a surface for selected rows and checked buttons.
    QRgb tint;
    double selection_share;
    double selection_hover_share;
    double checked_share;
    double checked_hover_share;
};

/// The tones of a scheme in the theme in use.
[[nodiscard]] const AccentTones& accent_tones(AccentScheme scheme);

/// The tones of a scheme in a theme: the light theme has darker tones of each scheme, with white
/// on its fills, so that the accent keeps its contrast on the light greys.
[[nodiscard]] const AccentTones& accent_tones(AccentScheme scheme, Theme theme);

/// The scheme in use.
[[nodiscard]] AccentScheme accent_scheme();

/// Uses another scheme. With the style of the program applied (apply_style), the palette of the
/// application follows and every widget is drawn again at once.
void set_accent_scheme(AccentScheme scheme);

/// The word a scheme is stored as ("teal", "violet"), and the scheme of a stored word: the
/// default for a word it does not know.
[[nodiscard]] QString accent_scheme_key(AccentScheme scheme);
[[nodiscard]] AccentScheme accent_scheme_of_key(const QString& key);

/// The accent colour of the scheme in use. It marks the active tool, the selection, previews and
/// the primary button.
[[nodiscard]] QColor accent_colour();

/// An accent fill under the pointer.
[[nodiscard]] QColor accent_hover_colour();

/// A primary button while it is pressed.
[[nodiscard]] QColor accent_pressed_colour();

/// Text and symbols on the accent colour, also under the pointer and pressed.
[[nodiscard]] QColor on_accent_colour();

/// Borders and rings of keyboard focus: at least 3:1 against every surface.
[[nodiscard]] QColor focus_colour();

/// The frame of the active floating window: the muted accent.
[[nodiscard]] QColor muted_accent_colour();

/// The accent, the focus and the muted accent for what lies on the workspace (AccentTones):
/// the frames of the windows of the workspace and of selected minimised windows and process
/// icons, the frame of a preview and of a drop over an image window, the focus of a process icon.
/// At least 3:1 against the workspace grey.
[[nodiscard]] QColor workspace_accent_colour();
[[nodiscard]] QColor workspace_focus_colour();
[[nodiscard]] QColor workspace_muted_accent_colour();

/// Text colour of problems and failures. Problems are also marked by words, never by colour
/// alone.
[[nodiscard]] QColor problem_colour();

/// The line of no change in the plot of a curve, where output equals input: a yellow, so that it
/// is told from the grey grid, from the curve in the text colour and from the red, green and blue
/// of the channels. At least 3:1 against the fields the plots are drawn on.
[[nodiscard]] QColor guide_colour();

/// The fill of selected rows: the tint of the scheme over the given surface, opaque, a little
/// stronger under the pointer. Text on it in selected_text_colour() keeps at least 4.5:1.
[[nodiscard]] QColor selection_colour(const QColor& surface = panel_colour(),
                                      bool under_pointer = false);

/// Text on a selected row.
[[nodiscard]] QColor selected_text_colour();

/// The width of the accent bar at the left edge of the current row of a side panel's list.
inline constexpr int current_row_bar_width = 3;

/// Draws the background of a row of a list (the side panels' lists, the lists of files and
/// frames, list_rows.h) as the style draws the rows of a list, in option's rectangle: the current
/// row selected, marked by form as well by the accent bar at its left edge; under the pointer
/// lit. Where a row is drawn cell by cell, the bar belongs to its first cell only (bar), and
/// stands at the row's left edge (bar_left, in the painter's coordinates; option's rectangle's
/// left edge where none is given).
void draw_panel_row_background(QPainter& painter, const QStyleOptionViewItem& option, bool current,
                               bool bar = true, std::optional<int> bar_left = std::nullopt);

/// The fill of a checked button: the tint of the scheme over the given surface, opaque, a
/// little stronger under the pointer.
[[nodiscard]] QColor checked_colour(const QColor& surface = bar_colour(),
                                    bool under_pointer = false);

/// The fill of the close button of a title bar under the pointer, a little stronger while it is
/// pressed: a tint of the colour of problems on the title bar, so that it says "close" without
/// being loud. Its symbol in text_colour() keeps at least 4.5:1.
[[nodiscard]] QColor close_button_colour(bool pressed = false);

/// The fill of a row of a list under the pointer, and of every other row of a list that
/// alternates them: the surface a small step towards the emphasis of the theme (brighter in the
/// dark theme, darker in the light one).
[[nodiscard]] QColor row_hover_colour(const QColor& surface);
[[nodiscard]] QColor alternate_row_colour(const QColor& surface);

/// The handle of a slider: its fill and its rim, enabled or not, under the pointer or not.
[[nodiscard]] QColor slider_knob_colour(bool enabled, bool under_pointer);
[[nodiscard]] QColor slider_knob_rim_colour(bool enabled, bool under_pointer);

/// The colour of the channel of an image (0 red, 1 green, 2 blue) in histograms, curves and
/// markers: at 3:1 or more on the fields and panels of the theme.
[[nodiscard]] QColor channel_colour(std::size_t channel);

/// A swatch of brightness from the workspace grey of the dark theme (0) to the light grey of
/// text on the dark theme (1), as the handles of the black point, the midtones and the white
/// point show it: the same in both themes.
[[nodiscard]] QColor level_swatch_colour(double level);

/// The colour of a hue in degrees with a saturation from 0 to 1 (ChannelColour of
/// starbench/channels.h), as the swatch of a colour that a source is given shows it: the colour of
/// the hexcone at full value, its weights as red, green and blue on the screen; the same in both
/// themes.
[[nodiscard]] QColor hue_swatch_colour(double hue, double saturation);

/// The colour of a hue in degrees as Colour Ranges measures hues (the angle in the chroma plane
/// of starbench/colour_ranges.h, which agrees with the hexcone at the primaries and secondaries):
/// the brightest colour of that hue with one channel at 0, its weights as red, green and blue on
/// the screen; the same in both themes.
[[nodiscard]] QColor chroma_hue_colour(double hue);

/// The colour of a value on the scale of the maps of measured quantities (FWHM and eccentricity
/// over the field), from low (0) to high (1): dark blue through green to yellow, growing
/// steadily in lightness, so that the order of values shows also in grey and to readers with
/// impaired colour vision; the same in both themes. The anchors are those of the viridis scale
/// (CC0, van der Walt and Smith), linearly interpolated.
[[nodiscard]] QColor map_scale_colour(double level);

/// The colour a over b with the given share of a (0 to 1), opaque.
[[nodiscard]] QColor mix(const QColor& a, const QColor& b, double share_of_a);

/// Relative luminance of a colour as WCAG 2 defines it (0 for black, 1 for white).
[[nodiscard]] double relative_luminance(const QColor& colour);

/// Contrast ratio of two colours as WCAG 2 defines it, from 1 to 21.
[[nodiscard]] double contrast_ratio(const QColor& a, const QColor& b);

// --- Looks of single controls --------------------------------------------------------------

/// How a push button is drawn.
enum class ButtonLook {
    /// A filled button with a quiet border.
    normal,
    /// The one main action of a window: filled with the accent colour, dark semibold text.
    primary,
    /// No fill and no border until the pointer is over it; for secondary actions in a row.
    quiet,
};

/// Gives a button one of the looks; the style reads it from a property of the button.
void set_button_look(QAbstractButton& button, ButtonLook look);

/// The look a button has been given; normal if none.
[[nodiscard]] ButtonLook button_look(const QAbstractButton& button);

/// Draws a check box as a switch: a pill with a knob, filled with the accent colour when on.
void set_switch_look(QCheckBox& box, bool on = true);

/// Whether a check box is drawn as a switch.
[[nodiscard]] bool has_switch_look(const QCheckBox& box);

// --- The program -------------------------------------------------------------------------------

/// The lock-up of the program on the empty workspace (workspace_background.h): a neutral grey a
/// small step above the workspace (1.17:1 in both themes), quiet enough to sit behind windows and
/// icons.
[[nodiscard]] QColor workspace_logo_colour();

/// The star of that lock-up: a slightly brighter grey with a trace of the accent scheme, below 8
/// in CIELAB chroma and at most 1.45:1 against the workspace in either scheme and theme.
[[nodiscard]] QColor workspace_logo_star_colour();

/// The program's icon: the brightness profile of a star in teal on a dark tile, from the images
/// in packaging/icons/png (a resource of the program). The sizes up to 32 pixels have drawings
/// of their own that keep the line and the star on whole pixels; the larger ones are renderings
/// of the full drawing. Its colours are the icon's own, not the accent of the interface.
[[nodiscard]] QIcon program_icon();

/// The sizes in pixels the program's icon has an image for, smallest first.
[[nodiscard]] std::span<const int> program_icon_sizes();

/// The system's font of one width, for logs and texts in columns, at the size of like.
[[nodiscard]] QFont fixed_width_font(const QFont& like);

/// A new instance of the style of the program, owned by the caller.
[[nodiscard]] QStyle* make_style();

/// Sets the style, the palette and the icon of the application (except on macOS, where the
/// bundle's icon stays the icon of the Dock).
void apply_style(QApplication& application);

} // namespace starbench::app
