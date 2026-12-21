// SPDX-License-Identifier: GPL-3.0-or-later

#include "move_tool.h"

#include "file_io.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "transform_window.h"

#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLineF>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QTimer>
#include <QWidget>

#include <cmath>
#include <cstdlib>

namespace starbench::app {

namespace {

/// How far the pointer must move, in pixels of the screen, before a press becomes a drag.
constexpr double drag_distance = 3.0;
/// The move of an arrow key, and with Shift, in pixels of the image.
constexpr int nudge_step = 1;
constexpr int large_nudge_step = 10;

/// The move over the view; mouse events pass through it.
class MoveOverlay final : public QWidget {
  public:
    MoveOverlay(const MoveTool& tool, QWidget* view) : QWidget(view), tool_(tool) {
        setObjectName(QStringLiteral("move_overlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(view->rect());
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        if (!tool_.dragging() && !tool_.moving()) {
            return;
        }
        QPainter painter(this);
        tool_.paint(painter);
    }

  private:
    const MoveTool& tool_;
};

/// Draws an outline: a black line under white dashes, visible on any image.
void outline(QPainter& painter, const QPainterPath& path) {
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 220), 1.0));
    painter.drawPath(path);
    QPen dashes(Qt::white, 1.0, Qt::CustomDashLine, Qt::FlatCap);
    dashes.setDashPattern({4.0, 4.0});
    painter.setPen(dashes);
    painter.drawPath(path);
}

/// The whole-pixel move from one image point to another.
QPoint whole_offset(QPointF from, QPointF to, bool constrain) {
    const QPointF delta = to - from;
    QPoint offset(static_cast<int>(std::lround(delta.x())),
                  static_cast<int>(std::lround(delta.y())));
    if (constrain) {
        if (std::abs(offset.x()) >= std::abs(offset.y())) {
            offset.setY(0);
        } else {
            offset.setX(0);
        }
    }
    return offset;
}

} // namespace

// --- MoveTools ----------------------------------------------------------------------------------

MoveTools::MoveTools(SelectionTools& tools, MainWindow& window)
    : QObject(&tools), tools_(tools), window_(window) {
    menu_ = new QMenu(tr("&Transform"), &window_);
    menu_->setObjectName(QStringLiteral("transform_menu"));
    const auto command = [this](const QString& text, const QString& name, const QString& tip,
                                const QKeySequence& key = {}) {
        QAction* action = menu_->addAction(text);
        action->setObjectName(name);
        action->setStatusTip(tip);
        if (!key.isEmpty()) {
            action->setShortcut(key);
            window_.addAction(action);
        }
        return action;
    };
    free_ = command(tr("&Free Transform…"), QStringLiteral("free_transform"),
                    tr("Moves, scales and rotates the active layer by numbers or with handles "
                       "on the image, with a preview of the result until you apply it."),
                    QKeySequence(Qt::CTRL | Qt::Key_T));
    menu_->addSeparator();
    flip_x_ = command(tr("Flip Layer &Horizontally"), QStringLiteral("flip_layer_horizontally"),
                      tr("Mirrors the active layer left to right about the centre of the image."));
    flip_y_ = command(tr("Flip Layer &Vertically"), QStringLiteral("flip_layer_vertically"),
                      tr("Mirrors the active layer top to bottom about the centre of the image."));
    menu_->addSeparator();
    clockwise_ =
        command(tr("Rotate Layer 90° &Clockwise"), QStringLiteral("rotate_layer_clockwise"),
                tr("Turns the active layer a quarter turn clockwise about the centre of "
                   "the image; the image keeps its size."));
    anticlockwise_ =
        command(tr("Rotate Layer 90° &Anticlockwise"), QStringLiteral("rotate_layer_anticlockwise"),
                tr("Turns the active layer a quarter turn anticlockwise about the centre of the "
                   "image; the image keeps its size."));
    half_turn_ = command(tr("Rotate Layer &180°"), QStringLiteral("rotate_layer_half_turn"),
                         tr("Turns the active layer half a turn about the centre of the image."));

    transform_ = new TransformWindow(*this);
    connect(free_, &QAction::triggered, this, [this] { transform_->open(); });
    connect(flip_x_, &QAction::triggered, this,
            [this] { transform_active(LayerTransform::flip(true)); });
    connect(flip_y_, &QAction::triggered, this,
            [this] { transform_active(LayerTransform::flip(false)); });
    connect(clockwise_, &QAction::triggered, this,
            [this] { transform_active(LayerTransform::rotation_by(90.0)); });
    connect(anticlockwise_, &QAction::triggered, this,
            [this] { transform_active(LayerTransform::rotation_by(-90.0)); });
    connect(half_turn_, &QAction::triggered, this,
            [this] { transform_active(LayerTransform::rotation_by(180.0)); });

    connect(&window_, &MainWindow::image_opened, this, &MoveTools::image_opened);
    connect(&window_, &MainWindow::active_image_changed, this, &MoveTools::active_image_changed);
    for (ImageWindow* image : window_.image_windows()) {
        image_opened(image);
    }
    active_image_changed(window_.active_image_window());
    // The arrows nudge wherever the focus is in the main window.
    QCoreApplication::instance()->installEventFilter(this);
}

MoveTools::~MoveTools() {
    // The window is a top-level widget of the main window's; it goes with the tools if the main
    // window has not deleted it yet.
    delete transform_.data();
}

TransformWindow& MoveTools::transform_window() const { return *transform_; }

MoveTool* MoveTools::nudging_tool(QObject* receiver) const {
    if (tools_.tool() != SelectionTool::move || active_ == nullptr ||
        (transform_ != nullptr && transform_->isVisible())) {
        return nullptr;
    }
    auto* widget = qobject_cast<QWidget*>(receiver);
    if (widget == nullptr || widget->window() != &window_) {
        return nullptr;
    }
    // Fields that take the arrows themselves keep them: the receiver, or the focus widget that a
    // key ignored by it went up from. So do lists, such as the history and the processes, but not
    // the list of layers: the layer chosen there is the one the arrows are to move.
    const auto takes_arrows = [](const QWidget* field) {
        return qobject_cast<const QLineEdit*>(field) != nullptr ||
               qobject_cast<const QAbstractSpinBox*>(field) != nullptr ||
               qobject_cast<const QTextEdit*>(field) != nullptr ||
               qobject_cast<const QPlainTextEdit*>(field) != nullptr ||
               qobject_cast<const QComboBox*>(field) != nullptr ||
               qobject_cast<const QAbstractSlider*>(field) != nullptr ||
               (qobject_cast<const QAbstractItemView*>(field) != nullptr &&
                field->objectName() != QLatin1String("layers_list"));
    };
    const QWidget* focus = QApplication::focusWidget();
    if (takes_arrows(widget) || (focus != nullptr && focus != widget &&
                                 widget->isAncestorOf(focus) && takes_arrows(focus))) {
        return nullptr;
    }
    // The image window must be the active window of the workspace, not a process window.
    const QMdiSubWindow* sub = window_.workspace().currentSubWindow();
    if (sub == nullptr || sub->widget() != active_.data()) {
        return nullptr;
    }
    auto* tool = active_->view().findChild<MoveTool*>();
    return tool != nullptr && !tool->dragging() ? tool : nullptr;
}

bool MoveTools::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (type != QEvent::ShortcutOverride && type != QEvent::KeyPress) {
        return false;
    }
    auto* key = static_cast<QKeyEvent*>(event);
    const int code = key->key();
    if (code != Qt::Key_Left && code != Qt::Key_Right && code != Qt::Key_Up &&
        code != Qt::Key_Down) {
        return false;
    }
    // Shift moves farther; other modifiers leave the arrows to their shortcuts.
    if ((key->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier)) != Qt::NoModifier) {
        return false;
    }
    MoveTool* tool = nudging_tool(watched);
    if (tool == nullptr) {
        return false;
    }
    if (type == QEvent::ShortcutOverride) {
        // The arrows nudge rather than acting as shortcuts.
        event->accept();
        return true;
    }
    // Held keys repeat, and each repetition nudges once more.
    const int step = key->modifiers().testFlag(Qt::ShiftModifier) ? large_nudge_step : nudge_step;
    tool->nudge(QPoint(code == Qt::Key_Left    ? -step
                       : code == Qt::Key_Right ? step
                                               : 0,
                       code == Qt::Key_Up     ? -step
                       : code == Qt::Key_Down ? step
                                              : 0));
    return true;
}

bool MoveTools::transform_active(const LayerTransform& transform, Interpolation interpolation) {
    if (active_ == nullptr) {
        return false;
    }
    ImageSession& session = active_->session();
    return session.transform_layer(tools_.owner(), session.document().active_layer(), transform,
                                   interpolation);
}

QString MoveTools::hint(std::optional<QPoint> dragged) const {
    if (active_ == nullptr) {
        return tr("Move: open an image to move its layers.");
    }
    const ImageSession& session = active_->session();
    const Document& document = session.document();
    const LayerId layer = document.active_layer();
    const QString name = to_qstring(document.layer(layer).name());
    const QString what = tr("Move %1 › %2").arg(session.name(), name);
    if (const QString problem = transform_problem(document, layer); !problem.isEmpty()) {
        return tr("%1: %2").arg(what, problem);
    }
    if (dragged) {
        return tr("%1 by (%2, %3) px. Release to move it; Shift keeps it horizontal or vertical, "
                  "Esc cancels.")
            .arg(what)
            .arg(dragged->x())
            .arg(dragged->y());
    }
    return tr("%1: drag to move it by whole pixels, Shift keeps the move straight; arrow keys "
              "move it by 1 px, Shift+arrows by 10 px.")
        .arg(what);
}

void MoveTools::image_opened(ImageWindow* window) {
    if (window->view().findChild<MoveTool*>() == nullptr) {
        new MoveTool(*this, *window);
    }
}

void MoveTools::active_image_changed(ImageWindow* window) {
    for (const QMetaObject::Connection& connection : active_connections_) {
        disconnect(connection);
    }
    active_connections_.clear();
    active_ = window;
    if (window != nullptr) {
        ImageSession& session = window->session();
        for (const auto signal :
             {&ImageSession::history_changed, &ImageSession::active_layer_changed,
              &ImageSession::shown_changed}) {
            active_connections_.push_back(
                connect(&session, signal, this, &MoveTools::update_target));
        }
    }
    update_target();
}

void MoveTools::update_target() {
    const bool open = active_ != nullptr;
    for (QAction* action : {free_, flip_x_, flip_y_, clockwise_, anticlockwise_, half_turn_}) {
        action->setEnabled(open);
    }
    if (tools_.tool() == SelectionTool::move) {
        tools_.show_activity({});
    }
}

// --- MoveTool -----------------------------------------------------------------------------------

MoveTool::MoveTool(MoveTools& tools, ImageWindow& window)
    : QObject(&window.view()), tools_(tools), window_(&window) {
    ImageView& view = window.view();
    overlay_ = new MoveOverlay(*this, &view);
    overlay_->show();
    view.installEventFilter(this);
    connect(&view, &ImageView::view_changed, this, &MoveTool::update_view);
    connect(&tools_.tools(), &SelectionTools::tool_changed, this, [this] {
        cancel();
        update_cursor();
    });
    ImageSession& session = window.session();
    connect(&session, &ImageSession::busy_changed, this, [this](bool busy) {
        if (busy) {
            return;
        }
        const bool was_nudging = nudging_;
        nudging_ = false;
        if (moving_) {
            moving_.reset();
            update_view();
        }
        if (was_nudging && !queued_.isNull()) {
            // After the other handlers of the end of the step have run.
            QTimer::singleShot(0, this, &MoveTool::start_nudges);
        }
    });
    // A step that changes what is shown (a crop, another layer) ends the move in progress.
    connect(&session, &ImageSession::shown_changed, this, [this] {
        if (window_ != nullptr && dragging_) {
            const Document& document = window_->session().document();
            if (!document.contains(layer_) || document.active_layer() != layer_) {
                cancel();
            }
        }
    });
    update_cursor();
}

bool MoveTool::active() const { return tools_.tools().tool() == SelectionTool::move; }

std::optional<QPoint> MoveTool::offset() const {
    if (!dragging_) {
        return std::nullopt;
    }
    return whole_offset(start_, current_, constrain_);
}

void MoveTool::cancel() {
    if (!dragging_) {
        return;
    }
    dragging_ = false;
    update_view();
    update_activity();
}

void MoveTool::nudge(QPoint offset) {
    if (window_ == nullptr || offset.isNull()) {
        return;
    }
    ImageSession& session = window_->session();
    if (nudging_) {
        queued_ += offset;
        update_activity();
        return;
    }
    if (!session.may_transform_layer(tools_.tools().owner(), session.document().active_layer())) {
        return;
    }
    queued_ += offset;
    start_nudges();
}

void MoveTool::start_nudges() {
    if (window_ == nullptr || queued_.isNull() || nudging_) {
        return;
    }
    ImageSession& session = window_->session();
    const QPoint offset = queued_;
    queued_ = QPoint();
    layer_ = session.document().active_layer();
    nudging_ = session.transform_layer(tools_.tools().owner(), layer_,
                                       LayerTransform::translation(static_cast<double>(offset.x()),
                                                                   static_cast<double>(offset.y())),
                                       default_interpolation);
    if (nudging_) {
        moving_ = offset;
    }
    update_view();
}

void MoveTool::press(QPointF position, Qt::KeyboardModifiers modifiers) {
    ImageSession& session = window_->session();
    const LayerId layer = session.document().active_layer();
    if (!session.may_transform_layer(tools_.tools().owner(), layer)) {
        return;
    }
    layer_ = layer;
    start_ = window_->view().image_point_at(position);
    current_ = start_;
    press_ = position;
    constrain_ = modifiers.testFlag(Qt::ShiftModifier);
    dragging_ = true;
    update_view();
    update_activity();
}

void MoveTool::move(QPointF position, Qt::KeyboardModifiers modifiers) {
    if (!dragging_) {
        return;
    }
    constrain_ = modifiers.testFlag(Qt::ShiftModifier);
    current_ = window_->view().image_point_at(position);
    update_view();
    update_activity();
}

void MoveTool::release(QPointF position, Qt::KeyboardModifiers modifiers) {
    if (!dragging_) {
        return;
    }
    constrain_ = modifiers.testFlag(Qt::ShiftModifier);
    current_ = window_->view().image_point_at(position);
    const bool dragged = QLineF(press_, position).length() >= drag_distance;
    const QPoint moved = whole_offset(start_, current_, constrain_);
    dragging_ = false;
    if (dragged && !moved.isNull() && window_ != nullptr) {
        ImageSession& session = window_->session();
        if (session.transform_layer(tools_.tools().owner(), layer_,
                                    LayerTransform::translation(static_cast<double>(moved.x()),
                                                                static_cast<double>(moved.y())),
                                    default_interpolation)) {
            moving_ = moved;
        }
    }
    update_view();
    update_activity();
}

void MoveTool::paint_offset(QPainter& painter, QPoint offset) const {
    const ImageView& view = window_->view();
    const Document& document = window_->session().document();
    if (!document.contains(layer_)) {
        return;
    }
    const Layer& layer = document.layer(layer_);
    const auto width = static_cast<double>(document.width());
    const auto height = static_cast<double>(document.height());
    const QPointF shift(static_cast<double>(offset.x()), static_cast<double>(offset.y()));
    const QRectF frame(view.widget_point_of(shift),
                       view.widget_point_of(shift + QPointF(width, height)));
    if (layer.pixels() != nullptr) {
        // The layer's pixels as the view shows them, moved: converted again only when the
        // offset, the view or the pixels changed.
        const QSize size = (QSizeF(view.size()) * view.devicePixelRatioF()).toSize();
        if (picture_.pixels != layer.pixels() || picture_.offset != offset ||
            picture_.frame.size() != size || picture_.origin != view.origin() ||
            picture_.scale != view.scale()) {
            picture_.pixels = layer.pixels();
            picture_.offset = offset;
            picture_.origin = view.origin();
            picture_.scale = view.scale();
            picture_.frame = view.converted_shifted(*layer.pixels(), -shift);
        }
        // At the layer's opacity, as a layer of the normal blend mode would show.
        painter.save();
        painter.setOpacity(layer.opacity());
        painter.drawImage(QPointF(0.0, 0.0), picture_.frame);
        painter.restore();
    }
    QPainterPath path;
    path.addRect(frame.normalized());
    outline(painter, path);
}

void MoveTool::paint(QPainter& painter) const {
    if (window_ == nullptr) {
        return;
    }
    if (dragging_) {
        paint_offset(painter, whole_offset(start_, current_, constrain_));
    } else if (moving_) {
        paint_offset(painter, *moving_);
    }
}

void MoveTool::update_view() {
    if (overlay_ != nullptr) {
        overlay_->update();
    }
    if (!dragging_ && !moving_) {
        // The picture is made again for the next move.
        picture_ = Picture{};
    }
}

void MoveTool::update_cursor() {
    if (window_ == nullptr || !active()) {
        return;
    }
    window_->view().setCursor(space_ ? Qt::OpenHandCursor : Qt::SizeAllCursor);
}

void MoveTool::update_activity() {
    if (active()) {
        tools_.tools().show_activity(dragging_ ? tools_.hint(offset()) : QString());
    }
}

bool MoveTool::eventFilter(QObject* watched, QEvent* event) {
    if (window_ == nullptr || watched != &window_->view()) {
        return false;
    }
    const bool on = active();
    switch (event->type()) {
    case QEvent::Resize:
        overlay_->setGeometry(window_->view().rect());
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!on || mouse->button() != Qt::LeftButton || space_) {
            return false;
        }
        pressing_ = true;
        press(mouse->position(), mouse->modifiers());
        return true;
    }
    case QEvent::MouseMove: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (on) {
            move(mouse->position(), mouse->modifiers());
        }
        // The view reads the values under the pointer, also while a move is dragged.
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
        // Escape cancels a move in progress rather than acting as a shortcut; the arrows are
        // MoveTools' (eventFilter).
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (dragging_ && key == Qt::Key_Escape) {
            event->accept();
            return true;
        }
        return false;
    }
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        auto* key = static_cast<QKeyEvent*>(event);
        const bool pressed = event->type() == QEvent::KeyPress;
        const int code = key->key();
        if (key->isAutoRepeat()) {
            return false;
        }
        if (code == Qt::Key_Space) {
            space_ = pressed;
            update_cursor();
            return false;
        }
        if (code == Qt::Key_Shift && dragging_) {
            constrain_ = pressed;
            update_view();
            update_activity();
            return false;
        }
        if (pressed && dragging_ && code == Qt::Key_Escape) {
            cancel();
            return true;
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
