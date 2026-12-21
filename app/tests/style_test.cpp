// SPDX-License-Identifier: GPL-3.0-or-later

// The look of the program: the contrast of the colour tokens (WCAG 2), and the controls drawn by
// the style into images and probed, at device pixel ratios 1 and 2. The probes look at fills and
// lines away from text, so that they hold with any interface font.

#include "icons.h"
#include "style.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QGroupBox>
#include <QImage>
#include <QLineEdit>
#include <QMainWindow>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QStyle>
#include <QStyleOption>
#include <QTest>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace {

using namespace starbench::app;

/// An image of the size in device-independent pixels at the ratio, filled with the colour.
QImage canvas(QSize size, int ratio, const QColor& fill) {
    QImage image(size * ratio, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(fill);
    return image;
}

/// The colour of the image at a point in device-independent pixels: the device pixel at its
/// top left.
QColor at(const QImage& image, int x, int y) {
    const int ratio = static_cast<int>(std::lround(image.devicePixelRatio()));
    return image.pixelColor(x * ratio, y * ratio);
}

/// Whether two colours agree within the given difference per channel.
bool near(const QColor& a, const QColor& b, int tolerance = 2) {
    return std::abs(a.red() - b.red()) <= tolerance &&
           std::abs(a.green() - b.green()) <= tolerance &&
           std::abs(a.blue() - b.blue()) <= tolerance;
}

std::string describe(const QColor& colour) { return colour.name().toStdString(); }

QStyle& style() { return *QApplication::style(); }

const std::vector<QColor>& surfaces() {
    static const std::vector<QColor> all = {
        workspace_colour(), field_colour(),   panel_colour(), bar_colour(),
        title_bar_colour(), control_colour(), hover_colour()};
    return all;
}

/// Draws a push button with the look and the extra states through the style.
QImage push_button(ButtonLook look, QStyle::State extra, int ratio,
                   const QString& text = QString()) {
    QPushButton button(text);
    set_button_look(button, look);
    QStyleOptionButton option;
    option.initFrom(&button);
    option.text = text;
    option.rect = QRect(0, 0, 100, 28);
    option.state |= extra;
    QImage image = canvas(QSize(100, 28), ratio, panel_colour());
    QPainter painter(&image);
    style().drawControl(QStyle::CE_PushButton, &option, &painter, &button);
    return image;
}

/// Draws an auto-raised tool button without an icon through the style.
QImage tool_button(bool checked, int ratio) {
    QToolButton button;
    button.setAutoRaise(true);
    button.setCheckable(true);
    button.setChecked(checked);
    QStyleOptionToolButton option;
    option.initFrom(&button);
    option.rect = QRect(0, 0, 30, 30);
    option.state |= QStyle::State_AutoRaise;
    if (checked) {
        option.state |= QStyle::State_On;
    }
    option.subControls = QStyle::SC_ToolButton;
    option.toolButtonStyle = Qt::ToolButtonIconOnly;
    QImage image = canvas(QSize(30, 30), ratio, panel_colour());
    QPainter painter(&image);
    style().drawComplexControl(QStyle::CC_ToolButton, &option, &painter, &button);
    return image;
}

QStyleOptionTitleBar title_bar_option(bool active) {
    QStyleOptionTitleBar option;
    option.rect = QRect(0, 0, 300, 28);
    option.state = QStyle::State_Enabled;
    if (active) {
        option.state |= QStyle::State_Active;
    }
    option.subControls = QStyle::SC_All;
    option.titleBarFlags = Qt::SubWindow | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                           Qt::WindowMinMaxButtonsHint;
    option.text = QStringLiteral("Curves");
    option.palette = QApplication::palette();
    option.fontMetrics = QFontMetrics(QApplication::font());
    return option;
}

} // namespace

TEST_CASE("style: the contrast formula of WCAG 2", "[app][style]") {
    CHECK(relative_luminance(Qt::black) == 0.0);
    CHECK(std::abs(relative_luminance(Qt::white) - 1.0) < 1e-12);
    CHECK(std::abs(contrast_ratio(Qt::white, Qt::black) - 21.0) < 1e-9);
    CHECK(std::abs(contrast_ratio(Qt::black, Qt::white) - 21.0) < 1e-9);
    CHECK(contrast_ratio(QColor(0x77, 0x77, 0x77), Qt::white) > 4.47);
    CHECK(contrast_ratio(QColor(0x77, 0x77, 0x77), Qt::white) < 4.49);
    CHECK(mix(Qt::white, Qt::black, 0.5) == QColor(128, 128, 128));
    CHECK(mix(accent_colour(), panel_colour(), 0.0) == panel_colour());
    CHECK(mix(accent_colour(), panel_colour(), 1.0) == accent_colour());
}

TEST_CASE("style: the greys are neutral and step in brightness from the workspace up",
          "[app][style]") {
    for (const QColor& grey :
         {workspace_colour(), field_colour(), panel_colour(), bar_colour(), title_bar_colour(),
          control_colour(), hover_colour(), divider_colour(), separator_colour(),
          quiet_border_colour(), border_colour(), text_colour(), secondary_text_colour(),
          muted_text_colour(), disabled_text_colour()}) {
        INFO(describe(grey));
        CHECK(grey.red() == grey.green());
        CHECK(grey.green() == grey.blue());
    }
    // Areas are told apart by brightness: every surface is brighter than the one below it.
    CHECK(relative_luminance(divider_colour()) < relative_luminance(workspace_colour()));
    CHECK(relative_luminance(workspace_colour()) < relative_luminance(panel_colour()));
    CHECK(relative_luminance(field_colour()) < relative_luminance(panel_colour()));
    CHECK(relative_luminance(panel_colour()) < relative_luminance(bar_colour()));
    CHECK(relative_luminance(bar_colour()) < relative_luminance(title_bar_colour()));
    CHECK(relative_luminance(title_bar_colour()) < relative_luminance(control_colour()));
    CHECK(relative_luminance(control_colour()) < relative_luminance(hover_colour()));
}

TEST_CASE("style: text keeps its contrast on every surface it is used on", "[app][style]") {
    for (const QColor& surface : surfaces()) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(text_colour(), surface) >= 7.0);
        CHECK(contrast_ratio(secondary_text_colour(), surface) >= 4.5);
        CHECK(contrast_ratio(disabled_text_colour(), surface) >= 3.0);
    }
    // Muted text is for hints, shortcuts and counts on the surfaces, never on a control's fill.
    for (const QColor& surface :
         {workspace_colour(), field_colour(), panel_colour(), bar_colour(), title_bar_colour()}) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(muted_text_colour(), surface) >= 4.5);
    }
    CHECK(contrast_ratio(on_accent_colour(), accent_colour()) >= 4.5);
    CHECK(contrast_ratio(problem_colour(), panel_colour()) >= 4.5);
    // Selected rows, on panels and in fields, also under the pointer.
    for (const QColor& surface : {panel_colour(), field_colour()}) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(selected_text_colour(), selection_colour(surface)) >= 4.5);
        CHECK(contrast_ratio(selected_text_colour(), selection_colour(surface, true)) >= 4.5);
    }
}

TEST_CASE("style: borders under the pointer and of keyboard focus reach 3:1", "[app][style]") {
    for (const QColor& surface : {workspace_colour(), field_colour(), panel_colour(), bar_colour(),
                                  control_colour(), hover_colour()}) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(border_colour(), surface) >= 3.0);
        CHECK(contrast_ratio(accent_colour(), surface) >= 3.0);
    }
    // Focus is more than a change of hue: the focus border is far brighter than a quiet one.
    CHECK(relative_luminance(accent_colour()) > 3.0 * relative_luminance(quiet_border_colour()));
    // A quiet border may be weak; the control then differs from its surroundings by its fill.
    CHECK(contrast_ratio(control_colour(), panel_colour()) > 1.15);
    CHECK(contrast_ratio(field_colour(), panel_colour()) > 1.05);
    // A checked tool button differs from the bar by brightness, not only by its hue.
    CHECK(contrast_ratio(checked_colour(bar_colour()), bar_colour()) >= 1.4);
    CHECK(contrast_ratio(checked_colour(bar_colour()), hover_colour()) >= 1.15);
}

TEST_CASE("style: the palette of the application uses the tokens", "[app][style]") {
    const QPalette palette = QApplication::palette();
    CHECK(palette.color(QPalette::Window) == panel_colour());
    CHECK(palette.color(QPalette::Base) == field_colour());
    CHECK(palette.color(QPalette::Button) == control_colour());
    CHECK(palette.color(QPalette::Midlight) == hover_colour());
    const struct {
        QPalette::ColorRole text;
        QPalette::ColorRole background;
    } pairs[] = {{QPalette::WindowText, QPalette::Window},
                 {QPalette::Text, QPalette::Base},
                 {QPalette::ButtonText, QPalette::Button},
                 {QPalette::ToolTipText, QPalette::ToolTipBase},
                 {QPalette::PlaceholderText, QPalette::Base},
                 {QPalette::HighlightedText, QPalette::Highlight}};
    for (const auto& pair : pairs) {
        INFO("roles " << pair.text << " on " << pair.background);
        CHECK(contrast_ratio(palette.color(QPalette::Active, pair.text),
                             palette.color(QPalette::Active, pair.background)) >= 4.5);
        CHECK(contrast_ratio(palette.color(QPalette::Inactive, pair.text),
                             palette.color(QPalette::Inactive, pair.background)) >= 4.5);
    }
    CHECK(contrast_ratio(palette.color(QPalette::Disabled, QPalette::ButtonText),
                         palette.color(QPalette::Disabled, QPalette::Button)) >= 3.0);
    CHECK(contrast_ratio(palette.color(QPalette::Disabled, QPalette::WindowText),
                         palette.color(QPalette::Disabled, QPalette::Window)) >= 3.0);
}

TEST_CASE("style: a tooltip keeps the program's colours when the desktop changes its own",
          "[app][style]") {
    // What a desktop does when its theme changes: it gives tooltips its own palette again.
    const QPalette before = QToolTip::palette();
    QPalette desktop;
    desktop.setColor(QPalette::ToolTipText, Qt::black);
    desktop.setColor(QPalette::ToolTipBase, QColor(255, 255, 220));
    desktop.setColor(QPalette::WindowText, Qt::black);
    desktop.setColor(QPalette::Text, Qt::black);
    QToolTip::setPalette(desktop);

    QWidget owner;
    owner.resize(200, 100);
    owner.show();
    REQUIRE(QTest::qWaitForWindowExposed(&owner));
    for (const QString& text :
         {QStringLiteral("Plain words"), QStringLiteral("<b>Bold</b> and more<br>on two lines")}) {
        QToolTip::hideText();
        QApplication::processEvents();
        QToolTip::showText(owner.mapToGlobal(QPoint(20, 20)), text, &owner);
        QWidget* tip = nullptr;
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->inherits("QTipLabel") && widget->isVisible()) {
                tip = widget;
            }
        }
        REQUIRE(tip != nullptr);
        tip->ensurePolished();
        const QPalette palette = tip->palette();
        for (const QPalette::ColorRole role :
             {QPalette::ToolTipText, QPalette::WindowText, QPalette::Text}) {
            INFO("role " << role);
            CHECK(palette.color(role) == text_colour());
            CHECK(contrast_ratio(palette.color(role), control_colour()) >= 4.5);
        }
        CHECK(palette.color(QPalette::ToolTipBase) == control_colour());

        // The pixels: the panel the style draws, and text much brighter than it.
        const QImage image = tip->grab().toImage();
        REQUIRE(image.width() > 8);
        REQUIRE(image.height() > 8);
        const double panel = relative_luminance(control_colour());
        double brightest = 0.0;
        double darkest = 1.0;
        for (int y = 2; y < image.height() - 2; ++y) {
            for (int x = 2; x < image.width() - 2; ++x) {
                const double value = relative_luminance(image.pixelColor(x, y));
                brightest = std::max(brightest, value);
                darkest = std::min(darkest, value);
            }
        }
        CHECK(brightest > panel + 0.2);
        CHECK(darkest >= panel - 0.01);
    }
    QToolTip::hideText();
    QToolTip::setPalette(before);
}

TEST_CASE("style: looks of buttons and switches are kept on the widgets", "[app][style]") {
    QPushButton button;
    CHECK(button_look(button) == ButtonLook::normal);
    set_button_look(button, ButtonLook::primary);
    CHECK(button_look(button) == ButtonLook::primary);
    set_button_look(button, ButtonLook::quiet);
    CHECK(button_look(button) == ButtonLook::quiet);
    QCheckBox box;
    CHECK_FALSE(has_switch_look(box));
    const int box_width = style().pixelMetric(QStyle::PM_IndicatorWidth, nullptr, &box);
    set_switch_look(box);
    CHECK(has_switch_look(box));
    CHECK(style().pixelMetric(QStyle::PM_IndicatorWidth, nullptr, &box) > box_width);
    set_switch_look(box, false);
    CHECK_FALSE(has_switch_look(box));
}

TEST_CASE("style: push buttons, normal, primary and quiet", "[app][style]") {
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        // Normal: the control fill inside a quiet 1 px border that covers whole device pixels.
        const QImage normal = push_button(ButtonLook::normal, QStyle::State_None, ratio);
        CHECK(near(at(normal, 50, 14), control_colour()));
        CHECK(near(normal.pixelColor(0, 14 * ratio), quiet_border_colour()));
        CHECK(near(normal.pixelColor(ratio - 1, 14 * ratio), quiet_border_colour()));
        CHECK(near(normal.pixelColor(ratio, 14 * ratio), control_colour()));
        // The corners are rounded: the corner pixel is the surface behind.
        CHECK(near(at(normal, 0, 0), panel_colour(), 12));
        // Under the pointer: the hover fill and the bright border.
        const QImage over = push_button(ButtonLook::normal, QStyle::State_MouseOver, ratio);
        CHECK(near(at(over, 50, 14), hover_colour()));
        CHECK(near(over.pixelColor(0, 14 * ratio), border_colour()));
        // Keyboard focus: a border in the focus colour of the accent scheme.
        const QImage focus = push_button(
            ButtonLook::normal, QStyle::State_HasFocus | QStyle::State_KeyboardFocusChange, ratio);
        CHECK(near(focus.pixelColor(0, 14 * ratio), focus_colour()));

        // Primary: filled with the accent colour.
        const QImage primary = push_button(ButtonLook::primary, QStyle::State_None, ratio);
        CHECK(near(at(primary, 50, 14), accent_colour()));
        CHECK(near(at(primary, 3, 14), accent_colour()));
        // With keyboard focus a dark ring inside the accent.
        const QImage primary_focus = push_button(
            ButtonLook::primary, QStyle::State_HasFocus | QStyle::State_KeyboardFocusChange, ratio);
        CHECK(near(primary_focus.pixelColor(2 * ratio, 14 * ratio), on_accent_colour(), 6));
        CHECK(near(at(primary_focus, 50, 14), accent_colour()));

        // Quiet: nothing at rest, the hover fill under the pointer.
        const QImage quiet = push_button(ButtonLook::quiet, QStyle::State_None, ratio);
        CHECK(near(at(quiet, 50, 14), panel_colour()));
        CHECK(near(at(quiet, 0, 14), panel_colour()));
        const QImage quiet_over = push_button(ButtonLook::quiet, QStyle::State_MouseOver, ratio);
        CHECK(near(at(quiet_over, 50, 14), hover_colour()));
    }
}

TEST_CASE("style: the label of a primary button is dark on the accent", "[app][style]") {
    // A wide label: whatever the font, the darkest pixel in the middle is the label's colour.
    const QImage image =
        push_button(ButtonLook::primary, QStyle::State_None, 2, QStringLiteral("███"));
    double darkest = 1.0;
    for (int y = 8; y < 20; ++y) {
        for (int x = 20; x < 80; ++x) {
            darkest = std::min(darkest, relative_luminance(at(image, x, y)));
        }
    }
    CHECK(darkest < relative_luminance(accent_colour()) / 4.0);
}

TEST_CASE("style: a checked tool button differs from an unchecked one by its fill",
          "[app][style]") {
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        const QImage off = tool_button(false, ratio);
        const QImage on = tool_button(true, ratio);
        CHECK(near(at(off, 15, 15), panel_colour()));
        CHECK(near(at(on, 15, 15), checked_colour(panel_colour())));
        CHECK(contrast_ratio(at(on, 15, 15), at(off, 15, 15)) >= 1.4);
    }
}

TEST_CASE("style: fields show keyboard focus with a brighter accent border", "[app][style]") {
    QLineEdit edit;
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        for (const bool focus : {false, true}) {
            QStyleOptionFrame option;
            option.initFrom(&edit);
            option.rect = QRect(0, 0, 120, 26);
            option.lineWidth = 1;
            if (focus) {
                option.state |= QStyle::State_HasFocus;
            }
            QImage image = canvas(QSize(120, 26), ratio, panel_colour());
            QPainter painter(&image);
            style().drawPrimitive(QStyle::PE_PanelLineEdit, &option, &painter, &edit);
            painter.end();
            CHECK(near(at(image, 60, 13), field_colour()));
            CHECK(near(image.pixelColor(0, 13 * ratio),
                       focus ? focus_colour() : quiet_border_colour()));
        }
    }
}

TEST_CASE("style: check boxes and switches are filled with the accent when on", "[app][style]") {
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        for (const bool as_switch : {false, true}) {
            INFO("switch " << as_switch);
            QCheckBox box;
            if (as_switch) {
                set_switch_look(box);
            }
            const int width = style().pixelMetric(QStyle::PM_IndicatorWidth, nullptr, &box);
            const int height = style().pixelMetric(QStyle::PM_IndicatorHeight, nullptr, &box);
            for (const bool on : {false, true}) {
                QStyleOptionButton option;
                option.initFrom(&box);
                option.rect = QRect(0, 0, width, height);
                option.state |= on ? QStyle::State_On : QStyle::State_Off;
                QImage image = canvas(QSize(width, height), ratio, panel_colour());
                QPainter painter(&image);
                style().drawPrimitive(QStyle::PE_IndicatorCheckBox, &option, &painter, &box);
                painter.end();
                // A point on the fill: beside the check mark, or beside the knob of the switch.
                const QPoint probe = as_switch ? QPoint(width / 2, height / 2 - 5)
                                               : QPoint(width / 2 - 5, height / 2 + 5);
                const QColor fill = at(image, probe.x(), probe.y());
                if (on) {
                    CHECK(near(fill, accent_colour(), 4));
                } else {
                    CHECK_FALSE(near(fill, accent_colour(), 40));
                }
            }
        }
    }
}

TEST_CASE("style: a slider has the accent below its round handle", "[app][style]") {
    QSlider slider(Qt::Horizontal);
    slider.setRange(0, 100);
    slider.setValue(50);
    slider.resize(200, style().pixelMetric(QStyle::PM_SliderThickness, nullptr, &slider));
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        QStyleOptionSlider option;
        option.initFrom(&slider);
        option.rect = slider.rect();
        option.orientation = Qt::Horizontal;
        option.minimum = 0;
        option.maximum = 100;
        option.sliderPosition = 50;
        option.sliderValue = 50;
        option.subControls = QStyle::SC_SliderGroove | QStyle::SC_SliderHandle;
        const QRect handle =
            style().subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, &slider);
        CHECK(handle.width() == 14);
        CHECK(handle.height() == 14);
        QImage image = canvas(slider.size(), ratio, panel_colour());
        QPainter painter(&image);
        style().drawComplexControl(QStyle::CC_Slider, &option, &painter, &slider);
        painter.end();
        const int middle = handle.center().y();
        CHECK(near(at(image, 20, middle), accent_colour()));
        CHECK(near(at(image, 180, middle), quiet_border_colour()));
        CHECK(near(at(image, handle.center().x(), middle), text_colour()));
    }
}

TEST_CASE("style: scroll bars are thin, without arrows and without a visible groove",
          "[app][style]") {
    QScrollBar bar(Qt::Vertical);
    bar.setRange(0, 100);
    bar.setPageStep(20);
    bar.setValue(100);
    CHECK(style().pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, &bar) == 10);
    QStyleOptionSlider option;
    option.initFrom(&bar);
    option.rect = QRect(0, 0, 10, 200);
    option.orientation = Qt::Vertical;
    option.minimum = 0;
    option.maximum = 100;
    option.pageStep = 20;
    option.singleStep = 1;
    option.sliderPosition = 100;
    option.sliderValue = 100;
    option.subControls = QStyle::SC_All;
    for (const auto arrow : {QStyle::SC_ScrollBarAddLine, QStyle::SC_ScrollBarSubLine}) {
        CHECK(style().subControlRect(QStyle::CC_ScrollBar, &option, arrow, &bar).isEmpty());
    }
    // The ends are pages or the handle, never arrow buttons.
    CHECK(style().hitTestComplexControl(QStyle::CC_ScrollBar, &option, QPoint(5, 1), &bar) ==
          QStyle::SC_ScrollBarSubPage);
    CHECK(style().hitTestComplexControl(QStyle::CC_ScrollBar, &option, QPoint(5, 198), &bar) ==
          QStyle::SC_ScrollBarSlider);
    const QRect handle =
        style().subControlRect(QStyle::CC_ScrollBar, &option, QStyle::SC_ScrollBarSlider, &bar);
    CHECK(handle.bottom() == 199);
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        QImage image = canvas(QSize(10, 200), ratio, Qt::red);
        QPainter painter(&image);
        style().drawComplexControl(QStyle::CC_ScrollBar, &option, &painter, &bar);
        painter.end();
        // No groove: the track is the surface; the handle is brighter than it.
        CHECK(near(at(image, 5, 10), panel_colour()));
        CHECK(near(at(image, 0, handle.center().y()), panel_colour()));
        CHECK(relative_luminance(at(image, 5, handle.center().y())) >
              relative_luminance(panel_colour()) * 2.0);
    }
}

TEST_CASE("style: a selected row is an accent tint whose text keeps its contrast", "[app][style]") {
    QTreeWidget tree;
    tree.setFrameShape(QFrame::NoFrame);
    tree.setHeaderHidden(true);
    QFont font = tree.font();
    // Large and bold, so that the strokes of any font cover whole pixels.
    font.setPixelSize(32);
    font.setBold(true);
    tree.setFont(font);
    auto* first = new QTreeWidgetItem(&tree, {QStringLiteral("HHHH")});
    auto* second = new QTreeWidgetItem(&tree, {QStringLiteral("HHHH")});
    tree.setCurrentItem(second);
    tree.resize(300, 200);
    tree.show();
    REQUIRE(QTest::qWaitForWindowExposed(&tree));
    // A list without a frame lies on the panel colour.
    CHECK(tree.viewport()->palette().color(tree.viewport()->backgroundRole()) == panel_colour());
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        QImage image = canvas(tree.size(), ratio, Qt::red);
        tree.render(&image);
        const QRect unselected = tree.visualItemRect(first);
        const QRect selected = tree.visualItemRect(second);
        const QColor fill = at(image, selected.right() - 4, selected.center().y());
        CHECK(near(fill, selection_colour(panel_colour())));
        // The other row is grey: the panel, or the hover fill where the offscreen pointer
        // happens to be over it.
        const QColor other = at(image, unselected.right() - 4, unselected.center().y());
        INFO("other row " << describe(other));
        CHECK(other.red() == other.green());
        CHECK(other.green() == other.blue());
        CHECK(relative_luminance(other) <= relative_luminance(hover_colour()));
        // The brightest pixel of the selected row is its text.
        QColor brightest = fill;
        for (int y = selected.top(); y <= selected.bottom(); ++y) {
            for (int x = selected.left(); x < selected.right(); ++x) {
                const QColor colour = at(image, x, y);
                if (relative_luminance(colour) > relative_luminance(brightest)) {
                    brightest = colour;
                }
            }
        }
        INFO("text " << describe(brightest) << " on " << describe(fill));
        CHECK(contrast_ratio(brightest, fill) >= 4.5);
    }
}

TEST_CASE("style: a disabled selected row keeps 3:1 and does not look enabled", "[app][style]") {
    // The grey of its text and icon: 3:1 on the selection of panels and fields, and on the fill
    // of a selected row under the pointer; far darker than the text of an enabled selected row.
    const QColor grey = disabled_selected_text_colour();
    CHECK(grey.red() == grey.green());
    CHECK(grey.green() == grey.blue());
    for (const QColor& surface : {panel_colour(), field_colour()}) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(grey, selection_colour(surface)) >= 3.0);
        CHECK(contrast_ratio(grey, selection_colour(surface, true)) >= 3.0);
    }
    // The disabled grey of other places falls below 3:1 on the selection of a panel.
    CHECK(contrast_ratio(disabled_text_colour(), selection_colour(panel_colour())) < 3.0);
    CHECK(contrast_ratio(selected_text_colour(), grey) >= 2.5);
    CHECK(relative_luminance(grey) < relative_luminance(secondary_text_colour()));
    const QPalette palette = QApplication::palette();
    CHECK(palette.color(QPalette::Disabled, QPalette::HighlightedText) == grey);
    // Selected in a window that is not active: the same text as in an active one.
    CHECK(palette.color(QPalette::Inactive, QPalette::HighlightedText) == selected_text_colour());

    // A row drawn by the style, disabled and selected, with an icon and no text: the selection
    // stays, and the icon is in the grey, not in the darker ink of disabled icons.
    QTreeWidget tree;
    for (const int ratio : {1, 2}) {
        for (const bool over : {false, true}) {
            INFO("device pixel ratio " << ratio << " under the pointer " << over);
            QStyleOptionViewItem option;
            option.initFrom(&tree);
            option.state &= ~QStyle::State_Enabled;
            option.state |= QStyle::State_Selected;
            if (over) {
                option.state |= QStyle::State_MouseOver;
            }
            option.palette = QApplication::palette();
            option.palette.setCurrentColorGroup(QPalette::Disabled);
            option.rect = QRect(0, 0, 200, 24);
            option.features = QStyleOptionViewItem::HasDecoration;
            option.icon = line_icon(Icon::plus);
            option.decorationSize = QSize(16, 16);
            option.decorationAlignment = Qt::AlignCenter;
            option.viewItemPosition = QStyleOptionViewItem::OnlyOne;
            QImage image = canvas(QSize(200, 24), ratio, panel_colour());
            QPainter painter(&image);
            style().drawControl(QStyle::CE_ItemViewItem, &option, &painter, &tree);
            painter.end();
            const QColor fill = at(image, 190, 12);
            INFO("fill " << describe(fill));
            // The fill of a selection, the same under the pointer: a disabled row takes no hover.
            CHECK(std::max({fill.red(), fill.green(), fill.blue()}) -
                      std::min({fill.red(), fill.green(), fill.blue()}) >
                  8);
            CHECK(contrast_ratio(fill, panel_colour()) > 1.15);
            QColor brightest = fill;
            for (int y = 0; y < 24; ++y) {
                for (int x = 0; x < 60; ++x) {
                    const QColor colour = at(image, x, y);
                    if (relative_luminance(colour) > relative_luminance(brightest)) {
                        brightest = colour;
                    }
                }
            }
            INFO("icon " << describe(brightest));
            CHECK(near(brightest, grey, 3));
            CHECK(contrast_ratio(brightest, fill) >= 3.0);
        }
    }
    const auto fill_of = [&](bool over) {
        QStyleOptionViewItem option;
        option.initFrom(&tree);
        option.state &= ~QStyle::State_Enabled;
        option.state |= QStyle::State_Selected;
        if (over) {
            option.state |= QStyle::State_MouseOver;
        }
        option.rect = QRect(0, 0, 40, 20);
        QImage image = canvas(QSize(40, 20), 1, panel_colour());
        QPainter painter(&image);
        style().drawPrimitive(QStyle::PE_PanelItemViewItem, &option, &painter, &tree);
        painter.end();
        return at(image, 20, 10);
    };
    CHECK(fill_of(true) == fill_of(false));
}

TEST_CASE("style: the title bar of the active floating window", "[app][style]") {
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        for (const bool active : {false, true}) {
            INFO("active " << active);
            const QStyleOptionTitleBar option = title_bar_option(active);
            QImage image = canvas(QSize(300, 28), ratio, Qt::red);
            QPainter painter(&image);
            style().drawComplexControl(QStyle::CC_TitleBar, &option, &painter, nullptr);
            painter.end();
            // Between the title and the buttons: the grey of title bars, no accent.
            CHECK(near(at(image, 180, 14), title_bar_colour()));
            CHECK(near(at(image, 180, 27), divider_colour()));
            if (active) {
                // A 2 px accent line along the top edge.
                CHECK(near(at(image, 180, 0), accent_colour()));
                CHECK(near(at(image, 180, 1), accent_colour()));
                CHECK(near(at(image, 180, 2), title_bar_colour()));
            } else {
                CHECK(near(at(image, 180, 0), window_frame_colour()));
                CHECK(near(at(image, 180, window_frame_width - 1), window_frame_colour()));
                CHECK(near(at(image, 180, window_frame_width), title_bar_colour()));
            }
        }
    }
    // Minimise, maximise and close from left to right at the right end; no window icon.
    const QStyleOptionTitleBar option = title_bar_option(true);
    const auto rect = [&](QStyle::SubControl sub) {
        return style().subControlRect(QStyle::CC_TitleBar, &option, sub, nullptr);
    };
    const QRect minimise = rect(QStyle::SC_TitleBarMinButton);
    const QRect maximise = rect(QStyle::SC_TitleBarMaxButton);
    const QRect close = rect(QStyle::SC_TitleBarCloseButton);
    const QRect label = rect(QStyle::SC_TitleBarLabel);
    REQUIRE(minimise.isValid());
    REQUIRE(maximise.isValid());
    REQUIRE(close.isValid());
    CHECK(minimise.right() < maximise.left());
    CHECK(maximise.right() < close.left());
    CHECK(close.right() < 300);
    CHECK(close.right() > 290);
    CHECK(label.right() < minimise.left());
    CHECK(rect(QStyle::SC_TitleBarSysMenu).isEmpty());
    CHECK(style().styleHint(QStyle::SH_TitleBar_NoBorder) != 0);
    CHECK(style().pixelMetric(QStyle::PM_TitleBarHeight, &option) >= 28);
    // The buttons are hit on at least 24 by 24 pixels, inside the title bar.
    for (const QRect& button : {minimise, maximise, close}) {
        CHECK(button.width() >= 24);
        CHECK(button.height() >= 24);
        CHECK(button.top() >= 0);
        CHECK(button.bottom() < 28);
    }

    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        // Close under the pointer: the tint of close, its symbol in the text colour with 4.5:1;
        // pressed, a little stronger.
        QStyleOptionTitleBar over = title_bar_option(true);
        over.activeSubControls = QStyle::SC_TitleBarCloseButton;
        over.state |= QStyle::State_MouseOver;
        QImage image = canvas(QSize(300, 28), ratio, Qt::red);
        QPainter painter(&image);
        style().drawComplexControl(QStyle::CC_TitleBar, &over, &painter, nullptr);
        painter.end();
        CHECK(near(at(image, close.left() + 2, close.center().y()), close_button_colour()));
        CHECK(near(at(image, maximise.left() + 2, maximise.center().y()), title_bar_colour()));
        CHECK(contrast_ratio(text_colour(), close_button_colour()) >= 4.5);
        CHECK(contrast_ratio(text_colour(), close_button_colour(true)) >= 4.5);
        CHECK(close_button_colour(true) != close_button_colour());

        // A long title is cut before the buttons: nothing of it between the label and them.
        QStyleOptionTitleBar long_title = title_bar_option(false);
        long_title.text = QString(80, QLatin1Char('W'));
        QImage cut = canvas(QSize(300, 28), ratio, Qt::red);
        QPainter cut_painter(&cut);
        style().drawComplexControl(QStyle::CC_TitleBar, &long_title, &cut_painter, nullptr);
        cut_painter.end();
        for (int x = label.right() + 1; x < minimise.left(); ++x) {
            for (int y = 3; y < 25; ++y) {
                INFO("x " << x << " y " << y);
                CHECK(near(at(cut, x, y), title_bar_colour()));
            }
        }
    }
}

TEST_CASE("style: the help button of a title bar shows the help symbol", "[app][style]") {
    QStyleOptionTitleBar option = title_bar_option(true);
    option.titleBarFlags |= Qt::WindowContextHelpButtonHint;
    const QRect help = style().subControlRect(QStyle::CC_TitleBar, &option,
                                              QStyle::SC_TitleBarContextHelpButton, nullptr);
    const QRect minimise =
        style().subControlRect(QStyle::CC_TitleBar, &option, QStyle::SC_TitleBarMinButton, nullptr);
    REQUIRE(help.width() >= 16);
    REQUIRE(help.height() >= 16);
    CHECK(help.right() < minimise.left());
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        QImage image = canvas(QSize(300, 28), ratio, Qt::red);
        QPainter painter(&image);
        style().drawComplexControl(QStyle::CC_TitleBar, &option, &painter, nullptr);
        painter.end();
        // The symbol in the middle of the button at 16 pixels, in the secondary text of the
        // other buttons at rest.
        const QRectF box(help.x() + (help.width() - 16) / 2, help.y() + (help.height() - 16) / 2,
                         16, 16);
        QImage expected = canvas(QSize(300, 28), ratio, title_bar_colour());
        QPainter expected_painter(&expected);
        draw_icon(expected_painter, Icon::help, box, secondary_text_colour());
        expected_painter.end();
        int symbol = 0;
        for (int y = help.top() * ratio; y <= help.bottom() * ratio; ++y) {
            for (int x = help.left() * ratio; x <= help.right() * ratio; ++x) {
                INFO("x " << x << " y " << y);
                CHECK(near(image.pixelColor(x, y), expected.pixelColor(x, y)));
                symbol += expected.pixelColor(x, y) != title_bar_colour() ? 1 : 0;
            }
        }
        CHECK(symbol >= 10 * ratio * ratio);
    }
}

TEST_CASE("style: icons keep their contrast on what the style paints behind them", "[app][style]") {
    const QPalette palette = QApplication::palette();
    const auto ink = [&](QIcon::Mode mode, QIcon::State state) {
        return icon_ink(palette, mode, state);
    };
    // At rest, on every surface a button or a row lies on, in the colour of the text beside it.
    for (const QColor& surface : surfaces()) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(ink(QIcon::Normal, QIcon::Off), surface) >= 4.5);
    }
    CHECK(ink(QIcon::Normal, QIcon::Off) == text_colour());
    // A tool under the pointer (the hover fill) and a checked tool (its fill on the bar and on a
    // panel, also under the pointer): bright, as the text of such a button.
    CHECK(ink(QIcon::Active, QIcon::Off) == selected_text_colour());
    CHECK(ink(QIcon::Normal, QIcon::On) == selected_text_colour());
    CHECK(contrast_ratio(ink(QIcon::Active, QIcon::Off), hover_colour()) >= 3.0);
    for (const QColor& surface : {bar_colour(), panel_colour()}) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(ink(QIcon::Normal, QIcon::On), checked_colour(surface)) >= 3.0);
        CHECK(contrast_ratio(ink(QIcon::Active, QIcon::On), checked_colour(surface, true)) >= 3.0);
    }
    // An icon in a menu row under the pointer has the colour of the row's text on the menu's
    // highlight.
    CHECK(contrast_ratio(ink(QIcon::Normal, QIcon::Off), hover_colour()) >= 4.5);
    // An icon in a selected row: the colour of the selected text, on the selection of a panel
    // and of a field, also under the pointer.
    CHECK(ink(QIcon::Selected, QIcon::Off) == selected_text_colour());
    for (const QColor& surface : {panel_colour(), field_colour()}) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(ink(QIcon::Selected, QIcon::Off), selection_colour(surface)) >= 3.0);
        CHECK(contrast_ratio(ink(QIcon::Selected, QIcon::Off), selection_colour(surface, true)) >=
              3.0);
    }
    // Disabled: on the bar, the panels and the fill of controls, which a disabled checked tool
    // shows instead of the accent tint.
    CHECK(ink(QIcon::Disabled, QIcon::Off) == disabled_text_colour());
    CHECK(ink(QIcon::Disabled, QIcon::On) == disabled_text_colour());
    for (const QColor& surface : {bar_colour(), panel_colour(), control_colour()}) {
        INFO("surface " << describe(surface));
        CHECK(contrast_ratio(ink(QIcon::Disabled, QIcon::Off), surface) >= 3.0);
    }
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        QToolButton button;
        button.setAutoRaise(true);
        button.setCheckable(true);
        button.setChecked(true);
        button.setEnabled(false);
        QStyleOptionToolButton option;
        option.initFrom(&button);
        option.rect = QRect(0, 0, 30, 30);
        option.state |= QStyle::State_AutoRaise | QStyle::State_On;
        option.subControls = QStyle::SC_ToolButton;
        option.toolButtonStyle = Qt::ToolButtonIconOnly;
        QImage image = canvas(QSize(30, 30), ratio, bar_colour());
        QPainter painter(&image);
        style().drawComplexControl(QStyle::CC_ToolButton, &option, &painter, &button);
        painter.end();
        CHECK(near(at(image, 15, 15), control_colour()));
    }
}

TEST_CASE("style: a tool bar too narrow for its tools shows the button for the rest",
          "[app][style]") {
    QMainWindow window;
    auto* bar = new QToolBar(&window);
    bar->setMovable(false);
    bar->setIconSize(QSize(18, 18));
    window.addToolBar(Qt::TopToolBarArea, bar);
    for (int i = 0; i < 24; ++i) {
        bar->addAction(line_icon(Icon::plus), QStringLiteral("Tool %1").arg(i));
    }
    window.setCentralWidget(new QWidget(&window));
    window.resize(900, 200);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* extension = bar->findChild<QToolButton*>(QStringLiteral("qt_toolbar_ext_button"));
    REQUIRE(extension != nullptr);
    CHECK_FALSE(extension->isVisible());

    window.resize(300, 200);
    QApplication::processEvents();
    CHECK(extension->isVisible());
    CHECK(extension->width() >= 20);
    // Its symbol is the chevron of the set, drawn so that it shows on the bar.
    const QImage symbol =
        extension->icon().pixmap(QSize(16, 16), 1.0, QIcon::Normal, QIcon::Off).toImage();
    QColor strongest(0, 0, 0, 0);
    for (int y = 0; y < symbol.height(); ++y) {
        for (int x = 0; x < symbol.width(); ++x) {
            if (symbol.pixelColor(x, y).alpha() > strongest.alpha()) {
                strongest = symbol.pixelColor(x, y);
            }
        }
    }
    CHECK(strongest.alpha() == 255);
    CHECK(contrast_ratio(strongest, bar_colour()) >= 4.5);
    QImage chevron(16, 16, QImage::Format_ARGB32_Premultiplied);
    chevron.fill(Qt::transparent);
    {
        QPainter painter(&chevron);
        draw_icon(painter, Icon::chevron_right, QRectF(0, 0, 16, 16), strongest);
    }
    CHECK(chevron == symbol.convertToFormat(QImage::Format_ARGB32_Premultiplied));
    // What does not fit is reached through it: the bar opens to show it all.
    extension->click();
    QApplication::processEvents();
    CHECK(extension->isChecked());
    extension->click();
    QApplication::processEvents();
}

TEST_CASE("style: a menu item under the pointer gets the hover fill", "[app][style]") {
    for (const int ratio : {1, 2}) {
        INFO("device pixel ratio " << ratio);
        QStyleOptionMenuItem option;
        option.rect = QRect(0, 0, 200, 24);
        option.state = QStyle::State_Enabled | QStyle::State_Selected;
        option.menuItemType = QStyleOptionMenuItem::Normal;
        option.text = QStringLiteral("Zoom In");
        option.palette = QApplication::palette();
        option.font = QApplication::font();
        QImage image = canvas(QSize(200, 24), ratio, Qt::red);
        QPainter painter(&image);
        style().drawControl(QStyle::CE_MenuItem, &option, &painter, nullptr);
        painter.end();
        CHECK(near(at(image, 190, 12), hover_colour()));

        QStyleOptionMenuItem separator = option;
        separator.state = QStyle::State_Enabled;
        separator.menuItemType = QStyleOptionMenuItem::Separator;
        separator.text.clear();
        separator.rect = QRect(0, 0, 200, 9);
        QImage line = canvas(QSize(200, 9), ratio, Qt::red);
        QPainter line_painter(&line);
        style().drawControl(QStyle::CE_MenuItem, &separator, &line_painter, nullptr);
        line_painter.end();
        CHECK(near(at(line, 100, 4), separator_colour()));
        CHECK(near(at(line, 100, 1), bar_colour()));
    }
}

TEST_CASE("style: a group box has room for its whole title, which is written semi-bold",
          "[app][style]") {
    // A long title, as translations make them: measured in the regular weight it would be cut
    // off at its end.
    QGroupBox box(QStringLiteral("Erscheinungsbild der Arbeitsfl\u00e4che"));
    box.resize(600, 200);
    QStyleOptionGroupBox option;
    option.initFrom(&box);
    option.text = box.title();
    option.subControls = QStyle::SC_GroupBoxFrame | QStyle::SC_GroupBoxLabel;
    option.textAlignment = Qt::AlignLeft;
    const QRect label =
        box.style()->subControlRect(QStyle::CC_GroupBox, &option, QStyle::SC_GroupBoxLabel, &box);
    QFont font = box.font();
    font.setWeight(QFont::DemiBold);
    CHECK(label.width() >= QFontMetrics(font).horizontalAdvance(box.title()));
    CHECK(label.right() <= box.rect().right());
}
