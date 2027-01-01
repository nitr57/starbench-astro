// SPDX-License-Identifier: GPL-3.0-or-later

#include "panel_dock.h"

#include "icons.h"
#include "small_widgets.h"
#include "style.h"
#include "style_controls.h"

#include <QAction>
#include <QApplication>
#include <QChildEvent>
#include <QCursor>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QHoverEvent>
#include <QLayout>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QSettings>
#include <QStatusBar>
#include <QStyle>
#include <QStyleOptionToolBar>
#include <QTabBar>
#include <QToolBar>
#include <QToolTip>
#include <QVariantMap>
#include <QWindow>

#include <algorithm>
#include <memory>

namespace starbench::app {

namespace {

/// The band inside the frame of a floating panel from which it is resized, and how near a
/// corner a point of an edge moves both edges of the corner.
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

/// Whether a window with the frame can be reached on a screen: the start of its title lies on
/// the available part of one.
bool reachable(const QRect& frame) {
    const QRect title(frame.topLeft(), QSize(std::min(frame.width(), 80), 24));
    const QList<QScreen*> screens = QGuiApplication::screens();
    return std::any_of(screens.begin(), screens.end(), [&](const QScreen* screen) {
        return screen->availableGeometry().contains(title);
    });
}

} // namespace

// --- PanelDock ------------------------------------------------------------------------------

PanelDock::PanelDock(const QString& title, const QString& name, QWidget& panel, PanelHeader& header,
                     Folding folding, QSize unfolded, QMainWindow& window)
    : QDockWidget(title, &window), window_(window), panel_(panel), header_(header),
      folding_(std::move(folding)), unfolded_size_(unfolded) {
    setObjectName(name);
    setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                QDockWidget::DockWidgetFloatable);

    // The body holds the panel, and in its place the strip while the panel is folded at a side.
    body_ = new QWidget(this);
    body_->setObjectName(name + QStringLiteral("_body"));
    strip_ = new FoldedPanelStrip(title, Icon::chevron_left, body_);
    strip_->setObjectName(name + QStringLiteral("_strip"));
    strip_->setToolTip(tr("Unfolds the panel."));
    strip_->hide();
    auto* layout = new QHBoxLayout(body_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(strip_);
    layout->addWidget(&panel_, 1);
    setWidget(body_);

    no_title_ = new QWidget(this);
    no_title_->setObjectName(name + QStringLiteral("_no_title"));
    no_title_->hide();
    setTitleBarWidget(&header_);
    put_back_button_ = header_.add_button(Icon::restore, tr("Put Back into the Main Window"),
                                          name + QStringLiteral("_put_back"));
    hide_button_ = header_.add_button(Icon::close, tr("Hide (View menu shows it again)"),
                                      name + QStringLiteral("_hide"));
    header_.set_buttons_visible(false);
    header_.setContextMenuPolicy(Qt::CustomContextMenu);

    connect(put_back_button_, &QAbstractButton::clicked, this, &PanelDock::put_back);
    connect(hide_button_, &QAbstractButton::clicked, this, &QWidget::hide);
    connect(strip_, &QAbstractButton::clicked, this, [this] { set_folded(false); });
    connect(&header_, &QWidget::customContextMenuRequested, this, &PanelDock::show_context_menu);
    connect(this, &QDockWidget::topLevelChanged, this, [this](bool floating) {
        if (floating) {
            qApp->installEventFilter(this);
        } else {
            qApp->removeEventFilter(this);
            show_resize_cursor({});
        }
        update_fold();
    });
    connect(this, &QDockWidget::dockLocationChanged, this, [this] { update_fold(); });
    // Locked or unlocked: the header's tip and buttons follow, and the grip is drawn or not.
    connect(this, &QDockWidget::featuresChanged, this, [this] {
        held_ = false;
        if (locked()) {
            resizing_ = {};
            show_resize_cursor({});
        }
        update_fold();
        header_.update();
    });
    connect(&header_, &PanelHeader::drag_refused, this, &PanelDock::refused);
    update_fold();
}

PanelDock::~PanelDock() {
    qApp->removeEventFilter(this);
    show_resize_cursor({});
}

PanelPlace PanelDock::place() const {
    if (isFloating()) {
        return PanelPlace::floating;
    }
    switch (window_.dockWidgetArea(const_cast<PanelDock*>(this))) {
    case Qt::RightDockWidgetArea:
        return PanelPlace::right;
    case Qt::TopDockWidgetArea:
        return PanelPlace::top;
    case Qt::BottomDockWidgetArea:
        return PanelPlace::bottom;
    default:
        return PanelPlace::left;
    }
}

bool PanelDock::locked() const { return !features().testFlag(QDockWidget::DockWidgetMovable); }

int PanelDock::strip_width() const { return strip_->sizeHint().width(); }

int PanelDock::header_height() const { return header_.sizeHint().height(); }

int PanelDock::frame_width() const {
    // The dock widget leaves this much room around a floating panel; paintEvent draws the line.
    return style()->pixelMetric(QStyle::PM_DockWidgetFrameWidth, nullptr, this);
}

void PanelDock::set_unfolded_size(QSize size) {
    if (size.isValid()) {
        unfolded_size_ = size;
    }
}

PanelDock::Form PanelDock::form_for(PanelPlace place) const {
    if (!folded()) {
        return Form::unfolded;
    }
    return place == PanelPlace::left || place == PanelPlace::right ? Form::strip : Form::header;
}

void PanelDock::show_fold_icons(PanelPlace place) {
    const bool folded = this->folded();
    switch (place) {
    case PanelPlace::left:
        header_.set_fold_icon(Icon::chevron_left);
        strip_->set_unfold_icon(Icon::chevron_right);
        break;
    case PanelPlace::right:
        header_.set_fold_icon(Icon::chevron_right);
        strip_->set_unfold_icon(Icon::chevron_left);
        break;
    case PanelPlace::top:
        header_.set_fold_icon(folded ? Icon::chevron_down : Icon::chevron_up);
        break;
    case PanelPlace::bottom:
        header_.set_fold_icon(folded ? Icon::chevron_up : Icon::chevron_down);
        break;
    case PanelPlace::floating:
        // Folded, a floating panel keeps its header, as a blind rolled up below it.
        header_.set_fold_icon(folded ? Icon::chevron_down : Icon::chevron_up);
        break;
    }
    if (locked()) {
        // The whole header says it: where it would drag, the arrangement holds it.
        header_.setToolTip((folded ? tr("Unfolds the panel. %1") : tr("Folds the panel away. %1"))
                               .arg(PanelArrangement::locked_tip()));
        return;
    }
    header_.setToolTip(folded ? tr("Unfolds the panel; dragging the header moves it.")
                              : tr("Folds the panel away; dragging the header moves it to "
                                   "another edge, onto another panel, or out of the window."));
}

void PanelDock::update_fold() {
    const PanelPlace place = this->place();
    const bool floating = place == PanelPlace::floating;
    show_fold_icons(place);
    // Locked, a floating panel is neither put back nor hidden from its header; the View menu
    // still hides it.
    header_.set_buttons_visible(floating && !locked());
    const int frame = floating ? frame_width() : 0;

    const Form form = form_for(place);
    if (form_ == form) {
        return;
    }
    const std::optional<Form> before = form_;
    if (before == Form::unfolded && isVisible() && window_.isVisible()) {
        unfolded_size_ = size();
    }
    QWidget* title = form == Form::strip ? no_title_ : static_cast<QWidget*>(&header_);
    if (titleBarWidget() != title) {
        setTitleBarWidget(title);
        if (isWindow()) {
            // A title bar set on a floating dock widget asks the window system to leave it
            // alone, as while it is dragged; a floating panel is an ordinary tool window.
            setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
            show();
        }
    }
    switch (form) {
    case Form::unfolded:
        strip_->hide();
        panel_.show();
        body_->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        break;
    case Form::strip:
        panel_.hide();
        strip_->show();
        // The dock widget is as wide as the strip.
        body_->setMaximumSize(strip_width(), QWIDGETSIZE_MAX);
        break;
    case Form::header:
        panel_.hide();
        strip_->hide();
        // The body takes no room: the dock widget is as high as its title bar.
        body_->setMaximumSize(QWIDGETSIZE_MAX, 0);
        break;
    }
    form_ = form;
    // The least and greatest sizes follow the new form at once, not only at the next layout, so
    // that the window and the main window place the panel by them below.
    body_->layout()->activate();
    layout()->activate();

    if (floating) {
        if (form == Form::header) {
            const int height = header_height() + 2 * frame;
            setMaximumHeight(height);
            resize(width(), height);
        } else {
            setMaximumHeight(QWIDGETSIZE_MAX);
            if (before == Form::header) {
                resize(width(), std::max(unfolded_size_.height(), minimumSizeHint().height()));
            }
        }
    } else {
        setMaximumHeight(QWIDGETSIZE_MAX);
        if (form == Form::unfolded && before.has_value() && before != Form::unfolded) {
            // Unfolded, the panel takes the room back that it had.
            const bool side = place == PanelPlace::left || place == PanelPlace::right;
            window_.resizeDocks({this}, {side ? unfolded_size_.width() : unfolded_size_.height()},
                                side ? Qt::Horizontal : Qt::Vertical);
        }
    }

    const bool folded_now = form != Form::unfolded;
    if (folded_now != folded_shown_) {
        folded_shown_ = folded_now;
        emit folded_changed(folded_now);
    }
}

void PanelDock::float_out() {
    if (isFloating()) {
        return;
    }
    // A strip floats as its header.
    if (titleBarWidget() != &header_) {
        setTitleBarWidget(&header_);
        form_.reset();
    }
    setFloating(true);
    show();
}

void PanelDock::put_back() {
    if (!isFloating()) {
        return;
    }
    setFloating(false);
    if (isFloating() || window_.dockWidgetArea(this) == Qt::NoDockWidgetArea) {
        window_.addDockWidget(home_, this);
    }
    show();
    update_fold();
}

void PanelDock::show_context_menu(QPoint point) {
    QMenu menu(this);
    // The tips of the entries the lock disables say why.
    menu.setToolTipsVisible(true);
    const auto held = [this](QAction* action) {
        if (locked()) {
            action->setEnabled(false);
            action->setToolTip(PanelArrangement::locked_tip());
            action->setStatusTip(PanelArrangement::locked_tip());
        }
    };
    if (isFloating()) {
        held(menu.addAction(tr("Put Back into the Main Window"), this, &PanelDock::put_back));
    } else {
        held(menu.addAction(tr("Float as a Window"), this, &PanelDock::float_out));
    }
    menu.addAction(folded() ? tr("Unfold") : tr("Fold Away"), this,
                   [this] { set_folded(!folded()); });
    held(menu.addAction(tr("Hide"), this, &QWidget::hide));
    menu.exec(header_.mapToGlobal(point));
}

void PanelDock::paintEvent(QPaintEvent* event) {
    QDockWidget::paintEvent(event);
    if (isFloating()) {
        QPainter painter(this);
        painter.setPen(separator_colour());
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }
}

bool PanelDock::event(QEvent* event) {
    if (event->type() == QEvent::StatusTip && isWindow()) {
        // A floating panel is a window of its own; the status line is the main window's.
        QCoreApplication::sendEvent(&window_, event);
        return true;
    }
    return QDockWidget::event(event);
}

Qt::Edges PanelDock::edges_at(QPoint global) const {
    const QRect frame = geometry();
    if (!isFloating() || !frame.contains(global)) {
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
    // Folded to its header, a floating panel only gets wider or narrower.
    if (minimumHeight() == maximumHeight() ||
        maximumHeight() == header_height() + 2 * frame_width()) {
        edges &= ~(Qt::TopEdge | Qt::BottomEdge);
    }
    return edges;
}

void PanelDock::show_resize_cursor(Qt::Edges edges) {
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

bool PanelDock::eventFilter(QObject* watched, QEvent* event) {
    // The events of the floating panel's window, before its widgets get them.
    if (!isFloating() || watched != windowHandle()) {
        return QDockWidget::eventFilter(watched, event);
    }
    if (locked()) {
        // The band of the frame resizes nothing, and shows no resize pointer: the panel's own
        // band and that of the dock widget (which resizes a floating one where the system does
        // not) do not see its events.
        // Only the events of the pointer are mouse events; the others are not looked at as such.
        const QEvent::Type type = event->type();
        const auto* mouse = type == QEvent::MouseMove || type == QEvent::MouseButtonPress ||
                                    type == QEvent::MouseButtonRelease ||
                                    type == QEvent::MouseButtonDblClick
                                ? static_cast<QMouseEvent*>(event)
                                : nullptr;
        const auto in_band = [this, mouse] {
            return mouse != nullptr && edges_at(mouse->globalPosition().toPoint()) != Qt::Edges();
        };
        switch (mouse == nullptr ? QEvent::None : type) {
        case QEvent::MouseMove:
            if (held_ || (mouse->buttons() == Qt::NoButton && in_band())) {
                return true;
            }
            break;
        case QEvent::MouseButtonPress:
            if (mouse->button() == Qt::LeftButton && in_band()) {
                // Until the button is let go, the pointer acts on nothing.
                held_ = true;
                emit refused();
                return true;
            }
            break;
        case QEvent::MouseButtonRelease:
            if (held_ && mouse->button() == Qt::LeftButton) {
                held_ = false;
                return true;
            }
            break;
        default:
            break;
        }
        return QDockWidget::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QPoint global = mouse->globalPosition().toPoint();
        if (resizing_ != Qt::Edges()) {
            QRect frame = resize_geometry_;
            const QPoint moved = global - resize_from_;
            const QSize least = minimumSize().expandedTo(minimumSizeHint());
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
        // The system resizes the window where it can; otherwise the panel does.
        if (!windowHandle()->startSystemResize(edges)) {
            resizing_ = edges;
            resize_from_ = global;
            resize_geometry_ = geometry();
        }
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (resizing_ != Qt::Edges()) {
            resizing_ = {};
            return true;
        }
        break;
    case QEvent::Leave:
        show_resize_cursor({});
        break;
    default:
        break;
    }
    return QDockWidget::eventFilter(watched, event);
}

// --- SectionBar -----------------------------------------------------------------------------

SectionBar::SectionBar(const QString& title, const QString& name, QWidget* parent)
    : QToolBar(title, parent) {
    setObjectName(name);
    // Hover events say where the pointer is: over the handle or not.
    setAttribute(Qt::WA_Hover);
}

QRect SectionBar::handle_rect() const {
    if (!isMovable()) {
        return {};
    }
    QStyleOptionToolBar option;
    initStyleOption(&option);
    const QRect handle = style()->subElementRect(QStyle::SE_ToolBarHandle, &option, this);
    return handle.isValid() ? handle : QRect();
}

QRect SectionBar::grip_rect() const {
    const QRect handle = handle_rect();
    if (handle.isEmpty()) {
        return {};
    }
    // The handle is narrow; the margin before it takes the bar too, across the whole bar.
    if (orientation() == Qt::Horizontal) {
        return {0, 0, handle.right() + 1, height()};
    }
    return {0, 0, width(), handle.bottom() + 1};
}

QString SectionBar::grip_tip() const {
    if (locked_) {
        return tr("%1. %2").arg(windowTitle(), PanelArrangement::locked_tip());
    }
    return tr("%1: drag to move the bar to another edge of the window or out of the window.")
        .arg(windowTitle());
}

void SectionBar::set_locked(bool locked) {
    if (locked == locked_) {
        return;
    }
    locked_ = locked;
    // The style draws no grip while the property is set; the handle keeps its room.
    setProperty(style_property::grip_held, locked);
    set_grip_hot(false);
    update_pointer();
    update(handle_rect().adjusted(-4, -4, 4, 4));
}

void SectionBar::set_grip_hot(bool hot) {
    if (hot == grip_hot_) {
        return;
    }
    grip_hot_ = hot;
    // The style draws the grip bright while the property is set.
    setProperty(style_property::grip_hot, hot);
    update(handle_rect().adjusted(-4, -4, 4, 4));
}

void SectionBar::update_pointer() {
    if (dragging_) {
        setCursor(Qt::ClosedHandCursor);
    } else if (grip_hot_) {
        setCursor(Qt::OpenHandCursor);
    } else {
        unsetCursor();
    }
}

bool SectionBar::event(QEvent* event) {
    switch (event->type()) {
    case QEvent::HoverEnter:
    case QEvent::HoverMove:
    case QEvent::HoverLeave: {
        // The tool bar sets a pointer of its own over the handle; this one follows it.
        const bool done = QToolBar::event(event);
        const QPoint at = static_cast<QHoverEvent*>(event)->position().toPoint();
        set_grip_hot(!locked_ && event->type() != QEvent::HoverLeave && grip_rect().contains(at));
        update_pointer();
        return done;
    }
    case QEvent::MouseButtonPress: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        const QPoint at = mouse->position().toPoint();
        const QRect handle = handle_rect();
        if (mouse->button() != Qt::LeftButton || !grip_rect().contains(at)) {
            break;
        }
        if (locked_) {
            // The tool bar would start its drag here: it does not get the press.
            emit refused();
            event->accept();
            return true;
        }
        dragging_ = true;
        update_pointer();
        if (handle.contains(at)) {
            break;
        }
        // Taken beside the handle: as if on it, where the tool bar starts its drag.
        const QPointF on(std::clamp(at.x(), handle.left(), handle.right()),
                         std::clamp(at.y(), handle.top(), handle.bottom()));
        QMouseEvent moved(mouse->type(), on, mapToGlobal(on), mouse->button(), mouse->buttons(),
                          mouse->modifiers());
        const bool done = QToolBar::event(&moved);
        event->setAccepted(moved.isAccepted());
        return done;
    }
    case QEvent::MouseButtonRelease: {
        const bool done = QToolBar::event(event);
        if (dragging_ && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            dragging_ = false;
            update_pointer();
        }
        return done;
    }
    case QEvent::ToolTip: {
        const auto* help = static_cast<QHelpEvent*>(event);
        const QRect grip = grip_rect();
        if (grip.contains(help->pos())) {
            QToolTip::showText(help->globalPos(), grip_tip(), this, grip);
            return true;
        }
        break;
    }
    default:
        break;
    }
    return QToolBar::event(event);
}

// --- PanelArrangement -----------------------------------------------------------------------

const char* const PanelArrangement::state_key = "main_window/arrangement";
const char* const PanelArrangement::folded_key = "main_window/folded_panels";
const char* const PanelArrangement::sizes_key = "main_window/unfolded_sizes";
const char* const PanelArrangement::geometry_key = "main_window/geometry";
const char* const PanelArrangement::locked_key = "main_window/arrangement_locked";

PanelArrangement::PanelArrangement(QMainWindow& window, QSettings& store)
    : QObject(&window), window_(window), store_(store) {
    // The panels at the sides reach from the tool bars to the status line; the panels at the
    // top and bottom lie between them, above and below the workspace.
    window_.setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
    window_.setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    window_.setCorner(Qt::TopRightCorner, Qt::RightDockWidgetArea);
    window_.setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    // Without animations: the panels are where they go at once.
    window_.setDockOptions(QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);
    // The View menu shows and hides the panels; no second menu of them on the bars.
    window_.setContextMenuPolicy(Qt::NoContextMenu);

    default_action_ = new QAction(tr("&Default Arrangement"), this);
    default_action_->setObjectName(QStringLiteral("default_arrangement"));
    default_tip_ = tr("Puts the panels and the tool bars back as they are at the first start.");
    default_action_->setStatusTip(default_tip_);
    connect(default_action_, &QAction::triggered, this, &PanelArrangement::restore_default);

    lock_action_ = new QAction(tr("Loc&k Arrangement"), this);
    lock_action_->setObjectName(QStringLiteral("lock_arrangement"));
    lock_action_->setCheckable(true);
    lock_action_->setStatusTip(
        tr("Holds the panels and the tool bars where they are and at their sizes, so that a drag "
           "does not move them by accident; folding, showing and hiding them stay possible."));
    connect(lock_action_, &QAction::toggled, this, &PanelArrangement::set_locked);
    // The separators of the main window and the tab bars it makes are its own: their events
    // pass here first.
    window_.installEventFilter(this);
}

QString PanelArrangement::locked_tip() {
    return tr("The arrangement is locked: View › Lock Arrangement unlocks it.");
}

void PanelArrangement::set_locked(bool locked) {
    if (locked == locked_) {
        return;
    }
    locked_ = locked;
    lock_action_->setChecked(locked);
    // Locked, a panel can be shown, hidden and folded, but not moved or floated (PanelHeader
    // asks for Movable before it passes a drag on).
    const QDockWidget::DockWidgetFeatures features = locked ? QDockWidget::DockWidgetClosable
                                                            : QDockWidget::DockWidgetClosable |
                                                                  QDockWidget::DockWidgetMovable |
                                                                  QDockWidget::DockWidgetFloatable;
    for (PanelDock* dock : docks_) {
        dock->setFeatures(features);
    }
    for (QToolBar* bar : bars_) {
        if (auto* section = qobject_cast<SectionBar*>(bar)) {
            section->set_locked(locked);
        } else {
            bar->setMovable(!locked);
        }
    }
    lock_tab_bars();
    // Default Arrangement would throw the held arrangement away at one click.
    default_action_->setEnabled(!locked);
    default_action_->setStatusTip(locked ? locked_tip() : default_tip_);
    default_action_->setToolTip(locked ? locked_tip() : QString());
    emit locked_changed(locked);
}

void PanelArrangement::lock_tab_bars() {
    // The main window makes a tab bar for each place where panels are stacked, and keeps those
    // it no longer needs for the next.
    for (QTabBar* bar : window_.findChildren<QTabBar*>(Qt::FindDirectChildrenOnly)) {
        bar->setMovable(!locked_);
    }
}

void PanelArrangement::refuse() {
    window_.statusBar()->showMessage(locked_tip(), 8000);
    emit refused();
}

bool PanelArrangement::on_separator(QPoint point) const {
    if (const QWidget* child = window_.childAt(point)) {
        // Where a separator is a line of a pixel, the main window lays a plain widget of its own
        // over it (qt_qmainwindow_extended_splitter), a few pixels wide, so that it is taken.
        return child->parentWidget() == &window_ && child != window_.centralWidget() &&
               child->metaObject() == &QWidget::staticMetaObject;
    }
    // Otherwise the main window takes the presses on its separators itself: what of it lies
    // among the panels docked and the workspace is a separator.
    QRect inner;
    if (const QWidget* centre = window_.centralWidget(); centre != nullptr && centre->isVisible()) {
        inner = centre->geometry();
    }
    for (const PanelDock* dock : docks_) {
        if (!dock->isFloating() && dock->isVisible()) {
            inner |= dock->geometry();
        }
    }
    return inner.contains(point);
}

void PanelArrangement::add(PanelDock& dock, Qt::DockWidgetArea area, QSize size,
                           PanelDock* below_of, bool hidden) {
    docks_.push_back(&dock);
    defaults_.push_back({&dock, area, size, below_of, hidden});
    dock.set_home(area);
    if (below_of != nullptr) {
        window_.addDockWidget(area, &dock);
        window_.splitDockWidget(below_of, &dock, Qt::Vertical);
    } else {
        window_.addDockWidget(area, &dock);
    }
    connect(&dock, &PanelDock::folded_changed, this, [this, &dock] { fold_with(dock); });
    // A panel brought to an edge gives the panels there its state.
    connect(&dock, &QDockWidget::dockLocationChanged, this, [this, &dock] { fold_with(dock); });
    connect(&dock, &PanelDock::refused, this, &PanelArrangement::refuse);
    if (locked_) {
        dock.setFeatures(QDockWidget::DockWidgetClosable);
    }
    if (hidden) {
        dock.hide();
    }
}

bool PanelArrangement::below_by_default(const PanelDock& dock, const PanelDock& other) const {
    const PanelDock* at = &dock;
    while (at != nullptr && at != &other) {
        const auto entry = std::find_if(defaults_.begin(), defaults_.end(),
                                        [&](const Default& each) { return each.dock == at; });
        at = entry != defaults_.end() ? entry->below_of : nullptr;
    }
    return at == &other && &dock != &other;
}

void PanelArrangement::add_above(PanelDock& dock, PanelDock& below, QSize size) {
    const auto area = below.home();
    // The panels that are still where they are by default, below the original one, do not make
    // the column one the user arranged; a hidden one shows nowhere.
    std::vector<PanelDock*> under;
    for (const Default& entry : defaults_) {
        PanelDock* each = entry.dock;
        if (below_by_default(*each, below) && !each->isFloating() &&
            window_.dockWidgetArea(each) == area && window_.tabifiedDockWidgets(each).empty() &&
            (each->isHidden() || each->y() > below.y())) {
            under.push_back(each);
        }
    }
    auto column = docked_at(area);
    std::erase_if(column, [&under](PanelDock* each) {
        return std::find(under.begin(), under.end(), each) != under.end();
    });
    add(dock, area, size);
    // A user may already have moved, hidden or tabbed the original panel.
    if (column.size() == 1 && column.front() == &below &&
        window_.tabifiedDockWidgets(&below).empty()) {
        // This takes the original panel out of the column and puts it directly below the new
        // one, so those below it go below it again.
        window_.splitDockWidget(&dock, &below, Qt::Vertical);
        PanelDock* above = &below;
        for (PanelDock* each : under) {
            window_.splitDockWidget(above, each, Qt::Vertical);
            above = each;
        }
    }

    // Default Arrangement places the head first and splits the column below it.
    for (auto& entry : defaults_) {
        if (entry.dock == &below) {
            entry.below_of = &dock;
        }
    }
    std::rotate(defaults_.begin(), defaults_.end() - 1, defaults_.end());
}

void PanelArrangement::add_tool_bars(const std::vector<QToolBar*>& bars, QToolBar& options) {
    bars_ = bars;
    options_ = &options;
    bars_menu_ = new QMenu(tr("Tool &Bars"), &window_);
    bars_menu_->setObjectName(QStringLiteral("tool_bars_menu"));
    for (QToolBar* bar : bars_) {
        bar->setMovable(true);
        bar->setFloatable(true);
        bar->setAllowedAreas(Qt::AllToolBarAreas);
        window_.addToolBar(Qt::TopToolBarArea, bar);
        bar->installEventFilter(this);
        if (auto* section = qobject_cast<SectionBar*>(bar)) {
            connect(section, &SectionBar::refused, this, &PanelArrangement::refuse);
            section->set_locked(locked_);
        } else {
            bar->setMovable(!locked_);
        }
        // Checked while the bar is shown, wherever it is.
        QAction* entry = bar->toggleViewAction();
        entry->setObjectName(QStringLiteral("show_") + bar->objectName());
        entry->setStatusTip(tr("Shows the bar of these tools, or hides it; the tools stay in "
                               "the menus and on their keys."));
        bars_menu_->addAction(entry);
    }
    options.setMovable(false);
    options.setFloatable(false);
    options.setAllowedAreas(Qt::TopToolBarArea);
    window_.addToolBar(Qt::TopToolBarArea, &options);
}

PanelDock* PanelArrangement::dock(const QString& name) const {
    const auto found = std::find_if(docks_.begin(), docks_.end(), [&](const PanelDock* dock) {
        return dock->objectName() == name;
    });
    return found != docks_.end() ? *found : nullptr;
}

QAction* PanelArrangement::view_action(PanelDock& dock, const QString& text, const QString& name,
                                       const QKeySequence& shortcut, const QString& tip) {
    auto* action = new QAction(text, this);
    action->setObjectName(name);
    action->setCheckable(true);
    action->setShortcut(shortcut);
    action->setStatusTip(tip);
    // Whether the panel is in front where it lies: not behind another one's tab.
    auto in_front = std::make_shared<bool>(true);
    const auto sync = [action, &dock, in_front] {
        action->setChecked(*in_front && !dock.isHidden() && !dock.folded());
    };
    connect(&dock, &QDockWidget::visibilityChanged, action, [sync, in_front](bool visible) {
        *in_front = visible;
        sync();
    });
    connect(&dock, &PanelDock::folded_changed, action, sync);
    // Qt 6.4 can restore a hidden dock before the window is shown without emitting
    // visibilityChanged. Read its final hidden state even then.
    connect(this, &PanelArrangement::arrangement_restored, action, sync);
    connect(action, &QAction::triggered, this,
            [this, &dock](bool checked) { show_panel(dock, checked); });
    sync();
    return action;
}

void PanelArrangement::show_panel(PanelDock& dock, bool shown) {
    if (!shown) {
        dock.hide();
        return;
    }
    dock.show();
    dock.raise();
    dock.set_folded(false);
    // Its edge may have been folded while the panel was hidden: it unfolds too. Otherwise the
    // panels there keep the sizes they have.
    const Qt::DockWidgetArea area = window_.dockWidgetArea(&dock);
    const std::vector<PanelDock*> together = docked_at(area);
    const auto folded = std::find_if(together.begin(), together.end(),
                                     [](const PanelDock* each) { return each->folded(); });
    if (dock.isFloating() || folded == together.end()) {
        return;
    }
    // The edge gets back the width the folded panels had, not the one of this panel, which was
    // not there when the user set it.
    const QSize had = (*folded)->unfolded_size();
    const QSize own = dock.unfolded_size();
    const bool side = area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea;
    dock.set_unfolded_size(side ? QSize(had.width(), own.height())
                                : QSize(own.width(), had.height()));
    fold_with(dock);
}

void PanelArrangement::hide_hidden_by_default() {
    for (const Default& entry : defaults_) {
        if (entry.hidden) {
            entry.dock->hide();
        }
    }
}

std::vector<PanelDock*> PanelArrangement::docked_at(Qt::DockWidgetArea area) const {
    std::vector<PanelDock*> docked;
    for (PanelDock* dock : docks_) {
        if (!dock->isFloating() && !dock->isHidden() && window_.dockWidgetArea(dock) == area) {
            docked.push_back(dock);
        }
    }
    return docked;
}

void PanelArrangement::fold_with(PanelDock& dock) {
    if (folding_ || dock.isFloating() || dock.isHidden()) {
        return;
    }
    const bool folded = dock.folded();
    const Qt::DockWidgetArea area = window_.dockWidgetArea(&dock);
    const std::vector<PanelDock*> together = docked_at(area);
    // The sizes the others have now, before the edge narrows around the panels folded first;
    // they are what the panels get back when they unfold.
    std::vector<std::pair<PanelDock*, QSize>> sizes_before;
    if (folded && window_.isVisible()) {
        for (PanelDock* other : together) {
            if (other != &dock && !other->folded()) {
                sizes_before.emplace_back(other, other->size());
            }
        }
    }
    folding_ = true;
    for (PanelDock* other : together) {
        if (other != &dock && other->folded() != folded) {
            other->set_folded(folded);
        }
    }
    folding_ = false;
    for (const auto& [other, size] : sizes_before) {
        other->set_unfolded_size(size);
    }
    if (!folded && together.size() > 1) {
        // Unfolded one after the other, each would take its room from those before it; all at
        // once, each gets back what it had.
        const bool side = area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea;
        QList<QDockWidget*> docks;
        QList<int> sizes;
        for (PanelDock* other : together) {
            docks << other;
            sizes << (side ? other->unfolded_size().width() : other->unfolded_size().height());
        }
        window_.resizeDocks(docks, sizes, side ? Qt::Horizontal : Qt::Vertical);
        // Along the edge too: the panels of a column share its height as they did, which the
        // main window would otherwise divide anew among them.
        QList<int> shares;
        for (PanelDock* other : together) {
            shares << (side ? other->unfolded_size().height() : other->unfolded_size().width());
        }
        window_.resizeDocks(docks, shares, side ? Qt::Vertical : Qt::Horizontal);
    }
}

void PanelArrangement::restore_default() {
    const bool was_folding = folding_;
    folding_ = true;
    for (const Default& entry : defaults_) {
        entry.dock->set_folded(false);
        if (entry.dock->isFloating()) {
            entry.dock->put_back();
        }
        window_.removeDockWidget(entry.dock);
    }
    for (const Default& entry : defaults_) {
        window_.addDockWidget(entry.area, entry.dock);
        if (entry.below_of != nullptr) {
            window_.splitDockWidget(entry.below_of, entry.dock, Qt::Vertical);
        }
        // Taken out of the window, a panel is hidden.
        if (!entry.hidden) {
            entry.dock->show();
        }
    }
    folding_ = was_folding;
    // The default sizes: the widths at the sides, the heights at the top and bottom.
    QList<QDockWidget*> across;
    QList<int> widths;
    QList<QDockWidget*> along;
    QList<int> heights;
    for (const Default& entry : defaults_) {
        const bool side =
            entry.area == Qt::LeftDockWidgetArea || entry.area == Qt::RightDockWidgetArea;
        if (side && entry.below_of == nullptr) {
            across << entry.dock;
            widths << entry.size.width();
        } else if (!side) {
            along << entry.dock;
            heights << entry.size.height();
        }
        entry.dock->set_unfolded_size(entry.size);
    }
    window_.resizeDocks(across, widths, Qt::Horizontal);
    window_.resizeDocks(along, heights, Qt::Vertical);
    // Panels stacked in a column share it as the default sizes say, all of the column at once.
    for (const Default& top : defaults_) {
        if (top.below_of != nullptr) {
            continue;
        }
        QList<QDockWidget*> column{top.dock};
        QList<int> shares{top.size.height()};
        for (bool found = true; found;) {
            found = false;
            for (const Default& entry : defaults_) {
                if (entry.below_of != nullptr && entry.below_of == column.back()) {
                    column << entry.dock;
                    shares << entry.size.height();
                    found = true;
                    break;
                }
            }
        }
        if (column.size() > 1) {
            window_.resizeDocks(column, shares, Qt::Vertical);
        }
    }
    if (options_ != nullptr) {
        // One row at the top: the tool bars in their order, then the options. Taken out first,
        // so that none keeps a row or a place of its own.
        for (QToolBar* bar : bars_) {
            if (bar->isFloating()) {
                move_tool_bar(*bar, Qt::TopToolBarArea);
            }
            window_.removeToolBarBreak(bar);
            window_.removeToolBar(bar);
        }
        window_.removeToolBarBreak(options_);
        window_.removeToolBar(options_);
        for (QToolBar* bar : bars_) {
            window_.addToolBar(Qt::TopToolBarArea, bar);
            bar->show();
        }
        window_.addToolBar(Qt::TopToolBarArea, options_);
        options_->show();
        emit tool_bars_placed(nullptr);
    }
}

void PanelArrangement::move_to(PanelDock& dock, Qt::DockWidgetArea area) {
    if (dock.isFloating()) {
        dock.put_back();
    }
    window_.removeDockWidget(&dock);
    window_.addDockWidget(area, &dock);
    dock.show();
    dock.update_fold();
}

void PanelArrangement::move_tool_bar(QToolBar& bar, Qt::ToolBarArea area) {
    if (area == Qt::NoToolBarArea) {
        if (bar.isFloating()) {
            bar.show();
            return;
        }
        // Floated as the bar floats when it is dragged out: a tool window of its own, at the
        // place it had, a little lower.
        const QPoint at = bar.mapToGlobal(QPoint(0, 0)) + QPoint(0, bar.height());
        bar.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
        bar.adjustSize();
        bar.move(at);
        bar.show();
        emit bar.topLevelChanged(true);
        return;
    }
    const bool was_floating = bar.isFloating();
    if (area == Qt::TopToolBarArea && options_ != nullptr && &bar != options_ &&
        window_.toolBarArea(options_) == Qt::TopToolBarArea) {
        // The options follow the tools in the top row.
        window_.insertToolBar(options_, &bar);
    } else {
        window_.addToolBar(area, &bar);
    }
    bar.show();
    if (was_floating) {
        emit bar.topLevelChanged(false);
    }
    emit tool_bars_placed(&bar);
}

void PanelArrangement::store() const {
    store_.setValue(QString::fromLatin1(geometry_key), window_.saveGeometry());
    store_.setValue(QString::fromLatin1(state_key), window_.saveState(version));
    QStringList folded;
    QVariantMap sizes;
    for (const PanelDock* dock : docks_) {
        if (dock->folded()) {
            folded << dock->objectName();
        }
        const bool shown = !dock->folded() && dock->isVisible() && window_.isVisible();
        sizes.insert(dock->objectName(), shown ? dock->size() : dock->unfolded_size());
    }
    store_.setValue(QString::fromLatin1(folded_key), folded);
    store_.setValue(QString::fromLatin1(sizes_key), sizes);
    store_.setValue(QString::fromLatin1(locked_key), locked_);
}

bool PanelArrangement::restore() {
    const bool restored = restore_places();
    // Locked last, so that restoring moved what it had to; stored before the lock: unlocked.
    set_locked(store_.value(QString::fromLatin1(locked_key), false).toBool());
    emit arrangement_restored();
    return restored;
}

bool PanelArrangement::restore_places() {
    // The window first, so that the panels get their sizes in the window they were stored in.
    const QByteArray geometry = store_.value(QString::fromLatin1(geometry_key)).toByteArray();
    if (!geometry.isEmpty() && window_.restoreGeometry(geometry) &&
        !reachable(window_.frameGeometry()) && !window_.isMaximized() && !window_.isFullScreen()) {
        // Off every screen: onto the primary one, within it.
        if (const QScreen* screen = QGuiApplication::primaryScreen()) {
            const QRect available = screen->availableGeometry();
            const QSize size = window_.size().boundedTo(available.size());
            window_.setGeometry(QRect(available.topLeft(), size));
        }
    }
    const QByteArray state = store_.value(QString::fromLatin1(state_key)).toByteArray();
    if (state.isEmpty()) {
        return false;
    }
    const QStringList folded = store_.value(QString::fromLatin1(folded_key)).toStringList();
    // Out of the window first, so that a panel the stored arrangement does not name (one that
    // came after it was stored) stays out, and is told apart from the panels it names, which
    // it puts back, also those it holds hidden or floating.
    for (PanelDock* dock : docks_) {
        window_.removeDockWidget(dock);
    }
    if (!window_.restoreState(state, version)) {
        // An arrangement of an earlier version (the tools in one strip) or one that cannot be
        // read: the default places, with the panels folded that were folded.
        restore_default();
        fold_stored(folded);
        return false;
    }
    const QVariantMap sizes = store_.value(QString::fromLatin1(sizes_key)).toMap();
    std::vector<PanelDock*> missing;
    folding_ = true;
    for (PanelDock* dock : docks_) {
        if (window_.dockWidgetArea(dock) == Qt::NoDockWidgetArea) {
            missing.push_back(dock);
            continue;
        }
        dock->set_folded(folded.contains(dock->objectName()));
        dock->set_unfolded_size(sizes.value(dock->objectName()).toSize());
    }
    folding_ = false;
    for (PanelDock* dock : missing) {
        place_new(*dock);
    }
    bring_onto_screen();
    return true;
}

void PanelArrangement::place_new(PanelDock& dock) {
    const auto entry = std::find_if(defaults_.begin(), defaults_.end(),
                                    [&](const Default& other) { return other.dock == &dock; });
    if (entry == defaults_.end()) {
        return;
    }
    // Below the panel it lies below by default where that one is docked at the same edge,
    // otherwise after the panels at its edge.
    PanelDock* above = entry->below_of;
    const bool beside = above != nullptr && !above->isFloating() && !above->isHidden() &&
                        window_.dockWidgetArea(above) == entry->area;
    window_.addDockWidget(entry->area, &dock);
    if (beside) {
        window_.splitDockWidget(above, &dock, Qt::Vertical);
    }
    dock.set_unfolded_size(entry->size);
    if (entry->hidden) {
        return;
    }
    dock.show();
    // The panels of an edge fold together: as the others there are.
    const std::vector<PanelDock*> together = docked_at(entry->area);
    const auto other = std::find_if(together.begin(), together.end(),
                                    [&](const PanelDock* each) { return each != &dock; });
    folding_ = true;
    dock.set_folded(other != together.end() && (*other)->folded());
    folding_ = false;
    if (beside) {
        const bool side =
            entry->area == Qt::LeftDockWidgetArea || entry->area == Qt::RightDockWidgetArea;
        window_.resizeDocks({&dock}, {side ? entry->size.height() : entry->size.width()},
                            side ? Qt::Vertical : Qt::Horizontal);
    }
}

void PanelArrangement::fold_stored(const QStringList& folded) {
    folding_ = true;
    for (PanelDock* dock : docks_) {
        dock->set_folded(folded.contains(dock->objectName()));
    }
    // The panels of an edge fold together: as the first of them was.
    for (const Qt::DockWidgetArea area : {Qt::LeftDockWidgetArea, Qt::RightDockWidgetArea,
                                          Qt::TopDockWidgetArea, Qt::BottomDockWidgetArea}) {
        const std::vector<PanelDock*> together = docked_at(area);
        for (PanelDock* dock : together) {
            dock->set_folded(together.front()->folded());
        }
    }
    folding_ = false;
}

void PanelArrangement::bring_onto_screen() {
    const QScreen* screen =
        window_.screen() != nullptr ? window_.screen() : QGuiApplication::primaryScreen();
    if (screen == nullptr) {
        return;
    }
    const QRect available = screen->availableGeometry();
    const auto bring = [&](QWidget& widget) {
        if (!reachable(widget.frameGeometry())) {
            const QSize size = widget.size().boundedTo(available.size());
            widget.setGeometry(
                QRect(available.center() - QPoint(size.width(), size.height()) / 2, size));
        }
    };
    for (PanelDock* dock : docks_) {
        if (dock->isFloating()) {
            bring(*dock);
        }
    }
    for (QToolBar* bar : bars_) {
        if (bar->isFloating()) {
            bring(*bar);
        }
    }
}

bool PanelArrangement::eventFilter(QObject* watched, QEvent* event) {
    if (watched == &window_) {
        switch (event->type()) {
        case QEvent::ChildPolished:
            // A tab bar the main window made for panels stacked while the arrangement is locked:
            // it made it movable.
            if (locked_ && qobject_cast<QTabBar*>(static_cast<QChildEvent*>(event)->child())) {
                lock_tab_bars();
            }
            break;
        case QEvent::MouseButtonPress: {
            // Locked, a separator is not taken: the main window does not get the press.
            const auto* mouse = static_cast<QMouseEvent*>(event);
            if (locked_ && mouse->button() == Qt::LeftButton &&
                on_separator(mouse->position().toPoint())) {
                refuse();
                return true;
            }
            break;
        }
        case QEvent::MouseMove:
            // Nor does it show the resize pointer over a separator.
            if (locked_ && on_separator(static_cast<QMouseEvent*>(event)->position().toPoint())) {
                return true;
            }
            break;
        case QEvent::HoverMove:
            if (locked_ && on_separator(static_cast<QHoverEvent*>(event)->position().toPoint())) {
                return true;
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }
    if (event->type() == QEvent::StatusTip && watched->isWidgetType() &&
        static_cast<QWidget*>(watched)->isWindow() &&
        std::find(bars_.begin(), bars_.end(), watched) != bars_.end()) {
        // A floating bar is a window of its own; the status line is the main window's.
        QCoreApplication::sendEvent(&window_, event);
        return true;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace starbench::app
