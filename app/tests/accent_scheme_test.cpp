// SPDX-License-Identifier: GPL-3.0-or-later

// The accent schemes of the look (style.h): teal is the default; violet keeps every tone of the
// program's first look; the contrast ratios that docs/developer/ui-principles.md states for the
// teal tones; a new scheme restyles open widgets at once; the choice in Edit › Settings applies at
// once, is put back by Cancel and survives a restart; and under teal no widget of the program
// paints a tone of violet. The probes count pixels of fills and lines, so that they hold with any
// font.

#include "app_test_support.h"
#include "history_panel.h"
#include "image_window.h"
#include "layers_panel.h"
#include "main_window.h"
#include "process_window.h"
#include "settings.h"
#include "settings_dialog.h"
#include "style.h"
#include "test_support.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFont>
#include <QImage>
#include <QLabel>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QPalette>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <vector>

using namespace starbench::app;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// Uses a scheme for the time of a test and the one before it afterwards.
class SchemeInUse {
  public:
    explicit SchemeInUse(AccentScheme scheme) : before_(accent_scheme()) {
        set_accent_scheme(scheme);
    }
    ~SchemeInUse() { set_accent_scheme(before_); }

    SchemeInUse(const SchemeInUse&) = delete;
    SchemeInUse& operator=(const SchemeInUse&) = delete;
    SchemeInUse(SchemeInUse&&) = delete;
    SchemeInUse& operator=(SchemeInUse&&) = delete;

  private:
    AccentScheme before_;
};

/// Text of the application smoothed in grey, without the coloured edges of subpixel smoothing,
/// for the time of a test.
class GreyText {
  public:
    GreyText() : before_(QApplication::font()) {
        QFont font = before_;
        font.setStyleStrategy(QFont::NoSubpixelAntialias);
        QApplication::setFont(font);
    }
    ~GreyText() { QApplication::setFont(before_); }

    GreyText(const GreyText&) = delete;
    GreyText& operator=(const GreyText&) = delete;
    GreyText(GreyText&&) = delete;
    GreyText& operator=(GreyText&&) = delete;

  private:
    QFont before_;
};

std::string describe(const QColor& colour) { return colour.name().toStdString(); }

/// Whether two colours agree within the given difference per channel.
bool near(const QColor& a, const QColor& b, int tolerance = 2) {
    return std::abs(a.red() - b.red()) <= tolerance &&
           std::abs(a.green() - b.green()) <= tolerance &&
           std::abs(a.blue() - b.blue()) <= tolerance;
}

/// How many pixels of the image lie within the tolerance of one of the colours.
int pixels_near(const QImage& image, const std::vector<QColor>& colours, int tolerance) {
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    int count = 0;
    for (int y = 0; y < rgb.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(rgb.constScanLine(y));
        for (int x = 0; x < rgb.width(); ++x) {
            const QColor pixel(line[x]);
            if (std::any_of(colours.begin(), colours.end(),
                            [&](const QColor& c) { return near(pixel, c, tolerance); })) {
                ++count;
            }
        }
    }
    return count;
}

/// The first few pixels within the tolerance of one of the colours, for the message of a failure.
std::string pixels_near_text(const QImage& image, const std::vector<QColor>& colours,
                             int tolerance) {
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    std::string text;
    int found = 0;
    for (int y = 0; y < rgb.height() && found < 8; ++y) {
        for (int x = 0; x < rgb.width() && found < 8; ++x) {
            const QColor pixel(rgb.pixel(x, y));
            for (const QColor& colour : colours) {
                if (near(pixel, colour, tolerance)) {
                    text += std::to_string(x) + "," + std::to_string(y) + " " + describe(pixel) +
                            " near " + describe(colour) + "; ";
                    ++found;
                    break;
                }
            }
        }
    }
    return text;
}

/// The surfaces that accent tints lie on.
std::vector<QColor> surfaces() {
    return {workspace_colour(), field_colour(),   panel_colour(), bar_colour(),
            title_bar_colour(), control_colour(), hover_colour()};
}

/// Every tone a scheme paints: its own tones, and its tints of selected rows and checked buttons
/// over every surface, at rest and under the pointer.
std::vector<QColor> tones_of(AccentScheme scheme) {
    const AccentTones& t = accent_tones(scheme);
    std::vector<QColor> tones{QColor(t.accent),    QColor(t.hover), QColor(t.pressed),
                              QColor(t.on_accent), QColor(t.focus), QColor(t.muted)};
    for (const QColor& surface : surfaces()) {
        for (const double share :
             {t.selection_share, t.selection_hover_share, t.checked_share, t.checked_hover_share}) {
            tones.push_back(mix(QColor(t.tint), surface, share));
        }
    }
    return tones;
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

/// Lets the widgets that were updated paint.
void settle() {
    QApplication::sendPostedEvents();
    QApplication::processEvents();
}

QComboBox* accent_box(SettingsDialog& dialog) {
    auto* box = dialog.findChild<QComboBox*>(QStringLiteral("accent_scheme"));
    REQUIRE(box != nullptr);
    return box;
}

void choose(QComboBox& box, AccentScheme scheme) {
    const int index = box.findData(QVariant::fromValue(static_cast<int>(scheme)));
    REQUIRE(index >= 0);
    box.setCurrentIndex(index);
}

AccentScheme shown(QComboBox& box) { return static_cast<AccentScheme>(box.currentData().toInt()); }

} // namespace

TEST_CASE("accent schemes: teal is the default and a scheme is stored by its word",
          "[app][style][accent]") {
    CHECK(default_accent_scheme == AccentScheme::teal);
    for (const AccentScheme scheme : {AccentScheme::teal, AccentScheme::violet}) {
        CHECK(accent_scheme_of_key(accent_scheme_key(scheme)) == scheme);
    }
    CHECK(accent_scheme_key(AccentScheme::teal) == QStringLiteral("teal"));
    CHECK(accent_scheme_key(AccentScheme::violet) == QStringLiteral("violet"));
    CHECK(accent_scheme_of_key(QStringLiteral("magenta")) == AccentScheme::teal);
    CHECK(accent_scheme_of_key(QString()) == AccentScheme::teal);

    // A settings file without the choice: teal, and the settings use it.
    SchemeInUse violet(AccentScheme::violet);
    const std::filesystem::path directory = starbench::test::fresh_directory("app_accent_default");
    QSettings store(QString::fromStdString((directory / "settings.ini").string()),
                    QSettings::IniFormat);
    const HistoryStorage storage{HistorySettings{}};
    Settings settings(store, QStringLiteral("unused"), std::nullopt, storage);
    CHECK(settings.accent() == AccentScheme::teal);
    CHECK(accent_scheme() == AccentScheme::teal);
    CHECK(accent_colour() == QColor(0x2f, 0xb5, 0xa6));

    settings.set_accent(AccentScheme::violet);
    CHECK(accent_scheme() == AccentScheme::violet);
    CHECK(store.value(QStringLiteral("appearance/accent")).toString() == QStringLiteral("violet"));
}

TEST_CASE("accent schemes: violet keeps every tone of the first look", "[app][style][accent]") {
    // The tones as the look had them before the schemes, from the same formulas.
    const QColor violet(0x9a, 0x7c, 0xff);
    const AccentTones& t = accent_tones(AccentScheme::violet);
    CHECK(QColor(t.accent) == violet);
    CHECK(QColor(t.on_accent) == QColor(0x17, 0x12, 0x2b));
    CHECK(QColor(t.hover) == mix(Qt::white, violet, 0.12));
    CHECK(QColor(t.pressed) == mix(Qt::black, violet, 0.12));
    CHECK(QColor(t.focus) == violet);
    CHECK(QColor(t.muted) == mix(violet, separator_colour(), 0.6));
    CHECK(QColor(t.tint) == violet);

    SchemeInUse scheme(AccentScheme::violet);
    for (const QColor& surface : surfaces()) {
        INFO("surface " << describe(surface));
        CHECK(selection_colour(surface) == mix(violet, surface, 0.22));
        CHECK(selection_colour(surface, true) == mix(violet, surface, 0.28));
        CHECK(checked_colour(surface) == mix(violet, surface, 0.26));
        CHECK(checked_colour(surface, true) == mix(violet, surface, 0.34));
    }
    CHECK(QApplication::palette().color(QPalette::Highlight) == mix(violet, field_colour(), 0.22));
    CHECK(QApplication::palette().color(QPalette::Link) == violet);
}

TEST_CASE("accent schemes: the contrast of the teal tones", "[app][style][accent]") {
    const AccentTones& t = accent_tones(AccentScheme::teal);
    const QColor accent(t.accent);
    const QColor on(t.on_accent);
    const QColor hover(t.hover);
    const QColor pressed(t.pressed);
    const QColor focus(t.focus);
    const auto ratio = [](const QColor& a, const QColor& b) {
        // Two decimals, as docs/developer/ui-principles.md gives them.
        return std::round(contrast_ratio(a, b) * 100.0) / 100.0;
    };
    CHECK(accent == QColor(0x2f, 0xb5, 0xa6));
    CHECK(hover == QColor(0x3c, 0xcf, 0xbf));
    CHECK(pressed == QColor(0x27, 0x94, 0x88));
    CHECK(on == QColor(0x03, 0x16, 0x13));
    CHECK(focus == hover);
    CHECK(QColor(t.muted) == mix(accent, separator_colour(), 0.5));
    CHECK(QColor(t.tint) == accent);

    // White text would have 2.5:1 on the accent; the text of primary buttons is dark.
    CHECK(ratio(Qt::white, accent) == 2.54);
    CHECK(ratio(on, accent) == 7.34);
    CHECK(ratio(on, hover) == 9.64);
    CHECK(ratio(on, pressed) == 5.03);
    // Under the pointer and pressed, a clear step from the accent each, and from each other.
    CHECK(ratio(hover, accent) == 1.31);
    CHECK(ratio(pressed, accent) == 1.46);
    CHECK(ratio(hover, pressed) == 1.91);
    // The accent as a line or text on the greys, and the focus.
    CHECK(ratio(accent, workspace_colour()) == 7.33);
    CHECK(ratio(accent, field_colour()) == 7.14);
    CHECK(ratio(accent, panel_colour()) == 6.65);
    CHECK(ratio(accent, bar_colour()) == 6.20);
    CHECK(ratio(accent, title_bar_colour()) == 5.97);
    CHECK(ratio(accent, control_colour()) == 5.66);
    CHECK(ratio(accent, hover_colour()) == 4.98);
    CHECK(ratio(accent, separator_colour()) == 4.49);
    CHECK(ratio(focus, hover_colour()) == 6.54);
    CHECK(ratio(focus, separator_colour()) == 5.89);

    SchemeInUse scheme(AccentScheme::teal);
    // Selected rows: white text, and the grey of a disabled selected row.
    CHECK(selection_colour(panel_colour()) == QColor(0x21, 0x3b, 0x38));
    CHECK(ratio(selected_text_colour(), selection_colour(panel_colour())) == 12.02);
    CHECK(ratio(selected_text_colour(), selection_colour(field_colour())) == 12.95);
    CHECK(ratio(selected_text_colour(), selection_colour(panel_colour(), true)) == 10.52);
    CHECK(ratio(disabled_selected_text_colour(), selection_colour(panel_colour(), true)) == 3.13);
    CHECK(ratio(selection_colour(panel_colour()), panel_colour()) == 1.40);
    // A checked button on the bar.
    CHECK(ratio(checked_colour(bar_colour()), bar_colour()) == 1.52);
    CHECK(ratio(checked_colour(bar_colour()), hover_colour()) == 1.23);
    // The frame of the active window on the title bar.
    CHECK(ratio(muted_accent_colour(), title_bar_colour()) == 2.93);
}

TEST_CASE("accent schemes: both schemes keep the contrast rules of the look",
          "[app][style][accent]") {
    for (const AccentScheme scheme : {AccentScheme::teal, AccentScheme::violet}) {
        INFO("scheme " << accent_scheme_key(scheme).toStdString());
        SchemeInUse in_use(scheme);
        for (const QColor& fill :
             {accent_colour(), accent_hover_colour(), accent_pressed_colour()}) {
            CHECK(contrast_ratio(on_accent_colour(), fill) >= 4.5);
        }
        CHECK(contrast_ratio(accent_hover_colour(), accent_colour()) >= 1.1);
        CHECK(contrast_ratio(accent_pressed_colour(), accent_colour()) >= 1.1);
        for (const QColor& surface : surfaces()) {
            INFO("surface " << describe(surface));
            CHECK(contrast_ratio(accent_colour(), surface) >= 3.0);
            CHECK(contrast_ratio(focus_colour(), surface) >= 3.0);
        }
        CHECK(contrast_ratio(focus_colour(), separator_colour()) >= 3.0);
        for (const QColor& surface : {panel_colour(), field_colour()}) {
            INFO("surface " << describe(surface));
            for (const bool over : {false, true}) {
                CHECK(contrast_ratio(selected_text_colour(), selection_colour(surface, over)) >=
                      9.0);
                CHECK(contrast_ratio(disabled_selected_text_colour(),
                                     selection_colour(surface, over)) >= 3.0);
            }
        }
        CHECK(contrast_ratio(checked_colour(bar_colour()), bar_colour()) >= 1.4);
        CHECK(contrast_ratio(checked_colour(bar_colour()), hover_colour()) >= 1.15);
        CHECK(relative_luminance(focus_colour()) > 3.0 * relative_luminance(quiet_border_colour()));
    }
}

TEST_CASE("accent schemes: a new scheme restyles open widgets at once", "[app][style][accent]") {
    SchemeInUse start(AccentScheme::teal);
    QWidget top;
    top.resize(420, 420);
    auto* layout = new QVBoxLayout(&top);
    auto* bar = new QToolBar(&top);
    QAction* tool = bar->addAction(QStringLiteral("Tool"));
    tool->setCheckable(true);
    tool->setChecked(true);
    auto* slider = new QSlider(Qt::Horizontal, &top);
    slider->setRange(0, 100);
    slider->setValue(60);
    auto* button = new QPushButton(QStringLiteral("Apply"), &top);
    set_button_look(*button, ButtonLook::primary);
    auto* area = new QMdiArea(&top);
    area->setMinimumSize(380, 200);
    QMdiSubWindow* sub = area->addSubWindow(new QLabel(QStringLiteral("window")));
    sub->setGeometry(10, 10, 300, 150);
    layout->addWidget(bar);
    layout->addWidget(slider);
    layout->addWidget(button);
    layout->addWidget(area);
    top.show();
    REQUIRE(QTest::qWaitForWindowExposed(&top));
    area->setActiveSubWindow(sub);
    auto* tool_button = qobject_cast<QToolButton*>(bar->widgetForAction(tool));
    REQUIRE(tool_button != nullptr);
    settle();

    PaintCounter paints({slider, button, tool_button, sub});
    for (const AccentScheme scheme :
         {AccentScheme::violet, AccentScheme::teal, AccentScheme::violet}) {
        INFO("scheme " << accent_scheme_key(scheme).toStdString());
        paints.reset();
        set_accent_scheme(scheme);
        settle();
        // Every widget was drawn again, without being touched or shown anew.
        for (QWidget* widget : std::vector<QWidget*>{slider, button, tool_button, sub}) {
            INFO(widget->metaObject()->className());
            CHECK(paints.count(widget) > 0);
        }
        CHECK(QApplication::palette().color(QPalette::Highlight) ==
              selection_colour(field_colour()));
        CHECK(slider->palette().color(QPalette::Highlight) == selection_colour(field_colour()));

        const std::vector<QColor> accent{accent_colour()};
        // The fill of the slider from its minimum to the handle.
        const QImage slider_picture = slider->grab().toImage();
        CHECK(pixels_near(slider_picture, accent, 2) >= 40);
        // The primary button is filled with the accent.
        const QImage button_picture = button->grab().toImage();
        CHECK(pixels_near(button_picture, accent, 2) >
              button_picture.width() * button_picture.height() / 2);
        // The checked tool button has the tint of the bar.
        const QImage tool_picture = tool_button->grab().toImage();
        CHECK(pixels_near(tool_picture, {checked_colour(bar_colour())}, 2) >
              tool_picture.width() * tool_picture.height() / 3);
        // The active window: the accent line along the top and the muted frame at the sides.
        const QImage window_picture = sub->grab().toImage();
        CHECK(near(window_picture.pixelColor(window_picture.width() / 2, 0), accent_colour()));
        CHECK(near(window_picture.pixelColor(window_picture.width() / 2, 1), accent_colour()));
        CHECK(
            near(window_picture.pixelColor(0, window_picture.height() / 2), muted_accent_colour()));
        // No tone of the other scheme is left.
        const AccentScheme other =
            scheme == AccentScheme::teal ? AccentScheme::violet : AccentScheme::teal;
        for (const QImage& picture :
             {slider_picture, button_picture, tool_picture, window_picture}) {
            CHECK(pixels_near(picture, tones_of(other), 4) == 0);
        }
    }
}

TEST_CASE("accent schemes: the choice in the settings applies at once and survives a restart",
          "[app][settings][accent]") {
    SchemeInUse start(AccentScheme::teal);
    TestSettings test(QStringLiteral("accent-choice"));
    test.settings.set_accent(AccentScheme::teal);
    QThreadPool pool;
    {
        MainWindow window(pool, test.settings);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));

        // Chosen in the dialog: in use at once; Cancel puts back the stored scheme.
        QPointer<SettingsDialog> dialog = window.open_settings();
        REQUIRE(dialog != nullptr);
        QComboBox* box = accent_box(*dialog);
        CHECK(shown(*box) == AccentScheme::teal);
        choose(*box, AccentScheme::violet);
        CHECK(accent_scheme() == AccentScheme::violet);
        CHECK(accent_colour() == QColor(accent_tones(AccentScheme::violet).accent));
        settle();
        CHECK(pixels_near(window.grab().toImage(), tones_of(AccentScheme::violet), 2) > 0);
        CHECK(test.settings.accent() == AccentScheme::teal);
        dialog->reject();
        CHECK(accent_scheme() == AccentScheme::teal);
        REQUIRE(wait_until([&] { return dialog.isNull(); }));

        // OK keeps it.
        dialog = window.open_settings();
        box = accent_box(*dialog);
        CHECK(shown(*box) == AccentScheme::teal);
        choose(*box, AccentScheme::violet);
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        REQUIRE(buttons != nullptr);
        buttons->button(QDialogButtonBox::Ok)->click();
        CHECK(accent_scheme() == AccentScheme::violet);
        CHECK(test.settings.accent() == AccentScheme::violet);
        REQUIRE(wait_until([&] { return dialog.isNull(); }));
    }

    // The program ends and starts again: its settings bring the scheme back before the window.
    set_accent_scheme(AccentScheme::teal);
    const HistoryStorage storage{HistorySettings{}};
    Settings again(test.store, test.history_folder, std::nullopt, storage);
    CHECK(again.accent() == AccentScheme::violet);
    CHECK(accent_scheme() == AccentScheme::violet);
    MainWindow window(pool, again);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    QPointer<SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    CHECK(shown(*accent_box(*dialog)) == AccentScheme::violet);
    dialog->reject();
    CHECK(accent_scheme() == AccentScheme::violet);
    REQUIRE(wait_until([&] { return dialog.isNull(); }));
}

TEST_CASE("accent schemes: under teal no widget paints a tone of violet",
          "[app][style][accent][main_window]") {
    SchemeInUse start(AccentScheme::teal);
    // Text smoothed by subpixels has coloured edges of any hue; in grey it is grey.
    GreyText grey_text;
    const std::filesystem::path directory = starbench::test::fresh_directory("app_accent_scan");
    // A grey image, whose pixels are no accent of any scheme.
    starbench::save_image(starbench::app::test::linear_image(160, 120, 1), directory / "grey.fits");
    TestSettings test(QStringLiteral("accent-scan"));
    QThreadPool pool;
    MainWindow window(pool, test.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.open_files({QString::fromStdString((directory / "grey.fits").generic_string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.active_image_window() != nullptr);
    // A process window with sliders and the primary button, and the panels of the layers and the
    // history with the image's rows.
    ProcessWindow* process =
        window.open_process_window(starbench::app::test::process("midtone_stretch"));
    REQUIRE(process != nullptr);
    CHECK(window.layers_panel().isVisible());
    CHECK(window.history_panel().isVisible());
    QPointer<SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    REQUIRE(QTest::qWaitForWindowExposed(dialog));

    for (const AccentScheme scheme : {AccentScheme::teal, AccentScheme::violet}) {
        INFO("scheme " << accent_scheme_key(scheme).toStdString());
        test.settings.set_accent(scheme);
        settle();
        std::vector<QImage> pictures{window.grab().toImage(), dialog->grab().toImage()};
        const AccentScheme other =
            scheme == AccentScheme::teal ? AccentScheme::violet : AccentScheme::teal;
        int own = 0;
        for (const QImage& picture : pictures) {
            // Nothing within a small distance of a tone of the other scheme.
            INFO(pixels_near_text(picture, tones_of(other), 6));
            CHECK(pixels_near(picture, tones_of(other), 6) == 0);
            own += pixels_near(picture, tones_of(scheme), 2);
        }
        // The scene has accent: the scan would see the other scheme if it were there.
        CHECK(own > 500);
    }
    test.settings.set_accent(AccentScheme::teal);
    dialog->reject();
}
