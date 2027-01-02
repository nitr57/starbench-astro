// SPDX-License-Identifier: GPL-3.0-or-later

#include "floating_process_window.h"

#include "process_window.h"
#include "step_feedback.h"
#include "title_bar_contents.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCursor>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeySequence>
#include <QLayout>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QStyleOptionTitleBar>
#include <QStylePainter>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>

namespace starbench::app {

namespace {

/// The band inside the frame line of a resizable floating window from which it is resized, and
/// how near a corner a point of an edge moves both edges of the corner (as for a floating panel).
constexpr int resize_band = 5;
constexpr int corner_reach = 16;

Qt::CursorShape cursor_for(Qt::Edges edges) {
    const bool left_or_right = (edges & (Qt::LeftEdge | Qt::RightEdge)) != 0;
    const bool top_or_bottom = (edges & (Qt::TopEdge | Qt::BottomEdge)) != 0;
    if (left_or_right && top_or_bottom) {
        const bool falling =
            edges == (Qt::LeftEdge | Qt::TopEdge) || edges == (Qt::RightEdge | Qt::BottomEdge);
        return falling ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
    }
    return left_or_right ? Qt::SizeHorCursor : Qt::SizeVerCursor;
}

/// The key that minimises a process window, as the menus show it.
QString minimise_shortcut_text() {
    return FloatingProcessWindow::minimise_shortcut().toString(QKeySequence::NativeText);
}

/// The available part of every screen while tests replace it.
std::optional<QRect>& room_for_tests() {
    static std::optional<QRect> room;
    return room;
}

/// The available part of the screen, or what the tests put in its place.
QRect available_part(const QScreen& screen) {
    return room_for_tests().value_or(screen.availableGeometry());
}

} // namespace

/// The bar of a floating process window: drawn as the workspace draws the bar of a window, with
/// the button that minimises the window and the one that closes it; it moves the window.
class FloatingBar final : public QWidget {
  public:
    explicit FloatingBar(FloatingProcessWindow& owner) : QWidget(&owner), owner_(owner) {
        setObjectName(QStringLiteral("floating_bar"));
        setMouseTracking(true);
        setAttribute(Qt::WA_Hover, true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(height_for());
    }

    [[nodiscard]] int height_for() const {
        QStyleOptionTitleBar option;
        option.initFrom(this);
        return style()->pixelMetric(QStyle::PM_TitleBarHeight, &option, this);
    }

    [[nodiscard]] QStyleOptionTitleBar options() const {
        QStyleOptionTitleBar option;
        option.initFrom(this);
        option.rect = rect();
        option.text = owner_.windowTitle();
        option.subControls = QStyle::SC_All;
        // The title, the minimise button and the close button; no maximise button.
        option.titleBarFlags = Qt::Tool | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                               Qt::WindowMinimizeButtonHint;
        const bool active = owner_.active();
        option.titleBarState = active ? Qt::WindowActive : Qt::WindowNoState;
        if (active) {
            option.state |= QStyle::State_Active;
        } else {
            option.state &= ~QStyle::State_Active;
        }
        const QStyle::SubControl shown = pressed_ != QStyle::SC_None ? pressed_ : hovered_;
        option.activeSubControls = shown;
        option.state &= ~(QStyle::State_MouseOver | QStyle::State_Sunken);
        if (shown != QStyle::SC_None) {
            option.state |= QStyle::State_MouseOver;
        }
        if (pressed_ != QStyle::SC_None && pressed_ == hovered_) {
            option.state |= QStyle::State_Sunken;
        }
        return option;
    }

    [[nodiscard]] QRect part(QStyle::SubControl control) const {
        const QStyleOptionTitleBar option = options();
        return style()->subControlRect(QStyle::CC_TitleBar, &option, control, &owner_);
    }

    [[nodiscard]] QStyle::SubControl part_at(QPoint point) const {
        if (!rect().contains(point)) {
            return QStyle::SC_None;
        }
        for (const QStyle::SubControl control :
             {QStyle::SC_TitleBarMinButton, QStyle::SC_TitleBarCloseButton}) {
            if (part(control).contains(point)) {
                return control;
            }
        }
        return QStyle::SC_TitleBarLabel;
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QStylePainter painter(this);
        const QStyleOptionTitleBar option = options();
        style()->drawComplexControl(QStyle::CC_TitleBar, &option, &painter, &owner_);
    }

    bool event(QEvent* event) override {
        switch (event->type()) {
        case QEvent::HoverEnter:
        case QEvent::HoverMove:
        case QEvent::HoverLeave: {
            const QStyle::SubControl now =
                event->type() == QEvent::HoverLeave
                    ? QStyle::SC_None
                    : part_at(static_cast<QHoverEvent*>(event)->position().toPoint());
            const QStyle::SubControl button =
                now == QStyle::SC_TitleBarLabel ? QStyle::SC_None : now;
            if (button != hovered_) {
                hovered_ = button;
                update();
            }
            break;
        }
        case QEvent::ToolTip: {
            const auto* help = static_cast<QHelpEvent*>(event);
            const QStyle::SubControl at = part_at(help->pos());
            if (at == QStyle::SC_TitleBarMinButton) {
                QToolTip::showText(help->globalPos(),
                                   FloatingProcessWindow::tr("Minimise onto the workspace (%1)")
                                       .arg(minimise_shortcut_text()),
                                   this, part(at));
            } else if (at == QStyle::SC_TitleBarCloseButton) {
                QToolTip::showText(help->globalPos(), FloatingProcessWindow::tr("Close"), this,
                                   part(at));
            } else {
                QToolTip::showText(
                    help->globalPos(),
                    FloatingProcessWindow::tr("Drag the bar to move the window; a double click "
                                              "minimises it onto the workspace."),
                    this);
            }
            return true;
        }
        default:
            break;
        }
        return QWidget::event(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::RightButton) {
            event->accept();
            return;
        }
        if (event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }
        event->accept();
        owner_.activate();
        const QStyle::SubControl at = part_at(event->position().toPoint());
        if (at == QStyle::SC_TitleBarLabel) {
            if (FloatingProcessWindow::system_places_windows() &&
                owner_.windowHandle() != nullptr && owner_.windowHandle()->startSystemMove()) {
                return;
            }
            owner_.begin_move(event->globalPosition().toPoint());
            return;
        }
        pressed_ = at;
        hovered_ = at;
        update();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if ((event->buttons() & Qt::LeftButton) == 0) {
            return;
        }
        if (owner_.move_offset_) {
            owner_.move_to(event->globalPosition().toPoint());
            return;
        }
        if (pressed_ != QStyle::SC_None) {
            const QStyle::SubControl at = part_at(event->position().toPoint());
            const QStyle::SubControl over = at == pressed_ ? at : QStyle::SC_None;
            if (over != hovered_) {
                hovered_ = over;
                update();
            }
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) {
            return;
        }
        if (owner_.move_offset_) {
            owner_.move_to(event->globalPosition().toPoint());
            owner_.end_move();
            return;
        }
        const QStyle::SubControl pressed = pressed_;
        pressed_ = QStyle::SC_None;
        update();
        if (pressed == QStyle::SC_None || part_at(event->position().toPoint()) != pressed) {
            return;
        }
        if (pressed == QStyle::SC_TitleBarCloseButton) {
            owner_.close();
        } else if (pressed == QStyle::SC_TitleBarMinButton) {
            emit owner_.minimise_requested();
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        // A process window is never maximised: a double click on the title minimises it, as in
        // the workspace. The second click on a button is no click of its own.
        event->accept();
        if (event->button() == Qt::LeftButton &&
            part_at(event->position().toPoint()) == QStyle::SC_TitleBarLabel) {
            emit owner_.minimise_requested();
        }
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        owner_.show_context_menu(event->globalPos());
        event->accept();
    }

  private:
    FloatingProcessWindow& owner_;
    QStyle::SubControl hovered_ = QStyle::SC_None;
    QStyle::SubControl pressed_ = QStyle::SC_None;
};

FloatingProcessWindow::FloatingProcessWindow(QWidget& contents, bool resizable,
                                             QWidget& main_window)
    : QWidget(&main_window, Qt::Tool | Qt::FramelessWindowHint), main_window_(main_window),
      contents_(&contents), resizable_(resizable) {
    setObjectName(QStringLiteral("floating_") + contents.objectName());
    setAttribute(Qt::WA_DeleteOnClose);
    // Its tooltips show while another window of the program is the active one, as those of a
    // panel in the main window would.
    setAttribute(Qt::WA_AlwaysShowToolTips);

    bar_ = new FloatingBar(*this);
    setWindowTitle(contents.windowTitle());
    // The symbol of its process before the title, as the contents name it.
    setProperty(title_symbol_property, contents.property(title_symbol_property));
    // And the progress of a step that runs (step_feedback.h), which the contents keep up to date.
    setProperty(title_progress_property, contents.property(title_progress_property));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(bar_);
    // The frame line at the sides and the bottom; the bar draws its own.
    auto* body = new QVBoxLayout;
    body->setContentsMargins(frame_line, 0, frame_line, frame_line);
    body->setSpacing(0);
    layout->addLayout(body, 1);
    contents.setParent(this);
    body->addWidget(&contents);
    contents.show();
    // The title follows the contents' (an adjustment layer names its layer).
    contents.installEventFilter(this);
}

FloatingProcessWindow::~FloatingProcessWindow() { show_resize_cursor({}); }

QWidget* FloatingProcessWindow::contents() const { return contents_.data(); }

ProcessWindow* FloatingProcessWindow::process_window() const {
    return qobject_cast<ProcessWindow*>(contents_.data());
}

bool FloatingProcessWindow::keeps_size() const {
    const ProcessWindow* window = process_window();
    return resizable_ && (window == nullptr || window->keeps_size());
}

QWidget* FloatingProcessWindow::take_contents() {
    QWidget* contents = contents_.data();
    if (contents == nullptr) {
        return nullptr;
    }
    contents->removeEventFilter(this);
    layout()->removeWidget(contents);
    contents->hide();
    contents->setParent(nullptr);
    contents_.clear();
    return contents;
}

void FloatingProcessWindow::set_workspace(QMdiArea* workspace) { workspace_ = workspace; }

QMdiSubWindow* FloatingProcessWindow::holder() const {
    auto* sub = qobject_cast<QMdiSubWindow*>(parentWidget());
    return sub != nullptr && sub->widget() == this ? sub : nullptr;
}

bool FloatingProcessWindow::held() const { return holder() != nullptr; }

QRect FloatingProcessWindow::frame() const {
    return isWindow() ? geometry() : QRect(mapToGlobal(QPoint(0, 0)), size());
}

QRect FloatingProcessWindow::workspace_room() const {
    if (workspace_ == nullptr) {
        return {};
    }
    const QWidget* viewport = workspace_->viewport();
    return {viewport->mapToGlobal(QPoint(0, 0)), viewport->size()};
}

QRect FloatingProcessWindow::room() const {
    return held() ? workspace_room() : available_room(geometry(), screen());
}

bool FloatingProcessWindow::active() const {
    if (const QMdiSubWindow* sub = holder()) {
        return sub->mdiArea() != nullptr && sub->mdiArea()->activeSubWindow() == sub &&
               main_window_.isActiveWindow();
    }
    return isActiveWindow();
}

void FloatingProcessWindow::activate() {
    if (QMdiSubWindow* sub = holder()) {
        // As a click on it does: the workspace brings it to the front and gives it the keyboard.
        main_window_.activateWindow();
        if (sub->mdiArea() != nullptr && sub->mdiArea()->activeSubWindow() != sub) {
            sub->mdiArea()->setActiveSubWindow(sub);
        } else {
            sub->raise();
        }
        return;
    }
    show();
    raise();
    activateWindow();
}

bool FloatingProcessWindow::lies_within_workspace(const QRect& frame, bool with_leeway) const {
    if (workspace_ == nullptr || system_places_windows() || main_window_.isMinimized() ||
        !main_window_.isVisible()) {
        return false;
    }
    const QRect area = workspace_room();
    QRect wanted = frame;
    if (with_leeway && !keeps_size()) {
        // A height that follows the contents gives way down to their least height.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        const int least = layout()->minimumSize().height();
        wanted.setHeight(
            std::max(std::min(wanted.height(), area.bottom() - wanted.top() + 1), least));
    }
    return area.contains(wanted);
}

void FloatingProcessWindow::show_at(const QRect& frame) {
    set_frame(frame);
    if (lies_within_workspace(frame, true)) {
        hold();
    } else {
        show();
    }
}

QWidget* FloatingProcessWindow::focus_inside() const {
    QWidget* focus = QApplication::focusWidget();
    return focus != nullptr && isAncestorOf(focus) ? focus : nullptr;
}

void FloatingProcessWindow::give_focus_back(const QPointer<QWidget>& focus) {
    if (focus != nullptr && isAncestorOf(focus) && focus->isVisible()) {
        focus->setFocus(Qt::OtherFocusReason);
    }
}

void FloatingProcessWindow::hold() {
    if (held() || workspace_ == nullptr || system_places_windows()) {
        return;
    }
    QRect wanted = frame();
    const bool shown = isVisible();
    const QPointer<QWidget> focus = focus_inside();
    show_resize_cursor({});
    resizing_ = {};
    if (!keeps_size()) {
        // Opened where it lies within the workspace only once its height gives way.
        const QRect area = workspace_room();
        const int least = layout()->minimumSize().height();
        wanted.setHeight(
            std::max(std::min(wanted.height(), area.bottom() - wanted.top() + 1), least));
    }
    QWidget* viewport = workspace_->viewport();
    // A window of the workspace without a frame of its own: the bar and the frame line are this
    // one's. (A frameless window of the workspace takes no other flag.)
    if (!resizable_) {
        setFixedSize(wanted.size());
    }
    QMdiSubWindow* sub = workspace_->addSubWindow(this, Qt::SubWindow | Qt::FramelessWindowHint);
    if (!resizable_) {
        // A window that has the size of its contents gets no band to be resized from.
        sub->setFixedSize(wanted.size());
    }
    sub->setObjectName(QStringLiteral("held_") + objectName());
    sub->setAttribute(Qt::WA_DeleteOnClose);
    held_place_ = viewport->mapFromGlobal(wanted.topLeft());
    held_size_ = wanted.size();
    placing_ = true;
    sub->setGeometry(QRect(held_place_, wanted.size()));
    placing_ = false;
    sub->installEventFilter(this);
    viewport->installEventFilter(this);
    // The bar shows whether the workspace has it as its active window.
    connect(sub, &QMdiSubWindow::windowStateChanged, this, [this] {
        if (bar_ != nullptr) {
            bar_->update();
        }
        update();
    });
    // A frame deleted with the main window takes its holder along.
    connect(this, &QObject::destroyed, sub, &QObject::deleteLater);
    show();
    sub->show();
    place_held();
    if (shown) {
        // It was the active window, or was just let go: the main window that holds it now is.
        main_window_.activateWindow();
        workspace_->setActiveSubWindow(sub);
        give_focus_back(focus);
    }
    emit held_changed(true);
}

void FloatingProcessWindow::float_free() {
    QMdiSubWindow* sub = holder();
    if (sub == nullptr) {
        return;
    }
    const QRect wanted = frame();
    const bool shown = isVisible();
    const QPointer<QWidget> focus = focus_inside();
    sub->removeEventFilter(this);
    disconnect(sub, nullptr, this, nullptr);
    disconnect(this, &QObject::destroyed, sub, nullptr);
    if (workspace_ != nullptr) {
        workspace_->viewport()->removeEventFilter(this);
    }
    // The empty window of the workspace goes first, then the frame floats where it was.
    sub->setWidget(nullptr);
    sub->close();
    setParent(&main_window_, Qt::Tool | Qt::FramelessWindowHint);
    set_frame(wanted);
    if (shown) {
        show();
        raise();
        activateWindow();
        give_focus_back(focus);
    }
    emit held_changed(false);
}

void FloatingProcessWindow::place_held() {
    QMdiSubWindow* sub = holder();
    if (sub == nullptr || workspace_ == nullptr) {
        return;
    }
    const QRect area = workspace_->viewport()->rect();
    QRect shown(held_place_, sub->size());
    shown.moveRight(std::min(shown.right(), area.right()));
    shown.moveBottom(std::min(shown.bottom(), area.bottom()));
    shown.moveLeft(std::max(shown.left(), area.left()));
    shown.moveTop(std::max(shown.top(), area.top()));
    if (sub->pos() != shown.topLeft()) {
        placing_ = true;
        sub->move(shown.topLeft());
        placing_ = false;
    }
}

void FloatingProcessWindow::dismiss() {
    if (QMdiSubWindow* sub = holder()) {
        sub->removeEventFilter(this);
        disconnect(sub, nullptr, this, nullptr);
        disconnect(this, &QObject::destroyed, sub, nullptr);
        if (workspace_ != nullptr) {
            workspace_->viewport()->removeEventFilter(this);
        }
        sub->setWidget(nullptr);
        sub->close();
    }
    hide();
    deleteLater();
}

QKeySequence FloatingProcessWindow::minimise_shortcut() {
    return QKeySequence(Qt::CTRL | Qt::Key_M);
}

bool FloatingProcessWindow::system_places_windows() {
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

void FloatingProcessWindow::set_room_for_tests(std::optional<QRect> room) {
    room_for_tests() = room;
}

QRect FloatingProcessWindow::available_room(const QRect& frame, const QScreen* fallback) {
    const QScreen* best = nullptr;
    qint64 most = 0;
    for (const QScreen* screen : QGuiApplication::screens()) {
        const QRect shared = available_part(*screen).intersected(frame);
        const qint64 area = static_cast<qint64>(shared.width()) * shared.height();
        if (area > most) {
            most = area;
            best = screen;
        }
    }
    if (best == nullptr) {
        best = fallback != nullptr ? fallback : QGuiApplication::primaryScreen();
    }
    if (best == nullptr) {
        return room_for_tests().value_or(QRect(0, 0, 1366, 768));
    }
    return available_part(*best);
}

QRect FloatingProcessWindow::onto_screen(QRect frame, const QScreen* fallback) {
    // The start of the bar must lie on a screen, where it can be taken.
    const QRect bar_start(frame.topLeft(), QSize(std::min(frame.width(), 80), 24));
    const QList<QScreen*> screens = QGuiApplication::screens();
    const bool reachable = std::any_of(screens.begin(), screens.end(), [&](const QScreen* screen) {
        return available_part(*screen).contains(bar_start);
    });
    const QRect room =
        reachable ? available_room(frame, fallback) : available_room(QRect(), fallback);
    if (!reachable) {
        // Where a window opens by default: at the right, a little below the top.
        frame.moveTopLeft(QPoint(room.right() - frame.width() - 8, room.top() + 8));
    }
    frame.setWidth(std::min(frame.width(), room.width()));
    frame.moveRight(std::min(frame.right(), room.right()));
    frame.moveBottom(std::min(frame.bottom(), room.bottom()));
    frame.moveLeft(std::max(frame.left(), room.left()));
    frame.moveTop(std::max(frame.top(), room.top()));
    return frame;
}

QWidget& FloatingProcessWindow::bar() const { return *bar_; }

QRect FloatingProcessWindow::bar_part(QStyle::SubControl part) const {
    return static_cast<FloatingBar*>(bar_)->part(part);
}

QStyle::SubControl FloatingProcessWindow::bar_part_at(QPoint point) const {
    return static_cast<FloatingBar*>(bar_)->part_at(point);
}

int FloatingProcessWindow::bar_height() const { return bar_->height(); }

void FloatingProcessWindow::set_frame(const QRect& frame) {
    held_height_.reset();
    // A window that has the size of its contents has a fixed size, so that neither the user nor
    // the system resizes it; only the window changes it.
    if (!resizable_) {
        setFixedSize(frame.size());
    }
    if (QMdiSubWindow* sub = holder()) {
        // Its place in the workspace from now on.
        held_place_ = sub->parentWidget()->mapFromGlobal(frame.topLeft());
        held_size_ = frame.size();
        placing_ = true;
        if (!resizable_) {
            sub->setFixedSize(frame.size());
        }
        sub->setGeometry(QRect(held_place_, frame.size()));
        placing_ = false;
        place_held();
        return;
    }
    if (resizable_) {
        setGeometry(frame);
        return;
    }
    move(frame.topLeft());
}

void FloatingProcessWindow::move_frame(QPoint corner) { set_frame(QRect(corner, size())); }

void FloatingProcessWindow::fit_to_contents() {
    if (contents_ == nullptr) {
        return;
    }
    // Rows shown or hidden just now count only once their layouts have been told.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    layout()->activate();
    const QRect now = frame();
    const QRect room = this->room();
    const QSize least = layout()->minimumSize();
    // Moved in by a workspace that got lower, it goes back where the user put it, as high as it
    // was there, once there is room again.
    const QMdiSubWindow* sub = holder();
    if (sub != nullptr && sub->pos() != held_place_ && !held_height_) {
        held_height_ = now.height();
    }
    const auto fit = [&](const QRect& wanted, int enough) {
        const QPoint place = held_place_;
        const std::optional<int> height = held_height_;
        if (wanted != now) {
            set_frame(wanted);
        }
        if (height) {
            held_place_ = place;
            held_height_ = height;
            if (sub->pos() == place && wanted.height() >= std::min(*height, enough)) {
                held_height_.reset();
            }
        }
    };
    if (keeps_size()) {
        // The size the user gave it, as far as its contents and its room allow; held, it stays
        // within the workspace.
        QRect kept(now.topLeft(), now.size().boundedTo(room.size()).expandedTo(least));
        if (held()) {
            kept.moveRight(std::min(kept.right(), room.right()));
            kept.moveBottom(std::min(kept.bottom(), room.bottom()));
            kept.moveLeft(std::max(kept.left(), room.left()));
            kept.moveTop(std::max(kept.top(), room.top()));
        }
        fit(kept, kept.height());
        return;
    }
    // At least as wide as the contents ask (the apply button naming another target), never
    // wider than its room.
    const int width =
        std::max(least.width(), std::min(std::max(now.width(), sizeHint().width()), room.width()));
    const int for_width = heightForWidth(width);
    const int wanted = for_width > 0 ? for_width : sizeHint().height();
    QRect frame(now.topLeft(), QSize(width, 0));
    // The workspace moves a window it holds when it gets lower, which the place kept does not know.
    const bool inside = held() || now.bottom() <= room.bottom() || kept_inside_ == now.topLeft();
    // A window that would grow beyond the lower edge of its room stays where it is and gets no
    // higher than the room below its top, as far as its contents can give way (settings scroll,
    // a plot gets lower): it does not move over what lies above it.
    int below = room.bottom() - std::max(frame.top(), room.top()) + 1;
    if (held_height_) {
        below = std::min(std::max(below, *held_height_), room.height());
    }
    frame.setHeight(std::max(inside ? std::min(wanted, below) : wanted, least.height()));
    if (inside && frame.bottom() > room.bottom()) {
        // Only what its contents need at the least moves it up, so that its command row stays
        // in sight.
        frame.moveBottom(room.bottom());
        frame.moveTop(std::max(frame.top(), room.top()));
    }
    if (frame.right() > room.right()) {
        frame.moveRight(room.right());
        frame.moveLeft(std::max(frame.left(), room.left()));
    }
    fit(frame, wanted);
    if (width != now.width()) {
        // Some texts tell what height they need at a width only once they have it.
        queue_fit();
    }
    kept_inside_ = inside ? std::optional<QPoint>(this->frame().topLeft()) : std::nullopt;
}

void FloatingProcessWindow::queue_fit() {
    if (fit_queued_) {
        return;
    }
    fit_queued_ = true;
    QTimer::singleShot(0, this, [this] {
        fit_queued_ = false;
        if (isVisible()) {
            fit_to_contents();
        }
    });
}

void FloatingProcessWindow::begin_move(QPoint global) { move_offset_ = global - frame().topLeft(); }

void FloatingProcessWindow::move_to(QPoint global) {
    if (!move_offset_) {
        return;
    }
    // The pointer alone decides: a tool window snaps to nothing.
    const QRect wanted(global - *move_offset_, size());
    if (held()) {
        if (lies_within_workspace(wanted, false)) {
            set_frame(wanted);
            return;
        }
        // Taken beyond the workspace, it floats from here on, under the pointer: the bar goes
        // on getting the pointer's movements until the button is let go.
        float_free();
        bar_->grabMouse();
    }
    move(wanted.topLeft());
}

void FloatingProcessWindow::end_move() {
    move_offset_.reset();
    if (QWidget::mouseGrabber() == bar_) {
        bar_->releaseMouse();
    }
    // Let go within the workspace, it joins the workspace's windows there, as it does where it
    // is opened: a height that follows the contents gives way where the window is let go low,
    // so that a window is not left floating in front of the images for a few rows below the
    // workspace.
    if (!held() && lies_within_workspace(frame(), true)) {
        hold();
    }
    emit place_changed();
}

void FloatingProcessWindow::show_context_menu(QPoint global) {
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("floating_menu"));
    QAction* minimise =
        menu.addAction(tr("Mi&nimise") + QLatin1Char('\t') + minimise_shortcut_text(), this,
                       &FloatingProcessWindow::minimise_requested);
    minimise->setObjectName(QStringLiteral("minimise"));
    menu.addSeparator();
    QAction* close =
        menu.addAction(tr("&Close") + QLatin1Char('\t') +
                           QKeySequence(QKeySequence::Close).toString(QKeySequence::NativeText),
                       this, &QWidget::close);
    close->setObjectName(QStringLiteral("close"));
    menu.exec(global);
}

void FloatingProcessWindow::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    QStyleOption option;
    option.initFrom(this);
    if (active()) {
        option.state |= QStyle::State_Active;
    } else {
        option.state &= ~QStyle::State_Active;
    }
    style()->drawPrimitive(QStyle::PE_FrameWindow, &option, &painter, this);
}

bool FloatingProcessWindow::event(QEvent* event) {
    switch (event->type()) {
    case QEvent::StatusTip:
        // The status line is the main window's, also for a window of its own.
        QCoreApplication::sendEvent(&main_window_, event);
        return true;
    case QEvent::WindowActivate:
    case QEvent::WindowDeactivate:
        // The bar and the frame show whether the window is the active one.
        if (bar_ != nullptr) {
            bar_->update();
        }
        update();
        break;
    case QEvent::Show:
        // Floating, the events of its window, before its widgets get them: the band to resize
        // from. Each time it floats it has a new window.
        if (isWindow() && windowHandle() != nullptr && filtered_window_ != windowHandle()) {
            windowHandle()->installEventFilter(this);
            filtered_window_ = windowHandle();
        }
        break;
    case QEvent::WindowTitleChange:
        if (bar_ != nullptr) {
            bar_->update();
        }
        break;
    case QEvent::LayoutRequest:
        // The contents changed what they need without saying so (a line of text set or hidden):
        // a window whose height follows them follows, once the layouts have settled. A window
        // resized by hand that keeps its size does not.
        if (!keeps_size()) {
            queue_fit();
        }
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

void FloatingProcessWindow::closeEvent(QCloseEvent* event) {
    emit place_changed();
    // The contents close first, as they do in a window of the workspace: they may ask before
    // their work ends with them (running_work.h), and refuse. The frame may be gone once they
    // have asked.
    if (contents_ != nullptr) {
        const QPointer<FloatingProcessWindow> alive(this);
        const bool closed = contents_->close();
        if (!closed || alive == nullptr) {
            event->ignore();
            return;
        }
    }
    QWidget::closeEvent(event);
    // Held, its window of the workspace closes with it, so that the workspace activates the
    // window behind it.
    if (QMdiSubWindow* sub = holder(); sub != nullptr && event->isAccepted() && !closing_holder_) {
        closing_holder_ = true;
        sub->close();
    }
}

void FloatingProcessWindow::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    // Moved by the system (Wayland) or by the window itself: the end of a drag by the bar says
    // so too.
    if (!move_offset_) {
        emit place_changed();
    }
}

Qt::Edges FloatingProcessWindow::edges_at(QPoint global) const {
    const QRect frame = geometry();
    if (!resizable_ || !isWindow() || !frame.contains(global)) {
        return {};
    }
    const QPoint p = global - frame.topLeft();
    const int w = frame.width();
    const int h = frame.height();
    Qt::Edges edges;
    const bool near_left = p.x() < resize_band;
    const bool near_right = p.x() >= w - resize_band;
    const bool near_top = p.y() < resize_band;
    const bool near_bottom = p.y() >= h - resize_band;
    if (near_left || near_right) {
        edges |= near_left ? Qt::LeftEdge : Qt::RightEdge;
        if (p.y() < corner_reach) {
            edges |= Qt::TopEdge;
        } else if (p.y() >= h - corner_reach) {
            edges |= Qt::BottomEdge;
        }
    }
    if (near_top || near_bottom) {
        edges |= near_top ? Qt::TopEdge : Qt::BottomEdge;
        if (p.x() < corner_reach) {
            edges |= Qt::LeftEdge;
        } else if (p.x() >= w - corner_reach) {
            edges |= Qt::RightEdge;
        }
    }
    return edges;
}

void FloatingProcessWindow::show_resize_cursor(Qt::Edges edges) {
    if (edges == Qt::Edges()) {
        if (cursor_shown_) {
            QGuiApplication::restoreOverrideCursor();
            cursor_shown_ = false;
        }
        return;
    }
    if (cursor_shown_) {
        QGuiApplication::changeOverrideCursor(cursor_for(edges));
    } else {
        QGuiApplication::setOverrideCursor(cursor_for(edges));
        cursor_shown_ = true;
    }
}

bool FloatingProcessWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == contents_.data()) {
        if (event->type() == QEvent::WindowTitleChange) {
            setWindowTitle(contents_->windowTitle());
        } else if (event->type() == QEvent::DynamicPropertyChange &&
                   static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() ==
                       title_progress_property) {
            // The progress of the contents' step, in the bar in the place of the symbol, also
            // while minimised.
            setProperty(title_progress_property, contents_->property(title_progress_property));
            bar_->update();
            if (QMdiSubWindow* sub = holder()) {
                sub->update();
            }
        }
        return QWidget::eventFilter(watched, event);
    }
    if (QMdiSubWindow* sub = holder()) {
        if (watched == sub && (event->type() == QEvent::Move || event->type() == QEvent::Resize) &&
            !placing_ && !move_offset_) {
            if (sub->size() != held_size_) {
                // Resized from the workspace's band: its new frame is its place.
                if (auto* window = process_window()) {
                    window->use_chosen_size();
                }
                held_place_ = sub->pos();
                held_height_.reset();
                held_size_ = sub->size();
                emit place_changed();
            } else {
                // Moved by the workspace (scrolled): it stays where the user put it.
                place_held();
            }
        } else if (workspace_ != nullptr && watched == workspace_->viewport() &&
                   event->type() == QEvent::Resize) {
            // A workspace that becomes smaller moves it in, and lets it back when it grows; its
            // room changed.
            place_held();
            QTimer::singleShot(0, this, [this] {
                if (held() && isVisible()) {
                    fit_to_contents();
                }
            });
        }
        return QWidget::eventFilter(watched, event);
    }
    if (watched != windowHandle()) {
        return QWidget::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QPoint global = mouse->globalPosition().toPoint();
        if (resizing_ != Qt::Edges()) {
            QRect frame = resize_geometry_;
            const QPoint moved = global - resize_from_;
            const QSize least = minimumSize().expandedTo(layout()->minimumSize());
            const QSize most = maximumSize();
            if ((resizing_ & Qt::LeftEdge) != 0) {
                frame.setLeft(std::clamp(frame.left() + moved.x(), frame.right() - most.width(),
                                         frame.right() - least.width()));
            }
            if ((resizing_ & Qt::RightEdge) != 0) {
                frame.setRight(std::clamp(frame.right() + moved.x(), frame.left() + least.width(),
                                          frame.left() + most.width()));
            }
            if ((resizing_ & Qt::TopEdge) != 0) {
                frame.setTop(std::clamp(frame.top() + moved.y(), frame.bottom() - most.height(),
                                        frame.bottom() - least.height()));
            }
            if ((resizing_ & Qt::BottomEdge) != 0) {
                frame.setBottom(std::clamp(frame.bottom() + moved.y(), frame.top() + least.height(),
                                           frame.top() + most.height()));
            }
            setGeometry(frame);
            return true;
        }
        if (mouse->buttons() == Qt::NoButton) {
            show_resize_cursor(edges_at(global));
        }
        break;
    }
    case QEvent::MouseButtonPress: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QPoint global = mouse->globalPosition().toPoint();
        const Qt::Edges edges = edges_at(global);
        if (mouse->button() != Qt::LeftButton || edges == Qt::Edges()) {
            break;
        }
        // The window resizes itself where it places its windows; the system does it where it
        // does not let programs place them (Wayland), and wherever it refuses, the window does
        // after all.
        if (auto* window = process_window()) {
            window->use_chosen_size();
        }
        if (!system_places_windows() || !windowHandle()->startSystemResize(edges)) {
            resizing_ = edges;
            resize_from_ = global;
            resize_geometry_ = geometry();
        }
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (resizing_ != Qt::Edges()) {
            resizing_ = {};
            emit place_changed();
            return true;
        }
        break;
    case QEvent::Leave:
        show_resize_cursor({});
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace starbench::app
