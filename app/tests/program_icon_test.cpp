// SPDX-License-Identifier: GPL-3.0-or-later

// The program's icon (style.h) and the files that carry it to the systems (packaging/icons): the
// window icon has an image for every size, each the committed image of that size; the small
// sizes are the drawings made for them, with the baseline on whole pixels; the Windows .ico and
// the macOS .icns hold the sizes the systems ask for, the .ico the same images as the program.

#include "style.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QByteArray>
#include <QColor>
#include <QFile>
#include <QIcon>
#include <QImage>
#include <QList>
#include <QSize>
#include <QString>
#include <QtEndian>

#include <cstdint>
#include <cstdlib>
#include <set>
#include <utility>
#include <vector>

using starbench::app::program_icon;
using starbench::app::program_icon_sizes;

namespace {

const QString icon_folder = QStringLiteral(STARBENCH_ICON_DIR);

QByteArray read_file(const QString& path) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

/// The committed image of a size, premultiplied, so that fully transparent pixels compare equal
/// whatever colour they were stored with.
QImage committed(int size) {
    const QImage image(icon_folder + QStringLiteral("/png/starbench-%1.png").arg(size));
    REQUIRE(!image.isNull());
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

QImage of_icon(const QIcon& icon, int size) {
    return icon.pixmap(QSize(size, size), 1.0)
        .toImage()
        .convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

bool near(const QColor& colour, QRgb expected, int tolerance = 3) {
    return std::abs(colour.red() - qRed(expected)) <= tolerance &&
           std::abs(colour.green() - qGreen(expected)) <= tolerance &&
           std::abs(colour.blue() - qBlue(expected)) <= tolerance && colour.alpha() == 255;
}

std::uint32_t little32(const QByteArray& data, qsizetype at) {
    return qFromLittleEndian<std::uint32_t>(data.constData() + at);
}

std::uint16_t little16(const QByteArray& data, qsizetype at) {
    return qFromLittleEndian<std::uint16_t>(data.constData() + at);
}

std::uint32_t big32(const QByteArray& data, qsizetype at) {
    return qFromBigEndian<std::uint32_t>(data.constData() + at);
}

} // namespace

TEST_CASE("program icon: the window icon has an image for every size", "[app][program_icon]") {
    const QIcon icon = program_icon();
    REQUIRE(!icon.isNull());
    const std::vector<int> expected{16, 20, 24, 32, 40, 48, 64, 128, 256, 512};
    CHECK(std::vector<int>(program_icon_sizes().begin(), program_icon_sizes().end()) == expected);
    QList<QSize> sizes;
    for (const int size : expected) {
        sizes.append(QSize(size, size));
    }
    CHECK(icon.availableSizes() == sizes);
    for (const int size : expected) {
        CAPTURE(size);
        CHECK(of_icon(icon, size) == committed(size));
    }
#ifndef Q_OS_MACOS
    // The test program set it as the program does (on macOS the bundle's icon is kept).
    CHECK(!QApplication::windowIcon().isNull());
    CHECK(of_icon(QApplication::windowIcon(), 16) == committed(16));
#endif
}

TEST_CASE("program icon: the small sizes are drawn on whole pixels", "[app][program_icon]") {
    constexpr QRgb profile = 0x2fb5a6;
    constexpr QRgb star = 0xeafffb;
    struct Drawing {
        int size;
        int baseline_top; // the first of the two rows of the baseline
        int column;       // a column through the flat part of the baseline
        int star_x;       // the star's centre, on a pixel corner
        int star_y;
    };
    for (const Drawing& d : {Drawing{16, 10, 3, 8, 5}, Drawing{20, 13, 3, 10, 6},
                             Drawing{24, 15, 4, 12, 9}, Drawing{32, 20, 5, 16, 11}}) {
        CAPTURE(d.size);
        const QImage image = of_icon(program_icon(), d.size);
        // The baseline covers two whole rows in the colour of the profile; the rows above and
        // below are the tile's, with nothing of the line smeared into them.
        CHECK(near(image.pixelColor(d.column, d.baseline_top), profile));
        CHECK(near(image.pixelColor(d.column, d.baseline_top + 1), profile));
        CHECK(image.pixelColor(d.column, d.baseline_top - 1).green() < 50);
        CHECK(image.pixelColor(d.column, d.baseline_top + 2).green() < 50);
        // The four pixels round the star's centre are the star's colour, whole.
        for (const int x : {d.star_x - 1, d.star_x}) {
            for (const int y : {d.star_y - 1, d.star_y}) {
                CHECK(near(image.pixelColor(x, y), star));
            }
        }
        // A drawing of its own: the larger rendering scaled down gives other pixels.
        const QImage scaled =
            committed(40).scaled(d.size, d.size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        CHECK(scaled != image);
    }
}

TEST_CASE("program icon: the Windows .ico holds its sizes, the images of the program",
          "[app][program_icon]") {
    const QByteArray ico = read_file(icon_folder + QStringLiteral("/starbench.ico"));
    REQUIRE(ico.size() > 6);
    CHECK(little16(ico, 0) == 0);
    CHECK(little16(ico, 2) == 1);
    const int count = little16(ico, 4);
    const std::vector<int> expected{16, 20, 24, 32, 40, 48, 64, 256};
    REQUIRE(count == static_cast<int>(expected.size()));
    REQUIRE(ico.size() >= 6 + 16 * count);
    for (int i = 0; i < count; ++i) {
        const qsizetype entry = 6 + 16 * i;
        const int size = static_cast<int>(static_cast<unsigned char>(ico[entry]));
        const int side = size == 0 ? 256 : size;
        CAPTURE(i, side);
        CHECK(side == expected[static_cast<std::size_t>(i)]);
        CHECK(little16(ico, entry + 6) == 32);
        const std::uint32_t length = little32(ico, entry + 8);
        const std::uint32_t offset = little32(ico, entry + 12);
        REQUIRE(offset + length <= static_cast<std::uint32_t>(ico.size()));
        const QByteArray data = ico.mid(offset, length);
        if (side == 256) {
            // The largest as PNG: the committed file itself.
            CHECK(data == read_file(icon_folder + QStringLiteral("/png/starbench-256.png")));
            continue;
        }
        // The others as 32-bit bitmaps of twice the height (colours and mask), bottom row first;
        // their colours are the committed image's.
        REQUIRE(little32(data, 0) == 40);
        CHECK(static_cast<int>(little32(data, 4)) == side);
        CHECK(static_cast<int>(little32(data, 8)) == 2 * side);
        CHECK(little16(data, 14) == 32);
        // Straight from the file: a detour through premultiplied colours would round those of
        // translucent pixels.
        const QImage image = QImage(icon_folder + QStringLiteral("/png/starbench-%1.png").arg(side))
                                 .convertToFormat(QImage::Format_ARGB32);
        REQUIRE(!image.isNull());
        int differing = 0;
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                const qsizetype at = 40 + 4 * (static_cast<qsizetype>(side - 1 - y) * side + x);
                const QRgb stored = qRgba(static_cast<unsigned char>(data[at + 2]),
                                          static_cast<unsigned char>(data[at + 1]),
                                          static_cast<unsigned char>(data[at]),
                                          static_cast<unsigned char>(data[at + 3]));
                const QRgb pixel = image.pixel(x, y);
                if (qAlpha(stored) != qAlpha(pixel) ||
                    (qAlpha(pixel) != 0 && (stored & 0xffffff) != (pixel & 0xffffff))) {
                    ++differing;
                }
            }
        }
        CHECK(differing == 0);
    }
}

TEST_CASE("program icon: the macOS .icns holds every size at 1x and 2x", "[app][program_icon]") {
    const QByteArray icns = read_file(icon_folder + QStringLiteral("/Starbench.icns"));
    REQUIRE(icns.size() > 8);
    CHECK(icns.left(4) == QByteArray("icns"));
    CHECK(big32(icns, 4) == static_cast<std::uint32_t>(icns.size()));
    // The type of each entry and the side of its image.
    const std::vector<std::pair<QByteArray, int>> expected{
        {"icp4", 16},   {"icp5", 32}, {"icp6", 64}, {"ic07", 128}, {"ic08", 256}, {"ic09", 512},
        {"ic10", 1024}, {"ic11", 32}, {"ic12", 64}, {"ic13", 256}, {"ic14", 512}};
    std::set<QByteArray> seen;
    qsizetype at = 8;
    while (at + 8 <= icns.size()) {
        const QByteArray type = icns.mid(at, 4);
        const auto length = static_cast<qsizetype>(big32(icns, at + 4));
        REQUIRE(length > 8);
        REQUIRE(at + length <= icns.size());
        const QImage image = QImage::fromData(icns.mid(at + 8, length - 8), "PNG");
        CAPTURE(type.toStdString());
        for (const auto& [kind, side] : expected) {
            if (kind == type) {
                CHECK(image.size() == QSize(side, side));
                seen.insert(type);
            }
        }
        at += length;
    }
    CHECK(at == icns.size());
    CHECK(seen.size() == expected.size());
}
