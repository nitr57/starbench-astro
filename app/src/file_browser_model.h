// SPDX-License-Identifier: GPL-3.0-or-later

// The table of the File Browser: the entries of a listing (file_browser_files.h) as rows, with
// the filters of the filter row applied, sorted, and grouped under rows of groups when a grouping
// is chosen.
//
// Folders come first and keep their order by name. Files are sorted by name, naturally
// ("Light_2" before "Light_10"), or by the column chosen; files without a value in that column
// (not read yet, or without the keyword) come last either way. A row of a group spans the table
// and says the group's title, its number of files and their summary (files_summary).
//
// Rows are dragged out as the URLs of their files and folders; a row of a group stands for its
// files. Files that are no images show their name, size and date only, and in a request for such
// files what they hold (Contents). With quiet files (a request to choose a folder) files are shown
// in the muted colour and cannot be selected, so that they show what a folder holds without being
// chosen; in a request for a program, the files the system cannot run are muted and say why.

#pragma once

#include "file_browser_files.h"

#include <QAbstractItemModel>
#include <QStringList>

#include <vector>

namespace starbench::app::browser {

class FileBrowserModel : public QAbstractItemModel {
    Q_OBJECT

  public:
    enum Column {
        name_column,
        type_column,
        object_column,
        filter_column,
        exposure_column,
        date_column,
        temperature_column,
        gain_offset_column,
        binning_column,
        size_column,
        solved_column,
        frames_column,
        camera_column,
        telescope_column,
        focal_length_column,
        bayer_column,
        readout_column,
        pixel_size_column,
        file_size_column,
        modified_column,
        format_column,
        /// What a file that is no image holds, or that it is a program; only in requests for
        /// such files.
        contents_column,
        column_count,
    };
    /// The columns shown at first: name to solved.
    static constexpr int first_optional_column = frames_column;

    explicit FileBrowserModel(QObject* parent = nullptr);

    /// Shows a new listing, all files unread.
    void set_listing(Listing listing);
    [[nodiscard]] const Listing& listing() const noexcept { return listing_; }
    [[nodiscard]] const std::vector<FileEntry>& entries() const noexcept {
        return listing_.entries;
    }

    /// The result of reading a header (or why it cannot be read) for the entries of these paths.
    struct Read {
        QString path;
        HeaderCache::Kept kept;
    };
    void set_read(const std::vector<Read>& reads);

    void set_filters(const Filters& filters);
    [[nodiscard]] const Filters& filters() const noexcept { return filters_; }
    void set_grouping(Grouping grouping);
    [[nodiscard]] Grouping grouping() const noexcept { return grouping_; }
    void set_quiet_files(bool quiet);
    [[nodiscard]] bool quiet_files() const noexcept { return quiet_files_; }
    /// What the request is for: programs mute the files that cannot be run.
    void set_content(Content content);
    [[nodiscard]] Content content() const noexcept { return content_; }
    /// Why the file of the entry cannot be run, for a request for a program; empty for a program.
    [[nodiscard]] static QString not_runnable_text(const FileEntry& entry);

    /// The entries shown, in the order shown (without the groups).
    [[nodiscard]] std::vector<const FileEntry*> shown_entries() const;
    /// The entry of a row; null for a row of a group.
    [[nodiscard]] const FileEntry* entry(const QModelIndex& index) const;
    /// Whether the row is one of a group.
    [[nodiscard]] bool is_group(const QModelIndex& index) const;
    /// The value the group of this row is grouped by.
    [[nodiscard]] QString group_key(const QModelIndex& index) const;
    /// The row of the entry of this path in column 0, if shown.
    [[nodiscard]] QModelIndex index_of(const QString& path) const;
    /// The image files of these rows (the files of a group for its row), each once, in the
    /// order shown.
    [[nodiscard]] QStringList files_of(const QModelIndexList& indexes) const;
    /// The folders of these rows, in the order shown.
    [[nodiscard]] QStringList folders_of(const QModelIndexList& indexes) const;
    /// The heading of a column, and whether it is filled for some file read so far.
    [[nodiscard]] static QString column_title(int column);
    [[nodiscard]] bool column_has_values(int column) const;

    [[nodiscard]] QModelIndex index(int row, int column,
                                    const QModelIndex& parent = {}) const override;
    [[nodiscard]] QModelIndex parent(const QModelIndex& child) const override;
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    void sort(int column, Qt::SortOrder order) override;
    [[nodiscard]] QStringList mimeTypes() const override;
    /// The type under which dragged rows carry the paths of their folders, one per line.
    [[nodiscard]] static QString folders_mime_type();
    [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override;
    [[nodiscard]] Qt::DropActions supportedDragActions() const override;

  signals:
    /// The rows were filtered, sorted or grouped anew (after layoutChanged or a reset).
    void arranged();

  private:
    struct Group {
        QString key;
        QString title;
        std::vector<int> rows;
        QString text;
    };

    [[nodiscard]] QString text(const FileEntry& entry, int column) const;
    [[nodiscard]] int entry_number(const QModelIndex& index) const;
    [[nodiscard]] bool less(int a, int b) const;
    /// Filters, sorts and groups anew; with keep, as a change of layout that keeps the
    /// selection.
    void arrange(bool keep);
    void build_groups();

    Listing listing_;
    Filters filters_;
    Grouping grouping_ = Grouping::none;
    bool quiet_files_ = false;
    Content content_ = Content::images;
    int sort_column_ = name_column;
    Qt::SortOrder sort_order_ = Qt::AscendingOrder;
    /// The groups shown; one group without a row of its own when there is no grouping.
    std::vector<Group> groups_;
};

} // namespace starbench::app::browser
