// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_icons.h"

#include "file_io.h"

#include <starbench/publication.h>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// How long after a change the store file is written, in ms; changes in between are written
/// together.
constexpr int store_delay = 300;

/// How far a copy lies from its original.
constexpr QPoint copy_offset{16, 16};

/// The parameters without what the process settled itself (TextParameter::settled, the imported
/// curves kept with the settings of a step or a layer): an icon reads the files anew where it is
/// used, as a new window does.
ParameterSet without_settled(const ParameterSet& parameters) {
    ParameterSet result = parameters;
    for (const ParameterDeclaration& parameter : parameters.declaration().parameters) {
        if (const auto* text = std::get_if<TextParameter>(&parameter.kind);
            text != nullptr && text->settled) {
            result.set(parameter.identifier, text->default_value);
        }
    }
    return result;
}

/// Copies the file under a free name beside it. Returns the path of the copy, or an empty one if
/// none could be made.
QString copy_aside(const QString& path) {
    const QFileInfo info(path);
    const QString base = info.dir().filePath(
        info.completeBaseName() + QStringLiteral("-unread-") +
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-hhmmss")));
    const QString suffix = QLatin1Char('.') + info.suffix();
    QString kept = base + suffix;
    for (int number = 2; QFileInfo::exists(kept); ++number) {
        kept = base + QLatin1Char('-') + QString::number(number) + suffix;
    }
    return QFile::copy(path, kept) ? kept : QString();
}

QString no_copy_text(const QString& path) {
    return ProcessIcons::tr("%1 holds process icons that were not read, and no copy of it could "
                            "be made. It is left as it is.")
        .arg(QDir::toNativeSeparators(path));
}

QPoint within_limits(QPoint point) {
    return {std::clamp(point.x(), -process_icon_max_coordinate, process_icon_max_coordinate),
            std::clamp(point.y(), -process_icon_max_coordinate, process_icon_max_coordinate)};
}

} // namespace

ProcessIcons::ProcessIcons(QObject* parent) : QObject(parent), store_timer_(new QTimer(this)) {
    store_timer_->setSingleShot(true);
    store_timer_->setInterval(store_delay);
    connect(store_timer_, &QTimer::timeout, this, &ProcessIcons::write_store);
}

ProcessIcons::~ProcessIcons() { write_store(); }

const ProcessIcons::Entry* ProcessIcons::find(Id id) const {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
    return found == entries_.end() ? nullptr : &*found;
}

ProcessIcons::Entry* ProcessIcons::find_mutable(Id id) {
    return const_cast<Entry*>(std::as_const(*this).find(id));
}

void ProcessIcons::set_area(QSize area) {
    if (area.isValid() && area != area_) {
        const std::vector<Id> before = in_reading_order();
        area_ = area;
        // Nothing to store: the positions of the icons stay.
        if (in_reading_order() != before) {
            emit changed();
        }
    }
}

QPoint ProcessIcons::shown_position(const Entry& entry) const {
    const QPoint position = entry.icon.position.value_or(QPoint(gap, gap));
    return {std::clamp(position.x(), 0, std::max(0, area_.width() - icon_size.width())),
            std::clamp(position.y(), 0, std::max(0, area_.height() - icon_size.height()))};
}

QRect ProcessIcons::shown_rect(const Entry& entry) const {
    return {shown_position(entry), icon_size};
}

std::vector<std::vector<QPoint>> ProcessIcons::grid(bool uncovered_only) const {
    const int step_x = icon_size.width() + gap;
    const int step_y = icon_size.height() + gap;
    const int columns = std::max(1, (area_.width() - gap) / step_x);
    const int rows = std::max(1, (area_.height() - gap) / step_y);
    const std::vector<QRect> windows =
        uncovered_only && covered_ ? covered_() : std::vector<QRect>{};
    std::vector<std::vector<QPoint>> grid;
    for (int row = 0; row < rows; ++row) {
        std::vector<QPoint> places;
        for (int column = 0; column < columns; ++column) {
            const QPoint place(gap + column * step_x, area_.height() - (row + 1) * step_y);
            const QRect cell(place, icon_size);
            if (std::none_of(windows.begin(), windows.end(),
                             [&](const QRect& window) { return window.intersects(cell); })) {
                places.push_back(place);
            }
        }
        grid.push_back(std::move(places));
    }
    return grid;
}

QPoint ProcessIcons::free_place() const {
    // Places no window covers first, then any place of the grid.
    for (const bool uncovered_only : {true, false}) {
        for (const std::vector<QPoint>& row : grid(uncovered_only)) {
            for (const QPoint& place : row) {
                const QRect cell(place, icon_size);
                const bool taken =
                    std::any_of(entries_.begin(), entries_.end(), [&](const Entry& entry) {
                        return shown_rect(entry).intersects(cell);
                    });
                if (!taken) {
                    return place;
                }
            }
        }
    }
    // Every place is taken: the next icon lies a little off the last one.
    return entries_.empty() ? QPoint(gap, gap)
                            : within_limits(shown_position(entries_.back()) + copy_offset);
}

ProcessIcons::Id ProcessIcons::add(ProcessIcon icon) {
    std::vector<ProcessIcon> one;
    one.push_back(std::move(icon));
    return add_all(std::move(one)).front();
}

std::vector<ProcessIcons::Id> ProcessIcons::add_all(std::vector<ProcessIcon> icons) {
    std::vector<Id> ids;
    for (ProcessIcon& icon : icons) {
        icon.parameters = without_settled(icon.parameters);
        icon.name = clean_icon_name(icon.name);
        if (icon.name.isEmpty()) {
            icon.name = icon.label();
        }
        icon.position = icon.position ? within_limits(*icon.position) : free_place();
        const Id id = next_id_++;
        entries_.push_back(Entry{id, std::move(icon)});
        ids.push_back(id);
    }
    if (!ids.empty()) {
        notify_changed();
    }
    return ids;
}

bool ProcessIcons::rename(Id id, const QString& name) {
    Entry* entry = find_mutable(id);
    const QString cleaned = clean_icon_name(name);
    if (entry == nullptr || cleaned.isEmpty()) {
        return false;
    }
    if (cleaned != entry->icon.name) {
        entry->icon.name = cleaned;
        notify_changed();
    }
    return true;
}

void ProcessIcons::move(std::span<const std::pair<Id, QPoint>> positions) {
    bool moved = false;
    for (const auto& [id, position] : positions) {
        if (Entry* entry = find_mutable(id)) {
            const QPoint kept = within_limits(position);
            if (entry->icon.position != kept) {
                entry->icon.position = kept;
                moved = true;
            }
        }
    }
    if (moved) {
        notify_changed();
    }
}

std::vector<ProcessIcons::Id> ProcessIcons::duplicate(std::span<const Id> ids) {
    std::vector<ProcessIcon> copies;
    for (const Id id : ids) {
        if (const Entry* entry = find(id)) {
            ProcessIcon copy = entry->icon;
            copy.name = tr("%1 (copy)").arg(entry->icon.name);
            copy.position = shown_position(*entry) + copy_offset;
            copies.push_back(std::move(copy));
        }
    }
    return add_all(std::move(copies));
}

void ProcessIcons::set_parameters(Id id, const ParameterSet& parameters) {
    Entry* entry = find_mutable(id);
    if (entry == nullptr ||
        parameters.declaration().identifier != entry->icon.parameters.declaration().identifier) {
        return;
    }
    if (const ParameterSet kept = without_settled(parameters); !(entry->icon.parameters == kept)) {
        entry->icon.parameters = kept;
        notify_changed();
    }
}

void ProcessIcons::remove(std::span<const Id> ids) {
    const auto before = entries_.size();
    std::erase_if(entries_, [&](const Entry& entry) {
        return std::find(ids.begin(), ids.end(), entry.id) != ids.end();
    });
    const auto selected_before = selection_.size();
    std::erase_if(selection_,
                  [&](Id id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); });
    if (entries_.size() != before) {
        notify_changed();
    }
    if (selection_.size() != selected_before) {
        emit selection_changed();
    }
}

std::vector<ProcessIcons::Id> ProcessIcons::in_reading_order(std::span<const Id> ids) const {
    std::vector<std::pair<QPoint, Id>> placed;
    for (const Id id : ids) {
        if (const Entry* entry = find(id)) {
            placed.emplace_back(shown_position(*entry), id);
        }
    }
    // Rows: an icon starts a new row when its top lies at least half an icon below the top of
    // the row's first icon.
    std::stable_sort(placed.begin(), placed.end(),
                     [](const auto& a, const auto& b) { return a.first.y() < b.first.y(); });
    std::vector<std::vector<std::pair<QPoint, Id>>> rows;
    for (const auto& item : placed) {
        if (rows.empty() ||
            item.first.y() - rows.back().front().first.y() >= icon_size.height() / 2) {
            rows.emplace_back();
        }
        rows.back().push_back(item);
    }
    std::vector<Id> ordered;
    for (auto& row : rows) {
        std::stable_sort(row.begin(), row.end(),
                         [](const auto& a, const auto& b) { return a.first.x() < b.first.x(); });
        for (const auto& item : row) {
            ordered.push_back(item.second);
        }
    }
    return ordered;
}

std::vector<ProcessIcons::Id> ProcessIcons::in_reading_order() const {
    std::vector<Id> all;
    for (const Entry& entry : entries_) {
        all.push_back(entry.id);
    }
    return in_reading_order(all);
}

void ProcessIcons::arrange() {
    const std::vector<Id> ordered = in_reading_order();
    const auto count_of = [](const std::vector<std::vector<QPoint>>& rows) {
        std::size_t count = 0;
        for (const auto& row : rows) {
            count += row.size();
        }
        return count;
    };
    // The rows from the bottom up, with the places no window covers if there are enough.
    std::vector<std::vector<QPoint>> rows = grid(true);
    if (count_of(rows) < ordered.size()) {
        rows = grid(false);
    }
    // As many rows from the bottom as the icons need; the top one of them takes what the others
    // leave, from the left, so that the reading order stays.
    std::vector<QPoint> places;
    std::size_t below = 0;
    std::size_t used = 0;
    while (used < rows.size() && below < ordered.size()) {
        below += rows[used].size();
        ++used;
    }
    for (std::size_t r = used; r-- > 0;) {
        const std::vector<QPoint>& row = rows[r];
        std::size_t take = row.size();
        if (r + 1 == used && below > ordered.size()) {
            take -= below - ordered.size();
        }
        places.insert(places.end(), row.begin(), row.begin() + static_cast<std::ptrdiff_t>(take));
    }
    std::vector<std::pair<Id, QPoint>> positions;
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        // More icons than places: the rest lie a little off the last place.
        const QPoint place = index < places.size()
                                 ? places[index]
                                 : (places.empty() ? QPoint(gap, gap) : places.back()) +
                                       copy_offset * static_cast<int>(index - places.size() + 1);
        positions.emplace_back(ordered[index], place);
    }
    move(positions);
}

std::vector<ProcessIcons::Id> ProcessIcons::selection() const {
    std::vector<Id> ids;
    for (const Entry& entry : entries_) {
        if (selected(entry.id)) {
            ids.push_back(entry.id);
        }
    }
    return ids;
}

bool ProcessIcons::selected(Id id) const {
    return std::find(selection_.begin(), selection_.end(), id) != selection_.end();
}

void ProcessIcons::set_selection(std::span<const Id> ids) {
    std::vector<Id> chosen;
    for (const Id id : ids) {
        if (find(id) != nullptr && std::find(chosen.begin(), chosen.end(), id) == chosen.end()) {
            chosen.push_back(id);
        }
    }
    std::vector<Id> sorted_new = chosen;
    std::vector<Id> sorted_old = selection_;
    std::sort(sorted_new.begin(), sorted_new.end());
    std::sort(sorted_old.begin(), sorted_old.end());
    selection_ = std::move(chosen);
    if (sorted_new != sorted_old) {
        emit selection_changed();
    }
}

void ProcessIcons::clear_selection() { set_selection({}); }

void ProcessIcons::notify_changed() {
    if (ordinary_) {
        workspace_modified_ = true;
    } else if (!store_file_.isEmpty()) {
        store_pending_ = true;
        store_timer_->start();
    }
    emit changed();
}

void ProcessIcons::enter_workspace() {
    if (!ordinary_) {
        write_store();
        ordinary_ = entries_;
    }
    workspace_modified_ = false;
}

void ProcessIcons::leave_workspace() {
    if (ordinary_) {
        clear_selection();
        entries_ = std::move(*ordinary_);
        ordinary_.reset();
        workspace_modified_ = false;
        emit changed();
    }
}

QString ProcessIcons::standard_store_file() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath(QStringLiteral("process-icons.") + QString::fromLatin1(process_icon_extension));
}

ProcessIconReading ProcessIcons::set_store_file(const QString& path) {
    write_store();
    store_file_.clear();
    store_unread_ = false;
    ProcessIconReading reading;
    if (!path.isEmpty() && QFileInfo::exists(path)) {
        reading = read_process_icon_file(path);
        if (!reading.error.isEmpty() || !reading.problems.isEmpty()) {
            // Writing the icons that could be read would lose the others: the file is kept
            // under another name first.
            const QString kept = copy_aside(path);
            store_unread_ = kept.isEmpty();
            reading.problems << (store_unread_ ? no_copy_text(path)
                                               : tr("The file as it was is kept as %1.")
                                                     .arg(QDir::toNativeSeparators(kept)));
        } else if (!reading.newer_version.isEmpty()) {
            // Read whole but for what this version does not know: copied before the first write
            // only, so that a start without a change leaves no copy.
            store_unread_ = true;
        }
        if (reading.error.isEmpty() && !reading.newer_version.isEmpty()) {
            reading.problems.prepend(newer_icon_file_text(reading.newer_version));
        }
        add_all(std::move(reading.icons));
        reading.icons.clear();
    }
    store_file_ = path;
    store_pending_ = false;
    store_timer_->stop();
    return reading;
}

void ProcessIcons::keep_in_store_file(const QString& path) {
    write_store();
    store_file_ = path;
    store_unread_ = !path.isEmpty();
    store_pending_ = !path.isEmpty() && !entries_.empty();
    if (store_pending_) {
        store_timer_->start();
    } else {
        store_timer_->stop();
    }
}

void ProcessIcons::write_store() {
    if (ordinary_ || store_file_.isEmpty() || !store_pending_) {
        return;
    }
    store_timer_->stop();
    std::vector<Id> all;
    for (const Entry& entry : entries_) {
        all.push_back(entry.id);
    }
    if (store_unread_ && QFileInfo::exists(store_file_)) {
        QFile file(store_file_);
        const bool same =
            file.open(QIODevice::ReadOnly) &&
            file.read(process_icon_max_file_bytes + 1) == write_process_icons(icons(all));
        file.close();
        if (!same) {
            const QString kept = copy_aside(store_file_);
            if (kept.isEmpty()) {
                // The change still waits: the next one, or the end of the program, tries again.
                emit store_failed(no_copy_text(store_file_));
                return;
            }
            emit store_kept_aside(kept);
        }
    }
    store_unread_ = false;
    store_pending_ = false;
    const QString error = save(store_file_, all);
    if (!error.isEmpty()) {
        emit store_failed(error);
    }
}

std::vector<ProcessIcon> ProcessIcons::icons(std::span<const Id> ids) const {
    std::vector<ProcessIcon> list;
    for (const Id id : ids) {
        if (const Entry* entry = find(id)) {
            list.push_back(entry->icon);
        }
    }
    return list;
}

QString ProcessIcons::save(const QString& path, std::span<const Id> ids, bool replace) const {
    std::vector<Id> all;
    if (ids.empty()) {
        for (const Entry& entry : entries_) {
            all.push_back(entry.id);
        }
        ids = all;
    }
    // What the reader would not take whole is not written: nothing is.
    const ProcessIconText written = write_process_icons_within_limits(icons(ids));
    if (!written.refusal.isEmpty()) {
        return written.refusal;
    }
    const QByteArray& text = written.text;
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        return tr("The folder %1 cannot be made.")
            .arg(QDir::toNativeSeparators(info.absolutePath()));
    }
    if (!replace) {
        try {
            write_new_file(to_path(path), text.toStdString());
        } catch (const std::exception& error) {
            return to_qstring(error.what());
        }
        return {};
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        return tr("%1 cannot be written: %2")
            .arg(QDir::toNativeSeparators(path), file.errorString());
    }
    return {};
}

ProcessIconReading ProcessIcons::load(const QString& path) {
    ProcessIconReading reading = read_process_icon_file(path);
    const std::vector<Id> ids = add_all(reading.icons);
    set_selection(ids);
    return reading;
}

ProcessIconReading ProcessIcons::load_text(const QByteArray& text) {
    ProcessIconReading reading = read_process_icons(text);
    const std::vector<Id> ids = add_all(reading.icons);
    set_selection(ids);
    return reading;
}

ProcessIconReading read_process_icon_file(const QString& path) {
    ProcessIconReading reading;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        reading.error = ProcessIcons::tr("%1 cannot be read: %2")
                            .arg(QDir::toNativeSeparators(path), file.errorString());
        return reading;
    }
    // One byte beyond the limit is enough for the reader to refuse a file that is too large.
    return read_process_icons(file.read(process_icon_max_file_bytes + 1));
}

} // namespace starbench::app
