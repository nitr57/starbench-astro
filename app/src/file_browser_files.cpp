// SPDX-License-Identifier: GPL-3.0-or-later

#include "file_browser_files.h"

#include "command_icons.h"
#include "file_io.h"
#include "process_icon_file.h"

#include <starbench/process.h>
#include <starbench/spectral_curves.h>
#include <starbench/world_coordinates.h>

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QTime>
#include <QTimeZone>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <variant>

namespace starbench::app::browser {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(FileBrowser)
};

/// Folders below the one listed are followed this deep at most.
constexpr int deepest_folder = 32;

const HeaderKeyword* find_keyword(const ImageMetadata& metadata, const char* name) {
    const QLatin1String wanted(name);
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (QString::fromStdString(keyword.name).compare(wanted, Qt::CaseInsensitive) == 0) {
            return &keyword;
        }
    }
    return nullptr;
}

QString keyword_text(const ImageMetadata& metadata, const char* name) {
    const HeaderKeyword* keyword = find_keyword(metadata, name);
    if (keyword == nullptr) {
        return {};
    }
    if (const auto* text = std::get_if<std::string>(&keyword->value)) {
        return to_qstring(*text).trimmed();
    }
    if (const auto* integer = std::get_if<std::int64_t>(&keyword->value)) {
        return QString::number(*integer);
    }
    if (const auto* real = std::get_if<double>(&keyword->value)) {
        return preprocessing::number_text(*real);
    }
    return {};
}

std::optional<double> keyword_number(const ImageMetadata& metadata, const char* name) {
    const HeaderKeyword* keyword = find_keyword(metadata, name);
    if (keyword == nullptr) {
        return std::nullopt;
    }
    std::optional<double> value;
    if (const auto* integer = std::get_if<std::int64_t>(&keyword->value)) {
        value = static_cast<double>(*integer);
    } else if (const auto* real = std::get_if<double>(&keyword->value)) {
        value = *real;
    } else if (const auto* text = std::get_if<std::string>(&keyword->value)) {
        bool ok = false;
        const double parsed = QLocale::c().toDouble(to_qstring(*text).trimmed(), &ok);
        if (ok) {
            value = parsed;
        }
    }
    if (value && std::isfinite(*value)) {
        return value;
    }
    return std::nullopt;
}

/// A date and time as FITS writes it, "2026-09-14T21:03:11.123", without the fraction.
std::optional<QDateTime> moment(const QString& text) {
    const QDate date = QDate::fromString(text.left(10), Qt::ISODate);
    if (!date.isValid()) {
        return std::nullopt;
    }
    QTime time(12, 0);
    if (text.size() >= 19) {
        time = QTime::fromString(text.mid(11, 8), QStringLiteral("HH:mm:ss"));
        if (!time.isValid()) {
            return std::nullopt;
        }
    }
    // The offset 0 (QTimeZone::UTC is newer than the Qt the program needs).
    return QDateTime(date, time, QTimeZone(0));
}

QString local_time_of(const ImageMetadata& metadata) {
    if (const auto local = moment(keyword_text(metadata, "DATE-LOC"))) {
        return local->toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    }
    const auto utc = moment(keyword_text(metadata, "DATE-OBS"));
    if (!utc) {
        return {};
    }
    std::optional<double> longitude = keyword_number(metadata, "SITELONG");
    if (!longitude) {
        longitude = keyword_number(metadata, "OBSGEO-L");
    }
    if (!longitude) {
        longitude = keyword_number(metadata, "LONG-OBS");
    }
    const double shift = longitude && std::abs(*longitude) <= 180.0 ? *longitude * 240.0 : 0.0;
    return utc->addSecs(static_cast<qint64>(std::lround(shift)))
        .toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString singular_kind(preprocessing::FrameKind kind) {
    switch (kind) {
    case preprocessing::FrameKind::bias:
        return Texts::tr("Bias");
    case preprocessing::FrameKind::dark:
        return Texts::tr("Dark");
    case preprocessing::FrameKind::flat:
        return Texts::tr("Flat");
    case preprocessing::FrameKind::light:
        break;
    }
    return Texts::tr("Light");
}

QString master_kind(preprocessing::FrameKind kind) {
    switch (kind) {
    case preprocessing::FrameKind::bias:
        return Texts::tr("Master Bias");
    case preprocessing::FrameKind::dark:
        return Texts::tr("Master Dark");
    case preprocessing::FrameKind::flat:
        return Texts::tr("Master Flat");
    case preprocessing::FrameKind::light:
        break;
    }
    return Texts::tr("Master Light");
}

bool image_file(const QFileInfo& info) {
    return format_from_extension(to_path(info.fileName())).has_value();
}

/// An application bundle, which the browser lists as a file: a program on macOS.
bool application_bundle(const QFileInfo& info) {
    return info.isBundle() &&
           info.suffix().compare(QStringLiteral("app"), Qt::CaseInsensitive) == 0;
}

/// Whether the system can run the file: by its permission (links followed), by its extension on
/// Windows.
bool runnable(const QFileInfo& info) {
    if (application_bundle(info)) {
        return true;
    }
    if (!info.isFile()) {
        return false;
    }
#ifdef Q_OS_WIN
    static const QStringList extensions{QStringLiteral("exe"), QStringLiteral("com"),
                                        QStringLiteral("bat"), QStringLiteral("cmd")};
    return extensions.contains(info.suffix(), Qt::CaseInsensitive);
#else
    return info.isExecutable();
#endif
}

/// The exposure as a key in which exposures within 1 % fall together.
QString exposure_key(const std::optional<double>& exposure) {
    if (!exposure) {
        return {};
    }
    if (*exposure <= 0.0) {
        return QStringLiteral("0");
    }
    return QString::number(std::lround(std::log(*exposure) / std::log(1.01)));
}

template <typename Value>
std::optional<Value> most_common(const std::vector<Value>& values, std::size_t* count) {
    std::map<Value, std::size_t> counts;
    for (const Value& value : values) {
        ++counts[value];
    }
    std::optional<Value> best;
    *count = 0;
    for (const auto& [value, n] : counts) {
        if (n > *count) {
            best = value;
            *count = n;
        }
    }
    return best;
}

QString temperature_range(double low, double high) {
    if (high - low <= 1.0) {
        return preprocessing::temperature_text((low + high) / 2.0);
    }
    return Texts::tr("%1 to %2 °C")
        .arg(QLocale::c().toString(low, 'f', 1), QLocale::c().toString(high, 'f', 1));
}

QString number_range(const char* singular, double low, double high) {
    if (low == high) {
        return QStringLiteral("%1 %2").arg(QLatin1String(singular),
                                           preprocessing::number_text(low));
    }
    return Texts::tr("%1 %2 to %3")
        .arg(QLatin1String(singular), preprocessing::number_text(low),
             preprocessing::number_text(high));
}

} // namespace

QString written_text(std::string_view written) {
    const QString text = to_qstring(written).trimmed();
    if (text.size() < 19) {
        return text;
    }
    // Qt resolves an offset-free time in the local zone, which can move the clock
    // through a daylight-saving gap. Mark FITS times as UTC before parsing.
    static const QRegularExpression offset(QStringLiteral("(?:[Zz]|[+-]\\d{2}(?::?\\d{2})?)$"));
    const QString iso = offset.match(text.mid(19)).hasMatch() ? text : text + QLatin1Char('Z');
    const QDateTime time = QDateTime::fromString(iso, Qt::ISODateWithMs);
    if (!time.isValid()) {
        return text;
    }
    return time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

FileHeader file_header(const ImageFileInfo& info, const QString& file_name) {
    FileHeader header;
    header.frame = preprocessing::frame_header(info, file_name);
    const ImageMetadata& metadata = info.metadata;
    header.local_time = local_time_of(metadata);
    header.camera = keyword_text(metadata, "INSTRUME");
    header.telescope = keyword_text(metadata, "TELESCOP");
    header.focal_length = keyword_number(metadata, "FOCALLEN");
    header.pixel_size = keyword_number(metadata, "XPIXSZ");
    header.bayer_pattern = keyword_text(metadata, "BAYERPAT");
    if (header.bayer_pattern.isEmpty()) {
        header.bayer_pattern = to_qstring(info.cfa_pattern);
    }
    header.solved = read_world_coordinates(metadata).solution.has_value();
    header.image_count = info.image_count;
    header.project = info.project;
    header.written = written_text(info.written);
    return header;
}

FileHeader read_file_header(const QString& path) {
    return file_header(inspect_image_header(to_path(path)), path);
}

Listing list_folder(const QString& folder, bool subfolders, bool hidden,
                    const std::atomic<bool>& stop, bool every_file) {
    Listing listing;
    const QFileInfo root(folder);
    listing.folder = QDir::cleanPath(root.absoluteFilePath());
    listing.subfolders = subfolders;
    if (!root.exists()) {
        listing.problem = Texts::tr("It does not exist.");
        return listing;
    }
    if (!root.isDir()) {
        listing.problem = Texts::tr("It is not a folder.");
        return listing;
    }
    if (!root.isReadable() || !root.isExecutable()) {
        listing.problem = Texts::tr("Permission denied.");
        return listing;
    }
    QDir::Filters filters = QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::System;
    if (hidden) {
        filters |= QDir::Hidden;
    }
    const QDir base(listing.folder);
    std::vector<FileEntry> folders;
    std::vector<FileEntry> files;
    QSet<QString> seen;
    // The folders still to list, with their depth below the one listed.
    std::vector<std::pair<QString, int>> pending{{listing.folder, 0}};
    while (!pending.empty() && !stop.load()) {
        const auto [path, depth] = pending.back();
        pending.pop_back();
        const QString canonical = QFileInfo(path).canonicalFilePath();
        if (!canonical.isEmpty() && seen.contains(canonical)) {
            continue;
        }
        seen.insert(canonical);
        const QFileInfoList infos = QDir(path).entryInfoList(filters, QDir::NoSort);
        for (const QFileInfo& info : infos) {
            if (stop.load()) {
                break;
            }
            FileEntry entry;
            entry.path = QDir::cleanPath(info.absoluteFilePath());
            entry.name = subfolders ? base.relativeFilePath(entry.path) : info.fileName();
            entry.modified = info.lastModified().toMSecsSinceEpoch();
            if (info.isDir() && !application_bundle(info)) {
                if (subfolders) {
                    if (depth + 1 <= deepest_folder) {
                        pending.emplace_back(entry.path, depth + 1);
                    }
                } else {
                    entry.folder = true;
                    folders.push_back(std::move(entry));
                }
                continue;
            }
            entry.size = info.size();
            entry.program = runnable(info);
            if (info.isSymLink() && !info.exists()) {
                entry.problem = Texts::tr("The link leads to %1, which is not there.")
                                    .arg(shown_path(info.symLinkTarget()));
            }
            if (!image_file(info)) {
                ++listing.other_files;
                if (!every_file) {
                    continue;
                }
                entry.image = false;
            }
            files.push_back(std::move(entry));
        }
    }
    const auto by_name = [](const FileEntry& a, const FileEntry& b) {
        return preprocessing::natural_less(a.name, b.name);
    };
    std::sort(folders.begin(), folders.end(), by_name);
    std::sort(files.begin(), files.end(), by_name);
    listing.entries = std::move(folders);
    listing.entries.insert(listing.entries.end(), std::make_move_iterator(files.begin()),
                           std::make_move_iterator(files.end()));
    return listing;
}

const HeaderCache::Kept* HeaderCache::find(const QString& path, std::int64_t size,
                                           std::int64_t modified) const {
    const auto found = kept_.find(path);
    if (found == kept_.end() || found->second.size != size || found->second.modified != modified) {
        return nullptr;
    }
    return &found->second.kept;
}

void HeaderCache::keep(const QString& path, std::int64_t size, std::int64_t modified, Kept kept) {
    kept_[path] = Entry{size, modified, std::move(kept)};
}

QString type_text(const FileHeader& header) {
    const auto kind = preprocessing::kind_from_image_type(header.frame.image_type);
    if (!kind) {
        return header.frame.image_type;
    }
    if (*kind != preprocessing::FrameKind::light && header.frame.says_master()) {
        return master_kind(*kind);
    }
    if (*kind == preprocessing::FrameKind::light &&
        header.frame.image_type.contains(QLatin1String("master"), Qt::CaseInsensitive)) {
        return master_kind(*kind);
    }
    return singular_kind(*kind);
}

QString gain_offset_text(const FileHeader& header) {
    const auto& frame = header.frame;
    if (!frame.gain && !frame.offset) {
        return {};
    }
    if (!frame.offset) {
        return preprocessing::number_text(*frame.gain);
    }
    if (!frame.gain) {
        return QStringLiteral("/ ") + preprocessing::number_text(*frame.offset);
    }
    return QStringLiteral("%1 / %2").arg(preprocessing::number_text(*frame.gain),
                                         preprocessing::number_text(*frame.offset));
}

QString size_text(const FileHeader& header) {
    return QStringLiteral("%1 %2").arg(preprocessing::size_text(header.frame),
                                       to_qstring(sample_format_name(header.frame.sample_format)));
}

QString sample_format_text(SampleFormat format) {
    switch (format) {
    case SampleFormat::uint8:
        return Texts::tr("8-bit unsigned integers");
    case SampleFormat::int8:
        return Texts::tr("8-bit signed integers");
    case SampleFormat::uint16:
        return Texts::tr("16-bit unsigned integers");
    case SampleFormat::int16:
        return Texts::tr("16-bit signed integers");
    case SampleFormat::uint32:
        return Texts::tr("32-bit unsigned integers");
    case SampleFormat::int32:
        return Texts::tr("32-bit signed integers");
    case SampleFormat::uint64:
        return Texts::tr("64-bit unsigned integers");
    case SampleFormat::int64:
        return Texts::tr("64-bit signed integers");
    case SampleFormat::float32:
        return Texts::tr("32-bit floating point");
    case SampleFormat::float64:
        break;
    }
    return Texts::tr("64-bit floating point");
}

QString duration_text(double seconds) {
    const auto whole = static_cast<long long>(std::llround(seconds));
    if (whole < 60) {
        return Texts::tr("%1 s").arg(preprocessing::number_text(seconds));
    }
    const long long minutes = (whole + 30) / 60;
    if (minutes < 60) {
        return Texts::tr("%1 min").arg(minutes);
    }
    return Texts::tr("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

QString field_value(const FileEntry& entry, Field field) {
    if (!entry.header) {
        return {};
    }
    const FileHeader& header = *entry.header;
    switch (field) {
    case Field::type:
        return type_text(header);
    case Field::filter:
        return header.frame.filter;
    case Field::exposure:
        return header.frame.exposure ? preprocessing::exposure_text(*header.frame.exposure)
                                     : QString();
    case Field::night:
        break;
    }
    return header.frame.night ? preprocessing::night_text(*header.frame.night) : QString();
}

bool Filters::any() const {
    return !name.isEmpty() ||
           std::any_of(std::begin(values), std::end(values),
                       [](const std::optional<QString>& value) { return value.has_value(); });
}

bool passes(const FileEntry& entry, const Filters& filters) {
    if (!filters.name.isEmpty() && !entry.name.contains(filters.name, Qt::CaseInsensitive)) {
        return false;
    }
    if (!entry.folder && filters.kind && !filters.kind->takes(entry)) {
        return false;
    }
    for (int field = 0; field < field_count; ++field) {
        const auto& wanted = filters.values[field];
        if (!wanted) {
            continue;
        }
        if (entry.folder || !entry.header ||
            field_value(entry, static_cast<Field>(field)) != *wanted) {
            return false;
        }
    }
    return true;
}

std::vector<std::pair<QString, int>> field_values(const std::vector<FileEntry>& entries,
                                                  Field field) {
    std::map<QString, int> counts;
    std::map<QString, double> order;
    for (const FileEntry& entry : entries) {
        if (entry.folder || !entry.header) {
            continue;
        }
        const QString value = field_value(entry, field);
        ++counts[value];
        if (field == Field::exposure && entry.header->frame.exposure) {
            order[value] = *entry.header->frame.exposure;
        }
    }
    std::vector<std::pair<QString, int>> values(counts.begin(), counts.end());
    std::sort(values.begin(), values.end(), [&](const auto& a, const auto& b) {
        if (a.first.isEmpty() != b.first.isEmpty()) {
            return b.first.isEmpty();
        }
        if (field == Field::exposure) {
            return order[a.first] < order[b.first];
        }
        return preprocessing::natural_less(a.first, b.first);
    });
    return values;
}

QString group_value(const FileEntry& entry, Grouping grouping) {
    switch (grouping) {
    case Grouping::none:
        return {};
    case Grouping::night:
        return field_value(entry, Field::night);
    case Grouping::filter:
        return field_value(entry, Field::filter);
    case Grouping::exposure:
        return field_value(entry, Field::exposure);
    case Grouping::type:
        return field_value(entry, Field::type);
    case Grouping::object:
        return entry.header ? entry.header->frame.object : QString();
    case Grouping::folder:
        break;
    }
    const qsizetype slash = entry.name.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : entry.name.left(slash);
}

QString group_title(const QString& value, Grouping grouping) {
    if (!value.isEmpty()) {
        return value;
    }
    switch (grouping) {
    case Grouping::night:
        return Texts::tr("No date");
    case Grouping::filter:
        return Texts::tr("No filter");
    case Grouping::exposure:
        return Texts::tr("No exposure");
    case Grouping::type:
        return Texts::tr("No type");
    case Grouping::object:
        return Texts::tr("No object");
    case Grouping::folder:
        return Texts::tr("This folder");
    case Grouping::none:
        break;
    }
    return {};
}

QString files_summary(const std::vector<const FileEntry*>& files, bool with_size) {
    double exposure = 0.0;
    std::map<QString, int> filters;
    std::set<QDate> nights;
    std::optional<double> low_temperature;
    std::optional<double> high_temperature;
    std::optional<std::pair<double, double>> gains;
    std::optional<std::pair<double, double>> offsets;
    std::int64_t bytes = 0;
    bool any_header = false;
    const auto widen = [](std::optional<std::pair<double, double>>& range, double value) {
        if (!range) {
            range = std::pair{value, value};
        } else {
            range->first = std::min(range->first, value);
            range->second = std::max(range->second, value);
        }
    };
    for (const FileEntry* file : files) {
        bytes += file->size;
        if (!file->header) {
            continue;
        }
        any_header = true;
        const auto& frame = file->header->frame;
        exposure += frame.exposure.value_or(0.0);
        ++filters[frame.filter];
        if (frame.night) {
            nights.insert(*frame.night);
        }
        if (frame.temperature) {
            low_temperature =
                std::min(low_temperature.value_or(*frame.temperature), *frame.temperature);
            high_temperature =
                std::max(high_temperature.value_or(*frame.temperature), *frame.temperature);
        }
        if (frame.gain) {
            widen(gains, *frame.gain);
        }
        if (frame.offset) {
            widen(offsets, *frame.offset);
        }
    }
    QStringList parts;
    if (any_header) {
        if (exposure > 0.0) {
            parts << duration_text(exposure);
        }
        QStringList filter_parts;
        for (const auto& [filter, count] : filters) {
            filter_parts << QStringLiteral("%1 %2")
                                .arg(filter.isEmpty() ? Texts::tr("no filter") : filter)
                                .arg(count);
        }
        if (!(filters.size() == 1 && filters.begin()->first.isEmpty())) {
            parts << filter_parts.join(QStringLiteral(", "));
        }
        if (nights.size() == 1) {
            parts << preprocessing::night_text(*nights.begin());
        } else if (nights.size() > 1) {
            parts << Texts::tr("%n night(s)", nullptr, static_cast<int>(nights.size()));
        }
        if (low_temperature) {
            parts << temperature_range(*low_temperature, *high_temperature);
        }
        QStringList settings;
        if (gains) {
            settings << number_range("gain", gains->first, gains->second);
        }
        if (offsets) {
            settings << number_range("offset", offsets->first, offsets->second);
        }
        if (!settings.isEmpty()) {
            parts << settings.join(QStringLiteral(" / "));
        }
    }
    if (with_size && bytes > 0) {
        parts << QLocale::c().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
    }
    return parts.join(QStringLiteral(" · "));
}

void mark_deviations(std::vector<FileEntry>& entries) {
    std::map<QString, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        FileEntry& entry = entries[i];
        entry.deviations = no_deviation;
        entry.deviation_text.clear();
        if (entry.folder || !entry.header) {
            continue;
        }
        const auto& frame = entry.header->frame;
        groups[type_text(*entry.header) + QLatin1Char('|') + frame.filter + QLatin1Char('|') +
               exposure_key(frame.exposure)]
            .push_back(i);
    }
    for (const auto& [key, members] : groups) {
        if (members.size() < 3) {
            continue;
        }
        std::vector<double> temperatures;
        std::vector<double> gains;
        std::vector<double> offsets;
        std::vector<QString> binnings;
        std::vector<QString> sizes;
        for (const std::size_t i : members) {
            const auto& frame = entries[i].header->frame;
            if (frame.temperature) {
                temperatures.push_back(*frame.temperature);
            }
            if (frame.gain) {
                gains.push_back(*frame.gain);
            }
            if (frame.offset) {
                offsets.push_back(*frame.offset);
            }
            binnings.push_back(preprocessing::binning_text(frame));
            sizes.push_back(size_text(*entries[i].header));
        }
        std::optional<double> median;
        if (temperatures.size() >= 3) {
            std::sort(temperatures.begin(), temperatures.end());
            const std::size_t half = temperatures.size() / 2;
            median = temperatures.size() % 2 == 1
                         ? temperatures[half]
                         : (temperatures[half - 1] + temperatures[half]) / 2.0;
        }
        // A value most of the group share; none where no value has the majority.
        const auto majority = [&](const auto& values) {
            std::size_t count = 0;
            auto value = most_common(values, &count);
            return 2 * count > members.size() ? value : decltype(value){};
        };
        const auto common_gain = majority(gains);
        const auto common_offset = majority(offsets);
        const auto common_binning = majority(binnings);
        const auto common_size = majority(sizes);
        const int others = static_cast<int>(members.size()) - 1;
        for (const std::size_t i : members) {
            FileEntry& entry = entries[i];
            const auto& frame = entry.header->frame;
            QStringList sentences;
            if (median && frame.temperature && std::abs(*frame.temperature - *median) > 1.0) {
                entry.deviations |= temperature_deviation;
                const double difference = *frame.temperature - *median;
                sentences << (difference > 0.0
                                  ? Texts::tr("Taken at %1, %2 °C warmer than the median of "
                                              "the %n other(s) of its type, filter and "
                                              "exposure (%3).",
                                              nullptr, others)
                                  : Texts::tr("Taken at %1, %2 °C colder than the median of "
                                              "the %n other(s) of its type, filter and "
                                              "exposure (%3).",
                                              nullptr, others))
                                 .arg(preprocessing::temperature_text(*frame.temperature),
                                      QLocale::c().toString(std::abs(difference), 'f', 1),
                                      preprocessing::temperature_text(*median));
            }
            if (common_gain && frame.gain && *frame.gain != *common_gain) {
                entry.deviations |= gain_deviation;
                sentences << Texts::tr("Gain %1, where most of the others have %2.")
                                 .arg(preprocessing::number_text(*frame.gain),
                                      preprocessing::number_text(*common_gain));
            }
            if (common_offset && frame.offset && *frame.offset != *common_offset) {
                entry.deviations |= offset_deviation;
                sentences << Texts::tr("Offset %1, where most of the others have %2.")
                                 .arg(preprocessing::number_text(*frame.offset),
                                      preprocessing::number_text(*common_offset));
            }
            const QString binning = preprocessing::binning_text(frame);
            if (common_binning && binning != *common_binning) {
                entry.deviations |= binning_deviation;
                sentences << Texts::tr("Binning %1, where most of the others have %2.")
                                 .arg(binning.isEmpty() ? Texts::tr("none") : binning,
                                      common_binning->isEmpty() ? Texts::tr("none")
                                                                : *common_binning);
            }
            const QString size = size_text(*entry.header);
            if (common_size && size != *common_size) {
                entry.deviations |= size_deviation;
                sentences << Texts::tr("Size %1, where most of the others have %2.")
                                 .arg(size, *common_size);
            }
            entry.deviation_text = sentences.join(QLatin1Char(' '));
        }
    }
}

QString shown_path(const QString& path) { return QDir::toNativeSeparators(path); }

namespace {

/// Whether the pattern names the extension of an image format of the engine ("*.fits").
bool image_pattern(const QString& pattern) {
    return pattern.startsWith(QStringLiteral("*.")) && !pattern.contains(QLatin1Char('?')) &&
           pattern.indexOf(QLatin1Char('*'), 1) < 0 &&
           format_from_extension(to_path(QStringLiteral("x") + pattern.mid(1))).has_value();
}

} // namespace

bool FileKind::every_file() const {
    return !programs && (patterns.isEmpty() || patterns.contains(QStringLiteral("*")) ||
                         patterns.contains(QStringLiteral("*.*")));
}

bool FileKind::images_only() const {
    if (programs || every_file()) {
        return false;
    }
    return std::all_of(patterns.begin(), patterns.end(), image_pattern);
}

bool FileKind::holds_images() const {
    return !programs && std::any_of(patterns.begin(), patterns.end(), image_pattern);
}

QString FileKind::filter_text() const {
    if (patterns.isEmpty()) {
        return name;
    }
    return QStringLiteral("%1 (%2)").arg(name, patterns.join(QLatin1Char(' ')));
}

QString FileKind::extension() const {
    for (const QString& pattern : patterns) {
        if (pattern.startsWith(QStringLiteral("*.")) && pattern.size() > 2 &&
            !pattern.mid(2).contains(QLatin1Char('*'))) {
            return pattern.mid(2);
        }
    }
    return {};
}

bool FileKind::takes(const QString& file_name) const {
    if (every_file()) {
        return true;
    }
    // Only the name counts, also for a path below the folder listed; in any letter case, as
    // extensions are written either way.
    return !programs && QDir::match(patterns, QFileInfo(file_name).fileName());
}

bool FileKind::takes(const FileEntry& entry) const {
    return programs ? entry.program : takes(entry.path);
}

std::vector<FileKind> kinds_of_filter(const QString& filter) {
    std::vector<FileKind> kinds;
    static const QRegularExpression entry(QStringLiteral("^(.*)\\(([^()]*)\\)\\s*$"));
    for (const QString& part : filter.split(QStringLiteral(";;"), Qt::SkipEmptyParts)) {
        const QString text = part.trimmed();
        if (text.isEmpty()) {
            continue;
        }
        FileKind kind;
        const QRegularExpressionMatch match = entry.match(text);
        if (match.hasMatch()) {
            kind.name = match.captured(1).trimmed();
            kind.patterns = match.captured(2).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        } else {
            kind.name = text;
            kind.patterns = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        }
        if (kind.name.isEmpty()) {
            kind.name = kind.patterns.join(QLatin1Char(' '));
        }
        kinds.push_back(std::move(kind));
    }
    return kinds;
}

std::vector<FileKind> image_kinds() {
    std::vector<FileKind> kinds;
    FileKind all{Texts::tr("All image files"), {}};
    std::vector<FileKind> formats;
    for (const FileFormat format :
         {FileFormat::fits, FileFormat::xisf, FileFormat::tiff, FileFormat::raw}) {
        if (!format_readable(format)) {
            continue;
        }
        FileKind kind{
            format == FileFormat::raw ? Texts::tr("Camera raw files") : format_text(format), {}};
        for (const std::string_view extension : format_extensions(format)) {
            kind.patterns << QLatin1Char('*') + to_qstring(extension);
        }
        all.patterns << kind.patterns;
        formats.push_back(std::move(kind));
    }
    kinds.push_back(std::move(all));
    kinds.insert(kinds.end(), formats.begin(), formats.end());
    kinds.push_back(FileKind{Texts::tr("All files"), {QStringLiteral("*")}});
    return kinds;
}

std::vector<FileKind> program_kinds() {
    return {FileKind{Texts::tr("Programs"), {}, true},
            FileKind{Texts::tr("All files"), {QStringLiteral("*")}}};
}

std::vector<FileKind> browse_kinds() {
    std::vector<FileKind> kinds = image_kinds();
    FileKind every = std::move(kinds.back());
    kinds.pop_back();
    kinds.push_back({Texts::tr("Process icons"),
                     {QStringLiteral("*.") + QLatin1String(process_icon_extension)}});
    kinds.push_back({Texts::tr("Scripts"), {QStringLiteral("*.py")}});
    kinds.push_back(
        {Texts::tr("Arrangements and registration records"), {QStringLiteral("*.json")}});
    kinds.push_back({Texts::tr("Curves"),
                     {QStringLiteral("*.csv"), QStringLiteral("*.tsv"), QStringLiteral("*.dat"),
                      QStringLiteral("*.txt")}});
    kinds.push_back({Texts::tr("Texts and logs"),
                     {QStringLiteral("*.txt"), QStringLiteral("*.log"), QStringLiteral("*.md")}});
    kinds.push_back(std::move(every));
    return kinds;
}

int browse_kind_index(BrowseKind kind) {
    // All image files and the formats of this build come first.
    const int own = static_cast<int>(image_kinds().size()) - 1;
    switch (kind) {
    case BrowseKind::images:
        return 0;
    case BrowseKind::process_icons:
        return own;
    case BrowseKind::scripts:
        return own + 1;
    case BrowseKind::records:
        return own + 2;
    case BrowseKind::curves:
        return own + 3;
    case BrowseKind::texts:
        return own + 4;
    case BrowseKind::everything:
        break;
    }
    return own + 5;
}

Content content_of(const std::vector<FileKind>& kinds) {
    if (kinds.empty() || std::any_of(kinds.begin(), kinds.end(),
                                     [](const FileKind& kind) { return kind.holds_images(); })) {
        return Content::images;
    }
    return Content::files;
}

namespace {

/// The most describe_file reads of a file.
constexpr qint64 description_bytes = 4 * 1024 * 1024;

/// The label of the process or command of an icon of a file of process icons.
QString icon_label(const QJsonObject& icon) {
    const QByteArray process = icon.value(QStringLiteral("process")).toString().toUtf8();
    const QByteArray command = icon.value(QStringLiteral("command")).toString().toUtf8();
    // The program's own processes only: a lookup among the user's scripts may load them, which
    // is not for a thread of the browser. A script's icon shows its own name.
    const auto processes = all_processes();
    const auto found = std::find_if(processes.begin(), processes.end(), [&](const Process* one) {
        return !process.isEmpty() && one->declaration().identifier == process.toStdString();
    });
    if (found != processes.end()) {
        return to_qstring((*found)->declaration().label);
    }
    if (const IconCommand* command_found =
            command.isEmpty() ? nullptr : find_icon_command(command.toStdString())) {
        return command_found->label();
    }
    return icon.value(QStringLiteral("name")).toString().left(process_icon_max_name_length);
}

QString process_icons_description(const QJsonObject& root) {
    const QJsonArray icons = root.value(QStringLiteral("icons")).toArray();
    QStringList labels;
    for (const QJsonValue& value : icons) {
        const QString label = icon_label(value.toObject());
        if (!label.isEmpty() && !labels.contains(label)) {
            labels << label;
        }
    }
    if (labels.isEmpty()) {
        return Texts::tr("No process icons");
    }
    constexpr qsizetype named = 3;
    if (labels.size() > named) {
        return Texts::tr("%1 and %n more", nullptr, static_cast<int>(labels.size() - named))
            .arg(labels.mid(0, named).join(QStringLiteral(", ")));
    }
    return labels.join(QStringLiteral(", "));
}

} // namespace

bool describable(const QString& path) {
    const QString suffix = QFileInfo(path).suffix();
    return suffix.compare(QStringLiteral("json"), Qt::CaseInsensitive) == 0 ||
           suffix.compare(QLatin1String(process_icon_extension), Qt::CaseInsensitive) == 0;
}

QString describe_file(const QString& path) {
    if (!describable(path)) {
        return {};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > description_bytes) {
        return {};
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.read(description_bytes));
    if (!document.isObject()) {
        return {};
    }
    const QJsonObject root = document.object();
    const QString format = root.value(QStringLiteral("format")).toString();
    if (format == QLatin1String(process_icon_format_tag)) {
        return process_icons_description(root);
    }
    const auto frames = static_cast<int>(root.value(QStringLiteral("frames")).toArray().size());
    if (format == QStringLiteral("starbench-preprocessing")) {
        return Texts::tr("Preprocessing arrangement · %n frame(s)", nullptr, frames);
    }
    if (format == QStringLiteral("starbench-registration")) {
        return Texts::tr("Registration record · %n frame(s)", nullptr, frames);
    }
    return {};
}

namespace {

/// The most read_contents reads of a curve, and of the head of a text.
constexpr qint64 curve_bytes = 1024 * 1024;
constexpr qint64 head_bytes = 64 * 1024;
/// The lines of a text, and the icons, frames or points of a file, that the details list.
constexpr int head_lines = 40;
constexpr int listed_items = 200;
/// Characters of a line of a text that the details show.
constexpr int line_characters = 200;

bool suffix_in(const QString& path, std::initializer_list<const char*> suffixes) {
    const QString suffix = QFileInfo(path).suffix();
    return std::any_of(suffixes.begin(), suffixes.end(), [&](const char* one) {
        return suffix.compare(QLatin1String(one), Qt::CaseInsensitive) == 0;
    });
}

bool curve_suffix(const QString& path) { return suffix_in(path, {"csv", "tsv", "dat", "txt"}); }

/// The first lines of a text, each cut to line_characters.
QString head_of(const QByteArray& bytes) {
    QStringList lines = QString::fromUtf8(bytes).split(QLatin1Char('\n'));
    const bool more = lines.size() > head_lines;
    lines = lines.mid(0, head_lines);
    for (QString& line : lines) {
        if (line.endsWith(QLatin1Char('\r'))) {
            line.chop(1);
        }
        if (line.size() > line_characters) {
            line = line.left(line_characters) + QStringLiteral("…");
        }
    }
    if (more) {
        lines << QStringLiteral("…");
    }
    return lines.join(QLatin1Char('\n'));
}

/// The lines of the file, or nothing where it is too large to count them.
std::optional<int> line_count(QFile& file) {
    if (file.size() > description_bytes || !file.seek(0)) {
        return std::nullopt;
    }
    const QByteArray bytes = file.read(description_bytes);
    if (bytes.isEmpty()) {
        return 0;
    }
    return static_cast<int>(bytes.count('\n')) + (bytes.endsWith('\n') ? 0 : 1);
}

/// A list with at most listed_items lines and a last line for the rest.
QString listed(const QStringList& lines) {
    if (lines.size() <= listed_items) {
        return lines.join(QLatin1Char('\n'));
    }
    return (lines.mid(0, listed_items) +
            QStringList{
                Texts::tr("… and %n more", nullptr, static_cast<int>(lines.size() - listed_items))})
        .join(QLatin1Char('\n'));
}

FileContents text_contents(const QString& path, FileUse use) {
    FileContents contents;
    contents.use = use;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return contents;
    }
    contents.contents = head_of(file.read(head_bytes));
    const std::optional<int> lines = line_count(file);
    if (use == FileUse::script) {
        contents.description =
            lines ? Texts::tr("Script · %n line(s)", nullptr, *lines) : Texts::tr("Script");
    } else {
        contents.description =
            lines ? Texts::tr("Text · %n line(s)", nullptr, *lines) : Texts::tr("Text");
    }
    return contents;
}

std::optional<FileContents> curve_contents(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > curve_bytes) {
        return std::nullopt;
    }
    const QByteArray bytes = file.read(curve_bytes);
    // As written: a white reference takes any positive values, so that nothing is scaled.
    CurveImportOptions options;
    options.kind = CurveKind::white_reference;
    try {
        const Curve curve = read_curve_text(
            std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())), options,
            QFileInfo(path).fileName().toStdString());
        const auto points = curve.points();
        FileContents contents;
        contents.use = FileUse::curve;
        contents.description =
            Texts::tr("Curve · %n point(s) · %1–%2 nm", nullptr, static_cast<int>(points.size()))
                .arg(preprocessing::number_text(curve.first_wavelength()),
                     preprocessing::number_text(curve.last_wavelength()));
        QStringList lines;
        for (const CurvePoint& point : points) {
            lines << QStringLiteral("%1\t%2").arg(preprocessing::number_text(point.wavelength),
                                                  preprocessing::number_text(point.value));
        }
        contents.contents =
            Texts::tr("Wavelength (nm)\tValue as written") + QLatin1Char('\n') + listed(lines);
        return contents;
    } catch (...) {
        return std::nullopt;
    }
}

/// The file name of a path written in a file of the program.
QString file_name_of(const QString& path) {
    return QFileInfo(QDir::fromNativeSeparators(path)).fileName();
}

FileContents json_contents(const QString& path) {
    const bool icons_file = suffix_in(path, {process_icon_extension});
    FileContents contents;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return contents;
    }
    QJsonDocument document;
    if (file.size() <= description_bytes) {
        document = QJsonDocument::fromJson(file.read(description_bytes));
    }
    const QJsonObject root = document.object();
    const QString format = root.value(QStringLiteral("format")).toString();
    const QJsonArray frames = root.value(QStringLiteral("frames")).toArray();
    QStringList lines;
    if (format == QLatin1String(process_icon_format_tag)) {
        contents.use = FileUse::process_icons;
        contents.description = process_icons_description(root);
        for (const QJsonValue& value : root.value(QStringLiteral("icons")).toArray()) {
            const QJsonObject icon = value.toObject();
            const QString name = icon.value(QStringLiteral("name")).toString();
            const QString label = icon_label(icon);
            lines << (name.isEmpty() || name == label ? label
                                                      : QStringLiteral("%1 — %2").arg(name, label));
        }
    } else if (format == QStringLiteral("starbench-preprocessing")) {
        contents.use = FileUse::arrangement;
        contents.description = describe_file(path);
        const QString output = root.value(QStringLiteral("output_folder")).toString();
        if (!output.isEmpty()) {
            lines << Texts::tr("Output folder: %1").arg(shown_path(output));
        }
        for (const QJsonValue& value : frames) {
            const QJsonObject frame = value.toObject();
            lines << QStringLiteral("%1\t%2").arg(
                frame.value(QStringLiteral("kind")).toString(),
                file_name_of(frame.value(QStringLiteral("path")).toString()));
        }
    } else if (format == QStringLiteral("starbench-registration")) {
        contents.use = FileUse::registration_record;
        contents.description = describe_file(path);
        const QString reference = root.value(QStringLiteral("reference"))
                                      .toObject()
                                      .value(QStringLiteral("path"))
                                      .toString();
        if (!reference.isEmpty()) {
            lines << Texts::tr("Reference: %1").arg(file_name_of(reference));
        }
        for (const QJsonValue& value : frames) {
            const QJsonObject frame = value.toObject();
            lines << QStringLiteral("%1\t%2").arg(
                frame.value(QStringLiteral("status")).toString(),
                file_name_of(frame.value(QStringLiteral("input")).toString()));
        }
    } else if (icons_file) {
        contents.use = FileUse::process_icons;
        contents.description = Texts::tr("Not a file of process icons that can be read");
        return contents;
    } else {
        // Another JSON file: a text.
        return text_contents(path, FileUse::text);
    }
    contents.contents = listed(lines);
    return contents;
}

} // namespace

bool contents_readable(const QString& path) {
    return suffix_in(
        path, {"json", process_icon_extension, "py", "csv", "tsv", "dat", "txt", "log", "md"});
}

FileContents read_contents(const QString& path) {
    try {
        if (suffix_in(path, {"json", process_icon_extension})) {
            return json_contents(path);
        }
        if (suffix_in(path, {"py"})) {
            return text_contents(path, FileUse::script);
        }
        if (curve_suffix(path)) {
            if (std::optional<FileContents> curve = curve_contents(path)) {
                return std::move(*curve);
            }
        }
        if (contents_readable(path)) {
            return text_contents(path, FileUse::text);
        }
    } catch (...) {
        // What cannot be read is told by nothing.
    }
    return {};
}

QString use_text(FileUse use) {
    switch (use) {
    case FileUse::process_icons:
        return Texts::tr("Process icons");
    case FileUse::arrangement:
        return Texts::tr("Preprocessing arrangement");
    case FileUse::registration_record:
        return Texts::tr("Registration record");
    case FileUse::curve:
        return Texts::tr("Curve");
    case FileUse::script:
        return Texts::tr("Script");
    case FileUse::text:
        return Texts::tr("Text");
    case FileUse::none:
        break;
    }
    return {};
}

bool runs_when_opened(const FileEntry& entry) {
#ifdef Q_OS_WIN
    // Windows runs a Python script it is asked to open.
    if (suffix_in(entry.path, {"py", "pyw"})) {
        return true;
    }
#endif
    return entry.program ||
           suffix_in(entry.path,
                     {"exe", "com",  "bat",     "cmd", "msi",     "ps1",      "vbs", "vbe",
                      "js",  "jse",  "wsf",     "wsh", "scr",     "pif",      "lnk", "jar",
                      "sh",  "bash", "command", "app", "desktop", "appimage", "run", "bin"});
}

namespace {

const QString favourites_key = QStringLiteral("file_browser/favourites");
const QString pinned_key = QStringLiteral("file_browser/pinned");

} // namespace

QString folder_name(const QString& folder) {
    const QString name = QFileInfo(folder).fileName();
    return name.isEmpty() ? shown_path(folder) : name;
}

std::vector<Favourite> read_favourites(QSettings& store) {
    std::vector<Favourite> favourites;
    if (!store.contains(favourites_key + QStringLiteral("/size")) && store.contains(pinned_key)) {
        // The pinned folders of the first version, once.
        for (const QString& folder : store.value(pinned_key).toStringList()) {
            favourites.push_back({folder_name(folder), folder});
        }
        write_favourites(store, favourites);
        store.remove(pinned_key);
        return favourites;
    }
    const int count = store.beginReadArray(favourites_key);
    for (int i = 0; i < count; ++i) {
        store.setArrayIndex(i);
        Favourite favourite{store.value(QStringLiteral("name")).toString(),
                            store.value(QStringLiteral("path")).toString()};
        if (!favourite.path.isEmpty()) {
            if (favourite.name.isEmpty()) {
                favourite.name = folder_name(favourite.path);
            }
            favourites.push_back(std::move(favourite));
        }
    }
    store.endArray();
    return favourites;
}

void write_favourites(QSettings& store, const std::vector<Favourite>& favourites) {
    store.remove(favourites_key);
    store.beginWriteArray(favourites_key, static_cast<int>(favourites.size()));
    for (std::size_t i = 0; i < favourites.size(); ++i) {
        store.setArrayIndex(static_cast<int>(i));
        store.setValue(QStringLiteral("name"), favourites[i].name);
        store.setValue(QStringLiteral("path"), favourites[i].path);
    }
    store.endArray();
}

} // namespace starbench::app::browser
