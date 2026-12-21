// SPDX-License-Identifier: GPL-3.0-or-later

// The layout of an image window's view and its scroll bars (image_window.h). The room the window
// gives the view is shared by the view, a horizontal scroll bar along its bottom and a vertical
// one along its right edge, and the plain corner between them; view, bars and corner are children
// of the image window, so that the view keeps its place in the window and the overlays of the
// tools, which are children of the view, keep their coordinates.
//
// When a bar shows. A bar shows exactly when the image at the view's zoom is larger than the view
// in its direction (scroll_bars_needed): the size of the image on the screen, rounded up as Fit
// Window to Image rounds it (ImageView::size_for), is compared with the room, and where one bar
// shows the other direction is compared with the room less the bar. The answer depends only on
// the room, the zoom and the size of the image, never on the size the view has at the moment, so
// that a bar appearing cannot make itself or the other vanish again. The zoom does not follow the
// bars: Zoom to Fit and Zoom to Whole-Ratio Fit fit the room (ImageView::room), so that a fitted
// image shows no bar, and a bar that appears takes its room from the view as a smaller window
// would: the image point at the view's top left corner stays, the zoom stays.
//
// Keeping in step. A bar counts in pixels of the widget at the view's zoom: its range is how far
// the view can be moved over the image (rounded up, so that the last fraction of a pixel can be
// reached), its page step the view's extent, its value the view's position. Whenever the view
// changes (ImageView::view_changed: zoom, pan, fitting, the size of what is shown, a copy of a
// look, an MCP call), the bars are laid out again and set without signals; only a bar the user
// moves (the handle, a click in the trough, the wheel over it) moves the view, and the view is
// then where the bar says, so that a bar never moves the view by rounding. The bars take no
// focus: the keys go to the view as before.
//
// The bars are those of the program's style (style_controls.h): thin, on the panel colour, which
// the corner shares.

#pragma once

#include <QLayout>
#include <QSize>
#include <QWidget>

#include <vector>

class QScrollBar;

namespace starbench::app {

class ImageView;

/// Which scroll bars a view needs that shows an image of shown widget pixels (ImageView::size_for)
/// in a room of room widget pixels, with bars thickness pixels thick.
struct ScrollBarsNeeded {
    bool horizontal = false;
    bool vertical = false;
};
[[nodiscard]] ScrollBarsNeeded scroll_bars_needed(QSize shown, QSize room, int thickness);

class ImageViewLayout final : public QLayout {
    Q_OBJECT

  public:
    /// Lays out view in the room it is given, with two scroll bars and a corner made as children
    /// of window (the view's parent). The least size of the room is the view's least size; the
    /// view itself may become smaller by the bars.
    ImageViewLayout(ImageView& view, QWidget& window);
    ~ImageViewLayout() override;

    ImageViewLayout(const ImageViewLayout&) = delete;
    ImageViewLayout& operator=(const ImageViewLayout&) = delete;
    ImageViewLayout(ImageViewLayout&&) = delete;
    ImageViewLayout& operator=(ImageViewLayout&&) = delete;

    [[nodiscard]] QScrollBar& horizontal_bar() const noexcept { return *horizontal_; }
    [[nodiscard]] QScrollBar& vertical_bar() const noexcept { return *vertical_; }
    [[nodiscard]] QWidget& corner() const noexcept { return *corner_; }
    /// The thickness of a bar, in widget pixels.
    [[nodiscard]] int bar_thickness() const;
    /// The room of the view and its bars.
    [[nodiscard]] QSize room() const { return geometry().size(); }

    void addItem(QLayoutItem* item) override;
    [[nodiscard]] int count() const override;
    [[nodiscard]] QLayoutItem* itemAt(int index) const override;
    QLayoutItem* takeAt(int index) override;
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSize() const override;
    [[nodiscard]] Qt::Orientations expandingDirections() const override;
    void setGeometry(const QRect& rect) override;

  private:
    /// Shows the bars the view needs in the room and gives the view the rest.
    void arrange();
    /// Sets the bars from the view, without signals.
    void set_bars();
    /// A bar was moved by the user: the view follows.
    void bar_moved(Qt::Orientation orientation, int value);

    ImageView& view_;
    QScrollBar* horizontal_;
    QScrollBar* vertical_;
    QWidget* corner_;
    std::vector<QLayoutItem*> items_;
    /// The least size of the room.
    QSize least_;
    bool arranging_ = false;
};

} // namespace starbench::app
