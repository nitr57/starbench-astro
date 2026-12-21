// SPDX-License-Identifier: GPL-3.0-or-later

#include "style_controls.h"

#include "icons.h"
#include "section_title.h"
#include "spacing.h"
#include "title_bar_contents.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QFontMetrics>
#include <QGroupBox>
#include <QHeaderView>
#include <QImage>
#include <QLineEdit>
#include <QMdiArea>
#include <QMenuBar>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSlider>
#include <QSplitterHandle>
#include <QStatusBar>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTabBar>
#include <QToolBar>
#include <QToolButton>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <limits>

namespace starbench::app {

using namespace style_paint;

namespace {

// Sizes in device-independent pixels.
constexpr double control_radius = 5.0;
constexpr double tool_radius = 6.0;
constexpr int indicator_box = 16;  // check box and radio button
constexpr int indicator_room = 20; // with the room for the focus ring around it
constexpr int switch_width = 28;   // the pill of a switch
constexpr int switch_height = 16;
constexpr int scroll_bar_extent = 10;
constexpr int scroll_bar_handle = 6; // thickness of the handle at rest
constexpr int slider_handle = 14;
constexpr int slider_groove = 4;
constexpr int slider_thickness = 20;
constexpr int slider_inset = 2; // room for the focus ring at the ends of the travel
constexpr int spin_button_width = 18;
constexpr int combo_arrow_width = 20;
constexpr int field_padding = 6;  // left of the text in fields
constexpr int menu_indicator = 8; // the chevron of a tool button that opens a menu

/// The property set on the viewport of a frameless item view to remember that the style gave
/// it the panel colour.
constexpr char panel_view_property[] = "starbench_panel_view";

bool enabled(const QStyleOption* option) { return (option->state & QStyle::State_Enabled) != 0U; }

bool hovered(const QStyleOption* option) {
    return enabled(option) && (option->state & QStyle::State_MouseOver) != 0U;
}

bool pressed(const QStyleOption* option) {
    return enabled(option) && (option->state & QStyle::State_Sunken) != 0U;
}

/// Keyboard focus: the control has the focus and the user moves it with the keyboard.
bool keyboard_focus(const QStyleOption* option) {
    return enabled(option) && (option->state & QStyle::State_HasFocus) != 0U &&
           (option->state & QStyle::State_KeyboardFocusChange) != 0U;
}

/// Focus of a text field: shown whenever it has the focus, since the caret goes there.
bool field_focus(const QStyleOption* option) {
    return enabled(option) && (option->state & QStyle::State_HasFocus) != 0U;
}

/// The colour of the 1 px border of a control in its state.
QColor border_for(const QStyleOption* option, bool focus) {
    if (focus) {
        return focus_colour();
    }
    if (hovered(option)) {
        return border_colour();
    }
    return quiet_border_colour();
}

/// The surface a control lies on: the bar colour in tool bars and the status bar, the panel
/// colour elsewhere.
QColor surface_of(const QWidget* widget) {
    for (const QWidget* w = widget != nullptr ? widget->parentWidget() : nullptr; w != nullptr;
         w = w->parentWidget()) {
        if (qobject_cast<const QToolBar*>(w) != nullptr ||
            qobject_cast<const QMenuBar*>(w) != nullptr ||
            qobject_cast<const QStatusBar*>(w) != nullptr) {
            return bar_colour();
        }
        if (w->isWindow()) {
            break;
        }
    }
    return panel_colour();
}

/// The colour of an arrow or chevron in the state of its control.
QColor symbol_colour(const QStyleOption* option, const QWidget* widget) {
    if (!enabled(option)) {
        return disabled_text_colour();
    }
    if (const auto* button = qobject_cast<const QPushButton*>(widget);
        button != nullptr && button_look_of(button) == ButtonLook::primary) {
        return on_accent_colour();
    }
    if ((option->state & (QStyle::State_MouseOver | QStyle::State_Sunken | QStyle::State_On)) !=
        0U) {
        return text_colour();
    }
    return secondary_text_colour();
}

/// A copy of a pixmap with every pixel moved by the share towards the emphasis of the theme,
/// white in the dark theme and black in the light one (premultiplied alpha is kept).
QPixmap brightened(const QPixmap& pixmap, double share) {
    QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QColor emphasis(theme_tones(theme()).emphasis);
    for (int y = 0; y < image.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = line[x];
            const int a = qAlpha(p);
            const auto towards = [a, share](int c, int target) {
                // The target premultiplied by the pixel's alpha.
                const int t = target * a / 255;
                return static_cast<int>(std::lround(c + (t - c) * share));
            };
            line[x] = qRgba(towards(qRed(p), emphasis.red()), towards(qGreen(p), emphasis.green()),
                            towards(qBlue(p), emphasis.blue()), a);
        }
    }
    QPixmap result = QPixmap::fromImage(image);
    result.setDevicePixelRatio(pixmap.devicePixelRatio());
    return result;
}

/// A copy of a pixmap with every channel scaled by the factor, at most to the pixel's alpha
/// (premultiplied alpha is kept).
QPixmap scaled_channels(const QPixmap& pixmap, double factor) {
    QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < image.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = line[x];
            const int a = qAlpha(p);
            const auto scaled = [a, factor](int c) {
                return std::min(a, static_cast<int>(std::lround(c * factor)));
            };
            line[x] = qRgba(scaled(qRed(p)), scaled(qGreen(p)), scaled(qBlue(p)), a);
        }
    }
    QPixmap result = QPixmap::fromImage(image);
    result.setDevicePixelRatio(pixmap.devicePixelRatio());
    return result;
}

/// A grey, faded copy of a pixmap for disabled icons.
QPixmap faded(const QPixmap& pixmap) {
    QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < image.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = line[x];
            const int grey = qGray(p);
            const auto scaled = [](int c) { return static_cast<int>(std::lround(c * 0.45)); };
            line[x] = qRgba(scaled(grey), scaled(grey), scaled(grey), scaled(qAlpha(p)));
        }
    }
    QPixmap result = QPixmap::fromImage(image);
    result.setDevicePixelRatio(pixmap.devicePixelRatio());
    return result;
}

/// The rectangle of the given size centred in rect.
QRect centred(const QRect& rect, int width, int height) {
    return QRect(rect.x() + (rect.width() - width) / 2, rect.y() + (rect.height() - height) / 2,
                 width, height);
}

/// Whether a tool button is a disclosure header: it shows its state by the direction of its
/// arrow, so its checked state is not drawn as a fill.
bool is_disclosure(const QStyleOptionToolButton* option) {
    return option != nullptr && (option->features & QStyleOptionToolButton::Arrow) != 0U &&
           option->arrowType != Qt::NoArrow && (option->toolButtonStyle != Qt::ToolButtonIconOnly);
}

} // namespace

// --- Helpers shared with style_windows.cpp ---------------------------------------------------

ButtonLook button_look_of(const QWidget* widget) {
    if (widget == nullptr) {
        return ButtonLook::normal;
    }
    const QVariant value = widget->property(style_property::button_look);
    if (!value.isValid()) {
        return ButtonLook::normal;
    }
    switch (value.toInt()) {
    case static_cast<int>(ButtonLook::primary):
        return ButtonLook::primary;
    case static_cast<int>(ButtonLook::quiet):
        return ButtonLook::quiet;
    default:
        return ButtonLook::normal;
    }
}

bool has_switch_look_property(const QWidget* widget) {
    return widget != nullptr && widget->property(style_property::switch_look).toBool();
}

namespace style_paint {

QRectF line_rect(const QRect& rect) { return QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5); }

void rounded(QPainter* painter, const QRect& rect, double radius, const QColor& fill,
             const QColor& border) {
    if (rect.width() <= 0 || rect.height() <= 0) {
        return;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    if (border.alpha() > 0) {
        painter->setPen(QPen(border, 1.0));
        painter->setBrush(fill.alpha() > 0 ? QBrush(fill) : QBrush(Qt::NoBrush));
        const double r = std::max(0.0, radius - 0.5);
        painter->drawRoundedRect(line_rect(rect), r, r);
    } else if (fill.alpha() > 0) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(rect), radius, radius);
    }
    painter->restore();
}

void chevron(QPainter* painter, const QRectF& rect, Qt::ArrowType arrow, const QColor& colour,
             double size, double width) {
    const double s = std::min({size, rect.width() - 2.0, rect.height() - 2.0});
    if (s <= 1.0 || arrow == Qt::NoArrow) {
        return;
    }
    const QPointF c = rect.center();
    const double h = s / 2.0;
    const double q = s / 4.0;
    QPolygonF points;
    switch (arrow) {
    case Qt::UpArrow:
        points << QPointF(c.x() - h, c.y() + q) << QPointF(c.x(), c.y() - q)
               << QPointF(c.x() + h, c.y() + q);
        break;
    case Qt::DownArrow:
        points << QPointF(c.x() - h, c.y() - q) << QPointF(c.x(), c.y() + q)
               << QPointF(c.x() + h, c.y() - q);
        break;
    case Qt::LeftArrow:
        points << QPointF(c.x() + q, c.y() - h) << QPointF(c.x() - q, c.y())
               << QPointF(c.x() + q, c.y() + h);
        break;
    case Qt::RightArrow:
    default:
        points << QPointF(c.x() - q, c.y() - h) << QPointF(c.x() + q, c.y())
               << QPointF(c.x() - q, c.y() + h);
        break;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPolyline(points);
    painter->restore();
}

void check_mark(QPainter* painter, const QRectF& rect, const QColor& colour, double width) {
    const double x = rect.x();
    const double y = rect.y();
    const double w = rect.width();
    const double h = rect.height();
    QPolygonF points;
    points << QPointF(x + 0.24 * w, y + 0.52 * h) << QPointF(x + 0.42 * w, y + 0.70 * h)
           << QPointF(x + 0.76 * w, y + 0.32 * h);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPolyline(points);
    painter->restore();
}

QColor view_surface(const QStyleOption* option, const QWidget* widget) {
    for (const QWidget* w = widget; w != nullptr; w = w->parentWidget()) {
        if (const auto* area = qobject_cast<const QAbstractScrollArea*>(w)) {
            const QWidget* viewport = area->viewport();
            return viewport->palette().color(viewport->backgroundRole());
        }
        if (w->isWindow()) {
            break;
        }
    }
    return option->palette.color(QPalette::Base);
}

} // namespace style_paint

// --- The style -------------------------------------------------------------------------------

StarbenchStyle::StarbenchStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {
    setObjectName(QStringLiteral("starbench"));
}

void StarbenchStyle::polish(QWidget* widget) {
    QProxyStyle::polish(widget);
    if (qobject_cast<QAbstractButton*>(widget) != nullptr ||
        qobject_cast<QComboBox*>(widget) != nullptr ||
        qobject_cast<QAbstractSpinBox*>(widget) != nullptr ||
        qobject_cast<QAbstractSlider*>(widget) != nullptr ||
        qobject_cast<QLineEdit*>(widget) != nullptr || qobject_cast<QTabBar*>(widget) != nullptr ||
        qobject_cast<QHeaderView*>(widget) != nullptr ||
        qobject_cast<QSplitterHandle*>(widget) != nullptr ||
        qobject_cast<QGroupBox*>(widget) != nullptr) {
        widget->setAttribute(Qt::WA_Hover, true);
    }
    if (auto* view = qobject_cast<QAbstractItemView*>(widget)) {
        view->viewport()->setAttribute(Qt::WA_Hover, true);
        // A list without a frame is part of a panel and lies on the panel colour; lists with a
        // frame are fields.
        const bool in_popup = widget->window() != nullptr &&
                              (widget->window()->windowFlags() & Qt::Popup) == Qt::Popup;
        if (view->frameShape() == QFrame::NoFrame && !in_popup) {
            view->viewport()->setBackgroundRole(QPalette::Window);
            view->viewport()->setProperty(panel_view_property, true);
        }
    }
    if (auto* area = qobject_cast<QMdiArea*>(widget)) {
        // The workspace is told apart from the panels by its brightness, not by a frame.
        area->setFrameShape(QFrame::NoFrame);
    }
    if (widget->inherits("QTipLabel")) {
        // A tooltip takes its colours from a palette of its own, which the desktop's theme puts
        // back to its own colours whenever it changes (also once at the start, on some
        // desktops): dark text on the dark panel the style draws. Each tooltip is given the
        // program's colours itself, which a later change of the theme does not undo.
        QPalette palette = widget->palette();
        for (const QPalette::ColorRole role :
             {QPalette::ToolTipText, QPalette::WindowText, QPalette::Text}) {
            palette.setColor(role, text_colour());
        }
        for (const QPalette::ColorRole role : {QPalette::ToolTipBase, QPalette::Window}) {
            palette.setColor(role, control_colour());
        }
        widget->setPalette(palette);
    }
}

void StarbenchStyle::unpolish(QWidget* widget) {
    if (auto* view = qobject_cast<QAbstractItemView*>(widget)) {
        if (view->viewport()->property(panel_view_property).toBool()) {
            view->viewport()->setBackgroundRole(QPalette::Base);
            view->viewport()->setProperty(panel_view_property, QVariant());
        }
    }
    QProxyStyle::unpolish(widget);
}

int StarbenchStyle::pixelMetric(PixelMetric metric, const QStyleOption* option,
                                const QWidget* widget) const {
    switch (metric) {
    case PM_DefaultFrameWidth:
    case PM_SpinBoxFrameWidth:
    case PM_ComboBoxFrameWidth:
        return 1;
    case PM_ButtonShiftHorizontal:
    case PM_ButtonShiftVertical:
    case PM_ButtonDefaultIndicator:
        return 0;
    case PM_MenuButtonIndicator:
        return 18;
    case PM_IndicatorWidth:
        return has_switch_look_property(widget) ? switch_width + 4 : indicator_room;
    case PM_IndicatorHeight:
        return has_switch_look_property(widget) ? switch_height + 4 : indicator_room;
    case PM_ExclusiveIndicatorWidth:
    case PM_ExclusiveIndicatorHeight:
        return indicator_room;
    case PM_CheckBoxLabelSpacing:
    case PM_RadioButtonLabelSpacing:
        return 4;
    case PM_ScrollBarExtent:
        return scroll_bar_extent;
    case PM_ScrollBarSliderMin:
        return 24;
    case PM_ScrollView_ScrollBarSpacing:
    case PM_ScrollView_ScrollBarOverlap:
        return 0;
    case PM_SliderThickness:
        return slider_thickness;
    case PM_SliderLength:
    case PM_SliderControlThickness:
        return slider_handle;
    case PM_SliderTickmarkOffset:
        return 4;
    case PM_SliderSpaceAvailable:
        if (const auto* slider = qstyleoption_cast<const QStyleOptionSlider*>(option)) {
            const int length = slider->orientation == Qt::Horizontal ? slider->rect.width()
                                                                     : slider->rect.height();
            return std::max(0, length - 2 * slider_inset - slider_handle);
        }
        return 0;
    case PM_ProgressBarChunkWidth:
        return 1;
    case PM_TabBarTabHSpace:
        return 24;
    case PM_TabBarTabVSpace:
        return 12;
    case PM_HeaderMargin:
        return 6;
    case PM_FocusFrameHMargin:
    case PM_FocusFrameVMargin:
        return 2;
    case PM_ToolTipLabelFrameWidth:
        return 6;
    case PM_LayoutLeftMargin:
    case PM_LayoutTopMargin:
    case PM_LayoutRightMargin:
    case PM_LayoutBottomMargin:
        // A layout without margins of its own: a window's or a dialog's margin, or the padding
        // of a panel inside one (spacing.h).
        return widget != nullptr && widget->isWindow() ? spacing::window_margin
                                                       : spacing::panel_padding;
    case PM_LayoutHorizontalSpacing:
    case PM_LayoutVerticalSpacing:
        return spacing::related;
    default:
        break;
    }
    if (const int value = window_metric(metric, option, widget); value >= 0) {
        return value;
    }
    return QProxyStyle::pixelMetric(metric, option, widget);
}

int StarbenchStyle::styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                              QStyleHintReturn* returned) const {
    switch (hint) {
    case SH_ItemView_ShowDecorationSelected:
    case SH_TitleBar_NoBorder:
    case SH_TitleBar_AutoRaise:
    case SH_TitleBar_ShowToolTipsOnButtons:
    case SH_Menu_MouseTracking:
    case SH_MenuBar_MouseTracking:
    case SH_ScrollBar_MiddleClickAbsolutePosition:
        return 1;
    case SH_ItemView_ChangeHighlightOnFocus:
    case SH_DitherDisabledText:
    case SH_EtchDisabledText:
    case SH_ScrollBar_LeftClickAbsolutePosition:
    case SH_Menu_AllowActiveAndDisabled:
        return 0;
    case SH_ToolTip_Mask:
    case SH_WindowFrame_Mask:
    case SH_Menu_Mask:
        return 0;
    case SH_Workspace_FillSpaceOnMaximize:
        // A maximised window that shows contents in its title bar keeps the bar.
        if (title_bar_contents_of(widget) != nullptr) {
            return 1;
        }
        return QProxyStyle::styleHint(hint, option, widget, returned);
    default:
        return QProxyStyle::styleHint(hint, option, widget, returned);
    }
}

QSize StarbenchStyle::sizeFromContents(ContentsType type, const QStyleOption* option,
                                       const QSize& size, const QWidget* widget) const {
    switch (type) {
    case CT_PushButton: {
        const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
        QSize result = size;
        if (button != nullptr && !button->text.isEmpty() &&
            button_look_of(widget) == ButtonLook::primary) {
            // The label is drawn semibold; room for the wider text.
            QFont bold = widget != nullptr ? widget->font() : QFont();
            bold.setWeight(QFont::DemiBold);
            const int plain = option->fontMetrics.horizontalAdvance(button->text);
            const int wide = QFontMetrics(bold).horizontalAdvance(button->text);
            result.rwidth() += std::max(0, wide - plain);
        }
        const bool has_text = button != nullptr && !button->text.isEmpty();
        const int padding = has_text ? 12 : 6;
        result += QSize(2 * padding, 10);
        if (has_text) {
            result.setWidth(std::max(result.width(), 64));
        }
        return result;
    }
    case CT_LineEdit: {
        const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
        if (frame == nullptr || frame->lineWidth <= 0) {
            return size;
        }
        return size +
               QSize(2 * frame->lineWidth + 2 * (field_padding - 2), 2 * frame->lineWidth + 6);
    }
    case CT_SpinBox: {
        const auto* spin = qstyleoption_cast<const QStyleOptionSpinBox*>(option);
        const int frame = spin != nullptr && spin->frame ? 1 : 0;
        const bool buttons = spin != nullptr && spin->buttonSymbols != QAbstractSpinBox::NoButtons;
        return size + QSize(2 * frame + field_padding + 4 + (buttons ? spin_button_width : 0),
                            2 * frame + 6);
    }
    case CT_ComboBox: {
        const auto* combo = qstyleoption_cast<const QStyleOptionComboBox*>(option);
        const int frame = combo != nullptr && combo->frame ? 1 : 0;
        return size + QSize(2 * frame + field_padding + 6 + combo_arrow_width, 2 * frame + 6);
    }
    case CT_ToolButton: {
        const auto* tool = qstyleoption_cast<const QStyleOptionToolButton*>(option);
        QSize result = size;
        const bool text = tool != nullptr && tool->toolButtonStyle != Qt::ToolButtonIconOnly &&
                          !tool->text.isEmpty();
        // Tool bars give their buttons room (a 20 px icon in a 30 px button); elsewhere tool
        // buttons sit in rows of panels and stay compact. QToolButton already adds the width
        // of two spaces to its text.
        const bool in_bar =
            widget != nullptr && qobject_cast<const QToolBar*>(widget->parentWidget()) != nullptr;
        if (text) {
            result += QSize(4, 8);
        } else {
            result += in_bar ? QSize(10, 10) : QSize(6, 6);
        }
        if (tool != nullptr && (tool->features & QStyleOptionToolButton::HasMenu) != 0U &&
            (tool->features & QStyleOptionToolButton::MenuButtonPopup) == 0U) {
            result.rwidth() += menu_indicator;
        }
        return result;
    }
    case CT_ItemViewItem:
        return QProxyStyle::sizeFromContents(type, option, size, widget) + QSize(0, 4);
    case CT_TabBarTab:
        return QProxyStyle::sizeFromContents(type, option, size, widget);
    default:
        break;
    }
    if (const QSize window_size = window_contents_size(type, option, size, widget);
        window_size.isValid()) {
        return window_size;
    }
    return QProxyStyle::sizeFromContents(type, option, size, widget);
}

QRect StarbenchStyle::subControlRect(ComplexControl control, const QStyleOptionComplex* option,
                                     SubControl sub, const QWidget* widget) const {
    switch (control) {
    case CC_ScrollBar:
        return scroll_bar_rect(option, sub);
    case CC_Slider:
        return slider_rect(option, sub);
    case CC_SpinBox:
        return spin_box_rect(option, sub);
    case CC_ComboBox:
        return combo_box_rect(option, sub);
    case CC_TitleBar:
        return title_bar_rect(option, sub, widget);
    case CC_GroupBox:
        return group_box_rect(option, sub, widget);
    default:
        return QProxyStyle::subControlRect(control, option, sub, widget);
    }
}

QRect StarbenchStyle::group_box_rect(const QStyleOptionComplex* option, SubControl sub,
                                     const QWidget* widget) const {
    QRect rect = QProxyStyle::subControlRect(CC_GroupBox, option, sub, widget);
    const auto* box = qstyleoption_cast<const QStyleOptionGroupBox*>(option);
    if (sub != SC_GroupBoxLabel || box == nullptr || box->text.isEmpty()) {
        return rect;
    }
    // draw_group_box writes the title semi-bold, while the base style measures it in the
    // regular weight: the label is widened by the difference, so that a long title is not cut
    // off at its end, within the box.
    QFont font = widget != nullptr ? widget->font() : QFont();
    font.setWeight(QFont::DemiBold);
    QString text = box->text;
    text.remove(QLatin1Char('&'));
    const int extra =
        QFontMetrics(font).horizontalAdvance(text) - box->fontMetrics.horizontalAdvance(text);
    if (extra > 0) {
        rect.setRight(std::min(rect.right() + extra, box->rect.right()));
    }
    return rect;
}

QRect StarbenchStyle::subElementRect(SubElement element, const QStyleOption* option,
                                     const QWidget* widget) const {
    switch (element) {
    case SE_LineEditContents: {
        const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
        const int width = frame != nullptr ? frame->lineWidth : 0;
        if (width <= 0) {
            return option->rect;
        }
        return option->rect.adjusted(width + field_padding - 2, width, -(width + field_padding - 2),
                                     -width);
    }
    case SE_PushButtonFocusRect:
        return option->rect;
    case SE_ProgressBarGroove:
    case SE_ProgressBarContents:
        return option->rect;
    default:
        return QProxyStyle::subElementRect(element, option, widget);
    }
}

QIcon StarbenchStyle::standardIcon(StandardPixmap pixmap, const QStyleOption* option,
                                   const QWidget* widget) const {
    switch (pixmap) {
    case SP_ToolBarHorizontalExtensionButton:
        // The button of a tool bar too narrow for all it holds: what is left over lies beyond
        // its end.
        return line_icon(Icon::chevron_right);
    case SP_ToolBarVerticalExtensionButton:
        return line_icon(Icon::chevron_down);
    default:
        return QProxyStyle::standardIcon(pixmap, option, widget);
    }
}

QPixmap StarbenchStyle::generatedIconPixmap(QIcon::Mode mode, const QPixmap& pixmap,
                                            const QStyleOption* option) const {
    switch (mode) {
    case QIcon::Active:
        // Under the pointer and on a checked tool button the icon is stronger: brighter in the
        // dark theme, darker in the light one.
        return brightened(pixmap, 0.35);
    case QIcon::Selected:
        // The row shows the selection; the icon keeps its colours.
        return pixmap;
    case QIcon::Disabled:
        return faded(pixmap);
    case QIcon::Normal:
    default:
        return QProxyStyle::generatedIconPixmap(mode, pixmap, option);
    }
}

// --- Primitives ------------------------------------------------------------------------------

void StarbenchStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                                   QPainter* painter, const QWidget* widget) const {
    switch (element) {
    case PE_PanelButtonCommand:
    case PE_PanelButtonBevel:
        draw_button_panel(option, painter, widget);
        return;
    case PE_FrameDefaultButton:
    case PE_FrameButtonBevel:
        return;
    case PE_PanelButtonTool:
        draw_tool_button_panel(option, painter, widget);
        return;
    case PE_FrameButtonTool:
        return;
    case PE_PanelLineEdit: {
        const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
        const bool has_frame = frame != nullptr && frame->lineWidth > 0;
        if (!has_frame) {
            // Inside a spin box or a combo box the field behind shows; an editor of its own
            // (in a list, for example) needs a fill so that the row below does not show.
            const QWidget* parent = widget != nullptr ? widget->parentWidget() : nullptr;
            if (qobject_cast<const QAbstractSpinBox*>(parent) == nullptr &&
                qobject_cast<const QComboBox*>(parent) == nullptr) {
                painter->fillRect(option->rect, field_colour());
            }
            return;
        }
        draw_field(option, painter, true);
        return;
    }
    case PE_FrameLineEdit:
        rounded(painter, option->rect, control_radius, Qt::transparent,
                border_for(option, field_focus(option)));
        return;
    case PE_IndicatorCheckBox:
    case PE_IndicatorItemViewItemCheck:
        draw_check_box(option, painter, widget);
        return;
    case PE_IndicatorRadioButton:
        draw_radio_button(option, painter);
        return;
    case PE_IndicatorArrowUp:
    case PE_IndicatorArrowDown:
    case PE_IndicatorArrowLeft:
    case PE_IndicatorArrowRight: {
        const Qt::ArrowType arrow = element == PE_IndicatorArrowUp     ? Qt::UpArrow
                                    : element == PE_IndicatorArrowDown ? Qt::DownArrow
                                    : element == PE_IndicatorArrowLeft ? Qt::LeftArrow
                                                                       : Qt::RightArrow;
        const double size = std::min(
            8.0, static_cast<double>(std::min(option->rect.width(), option->rect.height())));
        chevron(painter, option->rect, arrow, symbol_colour(option, widget), size);
        return;
    }
    case PE_IndicatorSpinUp:
    case PE_IndicatorSpinDown:
        chevron(painter, option->rect, element == PE_IndicatorSpinUp ? Qt::UpArrow : Qt::DownArrow,
                symbol_colour(option, widget), 7.0);
        return;
    case PE_IndicatorSpinPlus:
    case PE_IndicatorSpinMinus: {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(symbol_colour(option, widget), 1.4, Qt::SolidLine, Qt::RoundCap));
        const QPointF c = QRectF(option->rect).center();
        painter->drawLine(QPointF(c.x() - 3.5, c.y()), QPointF(c.x() + 3.5, c.y()));
        if (element == PE_IndicatorSpinPlus) {
            painter->drawLine(QPointF(c.x(), c.y() - 3.5), QPointF(c.x(), c.y() + 3.5));
        }
        painter->restore();
        return;
    }
    case PE_IndicatorBranch: {
        if ((option->state & State_Children) == 0U) {
            return;
        }
        const bool open = (option->state & State_Open) != 0U;
        const Qt::ArrowType arrow =
            open ? Qt::DownArrow
                 : (option->direction == Qt::RightToLeft ? Qt::LeftArrow : Qt::RightArrow);
        const bool selected = (option->state & State_Selected) != 0U;
        QColor colour = muted_text_colour();
        if (!enabled(option)) {
            colour = selected ? disabled_selected_text_colour() : disabled_text_colour();
        } else if (selected) {
            colour = selected_text_colour();
        } else if ((option->state & State_MouseOver) != 0U) {
            colour = text_colour();
        }
        chevron(painter, centred(option->rect, 12, 12), arrow, colour, 8.0);
        return;
    }
    case PE_IndicatorHeaderArrow: {
        const auto* header = qstyleoption_cast<const QStyleOptionHeader*>(option);
        if (header == nullptr || header->sortIndicator == QStyleOptionHeader::None) {
            return;
        }
        chevron(painter, option->rect,
                header->sortIndicator == QStyleOptionHeader::SortUp ? Qt::UpArrow : Qt::DownArrow,
                secondary_text_colour(), 7.0);
        return;
    }
    case PE_IndicatorButtonDropDown: {
        // The line between the button and its menu part.
        painter->fillRect(
            QRect(option->rect.left(), option->rect.top() + 5, 1, option->rect.height() - 10),
            quiet_border_colour());
        return;
    }
    case PE_IndicatorTabClose: {
        if (hovered(option)) {
            rounded(painter, option->rect, 3.0, hover_colour(), Qt::transparent);
        }
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(symbol_colour(option, widget), 1.3, Qt::SolidLine, Qt::RoundCap));
        const QRectF r = QRectF(centred(option->rect, 8, 8));
        painter->drawLine(r.topLeft(), r.bottomRight());
        painter->drawLine(r.topRight(), r.bottomLeft());
        painter->restore();
        return;
    }
    case PE_PanelItemViewItem:
        draw_item_background(option, painter, widget, false);
        return;
    case PE_PanelItemViewRow:
        draw_item_background(option, painter, widget, true);
        return;
    case PE_FrameFocusRect: {
        // Controls show keyboard focus in their own border; this is the focus of items and of
        // anything else.
        if (qobject_cast<const QAbstractButton*>(widget) != nullptr ||
            qobject_cast<const QComboBox*>(widget) != nullptr ||
            qobject_cast<const QAbstractSpinBox*>(widget) != nullptr ||
            qobject_cast<const QAbstractSlider*>(widget) != nullptr ||
            qobject_cast<const QLineEdit*>(widget) != nullptr ||
            qobject_cast<const QGroupBox*>(widget) != nullptr) {
            return;
        }
        if ((option->state & State_Item) != 0U &&
            (widget == nullptr || !widget->window()->testAttribute(Qt::WA_KeyboardFocusChange))) {
            return;
        }
        rounded(painter, option->rect, 3.0, Qt::transparent, focus_colour());
        return;
    }
    case PE_Frame: {
        const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
        if (frame != nullptr && frame->lineWidth <= 0) {
            return;
        }
        painter->save();
        painter->setPen(QPen(quiet_border_colour(), 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(line_rect(option->rect));
        painter->restore();
        return;
    }
    case PE_FrameGroupBox: {
        const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
        if (frame != nullptr && (frame->features & QStyleOptionFrame::Flat) != 0U) {
            painter->fillRect(
                QRect(option->rect.left(), option->rect.top(), option->rect.width(), 1),
                separator_colour());
            return;
        }
        rounded(painter, option->rect, tool_radius, Qt::transparent, separator_colour());
        return;
    }
    case PE_FrameTabWidget:
        painter->save();
        painter->setPen(QPen(separator_colour(), 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(line_rect(option->rect));
        painter->restore();
        return;
    case PE_FrameTabBarBase: {
        const auto* base = qstyleoption_cast<const QStyleOptionTabBarBase*>(option);
        QRect r = option->rect;
        if (base != nullptr &&
            (base->shape == QTabBar::RoundedSouth || base->shape == QTabBar::TriangularSouth)) {
            r.setHeight(1);
        } else {
            r.setTop(r.bottom());
        }
        painter->fillRect(r, separator_colour());
        return;
    }
    case PE_PanelScrollAreaCorner:
        painter->fillRect(option->rect, view_surface(option, widget));
        return;
    case PE_FrameStatusBarItem:
        return;
    default:
        break;
    }
    if (draw_window_primitive(element, option, painter, widget)) {
        return;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void StarbenchStyle::draw_button_panel(const QStyleOption* option, QPainter* painter,
                                       const QWidget* widget) const {
    const QRect r = option->rect;
    const bool on = (option->state & State_On) != 0U;
    const bool focus = keyboard_focus(option);
    const ButtonLook look = button_look_of(widget);
    const QColor surface = surface_of(widget);
    if (look == ButtonLook::primary && enabled(option)) {
        QColor fill = accent_colour();
        if (pressed(option)) {
            fill = accent_pressed_colour();
        } else if (hovered(option)) {
            fill = accent_hover_colour();
        }
        rounded(painter, r, control_radius, fill, Qt::transparent);
        if (focus) {
            // A ring inside the accent, in the colour of text on it: focus is a change of form, not
            // only of colour.
            rounded(painter, r.adjusted(2, 2, -2, -2), control_radius - 2.0, Qt::transparent,
                    on_accent_colour());
        }
        return;
    }
    if (look == ButtonLook::quiet) {
        QColor fill = Qt::transparent;
        if (pressed(option)) {
            fill = separator_colour();
        } else if (on) {
            fill = checked_colour(surface);
        } else if (hovered(option)) {
            fill = hover_colour();
        }
        rounded(painter, r, control_radius, fill, focus ? focus_colour() : QColor(Qt::transparent));
        return;
    }
    QColor fill = control_colour();
    if (pressed(option)) {
        fill = separator_colour();
    } else if (on) {
        fill = checked_colour(surface, hovered(option));
    } else if (hovered(option)) {
        fill = hover_colour();
    }
    rounded(painter, r, control_radius, fill, border_for(option, focus));
}

void StarbenchStyle::draw_tool_button_panel(const QStyleOption* option, QPainter* painter,
                                            const QWidget* widget) const {
    const auto* tool = qstyleoption_cast<const QStyleOptionToolButton*>(option);
    const bool auto_raise = (option->state & State_AutoRaise) != 0U;
    const bool on = (option->state & State_On) != 0U && !is_disclosure(tool);
    const bool focus = keyboard_focus(option);
    const QColor surface = surface_of(widget);
    QColor fill = auto_raise ? QColor(Qt::transparent) : control_colour();
    if (on && !enabled(option)) {
        // Disabled and on: the fill of a control, on which the disabled symbol keeps 3:1 (the
        // accent tint is too bright for it).
        fill = control_colour();
    } else if (on) {
        fill = checked_colour(surface, hovered(option));
    } else if (pressed(option)) {
        fill = separator_colour();
    } else if (hovered(option)) {
        fill = hover_colour();
    }
    if (auto_raise) {
        rounded(painter, option->rect, tool_radius, fill,
                focus ? focus_colour() : QColor(Qt::transparent));
    } else {
        rounded(painter, option->rect, control_radius, fill, border_for(option, focus));
    }
}

void StarbenchStyle::draw_field(const QStyleOption* option, QPainter* painter,
                                bool has_frame) const {
    if (!has_frame) {
        painter->fillRect(option->rect, field_colour());
        return;
    }
    rounded(painter, option->rect, control_radius, field_colour(),
            border_for(option, field_focus(option)));
}

void StarbenchStyle::draw_check_box(const QStyleOption* option, QPainter* painter,
                                    const QWidget* widget) const {
    const bool on = (option->state & State_On) != 0U;
    const bool partly = (option->state & State_NoChange) != 0U;
    const bool focus = keyboard_focus(option);
    if (has_switch_look_property(widget)) {
        const QRect pill = centred(option->rect, switch_width, switch_height);
        QColor track = quiet_border_colour();
        QColor knob = secondary_text_colour();
        if (!enabled(option)) {
            track = control_colour();
            knob = disabled_text_colour();
        } else if (on) {
            track = hovered(option) ? accent_hover_colour() : accent_colour();
            knob = on_accent_colour();
        } else if (hovered(option)) {
            track = mix(border_colour(), quiet_border_colour(), 0.16);
            knob = text_colour();
        }
        rounded(painter, pill, switch_height / 2.0, track, Qt::transparent);
        const int knob_size = switch_height - 4;
        const int knob_x = on ? pill.right() - 1 - knob_size : pill.left() + 2;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(knob);
        painter->drawEllipse(QRectF(knob_x, pill.top() + 2, knob_size, knob_size));
        painter->restore();
        if (focus) {
            rounded(painter, pill.adjusted(-2, -2, 2, 2), switch_height / 2.0 + 2.0,
                    Qt::transparent, focus_colour());
        }
        return;
    }
    const QRect box = centred(option->rect, std::min(indicator_box, option->rect.width()),
                              std::min(indicator_box, option->rect.height()));
    const double radius = 4.0;
    if (!enabled(option)) {
        rounded(painter, box, radius, on || partly ? quiet_border_colour() : panel_colour(),
                quiet_border_colour());
    } else if (on || partly) {
        const QColor fill = hovered(option) ? accent_hover_colour() : accent_colour();
        rounded(painter, box, radius, fill, Qt::transparent);
    } else {
        // An unchecked box is told apart only by its outline, so its border keeps 3:1.
        rounded(painter, box, radius, hovered(option) ? hover_colour() : field_colour(),
                hovered(option) ? secondary_text_colour() : border_colour());
    }
    const QColor mark = enabled(option) ? on_accent_colour() : disabled_text_colour();
    if (partly) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(mark, 1.6, Qt::SolidLine, Qt::RoundCap));
        const QPointF c = QRectF(box).center();
        painter->drawLine(QPointF(c.x() - 4.0, c.y()), QPointF(c.x() + 4.0, c.y()));
        painter->restore();
    } else if (on) {
        check_mark(painter, QRectF(box), mark);
    }
    if (focus) {
        rounded(painter, box.adjusted(-2, -2, 2, 2), radius + 2.0, Qt::transparent, focus_colour());
    }
}

void StarbenchStyle::draw_radio_button(const QStyleOption* option, QPainter* painter) const {
    const bool on = (option->state & State_On) != 0U;
    const QRect box = centred(option->rect, std::min(indicator_box, option->rect.width()),
                              std::min(indicator_box, option->rect.height()));
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QColor fill = field_colour();
    QColor border = border_colour();
    if (!enabled(option)) {
        fill = on ? quiet_border_colour() : panel_colour();
        border = quiet_border_colour();
    } else if (on) {
        fill = hovered(option) ? accent_hover_colour() : accent_colour();
        border = fill;
    } else if (hovered(option)) {
        fill = hover_colour();
        border = secondary_text_colour();
    }
    painter->setPen(QPen(border, 1.0));
    painter->setBrush(fill);
    painter->drawEllipse(line_rect(box));
    if (on) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(enabled(option) ? on_accent_colour() : disabled_text_colour());
        const QPointF c = QRectF(box).center();
        painter->drawEllipse(c, 3.0, 3.0);
    }
    if (keyboard_focus(option)) {
        painter->setPen(QPen(focus_colour(), 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawEllipse(line_rect(box.adjusted(-2, -2, 2, 2)));
    }
    painter->restore();
}

void StarbenchStyle::draw_item_background(const QStyleOption* option, QPainter* painter,
                                          const QWidget* widget, bool whole_row) const {
    const auto* item = qstyleoption_cast<const QStyleOptionViewItem*>(option);
    const QColor surface = view_surface(option, widget);
    const bool selected = (option->state & State_Selected) != 0U;
    const bool over = (option->state & State_MouseOver) != 0U && enabled(option);
    if (whole_row) {
        if (selected && proxy()->styleHint(SH_ItemView_ShowDecorationSelected, option, widget)) {
            painter->fillRect(option->rect, selection_colour(surface, over));
        } else if (over) {
            painter->fillRect(option->rect, row_hover_colour(surface));
        } else if (item != nullptr && (item->features & QStyleOptionViewItem::Alternate) != 0U) {
            painter->fillRect(option->rect, alternate_row_colour(surface));
        }
        return;
    }
    if (item != nullptr && item->backgroundBrush.style() != Qt::NoBrush) {
        painter->save();
        painter->setBrushOrigin(option->rect.topLeft());
        painter->fillRect(option->rect, item->backgroundBrush);
        painter->restore();
    }
    if (selected) {
        painter->fillRect(option->rect, selection_colour(surface, over));
    } else if (over) {
        painter->fillRect(option->rect, row_hover_colour(surface));
    }
}

// --- Controls --------------------------------------------------------------------------------

void StarbenchStyle::drawControl(ControlElement element, const QStyleOption* option,
                                 QPainter* painter, const QWidget* widget) const {
    switch (element) {
    case CE_PushButtonLabel:
        draw_push_button_label(option, painter, widget);
        return;
    case CE_ToolButtonLabel:
        draw_tool_button_label(option, painter, widget);
        return;
    case CE_ProgressBar:
        draw_progress_bar(option, painter);
        return;
    case CE_ProgressBarGroove:
    case CE_ProgressBarContents:
    case CE_ProgressBarLabel:
        // CE_ProgressBar draws all three.
        return;
    case CE_TabBarTabShape:
        draw_tab_shape(option, painter);
        return;
    case CE_TabBarTabLabel: {
        if (const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option)) {
            QStyleOptionTab copy = *tab;
            const bool selected = (tab->state & State_Selected) != 0U;
            copy.palette.setColor(QPalette::WindowText, !enabled(option) ? disabled_text_colour()
                                                        : selected || hovered(option)
                                                            ? text_colour()
                                                            : secondary_text_colour());
            QProxyStyle::drawControl(element, &copy, painter, widget);
            return;
        }
        break;
    }
    case CE_HeaderSection:
        draw_header_section(option, painter);
        return;
    case CE_HeaderEmptyArea:
        painter->fillRect(option->rect, bar_colour());
        painter->fillRect(
            QRect(option->rect.left(), option->rect.bottom(), option->rect.width(), 1),
            divider_colour());
        return;
    case CE_ShapedFrame: {
        const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
        if (frame != nullptr &&
            (frame->frameShape == QFrame::HLine || frame->frameShape == QFrame::VLine)) {
            const QRect r = option->rect;
            if (frame->frameShape == QFrame::HLine) {
                painter->fillRect(QRect(r.left(), r.center().y(), r.width(), 1),
                                  separator_colour());
            } else {
                painter->fillRect(QRect(r.center().x(), r.top(), 1, r.height()),
                                  separator_colour());
            }
            return;
        }
        break;
    }
    case CE_FocusFrame:
        return;
    case CE_ItemViewItem:
        if (const auto* item = qstyleoption_cast<const QStyleOptionViewItem*>(option);
            item != nullptr && !enabled(option) && (option->state & State_Selected) != 0U) {
            draw_disabled_selected_item(*item, painter, widget);
            return;
        }
        break;
    default:
        break;
    }
    if (draw_window_control(element, option, painter, widget)) {
        return;
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

void StarbenchStyle::draw_disabled_selected_item(const QStyleOptionViewItem& item,
                                                 QPainter* painter, const QWidget* widget) const {
    // The row keeps its selection; its text and its icon take the grey that keeps 3:1 on it
    // (the disabled grey of the icon's ink would fall below). The icon is drawn here, as the
    // icon's own modes do not know the row is selected; the layout stays the common style's.
    QStyleOptionViewItem copy = item;
    copy.palette.setColor(QPalette::Disabled, QPalette::HighlightedText,
                          disabled_selected_text_colour());
    copy.icon = QIcon();
    QProxyStyle::drawControl(CE_ItemViewItem, &copy, painter, widget);
    if (item.icon.isNull() || (item.features & QStyleOptionViewItem::HasDecoration) == 0U) {
        return;
    }
    const QRect box = proxy()->subElementRect(SE_ItemViewItemDecoration, &item, widget);
    const double ratio =
        painter->device() != nullptr ? painter->device()->devicePixelRatioF() : 1.0;
    const QPixmap pixmap =
        item.icon.pixmap(item.decorationSize, ratio, QIcon::Disabled,
                         (item.state & State_Open) != 0U ? QIcon::On : QIcon::Off);
    // The disabled ink lifted to the grey of the row's text; a pixmap of colours of its own is
    // lifted by the same share.
    const QPixmap lifted =
        scaled_channels(pixmap, static_cast<double>(disabled_selected_text_colour().red()) /
                                    std::max(1, disabled_text_colour().red()));
    const QSize size = (QSizeF(lifted.size()) / lifted.devicePixelRatio()).toSize();
    const QRect place = alignedRect(item.direction, item.decorationAlignment, size, box);
    painter->drawPixmap(place, lifted);
}

void StarbenchStyle::draw_push_button_label(const QStyleOption* option, QPainter* painter,
                                            const QWidget* widget) const {
    const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
    if (button == nullptr) {
        QProxyStyle::drawControl(CE_PushButtonLabel, option, painter, widget);
        return;
    }
    QStyleOptionButton copy = *button;
    const ButtonLook look = button_look_of(widget);
    QColor text = text_colour();
    painter->save();
    if (!enabled(option)) {
        text = disabled_text_colour();
    } else if (look == ButtonLook::primary) {
        text = on_accent_colour();
        QFont font = painter->font();
        font.setWeight(QFont::DemiBold);
        painter->setFont(font);
    } else if (look == ButtonLook::quiet && !hovered(option) && !pressed(option) &&
               (option->state & State_On) == 0U) {
        text = secondary_text_colour();
    } else if ((option->state & State_On) != 0U) {
        text = selected_text_colour();
    }
    copy.palette.setColor(QPalette::ButtonText, text);
    QProxyStyle::drawControl(CE_PushButtonLabel, &copy, painter, widget);
    painter->restore();
}

void StarbenchStyle::draw_tool_button_label(const QStyleOption* option, QPainter* painter,
                                            const QWidget* widget) const {
    const auto* tool = qstyleoption_cast<const QStyleOptionToolButton*>(option);
    if (tool == nullptr) {
        QProxyStyle::drawControl(CE_ToolButtonLabel, option, painter, widget);
        return;
    }
    QStyleOptionToolButton copy = *tool;
    const bool on = (tool->state & State_On) != 0U && !is_disclosure(tool);
    if (enabled(option) && (on || hovered(option))) {
        // The icon in its active (brighter) form: the common style chooses it for raised
        // buttons under the pointer.
        copy.state |= State_MouseOver | State_AutoRaise;
    }
    // The text in the colour of the icon beside it: bright when the button is on or under the
    // pointer, as the icon's active ink (icon_ink).
    QColor text = text_colour();
    if (!enabled(option)) {
        text = disabled_text_colour();
    } else if (on || hovered(option)) {
        text = selected_text_colour();
    }
    copy.palette.setColor(QPalette::ButtonText, text);
    QProxyStyle::drawControl(CE_ToolButtonLabel, &copy, painter, widget);
}

void StarbenchStyle::draw_progress_bar(const QStyleOption* option, QPainter* painter) const {
    const auto* bar = qstyleoption_cast<const QStyleOptionProgressBar*>(option);
    if (bar == nullptr) {
        return;
    }
    QRect r = option->rect;
    const bool horizontal = (option->state & State_Horizontal) != 0U;
    // A bar without words is a thin line in the middle of its room, so that a row keeps its
    // height when a bar takes the place of a button.
    const int thin = 6;
    if (!bar->textVisible) {
        if (horizontal && r.height() > thin) {
            r = QRect(r.left(), r.top() + (r.height() - thin) / 2, r.width(), thin);
        } else if (!horizontal && r.width() > thin) {
            r = QRect(r.left() + (r.width() - thin) / 2, r.top(), thin, r.height());
        }
    }
    const double radius = std::min(control_radius, (horizontal ? r.height() : r.width()) / 2.0);
    rounded(painter, r, radius, field_colour(), quiet_border_colour());

    // The share done in the accent, as the ring of a running step and the line on its image
    // (step_feedback.h); grey while disabled.
    const QColor chunk = enabled(option) ? accent_colour() : quiet_border_colour();
    const qint64 range = static_cast<qint64>(bar->maximum) - bar->minimum;
    const QRect inside = r.adjusted(1, 1, -1, -1);
    QRect filled;
    if (range <= 0) {
        // Busy without a known amount: the whole bar in the chunk colour.
        filled = inside;
    } else {
        const double share =
            std::clamp(static_cast<double>(static_cast<qint64>(bar->progress) - bar->minimum) /
                           static_cast<double>(range),
                       0.0, 1.0);
        const bool inverted = bar->invertedAppearance != (bar->direction == Qt::RightToLeft);
        if (horizontal) {
            const int width = static_cast<int>(std::lround(share * inside.width()));
            filled = inverted
                         ? QRect(inside.right() - width + 1, inside.top(), width, inside.height())
                         : QRect(inside.left(), inside.top(), width, inside.height());
        } else {
            const int height = static_cast<int>(std::lround(share * inside.height()));
            filled =
                bar->invertedAppearance
                    ? QRect(inside.left(), inside.top(), inside.width(), height)
                    : QRect(inside.left(), inside.bottom() - height + 1, inside.width(), height);
        }
    }
    if (filled.width() > 0 && filled.height() > 0) {
        rounded(painter, filled, std::max(0.0, radius - 1.0), chunk, Qt::transparent);
    }
    if (bar->textVisible && !bar->text.isEmpty() && horizontal) {
        painter->save();
        painter->setPen(enabled(option) ? text_colour() : disabled_text_colour());
        painter->drawText(r, static_cast<int>(Qt::AlignCenter), bar->text);
        painter->restore();
    }
}

void StarbenchStyle::draw_tab_shape(const QStyleOption* option, QPainter* painter) const {
    const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option);
    if (tab == nullptr) {
        return;
    }
    const QRect r = option->rect;
    const bool selected = (option->state & State_Selected) != 0U;
    if (!selected && hovered(option)) {
        rounded(painter, r.adjusted(2, 3, -2, -3), control_radius, hover_colour(), Qt::transparent);
    }
    // The selected tab is marked by a line along the edge towards its page: form, not colour.
    const QColor line = selected ? text_colour() : QColor(Qt::transparent);
    if (line.alpha() == 0) {
        return;
    }
    switch (tab->shape) {
    case QTabBar::RoundedSouth:
    case QTabBar::TriangularSouth:
        painter->fillRect(QRect(r.left() + 4, r.top(), r.width() - 8, 2), line);
        break;
    case QTabBar::RoundedWest:
    case QTabBar::TriangularWest:
        painter->fillRect(QRect(r.right() - 1, r.top() + 4, 2, r.height() - 8), line);
        break;
    case QTabBar::RoundedEast:
    case QTabBar::TriangularEast:
        painter->fillRect(QRect(r.left(), r.top() + 4, 2, r.height() - 8), line);
        break;
    default:
        painter->fillRect(QRect(r.left() + 4, r.bottom() - 1, r.width() - 8, 2), line);
        break;
    }
}

void StarbenchStyle::draw_header_section(const QStyleOption* option, QPainter* painter) const {
    const QRect r = option->rect;
    QColor fill = bar_colour();
    if (pressed(option)) {
        fill = separator_colour();
    } else if (hovered(option)) {
        fill = hover_colour();
    }
    painter->fillRect(r, fill);
    painter->fillRect(QRect(r.left(), r.bottom(), r.width(), 1), divider_colour());
    const auto* header = qstyleoption_cast<const QStyleOptionHeader*>(option);
    if (header == nullptr || header->orientation == Qt::Horizontal) {
        painter->fillRect(QRect(r.right(), r.top() + 4, 1, std::max(0, r.height() - 8)),
                          separator_colour());
    }
}

// --- Complex controls ------------------------------------------------------------------------

void StarbenchStyle::drawComplexControl(ComplexControl control, const QStyleOptionComplex* option,
                                        QPainter* painter, const QWidget* widget) const {
    switch (control) {
    case CC_ToolButton:
        draw_tool_button(option, painter, widget);
        return;
    case CC_SpinBox:
        draw_spin_box(option, painter, widget);
        return;
    case CC_ComboBox:
        draw_combo_box(option, painter, widget);
        return;
    case CC_Slider:
        draw_slider(option, painter, widget);
        return;
    case CC_ScrollBar:
        draw_scroll_bar(option, painter, widget);
        return;
    case CC_GroupBox:
        draw_group_box(option, painter, widget);
        return;
    case CC_TitleBar:
        draw_title_bar(option, painter, widget);
        return;
    case CC_MdiControls:
        draw_mdi_controls(option, painter);
        return;
    default:
        QProxyStyle::drawComplexControl(control, option, painter, widget);
        return;
    }
}

void StarbenchStyle::draw_tool_button(const QStyleOptionComplex* option, QPainter* painter,
                                      const QWidget* widget) const {
    const auto* tool = qstyleoption_cast<const QStyleOptionToolButton*>(option);
    if (tool == nullptr) {
        QProxyStyle::drawComplexControl(CC_ToolButton, option, painter, widget);
        return;
    }
    const QRect button = proxy()->subControlRect(CC_ToolButton, tool, SC_ToolButton, widget);
    const QRect menu = proxy()->subControlRect(CC_ToolButton, tool, SC_ToolButtonMenu, widget);
    const bool split = (tool->subControls & SC_ToolButtonMenu) != 0U;

    State button_state = tool->state & ~State_Sunken;
    State menu_state = button_state;
    if ((tool->state & State_Sunken) != 0U) {
        if ((tool->activeSubControls & SC_ToolButton) != 0U) {
            button_state |= State_Sunken;
        }
        menu_state |= State_Sunken;
    }

    QStyleOptionToolButton panel = *tool;
    panel.state = button_state;
    if (split && (menu_state & State_Sunken) != 0U) {
        panel.state |= State_Sunken;
    }
    panel.rect = split ? button.united(menu) : button;
    proxy()->drawPrimitive(PE_PanelButtonTool, &panel, painter, widget);
    if (split) {
        QStyleOption line = *tool;
        line.rect = menu;
        proxy()->drawPrimitive(PE_IndicatorButtonDropDown, &line, painter, widget);
        QStyleOption arrow = *tool;
        arrow.state = menu_state;
        chevron(painter, menu, Qt::DownArrow, symbol_colour(&arrow, widget), 7.0);
    }

    QStyleOptionToolButton label = *tool;
    label.state = button_state;
    label.rect = button.adjusted(2, 2, -2, -2);
    const bool indicator = (tool->features & QStyleOptionToolButton::HasMenu) != 0U &&
                           (tool->features & QStyleOptionToolButton::MenuButtonPopup) == 0U;
    if (indicator) {
        label.rect.setRight(label.rect.right() - menu_indicator + 2);
    }
    proxy()->drawControl(CE_ToolButtonLabel, &label, painter, widget);
    if (indicator) {
        const QRect area(button.right() - menu_indicator - 1, button.top(), menu_indicator,
                         button.height());
        chevron(painter, area, Qt::DownArrow, symbol_colour(&label, widget), 6.0);
    }
}

QRect StarbenchStyle::spin_box_rect(const QStyleOptionComplex* option, SubControl sub) const {
    const auto* spin = qstyleoption_cast<const QStyleOptionSpinBox*>(option);
    const QRect r = option->rect;
    const int frame = spin != nullptr && spin->frame ? 1 : 0;
    const int buttons = spin != nullptr && spin->buttonSymbols == QAbstractSpinBox::NoButtons
                            ? 0
                            : spin_button_width;
    const int top = r.top() + frame;
    const int height = r.height() - 2 * frame;
    const int up_height = height / 2;
    QRect result;
    switch (sub) {
    case SC_SpinBoxFrame:
        result = r;
        break;
    case SC_SpinBoxEditField:
        result = QRect(r.left() + frame + field_padding - 2, top,
                       r.width() - 2 * frame - buttons - (field_padding - 2) - 2, height);
        break;
    case SC_SpinBoxUp:
        result = buttons == 0 ? QRect()
                              : QRect(r.right() - frame - buttons + 1, top, buttons, up_height);
        break;
    case SC_SpinBoxDown:
        result = buttons == 0 ? QRect()
                              : QRect(r.right() - frame - buttons + 1, top + up_height, buttons,
                                      height - up_height);
        break;
    default:
        return QRect();
    }
    return visualRect(option->direction, r, result);
}

void StarbenchStyle::draw_spin_box(const QStyleOptionComplex* option, QPainter* painter,
                                   const QWidget* widget) const {
    const auto* spin = qstyleoption_cast<const QStyleOptionSpinBox*>(option);
    if (spin == nullptr) {
        return;
    }
    if (spin->frame && (spin->subControls & SC_SpinBoxFrame) != 0U) {
        rounded(painter, option->rect, control_radius, field_colour(),
                border_for(option, field_focus(option)));
    } else {
        painter->fillRect(option->rect, field_colour());
    }
    if (spin->buttonSymbols == QAbstractSpinBox::NoButtons) {
        return;
    }
    const bool plus_minus = spin->buttonSymbols == QAbstractSpinBox::PlusMinus;
    for (const SubControl sub : {SC_SpinBoxUp, SC_SpinBoxDown}) {
        if ((spin->subControls & sub) == 0U) {
            continue;
        }
        const QRect r = spin_box_rect(option, sub);
        const bool step_enabled =
            (spin->stepEnabled & (sub == SC_SpinBoxUp ? QAbstractSpinBox::StepUpEnabled
                                                      : QAbstractSpinBox::StepDownEnabled)) != 0;
        QStyleOption part = *option;
        part.rect = r;
        part.state &= ~(State_MouseOver | State_Sunken | State_On);
        if (!step_enabled) {
            part.state &= ~State_Enabled;
        }
        const bool active = (spin->activeSubControls & sub) != 0U && step_enabled;
        if (active && (spin->state & State_Sunken) != 0U) {
            part.state |= State_Sunken;
        } else if (active && (spin->state & State_MouseOver) != 0U) {
            part.state |= State_MouseOver;
        }
        if (enabled(&part) && (part.state & (State_Sunken | State_MouseOver)) != 0U) {
            rounded(painter, r.adjusted(1, 1, -1, -1), 3.0,
                    (part.state & State_Sunken) != 0U ? separator_colour() : hover_colour(),
                    Qt::transparent);
        }
        const PrimitiveElement symbol =
            plus_minus ? (sub == SC_SpinBoxUp ? PE_IndicatorSpinPlus : PE_IndicatorSpinMinus)
                       : (sub == SC_SpinBoxUp ? PE_IndicatorSpinUp : PE_IndicatorSpinDown);
        proxy()->drawPrimitive(symbol, &part, painter, widget);
    }
}

QRect StarbenchStyle::combo_box_rect(const QStyleOptionComplex* option, SubControl sub) const {
    const auto* combo = qstyleoption_cast<const QStyleOptionComboBox*>(option);
    const QRect r = option->rect;
    const int frame = combo != nullptr && combo->frame ? 1 : 0;
    QRect result;
    switch (sub) {
    case SC_ComboBoxFrame:
    case SC_ComboBoxListBoxPopup:
        result = r;
        break;
    case SC_ComboBoxEditField:
        result = QRect(r.left() + frame + field_padding, r.top() + frame,
                       r.width() - 2 * frame - field_padding - combo_arrow_width,
                       r.height() - 2 * frame);
        break;
    case SC_ComboBoxArrow:
        result = QRect(r.right() - frame - combo_arrow_width + 1, r.top() + frame,
                       combo_arrow_width, r.height() - 2 * frame);
        break;
    default:
        return QRect();
    }
    return visualRect(option->direction, r, result);
}

void StarbenchStyle::draw_combo_box(const QStyleOptionComplex* option, QPainter* painter,
                                    const QWidget* widget) const {
    const auto* combo = qstyleoption_cast<const QStyleOptionComboBox*>(option);
    if (combo == nullptr) {
        return;
    }
    const bool focus = combo->editable ? field_focus(option) : keyboard_focus(option);
    QStyleOption state = *option;
    if ((option->state & State_On) != 0U) {
        state.state |= State_MouseOver;
    }
    if (combo->frame) {
        rounded(painter, option->rect, control_radius, field_colour(), border_for(&state, focus));
    } else {
        painter->fillRect(option->rect, field_colour());
    }
    if ((combo->subControls & SC_ComboBoxArrow) != 0U) {
        const QRect arrow = combo_box_rect(option, SC_ComboBoxArrow);
        QStyleOption part = *option;
        part.state &= ~(State_On | State_Sunken);
        chevron(painter, arrow.adjusted(0, 0, -4, 0), Qt::DownArrow, symbol_colour(&part, widget),
                8.0);
    }
}

QRect StarbenchStyle::slider_rect(const QStyleOptionComplex* option, SubControl sub) const {
    const auto* slider = qstyleoption_cast<const QStyleOptionSlider*>(option);
    if (slider == nullptr) {
        return QRect();
    }
    const QRect r = option->rect;
    const bool horizontal = slider->orientation == Qt::Horizontal;
    // The groove is the travel of the handle; the handle moves within it.
    const QRect groove = horizontal ? r.adjusted(slider_inset, 0, -slider_inset, 0)
                                    : r.adjusted(0, slider_inset, 0, -slider_inset);
    const int span = std::max(0, (horizontal ? groove.width() : groove.height()) - slider_handle);
    const int position = sliderPositionFromValue(slider->minimum, slider->maximum,
                                                 slider->sliderPosition, span, slider->upsideDown);
    int across = 0;
    const bool above = (slider->tickPosition & QSlider::TicksAbove) != 0;
    const bool below = (slider->tickPosition & QSlider::TicksBelow) != 0;
    if (above && !below) {
        across = 3;
    } else if (below && !above) {
        across = -3;
    }
    QRect result;
    switch (sub) {
    case SC_SliderGroove:
        result = groove;
        break;
    case SC_SliderHandle:
        if (horizontal) {
            result =
                QRect(groove.left() + position, r.top() + (r.height() - slider_handle) / 2 + across,
                      slider_handle, slider_handle);
        } else {
            result = QRect(r.left() + (r.width() - slider_handle) / 2 + across,
                           groove.top() + position, slider_handle, slider_handle);
        }
        break;
    case SC_SliderTickmarks:
        result = r;
        break;
    default:
        return QRect();
    }
    // Right-to-left layouts are already in upsideDown; no mirroring here.
    return result;
}

void StarbenchStyle::draw_slider(const QStyleOptionComplex* option, QPainter* painter,
                                 const QWidget* /*widget*/) const {
    const auto* slider = qstyleoption_cast<const QStyleOptionSlider*>(option);
    if (slider == nullptr) {
        return;
    }
    const bool horizontal = slider->orientation == Qt::Horizontal;
    const QRect groove = slider_rect(option, SC_SliderGroove);
    const QRect handle = slider_rect(option, SC_SliderHandle);
    const QPointF centre = QRectF(handle).center();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);

    if ((slider->subControls & SC_SliderTickmarks) != 0U && slider->tickPosition != 0) {
        const int interval =
            slider->tickInterval > 0 ? slider->tickInterval : std::max(1, slider->pageStep);
        const int span =
            std::max(0, (horizontal ? groove.width() : groove.height()) - slider_handle);
        painter->setPen(QPen(muted_text_colour(), 1.0));
        for (qint64 value = slider->minimum; value <= slider->maximum; value += interval) {
            const int at =
                sliderPositionFromValue(slider->minimum, slider->maximum, static_cast<int>(value),
                                        span, slider->upsideDown) +
                slider_handle / 2;
            const double p = (horizontal ? groove.left() : groove.top()) + at + 0.5;
            const auto tick = [&](double from, double to) {
                if (horizontal) {
                    painter->drawLine(QPointF(p, from), QPointF(p, to));
                } else {
                    painter->drawLine(QPointF(from, p), QPointF(to, p));
                }
            };
            const QRect r = option->rect;
            if ((slider->tickPosition & QSlider::TicksAbove) != 0) {
                tick(horizontal ? r.top() : r.left(), (horizontal ? r.top() : r.left()) + 3.0);
            }
            if ((slider->tickPosition & QSlider::TicksBelow) != 0) {
                const double end = (horizontal ? r.bottom() : r.right()) + 1.0;
                tick(end - 3.0, end);
            }
        }
        painter->setPen(Qt::NoPen);
    }

    // The groove, with the part between the minimum and the handle in the accent colour.
    QRectF track;
    if (horizontal) {
        track = QRectF(groove.left() + 1.0, centre.y() - slider_groove / 2.0, groove.width() - 2.0,
                       slider_groove);
    } else {
        track = QRectF(centre.x() - slider_groove / 2.0, groove.top() + 1.0, slider_groove,
                       groove.height() - 2.0);
    }
    painter->setBrush(enabled(option) ? quiet_border_colour() : control_colour());
    painter->drawRoundedRect(track, slider_groove / 2.0, slider_groove / 2.0);
    QRectF filled = track;
    // Without upsideDown the minimum is at the left (or top); the common style already turns
    // right-to-left layouts into upsideDown.
    const bool from_start = !slider->upsideDown;
    if (horizontal) {
        if (from_start) {
            filled.setRight(centre.x());
        } else {
            filled.setLeft(centre.x());
        }
    } else {
        if (from_start) {
            filled.setBottom(centre.y());
        } else {
            filled.setTop(centre.y());
        }
    }
    painter->setBrush(enabled(option) ? accent_colour() : quiet_border_colour());
    painter->drawRoundedRect(filled, slider_groove / 2.0, slider_groove / 2.0);

    // The handle: a disc with a rim that keeps it apart from the accent (slider_knob_colour).
    const bool over = hovered(option) && (slider->activeSubControls & SC_SliderHandle) != 0U;
    const bool hot = over || (option->state & State_Sunken) != 0U;
    painter->setPen(QPen(slider_knob_rim_colour(enabled(option), hot), 1.0));
    painter->setBrush(slider_knob_colour(enabled(option), hot));
    painter->drawEllipse(line_rect(handle));
    if (keyboard_focus(option)) {
        painter->setPen(QPen(focus_colour(), 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawEllipse(line_rect(handle.adjusted(-2, -2, 2, 2)));
    }
    painter->restore();
}

QRect StarbenchStyle::scroll_bar_rect(const QStyleOptionComplex* option, SubControl sub) const {
    const auto* bar = qstyleoption_cast<const QStyleOptionSlider*>(option);
    if (bar == nullptr) {
        return QRect();
    }
    const QRect r = option->rect;
    const bool horizontal = bar->orientation == Qt::Horizontal;
    const int length = horizontal ? r.width() : r.height();
    int handle = length;
    if (bar->maximum != bar->minimum) {
        const qint64 range = static_cast<qint64>(bar->maximum) - bar->minimum;
        const qint64 page = std::max(0, bar->pageStep);
        handle = static_cast<int>((page * length) / std::max<qint64>(1, range + page));
        const int minimum = proxy()->pixelMetric(PM_ScrollBarSliderMin, bar, nullptr);
        if (handle < minimum || range > std::numeric_limits<int>::max() / 2) {
            handle = minimum;
        }
        handle = std::min(handle, length);
    }
    const int start = sliderPositionFromValue(bar->minimum, bar->maximum, bar->sliderPosition,
                                              length - handle, bar->upsideDown);
    const auto along = [&](int from, int size) {
        return horizontal ? QRect(r.left() + from, r.top(), size, r.height())
                          : QRect(r.left(), r.top() + from, r.width(), size);
    };
    QRect result;
    switch (sub) {
    case SC_ScrollBarGroove:
        result = r;
        break;
    case SC_ScrollBarSlider:
        result = along(start, handle);
        break;
    case SC_ScrollBarSubPage:
        result = along(0, start);
        break;
    case SC_ScrollBarAddPage:
        result = along(start + handle, length - start - handle);
        break;
    default:
        // No arrow buttons.
        return QRect();
    }
    return visualRect(option->direction, r, result);
}

void StarbenchStyle::draw_scroll_bar(const QStyleOptionComplex* option, QPainter* painter,
                                     const QWidget* widget) const {
    const auto* bar = qstyleoption_cast<const QStyleOptionSlider*>(option);
    if (bar == nullptr) {
        return;
    }
    // No visible groove: the bar lies on the surface of what it scrolls.
    const QWidget* container = widget != nullptr ? widget->parentWidget() : nullptr;
    const bool in_view = container != nullptr && qobject_cast<const QAbstractScrollArea*>(
                                                     container->parentWidget()) != nullptr;
    const QColor surface = in_view ? view_surface(option, widget) : panel_colour();
    painter->fillRect(option->rect, surface);
    if (bar->maximum == bar->minimum || !enabled(option)) {
        return;
    }
    const bool horizontal = bar->orientation == Qt::Horizontal;
    const QRect handle = scroll_bar_rect(option, SC_ScrollBarSlider);
    const bool on_handle = (bar->activeSubControls & SC_ScrollBarSlider) != 0U;
    // The handle in steps between the quiet border and the text: brighter under the pointer
    // and while it is dragged.
    QColor fill = mix(border_colour(), quiet_border_colour(), 0.28);
    int thickness = scroll_bar_handle;
    if ((option->state & State_Sunken) != 0U && on_handle) {
        fill = mix(text_colour(), border_colour(), 0.22);
        thickness = scroll_bar_extent - 2;
    } else if (hovered(option) && on_handle) {
        fill = border_colour();
        thickness = scroll_bar_extent - 2;
    } else if (hovered(option)) {
        fill = mix(border_colour(), quiet_border_colour(), 0.6);
    }
    QRectF body;
    if (horizontal) {
        body = QRectF(handle.left() + 2.0, handle.center().y() + 0.5 - thickness / 2.0,
                      handle.width() - 4.0, thickness);
    } else {
        body = QRectF(handle.center().x() + 0.5 - thickness / 2.0, handle.top() + 2.0, thickness,
                      handle.height() - 4.0);
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(fill);
    painter->drawRoundedRect(body, thickness / 2.0, thickness / 2.0);
    painter->restore();
}

void StarbenchStyle::draw_group_box(const QStyleOptionComplex* option, QPainter* painter,
                                    const QWidget* widget) const {
    const auto* box = qstyleoption_cast<const QStyleOptionGroupBox*>(option);
    if (box == nullptr) {
        return;
    }
    if ((box->subControls & SC_GroupBoxFrame) != 0U) {
        QStyleOptionFrame frame;
        frame.QStyleOption::operator=(*box);
        frame.features = box->features;
        frame.lineWidth = box->lineWidth;
        frame.midLineWidth = box->midLineWidth;
        frame.rect = proxy()->subControlRect(CC_GroupBox, box, SC_GroupBoxFrame, widget);
        proxy()->drawPrimitive(PE_FrameGroupBox, &frame, painter, widget);
    }
    if ((box->subControls & SC_GroupBoxLabel) != 0U && !box->text.isEmpty()) {
        // The title of a section, as every section has it (section_title.h); a group box does
        // not fold, so it has no chevron.
        const QRect label = proxy()->subControlRect(CC_GroupBox, box, SC_GroupBoxLabel, widget);
        QString title = box->text;
        title.replace(QStringLiteral("&&"), QStringLiteral("\x01"));
        title.remove(QLatin1Char('&'));
        title.replace(QStringLiteral("\x01"), QStringLiteral("&"));
        const QFont font = widget != nullptr ? widget->font() : painter->font();
        const QColor ink = enabled(option) ? secondary_text_colour() : disabled_text_colour();
        draw_section_title(*painter, label, font, title, std::nullopt, ink, ink);
    }
    if ((box->subControls & SC_GroupBoxCheckBox) != 0U) {
        QStyleOptionButton check;
        check.QStyleOption::operator=(*box);
        check.rect = proxy()->subControlRect(CC_GroupBox, box, SC_GroupBoxCheckBox, widget);
        proxy()->drawPrimitive(PE_IndicatorCheckBox, &check, painter, widget);
    }
}

} // namespace starbench::app
