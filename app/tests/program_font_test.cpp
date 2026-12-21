// SPDX-License-Identifier: GPL-3.0-or-later

#include "program_font.h"

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QString>

using starbench::app::program_font_family;

TEST_CASE("program font: the font that comes with the program is the application's",
          "[app][font]") {
    // The test program applied it at its start, as the program does.
    CHECK(QApplication::font().family() == program_font_family());
    CHECK(QFontInfo(QApplication::font()).family() == program_font_family());
    for (const char* file :
         {"Inter-Regular.ttf", "Inter-Medium.ttf", "Inter-SemiBold.ttf", "Inter-Bold.ttf"}) {
        CHECK(QFile::exists(QStringLiteral(":/fonts/") + QLatin1String(file)));
    }
    CHECK(QFontDatabase::families().contains(program_font_family()));
}

TEST_CASE("program font: its four weights are told apart", "[app][font]") {
    int last = 0;
    for (const QFont::Weight weight :
         {QFont::Normal, QFont::Medium, QFont::DemiBold, QFont::Bold}) {
        QFont font(program_font_family());
        font.setWeight(weight);
        const QFontInfo info(font);
        CHECK(info.family() == program_font_family());
        CHECK(info.weight() == static_cast<int>(weight));
        CHECK(info.weight() > last);
        last = info.weight();
    }
    // Applying it again changes nothing and still succeeds.
    auto* application = qobject_cast<QApplication*>(QCoreApplication::instance());
    REQUIRE(application != nullptr);
    const QFont before = QApplication::font();
    CHECK(starbench::app::apply_program_font(*application));
    CHECK(QApplication::font() == before);
}
