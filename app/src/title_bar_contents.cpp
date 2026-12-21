// SPDX-License-Identifier: GPL-3.0-or-later

#include "title_bar_contents.h"

#include "icons.h"
#include "style.h"
#include "tutorial_mark.h"

#include <QFontMetrics>
#include <QMdiSubWindow>
#include <QPainter>

#include <algorithm>

namespace starbench::app {

namespace {

/// Room left and right of the text of a cell.
constexpr int padding = 8;
/// The dividers between cells leave this much of the bar free above and below them.
constexpr int divider_inset = 8;
constexpr int selection_side = 16;
constexpr int selection_gap = 4;
constexpr int compact_selection_width = selection_side + 2 * padding + 1;

int gap(const QFontMetrics& metrics) { return metrics.horizontalAdvance(QStringLiteral("  ")); }

/// The room the readout keeps before cells give way: the position of the pixel and one value,
/// whether the pointer is on the image or not, so that cells do not come and go as it moves.
int least_readout(const QFontMetrics& metrics) {
    return steady_width(metrics, QStringLiteral("x 00000")) + gap(metrics) +
           steady_width(metrics, QStringLiteral("y 00000")) + gap(metrics) +
           steady_width(metrics, QStringLiteral("R -0.000000000")) + padding;
}

/// The right end of the fields of the readout in a room.
int readout_end(const TitleBarLayout& layout, const QRect& label) {
    return layout.cells.empty() ? label.right() + 1 : layout.readout.right() + 1 - padding;
}

void paint_switch(QPainter& painter, const TitleBarCell& cell, const QRect& rect, bool hovered,
                  const QColor& quiet) {
    const bool preview = cell.selection == TitleSelection::preview;
    const bool selection = cell.selection != TitleSelection::none;
    const QColor ink =
        cell.checked ? on_accent_colour() : (hovered || selection ? text_colour() : quiet);
    painter.save();
    if (cell.checked || selection || hovered) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(preview ? QPen(focus_colour(), 1, Qt::DashLine)
                       : hovered && selection && !cell.checked ? QPen(focus_colour(), 1)
                                                               : QPen(Qt::NoPen));
        painter.setBrush(cell.checked ? (hovered ? accent_hover_colour() : accent_colour())
                                      : separator_colour());
        painter.drawRoundedRect(rect.adjusted(3, 4, -3, -3), 3, 3);
    }
    QRect text = rect.adjusted(padding + 1, 1, -padding, 0);
    if (selection) {
        const Icon icon = cell.selection == TitleSelection::off        ? Icon::selection_off
                          : cell.selection == TitleSelection::inverted ? Icon::selection_inverted
                                                                       : Icon::selection_on;
        const int top = rect.top() + (rect.height() - selection_side + 1) / 2;
        draw_icon(painter, icon, QRect(text.left(), top, selection_side, selection_side), ink);
        text.adjust(selection_side + selection_gap, 0, 0, 0);
    }
    if (text.width() > 0) {
        painter.setPen(ink);
        painter.drawText(text, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, cell.text);
    }
    painter.restore();
}

} // namespace

int steady_width(const QFontMetrics& metrics, const QString& text) {
    int widest = 0;
    QChar widest_digit = QLatin1Char('0');
    for (char digit = '0'; digit <= '9'; ++digit) {
        const int advance = metrics.horizontalAdvance(QLatin1Char(digit));
        if (advance > widest) {
            widest = advance;
            widest_digit = QLatin1Char(digit);
        }
    }
    QString steady = text;
    for (QChar& c : steady) {
        if (c.isDigit()) {
            c = widest_digit;
        }
    }
    return metrics.horizontalAdvance(steady) + 1;
}

TitleBarLayout lay_out_title_bar(const TitleBarContents& contents, const QFontMetrics& metrics,
                                 const QRect& label) {
    const std::vector<TitleBarCell>& cells = contents.cells;
    std::vector<int> widths;
    std::size_t guided = cells.size();
    int readout = least_readout(metrics);
    for (const TitleBarCell& cell : cells) {
        int text = std::max(steady_width(metrics, cell.text), steady_width(metrics, cell.least));
        text = std::min(text, static_cast<int>(label.width() * cell.widest_share));
        widths.push_back(text + 2 * padding + 1);
        if (cell.clickable && cell.selection == TitleSelection::none &&
            contents.button_guide != TitleButtonGuide::none && widths.back() <= label.width()) {
            guided = widths.size() - 1;
        }
    }
    // Keep at least the symbol beside the window buttons. Leave room for the first coordinate
    // before showing the full label and for a tutorial's highlighted control if present.
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (cells[i].selection != TitleSelection::none) {
            const int room = label.width() - (guided < cells.size() ? widths[guided] : 0);
            widths[i] += selection_side + selection_gap;
            if (widths[i] + steady_width(metrics, QStringLiteral("x 00000")) + padding > room) {
                widths[i] = compact_selection_width;
            }
            readout = std::clamp(room - widths[i], 0, readout);
        }
    }
    std::vector<bool> keep(cells.size(), true);
    const auto total = [&] {
        int sum = readout;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            sum += keep[i] ? widths[i] : 0;
        }
        return sum;
    };
    while (total() > label.width()) {
        std::size_t lowest = cells.size();
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (keep[i] && i != guided &&
                (lowest == cells.size() || cells[i].rank < cells[lowest].rank)) {
                lowest = i;
            }
        }
        if (lowest == cells.size()) {
            break;
        }
        keep[lowest] = false;
    }
    TitleBarLayout layout;
    int right = label.right() + 1;
    for (std::size_t n = cells.size(); n-- > 0;) {
        if (keep[n]) {
            right -= widths[n];
            layout.cells.emplace_back(n, QRect(right, label.top(), widths[n], label.height()));
        }
    }
    std::reverse(layout.cells.begin(), layout.cells.end());
    layout.readout =
        QRect(label.left(), label.top(), std::max(0, right - label.left()), label.height());
    // Whether the fields need more room than there is.
    const int end = readout_end(layout, label);
    int x = label.left();
    for (const TitleBarField& field : contents.readout) {
        x +=
            std::max(metrics.horizontalAdvance(field.text) + 1, steady_width(metrics, field.least));
        if (x > end) {
            layout.readout_cut = true;
            break;
        }
        x += gap(metrics);
    }
    return layout;
}

void paint_title_bar(QPainter& painter, const TitleBarContents& contents, const QRect& label,
                     bool active) {
    if (label.width() <= 0) {
        return;
    }
    const QFontMetrics metrics(painter.font());
    const TitleBarLayout layout = lay_out_title_bar(contents, metrics, label);
    const QColor values = active ? text_colour() : secondary_text_colour();
    const QColor quiet = active ? secondary_text_colour() : muted_text_colour();
    const int flags = Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine;
    painter.save();
    painter.setClipRect(label);
    // The text sits a pixel lower, below the accent line of the active window, as the title.
    for (const auto& [index, rect] : layout.cells) {
        const TitleBarCell& cell = contents.cells[index];
        if (cell.selection == TitleSelection::none) {
            painter.fillRect(QRect(rect.left(), rect.top() + divider_inset, 1,
                                   std::max(0, rect.height() - 2 * divider_inset)),
                             divider_colour());
        }
        if (cell.clickable) {
            paint_switch(painter, cell, rect, contents.hovered == static_cast<int>(index), quiet);
            if (cell.selection == TitleSelection::none &&
                contents.button_guide == TitleButtonGuide::highlight) {
                paint_tutorial_mark(painter, rect);
            }
            continue;
        }
        const QRect text_rect = rect.adjusted(padding + 1, 1, -padding, 0);
        painter.setPen(quiet);
        painter.drawText(text_rect, flags,
                         metrics.elidedText(cell.text, Qt::ElideLeft, text_rect.width()));
    }
    // The readout in the room left of the cells, field after field, each in the room of its
    // least text; what does not fit is cut at its end.
    painter.setPen(contents.values ? values : quiet);
    const int end = readout_end(layout, label);
    int x = label.left();
    for (const TitleBarField& field : contents.readout) {
        const int room = end - x;
        if (room <= 0) {
            break;
        }
        const int needed = metrics.horizontalAdvance(field.text) + 1;
        const QRect place(x, label.top() + 1, room, label.height() - 1);
        if (needed > room) {
            // Too little room for even the start of the field: the ellipsis alone, in the gap
            // after the field before it.
            const QString cut = metrics.elidedText(field.text, Qt::ElideRight, room);
            const QString ellipsis(QChar(0x2026));
            painter.drawText(cut.isEmpty() ? place.translated(-gap(metrics) + 2, 0) : place, flags,
                             cut.isEmpty() ? ellipsis : cut);
            break;
        }
        painter.drawText(place, flags, field.text);
        x += std::max(needed, steady_width(metrics, field.least)) + gap(metrics);
    }
    painter.restore();
}

const TitleBarContents* title_bar_contents_of(const QWidget* sub_window) {
    const auto* sub = qobject_cast<const QMdiSubWindow*>(sub_window);
    if (sub == nullptr) {
        return nullptr;
    }
    const QObject* widget = sub->widget();
    const auto* source = qobject_cast<const TitleBarSource*>(widget);
    return source != nullptr ? &source->title_bar_contents() : nullptr;
}

QString title_symbol_of(const QWidget* window) {
    if (window == nullptr) {
        return {};
    }
    const QWidget* named = window;
    if (const auto* sub = qobject_cast<const QMdiSubWindow*>(window)) {
        named = sub->widget();
    }
    return named != nullptr ? named->property(title_symbol_property).toString() : QString();
}

} // namespace starbench::app
