// SPDX-License-Identifier: GPL-3.0-or-later

#include "tool_panel.h"

#include "command_icons.h"
#include "direct_processes.h"
#include "file_io.h"
#include "help_tip.h"
#include "icons.h"
#include "list_rows.h"
#include "process_icon_file.h"
#include "process_icon_layer.h"
#include "process_icons.h"
#include "process_symbols.h"
#include "section_title.h"
#include "small_widgets.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/external_tools.h>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QEnterEvent>
#include <QHBoxLayout>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPersistentModelIndex>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdlib>

namespace starbench::app {

namespace {

using Measures = ToolPanelMeasures;

/// The identifier of the process or command of a row, and the key of a group's title
/// (CatalogueGroup::key).
constexpr int entry_role = Qt::UserRole + 1;
constexpr int key_role = Qt::UserRole + 2;

/// The keys of the two groups at the top, and of the folded groups in the settings.
const QString favourites_key = QStringLiteral("Favourites");
const QString recent_group_key = QStringLiteral("Recently used");
const QString folded_setting = QStringLiteral("tool_panel/folded");

/// The side of the warning sign that stands for "not found" in a narrow list.
constexpr int warning_side = 14;

CatalogueEntry entry_of_identifier(const QVariant& identifier) {
    const QByteArray bytes = identifier.toString().toUtf8();
    if (bytes.isEmpty()) {
        return {};
    }
    return find_entry(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
}

/// The entries of the list without those left out.
std::vector<CatalogueEntry> without(std::vector<CatalogueEntry> list,
                                    const std::vector<CatalogueEntry>& left_out) {
    std::erase_if(list, [&](const CatalogueEntry& entry) {
        return std::find(left_out.begin(), left_out.end(), entry) != left_out.end();
    });
    return list;
}

/// The height of a row in the font: a row of every list (list_rows.h).
int line_height(const QFont& font) { return list_row_height_for(font); }

/// The font of counts and tags: a pixel smaller than the rows' (11 px beside 12).
QFont small_font(const QFont& font) { return small_text_font(font); }

/// The room above the title of a group in a row of the list.
int title_air(const QModelIndex& index) {
    return index.row() == 0 ? Measures::first_title_air : Measures::title_air;
}

bool is_title(const QModelIndex& index) { return index.isValid() && !index.parent().isValid(); }

/// The parts of the label that match a word of the search, character by character.
std::vector<bool> matched_characters(const QString& label, const QStringList& words) {
    std::vector<bool> matched(static_cast<std::size_t>(label.size()), false);
    for (const QString& word : words) {
        for (qsizetype from = label.indexOf(word, 0, Qt::CaseInsensitive); from >= 0;
             from = label.indexOf(word, from + 1, Qt::CaseInsensitive)) {
            for (qsizetype i = from; i < std::min(label.size(), from + word.size()); ++i) {
                matched[static_cast<std::size_t>(i)] = true;
            }
        }
    }
    return matched;
}

/// Draws a name from the left of box, vertically centred, cut with an ellipsis where it is too
/// long; the parts that match a word of the search in semibold (weight, not colour: the accent
/// stays the selection's).
void draw_name(QPainter& painter, const QRect& box, const QString& label, const QFont& font,
               const QStringList& words) {
    if (box.width() <= 0) {
        return;
    }
    const std::vector<bool> matched = matched_characters(label, words);
    QFont bold = font;
    bold.setWeight(QFont::DemiBold);
    int x = box.left();
    const int right = box.right() + 1;
    qsizetype start = 0;
    while (start < label.size()) {
        const bool strong = matched[static_cast<std::size_t>(start)];
        qsizetype end = start;
        while (end < label.size() && matched[static_cast<std::size_t>(end)] == strong) {
            ++end;
        }
        const QString run = label.mid(start, end - start);
        const QFont& run_font = strong ? bold : font;
        const QFontMetrics metrics(run_font);
        const int width = metrics.horizontalAdvance(run);
        painter.setFont(run_font);
        // The rest of the name must fit after this run, else it is cut here.
        const bool last = end >= label.size();
        const int rest = last ? 0 : metrics.horizontalAdvance(QChar(0x2026));
        if (x + width + rest > right && !(last && x + width <= right)) {
            const QString cut = metrics.elidedText(label.mid(start), Qt::ElideRight, right - x);
            painter.drawText(QRect(x, box.top(), right - x, box.height()),
                             Qt::AlignLeft | Qt::AlignVCenter, cut);
            return;
        }
        painter.drawText(QRect(x, box.top(), width + 1, box.height()),
                         Qt::AlignLeft | Qt::AlignVCenter, run);
        x += width;
        start = end;
    }
}

/// The optimal string alignment distance of two words, up to a limit (limit + 1 beyond it).
int typing_distance(const QString& a, const QString& b, int limit) {
    const auto n = a.size();
    const auto m = b.size();
    if (std::abs(static_cast<int>(n - m)) > limit) {
        return limit + 1;
    }
    std::vector<std::vector<int>> d(static_cast<std::size_t>(n + 1),
                                    std::vector<int>(static_cast<std::size_t>(m + 1), 0));
    for (qsizetype i = 0; i <= n; ++i) {
        d[static_cast<std::size_t>(i)][0] = static_cast<int>(i);
    }
    for (qsizetype j = 0; j <= m; ++j) {
        d[0][static_cast<std::size_t>(j)] = static_cast<int>(j);
    }
    for (qsizetype i = 1; i <= n; ++i) {
        for (qsizetype j = 1; j <= m; ++j) {
            const auto ui = static_cast<std::size_t>(i);
            const auto uj = static_cast<std::size_t>(j);
            const int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            int best = std::min({d[ui - 1][uj] + 1, d[ui][uj - 1] + 1, d[ui - 1][uj - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                best = std::min(best, d[ui - 2][uj - 2] + 1);
            }
            d[ui][uj] = best;
        }
    }
    return d[static_cast<std::size_t>(n)][static_cast<std::size_t>(m)];
}

/// The search field: the shortcut of Find at its right end while it is empty, where the
/// placeholder leaves room for it.
class SearchField final : public QLineEdit {
  public:
    explicit SearchField(QWidget* parent) : QLineEdit(parent) {}

  protected:
    void paintEvent(QPaintEvent* event) override {
        QLineEdit::paintEvent(event);
        if (!text().isEmpty()) {
            return;
        }
        const QString shortcut =
            QKeySequence(QKeySequence::Find).toString(QKeySequence::NativeText);
        const QFont font = small_font(this->font());
        const QFontMetrics metrics(font);
        const int width = metrics.horizontalAdvance(shortcut);
        const int right = rect().right() + 1 - Measures::right_margin;
        const int placeholder_end =
            cursorRect().center().x() + fontMetrics().horizontalAdvance(placeholderText());
        if (placeholder_end + 2 * Measures::right_margin + width > right) {
            return;
        }
        QPainter painter(this);
        painter.setFont(font);
        painter.setPen(muted_text_colour());
        painter.drawText(QRect(right - width, 0, width, height()),
                         Qt::AlignRight | Qt::AlignVCenter, shortcut);
    }
};

/// The search symbol of the state without a match, in the muted grey.
class SearchMark final : public QWidget {
  public:
    explicit SearchMark(QWidget* parent) : QWidget(parent) {
        setFixedSize(Measures::symbol_side, Measures::symbol_side);
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        draw_icon(painter, Icon::search, QRectF(rect()), muted_text_colour());
    }
};

/// Whether the entry is a process with a window, which shows its help.
bool has_help(const CatalogueEntry& entry) {
    const Process* process = entry.process();
    return process != nullptr && !applies_at_once(process->declaration());
}

} // namespace

// --- The rows --------------------------------------------------------------------------------

/// Draws the rows of the list: titles with room before them, a chevron, the title and the count
/// of entries; entries with the symbol and the name at their left edges, the tags at the right
/// end, the current one selected with the accent bar.
class ToolPanelDelegate final : public QStyledItemDelegate {
  public:
    ToolPanelDelegate(ToolPanel& panel, QObject* parent)
        : QStyledItemDelegate(parent), panel_(panel) {}

    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const override {
        if (is_title(index)) {
            return {100, section_title_height(option.font) + title_air(index)};
        }
        return {100, line_height(option.font)};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        painter->save();
        if (is_title(index)) {
            QRect band = option.rect;
            band.setTop(band.top() + title_air(index));
            paint_title(*painter, band, index, option);
            if ((option.state & QStyle::State_HasFocus) != 0U) {
                // The keyboard on a title: it is no choice, so it shows the focus only.
                QStyleOptionFocusRect focus;
                focus.QStyleOption::operator=(option);
                focus.rect = band.adjusted(1, 0, -1, 0);
                focus.state |= QStyle::State_Item | QStyle::State_KeyboardFocusChange;
                const QWidget* widget = option.widget;
                const QStyle* style = widget != nullptr ? widget->style() : QApplication::style();
                style->drawPrimitive(QStyle::PE_FrameFocusRect, &focus, painter, widget);
            }
        } else {
            paint_entry(*painter, option, index);
        }
        painter->restore();
    }

    /// The title of a group in band, the line below its room: a section title (section_title.h)
    /// with the count of the group's entries.
    void paint_title(QPainter& painter, const QRect& band, const QModelIndex& index,
                     const QStyleOptionViewItem& option) const {
        draw_section_title(painter, band, option.font, index.data(Qt::DisplayRole).toString(),
                           (option.state & QStyle::State_Open) != 0U, secondary_text_colour(),
                           muted_text_colour(), QString::number(index.model()->rowCount(index)));
    }

  private:
    void paint_entry(QPainter& painter, const QStyleOptionViewItem& option,
                     const QModelIndex& index) const {
        const QRect rect = option.rect;
        const bool selected = (option.state & QStyle::State_Selected) != 0U;
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0U;
        const CatalogueEntry entry = entry_of_identifier(index.data(entry_role));
        const bool unavailable = panel_.unavailable_reason(entry).has_value();
        const bool dragged = (option.state & QStyle::State_Sunken) != 0U;
        const bool compact =
            option.widget != nullptr && option.widget->width() < Measures::compact_below;

        QColor ink;
        QColor symbol;
        if (dragged) {
            // The row stays where it was, as a place holder, while it is dragged.
            painter.save();
            painter.setPen(QPen(quiet_border_colour(), 1.0, Qt::CustomDashLine));
            QPen pen = painter.pen();
            pen.setDashPattern({2.0, 2.0});
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5));
            painter.restore();
            ink = muted_text_colour();
            symbol = ink;
        } else {
            draw_panel_row_background(painter, option, selected);
            if (selected) {
                ink = unavailable ? disabled_selected_text_colour() : selected_text_colour();
                symbol = ink;
            } else {
                ink = unavailable ? disabled_text_colour() : text_colour();
                symbol = unavailable ? disabled_text_colour()
                         : hovered   ? text_colour()
                                     : secondary_text_colour();
            }
        }
        // The muted grey keeps its contrast on the panel only; on the hover fill and the
        // selection the tags take the secondary grey.
        const QColor quiet = selected || hovered ? secondary_text_colour() : muted_text_colour();

        const int middle = rect.top() + rect.height() / 2;
        draw_process_symbol(painter, entry.identifier(),
                            QRectF(rect.left() + Measures::symbol_left,
                                   middle - Measures::symbol_side / 2, Measures::symbol_side,
                                   Measures::symbol_side),
                            symbol);

        // From the right: the grip of the row under the pointer, which can be dragged, the sign
        // of a program not found in a narrow list, then the tags.
        int right = rect.right() + 1 - Measures::right_margin;
        if (hovered && !dragged && !compact) {
            draw_icon(painter, Icon::grip,
                      QRectF(right - Measures::symbol_side, middle - Measures::symbol_side / 2,
                             Measures::symbol_side, Measures::symbol_side),
                      secondary_text_colour());
            right -= Measures::symbol_side + Measures::tag_gap;
        }
        if (unavailable && compact) {
            draw_icon(painter, Icon::warning,
                      QRectF(right - warning_side, middle - warning_side / 2.0, warning_side,
                             warning_side),
                      ink);
            right -= warning_side + Measures::tag_gap;
        }
        const QFont tag_font = small_font(option.font);
        const QFontMetrics tag_metrics(tag_font);
        painter.setFont(tag_font);
        painter.setPen(quiet);
        const auto* view = qobject_cast<const QAbstractItemView*>(option.widget);
        const bool enter_row =
            panel_.searching() && view != nullptr && view->currentIndex() == index;
        for (const QString& tag : panel_.tags(entry, enter_row)) {
            const int width = tag_metrics.horizontalAdvance(tag);
            if (right - width < rect.left() + Measures::name_left + Measures::symbol_side) {
                break;
            }
            painter.drawText(QRect(right - width, rect.top(), width, rect.height()),
                             Qt::AlignRight | Qt::AlignVCenter, tag);
            right -= width + Measures::tag_gap;
        }

        painter.setPen(ink);
        const QStringList words =
            panel_.searching()
                ? panel_.search_->text().simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts)
                : QStringList();
        const int left = rect.left() + Measures::name_left;
        draw_name(painter, QRect(left, rect.top(), right - left, rect.height()),
                  index.data(Qt::DisplayRole).toString(), option.font, words);
    }

    ToolPanel& panel_;
};

// --- The list --------------------------------------------------------------------------------

/// The list: processes can be dragged out of it, as their identifiers, and into the favourites;
/// commands cannot, since they have no process icon. The rows are drawn across the whole width
/// by ToolPanelDelegate; the titles are not choices and are not lit under the pointer, and a
/// click on one folds its group. The title of the group at the top stays there while the list
/// scrolls.
class ToolPanelTree final : public QTreeWidget {
  public:
    ToolPanelTree(ToolPanel& panel, QWidget* parent) : QTreeWidget(parent), panel_(panel) {}

    /// The title that stays at the top, and the top of its strip (above 0 while the next title
    /// pushes it out).
    struct Pinned {
        QTreeWidgetItem* title = nullptr;
        int top = 0;
    };

    [[nodiscard]] Pinned pinned() const {
        if (dragging()) {
            return {};
        }
        QTreeWidgetItem* at = itemAt(QPoint(1, 0));
        if (at == nullptr) {
            return {};
        }
        QTreeWidgetItem* group = at->parent() != nullptr ? at->parent() : at;
        if (!group->isExpanded() || group->childCount() == 0) {
            return {};
        }
        if (at == group && visualItemRect(group).top() + air(group) >= 0) {
            // Its own title is in view.
            return {};
        }
        int top = 0;
        if (QTreeWidgetItem* next = topLevelItem(indexOfTopLevelItem(group) + 1)) {
            const int band = visualItemRect(next).top() + air(next);
            top = std::min(0, band - Measures::pinned_title_height);
        }
        return {group, top};
    }

    [[nodiscard]] QRect pinned_strip(const Pinned& pinned) const {
        return {0, pinned.top, viewport()->width(), Measures::pinned_title_height};
    }

    /// Whether a row of this list is being dragged.
    [[nodiscard]] bool dragging() const { return dragged_.isValid(); }

  protected:
    void drawRow(QPainter* painter, const QStyleOptionViewItem& option,
                 const QModelIndex& index) const override {
        QStyleOptionViewItem row = option;
        row.rect = QRect(0, option.rect.top(), viewport()->width(), option.rect.height());
        row.widget = this;
        row.font = font();
        row.fontMetrics = fontMetrics();
        row.state.setFlag(QStyle::State_Selected, selectionModel()->isSelected(index));
        row.state.setFlag(QStyle::State_MouseOver, index == hovered_ && !dragging());
        row.state.setFlag(QStyle::State_Open, isExpanded(index));
        row.state.setFlag(QStyle::State_HasFocus,
                          index == currentIndex() && hasFocus() && is_title(index));
        row.state.setFlag(QStyle::State_Sunken, dragging() && index == QModelIndex(dragged_));
        itemDelegate()->paint(painter, row, index);
    }

    void drawBranches(QPainter* /*painter*/, const QRect& /*rect*/,
                      const QModelIndex& /*index*/) const override {
        // The chevrons are the titles' own.
    }

    void paintEvent(QPaintEvent* event) override {
        QTreeWidget::paintEvent(event);
        QPainter painter(viewport());
        if (dragging() && !panel_.searching()) {
            // While a process is dragged, the strip at the top takes it into the favourites.
            const QRect strip(0, 0, viewport()->width(), Measures::pinned_title_height);
            painter.fillRect(strip, bar_colour());
            QStyleOptionViewItem option;
            option.initFrom(this);
            option.font = font();
            option.state |= QStyle::State_Open;
            paint_strip_title(painter, strip, ToolPanel::tr("Favourites"),
                              static_cast<int>(panel_.favourites().size()), option);
            if (drop_on_strip_) {
                painter.setPen(QPen(accent_colour(), 1.0));
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(QRectF(strip).adjusted(0.5, 0.5, -0.5, -0.5));
            }
        } else if (const Pinned pinned = this->pinned(); pinned.title != nullptr) {
            const QRect strip = pinned_strip(pinned);
            painter.fillRect(strip, bar_colour());
            QStyleOptionViewItem option;
            option.initFrom(this);
            option.font = font();
            option.state |= QStyle::State_Open;
            auto* delegate = static_cast<ToolPanelDelegate*>(itemDelegate());
            delegate->paint_title(painter, strip, indexFromItem(pinned.title), option);
        }
        if (drop_line_ >= 0) {
            painter.fillRect(QRect(0, drop_line_ - 1, viewport()->width(), 2), accent_colour());
        }
    }

    void scrollContentsBy(int dx, int dy) override {
        QTreeWidget::scrollContentsBy(dx, dy);
        // The strip at the top does not scroll with the rows.
        viewport()->update();
    }

    bool viewportEvent(QEvent* event) override {
        switch (event->type()) {
        case QEvent::HoverEnter:
        case QEvent::HoverMove: {
            const QPoint point = static_cast<QHoverEvent*>(event)->position().toPoint();
            QModelIndex index = indexAt(point);
            if (is_title(index) || in_strip(point)) {
                index = {};
            }
            set_hovered(index);
            break;
        }
        case QEvent::HoverLeave:
        case QEvent::Leave:
            set_hovered({});
            break;
        default:
            break;
        }
        return QTreeWidget::viewportEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        const QPoint point = event->position().toPoint();
        if (event->button() == Qt::LeftButton) {
            if (const Pinned pinned = this->pinned();
                pinned.title != nullptr && pinned_strip(pinned).contains(point)) {
                panel_.toggle_group(pinned.title, event->modifiers());
                scrollToItem(pinned.title, QAbstractItemView::PositionAtTop);
                event->accept();
                return;
            }
            if (QTreeWidgetItem* item = itemAt(point);
                item != nullptr && item->parent() == nullptr) {
                panel_.toggle_group(item, event->modifiers());
                event->accept();
                return;
            }
        }
        QTreeWidget::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        const QPoint point = event->position().toPoint();
        const QTreeWidgetItem* item = itemAt(point);
        if (in_strip(point) || (item != nullptr && item->parent() == nullptr)) {
            // The press before has folded or unfolded the group.
            event->accept();
            return;
        }
        QTreeWidget::mouseDoubleClickEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (event->buttons() == Qt::NoButton && in_strip(event->position().toPoint())) {
            return;
        }
        QTreeWidget::mouseMoveEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override {
        QTreeWidgetItem* item = currentItem();
        const Qt::KeyboardModifiers modifiers =
            event->modifiers() & ~(Qt::KeypadModifier | Qt::ShiftModifier);
        if (event->key() == Qt::Key_Menu ||
            (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
            if (item != nullptr) {
                const QPoint at = visualItemRect(item).bottomLeft();
                QContextMenuEvent menu(QContextMenuEvent::Keyboard, at, viewport()->mapToGlobal(at),
                                       Qt::NoModifier);
                contextMenuEvent(&menu);
            }
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_F1 && event->modifiers() == Qt::NoModifier) {
            const CatalogueEntry entry = ToolPanel::entry_of(item);
            if (has_help(entry)) {
                emit panel_.help_requested(entry);
            }
            event->accept();
            return;
        }
        if (item != nullptr && modifiers == Qt::NoModifier) {
            QTreeWidgetItem* group = item->parent() != nullptr ? item->parent() : item;
            switch (event->key()) {
            case Qt::Key_Left:
                // Folds the group of the current row, which goes to its title.
                group->setExpanded(false);
                setCurrentItem(group);
                event->accept();
                return;
            case Qt::Key_Right:
                if (item == group && !group->isExpanded()) {
                    group->setExpanded(true);
                    event->accept();
                    return;
                }
                break;
            case Qt::Key_Return:
            case Qt::Key_Enter:
                if (item == group) {
                    panel_.toggle_group(group, Qt::NoModifier);
                    event->accept();
                    return;
                }
                break;
            default:
                break;
            }
        }
        // A letter typed in the list begins a search with it.
        const QString text = event->text();
        if (!text.isEmpty() && text.at(0).isPrint() && !text.at(0).isSpace() &&
            (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) ==
                0) {
            panel_.start_search(text);
            event->accept();
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        QTreeWidgetItem* item =
            event->reason() == QContextMenuEvent::Mouse ? itemAt(event->pos()) : currentItem();
        const CatalogueEntry entry = ToolPanel::entry_of(item);
        if (!entry) {
            return;
        }
        if (event->reason() == QContextMenuEvent::Mouse) {
            setCurrentItem(item);
        }
        const QPoint at = event->reason() == QContextMenuEvent::Mouse
                              ? event->globalPos()
                              : viewport()->mapToGlobal(visualItemRect(item).bottomLeft() +
                                                        QPoint(Measures::name_left, 0));
        const std::unique_ptr<QMenu> menu = panel_.context_menu(entry);
        menu->exec(at);
    }

    [[nodiscard]] QStringList mimeTypes() const override {
        return {QString::fromLatin1(process_mime_type)};
    }

    [[nodiscard]] QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override {
        for (const QTreeWidgetItem* item : items) {
            if (const CatalogueEntry entry = entry_of_identifier(item->data(0, entry_role))) {
                auto* mime = new QMimeData;
                mime->setData(QString::fromLatin1(process_mime_type),
                              QByteArray::fromStdString(std::string(entry.identifier())));
                mime->setText(entry.label());
                return mime;
            }
        }
        return nullptr;
    }

    void startDrag(Qt::DropActions /*supported*/) override {
        QTreeWidgetItem* item = currentItem();
        const CatalogueEntry entry = ToolPanel::entry_of(item);
        if (!entry) {
            return;
        }
        QMimeData* mime = mimeData({item});
        if (mime == nullptr) {
            return;
        }
        auto* drag = new QDrag(this);
        drag->setMimeData(mime);
        drag->setPixmap(panel_.drag_picture(entry));
        drag->setHotSpot(
            QPoint(ProcessIcons::icon_size.width() / 2, ProcessIcons::icon_size.height() / 2));
        dragged_ = QPersistentModelIndex(indexFromItem(item));
        dragged_entry_ = entry;
        set_hovered({});
        panel_.set_drag_explanation(away_text());
        viewport()->update();
        drag->exec(Qt::CopyAction, Qt::CopyAction);
        dragged_ = QPersistentModelIndex();
        dragged_entry_ = {};
        clear_drop_mark();
        panel_.set_drag_explanation(QString());
        if (dropped_place_) {
            // Taken into the favourites; the list is made anew only after the drag.
            const int place = *dropped_place_;
            dropped_place_.reset();
            panel_.add_favourite(entry, place);
        }
        viewport()->update();
    }

    void dragEnterEvent(QDragEnterEvent* event) override { drag_over(event); }
    void dragMoveEvent(QDragMoveEvent* event) override { drag_over(event); }

    void dragLeaveEvent(QDragLeaveEvent* event) override {
        clear_drop_mark();
        if (dragging()) {
            panel_.set_drag_explanation(away_text());
        }
        event->accept();
    }

    void dropEvent(QDropEvent* event) override {
        const std::optional<int> place = drop_place(event->position().toPoint());
        clear_drop_mark();
        if (!place || event->source() != this || !dragging()) {
            event->ignore();
            return;
        }
        dropped_place_ = place;
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }

  private:
    [[nodiscard]] static int air(const QTreeWidgetItem* title) {
        return title->treeWidget()->indexOfTopLevelItem(const_cast<QTreeWidgetItem*>(title)) == 0
                   ? Measures::first_title_air
                   : Measures::title_air;
    }

    /// Whether the point lies on the strip at the top: the title that stays there, or the
    /// favourites while a row is dragged.
    [[nodiscard]] bool in_strip(QPoint point) const {
        if (dragging()) {
            return !panel_.searching() && point.y() >= 0 &&
                   point.y() < Measures::pinned_title_height;
        }
        const Pinned pinned = this->pinned();
        return pinned.title != nullptr && pinned_strip(pinned).contains(point);
    }

    void set_hovered(const QModelIndex& index) {
        if (QPersistentModelIndex(index) == hovered_) {
            return;
        }
        hovered_ = QPersistentModelIndex(index);
        viewport()->update();
    }

    /// What letting go away from the favourites does.
    [[nodiscard]] QString away_text() const {
        // Where a drop of the row does something: a process and Plate Solve everywhere, a
        // command with icons on the workspace, a command on the active image on an image.
        const CatalogueCommand* command = dragged_entry_.command();
        const bool icon = command == nullptr || find_icon_command(command->identifier) != nullptr;
        const bool image = command == nullptr || command->on_image;
        QString text;
        if (icon && image) {
            text = ToolPanel::tr("Drop on the workspace to keep %1 as a process icon, on an "
                                 "image to open it for that image, or on Favourites at the top "
                                 "of the list.");
        } else if (icon) {
            text = ToolPanel::tr("Drop on the workspace to keep %1 as a process icon, or on "
                                 "Favourites at the top of the list.");
        } else if (image) {
            text = ToolPanel::tr("Drop on an image to use %1 on that image, or on Favourites at "
                                 "the top of the list.");
        } else {
            text = ToolPanel::tr("Drop on Favourites at the top of the list to keep %1 there.");
        }
        return text.arg(dragged_entry_.label());
    }

    /// Where among the favourites a drop at the point puts the dragged entry: the place, -1 for
    /// the end, nothing where it is not taken.
    [[nodiscard]] std::optional<int> drop_place(QPoint point) const {
        if (!dragging() || panel_.searching()) {
            return std::nullopt;
        }
        if (point.y() >= 0 && point.y() < Measures::pinned_title_height) {
            return -1;
        }
        const QTreeWidgetItem* item = itemAt(point);
        if (item == nullptr) {
            return std::nullopt;
        }
        const QTreeWidgetItem* group = item->parent() != nullptr ? item->parent() : item;
        if (group->data(0, key_role).toString() != favourites_key) {
            return std::nullopt;
        }
        if (item == group) {
            return 0;
        }
        const QRect rect = visualItemRect(item);
        const int row = group->indexOfChild(const_cast<QTreeWidgetItem*>(item));
        return point.y() < rect.center().y() ? row : row + 1;
    }

    void drag_over(QDragMoveEvent* event) {
        const std::optional<int> place = drop_place(event->position().toPoint());
        if (!place || event->source() != this ||
            !event->mimeData()->hasFormat(QString::fromLatin1(process_mime_type))) {
            clear_drop_mark();
            panel_.set_drag_explanation(away_text());
            event->ignore();
            return;
        }
        // The place is marked: the strip with a frame, a place among the favourites with a line.
        int line = -1;
        bool strip = *place < 0;
        if (!strip) {
            const QTreeWidgetItem* group = nullptr;
            for (int i = 0; i < topLevelItemCount() && group == nullptr; ++i) {
                if (topLevelItem(i)->data(0, key_role).toString() == favourites_key) {
                    group = topLevelItem(i);
                }
            }
            if (group != nullptr && group->childCount() > 0) {
                const int row = std::min(*place, group->childCount() - 1);
                const QRect rect = visualItemRect(group->child(row));
                line = *place < group->childCount() ? rect.top() : rect.bottom() + 1;
            }
        }
        if (line != drop_line_ || strip != drop_on_strip_) {
            drop_line_ = line;
            drop_on_strip_ = strip;
            viewport()->update();
        }
        panel_.set_drag_explanation(
            ToolPanel::tr("Drop to keep %1 among the favourites.").arg(dragged_entry_.label()));
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }

    void clear_drop_mark() {
        if (drop_line_ >= 0 || drop_on_strip_) {
            drop_line_ = -1;
            drop_on_strip_ = false;
            viewport()->update();
        }
    }

    void paint_strip_title(QPainter& painter, const QRect& strip, const QString& title, int count,
                           const QStyleOptionViewItem& option) const {
        draw_section_title(painter, strip, option.font, title, true, secondary_text_colour(),
                           muted_text_colour(), QString::number(count));
    }

    ToolPanel& panel_;
    QPersistentModelIndex hovered_;
    QPersistentModelIndex dragged_;
    CatalogueEntry dragged_entry_;
    /// The line where a drop among the favourites lands, or -1; whether the drop is on the strip.
    int drop_line_ = -1;
    bool drop_on_strip_ = false;
    /// The place among the favourites a drop chose, applied when the drag has ended.
    std::optional<int> dropped_place_;
};

// --- The panel -------------------------------------------------------------------------------

ToolPanel::ToolPanel(QSettings& store, QWidget* parent)
    : QWidget(parent), store_(store), recent_(store), favourites_(store), hidden_(store),
      groups_(catalogue_groups(listed_processes(), catalogue_commands())),
      folded_(store.value(folded_setting).toStringList()) {
    setObjectName(QStringLiteral("tool_panel"));

    content_ = new QWidget(this);
    header_ = new PanelHeader(tr("Processes"), Icon::chevron_left, content_);
    header_->setObjectName(QStringLiteral("tool_panel_header"));
    header_->setToolTip(tr("Folds the tool panel away."));

    search_ = new SearchField(content_);
    search_->setObjectName(QStringLiteral("tool_panel_search"));
    search_->setPlaceholderText(tr("Search processes"));
    search_->setToolTip(
        tr("Lists only the processes in whose name, identifier or summary every "
           "word typed here is found; a process that shares its window with others "
           "is found by their names too. Enter opens the first one; the down arrow goes to the "
           "list."));
    // The search symbol in front, and a button that clears the search while there is one.
    QAction* symbol = search_->addAction(line_icon(Icon::search), QLineEdit::LeadingPosition);
    symbol->setObjectName(QStringLiteral("tool_panel_search_symbol"));
    symbol->setToolTip(search_->toolTip());
    QAction* clear = search_->addAction(line_icon(Icon::close), QLineEdit::TrailingPosition);
    clear->setObjectName(QStringLiteral("tool_panel_search_clear"));
    clear->setText(tr("Clear Search"));
    clear->setToolTip(tr("Clears the search and lists the groups again (Esc)."));
    clear->setVisible(false);
    connect(clear, &QAction::triggered, search_, &QLineEdit::clear);
    connect(search_, &QLineEdit::textChanged, clear,
            [clear](const QString& text) { clear->setVisible(!text.isEmpty()); });

    tree_ = new ToolPanelTree(*this, content_);
    tree_->setObjectName(QStringLiteral("tool_panel_list"));
    tree_->setItemDelegate(new ToolPanelDelegate(*this, tree_));
    transition_ = new FoldTransition(*tree_->viewport(), this);
    tree_->setHeaderHidden(true);
    tree_->setColumnCount(1);
    // The rows are drawn across the whole width, the chevrons by the titles themselves.
    tree_->setRootIsDecorated(false);
    tree_->setIndentation(0);
    // The symbols of the processes in the size of the program's other line icons in rows.
    tree_->setIconSize(QSize(Measures::symbol_side, Measures::symbol_side));
    // The titles are higher than the rows by the room before them.
    tree_->setUniformRowHeights(false);
    tree_->setMouseTracking(true);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setSelectionMode(QAbstractItemView::SingleSelection);
    tree_->setDragEnabled(true);
    tree_->setDragDropMode(QAbstractItemView::DragDrop);
    tree_->setDropIndicatorShown(false);
    tree_->setDefaultDropAction(Qt::CopyAction);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setTextElideMode(Qt::ElideRight);
    // A click on a title folds; a double-click does not fold it back.
    tree_->setExpandsOnDoubleClick(false);
    tree_->setAnimated(false);
    tree_->viewport()->installEventFilter(this);
    search_->installEventFilter(this);

    // The state of a search without a match: what was searched, a suggestion, and how the
    // search works.
    no_match_ = new QWidget(content_);
    no_match_->setObjectName(QStringLiteral("tool_panel_no_match"));
    auto* no_match_layout = new QVBoxLayout(no_match_);
    no_match_layout->setContentsMargins(spacing::form_rows, spacing::blocks, spacing::form_rows,
                                        spacing::form_rows);
    no_match_layout->setSpacing(spacing::related);
    no_match_layout->addWidget(new SearchMark(no_match_), 0, Qt::AlignHCenter);
    no_match_text_ = new SteadyText(no_match_);
    no_match_text_->setObjectName(QStringLiteral("tool_panel_no_match_text"));
    no_match_text_->set_least_lines(2);
    no_match_text_->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    QPalette secondary = no_match_text_->palette();
    secondary.setColor(QPalette::WindowText, secondary_text_colour());
    no_match_text_->setPalette(secondary);
    no_match_layout->addWidget(no_match_text_);
    suggestion_ = new QPushButton(no_match_);
    suggestion_->setObjectName(QStringLiteral("tool_panel_suggestion"));
    suggestion_->setToolTip(tr("Searches for the name that is one typing mistake away."));
    connect(suggestion_, &QPushButton::clicked, this, [this] {
        const QString suggested = suggestion_for(search_->text());
        if (!suggested.isEmpty()) {
            search_->setText(suggested);
            search_->setFocus(Qt::OtherFocusReason);
        }
    });
    no_match_layout->addSpacing(spacing::tight);
    no_match_layout->addWidget(suggestion_, 0, Qt::AlignHCenter);
    auto* how = new SteadyText(tr("Names and summaries are searched. Esc clears."), no_match_);
    how->setObjectName(QStringLiteral("tool_panel_no_match_hint"));
    how->set_least_lines(2);
    how->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    how->setFont(small_font(how->font()));
    QPalette muted = how->palette();
    muted.setColor(QPalette::WindowText, muted_text_colour());
    how->setPalette(muted);
    no_match_layout->addSpacing(spacing::tight);
    no_match_layout->addWidget(how);
    no_match_layout->addStretch(1);
    no_match_->hide();
    all_hidden_ = new QLabel(
        tr("All processes are hidden. Edit › Settings › Tool Panel lists them again."), content_);
    all_hidden_->setObjectName(QStringLiteral("tool_panel_all_hidden"));
    all_hidden_->setAlignment(Qt::AlignCenter);
    all_hidden_->setWordWrap(true);
    all_hidden_->setMargin(spacing::panel_padding);
    QPalette quiet = all_hidden_->palette();
    quiet.setColor(QPalette::WindowText, muted_text_colour());
    all_hidden_->setPalette(quiet);
    all_hidden_->hide();

    auto* content_layout = new QVBoxLayout(content_);
    content_layout->setContentsMargins(0, 0, 0, 0);
    content_layout->setSpacing(0);
    content_layout->addWidget(header_);
    auto* search_row = new QHBoxLayout;
    search_row->setContentsMargins(Measures::right_margin, Measures::right_margin,
                                   Measures::right_margin, spacing::panel_padding);
    search_row->addWidget(search_);
    content_layout->addLayout(search_row);
    content_layout->addWidget(tree_, 1);
    content_layout->addWidget(no_match_, 1);
    content_layout->addWidget(all_hidden_, 1);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(content_, 1);
    setMinimumWidth(Measures::least_width);
    resize(Measures::default_width, height());

    connect(header_, &QAbstractButton::clicked, this, [this] { set_expanded(!expanded_); });
    connect(search_, &QLineEdit::textChanged, this, &ToolPanel::rebuild);
    connect(search_, &QLineEdit::returnPressed, this, &ToolPanel::open_current);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (const CatalogueEntry entry = entry_of(item)) {
            emit open_requested(entry);
        }
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this] {
        // "Enter" moves with the current row.
        tree_->viewport()->update();
    });
    connect(tree_, &QTreeWidget::itemExpanded, this, &ToolPanel::store_folded);
    connect(tree_, &QTreeWidget::itemCollapsed, this, &ToolPanel::store_folded);
    // The rows say what their entries do in their tooltips; off the rows the tooltip says how
    // the list is used.
    help_tip_ = new HelpTip(this);
    help_tip_->set_fallback(hint_text());
    refresh_availability();
}

ToolPanel::~ToolPanel() {
    // The list and the search go first, cut off from the panel: the focus leaving them while
    // they go must not reach members of the panel that are already gone.
    disconnect(qApp, nullptr, this, nullptr);
    tree_->disconnect(this);
    search_->disconnect(this);
    tree_->viewport()->removeEventFilter(this);
    search_->removeEventFilter(this);
    delete content_;
}

QTreeWidget* ToolPanel::tree() const noexcept { return tree_; }

CatalogueEntry ToolPanel::entry_of(const QTreeWidgetItem* item) {
    if (item == nullptr) {
        return {};
    }
    return entry_of_identifier(item->data(0, entry_role));
}

bool ToolPanel::searching() const { return !search_->text().trimmed().isEmpty(); }

void ToolPanel::reload_processes() {
    groups_ = catalogue_groups(listed_processes(), catalogue_commands());
    rebuild();
}

void ToolPanel::rebuild() {
    const QString search = search_->text();
    const bool searching_now = searching();
    const int scrolled = tree_->verticalScrollBar()->value();
    rebuilding_ = true;
    tree_->clear();
    const auto add_group = [this, searching_now](const QString& title, const QString& key,
                                                 const std::vector<CatalogueEntry>& list) {
        auto* group = new QTreeWidgetItem(tree_, {title});
        group->setFlags(Qt::ItemIsEnabled);
        group->setData(0, key_role, key);
        QFont font = group->font(0);
        font.setWeight(title_weight);
        group->setFont(0, font);
        for (const CatalogueEntry& entry : list) {
            auto* item = new QTreeWidgetItem(group, {entry.label()});
            item->setData(0, entry_role, to_qstring(entry.identifier()));
            item->setIcon(0, process_symbol_icon(entry.identifier()));
            item->setToolTip(0, entry_text(entry));
            // Every row is dragged: into the favourites, and where its drop does something.
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
        }
        // While searching, every group with a match is open; otherwise as the user left it.
        group->setExpanded(searching_now || !folded_.contains(key));
    };
    std::vector<CatalogueGroup> shown = filter_groups(groups_, search);
    if (!searching_now) {
        // The hidden entries are left out; a search finds them too.
        const std::vector<CatalogueEntry> hidden = hidden_.entries();
        for (CatalogueGroup& group : shown) {
            group.entries = without(group.entries, hidden);
        }
        std::erase_if(shown, [](const CatalogueGroup& group) { return group.entries.empty(); });
        const std::vector<CatalogueEntry> favourites = this->favourites();
        if (!favourites.empty()) {
            add_group(tr("Favourites"), favourites_key, favourites);
        }
        std::vector<CatalogueEntry> left_out = favourites;
        left_out.insert(left_out.end(), hidden.begin(), hidden.end());
        const std::vector<CatalogueEntry> recent = recent_.entries(left_out);
        if (!recent.empty()) {
            add_group(tr("Recently used"), recent_group_key, recent);
        }
    }
    for (const CatalogueGroup& group : shown) {
        add_group(group.title, group.key, group.entries);
    }
    rebuilding_ = false;
    show_no_match(shown.empty() ? search : QString());
    // Without a search, nothing is listed only where all of it is hidden.
    all_hidden_->setVisible(shown.empty() && !searching_now);
    tree_->setVisible(!shown.empty());
    if (searching_now && !shown.empty()) {
        // While searching, the first match is the one Enter opens.
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
            if (QTreeWidgetItem* group = tree_->topLevelItem(i); group->childCount() > 0) {
                tree_->setCurrentItem(group->child(0));
                break;
            }
        }
    } else if (!searching_now) {
        // The list stays where it was scrolled to.
        tree_->doItemsLayout();
        tree_->verticalScrollBar()->setValue(scrolled);
    }
}

void ToolPanel::show_no_match(const QString& search) {
    const bool none = !search.trimmed().isEmpty();
    if (none) {
        no_match_text_->setText(tr("No process matches “%1”.").arg(search.simplified()));
        const QString suggested = suggestion_for(search);
        suggestion_->setText(tr("Search “%1”").arg(suggested));
        suggestion_->setVisible(!suggested.isEmpty());
    }
    no_match_->setVisible(none);
}

QString ToolPanel::suggestion_for(const QString& search) {
    static const std::vector<CatalogueGroup> groups =
        catalogue_groups(all_processes(), catalogue_commands());
    const auto finds = [](const QString& text) { return !filter_groups(groups, text).empty(); };
    const QStringList words =
        search.simplified().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.isEmpty() || finds(search)) {
        return {};
    }
    // The words of the names, in the order of the list, each once.
    QStringList names;
    for (const CatalogueGroup& group : groups) {
        for (const CatalogueEntry& entry : group.entries) {
            for (const QString& word : entry.label().toLower().split(
                     QRegularExpression(QStringLiteral("[^\\w]+")), Qt::SkipEmptyParts)) {
                if (word.size() >= 3 && !names.contains(word)) {
                    names << word;
                }
            }
        }
    }
    for (qsizetype i = 0; i < words.size(); ++i) {
        if (finds(words[i])) {
            continue;
        }
        for (const QString& name : names) {
            if (typing_distance(words[i], name, 1) != 1) {
                continue;
            }
            QStringList changed = words;
            changed[i] = name;
            const QString suggested = changed.join(QLatin1Char(' '));
            if (finds(suggested)) {
                return suggested;
            }
        }
    }
    return {};
}

void ToolPanel::refresh_availability() {
    unavailable_.clear();
    std::map<std::string, ExternalToolStatus, std::less<>> statuses;
    for (const Process* process : all_processes()) {
        const std::string& tool = process->declaration().external_tool;
        if (tool.empty()) {
            continue;
        }
        auto status = statuses.find(tool);
        if (status == statuses.end()) {
            // Looks for the program; never runs it.
            status = statuses.emplace(tool, external_tool_status(tool)).first;
        }
        if (!status->second.found) {
            unavailable_[process->declaration().identifier] = {to_qstring(status->second.problem),
                                                               true};
        } else if (const std::optional<std::string> reason = process->unavailable_reason()) {
            unavailable_[process->declaration().identifier] = {to_qstring(*reason), false};
        }
    }
    const CatalogueEntry current = this->current();
    QString group;
    // Where the current row is drawn, if it is in view.
    std::optional<int> top;
    if (const QTreeWidgetItem* item = tree_->currentItem();
        item != nullptr && item->parent() != nullptr) {
        group = item->parent()->data(0, key_role).toString();
        if (const QRect drawn = tree_->visualItemRect(item);
            drawn.isValid() && tree_->viewport()->rect().intersects(drawn)) {
            top = drawn.top();
        }
    }
    rebuild();
    if (current) {
        // The row that was current stays current in its own group: an entry used just now is
        // listed among the ones used last as well, at the top, and the first row found would be
        // that one. The list also stays where it was scrolled to, since making a row current
        // brings it into view.
        QTreeWidgetItem* found = nullptr;
        for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
            if (entry_of(*it) != current) {
                continue;
            }
            const QTreeWidgetItem* parent = (*it)->parent();
            if (parent != nullptr && parent->data(0, key_role).toString() == group) {
                found = *it;
                break;
            }
            if (found == nullptr) {
                found = *it;
            }
        }
        if (found != nullptr) {
            QScrollBar* bar = tree_->verticalScrollBar();
            const int scrolled = bar->value();
            tree_->setCurrentItem(found);
            if (!searching()) {
                bar->setValue(scrolled);
                // Rows that came or went above it (the ones used last) do not move it either:
                // the list scrolls by as much, as far as it can.
                const bool by_pixel =
                    tree_->verticalScrollMode() == QAbstractItemView::ScrollPerPixel;
                for (int steps = 0; top && steps < 64; ++steps) {
                    const int drawn = tree_->visualItemRect(found).top();
                    if (drawn == *top) {
                        break;
                    }
                    const int value = bar->value();
                    bar->setValue(value + (by_pixel ? drawn - *top : (drawn > *top ? 1 : -1)));
                    const int moved = tree_->visualItemRect(found).top();
                    if (bar->value() == value || (drawn > *top) != (moved > *top)) {
                        break;
                    }
                }
            }
        }
    }
}

std::optional<QString> ToolPanel::unavailable_reason(const CatalogueEntry& entry) const {
    if (entry.process() == nullptr) {
        return std::nullopt;
    }
    const auto found = unavailable_.find(entry.identifier());
    if (found == unavailable_.end()) {
        return std::nullopt;
    }
    return found->second.reason;
}

QString ToolPanel::entry_text(const CatalogueEntry& entry) const {
    if (const std::optional<QString> reason = unavailable_reason(entry)) {
        return entry.summary() + QLatin1Char(' ') + *reason;
    }
    return entry.summary();
}

QStringList ToolPanel::row_tags(const QTreeWidgetItem* item) const {
    return tags(entry_of(item), searching() && item != nullptr && item == tree_->currentItem());
}

QStringList ToolPanel::tags(const CatalogueEntry& entry, bool enter_row) const {
    if (!entry) {
        return {};
    }
    QStringList tags;
    const auto unavailable = unavailable_.find(entry.identifier());
    if (entry.process() != nullptr && unavailable != unavailable_.end() &&
        tree_->width() >= Measures::compact_below) {
        tags << (unavailable->second.not_found ? tr("not found") : tr("unavailable"));
    }
    if (enter_row) {
        tags << tr("Enter");
    }
    if (tree_->width() >= Measures::shortcuts_from) {
        if (const QKeySequence shortcut = direct_process_shortcut(entry.identifier());
            !shortcut.isEmpty()) {
            tags << shortcut.toString(QKeySequence::NativeText);
        }
    }
    return tags;
}

QPixmap ToolPanel::drag_picture(const CatalogueEntry& entry) const {
    if (entry.process() != nullptr) {
        return process_icon_picture(ProcessIcon::with_defaults(*entry.process()), font(),
                                    devicePixelRatioF());
    }
    const CatalogueCommand* command = entry.command();
    if (command == nullptr) {
        return {};
    }
    if (const IconCommand* icons = find_icon_command(command->identifier)) {
        return process_icon_picture(ProcessIcon::with_defaults(*icons), font(),
                                    devicePixelRatioF());
    }
    return process_chip_picture(command->identifier, entry.label(), font(), devicePixelRatioF());
}

std::unique_ptr<QMenu> ToolPanel::context_menu(const CatalogueEntry& entry) {
    auto menu = std::make_unique<QMenu>(this);
    menu->setObjectName(QStringLiteral("tool_panel_menu"));
    QAction* open = menu->addAction(tr("Open"));
    open->setObjectName(QStringLiteral("tool_panel_open"));
    open->setStatusTip(entry.process() != nullptr ? tr("Opens the window of the process.")
                                                  : tr("Does what the command does."));
    connect(open, &QAction::triggered, this, [this, entry] { emit open_requested(entry); });
    if (has_help(entry)) {
        QAction* help = menu->addAction(tr("Help"));
        help->setObjectName(QStringLiteral("tool_panel_help"));
        help->setShortcut(QKeySequence::HelpContents);
        help->setStatusTip(tr("Opens the window of the process with its help: what it does and "
                              "what each setting does."));
        connect(help, &QAction::triggered, this, [this, entry] { emit help_requested(entry); });
    }
    const std::vector<CatalogueEntry> favourites = this->favourites();
    const auto place = std::find(favourites.begin(), favourites.end(), entry);
    if (place == favourites.end()) {
        QAction* add = menu->addAction(tr("Add to Favourites"));
        add->setObjectName(QStringLiteral("tool_panel_add_favourite"));
        add->setStatusTip(tr("Lists it among the favourites at the top of the list."));
        connect(add, &QAction::triggered, this, [this, entry] { add_favourite(entry); });
    } else {
        const auto index = static_cast<int>(place - favourites.begin());
        QAction* remove = menu->addAction(tr("Remove from Favourites"));
        remove->setObjectName(QStringLiteral("tool_panel_remove_favourite"));
        remove->setStatusTip(tr("Lists it only in its group again."));
        connect(remove, &QAction::triggered, this, [this, entry] { remove_favourite(entry); });
        QAction* up = menu->addAction(tr("Move Up"));
        up->setObjectName(QStringLiteral("tool_panel_move_up"));
        up->setStatusTip(tr("Lists it one place higher among the favourites."));
        up->setEnabled(index > 0);
        connect(up, &QAction::triggered, this,
                [this, entry, index] { add_favourite(entry, index - 1); });
        QAction* down = menu->addAction(tr("Move Down"));
        down->setObjectName(QStringLiteral("tool_panel_move_down"));
        down->setStatusTip(tr("Lists it one place lower among the favourites."));
        down->setEnabled(index + 1 < static_cast<int>(favourites.size()));
        connect(down, &QAction::triggered, this,
                [this, entry, index] { add_favourite(entry, index + 1); });
    }
    if (entry.process() != nullptr) {
        menu->addSeparator();
        QAction* keep = menu->addAction(tr("Keep as Icon"));
        keep->setObjectName(QStringLiteral("tool_panel_keep_as_icon"));
        keep->setStatusTip(tr("Keeps the process with its default parameters as a process icon "
                              "on the workspace."));
        connect(keep, &QAction::triggered, this,
                [this, entry] { emit keep_as_icon_requested(entry); });
    }
    return menu;
}

std::vector<CatalogueEntry> ToolPanel::favourites() const {
    return without(favourites_.entries(), hidden_.entries());
}

void ToolPanel::add_favourite(const CatalogueEntry& entry, int place) {
    const std::vector<CatalogueEntry> moved{listed_entry(entry)};
    const std::vector<CatalogueEntry> stored = favourites_.entries();
    const auto kept = std::find(stored.begin(), stored.end(), moved.front());
    // A hidden favourite made one again is back in the place it kept.
    const bool back = place < 0 && kept != stored.end() && hidden_.contains(entry);
    hidden_.set_hidden(entry, false);
    if (!back) {
        // The place counts the listed favourites. Between the two listed around it, hidden ones
        // may lie: the entry passes no more of them than it has to.
        const std::vector<CatalogueEntry> listed = without(favourites(), moved);
        const std::vector<CatalogueEntry> all = without(stored, moved);
        const auto among_all = [&all](const CatalogueEntry& other) {
            return std::find(all.begin(), all.end(), other) - all.begin();
        };
        const std::size_t at =
            place < 0 ? listed.size() : std::min(static_cast<std::size_t>(place), listed.size());
        const auto first = at == 0 ? std::ptrdiff_t{0} : among_all(listed[at - 1]) + 1;
        const auto last =
            at == listed.size() ? static_cast<std::ptrdiff_t>(all.size()) : among_all(listed[at]);
        favourites_.add(entry, static_cast<int>(std::clamp(kept - stored.begin(), first, last)));
    }
    const CatalogueEntry current = this->current();
    rebuild();
    if (current) {
        // The row that was current stays current: among the favourites, where it is one now.
        for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
            if (entry_of(*it) == current) {
                tree_->setCurrentItem(*it);
                break;
            }
        }
    }
}

void ToolPanel::remove_favourite(const CatalogueEntry& entry) {
    favourites_.remove(entry);
    const CatalogueEntry current = this->current();
    rebuild();
    if (current) {
        for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
            if (entry_of(*it) == current) {
                tree_->setCurrentItem(*it);
                break;
            }
        }
    }
}

void ToolPanel::toggle_group(QTreeWidgetItem* title, Qt::KeyboardModifiers modifiers) {
    if (title == nullptr || title->parent() != nullptr) {
        return;
    }
    if ((modifiers & Qt::AltModifier) != 0U) {
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* group = tree_->topLevelItem(i);
            group->setExpanded(group == title);
        }
    } else {
        // The entries below the title slide in or out in a height transition where the title
        // is in view whole; what lies above them stays.
        const QRect row = tree_->visualItemRect(title);
        const auto entries_height = [this, title] {
            int height = 0;
            for (int i = 0; i < title->childCount(); ++i) {
                if (!title->child(i)->isHidden()) {
                    height += tree_->visualItemRect(title->child(i)).height();
                }
            }
            return height;
        };
        const bool opening = !title->isExpanded();
        const bool transition = row.isValid() && row.top() >= 0 &&
                                row.bottom() < tree_->viewport()->height() &&
                                title->childCount() > 0;
        const int before = opening ? 0 : entries_height();
        if (transition) {
            transition_->prepare(row.bottom() + 1);
        }
        title->setExpanded(opening);
        if (transition) {
            transition_->start(opening ? entries_height() : before, opening);
        }
    }
}

void ToolPanel::store_folded() {
    if (rebuilding_ || searching()) {
        return;
    }
    QStringList folded = folded_;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* group = tree_->topLevelItem(i);
        const QString key = group->data(0, key_role).toString();
        folded.removeAll(key);
        if (!group->isExpanded()) {
            folded << key;
        }
    }
    if (folded != folded_) {
        folded_ = folded;
        if (folded_.isEmpty()) {
            store_.remove(folded_setting);
        } else {
            store_.setValue(folded_setting, folded_);
        }
    }
    tree_->viewport()->update();
}

void ToolPanel::start_search(const QString& text) {
    search_->setFocus(Qt::OtherFocusReason);
    search_->setText(text);
}

QString ToolPanel::pinned_title() const {
    const ToolPanelTree::Pinned pinned = tree_->pinned();
    return pinned.title != nullptr ? pinned.title->text(0) : QString();
}

QString ToolPanel::hint_text() {
    return tr("Enter or a double-click opens a process. Drag one onto the workspace to keep it "
              "as an icon, or onto an image to open it for that image. The context menu makes "
              "it a favourite.");
}

void ToolPanel::set_drag_explanation(const QString& text) {
    drag_explanation_ = text;
    update_explanation();
}

void ToolPanel::update_explanation() {
    // While a row is dragged no tooltip shows: the status line says what letting go does.
    const QString& text = drag_explanation_;
    if (text != explanation_) {
        explanation_ = text;
        emit explanation_changed(explanation_);
    }
}

void ToolPanel::set_expanded(bool expanded) {
    if (expanded == expanded_) {
        return;
    }
    expanded_ = expanded;
    content_->setVisible(expanded);
    emit expanded_changed(expanded);
}

void ToolPanel::focus_search() {
    set_expanded(true);
    search_->setFocus(Qt::ShortcutFocusReason);
    search_->selectAll();
}

void ToolPanel::set_search(const QString& text) { search_->setText(text); }

void ToolPanel::note_used(const CatalogueEntry& entry) {
    recent_.note(entry);
    if (search_->text().trimmed().isEmpty()) {
        // A program may have been set up meanwhile; the look for it is cheap and runs nothing.
        // The row that was current stays current where it is now listed.
        refresh_availability();
    }
}

std::vector<CatalogueEntry> ToolPanel::listed() const {
    std::vector<CatalogueEntry> list;
    for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
        if (const CatalogueEntry entry = entry_of(*it)) {
            list.push_back(entry);
        }
    }
    return list;
}

QStringList ToolPanel::group_titles() const {
    QStringList titles;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        if (tree_->topLevelItem(i)->childCount() > 0) {
            titles << tree_->topLevelItem(i)->text(0);
        }
    }
    return titles;
}

QTreeWidgetItem* ToolPanel::title_row(const QString& title) const {
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        if (tree_->topLevelItem(i)->text(0) == title) {
            return tree_->topLevelItem(i);
        }
    }
    return nullptr;
}

CatalogueEntry ToolPanel::current() const { return entry_of(tree_->currentItem()); }

void ToolPanel::open_current() {
    CatalogueEntry entry = current();
    if (!entry) {
        const std::vector<CatalogueEntry> list = listed();
        if (list.empty()) {
            return;
        }
        entry = list.front();
    }
    emit open_requested(entry);
}

bool ToolPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == search_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Down && !tree_->isHidden()) {
            // Into the list, at the current or first entry.
            tree_->setFocus(Qt::TabFocusReason);
            if (!current()) {
                for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
                    if (entry_of(*it)) {
                        tree_->setCurrentItem(*it);
                        break;
                    }
                }
            }
            return true;
        }
        if (key->key() == Qt::Key_Escape && !search_->text().isEmpty()) {
            search_->clear();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace starbench::app
