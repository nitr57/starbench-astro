// SPDX-License-Identifier: GPL-3.0-or-later

#include "minimised_windows.h"

#include "window_snap.h"

#include <QAction>
#include <QApplication>
#include <QChildEvent>
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QSettings>
#include <QStyle>
#include <QStyleOptionTitleBar>
#include <QToolTip>
#include <QWindowStateChangeEvent>

#include <algorithm>
#include <functional>
#include <vector>

namespace starbench::app {

namespace {

/// The property of a floating window that tells the style whether its face is shown.
constexpr char face_property[] = "starbench_minimised_face_shown";
/// The property of a floating window that tells the style whether it is selected.
constexpr char selected_property[] = "starbench_minimised_selected";

/// Whether the key acts on the selected windows: Delete closes them, Enter restores them,
/// Escape clears the selection.
bool selection_key_of(const QKeyEvent& key) {
    if ((key.modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier) {
        return false;
    }
    switch (key.key()) {
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Escape:
        return true;
    default:
        return false;
    }
}

} // namespace

MinimisedWindows::MinimisedWindows(QMdiArea& workspace, QSettings* store, QObject* parent)
    : QObject(parent), workspace_(workspace), store_(store) {
    if (store_ != nullptr) {
        faces_shown_ = store_->value(QString::fromLatin1(faces_shown_key), true).toBool();
    }
    workspace_.viewport()->installEventFilter(this);
    for (QMdiSubWindow* window : workspace_.subWindowList()) {
        watch(*window);
        if (minimised(*window)) {
            bring_to_front(*window);
        }
    }
    // A minimised window made active comes in front of the other minimised ones.
    connect(&workspace_, &QMdiArea::subWindowActivated, this, [this](QMdiSubWindow* window) {
        if (window != nullptr && minimised(*window)) {
            bring_to_front(*window);
        }
        keep_in_front();
    });
    keep_in_front();
}

// The workspace may be gone first; Qt forgets an event filter that is destroyed.
MinimisedWindows::~MinimisedWindows() = default;

void MinimisedWindows::watch(QMdiSubWindow& window) {
    if (entries_.contains(&window)) {
        return;
    }
    Entry& entry = entries_.emplace(&window, Entry{}).first->second;
    window.installEventFilter(this);
    const QMdiSubWindow* key = &window;
    connect(&window, &QObject::destroyed, this, [this, key] {
        entries_.erase(key);
        // A window closed leaves the selection.
        const std::size_t before = selection_.size();
        std::erase_if(selection_, [key](const QPointer<QMdiSubWindow>& selected) {
            return selected.isNull() || selected.data() == key;
        });
        if (selection_.size() != before) {
            emit selection_changed();
        }
    });
    // The entry of the window's menu, shown while the window is minimised and has a face.
    if (QMenu* menu = window.systemMenu()) {
        auto* action = new QAction(tr("Show &Picture"), menu);
        action->setObjectName(QStringLiteral("show_minimised_picture"));
        action->setCheckable(true);
        action->setVisible(false);
        // With the other switch of the menu (Stay on Top), before Close.
        const QList<QAction*> actions = menu->actions();
        const auto separator =
            std::find_if(actions.begin(), actions.end(),
                         [](const QAction* item) { return item->isSeparator(); });
        menu->insertAction(separator != actions.end() ? *separator : nullptr, action);
        entry.action = action;
        // Beside it, the entry that selects every minimised window.
        auto* select_all_action = new QAction(tr("Select &All Minimised Windows"), menu);
        select_all_action->setObjectName(QStringLiteral("select_all_minimised"));
        select_all_action->setStatusTip(
            tr("Selects every minimised window, to restore or close them together."));
        select_all_action->setVisible(false);
        menu->insertAction(separator != actions.end() ? *separator : nullptr, select_all_action);
        connect(select_all_action, &QAction::triggered, this, &MinimisedWindows::select_all);
        entry.select_all_action = select_all_action;
        add_selection_actions(window, *menu, entry);
        QPointer<QMdiSubWindow> target(&window);
        connect(action, &QAction::triggered, this, [this, target](bool checked) {
            if (target != nullptr) {
                set_face_shown(*target, checked);
            }
        });
        connect(menu, &QMenu::aboutToShow, this, [this, target] {
            if (target != nullptr) {
                update_face_action(*target);
                update_selection_actions(*target);
            }
        });
    }
}

void MinimisedWindows::add_selection_actions(QMdiSubWindow& window, QMenu& menu, Entry& entry) {
    // At the top of the menu, before the window's own entries.
    QAction* first = menu.actions().isEmpty() ? nullptr : menu.actions().front();
    const QPointer<QMdiSubWindow> target(&window);
    const auto add = [&](const QString& text, const char* name, const QString& tip,
                         const std::function<void()>& handler) {
        auto* action = new QAction(text, &menu);
        action->setObjectName(QString::fromLatin1(name));
        action->setStatusTip(tip);
        action->setVisible(false);
        menu.insertAction(first, action);
        connect(action, &QAction::triggered, this, handler);
        entry.selection_actions.emplace_back(action);
    };
    add(tr("Restore S&elected"), "restore_selected_minimised",
        tr("Restores all the selected minimised windows; this one becomes the active one."),
        [this, target] { restore_selection(target); });
    add(tr("Close Se&lected"), "close_selected_minimised",
        tr("Closes all the selected minimised windows, asking once about unsaved changes."),
        [this] { close_selection(); });
    add(tr("Sh&ow Pictures"), "show_selected_pictures",
        tr("Shows the pictures of the selected minimised images below their bars."),
        [this] { set_selection_faces_shown(true); });
    add(tr("&Hide Pictures"), "hide_selected_pictures",
        tr("Folds the pictures of the selected minimised images away to their bars."),
        [this] { set_selection_faces_shown(false); });
    auto* separator = new QAction(&menu);
    separator->setSeparator(true);
    separator->setVisible(false);
    menu.insertAction(first, separator);
    entry.selection_actions.emplace_back(separator);
}

void MinimisedWindows::update_selection_actions(QMdiSubWindow& window) {
    const auto found = entries_.find(&window);
    if (found == entries_.end()) {
        return;
    }
    const Entry& entry = found->second;
    if (entry.select_all_action != nullptr) {
        entry.select_all_action->setVisible(minimised(window));
    }
    const std::vector<QMdiSubWindow*> chosen = selection();
    const bool several = selected(window) && chosen.size() >= 2;
    bool any_shown = false;
    bool any_hidden = false;
    for (const QMdiSubWindow* sub : chosen) {
        if (face_of(*sub) != nullptr) {
            (face_shown(*sub) ? any_shown : any_hidden) = true;
        }
    }
    // Restore, Close, Show Pictures, Hide Pictures, the separator.
    const bool shown[] = {several, several, several && any_hidden, several && any_shown, several};
    for (std::size_t i = 0; i < entry.selection_actions.size() && i < std::size(shown); ++i) {
        if (entry.selection_actions[i] != nullptr) {
            entry.selection_actions[i]->setVisible(shown[i]);
        }
    }
}

std::vector<QMdiSubWindow*> MinimisedWindows::selection() const {
    std::vector<QMdiSubWindow*> windows;
    for (const QPointer<QMdiSubWindow>& window : selection_) {
        if (window != nullptr && minimised(*window)) {
            windows.push_back(window);
        }
    }
    return windows;
}

bool MinimisedWindows::selected(const QMdiSubWindow& window) const {
    return minimised(window) && std::any_of(selection_.begin(), selection_.end(),
                                            [&window](const QPointer<QMdiSubWindow>& entry) {
                                                return entry == &window;
                                            });
}

void MinimisedWindows::set_selection(const std::vector<QMdiSubWindow*>& windows) {
    std::vector<QPointer<QMdiSubWindow>> wanted;
    for (QMdiSubWindow* window : windows) {
        if (window == nullptr || !entries_.contains(window) || !minimised(*window) ||
            std::find(wanted.begin(), wanted.end(), window) != wanted.end()) {
            continue;
        }
        wanted.emplace_back(window);
    }
    if (wanted == selection_) {
        return;
    }
    const std::size_t before = selection().size();
    const std::vector<QPointer<QMdiSubWindow>> old = std::exchange(selection_, wanted);
    for (const QPointer<QMdiSubWindow>& window : old) {
        if (window != nullptr && std::find(wanted.begin(), wanted.end(), window) == wanted.end()) {
            window->setProperty(selected_property, false);
            window->update();
        }
    }
    for (const QPointer<QMdiSubWindow>& window : wanted) {
        window->setProperty(selected_property, true);
        window->update();
    }
    emit selection_changed();
    if (before < 2 && wanted.size() >= 2) {
        emit several_selected(static_cast<int>(wanted.size()));
    }
}

void MinimisedWindows::clear_selection() { set_selection({}); }

void MinimisedWindows::deselect(const QMdiSubWindow& window) {
    if (std::find(selection_.begin(), selection_.end(), &window) == selection_.end()) {
        return;
    }
    std::vector<QMdiSubWindow*> rest;
    for (const QPointer<QMdiSubWindow>& entry : selection_) {
        if (entry != nullptr && entry != &window) {
            rest.push_back(entry);
        }
    }
    set_selection(rest);
}

std::vector<QMdiSubWindow*> MinimisedWindows::windows_in(const QRect& band) const {
    std::vector<QMdiSubWindow*> windows;
    for (QMdiSubWindow* window : workspace_.subWindowList()) {
        if (window->isVisible() && minimised(*window) && entries_.contains(window) &&
            band.intersects(window->geometry())) {
            windows.push_back(window);
        }
    }
    return windows;
}

void MinimisedWindows::select_all() {
    std::vector<QMdiSubWindow*> windows;
    for (QMdiSubWindow* window : workspace_.subWindowList()) {
        if (window->isVisible() && minimised(*window)) {
            windows.push_back(window);
        }
    }
    set_selection(windows);
}

void MinimisedWindows::start_band(bool add) {
    before_band_ = add ? selection_ : std::vector<QPointer<QMdiSubWindow>>{};
    if (!add) {
        clear_selection();
    }
}

void MinimisedWindows::select_in_band(const QRect& band) {
    std::vector<QMdiSubWindow*> windows;
    for (const QPointer<QMdiSubWindow>& window : before_band_) {
        if (window != nullptr) {
            windows.push_back(window);
        }
    }
    for (QMdiSubWindow* window : windows_in(band)) {
        windows.push_back(window);
    }
    set_selection(windows);
}

void MinimisedWindows::restore_selection(QMdiSubWindow* active) {
    const std::vector<QMdiSubWindow*> chosen = selection();
    const std::vector<QPointer<QMdiSubWindow>> windows(chosen.begin(), chosen.end());
    const QPointer<QMdiSubWindow> last(active);
    // Each leaves the selection as it is restored.
    for (const QPointer<QMdiSubWindow>& window : windows) {
        if (window != nullptr && window != last && window->isMinimized()) {
            window->showNormal();
        }
    }
    if (last != nullptr && last->isMinimized()) {
        last->showNormal();
    }
    if (last != nullptr && last->isVisible()) {
        workspace_.setActiveSubWindow(last);
    }
}

void MinimisedWindows::close_selection() {
    const std::vector<QMdiSubWindow*> windows = selection();
    if (windows.empty()) {
        return;
    }
    if (closer_) {
        closer_(windows);
        return;
    }
    const std::vector<QPointer<QMdiSubWindow>> targets(windows.begin(), windows.end());
    for (const QPointer<QMdiSubWindow>& window : targets) {
        if (window != nullptr) {
            window->close();
        }
    }
}

void MinimisedWindows::set_selection_faces_shown(bool shown) {
    for (QMdiSubWindow* window : selection()) {
        if (face_of(*window) != nullptr) {
            set_face_shown(*window, shown);
        }
    }
}

bool MinimisedWindows::selected_state(const QWidget* window) {
    const auto* sub = qobject_cast<const QMdiSubWindow*>(window);
    return sub != nullptr && minimised(*sub) && sub->property(selected_property).toBool();
}

bool MinimisedWindows::face_shown(const QMdiSubWindow& window) const {
    const auto found = entries_.find(&window);
    return found != entries_.end() ? found->second.face_shown : faces_shown_;
}

void MinimisedWindows::set_face_shown(QMdiSubWindow& window, bool shown) {
    watch(window);
    Entry& entry = entries_[&window];
    entry.chosen = shown;
    entry.face_shown = shown;
    window.setProperty(face_property, shown);
    if (faces_shown_ != shown) {
        faces_shown_ = shown;
        if (store_ != nullptr) {
            store_->setValue(QString::fromLatin1(faces_shown_key), shown);
        }
    }
    update_face_action(window);
    if (entry.settled && minimised(window)) {
        // The bar stays where it is: the button stays under the pointer.
        fit(window);
        place_shown(window);
    }
    // The button's symbol.
    window.update();
}

QAction* MinimisedWindows::face_action(const QMdiSubWindow& window) const {
    const auto found = entries_.find(&window);
    return found != entries_.end() ? found->second.action.data() : nullptr;
}

void MinimisedWindows::take_face_choice(QMdiSubWindow& window, Entry& entry) {
    entry.face_shown = entry.chosen.value_or(faces_shown_);
    window.setProperty(face_property, entry.face_shown);
    update_face_action(window);
}

void MinimisedWindows::update_face_action(QMdiSubWindow& window) {
    const auto found = entries_.find(&window);
    if (found == entries_.end() || found->second.action == nullptr) {
        return;
    }
    QAction* action = found->second.action;
    action->setVisible(minimised(window) && face_of(window) != nullptr);
    action->setChecked(found->second.face_shown);
}

std::optional<bool> MinimisedWindows::face_button_state(const QWidget* window) {
    const auto* sub = qobject_cast<const QMdiSubWindow*>(window);
    if (sub == nullptr || !minimised(*sub) || face_of(*sub) == nullptr) {
        return std::nullopt;
    }
    // Only a window this object looks after: it sets the property.
    const QVariant shown = sub->property(face_property);
    if (!shown.isValid()) {
        return std::nullopt;
    }
    return shown.toBool();
}

bool MinimisedWindows::minimised(const QMdiSubWindow& window) {
    return window.isMinimized() && !window.isShaded();
}

QWidget* MinimisedWindows::face_of(const QMdiSubWindow& window) {
    const QObject* widget_of_window = window.widget();
    const auto* face = qobject_cast<const MinimisedFace*>(widget_of_window);
    QWidget* widget = face != nullptr ? face->minimised_face() : nullptr;
    // Only a child of the window can show below its bar.
    return widget != nullptr && widget->parentWidget() == &window ? widget : nullptr;
}

std::optional<QPoint> MinimisedWindows::place(const QMdiSubWindow& window) const {
    const auto found = entries_.find(&window);
    return found != entries_.end() ? found->second.place : std::nullopt;
}

QPoint MinimisedWindows::shown_place(const QMdiSubWindow& window) const {
    const QPoint wanted = place(window).value_or(window.pos());
    const QSize area = workspace_.viewport()->size();
    return {std::clamp(wanted.x(), 0, std::max(0, area.width() - window.width())),
            std::clamp(wanted.y(), 0, std::max(0, area.height() - window.height()))};
}

void MinimisedWindows::move_to(QMdiSubWindow& window, QPoint point) {
    watch(window);
    const QSize area = workspace_.viewport()->size();
    // Kept inside the viewport as it is now: what lies beyond its edges cannot be reached.
    Entry& entry = entries_[&window];
    entry.place = QPoint(std::clamp(point.x(), 0, std::max(0, area.width() - window.width())),
                         std::clamp(point.y(), 0, std::max(0, area.height() - window.height())));
    place_shown(window);
}

void MinimisedWindows::settle(QMdiSubWindow* window) {
    if (window == nullptr || !minimised(*window)) {
        return;
    }
    const auto found = entries_.find(window);
    if (found == entries_.end()) {
        return;
    }
    fit(*window);
    if (found->second.frame.isValid()) {
        // Where it lay when it was minimised last, wherever the restored window was moved or
        // resized to meanwhile, as an icon keeps its place; where its bar was the first time.
        // Below a minimised window that has taken the place since. A workspace too small for
        // the place shows it moved in (shown_place) but keeps the place, for when it is larger
        // again.
        const QPoint wanted = found->second.place.value_or(found->second.frame.topLeft());
        const QPoint corner = corner_place(*window, wanted);
        const QSize area = workspace_.viewport()->size();
        const QPoint inside(
            std::clamp(wanted.x(), 0, std::max(0, area.width() - window->width())),
            std::clamp(wanted.y(), 0, std::max(0, area.height() - window->height())));
        found->second.place = corner == inside ? wanted : corner;
    } else if (!found->second.place) {
        found->second.place = free_place(*window);
    }
    found->second.settled = true;
    place_shown(*window);
    keep_in_front();
}

void MinimisedWindows::fit(QMdiSubWindow& window) {
    QWidget* face = face_of(window);
    if (face == nullptr || !face_shown(window)) {
        if (face != nullptr) {
            face->hide();
        }
        // The size the workspace gives a minimised window, its bar, whatever else asks for
        // another (a process window asks for the height of its contents).
        if (window.size() != window.minimumSizeHint()) {
            window.resize(window.minimumSizeHint());
        }
        return;
    }
    // As wide as the workspace makes a minimised window, the face below the bar within the
    // frame.
    const QMargins margins = window.contentsMargins();
    const int width = window.minimumSizeHint().width();
    const int inner = std::max(1, width - margins.left() - margins.right());
    const int height = std::max(1, face->hasHeightForWidth() ? face->heightForWidth(inner)
                                                             : face->sizeHint().height());
    face->setGeometry(margins.left(), margins.top(), inner, height);
    face->show();
    face->raise();
    const QSize wanted(width, margins.top() + height + margins.bottom());
    if (window.size() != wanted) {
        window.resize(wanted);
    }
}

void MinimisedWindows::place_shown(QMdiSubWindow& window) {
    const auto found = entries_.find(&window);
    if (found == entries_.end() || !found->second.settled || !minimised(window)) {
        return;
    }
    const QPoint shown = shown_place(window);
    if (window.pos() != shown) {
        window.move(shown);
    }
}

void MinimisedWindows::bring_to_front(QMdiSubWindow& window) {
    take_from_front(window);
    front_.emplace_back(&window);
}

void MinimisedWindows::take_from_front(const QMdiSubWindow& window) {
    std::erase_if(front_, [&window](const QPointer<QMdiSubWindow>& entry) {
        return entry.isNull() || entry == &window;
    });
}

void MinimisedWindows::keep_in_front() {
    if (restacking_) {
        return;
    }
    QWidget* viewport = workspace_.viewport();
    std::erase_if(front_, [viewport](const QPointer<QMdiSubWindow>& entry) {
        return entry.isNull() || entry->parentWidget() != viewport || !minimised(*entry);
    });
    if (front_.empty()) {
        return;
    }
    const auto in_front = [this](const QObject* widget) {
        return std::any_of(
            front_.begin(), front_.end(),
            [widget](const QPointer<QMdiSubWindow>& entry) { return entry.data() == widget; });
    };
    // The viewport's children from the back to the front (Qt keeps them in that order); while
    // they are being deleted, the list holds null for those already gone.
    std::vector<QWidget*> stack;
    for (QObject* child : viewport->children()) {
        if (child != nullptr && child->isWidgetType()) {
            stack.push_back(static_cast<QWidget*>(child));
        }
    }
    // A widget that is no window and lies in front of every window, minimised or not, stays in
    // front of them (the layer of the process icons brought in front); the minimised windows go
    // directly behind the first of those, in their order.
    std::size_t from = 0;
    for (std::size_t i = 0; i < stack.size(); ++i) {
        if (in_front(stack[i]) || qobject_cast<QMdiSubWindow*>(stack[i]) != nullptr) {
            from = i + 1;
        }
    }
    QWidget* over = from < stack.size() ? stack[from] : nullptr;
    std::vector<QWidget*> wanted;
    for (QWidget* widget : stack) {
        if (widget == over) {
            for (const QPointer<QMdiSubWindow>& entry : front_) {
                wanted.push_back(entry.data());
            }
        }
        if (!in_front(widget)) {
            wanted.push_back(widget);
        }
    }
    if (over == nullptr) {
        for (const QPointer<QMdiSubWindow>& entry : front_) {
            wanted.push_back(entry.data());
        }
    }
    if (stack == wanted) {
        return;
    }
    // From the front one back, each below the one placed before it.
    restacking_ = true;
    for (auto it = front_.rbegin(); it != front_.rend(); ++it) {
        if (over != nullptr) {
            (*it)->stackUnder(over);
        } else {
            (*it)->raise();
        }
        over = it->data();
    }
    restacking_ = false;
}

void MinimisedWindows::place_all() {
    for (QMdiSubWindow* window : workspace_.subWindowList()) {
        place_shown(*window);
    }
}

void MinimisedWindows::move_to_corner(QMdiSubWindow& window, QPoint top_left) {
    move_to(window, corner_place(window, top_left));
}

QPoint MinimisedWindows::corner_place(const QMdiSubWindow& window, QPoint top_left) const {
    const QSize area = workspace_.viewport()->size();
    const QSize size = window.size();
    // Inside the viewport, as the window is shown.
    QPoint place(std::clamp(top_left.x(), 0, std::max(0, area.width() - size.width())),
                 std::clamp(top_left.y(), 0, std::max(0, area.height() - size.height())));
    std::vector<QRect> taken;
    for (QMdiSubWindow* other : workspace_.subWindowList()) {
        if (other != &window && other->isVisible() && minimised(*other)) {
            taken.push_back(other->geometry().adjusted(-gap, -gap, gap, gap));
        }
    }
    // Below each window that lies there, as long as there is room.
    for (std::size_t tries = 0; tries <= taken.size(); ++tries) {
        const QRect candidate(place, size);
        const auto covered = std::find_if(taken.begin(), taken.end(), [&](const QRect& rect) {
            return rect.intersects(candidate);
        });
        if (covered == taken.end()) {
            return place;
        }
        place.setY(covered->bottom() + 1);
        if (place.y() + size.height() > area.height()) {
            break;
        }
    }
    // No room below: where there is room for it.
    return free_place(window);
}

QPoint MinimisedWindows::free_place(const QMdiSubWindow& window) const {
    const QSize area = workspace_.viewport()->size();
    const QSize size = window.size();
    std::vector<QRect> taken;
    for (QMdiSubWindow* other : workspace_.subWindowList()) {
        if (other != &window && other->isVisible() && minimised(*other)) {
            taken.push_back(other->geometry().adjusted(-gap, -gap, gap, gap));
        }
    }
    // Along the bottom edge from the right, then in rows above the windows there.
    std::vector<int> xs{area.width() - size.width()};
    std::vector<int> ys{area.height() - size.height()};
    for (const QRect& rect : taken) {
        xs.push_back(rect.left() - size.width());
        ys.push_back(rect.top() - size.height());
    }
    std::sort(xs.begin(), xs.end(), std::greater<>());
    std::sort(ys.begin(), ys.end(), std::greater<>());
    for (const int y : ys) {
        for (const int x : xs) {
            const QRect candidate(QPoint(x, y), size);
            if (x >= 0 && y >= 0 &&
                std::none_of(taken.begin(), taken.end(),
                             [&](const QRect& rect) { return rect.intersects(candidate); })) {
                return candidate.topLeft();
            }
        }
    }
    // No free place: the bottom right corner, over the others.
    return {std::max(0, area.width() - size.width()), std::max(0, area.height() - size.height())};
}

QStyle::SubControl MinimisedWindows::bar_part_at(const QMdiSubWindow& window, QPoint point) {
    const int bar = window.contentsMargins().top();
    if (point.y() < 0 || point.y() >= bar) {
        return QStyle::SC_None;
    }
    // The options of the bar as the window gives them to the style.
    QStyleOptionTitleBar option;
    option.initFrom(&window);
    option.subControls = QStyle::SC_All;
    option.titleBarFlags = window.windowFlags();
    option.titleBarState = static_cast<int>(window.windowState());
    option.text = window.windowTitle();
    option.rect = QRect(0, 0, window.width(), bar);
    return window.style()->hitTestComplexControl(QStyle::CC_TitleBar, &option, point, &window);
}

bool MinimisedWindows::on_button(const QMdiSubWindow& window, QPoint point) {
    const QStyle::SubControl control = bar_part_at(window, point);
    return control != QStyle::SC_None && control != QStyle::SC_TitleBarLabel;
}

bool MinimisedWindows::select_on_press(QMdiSubWindow& window, Qt::KeyboardModifiers modifiers) {
    std::vector<QMdiSubWindow*> chosen = selection();
    const bool control = (modifiers & Qt::ControlModifier) != 0;
    const bool shift = (modifiers & Qt::ShiftModifier) != 0;
    if (control && selected(window)) {
        std::erase(chosen, &window);
        set_selection(chosen);
        return true;
    }
    if (control || shift) {
        chosen.push_back(&window);
        set_selection(chosen);
        return true;
    }
    if (!selected(window)) {
        set_selection({&window});
        return true;
    }
    // One of the selected windows: the release decides, once it is known whether it drags.
    return false;
}

void MinimisedWindows::move_dragged_with(const QMdiSubWindow& window) {
    const std::optional<QPoint> now = place(window);
    if (!now) {
        return;
    }
    // By the distance the dragged one moved, as far as it could; each kept inside the viewport.
    const QPoint by = *now - press_position_;
    for (const auto& [other, from] : dragged_with_) {
        if (other != nullptr && minimised(*other)) {
            move_to(*other, from + by);
        }
    }
}

bool MinimisedWindows::selection_key(QMdiSubWindow& window, const QKeyEvent& key) {
    switch (key.key()) {
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        close_selection();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        restore_selection(&window);
        return true;
    case Qt::Key_Escape:
        clear_selection();
        return true;
    default:
        return false;
    }
}

bool MinimisedWindows::mouse_event(QMdiSubWindow& window, QEvent* event) {
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton) {
            return false;
        }
        // The window shows the button pressed while it stays pressed.
        if (bar_part_at(window, mouse->position().toPoint()) == face_button) {
            face_button_pressed_ = &window;
            return false;
        }
        if (on_button(window, mouse->position().toPoint())) {
            // A window that was not the active one takes this click for making it active
            // only, though the pointer is on one of its buttons: the click is the button's all
            // the same, which the release sees to.
            button_pressed_ = &window;
            button_ = bar_part_at(window, mouse->position().toPoint());
            return false;
        }
        pressed_ = &window;
        press_global_ = mouse->globalPosition().toPoint();
        press_position_ = window.pos();
        dragging_ = false;
        press_changed_selection_ = select_on_press(window, mouse->modifiers());
        // A selected window drags the others selected with it.
        dragged_with_.clear();
        if (selected(window)) {
            for (QMdiSubWindow* other : selection()) {
                if (other != &window) {
                    dragged_with_.emplace_back(other, other->pos());
                }
            }
        }
        // The workspace makes the window the active one, as for a click on any window.
        return false;
    }
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (pressed_ != &window || (mouse->buttons() & Qt::LeftButton) == 0) {
            return false;
        }
        const QPoint moved = mouse->globalPosition().toPoint() - press_global_;
        if (!dragging_ && moved.manhattanLength() < QApplication::startDragDistance()) {
            return true;
        }
        dragging_ = true;
        QPoint wanted = press_position_ + moved;
        if (WindowSnap::snaps(mouse->modifiers())) {
            // To the minimised windows that stay where they are.
            std::vector<QRect> others;
            for (const QMdiSubWindow* other : workspace_.subWindowList()) {
                const bool dragged =
                    std::any_of(dragged_with_.begin(), dragged_with_.end(),
                                [other](const auto& entry) { return entry.first == other; });
                if (other != &window && other->isVisible() && minimised(*other) && !dragged) {
                    others.push_back(other->geometry());
                }
            }
            wanted = WindowSnap::snap_move(QRect(wanted, window.size()), others,
                                           WindowSnap::area_of(window))
                         .topLeft();
        }
        move_to(window, wanted);
        move_dragged_with(window);
        return true;
    }
    case QEvent::MouseButtonRelease: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton && face_button_pressed_ == &window) {
            // A click: pressed and released on the button. The window does nothing with it.
            face_button_pressed_ = nullptr;
            if (bar_part_at(window, mouse->position().toPoint()) == face_button) {
                set_face_shown(window, !face_shown(window));
            }
            return false;
        }
        if (mouse->button() == Qt::LeftButton && button_pressed_ == &window) {
            button_pressed_ = nullptr;
            if (bar_part_at(window, mouse->position().toPoint()) != button_) {
                return false;
            }
            // After the window has had the release: only what it has not done itself.
            const QPointer<QMdiSubWindow> target(&window);
            const QStyle::SubControl button = button_;
            QMetaObject::invokeMethod(
                this,
                [target, button] {
                    // A window that asks before it closes is closing while it asks.
                    if (target == nullptr || !target->isMinimized() || !target->isVisible() ||
                        QApplication::activeModalWidget() != nullptr) {
                        return;
                    }
                    if (button == QStyle::SC_TitleBarNormalButton) {
                        target->showNormal();
                    } else if (button == QStyle::SC_TitleBarMaxButton) {
                        target->showMaximized();
                    } else if (button == QStyle::SC_TitleBarCloseButton) {
                        target->close();
                    }
                },
                Qt::QueuedConnection);
            return false;
        }
        if (mouse->button() != Qt::LeftButton || pressed_ != &window) {
            return false;
        }
        const bool dragged = dragging_;
        pressed_ = nullptr;
        dragging_ = false;
        dragged_with_.clear();
        // A click on one of several selected windows selects it alone.
        if (!dragged && !press_changed_selection_ && selected(window) && selection().size() > 1) {
            set_selection({&window});
        }
        return dragged;
    }
    case QEvent::MouseButtonDblClick: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        // The second click of a double click on a button is no click of its own, as for the
        // buttons of the window.
        face_button_pressed_ = nullptr;
        if (mouse->button() == Qt::LeftButton &&
            bar_part_at(window, mouse->position().toPoint()) == face_button) {
            // The window does not know the button and would restore itself.
            return true;
        }
        if (mouse->button() != Qt::LeftButton || on_button(window, mouse->position().toPoint())) {
            return false;
        }
        pressed_ = nullptr;
        dragging_ = false;
        dragged_with_.clear();
        window.showNormal();
        return true;
    }
    case QEvent::KeyPress: {
        // The menu key, or Shift+F10, on the active window: its menu, below the bar's left end.
        const auto* key = static_cast<QKeyEvent*>(event);
        if (selected(window) && selection_key_of(*key)) {
            return selection_key(window, *key);
        }
        QMenu* menu = window.systemMenu();
        const bool menu_key = key->key() == Qt::Key_Menu ||
                              (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier);
        if (menu == nullptr || !menu_key) {
            return false;
        }
        menu->popup(window.mapToGlobal(QPoint(0, window.contentsMargins().top())));
        return true;
    }
    case QEvent::ShortcutOverride:
        // The keys of the selection act on it, not as shortcuts of the main window.
        if (selected(window) && selection_key_of(*static_cast<QKeyEvent*>(event))) {
            event->accept();
            return true;
        }
        return false;
    case QEvent::ContextMenu: {
        const auto* menu_event = static_cast<QContextMenuEvent*>(event);
        QMenu* menu = window.systemMenu();
        if (menu == nullptr) {
            return false;
        }
        if (menu_event->reason() == QContextMenuEvent::Keyboard) {
            menu->popup(window.mapToGlobal(QPoint(0, window.contentsMargins().top())));
            return true;
        }
        // Over the bar the workspace opens the window's menu itself.
        if (menu_event->pos().y() < window.contentsMargins().top()) {
            return false;
        }
        menu->popup(menu_event->globalPos());
        return true;
    }
    case QEvent::ToolTip: {
        const auto* help = static_cast<QHelpEvent*>(event);
        if (bar_part_at(window, help->pos()) == face_button) {
            QToolTip::showText(help->globalPos(),
                               face_shown(window)
                                   ? tr("Hide the picture: the minimised window keeps its bar "
                                        "alone.")
                                   : tr("Show the picture of the image below the bar."),
                               &window);
            return true;
        }
        if (on_button(window, help->pos())) {
            return false;
        }
        // The title as the bar shows it, whole.
        QString title = window.windowTitle();
        title.replace(QStringLiteral("[*]"),
                      window.isWindowModified() ? QStringLiteral("*") : QString());
        QToolTip::showText(help->globalPos(),
                           tr("%1\nDouble-click to restore it; drag it to move it; Ctrl+click "
                              "selects several.")
                               .arg(title),
                           &window);
        return true;
    }
    default:
        return false;
    }
}

bool MinimisedWindows::eventFilter(QObject* watched, QEvent* event) {
    if (watched == workspace_.viewport()) {
        switch (event->type()) {
        case QEvent::ChildAdded:
        case QEvent::ChildPolished:
            // A window being made is a QMdiSubWindow only once it is polished.
            if (auto* window =
                    qobject_cast<QMdiSubWindow*>(static_cast<QChildEvent*>(event)->child())) {
                watch(*window);
            }
            break;
        case QEvent::Resize:
            place_all();
            break;
        default:
            break;
        }
        return false;
    }
    auto* window = qobject_cast<QMdiSubWindow*>(watched);
    const auto found = window != nullptr ? entries_.find(window) : entries_.end();
    if (found == entries_.end()) {
        return false;
    }
    Entry& entry = found->second;
    switch (event->type()) {
    case QEvent::WindowStateChange: {
        // Becoming active or inactive changes the state too, and nothing else.
        const Qt::WindowStates before =
            static_cast<QWindowStateChangeEvent*>(event)->oldState() & ~Qt::WindowActive;
        if (before == (window->windowState() & ~Qt::WindowActive) && !window->isShaded()) {
            return false;
        }
        // The workspace is still changing the window: it is fitted and placed when it is done.
        entry.settled = false;
        if (pressed_ == window) {
            pressed_ = nullptr;
            dragging_ = false;
            dragged_with_.clear();
        }
        // Restored, maximised or shaded, it leaves the selection.
        if (!minimised(*window)) {
            deselect(*window);
        }
        face_button_pressed_ = nullptr;
        button_pressed_ = nullptr;
        if (minimised(*window)) {
            bring_to_front(*window);
        } else {
            take_from_front(*window);
        }
        keep_in_front();
        if (minimised(*window)) {
            take_face_choice(*window, entry);
            QMetaObject::invokeMethod(
                this, [this, target = QPointer<QMdiSubWindow>(window)] { settle(target); },
                Qt::QueuedConnection);
        } else {
            if (QWidget* face = face_of(*window)) {
                face->hide();
            }
            update_face_action(*window);
        }
        return false;
    }
    case QEvent::Move:
        if (!minimised(*window)) {
            if (window->isVisible() && !window->property(no_frame_property).toBool()) {
                entry.frame = window->geometry();
            }
            return false;
        }
        // The workspace arranges minimised windows in its own way; this one stays in place.
        place_shown(*window);
        return false;
    case QEvent::Hide:
        // Closed, or taken from the workspace: it leaves the selection. (The windows of a main
        // window that is minimised are hidden by the system and stay selected.)
        if (!event->spontaneous()) {
            deselect(*window);
        }
        return false;
    case QEvent::ZOrderChange:
    case QEvent::Show:
        // A window raised, lowered, made active or newly shown: the minimised ones stay in front.
        keep_in_front();
        return false;
    case QEvent::Resize:
        if (!minimised(*window) && window->isVisible() &&
            !window->property(no_frame_property).toBool()) {
            entry.frame = window->geometry();
        }
        [[fallthrough]];
    case QEvent::LayoutRequest:
        // Only the bar, or the bar and the face, which may want another height.
        if (entry.settled && minimised(*window)) {
            fit(*window);
            place_shown(*window);
        }
        return false;
    default:
        break;
    }
    if (minimised(*window)) {
        return mouse_event(*window, event);
    }
    return false;
}

} // namespace starbench::app
