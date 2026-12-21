// SPDX-License-Identifier: GPL-3.0-or-later

// The layout of process windows, the Free Transform window and the parts of the settings dialog,
// in one place: the margins and spacings, taken from the steps of spacing.h, and a form of two
// columns, labels on the left and the controls in a second column that takes the width.
//
// A process window reads from top to bottom: the controls of the process, the lines of problems
// and messages, the line of what it acts on with its pin, and the row of the commands (the apply
// button at the right).

#pragma once

#include "spacing.h"

#include <QBoxLayout>
#include <QFormLayout>
#include <QGridLayout>
#include <QWidget>

#include <algorithm>
#include <initializer_list>

namespace starbench::app::form_layout {

/// Around the contents of a window.
inline constexpr int margin = spacing::window_margin;
/// Between the parts of a window one below the other: the settings, the lines of messages, the
/// target line and the command row, which belong together.
inline constexpr int row_spacing = spacing::tight;
/// Between the rows of a form (set_grid, set_form).
inline constexpr int form_row_spacing = spacing::form_rows;
/// Between a label and its control, and between the controls of one row.
inline constexpr int column_spacing = spacing::related;
/// Between the controls of a process and its command row, and between the sections of a window.
inline constexpr int section_spacing = spacing::sections;
/// Between the rows of parameters of a process: closer than other forms, since every row holds
/// one setting whose fields' fill sets it apart from the next.
inline constexpr int parameter_row_spacing = spacing::tight;

/// Gives a layout the margins of a window and the spacing of rows.
inline void set_window_margins(QBoxLayout& layout) {
    layout.setContentsMargins(margin, margin, margin, margin);
    layout.setSpacing(row_spacing);
}

/// A row of controls inside a window: no margins of its own, the spacing of columns.
inline void set_row(QBoxLayout& row) {
    row.setContentsMargins(0, 0, 0, 0);
    row.setSpacing(column_spacing);
}

/// A grid of labels (column 0) and controls; the column of the controls takes the width.
inline void set_grid(QGridLayout& grid, int control_column = 1) {
    grid.setContentsMargins(0, 0, 0, 0);
    grid.setHorizontalSpacing(column_spacing);
    grid.setVerticalSpacing(form_row_spacing);
    grid.setColumnStretch(control_column, 1);
}

/// The same for a form layout: labels left-aligned in their column, fields that grow.
inline void set_form(QFormLayout& form) {
    form.setContentsMargins(0, 0, 0, 0);
    form.setHorizontalSpacing(column_spacing);
    form.setVerticalSpacing(form_row_spacing);
    form.setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form.setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form.setRowWrapPolicy(QFormLayout::DontWrapRows);
}

/// Gives number fields one width: the widest they ask for.
template <typename Fields> void set_one_width(const Fields& fields) {
    int widest = 0;
    for (QWidget* field : fields) {
        widest = std::max(widest, field->sizeHint().width());
    }
    for (QWidget* field : fields) {
        field->setMinimumWidth(widest);
    }
}

inline void set_one_width(std::initializer_list<QWidget*> fields) {
    set_one_width<std::initializer_list<QWidget*>>(fields);
}

} // namespace starbench::app::form_layout
