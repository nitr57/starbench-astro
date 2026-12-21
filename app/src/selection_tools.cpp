// SPDX-License-Identifier: GPL-3.0-or-later

#include "selection_tools.h"

#include "clone_stamp.h"
#include "gradient_tool.h"
#include "icons.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "magic_wand.h"
#include "main_window.h"
#include "move_tool.h"
#include "numbers.h"
#include "paint_tools.h"
#include "panel_dock.h"
#include "spacing.h"
#include "step_feedback.h"
#include "style.h"

#include <QAction>
#include <QActionGroup>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineF>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>
#include <QToolBar>
#include <QTransform>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace starbench::app {

namespace {

/// How far the pointer must move, in pixels of the screen, before a press becomes a drag.
constexpr double drag_distance = 3.0;
/// How close to the first corner a click closes the polygon, in pixels of the screen.
constexpr double closing_distance = 6.0;
/// The least distance between two points of a freehand line, in pixels of the screen.
constexpr double lasso_step = 1.5;

/// The side of a tool's button in the tool bars and of its icon, in pixels.
constexpr int tool_button_size = 30;
constexpr int tool_icon_size = 18;

std::size_t index_of(SelectionTool tool) { return static_cast<std::size_t>(tool); }

std::size_t index_of(SelectionCombination combination) {
    return static_cast<std::size_t>(combination);
}

} // namespace

SelectionCombination combination_for(Qt::KeyboardModifiers modifiers) {
    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    const bool control = modifiers.testFlag(Qt::ControlModifier);
    if (shift && control) {
        return SelectionCombination::intersect;
    }
    if (shift) {
        return SelectionCombination::add;
    }
    if (control) {
        return SelectionCombination::subtract;
    }
    return SelectionCombination::replace;
}

QString combination_words(SelectionCombination combination) {
    switch (combination) {
    case SelectionCombination::replace:
        break;
    case SelectionCombination::add:
        return SelectionTools::tr("Add to the selection");
    case SelectionCombination::subtract:
        return SelectionTools::tr("Subtract from the selection");
    case SelectionCombination::intersect:
        return SelectionTools::tr("Intersect with the selection");
    }
    return SelectionTools::tr("New selection");
}

namespace {

// Allow Shift for a square or circle, but leave shortcuts such as Ctrl+C alone.
bool is_origin_key(const QKeyEvent& key) {
    return key.key() == Qt::Key_C && !(key.modifiers() & ~Qt::ShiftModifier);
}

QString number(double value) { return QString::number(value, 'f', 1); }

/// Draws the outline of a shape: a black line under white dashes, visible on any image.
void stroke(QPainter& painter, const QPainterPath& path) {
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 220), 1.0));
    painter.drawPath(path);
    QPen dashes(Qt::white, 1.0, Qt::CustomDashLine, Qt::FlatCap);
    dashes.setDashPattern({4.0, 4.0});
    painter.setPen(dashes);
    painter.drawPath(path);
}

/// The symbol of a tool in the tool bars and the menus.
Icon tool_symbol(SelectionTool tool) {
    switch (tool) {
    case SelectionTool::pointer:
        break;
    case SelectionTool::rectangle:
        return Icon::rectangle;
    case SelectionTool::ellipse:
        return Icon::ellipse;
    case SelectionTool::lasso:
        return Icon::lasso;
    case SelectionTool::polygon:
        return Icon::polygon_lasso;
    case SelectionTool::brush:
        return Icon::brush;
    case SelectionTool::eraser:
        return Icon::eraser;
    case SelectionTool::clone_stamp:
        return Icon::clone_stamp;
    case SelectionTool::healing_brush:
        return Icon::healing_brush;
    case SelectionTool::spot_healing_brush:
        return Icon::spot_healing_brush;
    case SelectionTool::gradient:
        return Icon::gradient;
    case SelectionTool::wand:
        return Icon::magic_wand;
    case SelectionTool::move:
        return Icon::move;
    }
    return Icon::pointer;
}

} // namespace

QCursor tool_cursor(SelectionCombination combination) {
    constexpr int size = 32;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    const QPointF centre(10.5, 10.5);
    const auto cross = [&](const QColor& colour, double width) {
        painter.setPen(QPen(colour, width, Qt::SolidLine, Qt::FlatCap));
        painter.drawLine(QPointF(centre.x(), 1), QPointF(centre.x(), 8));
        painter.drawLine(QPointF(centre.x(), 13), QPointF(centre.x(), 20));
        painter.drawLine(QPointF(1, centre.y()), QPointF(8, centre.y()));
        painter.drawLine(QPointF(13, centre.y()), QPointF(20, centre.y()));
    };
    cross(Qt::black, 3.0);
    cross(Qt::white, 1.0);
    if (combination != SelectionCombination::replace) {
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF badge(18, 18, 12, 12);
        painter.setPen(QPen(Qt::black, 1.0));
        painter.setBrush(Qt::white);
        painter.drawRect(badge.adjusted(0.5, 0.5, -0.5, -0.5));
        painter.setPen(QPen(Qt::black, 1.6, Qt::SolidLine, Qt::FlatCap));
        const QPointF mid = badge.center();
        if (combination == SelectionCombination::intersect) {
            painter.drawLine(mid + QPointF(-3, -3), mid + QPointF(3, 3));
            painter.drawLine(mid + QPointF(-3, 3), mid + QPointF(3, -3));
        } else {
            painter.drawLine(mid + QPointF(-3.5, 0), mid + QPointF(3.5, 0));
            if (combination == SelectionCombination::add) {
                painter.drawLine(mid + QPointF(0, -3.5), mid + QPointF(0, 3.5));
            }
        }
    }
    painter.end();
    return QCursor(pixmap, 10, 10);
}

namespace {

/// The outline of the shape in progress, drawn over the view; mouse events pass through it.
class ShapeOutline final : public QWidget {
  public:
    ShapeOutline(const ShapeTool& tool, QWidget* view) : QWidget(view), tool_(tool) {
        setObjectName(QStringLiteral("shape_outline"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(view->rect());
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        if (!tool_.drawing()) {
            return;
        }
        QPainter painter(this);
        tool_.paint(painter);
    }

  private:
    const ShapeTool& tool_;
};

} // namespace

bool is_shape_tool(SelectionTool tool) noexcept {
    return tool == SelectionTool::rectangle || tool == SelectionTool::ellipse ||
           tool == SelectionTool::lasso || tool == SelectionTool::polygon;
}

bool is_paint_tool(SelectionTool tool) noexcept {
    return tool == SelectionTool::brush || tool == SelectionTool::eraser ||
           tool == SelectionTool::clone_stamp || tool == SelectionTool::healing_brush ||
           tool == SelectionTool::spot_healing_brush;
}

// --- SelectionTools -----------------------------------------------------------------------------

SelectionTools::SelectionTools(MainWindow& window, QMenu* menu, QObject* owner)
    : QObject(owner), window_(window), owner_(owner) {
    // The steps of the tools (shapes, strokes, moves, gradients) follow the hand one after the
    // other: their image marks no end of them, only a step that runs long (step_feedback.h).
    if (owner_ != nullptr) {
        owner_->setProperty(StepMark::quiet_ending_property, true);
    }
    struct Entry {
        SelectionTool tool;
        QString text;
        QString name;
        QKeySequence key;
        QString tip;
    };
    const Entry entries[] = {
        {SelectionTool::pointer, tr("&Pointer"), QStringLiteral("tool_pointer"),
         QKeySequence(Qt::Key_P),
         tr("Drag to move the image, turn the wheel to zoom; the status line reads the values "
            "under the pointer.")},
        {SelectionTool::move, tr("&Move"), QStringLiteral("tool_move"), QKeySequence(Qt::Key_V),
         tr("Drag to move the active layer by whole pixels; Shift keeps the move horizontal or "
            "vertical, the arrow keys move it by 1 pixel (with Shift by 10), Esc cancels.")},
        {SelectionTool::rectangle, tr("&Rectangle Selection"), QStringLiteral("tool_rectangle"),
         QKeySequence(Qt::Key_R),
         tr("Drag from a corner. Press C while dragging to switch to the centre. Hold Alt to "
            "rotate, Ctrl to move or Shift for a square. Shift during rotation snaps to 15° "
            "steps.")},
        {SelectionTool::ellipse, tr("&Ellipse Selection"), QStringLiteral("tool_ellipse"),
         QKeySequence(Qt::Key_E),
         tr("Drag from the centre. Press C while dragging to switch to a corner of the bounding "
            "box. Hold Alt to rotate, Ctrl to move or Shift for a circle. Shift during rotation "
            "snaps to 15° steps.")},
        {SelectionTool::lasso, tr("&Lasso"), QStringLiteral("tool_lasso"), QKeySequence(Qt::Key_L),
         tr("Draw around what to select with the button held; releasing it closes the line.")},
        {SelectionTool::polygon, tr("Pol&ygon Lasso"), QStringLiteral("tool_polygon"),
         QKeySequence(Qt::SHIFT | Qt::Key_L),
         tr("Click the corners of what to select; double-click, Enter or a click on the first "
            "corner closes it, Backspace takes back the last corner.")},
        {SelectionTool::wand, tr("Magic &Wand"), QStringLiteral("tool_wand"),
         QKeySequence(Qt::Key_W),
         tr("Click to select the pixels similar to the one under the pointer, within the "
            "tolerance in the options bar.")},
        {SelectionTool::brush, tr("&Brush"), QStringLiteral("tool_brush"), QKeySequence(Qt::Key_B),
         tr("Paints on the active layer, or on its mask when the mask is chosen, with the value "
            "in the options bar; Ctrl+click picks the value from the image, [ and ] change the "
            "size, Esc cancels a stroke.")},
        {SelectionTool::eraser, tr("E&raser"), QStringLiteral("tool_eraser"),
         QKeySequence(Qt::Key_X),
         tr("Hides the active layer where you paint, through its mask (added if it has none), so "
            "that the layers below show; on a chosen mask it paints black. [ and ] change the "
            "size, Esc cancels a stroke.")},
        {SelectionTool::clone_stamp, tr("&Clone Stamp"), QStringLiteral("tool_clone_stamp"),
         QKeySequence(Qt::Key_S),
         tr("Paints on the active layer with pixels taken from another place of the image: "
            "Ctrl+click sets where they come from. [ and ] change the size, Esc cancels a "
            "stroke.")},
        {SelectionTool::healing_brush, tr("&Healing Brush"), QStringLiteral("tool_healing_brush"),
         QKeySequence(Qt::Key_J),
         tr("Ctrl+click a clean area, then paint over the artefact. The source texture adapts "
            "to the local brightness and colour when you release the brush.")},
        {SelectionTool::spot_healing_brush, tr("S&pot Healing Brush"),
         QStringLiteral("tool_spot_healing_brush"), QKeySequence(Qt::SHIFT | Qt::Key_J),
         tr("Click or paint over a defect with a slightly wider brush. On release the brush "
            "chooses nearby texture and matches it to the surrounding brightness and colour.")},
        {SelectionTool::gradient, tr("&Gradient"), QStringLiteral("tool_gradient"),
         QKeySequence(Qt::Key_G),
         tr("Drag from where a gradient starts to where it ends, on the active layer or on its "
            "mask when the mask is chosen; Shift keeps the direction to steps of 45°, Esc "
            "cancels.")},
    };
    const QString combine_tip =
        tr("Before the first click, hold Shift to add (+), Ctrl to subtract (−) or "
           "Shift+Ctrl to intersect (×). Esc cancels.");

    // The tool bars: undo and redo (from the main window), looking and moving, selecting,
    // painting.
    for (const auto& [title, name] :
         {std::pair{tr("Undo and Redo"), QStringLiteral("undo_redo_bar")},
          std::pair{tr("Pointer and Move"), QStringLiteral("pointer_move_bar")},
          std::pair{tr("Selection Tools"), QStringLiteral("selection_tool_bar")},
          std::pair{tr("Painting Tools"), QStringLiteral("painting_tool_bar")}}) {
        auto* bar = new SectionBar(title, name, &window_);
        bar->setMovable(false);
        bar->setFloatable(false);
        bar->setIconSize(QSize(tool_icon_size, tool_icon_size));
        bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
        bars_.push_back(bar);
    }
    const auto bar_for = [this](SelectionTool tool) {
        if (tool == SelectionTool::pointer || tool == SelectionTool::move) {
            return bars_[1];
        }
        if (is_shape_tool(tool) || tool == SelectionTool::wand) {
            return bars_[2];
        }
        return bars_[3];
    };

    // One exclusive choice across the bars.
    auto* group = new QActionGroup(this);
    group->setExclusive(true);
    for (const Entry& entry : entries) {
        // The painting tools and the move tool are not selection tools; the main window puts
        // them in the Layer menu.
        const bool selects = !is_paint_tool(entry.tool) && entry.tool != SelectionTool::gradient &&
                             entry.tool != SelectionTool::move;
        const QIcon icon = line_icon(tool_symbol(entry.tool));
        QAction* action =
            selects ? menu->addAction(icon, entry.text) : new QAction(icon, entry.text, this);
        action->setObjectName(entry.name);
        action->setCheckable(true);
        action->setChecked(entry.tool == tool_);
        action->setShortcut(entry.key);
        const bool combines = is_shape_tool(entry.tool) || entry.tool == SelectionTool::wand;
        const auto title =
            QStringLiteral("%1 (%2)").arg(QString(entry.text).remove(QLatin1Char('&')),
                                          entry.key.toString(QKeySequence::NativeText));
        action->setStatusTip(combines ? entry.tip + QLatin1Char(' ') + combine_tip : entry.tip);
        action->setToolTip(combines ? title + QLatin1Char('\n') + combine_tip : title);
        group->addAction(action);
        QToolBar* bar = bar_for(entry.tool);
        bar->addAction(action);
        if (QWidget* button = bar->widgetForAction(action)) {
            button->setFixedSize(tool_button_size, tool_button_size);
        }
        bar_of_[index_of(entry.tool)] = bar;
        actions_[index_of(entry.tool)] = action;
        connect(action, &QAction::triggered, this, [this, tool = entry.tool] { set_tool(tool); });
    }
    menu->addSeparator();

    // The options of the active tool, in a row of their own after the tools.
    options_ = new QToolBar(tr("Tool Options"), &window_);
    options_->setObjectName(QStringLiteral("tool_options"));
    options_->setMovable(false);
    options_->setFloatable(false);
    options_->setIconSize(QSize(tool_icon_size, tool_icon_size));
    options_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    feather_actions_.push_back(options_->addSeparator());
    auto* feather_label = new QLabel(tr("Feather:"), options_);
    // The gaps are those of the options of the other tools (spacing.h), the tool bar's spacing
    // counted in: a related step before the label and a tight one to its field.
    feather_label->setContentsMargins(spacing::related - tool_bar_item_spacing, 0,
                                      spacing::tight - tool_bar_item_spacing, 0);
    feather_actions_.push_back(options_->addWidget(feather_label));
    feather_box_ = new DecimalSpinBox(options_);
    feather_box_->setObjectName(QStringLiteral("tool_feather"));
    feather_box_->setRange(0.0, 5000.0);
    feather_box_->setDecimals(1);
    feather_box_->setSingleStep(0.5);
    feather_box_->setSuffix(tr(" px"));
    feather_box_->setSpecialValueText(tr("none"));
    feather_box_->setToolTip(
        tr("Softens the edges of new shapes with a Gaussian blur of this radius (standard "
           "deviation, 0.3 to 5000 pixels); none for sharp edges."));
    feather_label->setBuddy(feather_box_);
    feather_actions_.push_back(options_->addWidget(feather_box_));
    connect(feather_box_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { set_feather(value); });
    paint_ = new PaintTools(*this, window_, *options_);
    gradient_ = new GradientTools(*this, window_, *options_);
    wand_ = new WandTools(*this, window_, *options_);
    move_ = new MoveTools(*this, window_);
    for (QToolBar* bar : bars_) {
        window_.addToolBar(Qt::TopToolBarArea, bar);
    }
    window_.addToolBar(Qt::TopToolBarArea, options_);
    // The row of options keeps the height of the tool bars, also without options (the move
    // tool) and when the bars lie at other edges, so that the workspace does not jump.
    options_->setMinimumHeight(bars_[2]->sizeHint().height());

    show_options();
    show_activity({});

    connect(&window_, &MainWindow::image_opened, this, &SelectionTools::image_opened);
    for (ImageWindow* image : window_.image_windows()) {
        image_opened(image);
    }
}

QString SelectionTools::tool_name(SelectionTool tool) {
    switch (tool) {
    case SelectionTool::pointer:
        break;
    case SelectionTool::rectangle:
        return tr("Rectangle");
    case SelectionTool::ellipse:
        return tr("Ellipse");
    case SelectionTool::lasso:
        return tr("Lasso");
    case SelectionTool::polygon:
        return tr("Polygon Lasso");
    case SelectionTool::brush:
        return tr("Brush");
    case SelectionTool::eraser:
        return tr("Eraser");
    case SelectionTool::clone_stamp:
        return tr("Clone Stamp");
    case SelectionTool::healing_brush:
        return tr("Healing Brush");
    case SelectionTool::spot_healing_brush:
        return tr("Spot Healing Brush");
    case SelectionTool::gradient:
        return tr("Gradient");
    case SelectionTool::wand:
        return tr("Magic Wand");
    case SelectionTool::move:
        return tr("Move");
    }
    return tr("Pointer");
}

QAction* SelectionTools::action(SelectionTool tool) const { return actions_[index_of(tool)]; }

QToolBar* SelectionTools::tool_bar(SelectionTool tool) const { return bar_of_[index_of(tool)]; }

void SelectionTools::put_commands_first(const QList<QAction*>& commands) {
    QToolBar& bar = *bars_.front();
    for (QAction* command : commands) {
        bar.addAction(command);
        if (QWidget* button = bar.widgetForAction(command)) {
            button->setFixedSize(tool_button_size, tool_button_size);
        }
    }
}

void SelectionTools::set_tool(SelectionTool tool) {
    action(tool)->setChecked(true);
    if (tool == tool_) {
        return;
    }
    tool_ = tool;
    show_options();
    show_activity({});
    emit tool_changed(tool);
}

void SelectionTools::show_options() {
    // The move tool has no options.
    const bool painting =
        is_paint_tool(tool_) || tool_ == SelectionTool::gradient || tool_ == SelectionTool::move;
    for (QAction* action : feather_actions_) {
        action->setVisible(!painting);
    }
    paint_->show_options(tool_);
    gradient_->show_options(tool_);
    wand_->show_options(tool_);
}

void SelectionTools::set_feather(double radius) {
    // Document::select_shape takes 0, or the radii of gaussian_blur from 0.3.
    radius = std::clamp(radius, 0.0, 5000.0);
    if (radius > 0.0 && radius < 0.3) {
        radius = 0.3;
    }
    feather_ = radius;
    if (feather_box_->value() != radius) {
        feather_box_->setValue(radius);
    }
}

void SelectionTools::set_hint_override(const QString& text) {
    hint_override_ = text;
    show_hint();
}

void SelectionTools::show_hint() {
    const QString& line = hint_override_.isEmpty() ? tool_line_ : hint_override_;
    if (line != hint_) {
        hint_ = line;
        emit hint_changed(hint_);
    }
}

void SelectionTools::show_activity(const QString& text, SelectionCombination combination) {
    const auto show = [this](const QString& line) {
        tool_line_ = line;
        show_hint();
    };
    if (!text.isEmpty()) {
        show(text);
        return;
    }
    if (is_paint_tool(tool_)) {
        show(paint_->hint());
        return;
    }
    if (tool_ == SelectionTool::gradient) {
        show(gradient_->hint());
        return;
    }
    if (tool_ == SelectionTool::wand) {
        show(wand_->hint(combination));
        return;
    }
    if (tool_ == SelectionTool::move) {
        show(move_->hint());
        return;
    }
    const QString mode = combination_words(combination);
    QString how;
    switch (tool_) {
    case SelectionTool::pointer:
        show(tr("Pointer: drag to move the image, wheel to zoom. Choose a selection tool to "
                "draw a selection."));
        return;
    case SelectionTool::rectangle:
        how = tr("drag a rectangle from a corner (Alt to rotate, Ctrl to move, Shift for a square, "
                 "C for centre)");
        break;
    case SelectionTool::ellipse:
        how = tr("drag an ellipse from the centre (Alt to rotate, Ctrl to move, Shift for a "
                 "circle, C for a corner)");
        break;
    case SelectionTool::lasso:
        how = tr("draw around the area with the button held");
        break;
    case SelectionTool::polygon:
        how = tr("click the corners, double-click or Enter to close");
        break;
    case SelectionTool::brush:
    case SelectionTool::eraser:
    case SelectionTool::clone_stamp:
    case SelectionTool::healing_brush:
    case SelectionTool::spot_healing_brush:
    case SelectionTool::gradient:
    case SelectionTool::wand:
    case SelectionTool::move:
        break;
    }
    show(tr("%1: %2. Start with Shift to add, Ctrl to subtract, Shift+Ctrl to intersect; Esc "
            "cancels.")
             .arg(mode, how));
}

void SelectionTools::image_opened(ImageWindow* window) {
    if (window->view().findChild<ShapeTool*>() == nullptr) {
        new ShapeTool(*this, *window);
    }
}

// --- ShapeTool ----------------------------------------------------------------------------------

ShapeTool::ShapeTool(SelectionTools& tools, ImageWindow& window)
    : QObject(&window.view()), tools_(tools), window_(&window) {
    for (const SelectionCombination combination :
         {SelectionCombination::replace, SelectionCombination::add, SelectionCombination::subtract,
          SelectionCombination::intersect}) {
        cursors_[index_of(combination)] = tool_cursor(combination);
    }
    ImageView& view = window.view();
    outline_ = new ShapeOutline(*this, &view);
    outline_->show();
    view.installEventFilter(this);
    connect(&view, &ImageView::view_changed, this, &ShapeTool::update_view);
    connect(&tools_, &SelectionTools::tool_changed, this, [this] {
        cancel();
        update_cursor();
    });
    // A step that changes the size of what is shown (a crop) leaves the shape behind.
    connect(&window.session(), &ImageSession::shown_changed, this, [this] {
        if (window_ != nullptr && drawing()) {
            const Image& shown = *window_->session().shown().image;
            const Document& document = window_->session().document();
            if (shown.width() != document.width() || shown.height() != document.height()) {
                cancel();
            }
        }
    });
    update_cursor();
}

QPointF ShapeTool::image_point(QPointF position) const {
    return window_->view().image_point_at(position);
}

bool ShapeTool::dragging_box() const {
    return state_ == State::dragging &&
           (kind_ == SelectionTool::ellipse || kind_ == SelectionTool::rectangle);
}

bool ShapeTool::moving_centre() const {
    return dragging_box() && (modifiers_ & ~held_since_start_).testFlag(Qt::ControlModifier);
}

bool ShapeTool::rotating() const {
    return dragging_box() && !moving_centre() &&
           (modifiers_ & ~held_since_start_).testFlag(Qt::AltModifier);
}

// When a rotated box grows from a corner, its centre travels half the pointer
// movement in image axes. Correct both unrotated corners by the difference between
// that movement and half the movement in local axes. The opposite corner stays fixed.
QPointF ShapeTool::corner_offset(QPointF local_delta) const {
    return (QTransform().rotate(rotation_).map(local_delta) - local_delta) / 2.0;
}

void ShapeTool::toggle_box_origin() {
    // Use the physical corner as the new centre, or the centre as the fixed corner.
    const QPointF offset = corner_offset(current_ - anchor_);
    anchor_ += from_centre_ ? offset : -offset;
    current_ += from_centre_ ? offset : -offset;
    from_centre_ = !from_centre_;
    update_view();
    update_activity();
}

void ShapeTool::move_box(QPointF point) {
    if (moving_centre()) {
        const QPointF delta = point - last_pointer_;
        anchor_ += delta;
        current_ += delta;
    } else if (rotating()) {
        const QPointF centre = from_centre_ ? anchor_ : (anchor_ + current_) / 2.0;
        const QLineF previous(centre, last_pointer_);
        const QLineF next(centre, point);
        if (point != last_pointer_ && !previous.isNull() && !next.isNull()) {
            // QLineF measures anticlockwise, image angles are clockwise.
            unsnapped_ = std::remainder(unsnapped_ + previous.angle() - next.angle(), 360.0);
        }
        rotation_ = constrained() ? std::round(unsnapped_ / 15.0) * 15.0 : unsnapped_;
    } else {
        // Express the pointer movement along the two rotated axes. A switch of mode
        // changes neither radius, even if the pointer has moved away from the corner.
        const QPointF local = QTransform().rotate(-rotation_).map(point - last_pointer_);
        current_ += local;
        if (!from_centre_ && rotation_ != 0.0) {
            const QPointF offset = corner_offset(local);
            anchor_ += offset;
            current_ += offset;
        }
        unsnapped_ = rotation_;
    }
    last_pointer_ = point;
}

bool ShapeTool::constrained() const {
    return (modifiers_ & ~held_since_start_).testFlag(Qt::ShiftModifier);
}

std::pair<QPointF, QPointF> ShapeTool::box() const {
    QPointF delta = current_ - anchor_;
    if (!rotating() && !moving_centre() && constrained()) {
        const double side = std::max(std::abs(delta.x()), std::abs(delta.y()));
        delta = QPointF(std::copysign(side, delta.x()), std::copysign(side, delta.y()));
    }
    if (from_centre_) {
        return {anchor_ - delta, anchor_ + delta};
    }
    const QPointF offset = corner_offset(delta - (current_ - anchor_));
    return {anchor_ + offset, anchor_ + offset + delta};
}

std::optional<SelectionShape> ShapeTool::shape() const {
    if (state_ == State::idle) {
        return std::nullopt;
    }
    if (kind_ == SelectionTool::rectangle || kind_ == SelectionTool::ellipse) {
        const auto [first, second] = box();
        const auto kind =
            kind_ == SelectionTool::rectangle ? ShapeKind::rectangle : ShapeKind::ellipse;
        return SelectionShape{kind, {{first.x(), first.y()}, {second.x(), second.y()}}, rotation_};
    }
    std::vector<ShapePoint> points;
    points.reserve(points_.size());
    for (const QPointF& point : points_) {
        points.push_back(ShapePoint{point.x(), point.y()});
    }
    return kind_ == SelectionTool::lasso ? SelectionShape::lasso(std::move(points))
                                         : SelectionShape::polygon(std::move(points));
}

SelectionCombination ShapeTool::combination() const {
    return drawing() ? combination_ : combination_for(modifiers_);
}

void ShapeTool::cancel() {
    const bool was = drawing();
    state_ = State::idle;
    points_.clear();
    hover_.reset();
    held_since_start_ = {};
    if (was) {
        update_view();
        update_activity();
    }
}

void ShapeTool::update_view() {
    if (outline_ != nullptr) {
        outline_->update();
    }
}

void ShapeTool::update_cursor() {
    if (window_ == nullptr) {
        return;
    }
    ImageView& view = window_->view();
    if (!is_shape_tool(tools_.tool()) && tools_.tool() != SelectionTool::pointer) {
        // The tool of the view (painting, gradient, magic wand) sets the pointer.
        return;
    }
    if (tools_.tool() == SelectionTool::pointer) {
        view.unsetCursor();
    } else if (moving_centre()) {
        view.setCursor(Qt::SizeAllCursor);
    } else if (rotating()) {
        view.setCursor(Qt::ClosedHandCursor);
    } else if (space_) {
        view.setCursor(Qt::OpenHandCursor);
    } else {
        view.setCursor(cursors_[index_of(combination())]);
    }
}

void ShapeTool::update_activity() {
    if (window_ == nullptr || !is_shape_tool(tools_.tool())) {
        return;
    }
    if (!drawing()) {
        tools_.show_activity({}, combination());
        return;
    }
    const QString mode = combination_words(combination_);
    QString text;
    if (dragging_box()) {
        const auto [first, second] = box();
        QString how;
        if (moving_centre()) {
            how = tr("Moving the centre. Release Ctrl to resume.");
        } else if (rotating()) {
            how = tr("Rotating. Shift snaps to 15° steps. Release Alt to resize.");
        } else if (kind_ == SelectionTool::ellipse) {
            how = tr("Alt to rotate, Ctrl to move, Shift for a circle. C switches origin. Release "
                     "to select.");
        } else {
            how = tr("Alt to rotate, Ctrl to move, Shift for a square. C switches origin. Release "
                     "to select.");
        }
        const QString dimensions = from_centre_
                                       ? tr("%1: %2 × %3 px from the centre, %4°. %5 Esc cancels.")
                                       : tr("%1: %2 × %3 px from a corner, %4°. %5 Esc cancels.");
        text = dimensions.arg(mode, number(std::abs(second.x() - first.x())),
                              number(std::abs(second.y() - first.y())), number(rotation_), how);
    } else if (kind_ == SelectionTool::lasso) {
        text = tr("%1: %n point(s). Release to close the line, Esc cancels.", nullptr,
                  static_cast<int>(points_.size()))
                   .arg(mode);
    } else {
        text = tr("%1: %n corner(s). Click to add a corner; double-click, Enter or the first "
                  "corner closes; Backspace takes back the last; Esc cancels.",
                  nullptr, static_cast<int>(points_.size()))
                   .arg(mode);
    }
    tools_.show_activity(text);
}

bool ShapeTool::on_first_corner(QPointF position) const {
    if (points_.size() < 3) {
        return false;
    }
    const QPointF first = window_->view().widget_point_of(points_.front());
    return QLineF(first, position).length() <= closing_distance;
}

void ShapeTool::press(QPointF position, Qt::KeyboardModifiers modifiers) {
    modifiers_ = modifiers;
    const QPointF point = image_point(position);
    if (state_ == State::polygon) {
        if (on_first_corner(position)) {
            finish();
            return;
        }
        const QPointF last = window_->view().widget_point_of(points_.back());
        if (QLineF(last, position).length() > 1.0) {
            points_.push_back(point);
        }
        hover_ = point;
        update_view();
        update_activity();
        return;
    }
    last_pointer_ = point;
    press_ = position;
    moved_ = false;
    rotation_ = unsnapped_ = 0.0;
    kind_ = tools_.tool();
    from_centre_ = kind_ == SelectionTool::ellipse;
    combination_ = combination_for(modifiers);
    held_since_start_ = modifiers;
    anchor_ = point;
    current_ = point;
    points_.clear();
    points_.push_back(point);
    hover_ = point;
    state_ = kind_ == SelectionTool::polygon ? State::polygon : State::dragging;
    update_cursor();
    update_view();
    update_activity();
}

void ShapeTool::track_modifiers(Qt::KeyboardModifiers modifiers) {
    const bool was_rotating = rotating();
    const bool was_moving = moving_centre();
    // Retain the constrained outline when a resize changes into a move or rotation.
    const bool resizing = dragging_box() && !was_rotating && !was_moving;
    const auto previous = resizing ? box() : std::pair<QPointF, QPointF>{};
    modifiers_ = modifiers;
    held_since_start_ &= modifiers;
    if (resizing && (moving_centre() || rotating())) {
        if (!from_centre_) {
            anchor_ = previous.first;
        }
        current_ = previous.second;
    }
    if (was_rotating && !rotating()) {
        unsnapped_ = rotation_;
    }
    // A held snap key must not turn the ellipse into a circle on resuming resize.
    if ((was_rotating || was_moving) && !rotating() && !moving_centre()) {
        held_since_start_ |= modifiers & Qt::ShiftModifier;
    }
}

void ShapeTool::move(QPointF position, Qt::KeyboardModifiers modifiers) {
    track_modifiers(modifiers);
    const QPointF point = image_point(position);
    if (state_ == State::dragging) {
        if (dragging_box()) {
            move_box(point);
        } else {
            current_ = point;
        }
        if (QLineF(press_, position).length() >= drag_distance) {
            moved_ = true;
        }
        if (kind_ == SelectionTool::lasso) {
            const QPointF last = window_->view().widget_point_of(points_.back());
            if (QLineF(last, position).length() >= lasso_step) {
                points_.push_back(point);
            }
        }
    } else if (state_ == State::polygon) {
        hover_ = point;
    }
    if (drawing()) {
        update_view();
    }
    update_activity();
    update_cursor();
}

void ShapeTool::release(QPointF position, Qt::KeyboardModifiers modifiers) {
    if (state_ != State::dragging) {
        return;
    }
    if (dragging_box()) {
        track_modifiers(modifiers);
        move_box(image_point(position));
    } else {
        current_ = image_point(position);
    }
    if (kind_ == SelectionTool::lasso &&
        QLineF(window_->view().widget_point_of(points_.back()), position).length() > 0.0) {
        points_.push_back(current_);
    }
    if (!moved_) {
        // A click: with no modifier it clears the selection, as clicking beside a selection
        // usually does; otherwise nothing.
        const SelectionCombination combination = combination_;
        cancel();
        ImageSession& session = window_->session();
        if (combination == SelectionCombination::replace && session.document().selection()) {
            session.clear_selection(tools_.owner());
        }
        return;
    }
    finish();
}

void ShapeTool::double_click(QPointF position) {
    if (state_ != State::polygon) {
        return;
    }
    const QPointF last = window_->view().widget_point_of(points_.back());
    if (QLineF(last, position).length() > 1.0) {
        points_.push_back(image_point(position));
    }
    finish();
}

void ShapeTool::finish() {
    std::optional<SelectionShape> made = shape();
    const SelectionCombination combination = combination_;
    const bool enough =
        made.has_value() && (made->kind == ShapeKind::rectangle ||
                             made->kind == ShapeKind::ellipse || made->points.size() >= 3);
    cancel();
    update_cursor();
    if (!enough || window_ == nullptr) {
        return;
    }
    window_->session().select_shape(tools_.owner(), *made, tools_.feather(), combination);
}

void ShapeTool::modifiers_changed(Qt::KeyboardModifiers modifiers) {
    track_modifiers(modifiers);
    if (dragging_box()) {
        move_box(last_pointer_);
    }
    if (drawing()) {
        update_view();
    }
    update_activity();
    update_cursor();
}

void ShapeTool::paint(QPainter& painter) const {
    if (window_ == nullptr || state_ == State::idle) {
        return;
    }
    const ImageView& view = window_->view();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    if (kind_ == SelectionTool::rectangle || kind_ == SelectionTool::ellipse) {
        const auto [first, second] = box();
        const QRectF rect =
            QRectF(view.widget_point_of(first), view.widget_point_of(second)).normalized();
        QTransform transform;
        transform.translate(rect.center().x(), rect.center().y());
        transform.rotate(rotation_);
        const QRectF local = rect.translated(-rect.center());
        if (kind_ == SelectionTool::rectangle) {
            path.addRect(local);
        } else {
            path.addEllipse(local);
        }
        path = transform.map(path);
        if (rotating() || moving_centre()) {
            const QPointF centre = rect.center();
            path.moveTo(centre - QPointF(5, 0));
            path.lineTo(centre + QPointF(5, 0));
            path.moveTo(centre - QPointF(0, 5));
            path.lineTo(centre + QPointF(0, 5));
        }
        stroke(painter, path);
        return;
    }
    QPolygonF line;
    line.reserve(static_cast<qsizetype>(points_.size()) + 1);
    for (const QPointF& point : points_) {
        line << view.widget_point_of(point);
    }
    if (kind_ == SelectionTool::lasso) {
        path.addPolygon(line);
        stroke(painter, path);
        // Where the line will be closed.
        if (line.size() > 2) {
            QPainterPath closing;
            closing.moveTo(line.back());
            closing.lineTo(line.front());
            painter.setOpacity(0.6);
            stroke(painter, closing);
            painter.setOpacity(1.0);
        }
        return;
    }
    if (hover_) {
        line << view.widget_point_of(*hover_);
    }
    path.addPolygon(line);
    stroke(painter, path);
    if (line.size() > 2) {
        QPainterPath closing;
        closing.moveTo(line.back());
        closing.lineTo(line.front());
        painter.setOpacity(0.6);
        stroke(painter, closing);
        painter.setOpacity(1.0);
    }
    // The corners, and the first one larger in the accent colour when a click there closes.
    painter.setPen(QPen(Qt::black, 1.0));
    for (std::size_t i = 0; i < points_.size(); ++i) {
        const QPointF corner = view.widget_point_of(points_[i]);
        const bool closes = i == 0 && hover_ && on_first_corner(view.widget_point_of(*hover_));
        const double half = closes ? 4.5 : 2.5;
        painter.setBrush(closes ? accent_colour() : QColor(Qt::white));
        painter.drawRect(QRectF(corner - QPointF(half, half), QSizeF(2 * half, 2 * half)));
    }
}

bool ShapeTool::eventFilter(QObject* watched, QEvent* event) {
    if (window_ == nullptr || watched != &window_->view()) {
        return false;
    }
    const bool active = is_shape_tool(tools_.tool());
    switch (event->type()) {
    case QEvent::Resize:
        outline_->setGeometry(window_->view().rect());
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!active || mouse->button() != Qt::LeftButton || space_) {
            return false;
        }
        pressing_ = true;
        if (event->type() == QEvent::MouseButtonDblClick && state_ == State::polygon) {
            double_click(mouse->position());
        } else {
            press(mouse->position(), mouse->modifiers());
        }
        return true;
    }
    case QEvent::MouseMove: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (active) {
            move(mouse->position(), mouse->modifiers());
        }
        // The view reads the values under the pointer, also while a shape is drawn.
        return false;
    }
    case QEvent::MouseButtonRelease: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        // Only the release of a press that the tool took; one that panned goes to the view.
        if (mouse->button() != Qt::LeftButton || !pressing_) {
            return false;
        }
        pressing_ = false;
        release(mouse->position(), mouse->modifiers());
        return true;
    }
    case QEvent::ShortcutOverride: {
        // Keys that act on a shape in progress go to the view rather than to shortcuts.
        const auto* keyboard = static_cast<QKeyEvent*>(event);
        const int key = keyboard->key();
        if (dragging_box() && (key == Qt::Key_Alt || is_origin_key(*keyboard))) {
            event->accept();
            return true;
        }
        if (drawing() && (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter ||
                          key == Qt::Key_Backspace)) {
            event->accept();
            return true;
        }
        return false;
    }
    case QEvent::KeyPress: {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Space && !key->isAutoRepeat()) {
            space_ = true;
            update_cursor();
            return false;
        }
        if (key->key() == Qt::Key_Shift || key->key() == Qt::Key_Control) {
            const Qt::KeyboardModifier flag =
                key->key() == Qt::Key_Shift ? Qt::ShiftModifier : Qt::ControlModifier;
            modifiers_changed(key->modifiers() | flag);
            return false;
        }
        if (!drawing()) {
            return false;
        }
        if (key->key() == Qt::Key_Escape) {
            cancel();
            update_cursor();
            return true;
        }
        if (dragging_box() && is_origin_key(*key) && !rotating() && !moving_centre()) {
            if (!key->isAutoRepeat()) {
                toggle_box_origin();
            }
            return true;
        }
        if (key->key() == Qt::Key_Alt && dragging_box()) {
            modifiers_changed(key->modifiers() | Qt::AltModifier);
            return true;
        }
        if (state_ == State::polygon &&
            (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            finish();
            return true;
        }
        if (state_ == State::polygon && key->key() == Qt::Key_Backspace) {
            points_.pop_back();
            if (points_.empty()) {
                cancel();
            } else {
                update_view();
                update_activity();
            }
            return true;
        }
        return false;
    }
    case QEvent::KeyRelease: {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->isAutoRepeat()) {
            return false;
        }
        if (key->key() == Qt::Key_Alt && dragging_box()) {
            modifiers_changed(key->modifiers() & ~Qt::AltModifier);
            return true;
        }
        if (key->key() == Qt::Key_Space) {
            space_ = false;
            update_cursor();
        } else if (key->key() == Qt::Key_Shift || key->key() == Qt::Key_Control) {
            const Qt::KeyboardModifier flag =
                key->key() == Qt::Key_Shift ? Qt::ShiftModifier : Qt::ControlModifier;
            modifiers_changed(key->modifiers() & ~flag);
        }
        return false;
    }
    case QEvent::FocusOut:
        // Keys released elsewhere are not seen.
        space_ = false;
        update_cursor();
        return false;
    default:
        return false;
    }
}

} // namespace starbench::app
