// SPDX-License-Identifier: GPL-3.0-or-later

// The tools of the image windows, and among them the selection tools: shapes drawn with the mouse
// in an image window that make the selection (Document::select_shape), as steps of the history on
// a worker thread like the other steps on the selection.
//
// Tools. Pointer (the view as it always was: drag to pan, wheel to zoom, the values under the
// pointer in the status line), Rectangle, Ellipse, Lasso (freehand) and Polygon Lasso, chosen in
// the tool bars at the top of the main window or at the top of the Selection menu, with the keys
// P, R, E, L and Shift+L, and the Magic Wand (W, magic_wand.h); and the painting tools Brush,
// Eraser, Clone Stamp, Healing Brush, Spot Healing Brush and Gradient (B, X, S, J, Shift+J and
// G, paint_tools.h, clone_stamp.h, gradient_tool.h) and the Move tool (V, move_tool.h), also
// in the Layer menu.
//
// The tools lie in four tool bars, each of which moves, floats and hides on its own
// (SectionBar, panel_dock.h): Undo and Redo (put there by the main window), Pointer and Move
// (the tools that act on the view and on the layers as they are), Selection Tools (the shapes and
// the magic wand) and Painting Tools (brush, eraser, stamp, healing brushes, gradient). The
// tools of all bars are one exclusive choice. After them, in a bar of their own that stays at the
// top, are the options of the active tool: the feather radius of the selection tools (in pixels, 0
// for none; kept while the program runs, not written to the settings) or the options of the
// painting tools. A hint says what the tool does now (hint, hint_changed); the main window shows it
// in its status line at rest (status_line.h).
//
// Keys and modifiers, the same for every tool:
// - The modifier keys held when a shape starts choose how it combines with the selection there
//   is: none replaces it, Shift adds to it, Ctrl subtracts from it, Shift+Ctrl intersects with
//   it (Ctrl is the Command key on macOS). The pointer (a cross with +, - or x) and the options
//   bar say which.
// - Ellipses start at the centre, rectangles at a corner. C switches between the centre and
//   a corner of the bounding box for the current drag. Ctrl moves the shape, Alt rotates it.
//   Shift makes a square or circle while resizing and snaps to 15 degrees while rotating.
//   A modifier held since the start counts only once it has been released and pressed again.
// - Escape cancels the shape in progress. The polygon lasso adds a corner with each click and is
//   closed by a double-click, by Enter or by a click on its first corner; Backspace takes back
//   the last corner.
// - Panning and zooming work as always: the wheel zooms, the middle button pans, and so does the
//   left button while Space is held.
// - A click without dragging (Rectangle, Ellipse, Lasso) with no modifier clears the selection.
//
// While a shape is drawn its outline follows the pointer in the view, at every zoom and scroll
// position: shapes are kept in image coordinates (ImageView::image_point_at) and drawn through
// the view's current placement.

#pragma once

#include <starbench/layer.h>
#include <starbench/selection_shape.h>

#include <QCursor>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

class QAction;
class QActionGroup;
class QDoubleSpinBox;
class QMenu;
class QPainter;
class QToolBar;
class QWidget;

namespace starbench::app {

class ImageWindow;
class MainWindow;

enum class SelectionTool {
    pointer,
    rectangle,
    ellipse,
    lasso,
    polygon,
    brush,
    eraser,
    clone_stamp,
    gradient,
    wand,
    move,
    healing_brush,
    spot_healing_brush
};

/// Whether the tool draws a selection shape (rectangle, ellipse, lasso, polygon).
[[nodiscard]] bool is_shape_tool(SelectionTool tool) noexcept;
/// Whether the tool paints (brush, eraser, clone stamp, healing brushes; paint_tools.h).
[[nodiscard]] bool is_paint_tool(SelectionTool tool) noexcept;

/// The combination chosen by the modifier keys held when a selection starts: none replaces the
/// selection, Shift adds to it, Ctrl subtracts from it, Shift+Ctrl intersects with it.
[[nodiscard]] SelectionCombination combination_for(Qt::KeyboardModifiers modifiers);
/// "Add to the selection" and so on, for the options bar.
[[nodiscard]] QString combination_words(SelectionCombination combination);
/// The pointer of the selection tools: a cross with a sign for the combination.
[[nodiscard]] QCursor tool_cursor(SelectionCombination combination);

class GradientTools;
class MoveTools;
class PaintTools;
class WandTools;

/// The tool choice of the main window, its options bar, and a ShapeTool in every image window.
class SelectionTools : public QObject {
    Q_OBJECT

  public:
    /// Adds the selection tools to the menu and all tools to the tool bars of the window, and a
    /// ShapeTool and a PaintTool to every image window, open now or later. The steps the tools
    /// start belong to owner (their outcome goes to owner's step_finished and step_refused).
    /// window must outlive this.
    SelectionTools(MainWindow& window, QMenu* menu, QObject* owner);

    [[nodiscard]] SelectionTool tool() const noexcept { return tool_; }
    void set_tool(SelectionTool tool);

    /// The feather radius of new shapes in pixels: 0 for none, otherwise 0.3 to 5000.
    [[nodiscard]] double feather() const noexcept { return feather_; }
    void set_feather(double radius);

    [[nodiscard]] QObject* owner() const noexcept { return owner_; }
    [[nodiscard]] QAction* action(SelectionTool tool) const;
    /// The tool bars in their order: Undo and Redo, Pointer and Move, Selection Tools, Painting
    /// Tools.
    [[nodiscard]] const std::vector<QToolBar*>& tool_bars() const noexcept { return bars_; }
    /// The tool bar that holds the button of the tool.
    [[nodiscard]] QToolBar* tool_bar(SelectionTool tool) const;
    /// The bar of the options of the active tool, laid out as a row; it stays at the top.
    [[nodiscard]] QToolBar* options_bar() const noexcept { return options_; }
    /// Puts commands that are not tools (undo and redo) in the first tool bar, as buttons of the
    /// tools' size. The actions must have icons.
    void put_commands_first(const QList<QAction*>& commands);
    /// The options and the tools of painting.
    [[nodiscard]] PaintTools& paint_tools() const noexcept { return *paint_; }
    /// The options and the tools of the gradient and the fill command, and of the magic wand.
    [[nodiscard]] GradientTools& gradient_tools() const noexcept { return *gradient_; }
    [[nodiscard]] WandTools& wand_tools() const noexcept { return *wand_; }
    /// The move tool and the commands of Layer > Transform.
    [[nodiscard]] MoveTools& move_tools() const noexcept { return *move_; }
    /// What the tool does now, or what is said in its place (set_hint_override); the status
    /// line of the main window shows it at rest.
    [[nodiscard]] const QString& hint() const noexcept { return hint_; }

    /// What a shape tool is doing, for the options bar; empty gives back the tool's description
    /// for a new shape combined by combination.
    void show_activity(const QString& text,
                       SelectionCombination combination = SelectionCombination::replace);
    /// While text is not empty, the hint is text instead of what the tool says: the Free
    /// Transform window (transform_window.h) says there what its handles on the image do. Empty
    /// gives the hint back to the tool.
    void set_hint_override(const QString& text);

    /// The name of a tool, for the user.
    [[nodiscard]] static QString tool_name(SelectionTool tool);

  signals:
    void tool_changed(starbench::app::SelectionTool tool);
    void hint_changed(const QString& hint);

  private:
    void image_opened(ImageWindow* window);
    /// Shows the options of the tool in the options bar: the feather radius or those of
    /// painting.
    void show_options();
    /// Makes the hint what the tool says or what is said in its place.
    void show_hint();

    MainWindow& window_;
    QObject* owner_;
    SelectionTool tool_ = SelectionTool::pointer;
    double feather_ = 0.0;
    static constexpr std::size_t tool_count =
        static_cast<std::size_t>(SelectionTool::spot_healing_brush) + 1;
    std::array<QAction*, tool_count> actions_{};
    /// The tool bars, and for each tool the one that holds its button.
    std::vector<QToolBar*> bars_;
    std::array<QToolBar*, tool_count> bar_of_{};
    QToolBar* options_ = nullptr;
    QDoubleSpinBox* feather_box_ = nullptr;
    /// The actions of the options bar that hold the feather radius, shown for the selection
    /// tools.
    std::vector<QAction*> feather_actions_;
    PaintTools* paint_ = nullptr;
    GradientTools* gradient_ = nullptr;
    WandTools* wand_ = nullptr;
    MoveTools* move_ = nullptr;
    /// What the tool says, what is said instead while not empty (set_hint_override), and the
    /// hint that follows from the two.
    QString tool_line_;
    QString hint_override_;
    QString hint_;
};

/// Draws shapes in the view of one image window with the tool of SelectionTools, and makes the
/// selection from them through the window's session. Watches the view's events; lives as long as
/// the view.
class ShapeTool : public QObject {
    Q_OBJECT

  public:
    ShapeTool(SelectionTools& tools, ImageWindow& window);

    /// Whether a shape is being drawn.
    [[nodiscard]] bool drawing() const noexcept { return state_ != State::idle; }
    /// The shape in progress in image coordinates, as it would be made now.
    [[nodiscard]] std::optional<SelectionShape> shape() const;
    /// How the shape in progress combines, or how a shape started now would with the modifier
    /// keys held now.
    [[nodiscard]] SelectionCombination combination() const;
    /// Ends the shape in progress without making a selection.
    void cancel();

    /// Draws the outline of the shape in progress in widget coordinates of the view.
    void paint(QPainter& painter) const;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    enum class State { idle, dragging, polygon };

    void press(QPointF position, Qt::KeyboardModifiers modifiers);
    void move(QPointF position, Qt::KeyboardModifiers modifiers);
    void release(QPointF position, Qt::KeyboardModifiers modifiers);
    [[nodiscard]] bool dragging_box() const;
    void move_box(QPointF point);
    void toggle_box_origin();
    [[nodiscard]] QPointF corner_offset(QPointF local_delta) const;
    [[nodiscard]] bool rotating() const;
    [[nodiscard]] bool moving_centre() const;
    void double_click(QPointF position);
    /// Makes the selection from the shape in progress.
    void finish();
    void track_modifiers(Qt::KeyboardModifiers modifiers);
    void modifiers_changed(Qt::KeyboardModifiers modifiers);
    void update_view();
    void update_cursor();
    void update_activity();
    [[nodiscard]] QPointF image_point(QPointF position) const;
    /// The corners of the rectangle or the ellipse, with the constraints that apply now.
    [[nodiscard]] std::pair<QPointF, QPointF> box() const;
    [[nodiscard]] bool constrained() const;
    /// Whether a widget position lies on the first corner of the polygon.
    [[nodiscard]] bool on_first_corner(QPointF position) const;

    SelectionTools& tools_;
    QPointer<ImageWindow> window_;
    QWidget* outline_ = nullptr;
    State state_ = State::idle;
    SelectionTool kind_ = SelectionTool::pointer;
    SelectionCombination combination_ = SelectionCombination::replace;
    /// The modifiers known now, and those held since the shape started.
    Qt::KeyboardModifiers modifiers_;
    Qt::KeyboardModifiers held_since_start_;
    bool space_ = false;
    /// Whether the left button was pressed for the tool (not for panning) and is still down.
    bool pressing_ = false;
    /// The press in widget coordinates, and whether the pointer has left it since.
    QPointF press_;
    bool moved_ = false;
    // For rectangles and ellipses, two corners before rotation, or centre and corner
    // when from_centre_ is set. All three positions are in image coordinates.
    bool from_centre_ = false;
    QPointF anchor_;
    QPointF current_;
    QPointF last_pointer_;
    double rotation_ = 0.0;
    double unsnapped_ = 0.0;
    std::optional<QPointF> hover_;
    std::vector<QPointF> points_;
    /// The cursors for the combinations, by SelectionCombination.
    std::array<QCursor, 4> cursors_;
};

} // namespace starbench::app
