// SPDX-License-Identifier: GPL-3.0-or-later

// The part of the process window of Image Header in the place of its settings
// (process_window.h): the header of the target image as a table, edited in place, and its
// properties.
//
// The tab Keywords lists the records in the order of the file: first those the FITS writer
// writes itself (SIMPLE, BITPIX, NAXIS..., ROWORDER, DATE), dimmed and not editable,
// their tooltip says why; DATE, the time a file was written, shows what the file of the image
// says now (set_file_written), since the header of the image does not hold it and the next save
// sets it anew; then the header, each record with its name, value and comment. A
// double click or F2 edits a cell: a value is typed as a FITS record writes it ('text', T, F, a
// number, nothing for an undefined value), and text that is no such value is taken as a string.
// COMMENT and HISTORY hold text in the value column. Add puts a new keyword, COMMENT or HISTORY
// after the current record, Remove takes the chosen records away, Move Up and Move Down move the
// current record by one; Copy puts the chosen rows on the clipboard as the lines of a header. The
// column Status says what the pending edits do to a record (added, changed, moved, removed: a
// removed record stays in its place, struck through, until the edits are applied) and which
// process reads it (starbench/header_keywords.h, keyword_uses). The table sorts by any column
// for looking; the column # sorts it back into the order of the file, the only order in which
// records move. The search field keeps the rows whose name, value, comment or status contains
// its text.
//
// Each action becomes one edit of the list the process applies (HeaderEdit), relative to the
// header as the edits before it left it; an edit of a record that the latest edit added, or
// that the latest edit set, changes that edit instead, where the result is the same. An action
// the header's rules refuse changes nothing, and the window's message line says why; one that
// changes the astrometric solution in part is kept, so that the solution can be removed keyword
// by keyword, and the window's problem line says that the edits cannot be applied so.
//
// The tab Properties lists what Starbench holds about the image as typed properties
// (image_properties): its geometry, the astrometric solution, the ICC profile and the display
// function, vectors and matrices shortened, with their sizes.
//
// The editor shows only the rows in sight and computes the table once per change, so that a
// header of many thousands of records (HISTORY of a long processing) stays responsive.

#pragma once

#include <starbench/header_keywords.h>
#include <starbench/image.h>

#include <QString>
#include <QWidget>

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QTableView;
class QToolButton;

namespace starbench::app {

class HeaderFilterModel;
class HeaderTableModel;

/// One row of the table of keywords.
struct HeaderRow {
    enum class Kind {
        /// A record the FITS writer writes itself.
        written,
        /// A record of the header after the pending edits.
        record,
        /// A record of the header that the pending edits remove.
        removed,
    };
    Kind kind = Kind::record;
    HeaderKeyword keyword;
    /// For a record: its index in the header after the edits; for a removed record, its index
    /// in the header before them.
    std::size_t index = 0;
    /// The number of the record in the file from 1, the writer's records included; 0 for a
    /// removed record.
    std::size_t number = 0;
    /// For a record: where it came from.
    HeaderRecordOrigin origin;
};

class HeaderEditor : public QWidget {
    Q_OBJECT

  public:
    /// The columns of the table of keywords.
    enum Column { number_column, name_column, value_column, comment_column, status_column };
    static constexpr int column_count = 5;

    explicit HeaderEditor(QWidget* parent = nullptr);
    ~HeaderEditor() override;

    HeaderEditor(const HeaderEditor&) = delete;
    HeaderEditor& operator=(const HeaderEditor&) = delete;
    HeaderEditor(HeaderEditor&&) = delete;
    HeaderEditor& operator=(HeaderEditor&&) = delete;

    /// The header of the target and the size of its image; the pending edits stay and are shown
    /// on it.
    void set_header(const ImageMetadata& metadata, std::size_t width, std::size_t height,
                    std::size_t channels);
    /// No target: the tables are empty, the edits stay.
    void clear_header();
    /// When the file of the target says it was written, as the file gives it (ImageSession::
    /// file_written: DATE of a FITS file, XISF:CreationTime of an XISF file); empty without a
    /// file and where the file does not say. The row DATE of the writer's records shows it.
    void set_file_written(const QString& written);
    [[nodiscard]] const QString& file_written() const noexcept { return file_written_; }
    [[nodiscard]] bool has_header() const noexcept { return base_.has_value(); }
    /// The header as the target holds it.
    [[nodiscard]] const ImageMetadata* header() const noexcept { return base_ ? &*base_ : nullptr; }

    /// The pending edits, and a new list of them (from the window's settings: Reset, an icon);
    /// setting them emits nothing.
    [[nodiscard]] const std::vector<HeaderEdit>& edits() const noexcept { return edits_; }
    void set_edits(std::vector<HeaderEdit> edits);
    /// Why the pending edits cannot be applied to the header; nothing when they can, or without
    /// a target.
    [[nodiscard]] std::optional<QString> problem() const;

    /// The rows of the table of keywords, in the order of the file.
    [[nodiscard]] const std::vector<HeaderRow>& rows() const noexcept { return rows_; }

    // The actions, on rows of rows(). Each returns whether it changed the edits; when the rules
    // refuse it, refused() says why.
    /// Sets the name, the value or the comment of a record from text as the cell takes it.
    bool edit_cell(std::size_t row, int column, const QString& text);
    /// Adds a keyword with a new name and no value ("" ), a COMMENT or a HISTORY record with no
    /// text, after the record of the row, or at the end without one.
    bool add_record(const QString& name, std::optional<std::size_t> after_row = std::nullopt);
    bool remove_rows(const std::vector<std::size_t>& rows);
    /// Moves the record of the row by one place up (-1) or down (+1).
    bool move_row(std::size_t row, int direction);
    /// The rows as the lines of a FITS header, one per row.
    [[nodiscard]] QString rows_text(const std::vector<std::size_t>& rows) const;
    /// The rows chosen in the table, in the order of rows(), and choosing one.
    [[nodiscard]] std::vector<std::size_t> selected_rows() const;
    void select_row(std::size_t row);
    /// Whether the table shows the records in the order of the file and all of them, as moving
    /// a record needs.
    [[nodiscard]] bool in_file_order() const;

    // The parts, for tests and the window.
    [[nodiscard]] QTabWidget* tabs() const noexcept { return tabs_; }
    [[nodiscard]] QTableView* table() const noexcept { return table_; }
    [[nodiscard]] QTableView* properties_table() const noexcept { return properties_; }
    [[nodiscard]] QLineEdit* filter_field() const noexcept { return filter_; }
    [[nodiscard]] QToolButton* add_button() const noexcept { return add_; }
    [[nodiscard]] QPushButton* remove_button() const noexcept { return remove_; }
    [[nodiscard]] QPushButton* up_button() const noexcept { return up_; }
    [[nodiscard]] QPushButton* down_button() const noexcept { return down_; }
    [[nodiscard]] QPushButton* copy_button() const noexcept { return copy_; }
    /// How often the table asked the model of keywords for data: a bound for tests that the
    /// table reads only the rows in sight.
    [[nodiscard]] std::size_t data_requests() const;
    /// The parts that explain themselves in their tooltips, with their texts.
    [[nodiscard]] std::vector<std::pair<QWidget*, QString>> helped_parts() const;

  signals:
    /// The user changed the pending edits.
    void edits_changed();
    /// An action was refused, for the reason.
    void refused(const QString& reason);

  private:
    /// Takes the edits where they apply (or break only the rule of the solution); otherwise
    /// says why and keeps the edits as they are. The folded list, where given, is taken instead
    /// of the edits with the new one when both give the same header.
    bool commit(const HeaderEdit& edit, std::optional<std::vector<HeaderEdit>> folded = {});
    bool take(std::vector<HeaderEdit> edits);
    void rebuild();
    void update_buttons();
    void copy_selection();
    /// The reference of the record at the index of the header after the edits: its name, and its
    /// number among the records of the name where there are more.
    [[nodiscard]] KeywordReference reference_of(std::size_t index) const;
    [[nodiscard]] std::optional<std::size_t> record_index(std::size_t row) const;
    /// The row of the record that the edit at the index added, if any.
    [[nodiscard]] std::optional<std::size_t> row_added_by(std::size_t edit) const;

    std::optional<ImageMetadata> base_;
    std::size_t width_ = 0;
    std::size_t height_ = 0;
    std::size_t channels_ = 0;
    QString file_written_;
    std::vector<HeaderEdit> edits_;
    HeaderEditResult result_;
    std::vector<HeaderRow> rows_;

    QTabWidget* tabs_;
    QTableView* table_;
    QTableView* properties_;
    QLineEdit* filter_;
    QToolButton* add_;
    QPushButton* remove_;
    QPushButton* up_;
    QPushButton* down_;
    QPushButton* copy_;
    QLabel* properties_note_;
    HeaderTableModel* model_;
    HeaderFilterModel* filter_model_;
    std::vector<std::pair<QWidget*, QString>> helped_;
};

} // namespace starbench::app
