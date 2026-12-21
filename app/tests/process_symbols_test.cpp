// SPDX-License-Identifier: GPL-3.0-or-later

// The symbols of the processes (process_symbols.h): every process of the engine and every command
// the tool panel lists among them has one of its own and a process without one gets the sliders;
// each paints inside its box, in a sensible share of it, in its ink and in nothing else; each
// differs at 16 pixels from every other symbol of the program, process or not, by as much as the
// legibility of the selection tools asks (icons_test.cpp); at a ratio of 2 each is the same drawing
// with four times the pixels; the QIcon takes its ink by mode and state as the line icons do; and
// the rows of the tool panel, the entries of the Process menu and the process icons on the
// workspace show the symbol of their process.

#include "app_test_support.h"
#include "file_io.h"
#include "icons.h"
#include "main_window.h"
#include "process_catalogue.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_symbols.h"
#include "style.h"
#include "tool_panel.h"

#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QImage>
#include <QMenu>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QThreadPool>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using starbench::app::draw_process_symbol;
using starbench::app::Icon;
using starbench::app::process_symbol_icon;
using starbench::app::to_qstring;
using starbench::app::test::process;
using starbench::app::test::TestSettings;

namespace {

constexpr int margin = 4;

/// An image of the device pixel ratio with a margin round a box of size pixels, transparent.
QImage blank(int size, double ratio) {
    const int side = static_cast<int>((size + 2 * margin) * ratio);
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    return image;
}

QImage drawn(std::string_view identifier, int size, const QColor& ink = Qt::white,
             double ratio = 1.0) {
    QImage image = blank(size, ratio);
    QPainter painter(&image);
    draw_process_symbol(painter, identifier, QRectF(margin, margin, size, size), ink);
    painter.end();
    return image;
}

QImage drawn(Icon icon, int size) {
    QImage image = blank(size, 1.0);
    QPainter painter(&image);
    starbench::app::draw_icon(painter, icon, QRectF(margin, margin, size, size), Qt::white);
    painter.end();
    return image;
}

int alpha(const QImage& image, int x, int y) { return qAlpha(image.pixel(x, y)); }

double coverage(const QImage& image) {
    double sum = 0.0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            sum += alpha(image, x, y) / 255.0;
        }
    }
    return sum;
}

/// The pixels whose alpha differs by more than the line icons' tests allow (icons_test.cpp).
int different_pixels(const QImage& first, const QImage& second) {
    int different = 0;
    for (int y = 0; y < first.height(); ++y) {
        for (int x = 0; x < first.width(); ++x) {
            if (std::abs(alpha(first, x, y) - alpha(second, x, y)) > 96) {
                ++different;
            }
        }
    }
    return different;
}

/// The centre of the ink in units of the image's logical pixels.
QPointF centre_of_ink(const QImage& image) {
    double sum = 0.0;
    QPointF weighted;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const double weight = alpha(image, x, y) / 255.0;
            sum += weight;
            weighted += QPointF(x + 0.5, y + 0.5) * weight;
        }
    }
    return weighted / sum / image.devicePixelRatio();
}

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

std::string_view identifier_of(const starbench::Process& process) {
    return process.declaration().identifier;
}

/// The pixels of an icon as a QIcon draws it, to compare two icons' drawings.
QImage pixels_of(const QIcon& icon, QIcon::Mode mode = QIcon::Normal) {
    return icon.pixmap(QSize(16, 16), 1.0, mode, QIcon::Off).toImage();
}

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

/// The identifier of the first bridge to an external tool among the processes of the engine.
std::string_view first_bridge() {
    for (const starbench::Process* listed : starbench::all_processes()) {
        if (!listed->declaration().external_tool.empty()) {
            return identifier_of(*listed);
        }
    }
    return {};
}

/// The legibility the selection tools are held to (icons_test.cpp): two symbols differ at 16
/// pixels in at least this many pixels.
constexpr int least_difference = 40;

} // namespace

TEST_CASE("process symbols: every process of the engine has one of its own",
          "[app][icons][process_symbols]") {
    const auto identifiers = starbench::app::process_symbol_identifiers();
    std::set<std::string_view> named(identifiers.begin(), identifiers.end());
    CHECK(named.size() == identifiers.size());
    std::set<std::string_view> engine;
    for (const starbench::Process* listed : starbench::all_processes()) {
        const std::string_view identifier = identifier_of(*listed);
        CAPTURE(std::string(identifier));
        engine.insert(identifier);
        // A process added to the engine without a symbol fails here, so that it gets one.
        CHECK(starbench::app::has_process_symbol(identifier));
        // The bridges, and only they, carry the mark of an external tool.
        CHECK(starbench::app::process_symbol_marks_external_tool(identifier) ==
              !listed->declaration().external_tool.empty());
    }
    // Every command listed among the processes has one too, without the mark of a bridge.
    std::set<std::string_view> listed = engine;
    for (const auto& command : starbench::app::catalogue_commands()) {
        CAPTURE(std::string(command.identifier));
        listed.insert(command.identifier);
        CHECK(starbench::app::has_process_symbol(command.identifier));
        CHECK_FALSE(starbench::app::process_symbol_marks_external_tool(command.identifier));
    }
    // No symbol for a process the engine does not have, or a command the list does not have.
    CHECK(named == listed);
}

TEST_CASE("process symbols: each command on channels draws its own at 16, 24 and 48 pixels",
          "[app][icons][process_symbols]") {
    for (const auto& command : starbench::app::catalogue_commands()) {
        for (const int size : {16, 24, 48}) {
            CAPTURE(std::string(command.identifier), size);
            const QImage image = drawn(command.identifier, size);
            CHECK(coverage(image) >= size * size / 40.0);
            // Not the sliders of a process without a symbol.
            CHECK(different_pixels(image, drawn(Icon::sliders, size)) >= size * 2);
            const QIcon icon = process_symbol_icon(command.identifier);
            CHECK(coverage(icon.pixmap(QSize(size, size), 1.0).toImage()) >= size * size / 40.0);
        }
    }
}

TEST_CASE("process symbols: a process without one gets the sliders",
          "[app][icons][process_symbols]") {
    CHECK_FALSE(starbench::app::has_process_symbol("star_reduction"));
    CHECK_FALSE(starbench::app::process_symbol_marks_external_tool("star_reduction"));
    CHECK(drawn("star_reduction", 16) == drawn(Icon::sliders, 16));
    CHECK(pixels_of(process_symbol_icon("star_reduction")) ==
          pixels_of(starbench::app::line_icon(Icon::sliders)));
    CHECK(process_symbol_icon("star_reduction").name() == QStringLiteral("star_reduction"));
}

TEST_CASE("process symbols: each paints inside its box, in a sensible share of it",
          "[app][icons][process_symbols]") {
    for (const std::string_view identifier : starbench::app::process_symbol_identifiers()) {
        for (const int size : {12, 16, 20, 32}) {
            for (const double ratio : {1.0, 2.0}) {
                CAPTURE(std::string(identifier), size, ratio);
                const QImage image = drawn(identifier, size, Qt::white, ratio);
                const int inside_from = static_cast<int>(margin * ratio);
                const int inside_to = static_cast<int>((margin + size) * ratio);
                int outside = 0;
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        if (alpha(image, x, y) != 0 && (x < inside_from || x >= inside_to ||
                                                        y < inside_from || y >= inside_to)) {
                            ++outside;
                        }
                    }
                }
                CHECK(outside == 0);
                // Enough to be seen, and lines rather than a blot: between a fortieth and half
                // of the box.
                const double area = size * ratio * size * ratio;
                CHECK(coverage(image) >= area / 40.0);
                CHECK(coverage(image) <= area / 2.0);
            }
        }
    }
}

TEST_CASE("process symbols: each differs from every other symbol of the program",
          "[app][icons][process_symbols]") {
    const auto identifiers = starbench::app::process_symbol_identifiers();
    std::vector<QImage> images;
    for (const std::string_view identifier : identifiers) {
        images.push_back(drawn(identifier, 16));
    }
    int least = 16 * 16;
    for (std::size_t a = 0; a < identifiers.size(); ++a) {
        for (std::size_t b = a + 1; b < identifiers.size(); ++b) {
            const int different = different_pixels(images[a], images[b]);
            CAPTURE(std::string(identifiers[a]), std::string(identifiers[b]), different);
            CHECK(different >= least_difference);
            least = std::min(least, different);
        }
        for (const Icon icon : starbench::app::all_icons()) {
            const int different = different_pixels(images[a], drawn(icon, 16));
            CAPTURE(std::string(identifiers[a]), starbench::app::icon_identifier(icon), different);
            CHECK(different >= least_difference);
            least = std::min(least, different);
        }
    }
    INFO("least difference " << least);
    CHECK(least >= least_difference);
}

TEST_CASE("process symbols: drawn in their ink and nothing else", "[app][icons][process_symbols]") {
    for (const QColor ink : {QColor(200, 40, 120), QColor(30, 160, 220, 128)}) {
        for (const std::string_view identifier : starbench::app::process_symbol_identifiers()) {
            CAPTURE(std::string(identifier), ink.name(QColor::HexArgb));
            const QImage image = drawn(identifier, 20, ink);
            int most = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QColor colour = image.pixelColor(x, y);
                    most = std::max(most, colour.alpha());
                    if (colour.alpha() >= 48) {
                        CHECK(std::abs(colour.red() - ink.red()) <= 6);
                        CHECK(std::abs(colour.green() - ink.green()) <= 6);
                        CHECK(std::abs(colour.blue() - ink.blue()) <= 6);
                    }
                }
            }
            // Where lines meet the ink is laid down once.
            CHECK(most <= ink.alpha() + 1);
            CHECK(most >= ink.alpha() * 4 / 5);
        }
    }
    CHECK(coverage(drawn("curves", 16, QColor(0, 0, 0, 0))) == 0.0);
}

TEST_CASE("process symbols: a ratio of 2 gives the same drawing with twice the pixels",
          "[app][icons][process_symbols]") {
    for (const std::string_view identifier : starbench::app::process_symbol_identifiers()) {
        CAPTURE(std::string(identifier));
        const QIcon icon = process_symbol_icon(identifier);
        CHECK(icon.name() == to_qstring(identifier));
        const QPixmap single = icon.pixmap(QSize(16, 16), 1.0);
        const QPixmap twice = icon.pixmap(QSize(16, 16), 2.0);
        CHECK(single.size() == QSize(16, 16));
        CHECK(twice.size() == QSize(32, 32));
        CHECK(twice.devicePixelRatio() == 2.0);
        const double ratio = coverage(twice.toImage()) / coverage(single.toImage());
        CHECK(ratio > 3.0);
        CHECK(ratio < 5.0);
        // The same drawing: the ink lies in the same place, within what placing lines on the
        // pixels moves.
        const QImage on_device = drawn(identifier, 16, Qt::white, 2.0);
        const QImage on_single = drawn(identifier, 16);
        const double device_ratio = coverage(on_device) / coverage(on_single);
        CHECK(device_ratio > 3.0);
        CHECK(device_ratio < 5.0);
        const QPointF moved = centre_of_ink(on_device) - centre_of_ink(on_single);
        CHECK(std::hypot(moved.x(), moved.y()) < 0.5);
    }
}

TEST_CASE("process symbols: the QIcon takes its ink by mode and state",
          "[app][icons][process_symbols]") {
    const QColor text(0xc0, 0xc0, 0xc0);
    const QColor disabled(0x60, 0x60, 0x60);
    const QColor bright(0xff, 0xff, 0xff);
    const QColor highlighted(0x10, 0x10, 0x10);
    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    palette.setColor(QPalette::BrightText, bright);
    palette.setColor(QPalette::HighlightedText, highlighted);
    const PaletteForTest set(palette);
    REQUIRE_FALSE(first_bridge().empty());
    for (const std::string_view identifier : {std::string_view("curves"), first_bridge()}) {
        CAPTURE(std::string(identifier));
        const QIcon icon = process_symbol_icon(identifier);
        const auto ink = [&icon](QIcon::Mode mode, QIcon::State state) {
            return strongest(icon.pixmap(QSize(20, 20), 1.0, mode, state).toImage()).rgb();
        };
        // As icon_ink() gives it to the line icons, which the neighbouring symbols are.
        for (const QIcon::Mode mode :
             {QIcon::Normal, QIcon::Disabled, QIcon::Active, QIcon::Selected}) {
            for (const QIcon::State state : {QIcon::Off, QIcon::On}) {
                CAPTURE(static_cast<int>(mode), static_cast<int>(state));
                CHECK(ink(mode, state) ==
                      starbench::app::icon_ink(QApplication::palette(), mode, state).rgb());
            }
        }
        CHECK(ink(QIcon::Normal, QIcon::Off) == text.rgb());
        CHECK(ink(QIcon::Disabled, QIcon::Off) == disabled.rgb());
        CHECK(ink(QIcon::Active, QIcon::Off) == bright.rgb());
        CHECK(ink(QIcon::Selected, QIcon::Off) == highlighted.rgb());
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
}

TEST_CASE("process symbols: the tool panel, the Process menu and the process icons show them",
          "[app][icons][process_symbols][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("process-symbols"));
    starbench::app::MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    QApplication::processEvents();

    // Every row of a process in the tool panel, also among the recently used and in a search,
    // carries the symbol of its process; the rows of the groups carry none.
    starbench::app::ToolPanel& panel = window.tool_panel();
    panel.note_used(process("curves"));
    const auto check_rows = [&panel] {
        int rows = 0;
        for (QTreeWidgetItemIterator it(panel.tree()); *it != nullptr; ++it) {
            const QTreeWidgetItem* item = *it;
            if (item->parent() == nullptr) {
                CHECK(item->icon(0).isNull());
                continue;
            }
            ++rows;
            const QByteArray identifier = item->icon(0).name().toUtf8();
            const starbench::app::CatalogueEntry shown =
                starbench::app::find_entry(std::string_view(
                    identifier.constData(), static_cast<std::size_t>(identifier.size())));
            REQUIRE(shown);
            CHECK(item->text(0) == shown.label());
            CHECK(pixels_of(item->icon(0)) == pixels_of(process_symbol_icon(shown.identifier())));
        }
        return rows;
    };
    // Gradient Removal by Reference is listed as Gradient Removal, whose window serves it.
    const int entries_listed = static_cast<int>(starbench::all_processes().size() +
                                                starbench::app::catalogue_commands().size()) -
                               1;
    CHECK(panel.group_titles().front() == QStringLiteral("Recently used"));
    CHECK(check_rows() == entries_listed + 1);
    panel.set_search(QStringLiteral("stretch"));
    // The nine stretches and Display Stretch.
    CHECK(check_rows() == 10);
    panel.set_search(QString());
    // The rows keep their height with the symbols: a row is as high as the font needs with its
    // padding (at least 20 pixels), as the line of a title, which has no symbol, is below the
    // room before it; the symbol fits into it. (The titles are no longer as high as the rows:
    // the room before them sets the groups apart.)
    const QModelIndex first = panel.tree()->model()->index(0, 0);
    const QModelIndex row = panel.tree()->model()->index(0, 0, first);
    const int height = std::max(starbench::app::ToolPanelMeasures::row_height,
                                panel.tree()->fontMetrics().height() +
                                    starbench::app::ToolPanelMeasures::row_padding);
    CHECK(panel.tree()->iconSize() == QSize(16, 16));
    CHECK(panel.tree()->visualRect(row).height() == height);
    const int title = panel.tree()->visualRect(first).height() -
                      starbench::app::ToolPanelMeasures::first_title_air;
    CHECK(title >= starbench::app::ToolPanelMeasures::row_height);
    CHECK(title <= height);
    CHECK(panel.tree()->visualRect(row).height() >= 16);

    // Every entry of the Process menu.
    int entries = 0;
    for (const QAction* group : window.process_menu()->actions()) {
        if (group->menu() == nullptr || !group->menu()->objectName().isEmpty()) {
            // The search, the separator and the two lists before the groups.
            continue;
        }
        CHECK(group->icon().isNull());
        for (const QAction* action : group->menu()->actions()) {
            ++entries;
            CAPTURE(action->objectName());
            CHECK(action->icon().name() == action->objectName());
            const QByteArray identifier = action->objectName().toUtf8();
            CHECK(pixels_of(action->icon()) ==
                  pixels_of(process_symbol_icon(std::string_view(
                      identifier.constData(), static_cast<std::size_t>(identifier.size())))));
            CHECK(pixels_of(action->icon(), QIcon::Disabled) !=
                  pixels_of(action->icon(), QIcon::Normal));
        }
    }
    CHECK(entries == entries_listed);

    // A process icon on the workspace shows the symbol of its process where the sliders were, in
    // the secondary text colour on the chip's fill.
    starbench::app::ProcessIcons& icons = window.process_icons().icons();
    starbench::app::ProcessIconLayer& layer = window.process_icons().layer();
    for (const std::string_view symbol : {std::string_view("gaussian_blur"), first_bridge()}) {
        const std::string identifier_text(symbol);
        const char* identifier = identifier_text.c_str();
        CAPTURE(identifier);
        const auto id = icons.add(starbench::app::ProcessIcon{
            &process(identifier), process(identifier).default_parameters(), QStringLiteral("Icon"),
            QPoint(40, 40)});
        QApplication::processEvents();
        const QImage shot = layer.grab().toImage().convertToFormat(QImage::Format_RGB32);
        const QRectF tile = QRectF(icons.shown_rect(*icons.find(id))).adjusted(1, 1, -1, -1);
        const QRect box(static_cast<int>(std::round(tile.left() + 3.0)),
                        static_cast<int>(std::round(tile.center().y() - 8.0)), 16, 16);
        QImage expected(16, 16, QImage::Format_RGB32);
        expected.fill(starbench::app::control_colour());
        {
            QPainter painter(&expected);
            draw_process_symbol(painter, identifier, QRectF(0, 0, 16, 16),
                                starbench::app::secondary_text_colour());
        }
        const QImage seen = shot.copy(box);
        int unlike = 0;
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 16; ++x) {
                const QColor a = seen.pixelColor(x, y);
                const QColor b = expected.pixelColor(x, y);
                unlike += std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) +
                                      std::abs(a.blue() - b.blue()) >
                                  12
                              ? 1
                              : 0;
            }
        }
        CHECK(unlike == 0);
        icons.remove(std::vector<starbench::app::ProcessIcons::Id>{id});
    }
}
