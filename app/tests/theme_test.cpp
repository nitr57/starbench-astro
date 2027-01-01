// SPDX-License-Identifier: GPL-3.0-or-later

// The themes of the look (style.h): dark is the default and light the other; every named colour
// has a value in both; the workspace is a neutral grey darker than every surface, near black in
// the dark theme and a mid grey in the light one, and what lies on it keeps its contrast there;
// the steps of brightness go the way docs/developer/ui-principles.md says; the contrast rules hold
// in both themes and both accent schemes; the controls drawn in the light theme have the fills and
// lines of its tokens; the theme is stored and read at the start; a new theme restyles open windows
// at once, palettes of their own, read-only texts, the workspace and the grey around images
// included; symbols keep their contrast in both; and the settings page offers the choice. The
// probes look at fills and lines away from text, so that they hold with any font; nothing waits for
// time or reaches the network.

#include "about_dialog.h"
#include "app_test_support.h"
#include "floating_process_window.h"
#include "history_panel.h"
#include "icons.h"
#include "image_window.h"
#include "layers_panel.h"
#include "main_window.h"
#include "process_symbols.h"
#include "process_window.h"
#include "settings.h"
#include "settings_dialog.h"
#include "small_widgets.h"
#include "start_picture.h"
#include "style.h"
#include "test_support.h"
#include "tool_panel.h"
#include "workspace_background.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "image_view.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFont>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QStyle>
#include <QStyleOption>
#include <QTest>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QThreadPool>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace starbench::app;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::array<Theme, 2> both_themes{Theme::dark, Theme::light};
constexpr std::array<AccentScheme, 2> both_schemes{AccentScheme::teal, AccentScheme::violet};

/// Uses a theme and a scheme for the time of a test, and those before it afterwards.
class LookInUse {
  public:
    explicit LookInUse(Theme theme_wanted, AccentScheme scheme = accent_scheme())
        : theme_before_(theme()), scheme_before_(accent_scheme()) {
        set_theme(theme_wanted);
        set_accent_scheme(scheme);
    }
    ~LookInUse() {
        set_theme(theme_before_);
        set_accent_scheme(scheme_before_);
    }

    LookInUse(const LookInUse&) = delete;
    LookInUse& operator=(const LookInUse&) = delete;
    LookInUse(LookInUse&&) = delete;
    LookInUse& operator=(LookInUse&&) = delete;

  private:
    Theme theme_before_;
    AccentScheme scheme_before_;
};

std::string describe(const QColor& colour) { return colour.name().toStdString(); }

std::string name_of(Theme chosen) { return theme_key(chosen).toStdString(); }

bool near(const QColor& a, const QColor& b, int tolerance = 2) {
    return std::abs(a.red() - b.red()) <= tolerance &&
           std::abs(a.green() - b.green()) <= tolerance &&
           std::abs(a.blue() - b.blue()) <= tolerance;
}

bool neutral(const QColor& colour) {
    return colour.red() == colour.green() && colour.green() == colour.blue();
}

QImage canvas(QSize size, int ratio, const QColor& fill) {
    QImage image(size * ratio, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(fill);
    return image;
}

/// The colour at a point in device-independent pixels.
QColor at(const QImage& image, int x, int y) {
    const int ratio = static_cast<int>(std::lround(image.devicePixelRatio()));
    return image.pixelColor(x * ratio, y * ratio);
}

QStyle& style() { return *QApplication::style(); }

void settle() {
    QApplication::sendPostedEvents();
    QApplication::processEvents();
}

/// Every named colour of the look that has no argument, by its name.
std::vector<std::pair<const char*, std::function<QColor()>>> named_colours() {
    return {
        {"workspace", workspace_colour},
        {"field", field_colour},
        {"panel", panel_colour},
        {"bar", bar_colour},
        {"title bar", title_bar_colour},
        {"control", control_colour},
        {"hover", hover_colour},
        {"divider", divider_colour},
        {"separator", separator_colour},
        {"window frame", window_frame_colour},
        {"quiet border", quiet_border_colour},
        {"border", border_colour},
        {"text", text_colour},
        {"secondary text", secondary_text_colour},
        {"muted text", muted_text_colour},
        {"disabled text", disabled_text_colour},
        {"disabled selected text", disabled_selected_text_colour},
        {"workspace text", workspace_text_colour},
        {"accent", accent_colour},
        {"accent under the pointer", accent_hover_colour},
        {"accent pressed", accent_pressed_colour},
        {"on accent", on_accent_colour},
        {"focus", focus_colour},
        {"muted accent", muted_accent_colour},
        {"accent on the workspace", workspace_accent_colour},
        {"focus on the workspace", workspace_focus_colour},
        {"muted accent on the workspace", workspace_muted_accent_colour},
        {"problem", problem_colour},
        {"selection", [] { return selection_colour(); }},
        {"selection under the pointer", [] { return selection_colour(panel_colour(), true); }},
        {"selected text", selected_text_colour},
        {"checked", [] { return checked_colour(); }},
        {"checked under the pointer", [] { return checked_colour(bar_colour(), true); }},
        {"close button", [] { return close_button_colour(); }},
        {"close button pressed", [] { return close_button_colour(true); }},
        {"row under the pointer", [] { return row_hover_colour(panel_colour()); }},
        {"alternate row", [] { return alternate_row_colour(field_colour()); }},
        {"slider knob", [] { return slider_knob_colour(true, false); }},
        {"slider knob under the pointer", [] { return slider_knob_colour(true, true); }},
        {"slider knob disabled", [] { return slider_knob_colour(false, false); }},
        {"slider knob rim", [] { return slider_knob_rim_colour(true, false); }},
        {"line of no change", guide_colour},
        {"red", [] { return channel_colour(0); }},
        {"green", [] { return channel_colour(1); }},
        {"blue", [] { return channel_colour(2); }},
        {"black point", [] { return level_swatch_colour(0.0); }},
        {"midtones", [] { return level_swatch_colour(0.5); }},
        {"white point", [] { return level_swatch_colour(1.0); }},
        {"workspace logo", workspace_logo_colour},
        {"workspace logo star", workspace_logo_star_colour},
    };
}

/// The colours that are the same in both themes: the swatches of the levels, as the handles of
/// the black point, the midtones and the white point show them.
const std::set<std::string>& shared_names() {
    static const std::set<std::string> names{"black point", "midtones", "white point"};
    return names;
}

/// The CIELAB chroma of a colour (D65).
double chroma(const QColor& colour) {
    const auto linear = [](int value) {
        const double c = value / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const double r = linear(colour.red());
    const double g = linear(colour.green());
    const double b = linear(colour.blue());
    const double x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047;
    const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    const double z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883;
    const auto f = [](double v) { return v > 0.008856 ? std::cbrt(v) : 7.787 * v + 16.0 / 116.0; };
    return std::hypot(500.0 * (f(x) - f(y)), 200.0 * (f(y) - f(z)));
}

/// The least and the most a channel of the light theme's workspace grey may be: a mid grey, no
/// longer black, yet dark enough that the dark background of a stretched image is not washed out
/// beside it.
constexpr int light_workspace_least = 0x4a;
constexpr int light_workspace_most = 0x70;

/// The surfaces text and controls lie on in the theme in use; in the dark theme also the
/// workspace, which is darker than all of them. In the light theme text lies on the workspace only
/// in workspace_text_colour().
std::vector<QColor> text_surfaces() {
    std::vector<QColor> surfaces{field_colour(),     panel_colour(),   bar_colour(),
                                 title_bar_colour(), control_colour(), hover_colour()};
    if (theme() == Theme::dark) {
        surfaces.push_back(workspace_colour());
    }
    return surfaces;
}

/// The large fills of a theme that never come from the other: its surfaces (the workspace aside,
/// which is checked by itself).
std::vector<QColor> own_surfaces(Theme chosen) {
    const ThemeTones& g = theme_tones(chosen);
    return {QColor(g.field),     QColor(g.panel),   QColor(g.bar),
            QColor(g.title_bar), QColor(g.control), QColor(g.hover)};
}

/// How many runs of at least length pixels of one of the colours, exactly, lie along the rows of
/// the image. Text never makes such runs of a fill; a widget left in the other theme does.
int runs_of(const QImage& image, const std::vector<QColor>& colours, int length) {
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    std::set<QRgb> wanted;
    for (const QColor& colour : colours) {
        wanted.insert(colour.rgb());
    }
    int runs = 0;
    for (int y = 0; y < rgb.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(rgb.constScanLine(y));
        int run = 0;
        QRgb last = 0;
        for (int x = 0; x < rgb.width(); ++x) {
            const QRgb pixel = line[x];
            if (wanted.count(pixel) != 0 && (run == 0 || pixel == last)) {
                ++run;
            } else {
                run = wanted.count(pixel) != 0 ? 1 : 0;
            }
            last = pixel;
            if (run == length) {
                ++runs;
            }
        }
    }
    return runs;
}

int pixels_equal(const QImage& image, const QColor& colour) {
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    int count = 0;
    for (int y = 0; y < rgb.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(rgb.constScanLine(y));
        for (int x = 0; x < rgb.width(); ++x) {
            count += line[x] == colour.rgb() ? 1 : 0;
        }
    }
    return count;
}

/// Counts the paint events of widgets.
class PaintCounter : public QObject {
  public:
    explicit PaintCounter(const std::vector<QWidget*>& widgets) {
        for (QWidget* widget : widgets) {
            widget->installEventFilter(this);
            counts_[widget] = 0;
        }
    }
    void reset() {
        for (auto& [widget, count] : counts_) {
            count = 0;
        }
    }
    [[nodiscard]] int count(QWidget* widget) const { return counts_.at(widget); }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Paint) {
            if (auto found = counts_.find(static_cast<QWidget*>(watched)); found != counts_.end()) {
                ++found->second;
            }
        }
        return QObject::eventFilter(watched, event);
    }

  private:
    std::map<QWidget*, int> counts_;
};

/// The foreground colours of the text of a document, without their alpha.
std::set<QRgb> text_colours(const QTextDocument& document) {
    std::set<QRgb> colours;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextCharFormat format = it.fragment().charFormat();
            if (format.hasProperty(QTextFormat::ForegroundBrush)) {
                colours.insert(format.foreground().color().rgb());
            }
        }
    }
    return colours;
}

/// The pixel of the image that differs most in luminance from the colour, within the rectangle.
QColor farthest_from(const QImage& image, const QRect& area, const QColor& from) {
    QColor farthest = from;
    double most = 0.0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const QColor pixel = at(image, x, y);
            const double difference =
                std::abs(relative_luminance(pixel) - relative_luminance(from));
            if (difference > most) {
                most = difference;
                farthest = pixel;
            }
        }
    }
    return farthest;
}

/// The colour of the most opaque pixel of an icon.
QColor strongest(const QImage& symbol) {
    QColor result(0, 0, 0, 0);
    for (int y = 0; y < symbol.height(); ++y) {
        for (int x = 0; x < symbol.width(); ++x) {
            if (symbol.pixelColor(x, y).alpha() > result.alpha()) {
                result = symbol.pixelColor(x, y);
            }
        }
    }
    return result;
}

QComboBox* theme_box(SettingsDialog& dialog) {
    auto* box = dialog.findChild<QComboBox*>(QStringLiteral("theme"));
    REQUIRE(box != nullptr);
    return box;
}

void choose(QComboBox& box, Theme chosen) {
    const int index = box.findData(QVariant::fromValue(static_cast<int>(chosen)));
    REQUIRE(index >= 0);
    box.setCurrentIndex(index);
}

Theme shown(QComboBox& box) { return static_cast<Theme>(box.currentData().toInt()); }

} // namespace

TEST_CASE("themes: dark is the default and a theme is stored by its word", "[app][style][theme]") {
    CHECK(default_theme == Theme::dark);
    for (const Theme chosen : both_themes) {
        CHECK(theme_of_key(theme_key(chosen)) == chosen);
    }
    CHECK(theme_key(Theme::dark) == QStringLiteral("dark"));
    CHECK(theme_key(Theme::light) == QStringLiteral("light"));
    CHECK(theme_of_key(QStringLiteral("sepia")) == Theme::dark);
    CHECK(theme_of_key(QString()) == Theme::dark);

    // A settings file without the choice: dark, and the settings use it when they are made.
    LookInUse light(Theme::light);
    const std::filesystem::path directory = starbench::test::fresh_directory("app_theme_default");
    QSettings store(QString::fromStdString((directory / "settings.ini").string()),
                    QSettings::IniFormat);
    const HistoryStorage storage{HistorySettings{}};
    {
        Settings settings(store, QStringLiteral("unused"), std::nullopt, storage);
        CHECK(settings.theme() == Theme::dark);
        CHECK(theme() == Theme::dark);
        CHECK(panel_colour() == QColor(theme_tones(Theme::dark).panel));
        settings.set_theme(Theme::light);
        CHECK(theme() == Theme::light);
        CHECK(store.value(QStringLiteral("appearance/theme")).toString() ==
              QStringLiteral("light"));
    }
    // The program starts again: its settings bring the theme back before any window.
    set_theme(Theme::dark);
    Settings again(store, QStringLiteral("unused"), std::nullopt, storage);
    CHECK(again.theme() == Theme::light);
    CHECK(theme() == Theme::light);
    CHECK(QApplication::palette().color(QPalette::Window) ==
          QColor(theme_tones(Theme::light).panel));
}

TEST_CASE("themes: every named colour has a value in both themes, the workspace a neutral grey in "
          "each",
          "[app][style][theme]") {
    for (const AccentScheme scheme : both_schemes) {
        INFO("scheme " << accent_scheme_key(scheme).toStdString());
        std::map<std::string, std::map<Theme, QColor>> values;
        for (const Theme chosen : both_themes) {
            LookInUse look(chosen, scheme);
            for (const auto& [name, get] : named_colours()) {
                const QColor colour = get();
                INFO(name << " in " << name_of(chosen));
                CHECK(colour.isValid());
                CHECK(colour.alpha() == 255);
                values[name][chosen] = colour;
            }
        }
        for (const auto& [name, by_theme] : values) {
            INFO(name << ": dark " << describe(by_theme.at(Theme::dark)) << ", light "
                      << describe(by_theme.at(Theme::light)));
            if (shared_names().count(name) != 0) {
                CHECK(by_theme.at(Theme::dark) == by_theme.at(Theme::light));
            } else if (name != "slider knob under the pointer") {
                // The white knob of the dark theme under the pointer is white in both.
                CHECK(by_theme.at(Theme::dark) != by_theme.at(Theme::light));
            }
        }
        // The dark theme's workspace is as it was; the light theme's a neutral mid grey.
        const QColor dark = values.at("workspace").at(Theme::dark);
        CHECK(neutral(dark));
        CHECK(dark == QColor(0x13, 0x13, 0x13));
        const QColor light = values.at("workspace").at(Theme::light);
        CHECK(neutral(light));
        CHECK(light.red() >= light_workspace_least);
        CHECK(light.red() <= light_workspace_most);
        // In the dark theme what lies on the workspace takes the accent's own tones.
        LookInUse look(Theme::dark, scheme);
        CHECK(workspace_accent_colour() == accent_colour());
        CHECK(workspace_focus_colour() == focus_colour());
        CHECK(workspace_muted_accent_colour() == muted_accent_colour());
        CHECK(workspace_text_colour() == muted_text_colour());
    }
    // The tones of a theme are what its functions give.
    for (const Theme chosen : both_themes) {
        LookInUse look(chosen);
        const ThemeTones& g = theme_tones(chosen);
        CHECK(QColor(g.panel) == panel_colour());
        CHECK(QColor(g.text) == text_colour());
        CHECK(QColor(g.selected_text) == selected_text_colour());
        CHECK(&accent_tones(accent_scheme()) == &accent_tones(accent_scheme(), chosen));
    }
    // No colour of the light theme is a colour of the dark one: a colour a widget keeps of one
    // theme is never taken for one of the other.
    const auto colours = [](Theme chosen) {
        const ThemeTones& g = theme_tones(chosen);
        std::vector<QRgb> all{g.workspace,
                              g.workspace_text,
                              g.field,
                              g.panel,
                              g.bar,
                              g.title_bar,
                              g.control,
                              g.hover,
                              g.divider,
                              g.separator,
                              g.window_frame,
                              g.quiet_border,
                              g.border,
                              g.text,
                              g.secondary_text,
                              g.muted_text,
                              g.disabled_text,
                              g.disabled_selected_text,
                              g.problem,
                              g.guide};
        for (const AccentScheme scheme : both_schemes) {
            const AccentTones& a = accent_tones(scheme, chosen);
            for (const QRgb tone : {a.accent, a.hover, a.pressed, a.focus, a.muted,
                                    a.workspace_accent, a.workspace_focus, a.workspace_muted}) {
                all.push_back(tone);
            }
        }
        return all;
    };
    const std::vector<QRgb> dark = colours(Theme::dark);
    for (const QRgb light : colours(Theme::light)) {
        INFO(describe(QColor(light)));
        CHECK(std::find(dark.begin(), dark.end(), light) == dark.end());
    }
}

TEST_CASE("themes: the greys are neutral and step the documented way", "[app][style][theme]") {
    for (const Theme chosen : both_themes) {
        INFO("theme " << name_of(chosen));
        LookInUse look(chosen);
        for (const QColor& grey :
             {workspace_colour(), field_colour(), panel_colour(), bar_colour(), title_bar_colour(),
              control_colour(), hover_colour(), divider_colour(), separator_colour(),
              window_frame_colour(), quiet_border_colour(), border_colour(), text_colour(),
              secondary_text_colour(), muted_text_colour(), disabled_text_colour(),
              disabled_selected_text_colour(), selected_text_colour(), workspace_text_colour()}) {
            INFO(describe(grey));
            CHECK(neutral(grey));
        }
        const auto l = [](const QColor& colour) { return relative_luminance(colour); };
        // A control and a field differ from their panel by their fill.
        CHECK(contrast_ratio(control_colour(), panel_colour()) > 1.15);
        CHECK(contrast_ratio(field_colour(), panel_colour()) > 1.05);
        if (chosen == Theme::dark) {
            // From the workspace up: panels, bars, title bars, controls, the hover fill; fields
            // darker than their panel; text brightest, weaker text darker.
            CHECK(l(divider_colour()) < l(workspace_colour()));
            CHECK(l(workspace_colour()) < l(field_colour()));
            CHECK(l(field_colour()) < l(panel_colour()));
            CHECK(l(panel_colour()) < l(bar_colour()));
            CHECK(l(bar_colour()) < l(title_bar_colour()));
            CHECK(l(title_bar_colour()) < l(control_colour()));
            CHECK(l(control_colour()) < l(hover_colour()));
            CHECK(l(hover_colour()) < l(separator_colour()));
            CHECK(l(text_colour()) > l(secondary_text_colour()));
            CHECK(l(secondary_text_colour()) > l(muted_text_colour()));
            CHECK(l(muted_text_colour()) > l(disabled_text_colour()));
            CHECK(l(disabled_selected_text_colour()) < l(secondary_text_colour()));
        } else {
            // From the fields down: fields lighter than their panel, bars a step darker, title
            // bars darker again, controls darker as fills, the hover fill and the pressed fill
            // (the separator) darker still; lines darker than the fills they lie on; text
            // darkest, weaker text lighter.
            CHECK(l(field_colour()) > l(panel_colour()));
            CHECK(l(panel_colour()) > l(bar_colour()));
            CHECK(l(bar_colour()) > l(title_bar_colour()));
            CHECK(l(title_bar_colour()) > l(control_colour()));
            CHECK(l(control_colour()) > l(hover_colour()));
            CHECK(l(hover_colour()) > l(separator_colour()));
            CHECK(l(separator_colour()) > l(quiet_border_colour()));
            CHECK(l(quiet_border_colour()) > l(window_frame_colour()));
            CHECK(l(window_frame_colour()) > l(border_colour()));
            for (const QColor& surface : {field_colour(), panel_colour(), bar_colour(),
                                          title_bar_colour(), control_colour()}) {
                CHECK(l(divider_colour()) < l(surface));
            }
            CHECK(l(text_colour()) < l(secondary_text_colour()));
            CHECK(l(secondary_text_colour()) < l(muted_text_colour()));
            CHECK(l(muted_text_colour()) < l(disabled_text_colour()));
            CHECK(l(disabled_selected_text_colour()) > l(secondary_text_colour()));
            // The workspace is the darkest surface: darker than every fill and line of the
            // interface; only text is darker.
            for (const QColor& grey :
                 {field_colour(), panel_colour(), bar_colour(), title_bar_colour(),
                  control_colour(), hover_colour(), divider_colour(), separator_colour(),
                  quiet_border_colour(), window_frame_colour(), border_colour()}) {
                CHECK(l(workspace_colour()) < l(grey));
            }
        }
        // What a row under the pointer and an alternate row move towards: brighter in the dark
        // theme, darker in the light one; a selected row and a checked button likewise.
        const bool brighter = chosen == Theme::dark;
        for (const QColor& surface : {panel_colour(), field_colour()}) {
            CHECK((l(row_hover_colour(surface)) > l(surface)) == brighter);
            CHECK((l(alternate_row_colour(surface)) > l(surface)) == brighter);
            CHECK((l(selection_colour(surface)) > l(surface)) == brighter);
        }
        CHECK((l(checked_colour(bar_colour())) > l(bar_colour())) == brighter);
        CHECK((l(hover_colour()) > l(control_colour())) == brighter);
        CHECK((l(separator_colour()) > l(hover_colour())) == brighter);
    }
}

TEST_CASE("themes: contrast in both themes and both accent schemes", "[app][style][theme]") {
    for (const Theme chosen : both_themes) {
        for (const AccentScheme scheme : both_schemes) {
            INFO("theme " << name_of(chosen) << ", scheme "
                          << accent_scheme_key(scheme).toStdString());
            LookInUse look(chosen, scheme);
            for (const QColor& surface : text_surfaces()) {
                INFO("surface " << describe(surface));
                CHECK(contrast_ratio(text_colour(), surface) >= 7.0);
                CHECK(contrast_ratio(secondary_text_colour(), surface) >= 4.5);
                CHECK(contrast_ratio(disabled_text_colour(), surface) >= 3.0);
                CHECK(contrast_ratio(accent_colour(), surface) >= 3.0);
                CHECK(contrast_ratio(focus_colour(), surface) >= 3.0);
            }
            for (const QColor& surface :
                 {field_colour(), panel_colour(), bar_colour(), title_bar_colour()}) {
                INFO("surface " << describe(surface));
                CHECK(contrast_ratio(muted_text_colour(), surface) >= 4.5);
                CHECK(contrast_ratio(problem_colour(), surface) >= 4.5);
                CHECK(contrast_ratio(guide_colour(), surface) >= 3.0);
                CHECK(contrast_ratio(channel_colour(0), surface) >= 3.0);
                CHECK(contrast_ratio(channel_colour(1), surface) >= 3.0);
                CHECK(contrast_ratio(channel_colour(2), surface) >= 3.0);
            }
            for (const QColor& surface :
                 {field_colour(), panel_colour(), bar_colour(), control_colour(), hover_colour()}) {
                INFO("surface " << describe(surface));
                CHECK(contrast_ratio(border_colour(), surface) >= 3.0);
            }
            // What lies on the workspace: its text, the accent of marks, drop frames, selected
            // minimised windows and process icons, the focus ring of a process icon, the frame of
            // the active window and of the others, and the lock-up, quiet: a grey 1.17:1 above
            // the surface and a star at most 1.45:1, below 8 in chroma.
            const QColor workspace = workspace_colour();
            CHECK(contrast_ratio(workspace_text_colour(), workspace) >= 4.5);
            CHECK(contrast_ratio(workspace_accent_colour(), workspace) >= 3.0);
            CHECK(contrast_ratio(workspace_focus_colour(), workspace) >= 3.0);
            CHECK(contrast_ratio(workspace_muted_accent_colour(), workspace) >= 3.0);
            CHECK(contrast_ratio(window_frame_colour(), workspace) >= 2.0);
            CHECK(contrast_ratio(muted_accent_colour(), title_bar_colour()) >= 2.0);
            CHECK(relative_luminance(workspace_logo_colour()) > relative_luminance(workspace));
            CHECK(contrast_ratio(workspace_logo_colour(), workspace) < 1.2);
            CHECK(contrast_ratio(workspace_logo_colour(), workspace) > 1.1);
            CHECK(chroma(workspace_logo_colour()) < 0.5);
            CHECK(contrast_ratio(workspace_logo_star_colour(), workspace) <= 1.45);
            CHECK(contrast_ratio(workspace_logo_star_colour(), workspace) >
                  contrast_ratio(workspace_logo_colour(), workspace));
            CHECK(chroma(workspace_logo_star_colour()) < 8.0);
            CHECK(chroma(workspace_logo_star_colour()) > 2.0);
            // A process icon is a chip apart from the workspace by its fill, its text legible
            // on it; a minimised window's bar likewise, also selected.
            CHECK(contrast_ratio(control_colour(), workspace) >= 1.15);
            CHECK(contrast_ratio(title_bar_colour(), workspace) >= 1.15);
            CHECK(contrast_ratio(selection_colour(title_bar_colour()), workspace) >= 1.15);
            // The accent dashes of a preview along the view, over the grey around the image.
            CHECK(contrast_ratio(ImageView::preview_colour(), workspace) >= 3.0);
            // A pressed fill under the focus ring.
            CHECK(contrast_ratio(focus_colour(), separator_colour()) >= 3.0);
            // Focus is more than a change of hue: far from the quiet border in brightness.
            const double focus = relative_luminance(focus_colour());
            const double quiet = relative_luminance(quiet_border_colour());
            CHECK(std::max(focus, quiet) > 3.0 * std::min(focus, quiet));
            // The fills of the accent and the text on them.
            for (const QColor& fill :
                 {accent_colour(), accent_hover_colour(), accent_pressed_colour()}) {
                CHECK(contrast_ratio(on_accent_colour(), fill) >= 4.5);
            }
            CHECK(contrast_ratio(accent_hover_colour(), accent_colour()) >= 1.1);
            CHECK(contrast_ratio(accent_pressed_colour(), accent_colour()) >= 1.1);
            CHECK(contrast_ratio(accent_pressed_colour(), accent_hover_colour()) >= 1.1);
            // Selected rows on panels and in fields, also under the pointer.
            for (const QColor& surface : {panel_colour(), field_colour()}) {
                INFO("surface " << describe(surface));
                for (const bool over : {false, true}) {
                    const QColor selection = selection_colour(surface, over);
                    CHECK(contrast_ratio(selected_text_colour(), selection) >= 9.0);
                    CHECK(contrast_ratio(text_colour(), selection) >= 7.0);
                    CHECK(contrast_ratio(disabled_selected_text_colour(), selection) >= 3.0);
                    CHECK(contrast_ratio(selection, surface) >= 1.2);
                }
                CHECK(contrast_ratio(selected_text_colour(), disabled_selected_text_colour()) >=
                      2.5);
                CHECK(contrast_ratio(text_colour(), row_hover_colour(surface)) >= 7.0);
            }
            // A checked button differs from the bar and from the hover fill by brightness.
            CHECK(contrast_ratio(checked_colour(bar_colour()), bar_colour()) >= 1.4);
            CHECK(contrast_ratio(checked_colour(bar_colour()), hover_colour()) >= 1.15);
            CHECK(contrast_ratio(selected_text_colour(), checked_colour(bar_colour(), true)) >=
                  4.5);
            // The close button of a title bar.
            CHECK(contrast_ratio(text_colour(), close_button_colour()) >= 4.5);
            CHECK(contrast_ratio(text_colour(), close_button_colour(true)) >= 4.5);
            // The palette of the application, for what Qt draws by itself (native dialogs,
            // placeholders, tooltips, links).
            const QPalette palette = QApplication::palette();
            CHECK(palette.color(QPalette::Window) == panel_colour());
            CHECK(palette.color(QPalette::Base) == field_colour());
            CHECK(palette.color(QPalette::Link) == accent_colour());
            const struct {
                QPalette::ColorRole text;
                QPalette::ColorRole background;
            } pairs[] = {{QPalette::WindowText, QPalette::Window},
                         {QPalette::Text, QPalette::Base},
                         {QPalette::ButtonText, QPalette::Button},
                         {QPalette::ToolTipText, QPalette::ToolTipBase},
                         {QPalette::PlaceholderText, QPalette::Base},
                         {QPalette::HighlightedText, QPalette::Highlight},
                         {QPalette::Link, QPalette::Window},
                         {QPalette::Link, QPalette::Base},
                         {QPalette::BrightText, QPalette::Midlight}};
            for (const auto& pair : pairs) {
                INFO("roles " << pair.text << " on " << pair.background);
                for (const QPalette::ColorGroup group : {QPalette::Active, QPalette::Inactive}) {
                    CHECK(contrast_ratio(palette.color(group, pair.text),
                                         palette.color(group, pair.background)) >= 4.5);
                }
            }
            CHECK(contrast_ratio(palette.color(QPalette::Disabled, QPalette::ButtonText),
                                 palette.color(QPalette::Disabled, QPalette::Button)) >= 3.0);
            CHECK(contrast_ratio(palette.color(QPalette::Disabled, QPalette::WindowText),
                                 palette.color(QPalette::Disabled, QPalette::Window)) >= 3.0);
            CHECK(QToolTip::palette().color(QPalette::ToolTipText) == text_colour());
        }
    }
}

TEST_CASE("themes: the controls drawn in the light theme", "[app][style][theme]") {
    for (const AccentScheme scheme : both_schemes) {
        INFO("scheme " << accent_scheme_key(scheme).toStdString());
        LookInUse look(Theme::light, scheme);
        for (const int ratio : {1, 2}) {
            INFO("device pixel ratio " << ratio);
            // Push buttons: the control fill in a quiet border; the darker hover fill with the
            // hover border under the pointer; the accent for the primary one, with white text.
            const auto button = [&](ButtonLook button_look_wanted, QStyle::State extra,
                                    const QString& text = QString()) {
                QPushButton widget(text);
                set_button_look(widget, button_look_wanted);
                QStyleOptionButton option;
                option.initFrom(&widget);
                option.text = text;
                option.rect = QRect(0, 0, 100, 28);
                option.state |= extra;
                QImage image = canvas(QSize(100, 28), ratio, panel_colour());
                QPainter painter(&image);
                style().drawControl(QStyle::CE_PushButton, &option, &painter, &widget);
                return image;
            };
            const QImage normal = button(ButtonLook::normal, QStyle::State_None);
            CHECK(near(at(normal, 50, 14), control_colour()));
            CHECK(near(normal.pixelColor(0, 14 * ratio), quiet_border_colour()));
            const QImage over = button(ButtonLook::normal, QStyle::State_MouseOver);
            CHECK(near(at(over, 50, 14), hover_colour()));
            CHECK(near(over.pixelColor(0, 14 * ratio), border_colour()));
            const QImage pressed = button(ButtonLook::normal, QStyle::State_Sunken);
            CHECK(near(at(pressed, 50, 14), separator_colour()));
            const QImage primary = button(ButtonLook::primary, QStyle::State_None);
            CHECK(near(at(primary, 50, 14), accent_colour()));
            const QImage focus = button(ButtonLook::primary,
                                        QStyle::State_HasFocus | QStyle::State_KeyboardFocusChange);
            CHECK(near(focus.pixelColor(2 * ratio, 14 * ratio), on_accent_colour(), 6));
            const QImage label =
                button(ButtonLook::primary, QStyle::State_None, QStringLiteral("███"));
            const QColor ink = farthest_from(label, QRect(20, 8, 60, 12), accent_colour());
            CHECK(relative_luminance(ink) > relative_luminance(accent_colour()) * 4.0);

            // A checked tool button: the tint of its surface, darker than the panel.
            QToolButton tool;
            tool.setAutoRaise(true);
            tool.setCheckable(true);
            QStyleOptionToolButton tool_option;
            tool_option.initFrom(&tool);
            tool_option.rect = QRect(0, 0, 30, 30);
            tool_option.state |= QStyle::State_AutoRaise | QStyle::State_On;
            tool_option.subControls = QStyle::SC_ToolButton;
            tool_option.toolButtonStyle = Qt::ToolButtonIconOnly;
            QImage checked = canvas(QSize(30, 30), ratio, panel_colour());
            {
                QPainter painter(&checked);
                style().drawComplexControl(QStyle::CC_ToolButton, &tool_option, &painter, &tool);
            }
            CHECK(near(at(checked, 15, 15), checked_colour(panel_colour())));
            CHECK(relative_luminance(at(checked, 15, 15)) < relative_luminance(panel_colour()));

            // A field: lighter than its panel, its border the focus colour with the focus.
            QLineEdit edit;
            for (const bool has_focus : {false, true}) {
                QStyleOptionFrame option;
                option.initFrom(&edit);
                option.rect = QRect(0, 0, 120, 26);
                option.lineWidth = 1;
                if (has_focus) {
                    option.state |= QStyle::State_HasFocus;
                }
                QImage image = canvas(QSize(120, 26), ratio, panel_colour());
                {
                    QPainter painter(&image);
                    style().drawPrimitive(QStyle::PE_PanelLineEdit, &option, &painter, &edit);
                }
                CHECK(near(at(image, 60, 13), field_colour()));
                CHECK(near(image.pixelColor(0, 13 * ratio),
                           has_focus ? focus_colour() : quiet_border_colour()));
            }

            // A check box that is on: the accent.
            QCheckBox box;
            const int box_size = style().pixelMetric(QStyle::PM_IndicatorWidth, nullptr, &box);
            QStyleOptionButton box_option;
            box_option.initFrom(&box);
            box_option.rect = QRect(0, 0, box_size, box_size);
            box_option.state |= QStyle::State_On;
            QImage box_image = canvas(QSize(box_size, box_size), ratio, panel_colour());
            {
                QPainter painter(&box_image);
                style().drawPrimitive(QStyle::PE_IndicatorCheckBox, &box_option, &painter, &box);
            }
            CHECK(near(at(box_image, box_size / 2 - 5, box_size / 2 + 5), accent_colour(), 4));

            // A slider: the accent below the handle, the quiet border beyond it, the knob of the
            // theme in the middle of the handle.
            QSlider slider(Qt::Horizontal);
            slider.setRange(0, 100);
            slider.setValue(50);
            slider.resize(200, style().pixelMetric(QStyle::PM_SliderThickness, nullptr, &slider));
            QStyleOptionSlider slider_option;
            slider_option.initFrom(&slider);
            slider_option.rect = slider.rect();
            slider_option.orientation = Qt::Horizontal;
            slider_option.maximum = 100;
            slider_option.sliderPosition = 50;
            slider_option.sliderValue = 50;
            slider_option.subControls = QStyle::SC_SliderGroove | QStyle::SC_SliderHandle;
            const QRect handle = style().subControlRect(QStyle::CC_Slider, &slider_option,
                                                        QStyle::SC_SliderHandle, &slider);
            QImage slider_image = canvas(slider.size(), ratio, panel_colour());
            {
                QPainter painter(&slider_image);
                style().drawComplexControl(QStyle::CC_Slider, &slider_option, &painter, &slider);
            }
            const int middle = handle.center().y();
            CHECK(near(at(slider_image, 20, middle), accent_colour()));
            CHECK(near(at(slider_image, 180, middle), quiet_border_colour()));
            CHECK(near(at(slider_image, handle.center().x(), middle),
                       slider_knob_colour(true, false)));
            CHECK(near(at(slider_image, handle.left(), middle), slider_knob_rim_colour(true, false),
                       60));

            // A scroll bar: no groove, a handle darker than the panel.
            QScrollBar bar(Qt::Vertical);
            QStyleOptionSlider bar_option;
            bar_option.initFrom(&bar);
            bar_option.rect = QRect(0, 0, 10, 200);
            bar_option.orientation = Qt::Vertical;
            bar_option.maximum = 100;
            bar_option.pageStep = 20;
            bar_option.sliderPosition = 100;
            bar_option.sliderValue = 100;
            bar_option.subControls = QStyle::SC_All;
            const QRect bar_handle = style().subControlRect(QStyle::CC_ScrollBar, &bar_option,
                                                            QStyle::SC_ScrollBarSlider, &bar);
            QImage bar_image = canvas(QSize(10, 200), ratio, Qt::red);
            {
                QPainter painter(&bar_image);
                style().drawComplexControl(QStyle::CC_ScrollBar, &bar_option, &painter, &bar);
            }
            CHECK(near(at(bar_image, 5, 10), panel_colour()));
            CHECK(contrast_ratio(at(bar_image, 5, bar_handle.center().y()), panel_colour()) >= 1.8);
            CHECK(relative_luminance(at(bar_image, 5, bar_handle.center().y())) <
                  relative_luminance(panel_colour()));

            // The title bar of the active floating window: the title bar grey, the divider below
            // it and the accent line along its top; of another window, the frame grey.
            for (const bool active : {false, true}) {
                QStyleOptionTitleBar option;
                option.rect = QRect(0, 0, 300, 28);
                option.state = QStyle::State_Enabled;
                if (active) {
                    option.state |= QStyle::State_Active;
                }
                option.subControls = QStyle::SC_All;
                option.titleBarFlags = Qt::SubWindow | Qt::WindowTitleHint |
                                       Qt::WindowSystemMenuHint | Qt::WindowMinMaxButtonsHint;
                option.palette = QApplication::palette();
                option.fontMetrics = QFontMetrics(QApplication::font());
                QImage image = canvas(QSize(300, 28), ratio, Qt::red);
                {
                    QPainter painter(&image);
                    style().drawComplexControl(QStyle::CC_TitleBar, &option, &painter, nullptr);
                }
                CHECK(near(at(image, 180, 14), title_bar_colour()));
                CHECK(near(at(image, 180, 27), divider_colour()));
                CHECK(near(at(image, 180, 0), active ? accent_colour() : window_frame_colour()));
                CHECK(
                    near(at(image, 0, 14), active ? muted_accent_colour() : window_frame_colour()));
            }

            // A menu item under the pointer: the hover fill on the bar.
            QStyleOptionMenuItem item;
            item.rect = QRect(0, 0, 200, 24);
            item.state = QStyle::State_Enabled | QStyle::State_Selected;
            item.menuItemType = QStyleOptionMenuItem::Normal;
            item.text = QStringLiteral("Zoom In");
            item.palette = QApplication::palette();
            item.font = QApplication::font();
            QImage menu = canvas(QSize(200, 24), ratio, Qt::red);
            {
                QPainter painter(&menu);
                style().drawControl(QStyle::CE_MenuItem, &item, &painter, nullptr);
            }
            CHECK(near(at(menu, 190, 12), hover_colour()));
        }
    }
}

TEST_CASE("themes: a selected row in the light theme keeps its text and its disabled icon legible",
          "[app][style][theme]") {
    LookInUse look(Theme::light);
    QTreeWidget tree;
    tree.setFrameShape(QFrame::NoFrame);
    tree.setHeaderHidden(true);
    QFont font = tree.font();
    font.setPixelSize(32);
    font.setBold(true);
    tree.setFont(font);
    auto* first = new QTreeWidgetItem(&tree, {QStringLiteral("HHHH")});
    auto* second = new QTreeWidgetItem(&tree, {QStringLiteral("HHHH")});
    tree.setCurrentItem(second);
    tree.resize(300, 200);
    tree.show();
    REQUIRE(QTest::qWaitForWindowExposed(&tree));
    CHECK(tree.viewport()->palette().color(tree.viewport()->backgroundRole()) == panel_colour());
    QImage image = canvas(tree.size(), 1, Qt::red);
    tree.render(&image);
    const QRect selected = tree.visualItemRect(second);
    const QRect unselected = tree.visualItemRect(first);
    const QColor fill = at(image, selected.right() - 4, selected.center().y());
    CHECK(near(fill, selection_colour(panel_colour())));
    const QColor other = at(image, unselected.right() - 4, unselected.center().y());
    CHECK(neutral(other));
    CHECK(relative_luminance(other) >= relative_luminance(row_hover_colour(panel_colour())) - 0.01);
    // The darkest pixel of the selected row is its text.
    const QColor ink = farthest_from(image, selected.adjusted(0, 0, -1, 0), fill);
    CHECK(relative_luminance(ink) < relative_luminance(fill));
    CHECK(contrast_ratio(ink, fill) >= 4.5);

    // Disabled and selected, with an icon: the selection stays, the icon in the grey of the
    // disabled selected text, at 3:1 on it.
    QStyleOptionViewItem option;
    option.initFrom(&tree);
    option.state &= ~QStyle::State_Enabled;
    option.state |= QStyle::State_Selected;
    option.palette = QApplication::palette();
    option.palette.setCurrentColorGroup(QPalette::Disabled);
    option.rect = QRect(0, 0, 200, 24);
    option.features = QStyleOptionViewItem::HasDecoration;
    option.icon = line_icon(Icon::plus);
    option.decorationSize = QSize(16, 16);
    option.decorationAlignment = Qt::AlignCenter;
    option.viewItemPosition = QStyleOptionViewItem::OnlyOne;
    QImage row = canvas(QSize(200, 24), 1, panel_colour());
    {
        QPainter painter(&row);
        style().drawControl(QStyle::CE_ItemViewItem, &option, &painter, &tree);
    }
    const QColor row_fill = at(row, 190, 12);
    CHECK(contrast_ratio(row_fill, panel_colour()) > 1.15);
    const QColor icon = farthest_from(row, QRect(0, 0, 60, 24), row_fill);
    INFO("icon " << describe(icon) << " on " << describe(row_fill));
    CHECK(near(icon, disabled_selected_text_colour(), 3));
    CHECK(contrast_ratio(icon, row_fill) >= 3.0);
}

TEST_CASE("themes: symbols keep their contrast in both themes", "[app][style][theme]") {
    for (const Theme chosen : both_themes) {
        INFO("theme " << name_of(chosen));
        LookInUse look(chosen);
        const QPalette palette = QApplication::palette();
        CHECK(icon_ink(palette, QIcon::Normal, QIcon::Off) == text_colour());
        CHECK(icon_ink(palette, QIcon::Active, QIcon::Off) == selected_text_colour());
        CHECK(icon_ink(palette, QIcon::Normal, QIcon::On) == selected_text_colour());
        CHECK(icon_ink(palette, QIcon::Selected, QIcon::Off) == selected_text_colour());
        CHECK(icon_ink(palette, QIcon::Disabled, QIcon::Off) == disabled_text_colour());
        CHECK(contrast_ratio(icon_ink(palette, QIcon::Active, QIcon::Off), hover_colour()) >= 3.0);
        for (const QColor& surface : {bar_colour(), panel_colour()}) {
            CHECK(contrast_ratio(icon_ink(palette, QIcon::Normal, QIcon::On),
                                 checked_colour(surface)) >= 3.0);
        }
        // The line icons and the symbols of the processes, as their QIcons draw them: their
        // dominant colour is the ink of the theme, legible on every surface they lie on.
        std::vector<QIcon> icons;
        for (const Icon icon : all_icons()) {
            icons.push_back(line_icon(icon));
        }
        for (const std::string_view identifier : process_symbol_identifiers()) {
            icons.push_back(process_symbol_icon(identifier));
        }
        for (const QIcon& icon : icons) {
            const QColor ink =
                strongest(icon.pixmap(QSize(16, 16), 1.0, QIcon::Normal, QIcon::Off).toImage());
            CHECK(ink.alpha() == 255);
            CHECK(near(ink, text_colour(), 1));
            for (const QColor& surface : text_surfaces()) {
                CHECK(contrast_ratio(ink, surface) >= 4.5);
            }
            const QColor disabled =
                strongest(icon.pixmap(QSize(16, 16), 1.0, QIcon::Disabled, QIcon::Off).toImage());
            for (const QColor& surface : {bar_colour(), panel_colour(), control_colour()}) {
                CHECK(contrast_ratio(disabled, surface) >= 3.0);
            }
        }
        // The symbol of a process icon on the workspace: secondary text on the control fill.
        QImage tile = canvas(QSize(16, 16), 1, control_colour());
        {
            QPainter painter(&tile);
            draw_process_symbol(painter, "curves", QRectF(0, 0, 16, 16), secondary_text_colour());
        }
        CHECK(contrast_ratio(farthest_from(tile, QRect(0, 0, 16, 16), control_colour()),
                             control_colour()) >= 4.5);
        // A pixmap icon of colours of its own is drawn stronger under the pointer: towards white
        // in the dark theme, towards black in the light one.
        QPixmap grey(8, 8);
        grey.fill(QColor(128, 128, 128));
        const QImage active = style().generatedIconPixmap(QIcon::Active, grey, nullptr).toImage();
        const int value = QColor(active.pixel(4, 4)).red();
        CHECK((value > 128) == (chosen == Theme::dark));
        CHECK(value != 128);
    }
}

TEST_CASE("themes: the workspace and the logo on it in each theme, the start picture the same in "
          "both",
          "[app][style][theme]") {
    for (const AccentScheme scheme : both_schemes) {
        INFO("scheme " << accent_scheme_key(scheme).toStdString());
        std::map<Theme, QImage> start;
        for (const Theme chosen : both_themes) {
            INFO("theme " << name_of(chosen));
            LookInUse look(chosen, scheme);
            QImage image(640, 400, QImage::Format_RGB32);
            {
                QPainter painter(&image);
                paint_workspace_background(painter, image.size(), false, WorkspaceBackground::logo);
            }
            start[chosen] = start_picture_artwork(QSize(480, 300), 1.0).toImage();
            // The surface in the workspace grey of the theme, the lock-up in its grey, the star
            // in its tone; nothing darker than the surface, and nothing brighter than the line
            // about opening an image, which is legible.
            const QColor surface = workspace_colour();
            CHECK(image.pixelColor(2, 2) == surface);
            CHECK(image.pixelColor(637, 397) == surface);
            CHECK(pixels_equal(image, workspace_logo_colour()) > 100);
            CHECK(pixels_equal(image, workspace_logo_star_colour()) > 0);
            double darkest = 1.0;
            double brightest = 0.0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const double l = relative_luminance(image.pixelColor(x, y));
                    darkest = std::min(darkest, l);
                    brightest = std::max(brightest, l);
                }
            }
            CHECK(darkest >= relative_luminance(surface) - 1e-9);
            CHECK(brightest <= relative_luminance(workspace_text_colour()) + 1e-9);
            CHECK(brightest > 3.0 * (relative_luminance(surface) + 0.05) - 0.05);
        }
        // The start picture is a picture of its own, in the dark theme's greys.
        CHECK(start.at(Theme::dark) == start.at(Theme::light));
    }
}

TEST_CASE("themes: the About window draws the logo for the background of the theme",
          "[app][style][theme][about]") {
    for (const Theme chosen : both_themes) {
        INFO("theme " << name_of(chosen));
        LookInUse look(chosen);
        AboutDialog dialog{RunInformation{}};
        dialog.show();
        REQUIRE(QTest::qWaitForWindowExposed(&dialog));
        auto* logo = dialog.findChild<QWidget*>(QStringLiteral("about_logo"));
        REQUIRE(logo != nullptr);
        const QImage picture = logo->grab().toImage().convertToFormat(QImage::Format_RGB32);
        // The name of the program in the logo's own grey for the background: light on the dark
        // panel, dark on the light one; legible either way.
        const QColor name =
            chosen == Theme::dark ? QColor(0xe9, 0xf1, 0xf0) : QColor(0x0f, 0x1a, 0x1a);
        int count = 0;
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = 0; x < picture.width(); ++x) {
                count += near(QColor(picture.pixel(x, y)), name, 2) ? 1 : 0;
            }
        }
        CHECK(count > 50);
        CHECK(contrast_ratio(name, panel_colour()) >= 7.0);
        dialog.reject();
    }
}

TEST_CASE("themes: a new theme restyles open widgets at once", "[app][style][theme]") {
    LookInUse start(Theme::dark, AccentScheme::teal);
    QWidget top;
    top.resize(460, 560);
    auto* layout = new QVBoxLayout(&top);
    auto* bar = new QToolBar(&top);
    QAction* tool = bar->addAction(line_icon(Icon::brush), QStringLiteral("Tool"));
    tool->setCheckable(true);
    tool->setChecked(true);
    auto* slider = new QSlider(Qt::Horizontal, &top);
    slider->setRange(0, 100);
    slider->setValue(60);
    auto* button = new QPushButton(QStringLiteral("Apply"), &top);
    set_button_look(*button, ButtonLook::primary);
    // Labels with palettes of their own, as panels give their quiet and problem lines, and one
    // that lies on the workspace grey, as the picture of a result.
    auto* quiet = new QLabel(QStringLiteral("quiet"), &top);
    QPalette quiet_palette = quiet->palette();
    quiet_palette.setColor(QPalette::WindowText, muted_text_colour());
    quiet->setPalette(quiet_palette);
    auto* problem = new QLabel(QStringLiteral("problem"), &top);
    QPalette problem_palette = problem->palette();
    problem_palette.setColor(QPalette::WindowText, problem_colour());
    problem->setPalette(problem_palette);
    auto* picture = new QLabel(QStringLiteral("picture"), &top);
    picture->setAutoFillBackground(true);
    QPalette picture_palette = picture->palette();
    picture_palette.setColor(QPalette::Window, workspace_colour());
    picture_palette.setColor(QPalette::WindowText, workspace_text_colour());
    picture->setPalette(picture_palette);
    // A read-only text whose lines have colours of their own, as the console's.
    auto* console = new QTextEdit(&top);
    console->setReadOnly(true);
    {
        QTextCursor cursor(console->document());
        QTextCharFormat time;
        time.setForeground(muted_text_colour());
        QTextCharFormat warning;
        warning.setForeground(problem_colour());
        cursor.insertText(QStringLiteral("12:00:00  "), time);
        cursor.insertText(QStringLiteral("warning: something"), warning);
    }
    // A list on the panel with a selected row.
    auto* list = new QTreeWidget(&top);
    list->setFrameShape(QFrame::NoFrame);
    list->setHeaderHidden(true);
    list->setCurrentItem(new QTreeWidgetItem(list, {QString()}));
    // An area of windows on the workspace grey, as the workspace.
    auto* area = new QMdiArea(&top);
    area->setMinimumSize(380, 160);
    area->setBackground(workspace_colour());
    QMdiSubWindow* sub = area->addSubWindow(new QLabel(QStringLiteral("window")));
    sub->setGeometry(10, 10, 300, 120);
    for (QWidget* widget :
         std::vector<QWidget*>{bar, slider, button, quiet, problem, picture, console, list, area}) {
        layout->addWidget(widget);
    }
    top.show();
    REQUIRE(QTest::qWaitForWindowExposed(&top));
    area->setActiveSubWindow(sub);
    auto* tool_button = qobject_cast<QToolButton*>(bar->widgetForAction(tool));
    REQUIRE(tool_button != nullptr);
    settle();

    PaintCounter paints({slider, button, tool_button, sub, quiet, console->viewport()});
    for (const Theme chosen : {Theme::light, Theme::dark, Theme::light}) {
        INFO("theme " << name_of(chosen));
        const Theme other = chosen == Theme::dark ? Theme::light : Theme::dark;
        paints.reset();
        set_theme(chosen);
        settle();
        // Every widget was drawn again, without being touched or shown anew.
        for (QWidget* widget :
             std::vector<QWidget*>{slider, button, tool_button, sub, quiet, console->viewport()}) {
            INFO(widget->metaObject()->className());
            CHECK(paints.count(widget) > 0);
        }
        // The palettes: the application's, and those the labels were given.
        CHECK(QApplication::palette().color(QPalette::Window) == panel_colour());
        CHECK(top.palette().color(QPalette::Window) == panel_colour());
        CHECK(slider->palette().color(QPalette::Highlight) == selection_colour(field_colour()));
        CHECK(quiet->palette().color(QPalette::WindowText) == muted_text_colour());
        CHECK(quiet->palette().color(QPalette::Window) == panel_colour());
        CHECK(problem->palette().color(QPalette::WindowText) == problem_colour());
        CHECK(picture->palette().color(QPalette::Window) == workspace_colour());
        CHECK(picture->palette().color(QPalette::WindowText) == workspace_text_colour());
        CHECK(area->background().color() == workspace_colour());
        const QImage picture_pixels = picture->grab().toImage();
        CHECK(picture_pixels.pixelColor(picture_pixels.width() - 2, 1) == workspace_colour());
        const QImage area_pixels = area->viewport()->grab().toImage();
        CHECK(area_pixels.pixelColor(area_pixels.width() - 3, area_pixels.height() - 3) ==
              workspace_colour());
        // The text's own colours.
        const std::set<QRgb> colours = text_colours(*console->document());
        CHECK(colours == std::set<QRgb>{muted_text_colour().rgb(), problem_colour().rgb()});

        // The pixels, at places away from text.
        const QImage slider_picture = slider->grab().toImage();
        const QRect slider_rect = slider_picture.rect();
        CHECK(near(slider_picture.pixelColor(10, slider_rect.height() / 2), accent_colour()));
        CHECK(near(slider_picture.pixelColor(slider_rect.width() - 10, slider_rect.height() / 2),
                   quiet_border_colour()));
        const QImage button_picture = button->grab().toImage();
        CHECK(near(button_picture.pixelColor(4, button_picture.height() / 2), accent_colour()));
        const QImage tool_picture = tool_button->grab().toImage();
        CHECK(near(tool_picture.pixelColor(3, tool_picture.height() / 2),
                   checked_colour(bar_colour())));
        const QImage list_picture = list->grab().toImage();
        CHECK(near(list_picture.pixelColor(list_picture.width() / 2, list_picture.height() - 4),
                   panel_colour()));
        // The active window of the workspace: framed in the tones for the workspace.
        const QImage window_picture = sub->grab().toImage();
        CHECK(near(window_picture.pixelColor(window_picture.width() / 2, 0),
                   workspace_accent_colour()));
        CHECK(near(window_picture.pixelColor(0, window_picture.height() / 2),
                   workspace_muted_accent_colour()));
        CHECK(near(window_picture.pixelColor(window_picture.width() / 2, 10), title_bar_colour()));
        // Nothing keeps a fill of the other theme.
        const QImage whole = top.grab().toImage();
        CHECK(runs_of(whole, own_surfaces(other), 6) == 0);
        CHECK(runs_of(whole, own_surfaces(chosen), 6) > 100);
    }
    set_theme(Theme::dark);
}

TEST_CASE("themes: a tooltip follows the theme, also while it shows", "[app][style][theme]") {
    LookInUse start(Theme::light);
    QWidget owner;
    owner.resize(200, 100);
    owner.show();
    REQUIRE(QTest::qWaitForWindowExposed(&owner));
    QToolTip::showText(owner.mapToGlobal(QPoint(20, 20)), QStringLiteral("Plain words"), &owner);
    QWidget* tip = nullptr;
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (widget->inherits("QTipLabel") && widget->isVisible()) {
            tip = widget;
        }
    }
    REQUIRE(tip != nullptr);
    tip->ensurePolished();
    for (const Theme chosen : {Theme::light, Theme::dark, Theme::light}) {
        INFO("theme " << name_of(chosen));
        set_theme(chosen);
        settle();
        const QPalette palette = tip->palette();
        for (const QPalette::ColorRole role :
             {QPalette::ToolTipText, QPalette::WindowText, QPalette::Text}) {
            CHECK(palette.color(role) == text_colour());
        }
        CHECK(palette.color(QPalette::ToolTipBase) == control_colour());
        const QImage image = tip->grab().toImage();
        CHECK(near(image.pixelColor(2, 2), control_colour()));
    }
    QToolTip::hideText();
}

TEST_CASE("themes: the choice in the settings applies at once to the main window, its panels and "
          "process windows, and survives a restart",
          "[app][settings][theme][main_window]") {
    LookInUse start(Theme::dark, AccentScheme::teal);
    const std::filesystem::path directory = starbench::test::fresh_directory("app_theme_choice");
    starbench::save_image(starbench::app::test::linear_image(160, 120, 3), directory / "rgb.fits");
    TestSettings test(QStringLiteral("theme-choice"));
    test.settings.set_theme(Theme::dark);
    QThreadPool pool;
    {
        MainWindow window(pool, test.settings);
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        window.open_files({QString::fromStdString((directory / "rgb.fits").generic_string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
        ProcessWindow* process =
            window.open_process_window(starbench::app::test::process("curves"));
        REQUIRE(process != nullptr);
        ProcessWindow* minimised =
            window.open_process_window(starbench::app::test::process("midtone_stretch"));
        REQUIRE(minimised != nullptr);
        QMdiSubWindow* minimised_frame = window.minimise_process_window(minimised);
        REQUIRE(minimised_frame != nullptr);
        window.log().warning(QStringLiteral("a warning for the console"));
        auto* console = window.findChild<QTextEdit*>(QStringLiteral("console_text"));
        REQUIRE(console != nullptr);
        auto* layers_title = window.findChild<QLabel*>(QStringLiteral("layers_title"));
        REQUIRE(layers_title != nullptr);
        // The image smaller than its view, with the grey around it at both sides.
        ImageView& image_view = window.active_image_window()->view();
        image_view.set_scale_at_centre(image_view.scale() / 4.0);
        settle();

        const auto panels = [&] {
            std::vector<QImage> pictures{
                window.layers_panel().grab().toImage(), window.history_panel().grab().toImage(),
                window.tool_panel().grab().toImage(), window.console().grab().toImage()};
            if (FloatingProcessWindow* floating = window.floating_window_of(process)) {
                pictures.push_back(floating->grab().toImage());
            }
            return pictures;
        };
        const auto follows = [&](Theme chosen) {
            INFO("theme " << name_of(chosen));
            const Theme other = chosen == Theme::dark ? Theme::light : Theme::dark;
            CHECK(theme() == chosen);
            CHECK(QApplication::palette().color(QPalette::Window) == panel_colour());
            CHECK(process->palette().color(QPalette::Window) == panel_colour());
            CHECK(layers_title->palette().color(QPalette::WindowText) == muted_text_colour());
            CHECK(text_colours(*console->document()).count(problem_colour().rgb()) == 1);
            CHECK(text_colours(*console->document())
                      .count(theme_tones(other).problem | 0xff000000U) == 0);
            for (const QImage& picture : panels()) {
                CHECK(runs_of(picture, own_surfaces(other), 6) == 0);
                CHECK(pixels_equal(picture, panel_colour()) > 500);
            }
            // The minimised window on the workspace: its bar in the title bar grey of the theme,
            // its frame in the grey of a window that is not the active one.
            const QImage bar = minimised_frame->grab().toImage();
            CHECK(near(bar.pixelColor(5, bar.height() / 2), title_bar_colour()));
            CHECK(near(bar.pixelColor(0, bar.height() / 2), window_frame_colour()));
            // The workspace and the grey around the image in the workspace grey of the theme.
            const QImage workspace = window.findChild<QMdiArea*>()->viewport()->grab().toImage();
            CHECK(near(workspace.pixelColor(workspace.width() - 3, 3), workspace_colour(), 0));
            const QImage around = image_view.grab().toImage();
            CHECK(near(around.pixelColor(1, around.height() / 2), workspace_colour(), 0));
            CHECK(near(around.pixelColor(around.width() - 2, around.height() / 2),
                       workspace_colour(), 0));
        };

        // Chosen in the dialog: in use at once; Cancel puts back the stored theme.
        QPointer<SettingsDialog> dialog = window.open_settings();
        REQUIRE(dialog != nullptr);
        REQUIRE(QTest::qWaitForWindowExposed(dialog));
        QComboBox* box = theme_box(*dialog);
        CHECK(box->count() == 2);
        CHECK(shown(*box) == Theme::dark);
        choose(*box, Theme::light);
        settle();
        follows(Theme::light);
        CHECK(near(dialog->grab().toImage().pixelColor(2, 2), panel_colour()));
        CHECK(test.settings.theme() == Theme::dark);
        dialog->reject();
        settle();
        follows(Theme::dark);
        REQUIRE(wait_until([&] { return dialog.isNull(); }));

        // OK keeps it.
        dialog = window.open_settings();
        REQUIRE(dialog != nullptr);
        box = theme_box(*dialog);
        choose(*box, Theme::light);
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        REQUIRE(buttons != nullptr);
        buttons->button(QDialogButtonBox::Ok)->click();
        settle();
        follows(Theme::light);
        CHECK(test.settings.theme() == Theme::light);
        REQUIRE(wait_until([&] { return dialog.isNull(); }));
    }

    // The program ends and starts again: its settings bring the theme back before the window.
    set_theme(Theme::dark);
    const HistoryStorage storage{HistorySettings{}};
    Settings again(test.store, test.history_folder, std::nullopt, storage);
    CHECK(again.theme() == Theme::light);
    CHECK(theme() == Theme::light);
    MainWindow window(pool, again);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    QPointer<SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    CHECK(shown(*theme_box(*dialog)) == Theme::light);
    dialog->reject();
    REQUIRE(wait_until([&] { return dialog.isNull(); }));
    CHECK(runs_of(window.layers_panel().grab().toImage(), own_surfaces(Theme::dark), 6) == 0);
}

TEST_CASE("themes: the empty workspace follows a new theme at once, with its logo",
          "[app][theme][main_window]") {
    LookInUse start(Theme::dark, AccentScheme::teal);
    TestSettings test(QStringLiteral("theme-empty-workspace"));
    QThreadPool pool;
    MainWindow window(pool, test.settings);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* area = window.findChild<QMdiArea*>();
    REQUIRE(area != nullptr);
    for (const Theme chosen : {Theme::light, Theme::dark, Theme::light}) {
        INFO("theme " << name_of(chosen));
        set_theme(chosen);
        settle();
        CHECK(area->background().color() == workspace_colour());
        const QImage viewport = area->viewport()->grab().toImage();
        CHECK(viewport.pixelColor(3, 3) == workspace_colour());
        CHECK(viewport.pixelColor(viewport.width() - 3, viewport.height() - 3) ==
              workspace_colour());
        // The lock-up in the grey of the theme; in the light theme nothing of the dark one's
        // workspace, which is darker than anything drawn there.
        CHECK(pixels_equal(viewport, workspace_logo_colour()) > 100);
        if (chosen == Theme::light) {
            CHECK(pixels_equal(viewport, QColor(theme_tones(Theme::dark).workspace)) == 0);
            CHECK(pixels_equal(viewport, QColor(theme_tones(Theme::dark).workspace_logo)) == 0);
        }
    }
}
