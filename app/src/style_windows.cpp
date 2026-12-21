// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of the style that frame the controls: menus and the menu bar, tool bars, the status
// bar, tool tips, splitter handles, size grips and the floating windows of the workspace.

#include "style_controls.h"

#include "icons.h"
#include "minimised_windows.h"
#include "process_symbols.h"
#include "step_feedback.h"
#include "title_bar_contents.h"

#include <QComboBox>
#include <QFontMetrics>
#include <QMdiSubWindow>
#include <QPainter>
#include <QStyleOption>
#include <QWidget>

#include <algorithm>

namespace starbench::app {

using namespace style_paint;

namespace {

constexpr int menu_padding = 8;       // left and right of the text of a menu item
constexpr int menu_shortcut_gap = 28; // between the text and the shortcut
constexpr int menu_arrow = 16;        // room for the chevron of a submenu
constexpr int menu_minimum_width = 120;
constexpr int title_button = 24; // the buttons of a title bar, and where they are hit
constexpr int title_button_gap = 2;
constexpr int title_text_inset = 10;
/// The symbol of a process window's process before its title (title_bar_contents.h), and the
/// room between it and the title.
constexpr int title_symbol_side = 16;
constexpr int title_symbol_gap = 6;

/// The room before the title of the window's bar: the inset, and the symbol where it has one.
int title_left_inset(const QWidget* widget) {
    const bool symbol = !title_symbol_of(widget).isEmpty() || title_progress_of(widget).has_value();
    return title_text_inset + (symbol ? title_symbol_side + title_symbol_gap : 0);
}

bool enabled(const QStyleOption* option) { return (option->state & QStyle::State_Enabled) != 0U; }

/// The width of the column of check marks and icons of a menu, 0 if it has none.
int check_column(const QStyleOptionMenuItem* item) {
    if (!item->menuHasCheckableItems && item->maxIconWidth <= 0) {
        return 0;
    }
    return std::max(item->maxIconWidth, 16) + 8;
}

/// The symbol of a button of a title bar: an icon of the program's set.
enum class WindowSymbol { minimise, maximise, restore, close, shade, unshade, help };

/// The least room of the title of a minimised window, in average characters of its font: with
/// the ellipsis, a few letters of its name stay readable beside its four buttons.
constexpr int minimised_title_characters = 6;

/// Draws the symbol in the middle of rect at 16 pixels (less in a smaller button).
void draw_window_symbol(QPainter* painter, const QRect& rect, WindowSymbol symbol,
                        const QColor& colour) {
    const int side = std::min({16, rect.width(), rect.height()});
    const QRectF box(rect.x() + (rect.width() - side) / 2, rect.y() + (rect.height() - side) / 2,
                     side, side);
    switch (symbol) {
    case WindowSymbol::minimise:
        draw_icon(*painter, Icon::minimise, box, colour);
        break;
    case WindowSymbol::maximise:
        draw_icon(*painter, Icon::maximise, box, colour);
        break;
    case WindowSymbol::restore:
        draw_icon(*painter, Icon::restore, box, colour);
        break;
    case WindowSymbol::close:
        draw_icon(*painter, Icon::close, box, colour);
        break;
    case WindowSymbol::shade:
        draw_icon(*painter, Icon::chevron_up, box, colour);
        break;
    case WindowSymbol::unshade:
        draw_icon(*painter, Icon::chevron_down, box, colour);
        break;
    case WindowSymbol::help:
        // The floating windows of the program never ask for this button; dialogues may.
        draw_icon(*painter, Icon::help, box, colour);
        break;
    }
}

/// A button of a title bar or of the controls of a maximised window: a fill under the pointer,
/// the symbol in secondary text at rest (muted in an inactive window) and in text under the
/// pointer. Close is filled with a tint of the colour of problems, which says what it does
/// without being loud.
void draw_window_button(QPainter* painter, const QRect& rect, WindowSymbol symbol, bool over,
                        bool down, bool active_window) {
    if (symbol == WindowSymbol::close && (over || down)) {
        rounded(painter, rect, 4.0, close_button_colour(down), Qt::transparent);
    } else if (down) {
        rounded(painter, rect, 4.0, quiet_border_colour(), Qt::transparent);
    } else if (over) {
        rounded(painter, rect, 4.0, separator_colour(), Qt::transparent);
    }
    const QColor colour = over || down    ? text_colour()
                          : active_window ? secondary_text_colour()
                                          : muted_text_colour();
    draw_window_symbol(painter, rect, symbol, colour);
}

} // namespace

int StarbenchStyle::window_metric(PixelMetric metric, const QStyleOption* option,
                                  const QWidget* widget) const {
    switch (metric) {
    case PM_MenuBarPanelWidth:
        return 0;
    case PM_MenuBarVMargin:
        return 4;
    case PM_MenuBarHMargin:
        return 6;
    case PM_MenuBarItemSpacing:
        return 2;
    case PM_MenuPanelWidth:
        return 1;
    case PM_MenuHMargin:
    case PM_MenuVMargin:
        return 4;
    case PM_ToolBarFrameWidth:
        return 0;
    case PM_ToolBarItemMargin:
        return 5;
    case PM_ToolBarItemSpacing:
        return tool_bar_item_spacing;
    case PM_ToolBarSeparatorExtent:
        return 13;
    case PM_ToolBarHandleExtent:
        // With the margin before it, room for the grip and a gap to the first button.
        return 7;
    case PM_ToolBarExtensionExtent:
        // Room for the chevron of the button that holds what does not fit into a tool bar.
        return 22;
    case PM_DockWidgetSeparatorExtent:
    case PM_SplitterWidth:
        // A 1 px line; splitters and the main window grab it in a band of 5 px by themselves.
        return 1;
    case PM_TitleBarHeight:
        return std::max(28, (option != nullptr ? option->fontMetrics.height() : 16) + 10);
    case PM_TitleBarButtonSize:
        return title_button;
    case PM_TitleBarButtonIconSize:
        return 16;
    case PM_MdiSubWindowFrameWidth:
        return window_frame_width;
    case PM_MdiSubWindowMinimizedWidth: {
        // As wide as the common width of a minimised window, wider where its font needs it to
        // keep a few letters of the title beside the buttons to restore, maximise and close it
        // and the one that switches its picture (title_bar_rect), in the weight of the active
        // window's title, with the symbol of its process before it where it has one.
        QFont font = widget != nullptr ? widget->font() : QFont();
        font.setWeight(title_weight);
        const QFontMetrics metrics(font);
        const int title = minimised_title_characters * metrics.averageCharWidth() +
                          metrics.horizontalAdvance(QChar(0x2026));
        constexpr int buttons = 4;
        // The symbol takes its room from the title's, but never from its least room.
        return std::max(196, title_left_inset(widget) + title + 6 + buttons * title_button +
                                 (buttons - 1) * title_button_gap + 3);
    }
    default:
        return -1;
    }
}

QSize StarbenchStyle::window_contents_size(ContentsType type, const QStyleOption* option,
                                           const QSize& size, const QWidget* /*widget*/) const {
    switch (type) {
    case CT_MenuItem:
        return menu_item_size(option, size);
    case CT_MenuBarItem:
        return size + QSize(16, 8);
    default:
        return QSize();
    }
}

QSize StarbenchStyle::menu_item_size(const QStyleOption* option, const QSize& size) const {
    const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
    if (item == nullptr) {
        return size;
    }
    const QFontMetrics metrics(item->font);
    if (item->menuItemType == QStyleOptionMenuItem::Separator) {
        if (item->text.isEmpty()) {
            return QSize(std::max(size.width(), 10), 9);
        }
        return QSize(metrics.horizontalAdvance(item->text) + 2 * menu_padding,
                     metrics.height() + 8);
    }
    const qsizetype tab = item->text.indexOf(QLatin1Char('\t'));
    int text_width = size.width();
    if (text_width <= 0) {
        // A list that draws its rows as menu items (the popup of a combo box) passes no size.
        text_width = metrics.horizontalAdvance(tab >= 0 ? item->text.left(tab) : item->text);
    }
    if (item->menuItemType == QStyleOptionMenuItem::DefaultItem) {
        QFont bold = item->font;
        bold.setBold(true);
        text_width += QFontMetrics(bold).horizontalAdvance(item->text) -
                      metrics.horizontalAdvance(item->text);
    }
    int width = text_width + 2 * menu_padding + check_column(item);
    if (tab >= 0) {
        // The menu adds the width of the widest shortcut itself.
        width += menu_shortcut_gap;
    }
    if (item->menuItemType == QStyleOptionMenuItem::SubMenu) {
        width += menu_arrow;
    }
    // The height follows the font (a combo box passes the size of its whole list as size).
    int height = metrics.height() + 6;
    if (!item->icon.isNull()) {
        height = std::max(height, pixelMetric(PM_SmallIconSize, option, nullptr) + 6);
    }
    return QSize(std::max(width, menu_minimum_width), height);
}

bool StarbenchStyle::draw_window_primitive(PrimitiveElement element, const QStyleOption* option,
                                           QPainter* painter, const QWidget* widget) const {
    const QRect r = option->rect;
    switch (element) {
    case PE_PanelMenu:
        painter->fillRect(r, bar_colour());
        return true;
    case PE_FrameMenu:
        painter->save();
        painter->setPen(QPen(quiet_border_colour(), 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(line_rect(r));
        painter->restore();
        return true;
    case PE_PanelMenuBar:
        painter->fillRect(r, bar_colour());
        return true;
    case PE_PanelToolBar:
        return true;
    case PE_IndicatorToolBarSeparator: {
        const QPoint c = r.center();
        if ((option->state & QStyle::State_Horizontal) != 0U) {
            painter->fillRect(QRect(c.x(), c.y() - 10, 1, 20), separator_colour());
        } else {
            painter->fillRect(QRect(c.x() - 10, c.y(), 20, 1), separator_colour());
        }
        return true;
    }
    case PE_IndicatorToolBarHandle: {
        // The grip of the panels' headers, upright beside the buttons of a horizontal bar and
        // turned across a vertical one; bright while the pointer is over it. It lies in the
        // middle of the handle and the margin before it (the handle starts at the margin), so
        // that it keeps a gap to the first button. A bar held in place shows none.
        if (widget != nullptr && widget->property(style_property::grip_held).toBool()) {
            return true;
        }
        const bool hot = widget != nullptr && widget->property(style_property::grip_hot).toBool();
        const QColor ink = hot ? text_colour() : secondary_text_colour();
        const bool horizontal = (option->state & QStyle::State_Horizontal) != 0U;
        const QPoint c = horizontal ? QPoint((r.right() + 1) / 2, r.center().y())
                                    : QPoint(r.center().x(), (r.bottom() + 1) / 2);
        const QRectF box(QPointF(c) - QPointF(8.0, 8.0), QSizeF(16.0, 16.0));
        painter->save();
        if (!horizontal) {
            painter->translate(QPointF(c));
            painter->rotate(90.0);
            painter->translate(-QPointF(c));
        }
        draw_icon(*painter, Icon::grip, box, ink);
        painter->restore();
        return true;
    }
    case PE_PanelStatusBar:
        painter->fillRect(r, bar_colour());
        painter->fillRect(QRect(r.left(), r.top(), r.width(), 1), divider_colour());
        return true;
    case PE_PanelTipLabel:
        painter->fillRect(r, control_colour());
        painter->save();
        painter->setPen(QPen(quiet_border_colour(), 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(line_rect(r));
        painter->restore();
        return true;
    case PE_FrameWindow:
        draw_window_frame(option, painter, widget);
        return true;
    default:
        return false;
    }
}

bool StarbenchStyle::draw_window_control(ControlElement element, const QStyleOption* option,
                                         QPainter* painter, const QWidget* widget) const {
    switch (element) {
    case CE_MenuItem:
        draw_menu_item(option, painter, widget);
        return true;
    case CE_MenuBarItem:
        draw_menu_bar_item(option, painter, widget);
        return true;
    case CE_MenuBarEmptyArea: {
        const QRect r = option->rect;
        painter->fillRect(r, bar_colour());
        painter->fillRect(QRect(r.left(), r.bottom(), r.width(), 1), divider_colour());
        return true;
    }
    case CE_MenuEmptyArea:
        painter->fillRect(option->rect, bar_colour());
        return true;
    case CE_MenuScroller: {
        painter->fillRect(option->rect, bar_colour());
        chevron(painter, option->rect,
                (option->state & QStyle::State_DownArrow) != 0U ? Qt::DownArrow : Qt::UpArrow,
                secondary_text_colour(), 8.0);
        return true;
    }
    case CE_MenuTearoff: {
        painter->fillRect(option->rect, bar_colour());
        QPen pen(quiet_border_colour(), 1.0, Qt::DashLine);
        painter->save();
        painter->setPen(pen);
        const double y = option->rect.center().y() + 0.5;
        painter->drawLine(QPointF(option->rect.left() + 4.0, y),
                          QPointF(option->rect.right() - 4.0, y));
        painter->restore();
        return true;
    }
    case CE_ToolBar:
        draw_tool_bar(option, painter);
        return true;
    case CE_Splitter:
        draw_splitter(option, painter);
        return true;
    case CE_SizeGrip:
        draw_size_grip(option, painter);
        return true;
    default:
        return false;
    }
}

void StarbenchStyle::draw_menu_item(const QStyleOption* option, QPainter* painter,
                                    const QWidget* widget) const {
    const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
    if (item == nullptr) {
        return;
    }
    const QRect r = option->rect;
    painter->fillRect(r, bar_colour());
    if (item->menuItemType == QStyleOptionMenuItem::Separator) {
        if (item->text.isEmpty()) {
            painter->fillRect(QRect(r.left() + 4, r.center().y(), r.width() - 8, 1),
                              separator_colour());
        } else {
            painter->save();
            painter->setFont(item->font);
            painter->setPen(muted_text_colour());
            painter->drawText(r.adjusted(menu_padding, 0, -menu_padding, 0),
                              static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter) |
                                  Qt::TextSingleLine,
                              item->text);
            painter->restore();
        }
        return;
    }
    if (item->menuItemType == QStyleOptionMenuItem::EmptyArea ||
        item->menuItemType == QStyleOptionMenuItem::Margin) {
        return;
    }
    const bool is_enabled = enabled(option);
    const bool selected = (option->state & QStyle::State_Selected) != 0U;
    const bool in_combo = qobject_cast<const QComboBox*>(widget) != nullptr;
    if (selected) {
        // In the popup of a combo box the row spans the list; inset it as in a menu.
        rounded(painter, in_combo ? r.adjusted(4, 1, -4, -1) : r, 4.0, hover_colour(),
                Qt::transparent);
    }
    const QColor text = is_enabled ? text_colour() : disabled_text_colour();
    // The list of a combo box is only as wide as the combo box needs for its text: a narrower
    // column and padding there.
    const int padding = in_combo ? 6 : menu_padding;
    const int column = in_combo ? (check_column(item) > 0 ? 18 : 0) : check_column(item);
    int x = r.left() + padding;

    // The check mark or the icon.
    if (column > 0) {
        const QRect cell(x, r.top(), in_combo ? column - 2 : column - 8, r.height());
        const bool checkable = item->checkType != QStyleOptionMenuItem::NotCheckable;
        if (!item->icon.isNull()) {
            const int size = pixelMetric(PM_SmallIconSize, option, widget);
            // The icon in the colour of the text beside it, which stays the same in the row
            // under the pointer.
            const QIcon::Mode mode = is_enabled ? QIcon::Normal : QIcon::Disabled;
            const QPixmap pixmap =
                item->icon.pixmap(QSize(size, size), painter->device()->devicePixelRatio(), mode,
                                  item->checked ? QIcon::On : QIcon::Off);
            const QRect icon_rect = visualRect(item->direction, r,
                                               QRect(cell.center().x() - size / 2 + 1,
                                                     cell.center().y() - size / 2 + 1, size, size));
            if (checkable && item->checked) {
                rounded(painter, icon_rect.adjusted(-2, -2, 2, 2), 3.0, Qt::transparent,
                        secondary_text_colour());
            }
            painter->drawPixmap(icon_rect, pixmap);
        } else if (checkable && in_combo) {
            // The list of a combo box marks only the current entry.
            if (item->checked) {
                check_mark(
                    painter,
                    QRectF(visualRect(item->direction, r,
                                      QRect(cell.center().x() - 6, cell.center().y() - 6, 14, 14))),
                    text, 1.5);
            }
        } else if (checkable) {
            // A box or a circle shows that the item can be switched, also while it is off.
            const QRect mark = visualRect(
                item->direction, r, QRect(cell.center().x() - 6, cell.center().y() - 6, 14, 14));
            const QColor outline = is_enabled ? border_colour() : quiet_border_colour();
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(QPen(outline, 1.0));
            painter->setBrush(Qt::NoBrush);
            if (item->checkType == QStyleOptionMenuItem::Exclusive) {
                painter->drawEllipse(line_rect(mark));
                if (item->checked) {
                    painter->setPen(Qt::NoPen);
                    painter->setBrush(text);
                    painter->drawEllipse(QRectF(mark).center(), 3.0, 3.0);
                }
            } else {
                painter->drawRoundedRect(line_rect(mark), 2.5, 2.5);
            }
            painter->restore();
            if (item->checked && item->checkType != QStyleOptionMenuItem::Exclusive) {
                check_mark(painter, QRectF(mark), text, 1.5);
            }
        }
        x += column;
    }

    // The text and the shortcut.
    const qsizetype tab = item->text.indexOf(QLatin1Char('\t'));
    const QString label = tab >= 0 ? item->text.left(tab) : item->text;
    const QString shortcut = tab >= 0 ? item->text.mid(tab + 1) : QString();
    const bool submenu = item->menuItemType == QStyleOptionMenuItem::SubMenu;
    const int right = r.right() - padding - (submenu ? menu_arrow : 0);
    int flags = static_cast<int>(Qt::AlignVCenter) | Qt::TextShowMnemonic | Qt::TextDontClip |
                Qt::TextSingleLine;
    if (proxy()->styleHint(SH_UnderlineShortcut, option, widget) == 0) {
        flags |= Qt::TextHideMnemonic;
    }
    painter->save();
    QFont font = item->font;
    if (item->menuItemType == QStyleOptionMenuItem::DefaultItem) {
        font.setBold(true);
    }
    painter->setFont(font);
    if (!shortcut.isEmpty()) {
        painter->setPen(!is_enabled ? disabled_text_colour()
                        : selected  ? secondary_text_colour()
                                    : muted_text_colour());
        const QRect shortcut_rect(x, r.top(), right - x + 1, r.height());
        painter->drawText(visualRect(item->direction, r, shortcut_rect),
                          flags | static_cast<int>(Qt::AlignRight), shortcut);
    }
    painter->setPen(text);
    const QRect text_rect(x, r.top(), right - x + 1, r.height());
    painter->drawText(visualRect(item->direction, r, text_rect),
                      flags | static_cast<int>(Qt::AlignLeft), label);
    painter->restore();

    if (submenu) {
        const QRect arrow(r.right() - menu_padding - menu_arrow + 4, r.top(), menu_arrow,
                          r.height());
        chevron(painter, visualRect(item->direction, r, arrow),
                item->direction == Qt::RightToLeft ? Qt::LeftArrow : Qt::RightArrow,
                is_enabled ? secondary_text_colour() : disabled_text_colour(), 7.0);
    }
}

void StarbenchStyle::draw_menu_bar_item(const QStyleOption* option, QPainter* painter,
                                        const QWidget* widget) const {
    const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
    if (item == nullptr) {
        return;
    }
    const QRect r = option->rect;
    painter->fillRect(r, bar_colour());
    const bool is_enabled = enabled(option);
    if (is_enabled && (option->state & (QStyle::State_Selected | QStyle::State_Sunken)) != 0U) {
        rounded(painter, r, 5.0, hover_colour(), Qt::transparent);
    }
    if (item->text.isEmpty() && !item->icon.isNull()) {
        const int size = pixelMetric(PM_SmallIconSize, option, widget);
        item->icon.paint(painter,
                         QRect(r.center().x() - size / 2, r.center().y() - size / 2, size, size));
        return;
    }
    int flags = static_cast<int>(Qt::AlignCenter) | Qt::TextShowMnemonic | Qt::TextDontClip |
                Qt::TextSingleLine;
    if (proxy()->styleHint(SH_UnderlineShortcut, option, widget) == 0) {
        flags |= Qt::TextHideMnemonic;
    }
    painter->save();
    painter->setPen(is_enabled ? text_colour() : disabled_text_colour());
    painter->drawText(r, flags, item->text);
    painter->restore();
}

void StarbenchStyle::draw_tool_bar(const QStyleOption* option, QPainter* painter) const {
    const auto* bar = qstyleoption_cast<const QStyleOptionToolBar*>(option);
    const QRect r = option->rect;
    if (bar == nullptr || bar->toolBarArea == Qt::NoToolBarArea) {
        // A tool bar inside a panel lies on the panel.
        return;
    }
    painter->fillRect(r, bar_colour());
    switch (bar->toolBarArea) {
    case Qt::TopToolBarArea:
        painter->fillRect(QRect(r.left(), r.bottom(), r.width(), 1), divider_colour());
        break;
    case Qt::BottomToolBarArea:
        painter->fillRect(QRect(r.left(), r.top(), r.width(), 1), divider_colour());
        break;
    case Qt::LeftToolBarArea:
        painter->fillRect(QRect(r.right(), r.top(), 1, r.height()), divider_colour());
        break;
    case Qt::RightToolBarArea:
        painter->fillRect(QRect(r.left(), r.top(), 1, r.height()), divider_colour());
        break;
    default:
        break;
    }
}

void StarbenchStyle::draw_splitter(const QStyleOption* option, QPainter* painter) const {
    const QRect r = option->rect;
    const bool active =
        enabled(option) && (option->state & (QStyle::State_MouseOver | QStyle::State_Sunken)) != 0U;
    const QColor line = active ? border_colour() : divider_colour();
    const bool vertical_line = (option->state & QStyle::State_Horizontal) != 0U;
    if (vertical_line ? r.width() <= 1 : r.height() <= 1) {
        painter->fillRect(r, line);
        return;
    }
    // A handle wider than a line: the panel colour with the line in the middle.
    painter->fillRect(r, panel_colour());
    if (vertical_line) {
        painter->fillRect(QRect(r.center().x(), r.top(), 1, r.height()), line);
    } else {
        painter->fillRect(QRect(r.left(), r.center().y(), r.width(), 1), line);
    }
}

void StarbenchStyle::draw_size_grip(const QStyleOption* option, QPainter* painter) const {
    const auto* grip = qstyleoption_cast<const QStyleOptionSizeGrip*>(option);
    const Qt::Corner corner = grip != nullptr ? grip->corner : Qt::BottomRightCorner;
    const QRect r = option->rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(quiet_border_colour());
    // Six dots in a triangle towards the corner.
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column <= row; ++column) {
            double dx = r.right() - 2.5 - 4.0 * column;
            double dy = r.bottom() - 2.5 - 4.0 * (2 - row);
            if (corner == Qt::BottomLeftCorner || corner == Qt::TopLeftCorner) {
                dx = r.left() + (r.right() - dx);
            }
            if (corner == Qt::TopLeftCorner || corner == Qt::TopRightCorner) {
                dy = r.top() + (r.bottom() - dy);
            }
            painter->drawEllipse(QPointF(dx, dy), 1.0, 1.0);
        }
    }
    painter->restore();
}

QRect StarbenchStyle::title_bar_rect(const QStyleOptionComplex* option, SubControl sub,
                                     const QWidget* widget) const {
    const auto* bar = qstyleoption_cast<const QStyleOptionTitleBar*>(option);
    if (bar == nullptr) {
        return QProxyStyle::subControlRect(CC_TitleBar, option, sub, widget);
    }
    const QRect r = bar->rect;
    const Qt::WindowFlags flags = bar->titleBarFlags;
    const bool minimised = (bar->titleBarState & Qt::WindowMinimized) != 0;
    const bool maximised = (bar->titleBarState & Qt::WindowMaximized) != 0;
    // The buttons from the right: close, maximise or restore, minimise or restore, shade or
    // unshade, help; on a minimised window with a picture the button that switches it
    // (MinimisedWindows::face_button), left of the others.
    struct Slot {
        SubControl control;
        bool present;
    };
    const bool can_maximise = (flags & Qt::WindowMaximizeButtonHint) != 0;
    const bool can_minimise = (flags & Qt::WindowMinimizeButtonHint) != 0;
    const bool can_shade = (flags & Qt::WindowShadeButtonHint) != 0;
    const Slot order[] = {
        {SC_TitleBarCloseButton, (flags & Qt::WindowSystemMenuHint) != 0},
        {maximised ? SC_TitleBarNormalButton : SC_TitleBarMaxButton, can_maximise},
        {minimised ? SC_TitleBarNormalButton : SC_TitleBarMinButton, can_minimise},
        {minimised ? SC_TitleBarUnshadeButton : SC_TitleBarShadeButton, can_shade},
        {SC_TitleBarContextHelpButton, (flags & Qt::WindowContextHelpButtonHint) != 0},
        {MinimisedWindows::face_button,
         minimised && MinimisedWindows::face_button_state(widget).has_value()},
    };
    const int top = r.top() + (r.height() - title_button) / 2;
    int right = r.right() - 3;
    int leftmost = r.right() + 1;
    QRect result;
    for (const Slot& slot : order) {
        if (!slot.present) {
            continue;
        }
        const QRect button(right - title_button + 1, top, title_button, title_button);
        if (slot.control == sub && result.isNull()) {
            result = button;
        }
        leftmost = button.left();
        right = button.left() - 1 - title_button_gap;
    }
    switch (sub) {
    case SC_TitleBarLabel:
        if ((flags & (Qt::WindowTitleHint | Qt::WindowSystemMenuHint)) != 0) {
            // After the symbol of a process window's process where it has one.
            const int inset = title_bar_contents_of(widget) != nullptr ? title_text_inset
                                                                       : title_left_inset(widget);
            result = QRect(r.left() + inset, r.top(),
                           std::max(0, leftmost - 6 - (r.left() + inset)), r.height());
        }
        break;
    case SC_TitleBarSysMenu:
        // No window icon: the title stands alone.
        return QRect();
    default:
        break;
    }
    return visualRect(bar->direction, r, result);
}

QStyle::SubControl StarbenchStyle::hitTestComplexControl(ComplexControl control,
                                                         const QStyleOptionComplex* option,
                                                         const QPoint& point,
                                                         const QWidget* widget) const {
    // The button of a minimised window's picture is a part of the bar only this style has.
    if (control == CC_TitleBar &&
        title_bar_rect(option, MinimisedWindows::face_button, widget).contains(point)) {
        return MinimisedWindows::face_button;
    }
    return QProxyStyle::hitTestComplexControl(control, option, point, widget);
}

namespace {

/// The accent tones of a window's frame: the accent (a selected minimised window, the line along
/// the top of the active window) and the muted accent (the frame of the active window). A window
/// of the workspace (an image window, a minimised window) lies on the workspace grey and takes
/// the tones for it; a floating window keeps those of the theme.
struct FrameColours {
    QColor accent;
    QColor muted;
};

FrameColours frame_colours(const QWidget* widget) {
    if (qobject_cast<const QMdiSubWindow*>(widget) != nullptr) {
        return {workspace_accent_colour(), workspace_muted_accent_colour()};
    }
    return {accent_colour(), muted_accent_colour()};
}

} // namespace

void StarbenchStyle::draw_title_bar(const QStyleOptionComplex* option, QPainter* painter,
                                    const QWidget* widget) const {
    const auto* bar = qstyleoption_cast<const QStyleOptionTitleBar*>(option);
    if (bar == nullptr) {
        return;
    }
    const QRect r = bar->rect;
    const bool active =
        (bar->state & QStyle::State_Active) != 0U || (bar->titleBarState & Qt::WindowActive) != 0;
    // A selected minimised window (MinimisedWindows): the fill of a selected row and a frame in
    // the accent colour, as a selected process icon has.
    const bool selected = MinimisedWindows::selected_state(widget);
    painter->fillRect(r, selected ? selection_colour(title_bar_colour()) : title_bar_colour());
    // The window's frame along the title bar, and the divider to the contents below it.
    const FrameColours colours = frame_colours(widget);
    const QColor frame = selected ? colours.accent : active ? colours.muted : window_frame_colour();
    const int w = window_frame_width;
    painter->fillRect(QRect(r.left(), r.top(), r.width(), w), frame);
    painter->fillRect(QRect(r.left(), r.top(), w, r.height()), frame);
    painter->fillRect(QRect(r.right() - w + 1, r.top(), w, r.height()), frame);
    painter->fillRect(QRect(r.left() + w, r.bottom(), r.width() - 2 * w, 1), divider_colour());
    if (active) {
        // The active window: a line of the accent along the top edge (form as well as colour,
        // with the brighter title in the title weight).
        painter->fillRect(QRect(r.left(), r.top(), r.width(), 2), colours.accent);
    }

    // A window that shows contents of its own in the bar (title_bar_contents.h) shows them in
    // place of the title, except while minimised or shaded, where its title stands for it.
    const TitleBarContents* contents = title_bar_contents_of(widget);
    if (contents != nullptr && (bar->titleBarState & Qt::WindowMinimized) == 0 &&
        (bar->subControls & SC_TitleBarLabel) != 0U) {
        painter->save();
        painter->setFont(widget->font());
        paint_title_bar(*painter, *contents, title_bar_rect(option, SC_TitleBarLabel, widget),
                        active);
        painter->restore();
    } else if ((bar->subControls & SC_TitleBarLabel) != 0U) {
        const QRect label = title_bar_rect(option, SC_TitleBarLabel, widget);
        painter->save();
        const QString symbol = title_symbol_of(widget);
        const auto progress = title_progress_of(widget);
        if (progress && label.width() > 0) {
            // A step of the window runs: its progress in the place of the symbol
            // (step_feedback.h).
            const QRect box(r.left() + title_text_inset,
                            r.top() + 1 + (r.height() - 1 - title_symbol_side) / 2,
                            title_symbol_side, title_symbol_side);
            paint_progress_ring(*painter,
                                QRectF(visualRect(bar->direction, r, box)).adjusted(1, 1, -1, -1),
                                progress->fraction, progress->angle, frame_colours(widget).accent,
                                separator_colour(), 2.0);
        } else if (!symbol.isEmpty() && label.width() > 0) {
            // The process's symbol before the title, quieter than the title: secondary in the
            // active window, muted in the others.
            const QRect box(r.left() + title_text_inset,
                            r.top() + 1 + (r.height() - 1 - title_symbol_side) / 2,
                            title_symbol_side, title_symbol_side);
            draw_process_symbol(*painter, symbol.toStdString(),
                                QRectF(visualRect(bar->direction, r, box)),
                                selected ? selected_text_colour()
                                : active ? secondary_text_colour()
                                         : muted_text_colour());
        }
        QFont font = painter->font();
        font.setWeight(active ? title_weight : QFont::Normal);
        painter->setFont(font);
        painter->setPen(selected ? selected_text_colour()
                        : active ? text_colour()
                                 : secondary_text_colour());
        const QString text =
            QFontMetrics(font).elidedText(bar->text, Qt::ElideRight, label.width());
        painter->drawText(label.adjusted(0, 1, 0, 0),
                          static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter) | Qt::TextSingleLine,
                          text);
        painter->restore();
    }

    const struct {
        SubControl control;
        WindowSymbol symbol;
    } buttons[] = {
        {SC_TitleBarMinButton, WindowSymbol::minimise},
        {SC_TitleBarMaxButton, WindowSymbol::maximise},
        {SC_TitleBarNormalButton, WindowSymbol::restore},
        {SC_TitleBarCloseButton, WindowSymbol::close},
        {SC_TitleBarShadeButton, WindowSymbol::shade},
        {SC_TitleBarUnshadeButton, WindowSymbol::unshade},
        {SC_TitleBarContextHelpButton, WindowSymbol::help},
    };
    for (const auto& button : buttons) {
        if ((bar->subControls & button.control) == 0U) {
            continue;
        }
        const QRect rect = title_bar_rect(option, button.control, widget);
        if (!rect.isValid()) {
            continue;
        }
        const bool hot = (bar->activeSubControls & button.control) != 0U;
        draw_window_button(painter, rect, button.symbol,
                           hot && (bar->state & QStyle::State_MouseOver) != 0U,
                           hot && (bar->state & QStyle::State_Sunken) != 0U, active);
    }
    // The button of a minimised window's picture: folds the picture away to the bar, or unfolds
    // it again, as the shade buttons fold a window. The floating window gives it as the active
    // part while the pointer is over it or it is pressed, as for its own buttons; the parts it
    // knows are bits, this one is not.
    if (const std::optional<bool> shown = MinimisedWindows::face_button_state(widget)) {
        const QRect rect = title_bar_rect(option, MinimisedWindows::face_button, widget);
        if (rect.isValid()) {
            const bool hot = bar->activeSubControls == MinimisedWindows::face_button;
            draw_window_button(painter, rect, *shown ? WindowSymbol::shade : WindowSymbol::unshade,
                               hot && (bar->state & QStyle::State_MouseOver) != 0U,
                               hot && (bar->state & QStyle::State_Sunken) != 0U, active);
        }
    }
}

void StarbenchStyle::draw_window_frame(const QStyleOption* option, QPainter* painter,
                                       const QWidget* widget) const {
    const bool active = (option->state & QStyle::State_Active) != 0U;
    painter->save();
    // Filled bands instead of a pen, so that the frame is whole pixels at any width. A selected
    // minimised window is framed in the accent colour all round, its picture too.
    const FrameColours colours = frame_colours(widget);
    const QColor frame = MinimisedWindows::selected_state(widget) ? colours.accent
                         : active                                 ? colours.muted
                                                                  : window_frame_colour();
    const QRect r = option->rect;
    const int w = window_frame_width;
    painter->fillRect(QRect(r.left(), r.top(), r.width(), w), frame);
    painter->fillRect(QRect(r.left(), r.bottom() - w + 1, r.width(), w), frame);
    painter->fillRect(QRect(r.left(), r.top(), w, r.height()), frame);
    painter->fillRect(QRect(r.right() - w + 1, r.top(), w, r.height()), frame);
    painter->restore();
}

void StarbenchStyle::draw_mdi_controls(const QStyleOptionComplex* option, QPainter* painter) const {
    const struct {
        SubControl control;
        WindowSymbol symbol;
    } buttons[] = {
        {SC_MdiMinButton, WindowSymbol::minimise},
        {SC_MdiNormalButton, WindowSymbol::restore},
        {SC_MdiCloseButton, WindowSymbol::close},
    };
    for (const auto& button : buttons) {
        if ((option->subControls & button.control) == 0U) {
            continue;
        }
        const QRect rect =
            QProxyStyle::subControlRect(CC_MdiControls, option, button.control, nullptr);
        const bool hot = (option->activeSubControls & button.control) != 0U;
        draw_window_button(painter, rect, button.symbol,
                           hot && (option->state & QStyle::State_MouseOver) != 0U,
                           hot && (option->state & QStyle::State_Sunken) != 0U, true);
    }
}

} // namespace starbench::app
