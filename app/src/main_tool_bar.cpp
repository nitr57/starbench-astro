// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_tool_bar.h"

#include "icons.h"
#include "panel_dock.h"

#include <QAction>
#include <QActionEvent>
#include <QActionGroup>
#include <QMainWindow>
#include <QMenu>
#include <QSettings>
#include <QToolBar>
#include <QToolButton>
#include <QWidgetAction>

#include <utility>

namespace starbench::app {

namespace {

/// A button of an action with a symbol of its own.
class LabelledButton : public QToolButton {
  public:
    LabelledButton(QAction& action, Icon icon, const QString& name, QWidget* parent)
        : QToolButton(parent), icon_(line_icon(icon)) {
        setObjectName(name);
        // As the tool bar makes the buttons of its own actions.
        setAutoRaise(true);
        setFocusPolicy(Qt::NoFocus);
        setDefaultAction(&action);
        setIcon(icon_);
    }

  protected:
    void actionEvent(QActionEvent* event) override {
        QToolButton::actionEvent(event);
        // The button takes the action's symbol again whenever the action changes.
        if (event->type() == QEvent::ActionChanged && event->action() == defaultAction()) {
            setIcon(icon_);
        }
    }

  private:
    QIcon icon_;
};

} // namespace

const char* const MainToolBar::key = "main_window/labelled_buttons";

void MainToolBar::store_choice(QSettings& store, bool labelled) {
    store.setValue(QString::fromLatin1(key), labelled);
}

MainToolBar::MainToolBar(QMainWindow& window, PanelArrangement& arrangement, QToolBar& options,
                         const Commands& commands, QSettings& store)
    : QObject(&window), window_(window), arrangement_(arrangement), options_(options),
      bar_(*arrangement.tool_bars().front()), before_(commands.before), store_(store),
      title_(bar_.windowTitle()) {
    const struct {
        QAction* action;
        Icon icon;
        const char* name;
    } entries[] = {{commands.open, Icon::folder, "main_bar_open"},
                   {commands.save, Icon::on_disk, "main_bar_save"},
                   {commands.overlay, Icon::selection_on, "main_bar_overlay"}};
    for (const auto& entry : entries) {
        // Without a parent until it is in the bar; its widget action owns it.
        auto* button =
            new LabelledButton(*entry.action, entry.icon, QString::fromLatin1(entry.name), nullptr);
        button->setIconSize(bar_.iconSize());
        auto* action = new QWidgetAction(this);
        action->setDefaultWidget(button);
        buttons_.push_back(button);
        actions_.push_back(action);
    }
    // A choice of a group is not taken back by a second click: the arrow of its button offers
    // the others.
    if (QActionGroup* group = commands.overlay->actionGroup()) {
        QToolButton& overlay = *buttons_.back();
        auto* choices = new QMenu(&overlay);
        choices->addActions(group->actions());
        overlay.setMenu(choices);
        overlay.setPopupMode(QToolButton::MenuButtonPopup);
    }
    connect(&bar_, &QToolBar::orientationChanged, this, &MainToolBar::show_orientation);
    connect(&arrangement_, &PanelArrangement::tool_bars_placed, this, [this](QToolBar* moved) {
        if (moved == nullptr || moved == &bar_) {
            keep_row(moved == nullptr);
        }
    });

    switch_ = new QAction(tr("Labelled B&uttons"), this);
    switch_->setObjectName(QStringLiteral("labelled_buttons"));
    switch_->setCheckable(true);
    switch_->setStatusTip(tr("Puts Open, Save As and Show Selection Only with their names into "
                             "the first tool bar, around Undo and Redo, in a row of its own."));
    const bool labelled = store_.value(QString::fromLatin1(key), true).toBool();
    switch_->setChecked(labelled);
    set_labelled(labelled);
    connect(switch_, &QAction::toggled, this, [this](bool on) {
        set_labelled(on);
        store_choice(store_, on);
    });
}

bool MainToolBar::labelled() const { return bar_.actions().contains(actions_.front()); }

void MainToolBar::set_labelled(bool labelled) {
    if (labelled == this->labelled()) {
        return;
    }
    if (labelled) {
        // The row first, so that the bar is never laid out too narrow for its buttons.
        if (at_top()) {
            own_row(!window_.isVisible());
        }
        bar_.insertAction(before_, actions_[0]);
        bar_.insertAction(before_, actions_[1]);
        bar_.addAction(actions_[2]);
        bar_.setWindowTitle(tr("Main Tool Bar"));
        show_orientation(bar_.orientation());
        return;
    }
    // Back at the front of the row of the other bars, and the buttons taken out rather than
    // hidden, so that the bar is as it was without them.
    if (at_top()) {
        window_.insertToolBar(first_other(!window_.isVisible()), &bar_);
    }
    for (QWidgetAction* action : actions_) {
        bar_.removeAction(action);
    }
    bar_.setWindowTitle(title_);
}

bool MainToolBar::at_top() const {
    return window_.toolBarArea(&bar_) == Qt::TopToolBarArea && !bar_.isFloating();
}

QToolBar* MainToolBar::first_other(bool default_order) const {
    // The options stay at the top, after the bars there.
    std::vector<QToolBar*> others;
    for (QToolBar* other : arrangement_.tool_bars()) {
        if (other != &bar_ && window_.toolBarArea(other) == Qt::TopToolBarArea &&
            !other->isFloating()) {
            others.push_back(other);
        }
    }
    others.push_back(&options_);
    if (default_order) {
        return others.front();
    }
    // As they lie: the first row, from the left. Hidden bars keep a place, but no geometry.
    QToolBar* first = nullptr;
    for (QToolBar* other : others) {
        if (other->isVisible() && (first == nullptr || std::pair(other->y(), other->x()) <
                                                           std::pair(first->y(), first->x()))) {
            first = other;
        }
    }
    return first != nullptr ? first : others.front();
}

void MainToolBar::keep_row(bool default_order) {
    // The bar is too wide for the row of the tools and their options at 1366 pixels: at the top
    // it has a row of its own, above the others.
    if (labelled() && at_top()) {
        own_row(default_order);
    }
}

void MainToolBar::own_row(bool default_order) {
    QToolBar* next = first_other(default_order);
    window_.insertToolBar(next, &bar_);
    window_.insertToolBarBreak(next);
    window_.insertToolBarBreak(&bar_);
}

void MainToolBar::show_orientation(Qt::Orientation orientation) {
    // As large as the buttons of the tools; along the window wider by the name.
    const QWidget* tool = bar_.widgetForAction(before_);
    const int size = tool != nullptr ? tool->minimumHeight() : bar_.iconSize().height();
    const bool upright = orientation == Qt::Vertical;
    for (QToolButton* button : buttons_) {
        button->setToolButtonStyle(upright ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        button->setFixedHeight(size);
        if (upright && button->menu() == nullptr) {
            button->setFixedWidth(size);
        } else {
            button->setMinimumWidth(size);
            button->setMaximumWidth(QWIDGETSIZE_MAX);
        }
    }
}

} // namespace starbench::app
