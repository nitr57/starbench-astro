// SPDX-License-Identifier: GPL-3.0-or-later

#include "command_line.h"

#include <catch2/catch_test_macros.hpp>

using starbench::app::parse_command_line;

TEST_CASE("command line: files, options and mistakes", "[app][command_line]") {
    const auto none = parse_command_line({});
    CHECK_FALSE(none.help);
    CHECK_FALSE(none.version);
    CHECK(none.files.isEmpty());
    CHECK(none.error.isEmpty());

    const auto files = parse_command_line(
        {QStringLiteral("a.fits"), QStringLiteral("--version"), QStringLiteral("b c.xisf")});
    CHECK(files.version);
    CHECK(files.files == QStringList{QStringLiteral("a.fits"), QStringLiteral("b c.xisf")});

    CHECK(parse_command_line({QStringLiteral("-h")}).help);
    CHECK(parse_command_line({QStringLiteral("--help")}).help);
    CHECK_FALSE(none.self_test);
    const auto self_test = parse_command_line({QStringLiteral("--self-test")});
    CHECK(self_test.self_test);
    CHECK(self_test.error.isEmpty());

    const auto unknown = parse_command_line({QStringLiteral("--fast"), QStringLiteral("-x")});
    CHECK(unknown.error == QStringLiteral("unknown option '--fast'"));

    // After "--", everything is a file; "-" alone is a file name too.
    const auto dashes =
        parse_command_line({QStringLiteral("--"), QStringLiteral("--help"), QStringLiteral("-")});
    CHECK_FALSE(dashes.help);
    CHECK(dashes.files == QStringList{QStringLiteral("--help"), QStringLiteral("-")});
}
