// SPDX-License-Identifier: GPL-3.0-or-later

#include "list_rows.h"

#include "style.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QFontMetrics>
#include <QHeaderView>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QTableView>
#include <QTreeView>

#include <algorithm>
#include <utility>

namespace starbench::app {

namespace {

/// The header whose sections are the columns of the view, or null for a list without one.
const QHeaderView* columns_of(const QAbstractItemView& view) {
    if (const auto* tree = qobject_cast<const QTreeView*>(&view)) {
        return tree->header();
    }
    if (const auto* table = qobject_cast<const QTableView*>(&view)) {
        return table->horizontalHeader();
    }
    return nullptr;
}

/// The first column as the view shows it, or -1 for a view without columns.
int first_shown_column(const QHeaderView* header) {
    if (header == nullptr) {
        return -1;
    }
    for (int visual = 0; visual < header->count(); ++visual) {
        const int logical = header->logicalIndex(visual);
        if (!header->isSectionHidden(logical)) {
            return logical;
        }
    }
    return -1;
}

} // namespace

int list_row_height_for(const QFont& font) {
    return std::max(list_row_height, QFontMetrics(font).height() + list_row_padding);
}

void draw_row_symbol(QPainter& painter, const QIcon& icon, const QRect& box, const QColor& ink) {
    if (icon.isNull() || box.isEmpty()) {
        return;
    }
    const qreal ratio = painter.device() != nullptr ? painter.device()->devicePixelRatioF() : 1.0;
    const int side = std::min(box.width(), box.height());
    QPixmap symbol = icon.pixmap(QSize(side, side), ratio);
    if (symbol.isNull()) {
        return;
    }
    {
        // The symbol's shape in the ink: its coverage kept, its colours replaced.
        QPainter tint(&symbol);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tint.fillRect(QRect(0, 0, symbol.width(), symbol.height()), ink);
    }
    const QSizeF size = symbol.deviceIndependentSize();
    painter.drawPixmap(QPointF(box.left() + (box.width() - size.width()) / 2.0,
                               box.top() + (box.height() - size.height()) / 2.0),
                       symbol);
}

ListRowDelegate::ListRowDelegate(QAbstractItemView& view, std::set<int> quiet_columns)
    : QStyledItemDelegate(&view), view_(view), quiet_columns_(std::move(quiet_columns)) {}

bool ListRowDelegate::first_cell(const QModelIndex& index) const {
    const int first = first_shown_column(columns_of(view_));
    return first < 0 || index.column() == first;
}

int ListRowDelegate::row_left() const {
    const QHeaderView* header = columns_of(view_);
    const int first = first_shown_column(header);
    return first >= 0 ? header->sectionViewportPosition(first) : 0;
}

QSize ListRowDelegate::sizeHint(const QStyleOptionViewItem& option,
                                const QModelIndex& index) const {
    QSize hint = QStyledItemDelegate::sizeHint(option, index);
    hint.setHeight(list_row_height_for(option.font));
    return hint;
}

void ListRowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                            const QModelIndex& index) const {
    QStyleOptionViewItem item = option;
    initStyleOption(&item, index);
    const bool selected = (item.state & QStyle::State_Selected) != 0U;
    const bool lit = (item.state & QStyle::State_MouseOver) != 0U;
    const bool enabled = (item.state & QStyle::State_Enabled) != 0U;
    const bool first = first_cell(index);
    painter->save();

    // The background as every list draws it: the selection with the accent bar at the row's
    // left edge, in its first cell; the row under the pointer lit.
    draw_panel_row_background(*painter, item, selected, first,
                              first && columns_of(view_) != nullptr ? std::optional(row_left())
                                                                    : std::nullopt);

    // The text in the colour of the row: a colour of the model's own where it says something
    // (a problem, a file not read), metadata quiet.
    QColor ink;
    const QVariant foreground = index.data(Qt::ForegroundRole);
    if (!enabled) {
        ink = selected ? disabled_selected_text_colour() : disabled_text_colour();
    } else if (selected) {
        ink = selected_text_colour();
    } else if (foreground.isValid()) {
        ink = foreground.value<QBrush>().color();
    } else if (quiet_columns_.contains(index.column())) {
        ink = lit ? secondary_text_colour() : muted_text_colour();
    } else {
        ink = text_colour();
    }
    const QColor symbol_ink = !enabled   ? ink
                              : selected ? selected_text_colour()
                              : lit      ? text_colour()
                                         : secondary_text_colour();

    // The contents without the background, which is drawn, and without the symbol, which is
    // drawn in its own grey in the room the style keeps for it.
    QStyleOptionViewItem contents = item;
    contents.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver);
    contents.backgroundBrush = Qt::NoBrush;
    for (const QPalette::ColorGroup group :
         {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        contents.palette.setColor(group, QPalette::Text, ink);
    }
    const QIcon icon = contents.icon;
    contents.icon = QIcon();
    const QWidget* widget = option.widget;
    const QStyle* style = widget != nullptr ? widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &contents, painter, widget);
    if (!icon.isNull()) {
        const QRect box = style->subElementRect(QStyle::SE_ItemViewItemDecoration, &item, widget);
        draw_row_symbol(*painter, icon, box, symbol_ink);
    }
    painter->restore();
}

void use_list_rows(QAbstractItemView& view, std::set<int> quiet_columns) {
    view.setItemDelegate(new ListRowDelegate(view, std::move(quiet_columns)));
    if (auto* table = qobject_cast<QTableView*>(&view)) {
        const int height = list_row_height_for(table->font());
        table->verticalHeader()->setMinimumSectionSize(std::min(height, 8));
        table->verticalHeader()->setDefaultSectionSize(height);
    }
}

} // namespace starbench::app
