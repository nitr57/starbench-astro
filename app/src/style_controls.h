// SPDX-License-Identifier: GPL-3.0-or-later

// The style of the program: Fusion underneath for the layout of what is not drawn here, every
// visible part drawn here with the tokens of style.h. Antialiased shapes on half-pixel lines, so
// that 1 px lines stay sharp at device pixel ratios 1 and 2.
//
// style_controls.cpp draws the controls (buttons, fields, indicators, sliders, scroll bars,
// progress bars, tab bars, group boxes, item views); style_windows.cpp draws what frames them
// (menus and the menu bar, tool bars, the status bar, tool tips, splitter handles and the
// floating windows of the workspace).

#pragma once

#include "style.h"

#include <QProxyStyle>

class QPainter;
class QStyleOptionViewItem;
class QWidget;

namespace starbench::app {

namespace style_property {
/// The ButtonLook of a button, as an int.
inline constexpr char button_look[] = "starbench_button_look";
/// Whether a check box is drawn as a switch.
inline constexpr char switch_look[] = "starbench_switch_look";
/// Whether the pointer is over the handle of a tool bar, which is then drawn bright.
inline constexpr char grip_hot[] = "starbench_grip_hot";
/// Whether a tool bar is held where it is (the arrangement is locked): its handle keeps its room
/// but shows no grip.
inline constexpr char grip_held[] = "starbench_grip_held";
} // namespace style_property

/// The look a widget's button_look property asks for; normal for anything else.
[[nodiscard]] ButtonLook button_look_of(const QWidget* widget);

/// Whether a widget's switch_look property is set.
[[nodiscard]] bool has_switch_look_property(const QWidget* widget);

class StarbenchStyle final : public QProxyStyle {
  public:
    StarbenchStyle();

    void polish(QWidget* widget) override;
    void unpolish(QWidget* widget) override;
    using QProxyStyle::polish;
    using QProxyStyle::unpolish;

    [[nodiscard]] int pixelMetric(PixelMetric metric, const QStyleOption* option = nullptr,
                                  const QWidget* widget = nullptr) const override;
    [[nodiscard]] int styleHint(StyleHint hint, const QStyleOption* option = nullptr,
                                const QWidget* widget = nullptr,
                                QStyleHintReturn* returned = nullptr) const override;
    [[nodiscard]] QSize sizeFromContents(ContentsType type, const QStyleOption* option,
                                         const QSize& size, const QWidget* widget) const override;
    [[nodiscard]] QRect subControlRect(ComplexControl control, const QStyleOptionComplex* option,
                                       SubControl sub, const QWidget* widget) const override;
    [[nodiscard]] SubControl hitTestComplexControl(ComplexControl control,
                                                   const QStyleOptionComplex* option,
                                                   const QPoint& point,
                                                   const QWidget* widget) const override;
    [[nodiscard]] QRect subElementRect(SubElement element, const QStyleOption* option,
                                       const QWidget* widget) const override;
    [[nodiscard]] QIcon standardIcon(StandardPixmap pixmap, const QStyleOption* option = nullptr,
                                     const QWidget* widget = nullptr) const override;
    [[nodiscard]] QPixmap generatedIconPixmap(QIcon::Mode mode, const QPixmap& pixmap,
                                              const QStyleOption* option) const override;

    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget) const override;
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget) const override;
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option,
                            QPainter* painter, const QWidget* widget) const override;

  private:
    // style_controls.cpp
    void draw_button_panel(const QStyleOption* option, QPainter* painter,
                           const QWidget* widget) const;
    void draw_tool_button_panel(const QStyleOption* option, QPainter* painter,
                                const QWidget* widget) const;
    void draw_field(const QStyleOption* option, QPainter* painter, bool has_frame) const;
    void draw_check_box(const QStyleOption* option, QPainter* painter, const QWidget* widget) const;
    void draw_radio_button(const QStyleOption* option, QPainter* painter) const;
    void draw_item_background(const QStyleOption* option, QPainter* painter, const QWidget* widget,
                              bool whole_row) const;
    /// A row of an item view that is disabled and selected.
    void draw_disabled_selected_item(const QStyleOptionViewItem& item, QPainter* painter,
                                     const QWidget* widget) const;
    void draw_push_button_label(const QStyleOption* option, QPainter* painter,
                                const QWidget* widget) const;
    void draw_tool_button(const QStyleOptionComplex* option, QPainter* painter,
                          const QWidget* widget) const;
    void draw_tool_button_label(const QStyleOption* option, QPainter* painter,
                                const QWidget* widget) const;
    void draw_spin_box(const QStyleOptionComplex* option, QPainter* painter,
                       const QWidget* widget) const;
    void draw_combo_box(const QStyleOptionComplex* option, QPainter* painter,
                        const QWidget* widget) const;
    void draw_slider(const QStyleOptionComplex* option, QPainter* painter,
                     const QWidget* widget) const;
    void draw_scroll_bar(const QStyleOptionComplex* option, QPainter* painter,
                         const QWidget* widget) const;
    void draw_group_box(const QStyleOptionComplex* option, QPainter* painter,
                        const QWidget* widget) const;
    void draw_progress_bar(const QStyleOption* option, QPainter* painter) const;
    void draw_tab_shape(const QStyleOption* option, QPainter* painter) const;
    void draw_header_section(const QStyleOption* option, QPainter* painter) const;
    [[nodiscard]] QRect scroll_bar_rect(const QStyleOptionComplex* option, SubControl sub) const;
    [[nodiscard]] QRect slider_rect(const QStyleOptionComplex* option, SubControl sub) const;
    [[nodiscard]] QRect spin_box_rect(const QStyleOptionComplex* option, SubControl sub) const;
    [[nodiscard]] QRect combo_box_rect(const QStyleOptionComplex* option, SubControl sub) const;

    // style_windows.cpp
    /// A metric of menus, bars, splitters and title bars; -1 for any other.
    [[nodiscard]] int window_metric(PixelMetric metric, const QStyleOption* option,
                                    const QWidget* widget) const;
    /// The size of a menu item or a menu bar item; invalid for any other type.
    [[nodiscard]] QSize window_contents_size(ContentsType type, const QStyleOption* option,
                                             const QSize& size, const QWidget* widget) const;
    /// Draws a primitive of menus, bars, tool tips and floating windows; false for any other.
    bool draw_window_primitive(PrimitiveElement element, const QStyleOption* option,
                               QPainter* painter, const QWidget* widget) const;
    /// Draws a control of menus, bars, splitters and size grips; false for any other.
    bool draw_window_control(ControlElement element, const QStyleOption* option, QPainter* painter,
                             const QWidget* widget) const;
    void draw_menu_item(const QStyleOption* option, QPainter* painter, const QWidget* widget) const;
    void draw_menu_bar_item(const QStyleOption* option, QPainter* painter,
                            const QWidget* widget) const;
    void draw_tool_bar(const QStyleOption* option, QPainter* painter) const;
    void draw_splitter(const QStyleOption* option, QPainter* painter) const;
    void draw_size_grip(const QStyleOption* option, QPainter* painter) const;
    void draw_title_bar(const QStyleOptionComplex* option, QPainter* painter,
                        const QWidget* widget) const;
    void draw_window_frame(const QStyleOption* option, QPainter* painter,
                           const QWidget* widget) const;
    void draw_mdi_controls(const QStyleOptionComplex* option, QPainter* painter) const;
    [[nodiscard]] QSize menu_item_size(const QStyleOption* option, const QSize& size) const;
    [[nodiscard]] QRect title_bar_rect(const QStyleOptionComplex* option, SubControl sub,
                                       const QWidget* widget) const;
    /// The parts of a group box; its title as wide as it is written (semi-bold).
    [[nodiscard]] QRect group_box_rect(const QStyleOptionComplex* option, SubControl sub,
                                       const QWidget* widget) const;
};

/// Drawing helpers shared by the two files of the style.
namespace style_paint {

/// A rectangle for a 1 px pen: inset by half a pixel, so that the line covers whole pixels.
[[nodiscard]] QRectF line_rect(const QRect& rect);

/// A rounded rectangle filled with fill and outlined with a 1 px line (no line if border is
/// transparent, no fill if fill is transparent).
void rounded(QPainter* painter, const QRect& rect, double radius, const QColor& fill,
             const QColor& border);

/// A chevron that points in the direction of arrow (Qt::UpArrow and so on) in the middle of rect,
/// about size pixels wide.
void chevron(QPainter* painter, const QRectF& rect, Qt::ArrowType arrow, const QColor& colour,
             double size = 8.0, double width = 1.4);

/// A check mark in the middle of rect.
void check_mark(QPainter* painter, const QRectF& rect, const QColor& colour, double width = 1.6);

/// The surface an item of the view is drawn on: its viewport's background colour.
[[nodiscard]] QColor view_surface(const QStyleOption* option, const QWidget* widget);

} // namespace style_paint

} // namespace starbench::app
