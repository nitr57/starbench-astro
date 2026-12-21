// SPDX-License-Identifier: GPL-3.0-or-later

// The editor of a text parameter that holds a matrix of numbers (TextParameter::holds_matrix),
// such as the weights of the kernel of Convolution: a grid with a number field per weight, the
// number of rows and of columns to choose (odd, from 1 to the most the process takes), the
// declaration's examples as a menu of templates, the sum of the weights, and a switch to the
// text, which an expression editor (expression_editor.h) shows.
//
// The grid. Its middle field, the centre of the kernel, is marked with a frame in the accent
// colour and written in bold. More rows or columns add zeros all around, fewer cut all around,
// so that the centre stays the centre; a size that does not grow or shrink evenly on both sides
// cannot be chosen, since every size is odd. A field takes what a number field takes (digits, a
// sign, a point, an exponent; a comma is read as a point, numbers.h), and an empty field counts
// as 0. Tab and Shift+Tab go through the fields row by row, the arrow keys up and down to the
// field above and below, left and right to the neighbour from the start or the end of a field's
// text. Many fields scroll inside the grid, which keeps the room of five rows and five columns.
// A table pasted into a field replaces the matrix, size and all. A text that the process's
// reader takes as a matrix keeps the reader's meaning (semicolons and line ends between rows,
// spaces, tabs or ", " between numbers): "1\t2\t3;4\t5\t6;7\t8\t9" is 3 x 3, "1;2;3" three
// rows. Two kinds of text are read as a spreadsheet copies a table instead (tabs or semicolons
// between the numbers of a row, line ends between rows, a comma as the decimal separator):
// lines that each hold the same number of fields, two or more, with semicolons between them,
// as a file of separated values has them ("1;2;1" on three lines is 3 x 3), and a text the
// reader refuses that holds a tab, or line ends and semicolons.
//
// The text. The grid writes the text the process reads: the rows on lines, the numbers of a row
// separated by one space, in the C locale, each written as the shortest text that reads back as
// the same number. A text set from outside (a preset, a process icon, a step of the history, a
// script) or chosen as a template is kept word for word until the user changes something in
// the grid. The editor reads every text with the process's own reader
// (starbench::read_convolution_matrix); a text that the grid cannot show (a mistake, an even
// number of rows) is shown as text, unchanged, and the grid cannot be chosen until the text is
// a matrix again; the process window shows the reader's message, and the place of the mistake
// is marked in the text (mark). A change in the grid is reported (changed) once typing pauses
// for ExpressionEditor::check_delay, when a field loses the focus, or at once for a new size,
// a template or a pasted table.

#pragma once

#include <starbench/process_declaration.h>

#include <QString>
#include <QTimer>
#include <QWidget>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QComboBox;
class QLineEdit;
class QScrollArea;
class QStackedWidget;
class QToolButton;

namespace starbench::app {

class ExpressionEditor;
class SteadyText;

class MatrixEditor : public QWidget {
    Q_OBJECT

  public:
    /// An editor of the parameter; its object name is the parameter's identifier, those of its
    /// parts the identifier with "_rows", "_columns", "_templates", "_text_switch", "_grid",
    /// "_sum" and, for the field of row r and column c (counted from 0), "_cell_r_c"; the text
    /// editor is named as the parameter with "_text_editor", its field with "_text_editor_text".
    explicit MatrixEditor(const ParameterDeclaration& parameter, QWidget* parent = nullptr);
    ~MatrixEditor() override;

    MatrixEditor(const MatrixEditor&) = delete;
    MatrixEditor& operator=(const MatrixEditor&) = delete;
    MatrixEditor(MatrixEditor&&) = delete;
    MatrixEditor& operator=(MatrixEditor&&) = delete;

    /// The text in UTF-8: exactly the text set_text gave while the user has not changed it.
    [[nodiscard]] std::string text() const;
    /// Shows the text, in the grid where it is a matrix; reports no change.
    void set_text(const std::string& text);

    /// Marks the mistake at the byte offset of checked, the text the engine checked: in the text,
    /// and in the grid the field whose number is not one. A text that is no longer the one shown
    /// is not marked; nothing clears the mark.
    void mark(std::optional<std::size_t> offset, const std::string& checked);
    /// The field marked in the grid, as its row and column, or nothing.
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> marked_cell() const {
        return marked_cell_;
    }

    /// Whether a change waits to be reported.
    [[nodiscard]] bool change_pending() const;
    /// Reports a change that waits now.
    void flush();

    /// Whether the text is shown in place of the grid: asked for, or a text the grid cannot show.
    [[nodiscard]] bool text_shown() const;
    /// Asks for the text (true) or the grid; the grid only where it can show the text.
    void show_text(bool shown);
    /// Whether the grid can show the text: it is a matrix the process reads.
    [[nodiscard]] bool grid_available() const noexcept { return grid_available_; }

    /// The size of the grid.
    [[nodiscard]] std::size_t rows() const noexcept { return rows_; }
    [[nodiscard]] std::size_t columns() const noexcept { return columns_; }
    /// Gives the grid that size (each odd, from 1 to the most), zeros added or numbers cut all
    /// around, as the user's choice does; reports the change at once.
    void resize_grid(std::size_t rows, std::size_t columns);

    // The parts, for tests and for their explanations.
    /// The field of row r and column c, counted from 0, or null beyond the most.
    [[nodiscard]] QLineEdit* cell(std::size_t row, std::size_t column) const;
    [[nodiscard]] QComboBox* rows_box() const noexcept { return rows_box_; }
    [[nodiscard]] QComboBox* columns_box() const noexcept { return columns_box_; }
    [[nodiscard]] QToolButton* templates_button() const noexcept { return templates_; }
    [[nodiscard]] QToolButton* text_switch() const noexcept { return text_switch_; }
    [[nodiscard]] QScrollArea* grid_area() const noexcept { return area_; }
    [[nodiscard]] ExpressionEditor* text_editor() const noexcept { return editor_; }
    [[nodiscard]] SteadyText* sum_label() const noexcept { return sum_; }

  signals:
    /// The text changed by the user.
    void changed();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    class Grid;

    /// Shows the matrix in the fields and the size boxes, without reporting.
    void show_matrix(std::size_t rows, std::size_t columns, const std::vector<QString>& numbers);
    /// The text the fields write. With starts, the numbers as typed (a comma as a point, an
    /// empty field as 0) and where each starts; without, each as the shortest text that reads
    /// back as it, where all are numbers.
    [[nodiscard]] std::string grid_text(std::vector<std::size_t>* starts = nullptr) const;
    /// A field was edited by the user.
    void cell_edited();
    /// The user chose a size in one of the boxes.
    void size_chosen();
    /// A template or a pasted table: a text set by the user, reported at once.
    void take_text(const std::string& text);
    /// The text editor reported a change of the text typed into it.
    void text_edited();
    /// Reads the text and shows it in the grid where it can, the sum, and the page.
    void show_reading();
    void show_page();
    void show_sum();
    /// Pastes the clipboard's table, if it holds one; whether it did.
    bool paste_table();
    /// Moves the focus from a field to its neighbour by an arrow key; whether it moved.
    bool move_focus(QLineEdit* from, int key);

    std::size_t largest_;
    QComboBox* rows_box_;
    QComboBox* columns_box_;
    QToolButton* templates_;
    QToolButton* text_switch_;
    QStackedWidget* pages_;
    QScrollArea* area_;
    Grid* grid_;
    ExpressionEditor* editor_;
    SteadyText* sum_;
    /// largest_ x largest_ fields, row after row; those beyond the size hidden.
    std::vector<QLineEdit*> cells_;
    std::size_t rows_ = 0;
    std::size_t columns_ = 0;
    /// The text, exactly as set or as the grid last wrote it.
    std::string exact_;
    /// The text of the last report, so that a text changed back to it is not reported again.
    std::string reported_;
    bool grid_available_ = false;
    bool text_wanted_ = false;
    /// Whether exact_ is the text the grid wrote, so that a place in it belongs to a field.
    bool written_by_grid_ = false;
    std::optional<std::pair<std::size_t, std::size_t>> marked_cell_;
    QTimer delay_;
};

} // namespace starbench::app
