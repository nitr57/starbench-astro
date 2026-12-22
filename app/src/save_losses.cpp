// SPDX-License-Identifier: GPL-3.0-or-later

#include "save_losses.h"

#include "file_io.h"
#include "image_session.h"

#include <starbench/preprocessing_journal.h>

#include <QCoreApplication>
#include <QFileInfo>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::SaveLosses)
};

/// "a", "a and b", "a, b and c".
QString joined(QStringList parts) {
    if (parts.size() < 2) {
        return parts.join(QString());
    }
    const QString last = parts.takeLast();
    return Texts::tr("%1 and %2").arg(parts.join(QStringLiteral(", ")), last);
}

QString format_list(const std::vector<FileFormat>& formats) {
    QStringList names;
    for (const FileFormat format : formats) {
        names << to_qstring(format_name(format));
    }
    return names.join(QStringLiteral(", "));
}

/// The first names of the keywords and how many more there are: "GAIN, OFFSET, ...".
QString shown_names(const std::vector<std::string>& names) {
    constexpr std::size_t most = 3;
    constexpr int longest = 30;
    QStringList shown;
    for (std::size_t i = 0; i < std::min(most, names.size()); ++i) {
        const QString name = to_qstring(names[i]).simplified();
        shown << (name.size() > longest ? name.left(longest) + QStringLiteral("...") : name);
    }
    if (names.size() > most) {
        shown << QStringLiteral("...");
    }
    return shown.join(QStringLiteral(", "));
}

bool names_keywords(LostPart part) { return part >= LostPart::cut_values; }

} // namespace

QStringList format_loss_texts(FileFormat format, std::span<const FormatLoss> losses) {
    const QString name = to_qstring(format_name(format));
    QStringList texts;
    // The parts that are left out whole: one sentence for those the same formats hold.
    std::vector<std::pair<std::vector<FileFormat>, QStringList>> groups;
    const auto whole = [&groups](const FormatLoss& loss, const QString& text) {
        const auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& candidate) {
            return candidate.first == loss.kept_by;
        });
        if (group != groups.end()) {
            group->second << text;
        } else {
            groups.push_back({loss.kept_by, {text}});
        }
    };
    const auto cut = [&texts](const FormatLoss& loss, const QString& text) {
        texts << (loss.kept_by.empty() ? text
                                       : text + QLatin1Char(' ') +
                                             Texts::tr("Formats that keep it whole: %1.")
                                                 .arg(format_list(loss.kept_by)));
    };
    for (const FormatLoss& loss : losses) {
        const int count = static_cast<int>(loss.count);
        const QString names = shown_names(loss.names);
        switch (loss.part) {
        case LostPart::keywords:
            whole(loss, Texts::tr("%n header keyword(s)", nullptr, count));
            break;
        case LostPart::solution:
            whole(loss, Texts::tr("the astrometric solution"));
            break;
        case LostPart::weights:
            whole(loss, Texts::tr("the image weights"));
            break;
        case LostPart::display_function:
            whole(loss, Texts::tr("the display function"));
            break;
        case LostPart::icc_profile:
            whole(loss, Texts::tr("the ICC profile"));
            break;
        case LostPart::cut_values:
            cut(loss, Texts::tr("%1 has no room for the whole text of %n header keyword(s), which "
                                "is cut: %2.",
                                nullptr, count)
                          .arg(name, names));
            break;
        case LostPart::cut_comments:
            cut(loss, Texts::tr("%1 has no room for the whole comment of %n header keyword(s), "
                                "which is cut: %2.",
                                nullptr, count)
                          .arg(name, names));
            break;
        case LostPart::invalid_names:
            texts << Texts::tr("%n header keyword(s) not written: %1. A name has at most 8 "
                               "characters, only the letters A to Z, digits, - and _. Rename a "
                               "keyword to keep it.",
                               nullptr, count)
                         .arg(names);
            break;
        case LostPart::numbers:
            texts << Texts::tr("%n header keyword(s) written without a value: %1. A header holds "
                               "no infinite or undefined numbers.",
                               nullptr, count)
                         .arg(names);
            break;
        case LostPart::characters:
            texts << Texts::tr("Characters other than plain ASCII are written as '?' in %n header "
                               "keyword(s): %1. A header holds no others.",
                               nullptr, count)
                         .arg(names);
            break;
        }
    }
    QStringList first;
    for (const auto& [formats, parts] : groups) {
        QString text = Texts::tr("%1 does not hold %2.").arg(name, joined(parts));
        if (!formats.empty()) {
            text += QLatin1Char(' ') + Texts::tr("Formats that do: %1.").arg(format_list(formats));
        }
        first << text;
    }
    return first + texts;
}

bool same_losses(std::span<const FormatLoss> a, std::span<const FormatLoss> b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const FormatLoss& one, const FormatLoss& other) {
                          return one.part == other.part &&
                                 (!names_keywords(one.part) || one.names == other.names);
                      });
}

QString replaced_contents_text(std::span<const LeftOut> held) {
    QStringList parts;
    for (const LeftOut& part : held) {
        const int count = static_cast<int>(part.count);
        switch (part.kind) {
        case LeftOutKind::images:
            parts << Texts::tr("%n further image(s)", nullptr, count);
            break;
        case LeftOutKind::tables:
            parts << Texts::tr("%n table(s)", nullptr, count);
            break;
        case LeftOutKind::extensions:
            parts << Texts::tr("%n other extension(s)", nullptr, count);
            break;
        case LeftOutKind::primary_keywords:
            parts << Texts::tr("%n keyword(s) of the primary header", nullptr, count);
            break;
        case LeftOutKind::solution:
            parts << Texts::tr("an astrometric solution that cannot be read");
            break;
        case LeftOutKind::layers:
            parts << Texts::tr("the layers of a Starbench project");
            break;
        case LeftOutKind::previews:
            parts << Texts::tr("%n preview(s)", nullptr, count);
            break;
        case LeftOutKind::channels:
            parts << Texts::tr("%n extra channel(s)", nullptr, count);
            break;
        case LeftOutKind::properties:
            parts << Texts::tr("%n XISF property value(s)", nullptr, count);
            break;
        case LeftOutKind::id:
            parts << Texts::tr("the id of the image");
            break;
        case LeftOutKind::resolution:
            parts << Texts::tr("the resolution");
            break;
        case LeftOutKind::orientation:
            parts << Texts::tr("the orientation");
            break;
        case LeftOutKind::bounds:
            parts << Texts::tr("the bounds of the samples");
            break;
        }
    }
    return parts.isEmpty()
               ? QString()
               : Texts::tr("The replaced file also held %1, which is lost.").arg(joined(parts));
}

QString replacing_text(const ImageSession& session, const QString& file_path, bool look_inside) {
    const QFileInfo chosen(file_path);
    if (!chosen.exists()) {
        return {};
    }
    const QString file = chosen.fileName();
    QStringList texts;
    if (session.is_own_file(file_path)) {
        const UnreadParts& unread = session.file_unread();
        if (session.file_contents() == FileContents::unread_project) {
            texts << Texts::tr("%1 is a Starbench project that was opened as a flat picture. "
                               "Saving here replaces its layers with this image.")
                         .arg(file);
        } else {
            if (unread.newer_format) {
                texts << Texts::tr("%1 was written by a newer Starbench. Saving here loses what "
                                   "this one does not know of it.")
                             .arg(file);
            }
            if (!unread.left_out.empty()) {
                texts << Texts::tr("%1 has snapshots or variants that this Starbench could not "
                                   "read: %2. Saving here removes them from the file.")
                             .arg(file, left_out_names(unread));
            }
        }
    }
    if (look_inside) {
        std::size_t images = 0;
        std::size_t tables = 0;
        bool layers = false;
        for (const LeftOut& part : held_beside_image(to_path(file_path))) {
            images += part.kind == LeftOutKind::images ? part.count : 0;
            tables += part.kind == LeftOutKind::tables ? part.count : 0;
            layers = layers || part.kind == LeftOutKind::layers;
        }
        // The layers of the image's own project are in the program, unless another file took its
        // place, or are named above. A mere change of its permissions makes no other file.
        const auto same_file = [&] {
            const auto now = file_identity(to_path(file_path));
            return now && session.saved_identity() &&
                   preprocessing::same_frame_revision(*now, *session.saved_identity());
        };
        const bool own_project =
            session.is_own_file(file_path) &&
            (session.file_contents() == FileContents::unread_project ||
             (session.file_contents() == FileContents::project && same_file()));
        if (layers && !own_project) {
            texts
                << Texts::tr("%1 is a Starbench project. Saving here loses its layers.").arg(file);
        }
        if (images > 0) {
            texts << Texts::tr("%1 holds %n images. Saving here replaces all of them with this "
                               "one image.",
                               nullptr, static_cast<int>(images + 1))
                         .arg(file);
        }
        if (tables > 0) {
            texts << Texts::tr("%1 holds %n table(s) beside its image. Saving here removes them.",
                               nullptr, static_cast<int>(tables))
                         .arg(file);
        }
    }
    return texts.join(QLatin1Char(' '));
}

} // namespace starbench::app
