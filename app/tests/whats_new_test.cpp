// SPDX-License-Identifier: GPL-3.0-or-later

// What's New (whats_new.h): the changelog the program carries is in the form of Keep a Changelog;
// an Unreleased section, if there is one, is first and has entries; the first published section
// is the program's version, so that publishing fails the suite unless it renames Unreleased to
// the new version and raises the version in CMakeLists.txt together; every section has entries
// and every line fits 100 characters; the parser refuses what is not in that form; Help › What's
// New shows the unreleased changes first, under a heading of their own, then the running
// version's section marked, without links.

#include "about_dialog.h"
#include "app_test_support.h"
#include "file_io.h"
#include "main_window.h"
#include "whats_new.h"

#include <starbench/version.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QMenu>
#include <QPointer>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextFragment>
#include <QThreadPool>
#include <QVersionNumber>

using namespace starbench::app;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

TEST_CASE("changelog: in its form, this version the first published one, entries everywhere",
          "[app][whats_new]") {
    const QString text = program_changelog_text();
    REQUIRE_FALSE(text.isEmpty());
    const Changelog changelog = parse_changelog(text);
    INFO(changelog.problem.toStdString());
    REQUIRE(changelog.problem.isEmpty());
    REQUIRE_FALSE(changelog.sections.empty());
    // The changes not yet published, if any, come first (the parser refuses them elsewhere).
    const bool unreleased = changelog.sections.front().unreleased;
    REQUIRE(changelog.sections.size() > (unreleased ? 1U : 0U));
    const ChangelogSection& published = changelog.sections[unreleased ? 1 : 0];
    // Publishing renames Unreleased to the new version and raises the version in CMakeLists.txt
    // in one go; either alone fails here.
    CHECK(published.version == to_qstring(starbench::version()));

    QVersionNumber before;
    for (const ChangelogSection& section : changelog.sections) {
        INFO((section.unreleased ? std::string("Unreleased") : section.version.toStdString()));
        if (!section.unreleased) {
            // The newest first, each version once, each with its date.
            const QVersionNumber number = QVersionNumber::fromString(section.version);
            if (!before.isNull()) {
                CHECK(number < before);
            }
            before = number;
            CHECK_FALSE(section.date.isEmpty());
        } else {
            CHECK(&section == &changelog.sections.front());
        }
        std::size_t entries = 0;
        for (const ChangelogGroup& group : section.groups) {
            INFO(group.title.toStdString());
            CHECK_FALSE(group.entries.empty());
            entries += group.entries.size();
            for (const QString& entry : group.entries) {
                CHECK_FALSE(entry.isEmpty());
            }
        }
        CHECK(entries > 0);
    }

    // Plain lines of at most 100 characters, as the rest of the repository.
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i < lines.size(); ++i) {
        INFO("line " << i + 1);
        CHECK(lines[i].size() <= 100);
        CHECK_FALSE(lines[i].contains(QStringLiteral("](")));
    }
}

TEST_CASE("changelog: the parser refuses what is not in the form", "[app][whats_new]") {
    const Changelog good = parse_changelog(
        QStringLiteral("# Changelog\n\nAbout it.\n\n## [Unreleased]\n\n### Added\n\n- One thing,\n"
                       "  in two lines.\n- Another.\n\n### Fixed\n- A third.\n\n"
                       "## [1.2.2] - 2026-01-02\r\n### Changed\r\n- Old.\r\n"));
    REQUIRE(good.problem.isEmpty());
    REQUIRE(good.sections.size() == 2);
    CHECK(good.sections[0].unreleased);
    CHECK(good.sections[0].version.isEmpty());
    CHECK(good.sections[0].date.isEmpty());
    CHECK_FALSE(good.sections[1].unreleased);
    CHECK(good.sections[1].version == QStringLiteral("1.2.2"));
    REQUIRE(good.sections[0].groups.size() == 2);
    CHECK(good.sections[0].groups[0].title == QStringLiteral("Added"));
    REQUIRE(good.sections[0].groups[0].entries.size() == 2);
    CHECK(good.sections[0].groups[0].entries[0] == QStringLiteral("One thing, in two lines."));
    CHECK(good.sections[1].date == QStringLiteral("2026-01-02"));
    CHECK(good.sections[1].groups[0].entries[0] == QStringLiteral("Old."));

    for (const char* bad :
         {"## 1.2.3 - 2026-01-02\n", "## [1.2.3] - yesterday\n",
          // A published version has its date; the unreleased changes have none.
          "## [1.2.3]\n### Added\n- A.\n", "## [Unreleased] - 2026-01-02\n### Added\n- A.\n",
          // The unreleased changes come first, once.
          "## [1.2.3] - 2026-01-02\n### Added\n- A.\n## [Unreleased]\n### Added\n- B.\n",
          "## [Unreleased]\n### Added\n- A.\n## [Unreleased]\n### Added\n- B.\n",
          "## [1.2.3] - 2026-01-02\n- Loose.\n",
          "## [1.2.3] - 2026-01-02\n### Improved\n- Thing.\n",
          "## [1.2.3] - 2026-01-02\n### Added\nText\n",
          "## [1.2.3] - 2026-01-02\n### Added\n- A.\n[1.2.3]: https://example.org\n"}) {
        INFO(bad);
        CHECK_FALSE(parse_changelog(QString::fromUtf8(bad)).problem.isEmpty());
    }
}

TEST_CASE("what's new: Help › What's New shows the unreleased changes, then this version",
          "[app][whats_new][about]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("whats-new"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();

    QAction* action = nullptr;
    for (QAction* candidate : window.help_menu()->actions()) {
        if (candidate->objectName() == QStringLiteral("whats_new_action")) {
            action = candidate;
        }
    }
    REQUIRE(action != nullptr);
    action->trigger();
    QPointer<AboutDialog> dialog = window.findChild<AboutDialog*>();
    REQUIRE(dialog != nullptr);
    REQUIRE(QTest::qWaitForWindowExposed(dialog));
    CHECK(dialog->page() == AboutDialog::Page::whats_new);

    const QTextDocument& document = *dialog->whats_new().document();
    const QString version = to_qstring(starbench::version());
    const Changelog changelog = parse_changelog(program_changelog_text());
    REQUIRE_FALSE(changelog.sections.empty());
    // The headings of the sections, in the order shown.
    QStringList headings;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() == 2) {
            headings << block.text();
        }
    }
    INFO(headings.join(QLatin1Char('|')).toStdString());
    REQUIRE(headings.size() == static_cast<qsizetype>(changelog.sections.size()));
    CHECK(document.firstBlock().blockFormat().headingLevel() == 2);
    qsizetype running = 0;
    if (changelog.sections.front().unreleased) {
        CHECK(headings[0] == QStringLiteral("In this build, not yet in a published version"));
        running = 1;
    }
    // Then this version's, marked; the earlier versions follow.
    CHECK(headings[running].startsWith(version));
    CHECK(headings[running].endsWith(QStringLiteral("(this version)")));
    const QString text = document.toPlainText();
    for (const ChangelogSection& section : changelog.sections) {
        CHECK(text.contains(section.version));
    }
    CHECK(text.count(QStringLiteral("this version")) == 1);
    CHECK(text.contains(QStringLiteral("Added")));
    // No links.
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            CHECK_FALSE(it.fragment().charFormat().isAnchor());
        }
    }
    dialog->reject();
    REQUIRE(wait_until([&] { return dialog.isNull(); }));
}

TEST_CASE("what's new: the order of the sections for any running version", "[app][whats_new]") {
    const Changelog changelog =
        parse_changelog(QStringLiteral("## [Unreleased]\n### Fixed\n- Coming.\n"
                                       "## [2.0.0] - 2027-01-01\n### Added\n- New.\n"
                                       "## [1.0.0] - 2026-01-01\n### Added\n- Old.\n"));
    REQUIRE(changelog.problem.isEmpty());
    const auto headings = [&changelog](const QString& running) {
        QTextDocument document;
        document.setHtml(changelog_html(changelog, running));
        QStringList result;
        for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
            if (block.blockFormat().headingLevel() == 2) {
                result << block.text();
            }
        }
        return result;
    };
    const QString unreleased = QStringLiteral("In this build, not yet in a published version");
    CHECK(headings(QStringLiteral("2.0.0")) ==
          QStringList{unreleased, QStringLiteral("2.0.0, 2027-01-01 (this version)"),
                      QStringLiteral("1.0.0, 2026-01-01")});
    // An older running version comes right after the unreleased changes.
    CHECK(headings(QStringLiteral("1.0.0")) ==
          QStringList{unreleased, QStringLiteral("1.0.0, 2026-01-01 (this version)"),
                      QStringLiteral("2.0.0, 2027-01-01")});
    // A version without a section marks none.
    CHECK(headings(QStringLiteral("3.0.0")) == QStringList{unreleased,
                                                           QStringLiteral("2.0.0, 2027-01-01"),
                                                           QStringLiteral("1.0.0, 2026-01-01")});
    QTextDocument document;
    document.setHtml(changelog_html(Changelog{}, QStringLiteral("1.0.0")));
    CHECK_FALSE(document.toPlainText().isEmpty());
}
