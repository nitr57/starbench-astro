// SPDX-License-Identifier: GPL-3.0-or-later

// The process icons of the workspace: their names, parameters and positions, which of them are
// selected, and where they are kept between runs of the program. Icons of commands
// (command_icons.h) are kept, moved, renamed, duplicated, selected and saved as icons of
// processes are.
//
// Every icon has an identifier that stays while it exists and is never given to another icon.
// Positions are those the user chose; where an icon is shown is that position kept inside the
// workspace (shown_position), so that an icon never gets lost beyond its edges when the
// workspace becomes smaller, and comes back to its place when it grows again. New icons without
// a position go to the first free place of a grid that fills the bottom of the workspace from
// the left, row by row upwards, preferring places that no window covers.
//
// An icon keeps the settings without what a process settled itself into them
// (TextParameter::settled, such as the imported curves that a step or an adjustment layer of
// Dual-Band Separation keeps): it names the curves by their identifiers and reads them where it
// is used, as a new window does.
//
// With a store file (set_store_file), the icons are read from it and every change is written to
// it soon after, through a temporary file that replaces it, in the format of
// process_icon_file.h. The program keeps the file in its data location
// (standard_store_file); tests use files of their own.

#pragma once

#include "process_icon_file.h"

#include <QObject>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

class QTimer;

namespace starbench::app {

class ProcessIcons : public QObject {
    Q_OBJECT

  public:
    using Id = std::uint64_t;

    struct Entry {
        Id id = 0;
        /// The icon; its position is always set.
        ProcessIcon icon;
    };

    /// The size of an icon on the workspace, and the gap between icons that Arrange leaves.
    static constexpr QSize icon_size{152, 40};
    static constexpr int gap = 8;

    explicit ProcessIcons(QObject* parent = nullptr);
    ~ProcessIcons() override;

    ProcessIcons(const ProcessIcons&) = delete;
    ProcessIcons& operator=(const ProcessIcons&) = delete;
    ProcessIcons(ProcessIcons&&) = delete;
    ProcessIcons& operator=(ProcessIcons&&) = delete;

    /// The icons, from the back to the front (later icons are drawn over earlier ones).
    [[nodiscard]] const std::vector<Entry>& entries() const noexcept { return entries_; }
    /// The icon with the identifier, or null.
    [[nodiscard]] const Entry* find(Id id) const;
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

    /// The size of the workspace, for new places and shown positions. Emits changed if the icons
    /// have another reading order in it, since a smaller workspace pushes them together.
    void set_area(QSize area);
    [[nodiscard]] QSize area() const noexcept { return area_; }
    /// Where the icon is shown: its position kept inside the workspace.
    [[nodiscard]] QPoint shown_position(const Entry& entry) const;
    [[nodiscard]] QRect shown_rect(const Entry& entry) const;

    /// Adds an icon: without a name it is named after its process or command, without a
    /// position it goes to a free place. Returns its identifier.
    Id add(ProcessIcon icon);
    /// Adds several icons at once (one change).
    std::vector<Id> add_all(std::vector<ProcessIcon> icons);
    /// Renames the icon (clean_icon_name). An empty name is refused: returns false.
    bool rename(Id id, const QString& name);
    /// Moves icons to new positions, each kept within the coordinate limits of the file format.
    void move(std::span<const std::pair<Id, QPoint>> positions);
    /// Copies of the icons, each a little below and to the right of its original, named
    /// "<name> (copy)". Returns their identifiers.
    std::vector<Id> duplicate(std::span<const Id> ids);
    /// Replaces the parameters of an icon with a set of the same process (or of the options of
    /// the same command).
    void set_parameters(Id id, const ParameterSet& parameters);
    /// Removes the icons; unknown identifiers are ignored.
    void remove(std::span<const Id> ids);
    /// Puts every icon into the grid in reading order: into the rows at the bottom of the
    /// workspace, in places that no window covers if there are enough of them.
    void arrange();

    /// Tells where the windows of the workspace are, so that new places and Arrange avoid them.
    void set_covered(std::function<std::vector<QRect>()> covered) { covered_ = std::move(covered); }

    /// The identifiers in reading order of their shown positions: rows from the top (icons whose
    /// tops are less than half an icon apart are in one row), each from the left. This is the
    /// order in which "Apply selected in order" applies them.
    [[nodiscard]] std::vector<Id> in_reading_order(std::span<const Id> ids) const;
    /// All icons in that order.
    [[nodiscard]] std::vector<Id> in_reading_order() const;

    // --- Selection ----------------------------------------------------------------------------

    /// The selected icons, in the order of entries().
    [[nodiscard]] std::vector<Id> selection() const;
    [[nodiscard]] bool selected(Id id) const;
    void set_selection(std::span<const Id> ids);
    void clear_selection();

    // --- Files --------------------------------------------------------------------------------

    /// The file in which the program keeps the icons between runs: process-icons.sbicons in
    /// the user's data location (QStandardPaths::AppDataLocation).
    [[nodiscard]] static QString standard_store_file();
    /// Reads the icons kept in the file, adding them to the icons there are, and writes every
    /// change to it from now on. A missing file is not a problem; it is written at the first
    /// change. An empty path stops writing. Returns what reading gave. A file that is not read
    /// whole is copied under another name beside it; while no copy succeeds it is not written
    /// (store_failed), and each later write tries the copy again. A file of a newer format version
    /// that is read without another problem is copied before the first write (store_kept_aside).
    ProcessIconReading set_store_file(const QString& path);
    /// Writes every change to the file from now on, as set_store_file does, without reading it:
    /// the icons there are replace what it holds, written soon if there are any; with none, the
    /// file stays as it is until the first change. A file with other contents is copied before
    /// they are replaced, as in set_store_file (store_kept_aside). An empty path stops writing.
    /// For keeping switched on while the program runs (keep_icons_as_set).
    void keep_in_store_file(const QString& path);
    [[nodiscard]] const QString& store_file() const noexcept { return store_file_; }
    /// Writes a pending change to the store file now.
    void write_store();

    /// Keep a named workspace's icons in its own file. The ordinary icon collection and its
    /// automatic store are set aside until the workspace closes.
    void enter_workspace();
    void leave_workspace();
    [[nodiscard]] bool workspace_modified() const { return workspace_modified_; }

    /// Writes the icons (all of them if ids is empty) to the file; returns an error text, or an
    /// empty one on success. Icons the reader would not take whole are not written, nor is
    /// anything else then: the text names the icon and the limit
    /// (write_process_icons_within_limits).
    [[nodiscard]] QString save(const QString& path, std::span<const Id> ids = {},
                               bool replace = true) const;
    /// Reads icons from a file and adds them, selected; returns what reading gave (the file's
    /// error if it cannot be read at all).
    ProcessIconReading load(const QString& path);
    /// Adds the icons of file text, selected, as load does.
    ProcessIconReading load_text(const QByteArray& text);

    /// The icons as entries of a file, in the given order.
    [[nodiscard]] std::vector<ProcessIcon> icons(std::span<const Id> ids) const;

  signals:
    /// Icons were added, removed, renamed, moved or changed, or their reading order is another
    /// one (set_area).
    void changed();
    void selection_changed();
    /// Writing the store file failed; the message says why.
    void store_failed(const QString& message);
    /// The store file held what the icons here do not, and was copied to path before the icons
    /// replaced its contents.
    void store_kept_aside(const QString& path);

  private:
    [[nodiscard]] Entry* find_mutable(Id id);
    /// The first place of the grid that no icon covers.
    [[nodiscard]] QPoint free_place() const;
    /// The places of the grid by rows from the bottom up, each from the left; with
    /// uncovered_only, only those that no window covers.
    [[nodiscard]] std::vector<std::vector<QPoint>> grid(bool uncovered_only) const;
    void notify_changed();

    std::vector<Entry> entries_;
    std::optional<std::vector<Entry>> ordinary_;
    bool workspace_modified_ = false;
    std::vector<Id> selection_;
    Id next_id_ = 1;
    QSize area_{800, 600};
    QString store_file_;
    QTimer* store_timer_;
    std::function<std::vector<QRect>()> covered_;
    /// Whether a change waits to be written to the store file.
    bool store_pending_ = false;
    /// Whether the store file may hold what neither the icons here nor a copy of it do.
    bool store_unread_ = false;
};

/// Reads a file of process icons as ProcessIcons::load does, without adding anything; reads at
/// most one byte more than the size limit.
[[nodiscard]] ProcessIconReading read_process_icon_file(const QString& path);

} // namespace starbench::app
