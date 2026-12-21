// SPDX-License-Identifier: GPL-3.0-or-later

// The rows of the program's lists, one language for all: the side panels' lists (the processes,
// the layers, the history) and the lists of files and frames (the File Browser, the frames of
// the windows of preprocessing). A row is 20 pixels high (the font's height with its padding
// where the font is taller), whatever its symbols. The current or selected row is drawn by one
// function, draw_panel_row_background (style.h): the selection's tint, and the accent bar of 3
// pixels at the row's left edge, so that it is marked by form as well as by colour; the row
// under the pointer is lit. Symbols are in the secondary grey at rest and take the text colour
// under the pointer and the selected text colour on a selected row, as the tool panel's do.
// Metadata at the right end of a row (sizes, dates, remarks) is in the muted grey, the secondary
// grey where the row is lit or selected, on which the muted grey would not keep its contrast.
//
// The side panels draw their rows themselves, with the function and these measures;
// ListRowDelegate draws the rows of a list or a table of plain items so (use_list_rows), with
// what the model gives (its texts, fonts, check boxes, and colours that say something, such as
// a problem's) kept.

#pragma once

#include <QStyledItemDelegate>

#include <set>

class QAbstractItemView;
class QFont;
class QIcon;
class QPainter;

namespace starbench::app {

/// The least height of a row, and the padding the font gets where it is taller.
inline constexpr int list_row_height = 20;
inline constexpr int list_row_padding = 5;

/// The height of a row of a list in the font.
[[nodiscard]] int list_row_height_for(const QFont& font);

/// Draws a line icon in box in the colour ink, whatever the colour its modes have.
void draw_row_symbol(QPainter& painter, const QIcon& icon, const QRect& box, const QColor& ink);

/// Draws the rows of a list or a table in the row language above. quiet_columns are the columns
/// of metadata, whose text without a colour of the model's own is quiet.
class ListRowDelegate : public QStyledItemDelegate {
    Q_OBJECT

  public:
    ListRowDelegate(QAbstractItemView& view, std::set<int> quiet_columns = {});

    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const override;
    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;

  private:
    /// Whether the cell is the first one of its row as the view shows it, and the left edge of
    /// the row in the view's viewport.
    [[nodiscard]] bool first_cell(const QModelIndex& index) const;
    [[nodiscard]] int row_left() const;

    QAbstractItemView& view_;
    std::set<int> quiet_columns_;
};

/// Gives the view the rows of the row language: a ListRowDelegate, and rows of a table of the
/// height of a row.
void use_list_rows(QAbstractItemView& view, std::set<int> quiet_columns = {});

} // namespace starbench::app
