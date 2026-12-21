// SPDX-License-Identifier: GPL-3.0-or-later

// The strip along the left edge of an image window (image_window.h): about one line of text wide,
// with the name tab at the top and four small buttons at the bottom.
//
// The name tab shows the image's name written from top to bottom; a name that does not fit is
// cut with an ellipsis, and the tool tip gives all of it, with the file when the name is not the
// file name. A double-click on the tab renames the image, pressing it and dragging makes a copy
// of the image where it is dropped on the workspace, and its context menu offers both and Compare
// (image_comparison.h). The
// buttons are the window's view commands (ImageWindow::Command): Fit Window to Image, Zoom to
// Fit, Zoom to Whole-Ratio Fit and Actual Pixels (1:1), each with a tool tip that says what it
// does; their symbols are icons of the program's set (view_command_icon).
//
// While the image is compared with others (image_comparison.h), two more buttons stand above the
// four, Previous and Next Compared Image (set_comparing), set apart from them by a gap: they
// activate the compared image before or after this one, as View › Previous Image and Next Image
// do, so that the images can be blinked with the pointer or a finger, also where there is no
// keyboard. Otherwise they are hidden and take no room.
//
// The strip is a bar beside the image: the bar colour, a step brighter than the view, with a
// divider line along the view; no accent. The tab is quiet: its name in the text colour while
// the window is the active one and in the secondary text colour otherwise, the hover fill under
// the pointer. The strip runs the whole height of the window below its title bar, with the
// divider along all of it. The buttons are quiet tool buttons of one size, stacked at the bottom
// with a pixel of air to the window's lower edge, so that they stand in the corner by the image;
// the tab is the only place where the image's name shows while the window is open (the title bar
// shows what goes on in the image, image_window.h). When the window is too low for the tab and
// the buttons, the tab gives way first: it shrinks, cutting the name, and disappears when it
// would show less than a few letters; the buttons always fit, since the strip's minimum height is
// theirs.
//
// Drops. The strip is where the name tab of another image is dropped (image_drops.h): on the name
// tab to show this image as the other one is shown, anywhere else on the strip (and on the
// picture) to add the other image as a layer. While a drop would do something, the part it lands
// on is marked (set_drop_mark): the name tab, or the rest of the strip, with the checked fill of
// the bar and a frame in the accent colour, as the layers panel marks a drop into a group.

#pragma once

#include "icons.h"

#include <QKeySequence>
#include <QPoint>
#include <QString>
#include <QWidget>

#include <array>
#include <optional>

class QToolButton;

namespace starbench::app {

/// The commands of the strip's buttons and of the View menu, in the strip's order.
enum class ViewCommand {
    fit_window_to_image,
    zoom_to_fit,
    zoom_to_whole_ratio_fit,
    actual_pixels,
};

/// The four commands in the strip's order.
inline constexpr std::array<ViewCommand, 4> view_commands{
    ViewCommand::fit_window_to_image, ViewCommand::zoom_to_fit,
    ViewCommand::zoom_to_whole_ratio_fit, ViewCommand::actual_pixels};

/// The name of a command, as the View menu shows it (with the letter of its shortcut key).
[[nodiscard]] QString view_command_text(ViewCommand command);
/// What a command does, for its tool tip and status tip.
[[nodiscard]] QString view_command_tip(ViewCommand command);
/// The shortcut of a command in the View menu (empty if it has none).
[[nodiscard]] QKeySequence view_command_shortcut(ViewCommand command);
/// The object name of a command's button and of its action in the View menu.
[[nodiscard]] QString view_command_object_name(ViewCommand command);

/// The icon of a command (icons.h).
[[nodiscard]] Icon view_command_icon(ViewCommand command);

/// The name tab at the top of the strip.
class ImageNameTab : public QWidget {
    Q_OBJECT

  public:
    explicit ImageNameTab(QWidget* parent = nullptr);

    /// Shows the name; tool_tip is shown on the tab (it starts with the name).
    void set_name(const QString& name, const QString& tool_tip);
    [[nodiscard]] const QString& name() const noexcept { return name_; }
    /// The text the tab shows: the name, or its beginning with an ellipsis when it is cut.
    [[nodiscard]] QString shown_text() const;
    /// Whether the name is cut.
    [[nodiscard]] bool cut() const { return shown_text() != name_; }
    /// The height the tab would take to show the whole name.
    [[nodiscard]] int whole_height() const;
    /// The least height at which the tab shows anything: room for a few letters of a cut name,
    /// or the whole height of a name shorter than that ("M31").
    [[nodiscard]] int least_height() const;

    /// A picture of the name for a drag: the name written across, on the colour of a tab.
    [[nodiscard]] QPixmap drag_picture() const;
    /// Whether the tab's window is the active one: the active window of the workspace for a
    /// floating window, the active window of the program otherwise.
    [[nodiscard]] bool window_active() const;
    /// Whether a drop on the tab would do something now (ImageWindowStrip::set_drop_mark).
    [[nodiscard]] bool drop_marked() const noexcept { return drop_marked_; }
    void set_drop_marked(bool marked);

  signals:
    /// A double-click: the user wants to rename the image.
    void rename_requested();
    /// The tab was pressed and the pointer moved far enough: a drag of the image starts; at is
    /// the point where the tab was pressed, in the tab's coordinates.
    void drag_requested(QPoint at);
    /// The left button went down on the tab (before a click or a drag).
    void pressed();
    /// The context menu was asked for at the global point.
    void menu_requested(QPoint global);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

  private:
    QString name_;
    std::optional<QPoint> press_;
    bool drop_marked_ = false;
};

/// The part of the strip a drop of another image's name tab lands on (image_drops.h).
enum class StripDropMark {
    none,
    /// The name tab: the other image's view.
    name_tab,
    /// The rest of the strip: a new layer.
    rest,
};

/// The strip: the name tab and the four buttons.
class ImageWindowStrip : public QWidget {
    Q_OBJECT

  public:
    explicit ImageWindowStrip(QWidget* parent = nullptr);

    [[nodiscard]] ImageNameTab& tab() const noexcept { return *tab_; }
    [[nodiscard]] QToolButton* button(ViewCommand command) const;
    /// The buttons Previous and Next Compared Image, shown while the image is compared.
    [[nodiscard]] QToolButton* previous_button() const noexcept { return previous_; }
    [[nodiscard]] QToolButton* next_button() const noexcept { return next_; }
    /// Shows the two buttons of comparing, or hides them.
    void set_comparing(bool comparing);
    [[nodiscard]] bool comparing() const noexcept { return comparing_; }
    /// Shows the name in the tab (ImageNameTab::set_name) and gives the tab its height.
    void set_name(const QString& name, const QString& tool_tip);
    /// The side of a button.
    [[nodiscard]] int side() const;

    /// Marks the part of the strip a drop would land on, or nothing.
    void set_drop_mark(StripDropMark mark);
    [[nodiscard]] StripDropMark drop_mark() const noexcept { return drop_mark_; }
    /// The rest of the strip below the name tab, in the strip's coordinates: the whole strip
    /// while the tab has given way.
    [[nodiscard]] QRect rest_rect() const;

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  signals:
    void command_triggered(starbench::app::ViewCommand command);
    /// Previous (-1) or Next (1) Compared Image was clicked.
    void step_requested(int step);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

  private:
    /// The width of the strip: a button, the air around it and the divider.
    [[nodiscard]] int width_for_side() const;
    /// The height the buttons take at the bottom, those of comparing included while shown.
    [[nodiscard]] int buttons_height() const;
    void place();

    ImageNameTab* tab_;
    std::array<QToolButton*, view_commands.size()> buttons_{};
    QToolButton* previous_ = nullptr;
    QToolButton* next_ = nullptr;
    bool comparing_ = false;
    StripDropMark drop_mark_ = StripDropMark::none;
};

} // namespace starbench::app
