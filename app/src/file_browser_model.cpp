// SPDX-License-Identifier: GPL-3.0-or-later

#include "file_browser_model.h"

#include "file_io.h"
#include "icons.h"
#include "style.h"

#include <QDateTime>
#include <QFont>
#include <QLocale>
#include <QMimeData>
#include <QUrl>

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

namespace starbench::app::browser {

namespace {

/// The key of the group of folders, which sorts before every value.
const QString folders_key = QStringLiteral("\x01");

/// A value to sort by: a number or a text; none where the file has no value.
struct SortValue {
    bool present = false;
    double number = 0.0;
    QString text;
    bool numeric = false;
};

SortValue number_value(const std::optional<double>& value) {
    SortValue sort;
    if (value) {
        sort.present = true;
        sort.numeric = true;
        sort.number = *value;
    }
    return sort;
}

SortValue text_value(const QString& text) {
    SortValue sort;
    sort.present = !text.isEmpty();
    sort.text = text;
    return sort;
}

std::optional<double> number_or_none(const std::optional<double>& value) { return value; }

} // namespace

FileBrowserModel::FileBrowserModel(QObject* parent) : QAbstractItemModel(parent) {
    groups_.push_back(Group{});
}

QString FileBrowserModel::column_title(int column) {
    switch (static_cast<Column>(column)) {
    case name_column:
        return tr("Name");
    case type_column:
        return tr("Type");
    case object_column:
        return tr("Object");
    case filter_column:
        return tr("Filter");
    case exposure_column:
        return tr("Exposure");
    case date_column:
        return tr("Date");
    case temperature_column:
        return tr("Temp.");
    case gain_offset_column:
        return tr("Gain / offset");
    case binning_column:
        return tr("Bin");
    case size_column:
        return tr("Size");
    case solved_column:
        return tr("WCS");
    case frames_column:
        return tr("Frames");
    case camera_column:
        return tr("Camera");
    case telescope_column:
        return tr("Telescope");
    case focal_length_column:
        return tr("Focal length");
    case bayer_column:
        return tr("Bayer pattern");
    case readout_column:
        return tr("Readout mode");
    case pixel_size_column:
        return tr("Pixel size");
    case file_size_column:
        return tr("File size");
    case modified_column:
        return tr("Modified");
    case format_column:
        return tr("Format");
    case contents_column:
        return tr("Contents");
    case column_count:
        break;
    }
    return {};
}

void FileBrowserModel::set_listing(Listing listing) {
    beginResetModel();
    listing_ = std::move(listing);
    mark_deviations(listing_.entries);
    build_groups();
    endResetModel();
    emit arranged();
}

void FileBrowserModel::set_read(const std::vector<Read>& reads) {
    std::unordered_map<QString, const HeaderCache::Kept*> by_path;
    for (const Read& read : reads) {
        by_path[read.path] = &read.kept;
    }
    bool changed = false;
    for (FileEntry& entry : listing_.entries) {
        const auto found = by_path.find(entry.path);
        if (found == by_path.end()) {
            continue;
        }
        entry.header = found->second->header;
        entry.problem = found->second->problem;
        entry.description = found->second->description;
        entry.use = found->second->use;
        entry.contents = found->second->contents;
        entry.state = entry.header || (!entry.image && entry.problem.isEmpty())
                          ? FileEntry::State::read
                          : FileEntry::State::failed;
        changed = true;
    }
    if (!changed) {
        return;
    }
    mark_deviations(listing_.entries);
    const bool fields_filtered =
        std::any_of(std::begin(filters_.values), std::end(filters_.values),
                    [](const std::optional<QString>& value) { return value.has_value(); });
    if (fields_filtered || grouping_ != Grouping::none || sort_column_ != name_column) {
        arrange(true);
        return;
    }
    const int rows = rowCount();
    if (rows > 0) {
        emit dataChanged(index(0, 0), index(rows - 1, column_count - 1));
    }
}

void FileBrowserModel::set_filters(const Filters& filters) {
    filters_ = filters;
    arrange(true);
}

void FileBrowserModel::set_grouping(Grouping grouping) {
    if (grouping == grouping_) {
        return;
    }
    beginResetModel();
    grouping_ = grouping;
    build_groups();
    endResetModel();
    emit arranged();
}

void FileBrowserModel::set_quiet_files(bool quiet) {
    if (quiet == quiet_files_) {
        return;
    }
    beginResetModel();
    quiet_files_ = quiet;
    endResetModel();
    emit arranged();
}

void FileBrowserModel::set_content(Content content) {
    if (content == content_) {
        return;
    }
    beginResetModel();
    content_ = content;
    endResetModel();
    emit arranged();
}

QString FileBrowserModel::not_runnable_text(const FileEntry& entry) {
    if (entry.folder || entry.program) {
        return {};
    }
    if (!entry.problem.isEmpty()) {
        return entry.problem;
    }
#ifdef Q_OS_WIN
    return tr("Not a program: only .exe, .com, .bat and .cmd files are run.");
#else
    return tr("Not a program: the file is not marked as executable.");
#endif
}

void FileBrowserModel::sort(int column, Qt::SortOrder order) {
    if (column < 0 || column >= column_count) {
        return;
    }
    sort_column_ = column;
    sort_order_ = order;
    arrange(true);
}

bool FileBrowserModel::less(int a, int b) const {
    const FileEntry& first = listing_.entries[static_cast<std::size_t>(a)];
    const FileEntry& second = listing_.entries[static_cast<std::size_t>(b)];
    if (first.folder != second.folder) {
        return first.folder;
    }
    const bool descending = sort_order_ == Qt::DescendingOrder;
    if (first.folder || sort_column_ == name_column) {
        return descending && !first.folder ? preprocessing::natural_less(second.name, first.name)
                                           : preprocessing::natural_less(first.name, second.name);
    }
    const auto value = [this](const FileEntry& entry) -> SortValue {
        if (sort_column_ == file_size_column) {
            return number_value(static_cast<double>(entry.size));
        }
        if (sort_column_ == modified_column) {
            return number_value(static_cast<double>(entry.modified));
        }
        if (sort_column_ == contents_column) {
            return text_value(text(entry, contents_column));
        }
        if (sort_column_ == type_column && entry.state == FileEntry::State::failed) {
            return text_value(text(entry, type_column));
        }
        if (!entry.header) {
            return {};
        }
        const FileHeader& header = *entry.header;
        const auto& frame = header.frame;
        switch (static_cast<Column>(sort_column_)) {
        case exposure_column:
            return number_value(frame.exposure);
        case temperature_column:
            return number_value(frame.temperature);
        case gain_offset_column:
            return number_value(
                frame.gain ? std::optional<double>(*frame.gain * 1e6 + frame.offset.value_or(0.0))
                           : number_or_none(frame.offset));
        case size_column:
            return number_value(static_cast<double>(frame.width) *
                                    static_cast<double>(frame.height) * 16.0 +
                                static_cast<double>(frame.channels));
        case solved_column:
            return header.solved ? number_value(1.0) : SortValue{};
        case frames_column:
            return number_value(frame.combined);
        case focal_length_column:
            return number_value(header.focal_length);
        case pixel_size_column:
            return number_value(header.pixel_size);
        case date_column:
            return text_value(header.local_time);
        default:
            return text_value(text(entry, sort_column_));
        }
    };
    const SortValue x = value(first);
    const SortValue y = value(second);
    if (x.present != y.present) {
        return x.present;
    }
    if (x.present) {
        if (x.numeric && x.number != y.number) {
            return descending ? y.number < x.number : x.number < y.number;
        }
        if (!x.numeric && x.text != y.text) {
            return descending ? preprocessing::natural_less(y.text, x.text)
                              : preprocessing::natural_less(x.text, y.text);
        }
    }
    return preprocessing::natural_less(first.name, second.name);
}

void FileBrowserModel::build_groups() {
    std::vector<int> shown;
    for (std::size_t i = 0; i < listing_.entries.size(); ++i) {
        if (passes(listing_.entries[i], filters_)) {
            shown.push_back(static_cast<int>(i));
        }
    }
    std::stable_sort(shown.begin(), shown.end(), [this](int a, int b) { return less(a, b); });
    groups_.clear();
    if (grouping_ == Grouping::none) {
        groups_.push_back(Group{{}, {}, std::move(shown), {}});
        return;
    }
    std::map<QString, std::vector<int>, bool (*)(const QString&, const QString&)> by_key(
        [](const QString& a, const QString& b) {
            if (a.isEmpty() != b.isEmpty()) {
                return b.isEmpty();
            }
            return preprocessing::natural_less(a, b);
        });
    for (const int row : shown) {
        const FileEntry& entry = listing_.entries[static_cast<std::size_t>(row)];
        by_key[entry.folder ? folders_key : group_value(entry, grouping_)].push_back(row);
    }
    for (auto& [key, rows] : by_key) {
        Group group;
        group.key = key;
        if (key == folders_key) {
            group.title = tr("Folders");
            group.text = tr("Folders · %n folder(s)", nullptr, static_cast<int>(rows.size()));
        } else {
            group.title = group_title(key, grouping_);
            std::vector<const FileEntry*> files;
            files.reserve(rows.size());
            for (const int row : rows) {
                files.push_back(&listing_.entries[static_cast<std::size_t>(row)]);
            }
            const QString summary = files_summary(files);
            group.text =
                tr("%1 · %n file(s)", nullptr, static_cast<int>(rows.size())).arg(group.title) +
                (summary.isEmpty() ? QString() : QStringLiteral(" · ") + summary);
        }
        group.rows = std::move(rows);
        groups_.push_back(std::move(group));
    }
}

void FileBrowserModel::arrange(bool keep) {
    if (!keep) {
        beginResetModel();
        build_groups();
        endResetModel();
        emit arranged();
        return;
    }
    emit layoutAboutToBeChanged();
    const QModelIndexList before = persistentIndexList();
    struct Where {
        int entry = -1;
        QString group;
        int column = 0;
    };
    std::vector<Where> where;
    where.reserve(static_cast<std::size_t>(before.size()));
    for (const QModelIndex& index : before) {
        Where place;
        place.entry = entry_number(index);
        place.column = index.column();
        if (is_group(index)) {
            place.group = groups_[static_cast<std::size_t>(index.row())].key;
        }
        where.push_back(place);
    }
    build_groups();
    std::unordered_map<int, std::pair<int, int>> places;
    for (std::size_t g = 0; g < groups_.size(); ++g) {
        for (std::size_t r = 0; r < groups_[g].rows.size(); ++r) {
            places[groups_[g].rows[r]] = {static_cast<int>(g), static_cast<int>(r)};
        }
    }
    const bool grouped = grouping_ != Grouping::none;
    QModelIndexList after;
    after.reserve(before.size());
    for (const Where& place : where) {
        QModelIndex now;
        if (place.entry >= 0) {
            const auto found = places.find(place.entry);
            if (found != places.end()) {
                const auto [g, r] = found->second;
                now = createIndex(r, place.column,
                                  grouped ? static_cast<quintptr>(g) + 1 : quintptr{0});
            }
        } else if (grouped && !place.group.isNull()) {
            for (std::size_t g = 0; g < groups_.size(); ++g) {
                if (groups_[g].key == place.group) {
                    now = createIndex(static_cast<int>(g), place.column, quintptr{0});
                    break;
                }
            }
        }
        after.push_back(now);
    }
    changePersistentIndexList(before, after);
    emit layoutChanged();
    emit arranged();
}

std::vector<const FileEntry*> FileBrowserModel::shown_entries() const {
    std::vector<const FileEntry*> shown;
    for (const Group& group : groups_) {
        for (const int row : group.rows) {
            shown.push_back(&listing_.entries[static_cast<std::size_t>(row)]);
        }
    }
    return shown;
}

int FileBrowserModel::entry_number(const QModelIndex& index) const {
    if (!index.isValid() || index.model() != this) {
        return -1;
    }
    std::size_t group = 0;
    if (grouping_ != Grouping::none) {
        if (index.internalId() == 0) {
            return -1;
        }
        group = static_cast<std::size_t>(index.internalId() - 1);
    }
    if (group >= groups_.size()) {
        return -1;
    }
    const auto& rows = groups_[group].rows;
    const auto row = static_cast<std::size_t>(index.row());
    return row < rows.size() ? rows[row] : -1;
}

const FileEntry* FileBrowserModel::entry(const QModelIndex& index) const {
    const int number = entry_number(index);
    return number < 0 ? nullptr : &listing_.entries[static_cast<std::size_t>(number)];
}

bool FileBrowserModel::is_group(const QModelIndex& index) const {
    return index.isValid() && index.model() == this && grouping_ != Grouping::none &&
           index.internalId() == 0;
}

QString FileBrowserModel::group_key(const QModelIndex& index) const {
    if (!is_group(index) || static_cast<std::size_t>(index.row()) >= groups_.size()) {
        return {};
    }
    return groups_[static_cast<std::size_t>(index.row())].key;
}

QModelIndex FileBrowserModel::index_of(const QString& path) const {
    const bool grouped = grouping_ != Grouping::none;
    for (std::size_t g = 0; g < groups_.size(); ++g) {
        const auto& rows = groups_[g].rows;
        for (std::size_t r = 0; r < rows.size(); ++r) {
            if (listing_.entries[static_cast<std::size_t>(rows[r])].path == path) {
                return createIndex(static_cast<int>(r), 0,
                                   grouped ? static_cast<quintptr>(g) + 1 : quintptr{0});
            }
        }
    }
    return {};
}

QStringList FileBrowserModel::files_of(const QModelIndexList& indexes) const {
    std::set<int> chosen;
    for (const QModelIndex& index : indexes) {
        if (is_group(index)) {
            const auto row = static_cast<std::size_t>(index.row());
            if (row < groups_.size()) {
                chosen.insert(groups_[row].rows.begin(), groups_[row].rows.end());
            }
        } else if (const int number = entry_number(index); number >= 0) {
            chosen.insert(number);
        }
    }
    QStringList paths;
    for (const Group& group : groups_) {
        for (const int row : group.rows) {
            const FileEntry& entry = listing_.entries[static_cast<std::size_t>(row)];
            if (!entry.folder && chosen.count(row) > 0) {
                paths << entry.path;
            }
        }
    }
    return paths;
}

QStringList FileBrowserModel::folders_of(const QModelIndexList& indexes) const {
    std::set<int> chosen;
    for (const QModelIndex& index : indexes) {
        if (const int number = entry_number(index); number >= 0) {
            chosen.insert(number);
        }
    }
    QStringList paths;
    for (const Group& group : groups_) {
        for (const int row : group.rows) {
            const FileEntry& entry = listing_.entries[static_cast<std::size_t>(row)];
            if (entry.folder && chosen.count(row) > 0) {
                paths << entry.path;
            }
        }
    }
    return paths;
}

QString FileBrowserModel::text(const FileEntry& entry, int column) const {
    if (column == name_column) {
        return entry.name;
    }
    if (column == contents_column) {
        if (entry.folder) {
            return {};
        }
        if (content_ == Content::programs) {
            return entry.program ? tr("Program") : QString();
        }
        return entry.image ? QString() : entry.description;
    }
    if (entry.folder || !entry.image) {
        if (!entry.folder && column == file_size_column) {
            return QLocale::c().formattedDataSize(entry.size, 1, QLocale::DataSizeSIFormat);
        }
        if (column == type_column && entry.folder) {
            return tr("Folder");
        }
        if (column == modified_column) {
            return QDateTime::fromMSecsSinceEpoch(entry.modified)
                .toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        }
        return {};
    }
    switch (static_cast<Column>(column)) {
    case file_size_column:
        return QLocale::c().formattedDataSize(entry.size, 1, QLocale::DataSizeSIFormat);
    case modified_column:
        return QDateTime::fromMSecsSinceEpoch(entry.modified)
            .toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    case type_column:
        if (entry.state == FileEntry::State::failed) {
            return tr("Cannot read");
        }
        break;
    default:
        break;
    }
    if (!entry.header) {
        return {};
    }
    const FileHeader& header = *entry.header;
    const auto& frame = header.frame;
    switch (static_cast<Column>(column)) {
    case type_column:
        return type_text(header);
    case object_column:
        return frame.object;
    case filter_column:
        return frame.filter;
    case exposure_column:
        return frame.exposure ? preprocessing::exposure_text(*frame.exposure) : QString();
    case date_column:
        return header.local_time;
    case temperature_column:
        return frame.temperature ? preprocessing::temperature_text(*frame.temperature) : QString();
    case gain_offset_column:
        return gain_offset_text(header);
    case binning_column:
        return preprocessing::binning_text(frame);
    case size_column:
        return size_text(header);
    case frames_column:
        return frame.combined ? preprocessing::number_text(*frame.combined) : QString();
    case camera_column:
        return header.camera;
    case telescope_column:
        return header.telescope;
    case focal_length_column:
        return header.focal_length
                   ? tr("%1 mm").arg(preprocessing::number_text(*header.focal_length))
                   : QString();
    case bayer_column:
        return header.bayer_pattern;
    case readout_column:
        return frame.readout_mode;
    case pixel_size_column:
        return header.pixel_size ? tr("%1 µm").arg(preprocessing::number_text(*header.pixel_size))
                                 : QString();
    case format_column:
        return format_text(frame.format);
    default:
        return {};
    }
}

bool FileBrowserModel::column_has_values(int column) const {
    if (column == contents_column) {
        return std::any_of(listing_.entries.begin(), listing_.entries.end(),
                           [&](const FileEntry& entry) { return !text(entry, column).isEmpty(); });
    }
    for (const FileEntry& entry : listing_.entries) {
        if (entry.folder || !entry.image || !entry.header) {
            continue;
        }
        if (column == solved_column ? entry.header->solved : !text(entry, column).isEmpty()) {
            return true;
        }
    }
    return false;
}

QModelIndex FileBrowserModel::index(int row, int column, const QModelIndex& parent) const {
    if (row < 0 || column < 0 || column >= column_count) {
        return {};
    }
    const bool grouped = grouping_ != Grouping::none;
    if (!parent.isValid()) {
        const std::size_t rows = grouped ? groups_.size() : groups_.front().rows.size();
        return static_cast<std::size_t>(row) < rows ? createIndex(row, column, quintptr{0})
                                                    : QModelIndex();
    }
    if (!is_group(parent) || static_cast<std::size_t>(parent.row()) >= groups_.size()) {
        return {};
    }
    const auto group = static_cast<std::size_t>(parent.row());
    return static_cast<std::size_t>(row) < groups_[group].rows.size()
               ? createIndex(row, column, static_cast<quintptr>(group) + 1)
               : QModelIndex();
}

QModelIndex FileBrowserModel::parent(const QModelIndex& child) const {
    if (!child.isValid() || grouping_ == Grouping::none || child.internalId() == 0) {
        return {};
    }
    return createIndex(static_cast<int>(child.internalId() - 1), 0, quintptr{0});
}

int FileBrowserModel::rowCount(const QModelIndex& parent) const {
    if (!parent.isValid()) {
        return static_cast<int>(grouping_ == Grouping::none ? groups_.front().rows.size()
                                                            : groups_.size());
    }
    if (parent.column() != 0 || !is_group(parent) ||
        static_cast<std::size_t>(parent.row()) >= groups_.size()) {
        return 0;
    }
    return static_cast<int>(groups_[static_cast<std::size_t>(parent.row())].rows.size());
}

int FileBrowserModel::columnCount(const QModelIndex& /*parent*/) const { return column_count; }

QVariant FileBrowserModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    if (is_group(index)) {
        const auto row = static_cast<std::size_t>(index.row());
        if (row >= groups_.size() || index.column() != 0) {
            return {};
        }
        if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
            return groups_[row].text;
        }
        if (role == Qt::FontRole) {
            QFont font;
            font.setBold(true);
            return font;
        }
        return {};
    }
    const FileEntry* shown = entry(index);
    if (shown == nullptr) {
        return {};
    }
    const int column = index.column();
    switch (role) {
    case Qt::DisplayRole:
        return text(*shown, column);
    case Qt::DecorationRole:
        if (column == name_column && shown->folder) {
            return line_icon(Icon::folder);
        }
        if (column == name_column && shown->deviations != no_deviation) {
            return line_icon(Icon::warning);
        }
        if (column == solved_column && shown->header && shown->header->solved) {
            return line_icon(Icon::check);
        }
        return {};
    case Qt::ForegroundRole: {
        if (shown->folder) {
            return {};
        }
        if (quiet_files_ || (content_ == Content::programs && !shown->program)) {
            return muted_text_colour();
        }
        if (!shown->image) {
            return {};
        }
        if (shown->state == FileEntry::State::unread && column == name_column) {
            return muted_text_colour();
        }
        if (shown->state == FileEntry::State::failed &&
            (column == name_column || column == type_column)) {
            return problem_colour();
        }
        const unsigned marks = shown->deviations;
        const bool marked =
            (column == temperature_column && (marks & temperature_deviation)) ||
            (column == gain_offset_column && (marks & (gain_deviation | offset_deviation))) ||
            (column == binning_column && (marks & binning_deviation)) ||
            (column == size_column && (marks & size_deviation));
        return marked ? QVariant(problem_colour()) : QVariant();
    }
    case Qt::ToolTipRole: {
        QStringList lines{shown_path(shown->path)};
        if (content_ == Content::programs) {
            if (const QString why = not_runnable_text(*shown); !why.isEmpty()) {
                lines << why;
            }
        } else if (!shown->folder && !shown->image && content_ == Content::images) {
            lines << tr(
                "Not an image file: the program reads FITS, XISF, TIFF and camera raw files.");
            if (shown->use != FileUse::none && !shown->description.isEmpty()) {
                lines << shown->description;
            }
        }
        if (shown->state == FileEntry::State::failed) {
            lines << shown->problem;
        }
        if (!shown->deviation_text.isEmpty()) {
            lines << shown->deviation_text;
        }
        if (column == solved_column && shown->header && shown->header->solved) {
            lines << tr("The header holds an astrometric solution.");
        }
        return lines.join(QLatin1Char('\n'));
    }
    default:
        return {};
    }
}

QVariant FileBrowserModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    return column_title(section);
}

Qt::ItemFlags FileBrowserModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    const FileEntry* shown = entry(index);
    if (quiet_files_ && shown != nullptr && !shown->folder) {
        return Qt::ItemIsEnabled;
    }
    if (is_group(index) || shown != nullptr) {
        flags |= Qt::ItemIsDragEnabled;
    }
    return flags;
}

QStringList FileBrowserModel::mimeTypes() const {
    return {QStringLiteral("text/uri-list"), folders_mime_type()};
}

QString FileBrowserModel::folders_mime_type() {
    return QStringLiteral("application/x-starbench-folders");
}

QMimeData* FileBrowserModel::mimeData(const QModelIndexList& indexes) const {
    const QStringList folders = folders_of(indexes);
    const QStringList files = folders + files_of(indexes);
    if (files.isEmpty()) {
        return nullptr;
    }
    auto* data = new QMimeData;
    if (!folders.isEmpty()) {
        // The folders as such, so that the Favourites take them without asking the drive.
        data->setData(folders_mime_type(), folders.join(QLatin1Char('\n')).toUtf8());
    }
    QList<QUrl> urls;
    for (const QString& file : files) {
        urls << QUrl::fromLocalFile(file);
    }
    data->setUrls(urls);
    return data;
}

Qt::DropActions FileBrowserModel::supportedDragActions() const { return Qt::CopyAction; }

} // namespace starbench::app::browser
