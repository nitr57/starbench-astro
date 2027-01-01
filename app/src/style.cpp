// SPDX-License-Identifier: GPL-3.0-or-later

#include "style.h"

#include "style_controls.h"

#include <starbench/channels.h>

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QFontDatabase>
#include <QIcon>
#include <QMdiArea>
#include <QPainter>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QStyleOptionViewItem>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QToolTip>
#include <QVariant>
#include <QWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

// The tokens of the look. Contrast ratios (WCAG 2) that the choice rests on, checked by
// app/tests/style_test.cpp: text above 9:1 on every surface; secondary text above 5.5:1 on
// every surface; muted text above 4.5:1 on the workspace, panels, bars, title bars and fields;
// disabled text above 3:1 on the control and hover fills, and on a selected row above 3:1 on the
// selection of panels and fields (also under the pointer); the hover border above 3:1 against the
// panels, fields and the hover fill; the accent and the focus above 3:1 against every surface.
constexpr QRgb workspace_grey = 0x131313;
constexpr QRgb field_grey = 0x161616;
constexpr QRgb panel_grey = 0x1d1d1d;
constexpr QRgb bar_grey = 0x232323;
constexpr QRgb title_grey = 0x262626;
constexpr QRgb control_grey = 0x2a2a2a;
constexpr QRgb hover_grey = 0x333333;
constexpr QRgb divider_grey = 0x0f0f0f;
constexpr QRgb separator_grey = 0x3a3a3a;
constexpr QRgb quiet_border_grey = 0x404040;
constexpr QRgb window_frame_grey = 0x505050;
constexpr QRgb border_grey = 0x8c8c8c;
constexpr QRgb text_grey = 0xe6e6e6;
constexpr QRgb secondary_grey = 0xb0b0b0;
constexpr QRgb muted_grey = 0x8e8e8e;
constexpr QRgb disabled_grey = 0x7c7c7c;
constexpr QRgb disabled_selected_grey = 0x8c8c8c;
constexpr QRgb problem_orange = 0xff9e80;
constexpr QRgb guide_yellow = 0xd9b830;

constexpr ThemeTones dark_tones{
    .workspace = workspace_grey,
    .workspace_text = muted_grey,
    .workspace_logo = 0x222222,
    .workspace_logo_star = 0x282828,
    .field = field_grey,
    .panel = panel_grey,
    .bar = bar_grey,
    .title_bar = title_grey,
    .control = control_grey,
    .hover = hover_grey,
    .divider = divider_grey,
    .separator = separator_grey,
    .window_frame = window_frame_grey,
    .quiet_border = quiet_border_grey,
    .border = border_grey,
    .text = text_grey,
    .secondary_text = secondary_grey,
    .muted_text = muted_grey,
    .disabled_text = disabled_grey,
    .disabled_selected_text = disabled_selected_grey,
    .selected_text = 0xffffff,
    .problem = problem_orange,
    .emphasis = 0xffffff,
    // A light disc with a dark rim that keeps it apart from the accent, white under the pointer.
    .knob = text_grey,
    .knob_hover = 0xffffff,
    .knob_disabled = disabled_grey,
    .knob_rim = divider_grey,
    .knob_rim_hover = divider_grey,
    .knob_rim_disabled = divider_grey,
    .guide = guide_yellow,
    .channels = {0xe85050, 0x3caf55, 0x5a87fa},
    .palette_light = separator_grey,
    .palette_shadow = 0x000000,
};

// The light theme: the rules of the dark one, with the steps of brightness going the other way
// from the fields, which are the brightest (near white, lighter than their panel): panels a light
// grey, bars a step darker, title bars a step darker again, the fill of controls darker than
// those and the hover fill darker still; pressed fills (the separator grey) and lines are darker
// than the fills they lie on. The workspace is the darkest surface, a neutral mid grey: far
// enough below the panels (6.5:1) that the steps still read and that a bright surround does not
// wash out the dark background of a stretched image (2.3:1 above a near-black one), yet no longer
// black beside the light panels; the frame of a window that is not the active one keeps 2.6:1 on
// it. Text on it is a light grey at 5.3:1, the lock-up 1.17:1 above it as in the dark theme.
// Contrast ratios, checked by theme_test.cpp in both themes: text above 11:1 on every surface
// but the workspace; secondary text above 5.5:1 and
// muted text above 4.5:1 on fields, panels, bars and title bars; disabled text above 3:1 on the
// control and hover fills; the hover border above 3:1 against fields, panels, bars, controls and
// the hover fill. Every value differs from every grey of the dark theme, so that a colour of one
// theme is never taken for a colour of the other (refresh_after_theme).
constexpr ThemeTones light_tones{
    .workspace = 0x555555,
    .workspace_text = 0xdadada,
    .workspace_logo = 0x5f5f5f,
    .workspace_logo_star = 0x666666,
    .field = 0xfcfcfc,
    .panel = 0xf0f0f0,
    .bar = 0xe5e5e5,
    .title_bar = 0xdfdfdf,
    .control = 0xd8d8d8,
    .hover = 0xcecece,
    .divider = 0xc0c0c0,
    .separator = 0xc5c5c5,
    .window_frame = 0x9a9a9a,
    .quiet_border = 0xb4b4b4,
    .border = 0x6b6b6b,
    .text = 0x1a1a1a,
    .secondary_text = 0x484848,
    .muted_text = 0x5f5f5f,
    .disabled_text = 0x707070,
    .disabled_selected_text = 0x5c5c5c,
    .selected_text = 0x000000,
    .problem = 0xa33a12,
    .emphasis = 0x000000,
    // A white disc with a grey rim, which darkens under the pointer.
    .knob = 0xffffff,
    .knob_hover = 0xffffff,
    .knob_disabled = 0xe5e5e5,
    .knob_rim = 0x6b6b6b,
    .knob_rim_hover = 0x1a1a1a,
    .knob_rim_disabled = 0xb4b4b4,
    .guide = 0x8a6a00,
    .channels = {0xc62828, 0x2e7d32, 0x1e5fd6},
    .palette_light = 0xffffff,
    .palette_shadow = 0x6b6b6b,
};
// The lock-up on the empty workspace (workspace_background.h): a grey at 1.17:1 on the workspace,
// and its star a little brighter with 8 % of the tint of the dark theme's accent, 4.5 (teal) and
// 6.9 (violet) in CIELAB chroma and at most 1.43:1 in the dark theme (4.1 and 6.0, at most 1.38:1
// in the light one), checked by workspace_background_test.cpp and theme_test.cpp.
constexpr double workspace_logo_star_share = 0.08;

// The accent schemes. Contrast ratios on the greys above, checked by app/tests/style_test.cpp and
// app/tests/accent_scheme_test.cpp (docs/developer/ui-principles.md lists them all).
//
// Teal: the accent is a mid teal, too bright for white text (2.5:1), so text on it is a teal
// almost black: 7.3:1 on the accent, 9.6:1 under the pointer and 5.0:1 pressed. Under the
// pointer the fill is a brighter teal and pressed a deep one, each a clear step from the accent
// (1.31:1 and 1.46:1). The accent reaches 4.5:1 or more on every surface (the separator 4.49:1)
// and so can be a line or a link; focus is the brighter teal, 5.9:1 against the separator and
// more on every surface. Teal is brighter than violet at the same share, so its tints are a
// little weaker, to look as strong as violet's: white text keeps 12:1 on a selected row of a
// panel and 10.5:1 under the pointer, and a checked button differs from the bar by 1.52:1. The
// frame of the active window is teal at half over the separator, 2.9:1 on the title bar as
// violet's was.
//
// Violet: the accent of the program's first look, with every tone as it was.
constexpr AccentTones teal_tones{
    .accent = 0x2fb5a6,
    .hover = 0x3ccfbf,
    .pressed = 0x279488,
    .on_accent = 0x031613,
    .focus = 0x3ccfbf,
    .muted = 0x357870,
    .workspace_accent = 0x2fb5a6,
    .workspace_focus = 0x3ccfbf,
    .workspace_muted = 0x357870,
    .tint = 0x2fb5a6,
    .selection_share = 0.20,
    .selection_hover_share = 0.26,
    .checked_share = 0.24,
    .checked_hover_share = 0.32,
};
constexpr AccentTones violet_tones{
    .accent = 0x9a7cff,
    .hover = 0xa68cff,
    .pressed = 0x886de0,
    .on_accent = 0x17122b,
    .focus = 0x9a7cff,
    .muted = 0x7462b0,
    .workspace_accent = 0x9a7cff,
    .workspace_focus = 0x9a7cff,
    .workspace_muted = 0x7462b0,
    .tint = 0x9a7cff,
    .selection_share = 0.22,
    .selection_hover_share = 0.28,
    .checked_share = 0.26,
    .checked_hover_share = 0.34,
};

// The schemes in the light theme: darker tones of the same hues, at 3:1 or more on every light
// surface and on the separator grey, so that the accent is a line, a focus ring or a mark; with
// white text on its fills (5.5:1 or more), which darken under the pointer and further while
// pressed. Focus is the accent itself, darker than the quiet border by more than three times. The
// frame of the active floating window is the accent at 60 % over the separator. On the mid grey
// of the workspace no dark tone reaches 3:1, so what lies there takes lighter tones of the hue:
// the accent and the focus at 4.3:1 (teal) and 3.3:1 (violet), the frame of the active window
// the same tone at half over a light grey, 3.7:1 and 3.3:1.
// The tints are stronger than in the dark theme, since a dark hue over a light grey changes its
// brightness less: a selected row differs from its panel by about 1.3:1, a checked button from
// the bar by 1.5:1 and from the hover fill by 1.2:1, darker than both.
constexpr AccentTones light_teal_tones{
    .accent = 0x00766a,
    .hover = 0x00665b,
    .pressed = 0x00544b,
    .on_accent = 0xffffff,
    .focus = 0x00766a,
    .muted = 0x4f968e,
    .workspace_accent = 0x4fd8c8,
    .workspace_focus = 0x4fd8c8,
    .workspace_muted = 0x80c4bc,
    .tint = 0x00766a,
    .selection_share = 0.18,
    .selection_hover_share = 0.24,
    .checked_share = 0.30,
    .checked_hover_share = 0.38,
};
constexpr AccentTones light_violet_tones{
    .accent = 0x6a4fd6,
    .hover = 0x5c41c6,
    .pressed = 0x4b33ab,
    .on_accent = 0xffffff,
    .focus = 0x6a4fd6,
    .muted = 0x8e7ecf,
    .workspace_accent = 0xb49dff,
    .workspace_focus = 0xb49dff,
    .workspace_muted = 0xb2a6d8,
    .tint = 0x6a4fd6,
    .selection_share = 0.18,
    .selection_hover_share = 0.24,
    .checked_share = 0.30,
    .checked_hover_share = 0.38,
};

/// The scheme in use; only the GUI thread draws with it.
AccentScheme scheme_in_use = default_accent_scheme;

/// The theme in use.
Theme theme_in_use = default_theme;

/// Whether apply_style has set the palette, which a new scheme then sets again.
bool palette_applied = false;

const AccentTones& tones() { return accent_tones(scheme_in_use, theme_in_use); }

const ThemeTones& greys() { return theme_tones(theme_in_use); }

constexpr double close_share = 0.32;
constexpr double close_pressed_share = 0.45;

/// sRGB channel value (0 to 255) to linear light, as in the WCAG 2 definition.
double linear_channel(int value) {
    const double c = value / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

QPalette make_palette() {
    QPalette palette;
    const QColor text = text_colour();
    const QColor disabled = disabled_text_colour();
    palette.setColor(QPalette::Window, panel_colour());
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, field_colour());
    palette.setColor(QPalette::AlternateBase, alternate_row_colour(field_colour()));
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, control_colour());
    palette.setColor(QPalette::ButtonText, text);
    // The ink of icons under the pointer and of checked buttons (icon_ink).
    palette.setColor(QPalette::BrightText, selected_text_colour());
    palette.setColor(QPalette::ToolTipBase, control_colour());
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::PlaceholderText, muted_text_colour());
    // Highlight is the selection of text in fields and of rows; the style draws rows with
    // selection_colour() over their own surface.
    palette.setColor(QPalette::Highlight, selection_colour(field_colour()));
    palette.setColor(QPalette::HighlightedText, selected_text_colour());
    palette.setColor(QPalette::Link, accent_colour());
    palette.setColor(QPalette::LinkVisited, accent_colour());
    // The shades that code drawing by itself reads: Midlight is the hover fill, Mid a quiet line
    // (grids, separators), Dark the divider between regions.
    palette.setColor(QPalette::Light, QColor(greys().palette_light));
    palette.setColor(QPalette::Midlight, hover_colour());
    palette.setColor(QPalette::Mid, quiet_border_colour());
    palette.setColor(QPalette::Dark, divider_colour());
    palette.setColor(QPalette::Shadow, QColor(greys().palette_shadow));
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(QPalette::Disabled, role, disabled);
    }
    // A disabled row keeps showing its selection; its text there needs a lighter grey.
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText,
                     disabled_selected_text_colour());
    palette.setColor(QPalette::Disabled, QPalette::Highlight, field_colour());
    return palette;
}

// --- Following a new theme ---------------------------------------------------------------------

/// A colour without its alpha, to compare colours by their hue and brightness alone.
QRgb opaque(const QColor& colour) { return colour.rgb() & 0xffffffU; }

/// The surface a small step towards the emphasis of a theme.
QColor towards_emphasis(Theme theme, const QColor& surface, double share) {
    return mix(QColor(theme_tones(theme).emphasis), surface, share);
}

constexpr double row_hover_share = 0.07;
constexpr double alternate_row_share = 0.025;

/// The named colours of the look in a theme and a scheme, each list in a fixed order, so that the
/// colour at a place in one theme's list is the same colour in the other's. A colour of text is
/// looked up among the colours of text first, a colour of a fill among the fills first: where two
/// names share a value in one theme, the kind of the role decides; for a widget on the workspace
/// grey the colours of what lies on the workspace come first.
struct NamedColours {
    std::vector<QRgb> texts;
    std::vector<QRgb> fills;
    std::vector<QRgb> on_workspace;
};

NamedColours named_colours(Theme theme, AccentScheme scheme) {
    const ThemeTones& g = theme_tones(theme);
    const AccentTones& a = accent_tones(scheme, theme);
    const auto tinted = [&](QRgb surface, double share) {
        return opaque(mix(QColor(a.tint), QColor(surface), share));
    };
    const std::vector<QRgb> texts{
        g.text,          g.secondary_text, g.muted_text, g.disabled_text, g.disabled_selected_text,
        g.selected_text, g.problem,        a.accent,     a.focus,         a.hover,
        a.pressed,       a.on_accent,      a.muted};
    std::vector<QRgb> fills{g.workspace, g.field, g.panel, g.bar, g.title_bar, g.control, g.hover};
    for (const QRgb surface : {g.field, g.panel, g.bar}) {
        for (const double share :
             {a.selection_share, a.selection_hover_share, a.checked_share, a.checked_hover_share}) {
            fills.push_back(tinted(surface, share));
        }
        fills.push_back(opaque(towards_emphasis(theme, QColor(surface), row_hover_share)));
        fills.push_back(opaque(towards_emphasis(theme, QColor(surface), alternate_row_share)));
    }
    for (const QRgb line :
         {g.divider, g.separator, g.window_frame, g.quiet_border, g.border, g.problem}) {
        fills.push_back(line);
    }
    const std::vector<QRgb> on_workspace{g.workspace_text, a.workspace_accent, a.workspace_focus,
                                         a.workspace_muted};
    NamedColours result;
    result.texts = texts;
    result.texts.insert(result.texts.end(), g.channels.begin(), g.channels.end());
    result.texts.insert(result.texts.end(), fills.begin(), fills.end());
    result.texts.insert(result.texts.end(), on_workspace.begin(), on_workspace.end());
    result.fills = fills;
    result.fills.insert(result.fills.end(), texts.begin(), texts.end());
    result.fills.insert(result.fills.end(), on_workspace.begin(), on_workspace.end());
    result.on_workspace = on_workspace;
    return result;
}

/// What a colour of the theme before becomes in the theme after.
class ColourMap {
  public:
    ColourMap(Theme before, Theme after, AccentScheme scheme, QPalette palette_before)
        : before_(named_colours(before, scheme)), after_(named_colours(after, scheme)),
          workspace_before_(theme_tones(before).workspace),
          palette_before_(std::move(palette_before)) {}

    /// The colour in the theme after, with the alpha of the colour given; nullopt for a colour
    /// that is no named colour of the theme before. Text on the workspace grey is looked up among
    /// the colours of what lies on the workspace first.
    [[nodiscard]] std::optional<QColor> text(const QColor& colour,
                                             bool on_workspace = false) const {
        if (on_workspace) {
            if (auto found = look_up(colour, before_.on_workspace, after_.on_workspace)) {
                return found;
            }
        }
        return look_up(colour, before_.texts, after_.texts);
    }
    [[nodiscard]] std::optional<QColor> fill(const QColor& colour) const {
        return look_up(colour, before_.fills, after_.fills);
    }

    /// Whether a colour is the application palette's colour of the role before.
    [[nodiscard]] bool from_palette(const QColor& colour, QPalette::ColorGroup group,
                                    QPalette::ColorRole role) const {
        return opaque(colour) == opaque(palette_before_.color(group, role));
    }

    /// Whether a colour is the workspace grey of the theme before.
    [[nodiscard]] bool workspace(const QColor& colour) const {
        return opaque(colour) == (workspace_before_ & 0xffffffU);
    }

  private:
    static std::optional<QColor> look_up(const QColor& colour, const std::vector<QRgb>& before,
                                         const std::vector<QRgb>& after) {
        const auto found = std::find(before.begin(), before.end(), opaque(colour));
        if (found == before.end()) {
            return std::nullopt;
        }
        QColor result(after[static_cast<std::size_t>(found - before.begin())]);
        result.setAlpha(colour.alpha());
        return result;
    }

    NamedColours before_;
    NamedColours after_;
    QRgb workspace_before_;
    QPalette palette_before_;
};

bool is_text_role(QPalette::ColorRole role) {
    switch (role) {
    case QPalette::WindowText:
    case QPalette::Text:
    case QPalette::ButtonText:
    case QPalette::BrightText:
    case QPalette::ToolTipText:
    case QPalette::PlaceholderText:
    case QPalette::HighlightedText:
    case QPalette::Link:
    case QPalette::LinkVisited:
        return true;
    default:
        return false;
    }
}

/// The palette of its own a widget is to have in the theme after: the roles it set to a named
/// colour of the look take that colour of the new theme; the roles that held what the
/// application's palette held are left to the application's new palette; a widget whose own
/// background is the workspace grey takes the new workspace grey and the colours of what lies on
/// the workspace. nullopt for a widget without a palette of its own.
std::optional<QPalette> palette_after(const QWidget& widget, const ColourMap& map) {
    if (!widget.testAttribute(Qt::WA_SetPalette)) {
        return std::nullopt;
    }
    const QPalette own = widget.palette();
    bool on_workspace = false;
    for (const QPalette::ColorRole role : {QPalette::Window, QPalette::Base}) {
        on_workspace = on_workspace || (own.isBrushSet(QPalette::Active, role) &&
                                        map.workspace(own.color(QPalette::Active, role)));
    }
    QPalette result;
    result.setResolveMask(0);
    for (const QPalette::ColorGroup group :
         {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        for (int index = 0; index < QPalette::NColorRoles; ++index) {
            const auto role = static_cast<QPalette::ColorRole>(index);
            if (role == QPalette::NoRole || !own.isBrushSet(group, role)) {
                continue;
            }
            const QBrush& brush = own.brush(group, role);
            if (brush.style() != Qt::SolidPattern) {
                result.setBrush(group, role, brush);
                continue;
            }
            const QColor colour = brush.color();
            if (map.from_palette(colour, group, role)) {
                continue;
            }
            const std::optional<QColor> mapped =
                is_text_role(role) ? map.text(colour, on_workspace) : map.fill(colour);
            result.setColor(group, role, mapped.value_or(colour));
        }
    }
    return result;
}

/// Gives the colours of the theme after to the formats of a text that cannot be edited (a console,
/// a browser of notes) and to the marks over a text (extra selections), which hold colours of
/// their own. A text that can be edited keeps its formats: changing them would be a step of its
/// undo.
template <typename Edit> void recolour_text(Edit& edit, const ColourMap& map) {
    const auto recoloured = [&map](QTextCharFormat& format) {
        bool changed = false;
        if (format.hasProperty(QTextFormat::ForegroundBrush) &&
            format.foreground().style() == Qt::SolidPattern) {
            if (const auto colour = map.text(format.foreground().color())) {
                format.setForeground(*colour);
                changed = true;
            }
        }
        if (format.hasProperty(QTextFormat::BackgroundBrush) &&
            format.background().style() == Qt::SolidPattern) {
            if (const auto colour = map.fill(format.background().color())) {
                format.setBackground(*colour);
                changed = true;
            }
        }
        if (format.hasProperty(QTextFormat::TextUnderlineColor)) {
            if (const auto colour = map.text(format.underlineColor())) {
                format.setUnderlineColor(*colour);
                changed = true;
            }
        }
        return changed;
    };
    QList<QTextEdit::ExtraSelection> selections = edit.extraSelections();
    bool selections_changed = false;
    for (QTextEdit::ExtraSelection& selection : selections) {
        selections_changed = recoloured(selection.format) || selections_changed;
    }
    if (selections_changed) {
        edit.setExtraSelections(selections);
    }
    if (!edit.isReadOnly()) {
        return;
    }
    QTextDocument* document = edit.document();
    struct Change {
        int position;
        int length;
        QTextCharFormat format;
    };
    std::vector<Change> changes;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            QTextCharFormat format = fragment.charFormat();
            if (recoloured(format)) {
                changes.push_back({fragment.position(), fragment.length(), format});
            }
        }
    }
    if (changes.empty()) {
        return;
    }
    QTextCursor cursor(document);
    cursor.beginEditBlock();
    for (const Change& change : changes) {
        cursor.setPosition(change.position);
        cursor.setPosition(change.position + change.length, QTextCursor::KeepAnchor);
        cursor.setCharFormat(change.format);
    }
    cursor.endEditBlock();
}

/// After the theme changed from before: the palette of the application, the palettes widgets
/// were given of their own, the colours of texts that hold them, and a new paint of every
/// widget.
void refresh_after_theme(Theme before) {
    const QPalette palette_before = QApplication::palette();
    const QPalette palette = make_palette();
    const ColourMap map(before, theme_in_use, scheme_in_use, palette_before);
    // Worked out before anything changes, so that no colour is taken for one of the new theme.
    std::vector<std::pair<QPointer<QWidget>, QPalette>> own_palettes;
    for (QWidget* widget : QApplication::allWidgets()) {
        if (std::optional<QPalette> own = palette_after(*widget, map)) {
            own_palettes.emplace_back(widget, std::move(*own));
        }
    }
    QApplication::setPalette(palette);
    QToolTip::setPalette(palette);
    for (auto& [widget, own] : own_palettes) {
        if (widget != nullptr) {
            widget->setPalette(own);
        }
    }
    for (QWidget* widget : QApplication::allWidgets()) {
        // An area of windows whose background is the workspace grey (the workspace) takes the new
        // one.
        if (auto* area = qobject_cast<QMdiArea*>(widget)) {
            const QBrush background = area->background();
            if (background.style() == Qt::SolidPattern && map.workspace(background.color())) {
                area->setBackground(*map.fill(background.color()));
            }
        }
        if (auto* text = qobject_cast<QTextEdit*>(widget)) {
            recolour_text(*text, map);
        } else if (auto* plain = qobject_cast<QPlainTextEdit*>(widget)) {
            recolour_text(*plain, map);
        }
        widget->update();
    }
}

} // namespace

const ThemeTones& theme_tones(Theme theme) {
    switch (theme) {
    case Theme::light:
        return light_tones;
    case Theme::dark:
        break;
    }
    return dark_tones;
}

Theme theme() { return theme_in_use; }

void set_theme(Theme theme) {
    if (theme == theme_in_use) {
        return;
    }
    const Theme before = theme_in_use;
    theme_in_use = theme;
    auto* application = qobject_cast<QApplication*>(QCoreApplication::instance());
    if (application == nullptr || !palette_applied) {
        return;
    }
    refresh_after_theme(before);
}

QString theme_key(Theme theme) {
    switch (theme) {
    case Theme::light:
        return QStringLiteral("light");
    case Theme::dark:
        break;
    }
    return QStringLiteral("dark");
}

Theme theme_of_key(const QString& key) {
    for (const Theme theme : {Theme::dark, Theme::light}) {
        if (key == theme_key(theme)) {
            return theme;
        }
    }
    return default_theme;
}

QColor workspace_colour() { return QColor(greys().workspace); }
QColor field_colour() { return QColor(greys().field); }
QColor panel_colour() { return QColor(greys().panel); }
QColor bar_colour() { return QColor(greys().bar); }
QColor title_bar_colour() { return QColor(greys().title_bar); }
QColor control_colour() { return QColor(greys().control); }
QColor hover_colour() { return QColor(greys().hover); }
QColor divider_colour() { return QColor(greys().divider); }
QColor separator_colour() { return QColor(greys().separator); }
QColor window_frame_colour() { return QColor(greys().window_frame); }
QColor quiet_border_colour() { return QColor(greys().quiet_border); }
QColor border_colour() { return QColor(greys().border); }
QColor text_colour() { return QColor(greys().text); }
QColor secondary_text_colour() { return QColor(greys().secondary_text); }
QColor muted_text_colour() { return QColor(greys().muted_text); }
QColor disabled_text_colour() { return QColor(greys().disabled_text); }
QColor disabled_selected_text_colour() { return QColor(greys().disabled_selected_text); }
QColor workspace_text_colour() { return QColor(greys().workspace_text); }
QColor problem_colour() { return QColor(greys().problem); }
QColor guide_colour() { return QColor(greys().guide); }

const AccentTones& accent_tones(AccentScheme scheme) { return accent_tones(scheme, theme_in_use); }

const AccentTones& accent_tones(AccentScheme scheme, Theme theme) {
    const bool light = theme == Theme::light;
    switch (scheme) {
    case AccentScheme::violet:
        return light ? light_violet_tones : violet_tones;
    case AccentScheme::teal:
        break;
    }
    return light ? light_teal_tones : teal_tones;
}

AccentScheme accent_scheme() { return scheme_in_use; }

void set_accent_scheme(AccentScheme scheme) {
    if (scheme == scheme_in_use) {
        return;
    }
    scheme_in_use = scheme;
    auto* application = qobject_cast<QApplication*>(QCoreApplication::instance());
    if (application == nullptr || !palette_applied) {
        return;
    }
    // The palette holds the selection of text and the links; the other tones are read by the
    // style and by widgets that draw themselves whenever they paint, so a new paint suffices.
    const QPalette palette = make_palette();
    QApplication::setPalette(palette);
    QToolTip::setPalette(palette);
    for (QWidget* widget : QApplication::allWidgets()) {
        widget->update();
    }
}

QString accent_scheme_key(AccentScheme scheme) {
    switch (scheme) {
    case AccentScheme::violet:
        return QStringLiteral("violet");
    case AccentScheme::teal:
        break;
    }
    return QStringLiteral("teal");
}

AccentScheme accent_scheme_of_key(const QString& key) {
    for (const AccentScheme scheme : {AccentScheme::teal, AccentScheme::violet}) {
        if (key == accent_scheme_key(scheme)) {
            return scheme;
        }
    }
    return default_accent_scheme;
}

QColor accent_colour() { return QColor(tones().accent); }
QColor accent_hover_colour() { return QColor(tones().hover); }
QColor accent_pressed_colour() { return QColor(tones().pressed); }
QColor on_accent_colour() { return QColor(tones().on_accent); }
QColor focus_colour() { return QColor(tones().focus); }
QColor muted_accent_colour() { return QColor(tones().muted); }
QColor workspace_accent_colour() { return QColor(tones().workspace_accent); }
QColor workspace_focus_colour() { return QColor(tones().workspace_focus); }
QColor workspace_muted_accent_colour() { return QColor(tones().workspace_muted); }

QColor selection_colour(const QColor& surface, bool under_pointer) {
    const AccentTones& t = tones();
    return mix(QColor(t.tint), surface,
               under_pointer ? t.selection_hover_share : t.selection_share);
}

QColor selected_text_colour() { return QColor(greys().selected_text); }

void draw_panel_row_background(QPainter& painter, const QStyleOptionViewItem& option, bool current,
                               bool bar, std::optional<int> bar_left) {
    QStyleOptionViewItem background = option;
    background.state.setFlag(QStyle::State_Selected, current);
    const QWidget* widget = option.widget;
    const QStyle* style = widget != nullptr ? widget->style() : QApplication::style();
    style->drawPrimitive(QStyle::PE_PanelItemViewItem, &background, &painter, widget);
    if (current && bar) {
        const QRect& rect = option.rect;
        painter.fillRect(
            QRect(bar_left.value_or(rect.left()), rect.top(), current_row_bar_width, rect.height()),
            accent_colour());
    }
}

QColor checked_colour(const QColor& surface, bool under_pointer) {
    const AccentTones& t = tones();
    return mix(QColor(t.tint), surface, under_pointer ? t.checked_hover_share : t.checked_share);
}

QColor close_button_colour(bool pressed) {
    return mix(problem_colour(), title_bar_colour(), pressed ? close_pressed_share : close_share);
}

QColor row_hover_colour(const QColor& surface) {
    return towards_emphasis(theme_in_use, surface, row_hover_share);
}

QColor alternate_row_colour(const QColor& surface) {
    return towards_emphasis(theme_in_use, surface, alternate_row_share);
}

QColor slider_knob_colour(bool enabled, bool under_pointer) {
    const ThemeTones& g = greys();
    return QColor(!enabled ? g.knob_disabled : under_pointer ? g.knob_hover : g.knob);
}

QColor slider_knob_rim_colour(bool enabled, bool under_pointer) {
    const ThemeTones& g = greys();
    return QColor(!enabled ? g.knob_rim_disabled : under_pointer ? g.knob_rim_hover : g.knob_rim);
}

QColor channel_colour(std::size_t channel) {
    const auto& channels = greys().channels;
    return QColor(channels[channel % channels.size()]);
}

QColor level_swatch_colour(double level) {
    return mix(QColor(dark_tones.text), QColor(dark_tones.workspace), level);
}

QColor hue_swatch_colour(double hue, double saturation) {
    const auto weights = channel_colour_weights(
        ChannelColour{.hue = hue, .strength = 1.0, .saturation = std::clamp(saturation, 0.0, 1.0)});
    return QColor::fromRgbF(static_cast<float>(weights[0]), static_cast<float>(weights[1]),
                            static_cast<float>(weights[2]));
}

QColor chroma_hue_colour(double hue) {
    // The difference from grey with the chroma vector (cos h, sin h) and the mean 0, stretched
    // to the hexcone's surface: the least channel 0, the largest 1.
    const double angle = hue * std::numbers::pi / 180.0;
    const double a = std::cos(angle);
    const double b = std::sin(angle);
    const std::array<double, 3> offset{2.0 * a / 3.0, -a / 3.0 + b / std::sqrt(3.0),
                                       -a / 3.0 - b / std::sqrt(3.0)};
    const double low = std::min({offset[0], offset[1], offset[2]});
    const double high = std::max({offset[0], offset[1], offset[2]});
    const auto channel = [&](std::size_t c) {
        return static_cast<float>(std::clamp((offset[c] - low) / (high - low), 0.0, 1.0));
    };
    return QColor::fromRgbF(channel(0), channel(1), channel(2));
}

QColor map_scale_colour(double level) {
    // Nine evenly spaced anchors of viridis.
    static constexpr std::array<std::array<int, 3>, 9> anchors{{{68, 1, 84},
                                                                {71, 44, 122},
                                                                {59, 81, 139},
                                                                {44, 113, 142},
                                                                {33, 144, 141},
                                                                {39, 173, 129},
                                                                {92, 200, 99},
                                                                {170, 220, 50},
                                                                {253, 231, 37}}};
    const double position = std::clamp(std::isfinite(level) ? level : 0.0, 0.0, 1.0) *
                            static_cast<double>(anchors.size() - 1);
    const auto below = std::min(static_cast<std::size_t>(position), anchors.size() - 2);
    const double share = position - static_cast<double>(below);
    const auto& low = anchors[below];
    const auto& high = anchors[below + 1];
    return mix(QColor(high[0], high[1], high[2]), QColor(low[0], low[1], low[2]), share);
}

QColor mix(const QColor& a, const QColor& b, double share_of_a) {
    const double t = std::clamp(share_of_a, 0.0, 1.0);
    const auto channel = [t](int x, int y) {
        return static_cast<int>(std::lround(t * x + (1.0 - t) * y));
    };
    return QColor(channel(a.red(), b.red()), channel(a.green(), b.green()),
                  channel(a.blue(), b.blue()));
}

double relative_luminance(const QColor& colour) {
    const QColor rgb = colour.toRgb();
    return 0.2126 * linear_channel(rgb.red()) + 0.7152 * linear_channel(rgb.green()) +
           0.0722 * linear_channel(rgb.blue());
}

double contrast_ratio(const QColor& a, const QColor& b) {
    const double la = relative_luminance(a);
    const double lb = relative_luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

void set_button_look(QAbstractButton& button, ButtonLook look) {
    button.setProperty(style_property::button_look, static_cast<int>(look));
    // The primary look has semibold text and so another size.
    button.updateGeometry();
    button.update();
}

ButtonLook button_look(const QAbstractButton& button) { return button_look_of(&button); }

void set_switch_look(QCheckBox& box, bool on) {
    box.setProperty(style_property::switch_look, on);
    box.updateGeometry();
    box.update();
}

bool has_switch_look(const QCheckBox& box) { return has_switch_look_property(&box); }

QColor workspace_logo_colour() { return QColor(greys().workspace_logo); }

QColor workspace_logo_star_colour() {
    // The trace of the scheme is its tint as the dark theme has it, the brighter hue, in both
    // themes: a darker tint would only grey the star.
    return mix(QColor(accent_tones(scheme_in_use, Theme::dark).tint),
               QColor(greys().workspace_logo_star), workspace_logo_star_share);
}

std::span<const int> program_icon_sizes() {
    static constexpr std::array sizes{16, 20, 24, 32, 40, 48, 64, 128, 256, 512};
    return sizes;
}

QFont fixed_width_font(const QFont& like) {
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (like.pointSizeF() > 0.0) {
        fixed.setPointSizeF(like.pointSizeF());
    } else if (like.pixelSize() > 0) {
        fixed.setPixelSize(like.pixelSize());
    }
    return fixed;
}

QIcon program_icon() {
    QIcon icon;
    for (const int size : program_icon_sizes()) {
        icon.addFile(QStringLiteral(":/icons/starbench-%1.png").arg(size), QSize(size, size));
    }
    return icon;
}

QStyle* make_style() { return new StarbenchStyle; }

void apply_style(QApplication& application) {
    application.setStyle(make_style());
#ifndef Q_OS_MACOS
    // On macOS the window icon of the application is the icon of the Dock; the bundle's own
    // (Starbench.icns, drawn in the grid of macOS) is the one to keep there.
    QApplication::setWindowIcon(program_icon());
#endif
    const QPalette palette = make_palette();
    application.setPalette(palette);
    QToolTip::setPalette(palette);
    palette_applied = true;
}

} // namespace starbench::app
