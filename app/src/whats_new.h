// SPDX-License-Identifier: GPL-3.0-or-later

// What's New: the changelog of the repository (CHANGELOG.md at its top), compiled into the
// program as a resource and shown on a tab of the window of the Help menu (about_dialog.h).
//
// The file follows "Keep a Changelog": a title and a few lines about the file, then the changes
// not yet in a published version under "## [Unreleased]" (if there are any), then one section per
// published version, the newest first, headed "## [<version>] - <date>". A section has groups
// headed "### Added", "### Changed", "### Fixed" (or the format's other names), and in each group
// one entry per item, "- " and plain sentences for users, lines that continue an entry indented by
// two spaces. Every version gets its section: publishing renames "Unreleased" to the new version
// with its date and raises the version in CMakeLists.txt in the same commit, and the tests fail
// when the first published section is not the program's version.

#pragma once

#include <QString>

#include <vector>

namespace starbench::app {

struct ChangelogGroup {
    /// "Added", "Changed", "Fixed" and the like.
    QString title;
    std::vector<QString> entries;
};

struct ChangelogSection {
    /// Empty for the unreleased changes.
    QString version;
    /// "2026-12-10"; empty for the unreleased changes.
    QString date;
    std::vector<ChangelogGroup> groups;
    /// The changes not yet in a published version ("## [Unreleased]").
    bool unreleased = false;
};

struct Changelog {
    /// As in the file: the unreleased changes first, if any, then the newest version first.
    std::vector<ChangelogSection> sections;
    /// Empty if the file is as described at the top; otherwise the first line that is not, with
    /// its number.
    QString problem;
};

/// Reads a changelog in the form described at the top.
[[nodiscard]] Changelog parse_changelog(const QString& text);

/// The text of CHANGELOG.md as the program carries it; empty if the resource is missing.
[[nodiscard]] QString program_changelog_text();

/// The changelog as HTML for the tab: the unreleased changes first, headed as being in this build
/// and not yet in a published version; then the section of the running version, marked as this
/// version; then the others, newest first. Headings and lists, no links.
[[nodiscard]] QString changelog_html(const Changelog& changelog, const QString& running_version);

} // namespace starbench::app
