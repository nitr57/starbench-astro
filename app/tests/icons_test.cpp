// SPDX-License-Identifier: GPL-3.0-or-later

// The line icons of the program (icons.h): every icon paints, inside its box, unlike every other
// icon, in the colour it is given, sharp along the axes at 16 pixels and with twice the pixels on
// a ratio of 2; the brush and the selection shapes read at 16 pixels; the icons of line_icon()
// take their ink from the palette for each mode and state and follow a changed palette; and the
// tool bars show the tools with these icons in their groups.

#include "app_test_support.h"
#include "icons.h"
#include "main_window.h"
#include "selection_menu.h"
#include "selection_tools.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QThreadPool>
#include <QToolBar>
#include <QWidget>

#include <algorithm>
#include <cstdlib>
#include <vector>

using starbench::app::draw_icon;
using starbench::app::Icon;
using starbench::app::icon_identifier;
using starbench::app::line_icon;

namespace {

constexpr int margin = 4;

/// The icon drawn by draw_icon() in a box of size pixels with a margin round it, on a transparent
/// image of the device pixel ratio.
QImage drawn(Icon icon, int size, const QColor& ink = Qt::white, double ratio = 1.0) {
    const int side = static_cast<int>((size + 2 * margin) * ratio);
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    draw_icon(painter, icon, QRectF(margin, margin, size, size), ink);
    painter.end();
    return image;
}

int alpha(const QImage& image, int x, int y) { return qAlpha(image.pixel(x, y)); }

/// The sum of the alpha of all pixels, in units of a whole pixel.
double coverage(const QImage& image) {
    double sum = 0.0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            sum += alpha(image, x, y) / 255.0;
        }
    }
    return sum;
}

/// The colour of the most opaque pixel, unpremultiplied.
QColor strongest(const QImage& image) {
    QColor found(0, 0, 0, 0);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor colour = image.pixelColor(x, y);
            if (colour.alpha() > found.alpha()) {
                found = colour;
            }
        }
    }
    return found;
}

/// Sets the application's palette for the time of a test and puts the old one back.
class PaletteForTest {
  public:
    explicit PaletteForTest(const QPalette& palette) : old_(QApplication::palette()) {
        QApplication::setPalette(palette);
    }
    ~PaletteForTest() { QApplication::setPalette(old_); }

    PaletteForTest(const PaletteForTest&) = delete;
    PaletteForTest& operator=(const PaletteForTest&) = delete;
    PaletteForTest(PaletteForTest&&) = delete;
    PaletteForTest& operator=(PaletteForTest&&) = delete;

  private:
    QPalette old_;
};

QPalette palette_of(const QColor& text, const QColor& disabled, const QColor& bright,
                    const QColor& highlighted) {
    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    palette.setColor(QPalette::BrightText, bright);
    palette.setColor(QPalette::HighlightedText, highlighted);
    return palette;
}

} // namespace

TEST_CASE("icons: every icon has a name of its own", "[app][icons]") {
    const auto icons = starbench::app::all_icons();
    CHECK(icons.size() == static_cast<std::size_t>(Icon::help) + 1);
    QSet<QString> names;
    for (std::size_t i = 0; i < icons.size(); ++i) {
        CHECK(icons[i] == static_cast<Icon>(i));
        const QString name = QString::fromLatin1(icon_identifier(icons[i]));
        CAPTURE(name);
        CHECK_FALSE(name.isEmpty());
        CHECK_FALSE(names.contains(name));
        names.insert(name);
    }
}

TEST_CASE("icons: every icon paints inside its box", "[app][icons]") {
    for (const Icon icon : starbench::app::all_icons()) {
        for (const int size : {12, 16, 20, 32}) {
            for (const double ratio : {1.0, 2.0}) {
                CAPTURE(icon_identifier(icon), size, ratio);
                const QImage image = drawn(icon, size, Qt::white, ratio);
                const int inside_from = static_cast<int>(margin * ratio);
                const int inside_to = static_cast<int>((margin + size) * ratio);
                int painted = 0;
                int outside = 0;
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        if (alpha(image, x, y) == 0) {
                            continue;
                        }
                        ++painted;
                        if (x < inside_from || x >= inside_to || y < inside_from ||
                            y >= inside_to) {
                            ++outside;
                        }
                    }
                }
                CHECK(outside == 0);
                // Something a person can see: at least a few pixels of the box's area.
                CHECK(coverage(image) >= size * ratio * size * ratio / 40.0);
                CHECK(painted > 0);
            }
        }
    }
}

TEST_CASE("icons: every icon differs from every other", "[app][icons]") {
    const auto icons = starbench::app::all_icons();
    for (const int size : {16, 32}) {
        std::vector<QImage> images;
        for (const Icon icon : icons) {
            images.push_back(drawn(icon, size));
        }
        for (std::size_t a = 0; a < icons.size(); ++a) {
            for (std::size_t b = a + 1; b < icons.size(); ++b) {
                int different = 0;
                for (int y = 0; y < images[a].height(); ++y) {
                    for (int x = 0; x < images[a].width(); ++x) {
                        if (std::abs(alpha(images[a], x, y) - alpha(images[b], x, y)) > 96) {
                            ++different;
                        }
                    }
                }
                CAPTURE(size, icon_identifier(icons[a]), icon_identifier(icons[b]));
                CHECK(different >= size / 2);
            }
        }
    }
}

TEST_CASE("icons: an icon is drawn in its ink and in nothing else", "[app][icons]") {
    for (const QColor ink : {QColor(200, 40, 120), QColor(30, 160, 220, 128)}) {
        for (const Icon icon : starbench::app::all_icons()) {
            CAPTURE(icon_identifier(icon), ink.name(QColor::HexArgb));
            const QImage image = drawn(icon, 20, ink);
            int most = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QColor colour = image.pixelColor(x, y);
                    most = std::max(most, colour.alpha());
                    // Below this the colour of a premultiplied pixel is too coarse to compare.
                    if (colour.alpha() >= 48) {
                        CHECK(std::abs(colour.red() - ink.red()) <= 6);
                        CHECK(std::abs(colour.green() - ink.green()) <= 6);
                        CHECK(std::abs(colour.blue() - ink.blue()) <= 6);
                    }
                }
            }
            // Where lines meet the ink is laid down once: never more opaque than the ink. (A line
            // of 1.75 pixels at 20 pixels lies on two pixels, neither of them covered whole.)
            CHECK(most <= ink.alpha() + 1);
            CHECK(most >= ink.alpha() * 4 / 5);
        }
    }

    // Nothing at all for a transparent ink or an empty box.
    const QImage clear = drawn(Icon::eye, 16, QColor(0, 0, 0, 0));
    CHECK(coverage(clear) == 0.0);
    QImage empty(20, 20, QImage::Format_ARGB32_Premultiplied);
    empty.fill(Qt::transparent);
    {
        QPainter painter(&empty);
        draw_icon(painter, Icon::eye, QRectF(4.0, 4.0, 0.0, 16.0), Qt::white);
    }
    CHECK(coverage(empty) == 0.0);
}

TEST_CASE("icons: lines along the axes are sharp at 16 pixels", "[app][icons]") {
    // The plus: its upright line covers one column of pixels whole, and its neighbours only by
    // what the width of 1.4 adds on either side.
    const QImage plus = drawn(Icon::plus, 16);
    int whole_column = -1;
    for (int x = margin; x < margin + 16; ++x) {
        if (alpha(plus, x, margin + 5) == 255) {
            CHECK(whole_column == -1);
            whole_column = x;
        }
    }
    REQUIRE(whole_column != -1);
    for (int y = margin + 4; y <= margin + 12; ++y) {
        if (y >= margin + 7 && y <= margin + 9) {
            continue; // the crossing line
        }
        CAPTURE(y);
        CHECK(alpha(plus, whole_column, y) == 255);
        CHECK(alpha(plus, whole_column - 1, y) <= 70);
        CHECK(alpha(plus, whole_column + 1, y) <= 70);
    }
    // The square of maximise: each of its sides is one whole row or column.
    const QImage square = drawn(Icon::maximise, 16);
    int whole_rows = 0;
    for (int y = 0; y < square.height(); ++y) {
        if (alpha(square, margin + 8, y) == 255) {
            ++whole_rows;
        }
    }
    CHECK(whole_rows == 2);
}

TEST_CASE("icons: the view commands are told apart and crisp at 16 pixels", "[app][icons]") {
    const std::vector<Icon> commands{Icon::fit_window_to_image, Icon::zoom_to_fit,
                                     Icon::zoom_to_whole_ratio_fit, Icon::actual_pixels};
    // Told apart at a glance: each differs from the others in a good share of its pixels.
    for (std::size_t a = 0; a < commands.size(); ++a) {
        for (std::size_t b = a + 1; b < commands.size(); ++b) {
            const QImage first = drawn(commands[a], 16);
            const QImage second = drawn(commands[b], 16);
            int different = 0;
            for (int y = 0; y < first.height(); ++y) {
                for (int x = 0; x < first.width(); ++x) {
                    if (std::abs(alpha(first, x, y) - alpha(second, x, y)) > 128) {
                        ++different;
                    }
                }
            }
            CAPTURE(icon_identifier(commands[a]), icon_identifier(commands[b]));
            CHECK(different >= 12);
        }
    }

    // "1:1": the strokes of the figures cover one column of pixels whole each, and the colon is
    // two solid squares with clear pixels between them.
    const QImage ratio = drawn(Icon::actual_pixels, 16);
    const int row = margin + 10;
    std::vector<int> strokes;
    for (int x = margin; x < margin + 16; ++x) {
        if (alpha(ratio, x, row) == 255) {
            strokes.push_back(x);
        }
    }
    REQUIRE(strokes.size() == 2);
    for (const int x : strokes) {
        CHECK(alpha(ratio, x - 1, row) <= 70);
        CHECK(alpha(ratio, x + 1, row) <= 70);
    }
    for (const int y : {7, 8, 11, 12}) {
        for (const int x : {7, 8}) {
            CAPTURE(x, y);
            CHECK(alpha(ratio, margin + x, margin + y) == 255);
        }
    }
    CHECK(alpha(ratio, margin + 7, margin + 10) == 0);
    CHECK(alpha(ratio, margin + 8, margin + 9) == 0);

    // Whole pixels: four solid squares of two by two pixels, apart by two clear pixels.
    const QImage whole = drawn(Icon::zoom_to_whole_ratio_fit, 16);
    for (const int x : {5, 6, 9, 10}) {
        for (const int y : {5, 6, 9, 10}) {
            CAPTURE(x, y);
            CHECK(alpha(whole, margin + x, margin + y) == 255);
        }
    }
    for (const int between : {7, 8}) {
        CHECK(alpha(whole, margin + between, margin + 5) == 0);
        CHECK(alpha(whole, margin + 5, margin + between) == 0);
    }
}

TEST_CASE("icons: the brush and the selection shapes read at 16 pixels", "[app][icons]") {
    // The brush: a thin handle from the top right, then a tip wider than it at the bottom left.
    // Counted per row of the box: the pixels painted at least a quarter. The handle lies on at
    // least four rows of the upper part, none of them wider than three pixels.
    const QImage brush = drawn(Icon::brush, 16);
    const auto painted_in_row = [&](int y) {
        int painted = 0;
        for (int x = margin; x < margin + 16; ++x) {
            painted += alpha(brush, x, margin + y) > 64 ? 1 : 0;
        }
        return painted;
    };
    int thin_rows = 0;
    for (int y = 0; y < 6; ++y) {
        const int painted = painted_in_row(y);
        CAPTURE(y, painted);
        CHECK(painted <= 3);
        thin_rows += painted > 0 ? 1 : 0;
    }
    CHECK(thin_rows >= 4);
    int widest = 0;
    for (int y = 8; y < 16; ++y) {
        widest = std::max(widest, painted_in_row(y));
    }
    CHECK(widest >= 4);

    // The polygon lasso is not taken for the ellipse, the rectangle or the free lasso: it
    // differs from each in far more pixels than any two icons must.
    const QImage polygon = drawn(Icon::polygon_lasso, 16);
    for (const Icon other : {Icon::ellipse, Icon::rectangle, Icon::lasso}) {
        const QImage image = drawn(other, 16);
        int different = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (std::abs(alpha(polygon, x, y) - alpha(image, x, y)) > 96) {
                    ++different;
                }
            }
        }
        CAPTURE(icon_identifier(other));
        CHECK(different >= 40);
    }
}

TEST_CASE("icons: a ratio of 2 gives twice the pixels", "[app][icons]") {
    for (const Icon icon : starbench::app::all_icons()) {
        CAPTURE(icon_identifier(icon));
        const QIcon line = line_icon(icon);
        const QPixmap single = line.pixmap(QSize(16, 16), 1.0);
        const QPixmap twice = line.pixmap(QSize(16, 16), 2.0);
        CHECK(single.size() == QSize(16, 16));
        CHECK(twice.size() == QSize(32, 32));
        CHECK(twice.devicePixelRatio() == 2.0);
        // The same drawing: four times the area, as the 32 pixel icon is.
        const double ratio = coverage(twice.toImage()) / coverage(single.toImage());
        CHECK(ratio > 3.0);
        CHECK(ratio < 5.0);
        // draw_icon() on a device of ratio 2 uses its pixels too.
        const QImage on_device = drawn(icon, 16, Qt::white, 2.0);
        const double device_ratio = coverage(on_device) / coverage(drawn(icon, 16));
        CHECK(device_ratio > 3.0);
        CHECK(device_ratio < 5.0);
    }
}

TEST_CASE("icons: line_icon takes its ink from the palette by mode and state", "[app][icons]") {
    const QColor text(0xc0, 0xc0, 0xc0);
    const QColor disabled(0x60, 0x60, 0x60);
    const QColor bright(0xff, 0xff, 0xff);
    const QColor highlighted(0x10, 0x10, 0x10);
    const PaletteForTest set(palette_of(text, disabled, bright, highlighted));
    const QIcon icon = line_icon(Icon::brush);
    const auto ink = [&icon](QIcon::Mode mode, QIcon::State state) {
        return strongest(icon.pixmap(QSize(20, 20), 1.0, mode, state).toImage()).rgb();
    };
    CHECK(ink(QIcon::Normal, QIcon::Off) == text.rgb());
    CHECK(ink(QIcon::Disabled, QIcon::Off) == disabled.rgb());
    CHECK(ink(QIcon::Disabled, QIcon::On) == disabled.rgb());
    CHECK(ink(QIcon::Normal, QIcon::On) == bright.rgb());
    CHECK(ink(QIcon::Active, QIcon::Off) == bright.rgb());
    CHECK(ink(QIcon::Selected, QIcon::Off) == highlighted.rgb());
    CHECK(ink(QIcon::Selected, QIcon::On) == highlighted.rgb());
    CHECK(ink(QIcon::Disabled, QIcon::Off) != ink(QIcon::Normal, QIcon::Off));
    CHECK(ink(QIcon::Normal, QIcon::On) != ink(QIcon::Normal, QIcon::Off));

    // A changed palette shows at once, in the same icon.
    const QColor other(0x30, 0x90, 0xe0);
    const PaletteForTest changed(palette_of(other, disabled, bright, highlighted));
    CHECK(ink(QIcon::Normal, QIcon::Off) == other.rgb());

    // The engine paints directly too, at the size of the rectangle.
    QImage painted(24, 24, QImage::Format_ARGB32_Premultiplied);
    painted.fill(Qt::transparent);
    {
        QPainter painter(&painted);
        icon.paint(&painter, QRect(4, 4, 16, 16), Qt::AlignCenter, QIcon::Disabled, QIcon::Off);
    }
    CHECK(strongest(painted).rgb() == disabled.rgb());
    CHECK(coverage(painted) > 10.0);
}

TEST_CASE("icons: an icon with a drawing of its own for the state On", "[app][icons]") {
    const QIcon pin = line_icon(Icon::pin_loose, Icon::pin);
    const QImage off = pin.pixmap(QSize(32, 32), 1.0, QIcon::Normal, QIcon::Off).toImage();
    const QImage on = pin.pixmap(QSize(32, 32), 1.0, QIcon::Normal, QIcon::On).toImage();
    const QImage loose = line_icon(Icon::pin_loose).pixmap(QSize(32, 32), 1.0).toImage();
    // The same ink, so that the drawing alone is compared.
    QImage upright =
        line_icon(Icon::pin).pixmap(QSize(32, 32), 1.0, QIcon::Normal, QIcon::On).toImage();
    CHECK(off == loose);
    CHECK(on == upright);
    CHECK(off.convertToFormat(QImage::Format_Alpha8) != on.convertToFormat(QImage::Format_Alpha8));
}

TEST_CASE("icons: the tool bars show the tools in groups", "[app][icons][tools]") {
    using starbench::app::SelectionTool;
    starbench::app::test::TestSettings settings(QStringLiteral("icons-tool-strip"));
    QThreadPool pool;
    starbench::app::MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    QApplication::processEvents();
    const starbench::app::SelectionTools& tools = window.selection_menu().tools();

    // Undo and redo | pointer and move | the selection tools | the painting tools, each group a
    // bar of its own, then the options.
    REQUIRE(window.undo_action() != nullptr);
    REQUIRE(window.redo_action() != nullptr);
    CHECK(window.undo_action()->toolTip().contains(QStringLiteral("Ctrl+Z")));
    const std::vector<std::vector<const QAction*>> expected{
        {window.undo_action(), window.redo_action()},
        {tools.action(SelectionTool::pointer), tools.action(SelectionTool::move)},
        {tools.action(SelectionTool::rectangle), tools.action(SelectionTool::ellipse),
         tools.action(SelectionTool::lasso), tools.action(SelectionTool::polygon),
         tools.action(SelectionTool::wand)},
        {tools.action(SelectionTool::brush), tools.action(SelectionTool::eraser),
         tools.action(SelectionTool::clone_stamp), tools.action(SelectionTool::healing_brush),
         tools.action(SelectionTool::spot_healing_brush), tools.action(SelectionTool::gradient)}};
    REQUIRE(tools.tool_bars().size() == expected.size());
    for (std::size_t b = 0; b < expected.size(); ++b) {
        CAPTURE(b);
        const QToolBar* bar = tools.tool_bars()[b];
        const QList<QAction*> actions = bar->actions();
        REQUIRE(actions.size() == static_cast<qsizetype>(expected[b].size()));
        for (std::size_t i = 0; i < expected[b].size(); ++i) {
            CAPTURE(i);
            const QAction* action = actions[static_cast<qsizetype>(i)];
            CHECK(action == expected[b][i]);
            CHECK_FALSE(action->icon().isNull());
            const QWidget* button = bar->widgetForAction(actions[static_cast<qsizetype>(i)]);
            REQUIRE(button != nullptr);
            CHECK(button->size() == QSize(30, 30));
        }
        CHECK(bar->iconSize() == QSize(18, 18));
    }
    // The options of the active tool follow in a bar of their own.
    REQUIRE_FALSE(tools.options_bar()->actions().isEmpty());
    CHECK(tools.options_bar()->actions().front()->isSeparator());
}
