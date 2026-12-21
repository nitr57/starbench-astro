// SPDX-License-Identifier: GPL-3.0-or-later

#include "whats_new.h"

#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <array>

namespace starbench::app {

namespace {

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::WhatsNew)
};

/// The names of groups that "Keep a Changelog" uses.
constexpr std::array<const char*, 6> group_names{"Added",   "Changed", "Deprecated",
                                                 "Removed", "Fixed",   "Security"};

} // namespace

Changelog parse_changelog(const QString& text) {
    static const QRegularExpression version_heading(
        QStringLiteral("^## \\[(\\d+\\.\\d+\\.\\d+)\\] - (\\d{4}-\\d{2}-\\d{2})$"));
    Changelog changelog;
    const QStringList lines = text.split(QLatin1Char('\n'));
    const auto fail = [&changelog](qsizetype index, const QString& why) {
        changelog.problem = Texts::tr("line %1: %2").arg(index + 1).arg(why);
        return changelog;
    };
    for (qsizetype i = 0; i < lines.size(); ++i) {
        QString line = lines[i];
        if (line.endsWith(QLatin1Char('\r'))) {
            line.chop(1);
        }
        if (line.trimmed().isEmpty()) {
            continue;
        }
        if (line == QStringLiteral("## [Unreleased]")) {
            if (!changelog.sections.empty()) {
                return fail(i, Texts::tr("the unreleased changes come first, once"));
            }
            changelog.sections.push_back({QString(), QString(), {}, true});
            continue;
        }
        if (line.startsWith(QStringLiteral("## "))) {
            const QRegularExpressionMatch match = version_heading.match(line);
            if (!match.hasMatch()) {
                return fail(i, Texts::tr("a version is headed \"## [1.2.3] - 2026-12-31\", the "
                                         "changes not yet published \"## [Unreleased]\""));
            }
            changelog.sections.push_back({match.captured(1), match.captured(2), {}, false});
            continue;
        }
        if (changelog.sections.empty()) {
            // The title and the lines about the file.
            continue;
        }
        ChangelogSection& section = changelog.sections.back();
        if (line.startsWith(QStringLiteral("### "))) {
            const QString title = line.mid(4).trimmed();
            if (std::none_of(group_names.begin(), group_names.end(),
                             [&title](const char* name) { return title == QLatin1String(name); })) {
                return fail(i, Texts::tr("\"%1\" is not a group of Keep a Changelog").arg(title));
            }
            section.groups.push_back({title, {}});
        } else if (line.startsWith(QStringLiteral("- "))) {
            if (section.groups.empty()) {
                return fail(i, Texts::tr("an entry stands outside a group"));
            }
            section.groups.back().entries.push_back(line.mid(2).trimmed());
        } else if (line.startsWith(QStringLiteral("  ")) && !section.groups.empty() &&
                   !section.groups.back().entries.empty()) {
            section.groups.back().entries.back() += QLatin1Char(' ') + line.trimmed();
        } else {
            return fail(i, Texts::tr("neither a heading, an entry nor its continuation"));
        }
    }
    return changelog;
}

QString program_changelog_text() {
    QFile file(QStringLiteral(":/changelog/CHANGELOG.md"));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

QString changelog_html(const Changelog& changelog, const QString& running_version) {
    if (changelog.sections.empty()) {
        return QStringLiteral("<p>") +
               Texts::tr("This build carries no list of changes.").toHtmlEscaped() +
               QStringLiteral("</p>");
    }
    // The changes of this build not yet published, then the running version, then the others.
    std::vector<const ChangelogSection*> order;
    for (const ChangelogSection& section : changelog.sections) {
        if (section.unreleased) {
            order.insert(order.begin(), &section);
        } else if (section.version == running_version) {
            const bool after_unreleased = !order.empty() && order.front()->unreleased;
            order.insert(order.begin() + (after_unreleased ? 1 : 0), &section);
        } else {
            order.push_back(&section);
        }
    }
    QString html;
    for (const ChangelogSection* section : order) {
        QString heading = section->version;
        if (section->unreleased) {
            heading = Texts::tr("In this build, not yet in a published version");
        } else if (!section->date.isEmpty()) {
            heading = Texts::tr("%1, %2").arg(heading, section->date);
        }
        if (!section->unreleased && section->version == running_version) {
            heading = Texts::tr("%1 (this version)").arg(heading);
        }
        html += QStringLiteral("<h2>") + heading.toHtmlEscaped() + QStringLiteral("</h2>");
        for (const ChangelogGroup& group : section->groups) {
            html +=
                QStringLiteral("<h3>") + group.title.toHtmlEscaped() + QStringLiteral("</h3><ul>");
            for (const QString& entry : group.entries) {
                html += QStringLiteral("<li>") + entry.toHtmlEscaped() + QStringLiteral("</li>");
            }
            html += QStringLiteral("</ul>");
        }
    }
    return html;
}

} // namespace starbench::app
