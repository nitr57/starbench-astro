// SPDX-License-Identifier: GPL-3.0-or-later

// The symbols of the program: one set of line icons, drawn by the program itself as vectors, so
// that they are sharp at every size and device pixel ratio and share one hand.
//
// Design. Every icon is drawn on a grid of 16 by 16 units with about 1.5 units of air around it,
// in lines 1.4 units wide with round caps and joins; only what must be solid (the pupil of the
// eye, the ferrule and tip of the brush, the knobs of the sliders, the image and the whole pixels
// of the view commands, the colon of "1:1") is filled. The selection tools draw their
// shapes in dashes, as the selection is drawn on the image. At 16 pixels on a ratio of 1 the
// lines along the axes are placed on pixel centres (or edges, where the line is an even number
// of pixels wide), so that they are crisp rather than smeared over two pixels; other sizes and
// ratios scale the same drawing.
//
// draw_icon() draws an icon in a given colour, for code that paints rows and overlays itself.
// line_icon() makes a QIcon for buttons, actions and menus whose engine draws the icon at the
// size and ratio asked for, in a colour of the application's palette chosen by the icon's mode
// and state (icon_ink()); it reads the palette each time, so that a changed palette shows at
// once.

#pragma once

#include <QColor>
#include <QIcon>
#include <QPainterPath>
#include <QRectF>
#include <QTransform>

#include <cmath>
#include <functional>
#include <span>

class QPainter;
class QPalette;

namespace starbench::app {

enum class Icon {
    // The tools of the tool strip.
    pointer,
    move,
    rectangle,
    ellipse,
    lasso,
    polygon_lasso,
    magic_wand,
    brush,
    eraser,
    clone_stamp,
    healing_brush,
    spot_healing_brush,
    gradient,
    // Panels, lists and buttons.
    eye,
    eye_closed,
    chevron_up,
    chevron_down,
    chevron_left,
    chevron_right,
    arrow_up,
    arrow_down,
    plus,
    bin,
    folder,
    mask,
    adjustment,
    search,
    pin,
    pin_loose,
    // What a process window acts on: a ring with marks at its four sides and its centre.
    target,
    sliders,
    console,
    close,
    minimise,
    maximise,
    restore,
    check,
    warning,
    // The view commands of image windows: fit the window to the image, zoom to fit, zoom to a
    // whole ratio that fits, and actual pixels (1:1).
    fit_window_to_image,
    zoom_to_fit,
    zoom_to_whole_ratio_fit,
    actual_pixels,
    // One step back in the history of an image, and one step forward again.
    undo,
    redo,
    // Where a state of the history is kept: in memory, recomputed when needed, on disk.
    in_memory,
    recomputed,
    on_disk,
    // A point of a layer's frame, and the chosen one.
    frame_point,
    frame_point_chosen,
    // The mark of a selection on the image: switched off, on, and on but inverted.
    selection_off,
    selection_on,
    selection_inverted,
    // The grip of a panel's header: where the panel is taken to drag it elsewhere.
    grip,
    // A window taken out of the main window: the frame left open at its corner, and the arrow
    // leaving through it.
    float_out,
    // The help button of a title bar, which dialogues may ask for.
    help,
};

/// Every icon, in the order of the enumeration.
[[nodiscard]] std::span<const Icon> all_icons();

/// A short name of the icon in English, for tests and review sheets; not shown to users.
[[nodiscard]] const char* icon_identifier(Icon icon);

/// The side of the grid icons are designed on, and the width of their lines in its units.
inline constexpr double icon_grid = 16.0;
inline constexpr double icon_stroke = 1.4;

/// Draws the icon in the largest square centred in box, in the colour ink (its alpha included).
/// The painter's state is kept.
void draw_icon(QPainter& painter, Icon icon, const QRectF& box, const QColor& ink);

/// The colour of an icon in a mode and state, from the palette: the button text normally, the
/// bright text when the pointer is over it or when it is on (a checked button), the highlighted
/// text when it is selected (a selected row or menu item), and the disabled button text when it
/// is disabled. The style paints behind them what keeps a symbol at 3:1 at least (style_test.cpp
/// checks it): the hover fill, the checked fill, the selection, and the fill of controls under a
/// disabled checked button. On the selection the disabled ink falls below 3:1, so the style lifts
/// the icon of a disabled selected row to disabled_selected_text_colour(), the colour of the
/// row's text. The style draws the text beside an icon in the same colour as the icon (a tool
/// button's text is bright under the pointer and when on; a menu asks for the normal icon in the
/// row under the pointer, as its text stays).
[[nodiscard]] QColor icon_ink(const QPalette& palette, QIcon::Mode mode, QIcon::State state);

/// The icon as a QIcon, in the ink of icon_ink() for the application's palette.
[[nodiscard]] QIcon line_icon(Icon icon);

/// An icon that draws off in the state Off and on in the state On (a pin that is pushed in when
/// the button is checked).
[[nodiscard]] QIcon line_icon(Icon off, Icon on);

// For symbols drawn outside this file in the same hand (the symbols of the processes,
// process_symbols.h): the placement on the device's pixels and the drawing that draw_icon() uses.

/// Places lines on the pixels of the device. A line of an odd number of device pixels is sharp
/// when its centre lies on a pixel centre, one of an even number when it lies on a pixel edge;
/// an edge of a solid shape is sharp on a pixel edge. Coordinates are in units of the grid and
/// are moved by less than half a device pixel. Only a transform that scales and moves can be
/// matched; under any other every coordinate stays as it is.
class IconSnap {
  public:
    IconSnap() = default;
    explicit IconSnap(const QTransform& to_device) {
        if (to_device.type() > QTransform::TxScale || to_device.m11() == 0.0 ||
            to_device.m22() == 0.0) {
            return;
        }
        on_ = true;
        scale_x_ = to_device.m11();
        scale_y_ = to_device.m22();
        shift_x_ = to_device.dx();
        shift_y_ = to_device.dy();
        odd_x_ = std::lround(std::abs(scale_x_) * icon_stroke) % 2 == 1;
        odd_y_ = std::lround(std::abs(scale_y_) * icon_stroke) % 2 == 1;
    }

    /// A coordinate of the centre of a line.
    [[nodiscard]] double x(double value) const { return place(value, scale_x_, shift_x_, odd_x_); }
    [[nodiscard]] double y(double value) const { return place(value, scale_y_, shift_y_, odd_y_); }
    /// A coordinate of the edge of a solid shape.
    [[nodiscard]] double edge_x(double value) const {
        return place(value, scale_x_, shift_x_, false);
    }
    [[nodiscard]] double edge_y(double value) const {
        return place(value, scale_y_, shift_y_, false);
    }

  private:
    [[nodiscard]] double place(double value, double scale, double shift, bool centre) const {
        if (!on_) {
            return value;
        }
        const double device = scale * value + shift;
        // The small amount keeps a coordinate that lies on a pixel edge from falling to either
        // side by rounding.
        const double placed = centre ? std::floor(device + 1e-6) + 0.5 : std::round(device);
        return (placed - shift) / scale;
    }

    bool on_ = false;
    double scale_x_ = 1.0;
    double scale_y_ = 1.0;
    double shift_x_ = 0.0;
    double shift_y_ = 0.0;
    bool odd_x_ = true;
    bool odd_y_ = true;
};

/// A drawing on the grid in its units: lines, stroked with the icons' pen (icon_stroke wide,
/// round caps and joins), and solid shapes, filled with the ink.
struct IconDrawing {
    QPainterPath lines;
    QPainterPath solids;
};

/// Draws what make() gives for the placement on the painter's device as draw_icon() draws an
/// icon: in the largest square centred in box, in the colour ink (a translucent ink on a layer of
/// its own), keeping the painter's state.
void draw_icon_drawing(QPainter& painter, const std::function<IconDrawing(const IconSnap&)>& make,
                       const QRectF& box, const QColor& ink);

} // namespace starbench::app
