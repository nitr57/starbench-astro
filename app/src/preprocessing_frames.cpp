// SPDX-License-Identifier: GPL-3.0-or-later

#include "preprocessing_frames.h"

#include "file_io.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QLocale>
#include <QSet>

#include <algorithm>
#include <array>
#include <exception>
#include <map>

namespace starbench::app::preprocessing {

namespace engine = ::starbench::preprocessing;

namespace {

/// The context of the texts of the preprocessing logic.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(Preprocessing)
};

std::optional<QDate> date_of(const std::optional<engine::CalendarDate>& date) {
    if (!date) {
        return std::nullopt;
    }
    return QDate(date->year, date->month, date->day);
}

std::optional<engine::CalendarDate> date_of(const std::optional<QDate>& date) {
    if (!date || !date->isValid()) {
        return std::nullopt;
    }
    return engine::CalendarDate{date->year(), date->month(), date->day()};
}

engine::Recognised<double> from_header(const std::optional<double>& value) {
    return value ? engine::Recognised<double>{value, engine::ValueSource::header}
                 : engine::Recognised<double>{};
}

engine::Recognised<std::string> from_header(const QString& value) {
    return value.isEmpty()
               ? engine::Recognised<std::string>{}
               : engine::Recognised<std::string>{value.toStdString(), engine::ValueSource::header};
}

QString text_of(const engine::Recognised<std::string>& value) {
    return value ? QString::fromStdString(*value) : QString();
}

} // namespace

engine::FrameKind engine_kind(FrameKind kind) {
    switch (kind) {
    case FrameKind::bias:
        return engine::FrameKind::bias;
    case FrameKind::dark:
        return engine::FrameKind::dark;
    case FrameKind::flat:
        return engine::FrameKind::flat;
    case FrameKind::light:
        break;
    }
    return engine::FrameKind::light;
}

FrameKind kind_of(engine::FrameKind kind) {
    switch (kind) {
    case engine::FrameKind::bias:
        return FrameKind::bias;
    case engine::FrameKind::dark:
        return FrameKind::dark;
    case engine::FrameKind::flat:
        return FrameKind::flat;
    case engine::FrameKind::light:
        break;
    }
    return FrameKind::light;
}

QString kind_identifier(FrameKind kind) {
    return QString::fromLatin1(engine::frame_kind_identifier(engine_kind(kind)));
}

std::optional<FrameKind> kind_from_identifier(const QString& identifier) {
    const auto kind = engine::frame_kind_from_identifier(identifier.toStdString());
    return kind ? std::optional<FrameKind>(kind_of(*kind)) : std::nullopt;
}

std::optional<FrameKind> kind_from_image_type(const QString& image_type) {
    const auto kind = engine::kind_from_image_type(image_type.toStdString());
    return kind ? std::optional<FrameKind>(kind_of(*kind)) : std::nullopt;
}

std::optional<double> exposure_from_file_name(const QString& file_name) {
    return engine::exposure_from_file_name(QFileInfo(file_name).fileName().toStdString());
}

std::optional<QDate> night_of(const ImageMetadata& metadata) {
    return date_of(engine::night_of(metadata));
}

bool FrameHeader::says_master() const {
    return (combined && *combined > 1.0) ||
           image_type.contains(QLatin1String("master"), Qt::CaseInsensitive) ||
           sample_format == SampleFormat::float32 || sample_format == SampleFormat::float64;
}

engine::RecognitionOptions recognition_options() {
    engine::RecognitionOptions options;
    options.kind_from_path = true;
    // Of the XISF properties only the exposure is kept (frame_header).
    options.xisf_properties = true;
    options.path_values = false;
    return options;
}

FrameHeader header_of(const engine::FrameFacts& facts) {
    FrameHeader header;
    header.format = facts.format;
    header.width = facts.width;
    header.height = facts.height;
    header.channels = facts.channels;
    header.sample_format = facts.sample_format;
    header.image_type = QString::fromStdString(facts.image_type);
    header.filter = text_of(facts.filter);
    header.readout_mode = QString::fromStdString(facts.readout_mode);
    header.object = text_of(facts.object);
    header.exposure = facts.exposure.value;
    header.exposure_from_name =
        facts.exposure && facts.exposure.source == engine::ValueSource::file_name;
    header.dark_time = facts.dark_time;
    header.temperature = facts.temperature.value;
    header.gain = facts.gain.value;
    header.offset = facts.offset.value;
    header.x_binning = facts.x_binning.value;
    header.y_binning = facts.y_binning.value;
    header.combined = facts.combined;
    header.night = date_of(facts.night);
    header.cfa_pattern = QString::fromStdString(facts.cfa_pattern);
    header.unknown_cfa_pattern = QString::fromStdString(facts.unknown_cfa_pattern);
    header.image_count = facts.image_count;
    header.includes_bias = facts.includes_bias;
    if (facts.kind) {
        header.recognised_kind = kind_of(*facts.kind);
    }
    header.flat_dark = facts.flat_dark;
    return header;
}

engine::FrameFacts facts_of(const FrameHeader& header) {
    engine::FrameFacts facts;
    facts.format = header.format;
    facts.width = header.width;
    facts.height = header.height;
    facts.channels = header.channels;
    facts.sample_format = header.sample_format;
    facts.image_type = header.image_type.toStdString();
    facts.filter = from_header(header.filter);
    facts.readout_mode = header.readout_mode.toStdString();
    facts.object = from_header(header.object);
    facts.exposure = from_header(header.exposure);
    if (header.exposure && header.exposure_from_name) {
        facts.exposure.source = engine::ValueSource::file_name;
    }
    facts.dark_time = header.dark_time;
    facts.temperature = from_header(header.temperature);
    facts.gain = from_header(header.gain);
    facts.offset = from_header(header.offset);
    facts.x_binning = from_header(header.x_binning);
    facts.y_binning = from_header(header.y_binning);
    facts.combined = header.combined;
    facts.night = date_of(header.night);
    facts.cfa_pattern = header.cfa_pattern.toStdString();
    facts.unknown_cfa_pattern = header.unknown_cfa_pattern.toStdString();
    facts.image_count = header.image_count;
    facts.includes_bias = header.includes_bias;
    if (header.recognised_kind) {
        facts.kind = {engine_kind(*header.recognised_kind), engine::ValueSource::header};
    }
    facts.flat_dark = header.flat_dark;
    return facts;
}

FrameHeader frame_header(const ImageFileInfo& info, const QString& file_name) {
    engine::FrameFacts facts = engine::recognise(
        info, QDir::fromNativeSeparators(file_name).toStdString(), recognition_options());
    // The header is read as before: of the XISF properties only the exposure, which the reader of
    // XISF files gives as EXPTIME where no keyword gives one (masters written by other programs
    // carry only the property).
    const auto without_property = [](auto& value) {
        if (value.source == engine::ValueSource::xisf_property) {
            value = {};
        }
    };
    without_property(facts.filter);
    without_property(facts.object);
    without_property(facts.gain);
    without_property(facts.x_binning);
    without_property(facts.y_binning);
    without_property(facts.temperature);
    return header_of(facts);
}

bool Frame::master() const {
    if (kind == FrameKind::light) {
        return false;
    }
    if (master_choice) {
        return *master_choice;
    }
    return header && header->says_master();
}

Frame read_frame(const QString& path, FrameKind kind) {
    Frame frame;
    frame.path = path;
    frame.kind = kind;
    try {
        frame.header = frame_header(inspect_image_header(to_path(path)), path);
    } catch (const std::exception& error) {
        frame.problem = QString::fromStdString(error.what());
    }
    return frame;
}

bool natural_less(const QString& a, const QString& b) {
    qsizetype i = 0;
    qsizetype j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].isDigit() && b[j].isDigit()) {
            // Runs of digits compare as numbers: without leading zeros, the longer is larger.
            qsizetype end_a = i;
            qsizetype end_b = j;
            while (end_a < a.size() && a[end_a].isDigit()) {
                ++end_a;
            }
            while (end_b < b.size() && b[end_b].isDigit()) {
                ++end_b;
            }
            qsizetype start_a = i;
            qsizetype start_b = j;
            while (start_a + 1 < end_a && a[start_a] == QLatin1Char('0')) {
                ++start_a;
            }
            while (start_b + 1 < end_b && b[start_b] == QLatin1Char('0')) {
                ++start_b;
            }
            const auto run_a = QStringView(a).sliced(start_a, end_a - start_a);
            const auto run_b = QStringView(b).sliced(start_b, end_b - start_b);
            if (run_a.size() != run_b.size()) {
                return run_a.size() < run_b.size();
            }
            if (const int order = run_a.compare(run_b); order != 0) {
                return order < 0;
            }
            i = end_a;
            j = end_b;
            continue;
        }
        if (a[i] != b[j]) {
            return a[i] < b[j];
        }
        ++i;
        ++j;
    }
    if (a.size() - i != b.size() - j) {
        return a.size() - i < b.size() - j;
    }
    return a < b;
}

QStringList image_files(const QStringList& paths) {
    const QStringList& extensions = image_file_extensions();
    QStringList files;
    for (const QString& path : paths) {
        const QFileInfo info(path);
        if (!info.isDir()) {
            files << QDir::cleanPath(info.absoluteFilePath());
            continue;
        }
        QStringList found;
        QDirIterator walk(info.absoluteFilePath(), QDir::Files | QDir::Readable,
                          QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (walk.hasNext()) {
            const QString file = walk.next();
            if (extensions.contains(QFileInfo(file).suffix().toLower())) {
                found << QDir::cleanPath(file);
            }
        }
        std::sort(found.begin(), found.end(), natural_less);
        files << found;
    }
    return files;
}

engine::Frame engine_frame(const Frame& frame, bool facts) {
    engine::Frame converted;
    converted.path = frame.path.toStdString();
    converted.kind_choice = engine_kind(frame.kind);
    converted.master_choice = frame.master_choice;
    if (frame.header && facts) {
        converted.facts = facts_of(*frame.header);
    } else if (frame.header) {
        // Read, but without its facts: a frame of what it says it is.
        converted.facts.emplace();
        converted.facts->sample_format = frame.header->sample_format;
        converted.facts->image_type = frame.header->image_type.toStdString();
        converted.facts->combined = frame.header->combined;
    }
    converted.problem = frame.problem.toStdString();
    return converted;
}

std::vector<engine::Frame> engine_frames(const std::vector<Frame>& frames, bool facts) {
    std::vector<engine::Frame> converted;
    converted.reserve(frames.size());
    for (const Frame& frame : frames) {
        converted.push_back(engine_frame(frame, facts));
    }
    return converted;
}

engine::Group engine_group(const Group& group) {
    engine::Group converted;
    converted.key = group.key.toStdString();
    converted.kind = engine_kind(group.kind);
    converted.master = group.master;
    converted.readable = group.readable;
    converted.frames = group.frames;
    converted.facts = facts_of(group.header);
    converted.temperature = group.temperature;
    converted.lowest_temperature = group.lowest_temperature;
    converted.highest_temperature = group.highest_temperature;
    return converted;
}

std::vector<engine::Group> engine_groups(const std::vector<Group>& groups) {
    std::vector<engine::Group> converted;
    converted.reserve(groups.size());
    for (const Group& group : groups) {
        converted.push_back(engine_group(group));
    }
    return converted;
}

std::vector<Group> group_frames(const std::vector<Frame>& frames) {
    const std::vector<engine::Group> found = engine::group_frames(engine_frames(frames));
    std::vector<Group> groups;
    groups.reserve(found.size());
    for (const engine::Group& each : found) {
        Group group;
        group.key = QString::fromStdString(each.key);
        group.kind = each.kind ? kind_of(*each.kind) : FrameKind::light;
        group.master = each.master;
        group.readable = each.readable;
        group.frames = each.frames;
        if (each.readable) {
            group.header = frames[each.frames.front()].header.value_or(FrameHeader{});
            group.header.exposure = each.facts.exposure.value;
        }
        group.temperature = each.temperature;
        group.lowest_temperature = each.lowest_temperature;
        group.highest_temperature = each.highest_temperature;
        if (!group.readable) {
            group.remarks << Texts::tr("%n file(s) cannot be read", nullptr,
                                       static_cast<int>(group.frames.size()));
        }
        if (each.other_image_type > 0) {
            group.remarks << Texts::tr("%n frame(s) say IMAGETYP '%1'", nullptr,
                                       static_cast<int>(each.other_image_type))
                                 .arg(QString::fromStdString(each.other_image_type_text));
        }
        if (group.lowest_temperature &&
            *group.highest_temperature - *group.lowest_temperature > 1.0) {
            group.remarks << Texts::tr("temperatures from %1 to %2")
                                 .arg(temperature_text(*group.lowest_temperature),
                                      temperature_text(*group.highest_temperature));
        }
        if (each.exposure_from_file_name) {
            group.remarks << Texts::tr("exposure read from the file name");
        }
        groups.push_back(std::move(group));
    }

    // Groups of raw frames that would have the same title get what tells them apart.
    std::map<QString, std::vector<std::size_t>> by_title;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (groups[i].readable && !groups[i].master) {
            by_title[kind_identifier(groups[i].kind) + QLatin1Char('|') +
                     group_title(groups[i], frames)]
                .push_back(i);
        }
    }
    for (const auto& [title, members] : by_title) {
        if (members.size() < 2) {
            continue;
        }
        std::vector<std::array<QString, 6>> parts;
        for (const std::size_t i : members) {
            const FrameHeader& header = groups[i].header;
            const auto value = [](const std::optional<double>& number) {
                return number ? number_text(*number) : QString();
            };
            QString pattern;
            if (groups[i].kind == FrameKind::light) {
                pattern =
                    header.cfa_pattern.isEmpty() ? header.unknown_cfa_pattern : header.cfa_pattern;
                if (pattern.isEmpty()) {
                    pattern = Texts::tr("no colour filters");
                }
            }
            parts.push_back(
                {binning_text(header),
                 header.gain ? Texts::tr("gain %1").arg(value(header.gain)) : QString(),
                 header.offset ? Texts::tr("offset %1").arg(value(header.offset)) : QString(),
                 header.readout_mode, size_text(header), pattern});
        }
        for (std::size_t m = 0; m < members.size(); ++m) {
            QStringList distinction;
            for (std::size_t p = 0; p < parts[m].size(); ++p) {
                const bool differs =
                    std::any_of(parts.begin(), parts.end(),
                                [&](const auto& other) { return other[p] != parts[m][p]; });
                if (differs && !parts[m][p].isEmpty()) {
                    distinction << parts[m][p];
                }
            }
            groups[members[m]].distinction = distinction.join(QStringLiteral(" · "));
        }
    }
    return groups;
}

QString kind_name(FrameKind kind) {
    switch (kind) {
    case FrameKind::bias:
        return Texts::tr("Bias");
    case FrameKind::dark:
        return Texts::tr("Darks");
    case FrameKind::flat:
        return Texts::tr("Flats");
    case FrameKind::light:
        break;
    }
    return Texts::tr("Lights");
}

QString number_text(double value) { return QLocale::c().toString(value, 'g', 6); }

QString exposure_text(double seconds) { return Texts::tr("%1 s").arg(number_text(seconds)); }

QString binning_text(const FrameHeader& header) {
    if (!header.x_binning && !header.y_binning) {
        return {};
    }
    const auto part = [](const std::optional<double>& value) {
        return value ? number_text(*value) : QStringLiteral("?");
    };
    return QStringLiteral("%1×%2").arg(part(header.x_binning), part(header.y_binning));
}

QString size_text(const FrameHeader& header) {
    QString text = QStringLiteral("%1 × %2").arg(header.width).arg(header.height);
    if (header.channels > 1) {
        text += Texts::tr(", %n channels", nullptr, static_cast<int>(header.channels));
    }
    return text;
}

QString temperature_text(double degrees) {
    return Texts::tr("%1 °C").arg(QLocale::c().toString(degrees, 'f', 1));
}

QString night_text(const QDate& night) { return night.toString(Qt::ISODate); }

QString group_title(const Group& group, const std::vector<Frame>& frames) {
    if (!group.readable) {
        return Texts::tr("Files that cannot be read");
    }
    if (group.master && !group.frames.empty()) {
        return QFileInfo(frames[group.frames.front()].path).fileName();
    }
    QStringList parts;
    const FrameHeader& header = group.header;
    const bool by_filter = group.kind == FrameKind::flat || group.kind == FrameKind::light;
    if (by_filter) {
        parts << (header.filter.isEmpty() ? Texts::tr("no filter") : header.filter);
    }
    if (group.kind != FrameKind::bias && header.exposure) {
        parts << exposure_text(*header.exposure);
    }
    if (by_filter && header.night) {
        parts << night_text(*header.night);
    }
    if (parts.isEmpty()) {
        parts << Texts::tr("Bias frames");
    }
    if (!group.distinction.isEmpty()) {
        parts << group.distinction;
    }
    return parts.join(QStringLiteral(" · "));
}

} // namespace starbench::app::preprocessing
