// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_comparison.h"

#include "image_drops.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "status_line.h"

#include <QAction>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>

#include <algorithm>
#include <cmath>

namespace starbench::app {

namespace {

/// How long what a change of the comparison did stays in the status line, in ms.
constexpr int message_time = 8000;

QString quoted(const QString& name) { return QStringLiteral("'%1'").arg(name); }

/// The image point at the centre of the window's view.
QPointF centre_of(const ImageWindow& window) {
    const ImageView& view = window.view();
    return view.image_point_at(QPointF(view.width() / 2.0, view.height() / 2.0));
}

/// Whether two numbers are the same but for rounding.
bool same(double a, double b) { return std::abs(a - b) <= 1e-9 * std::max(1.0, std::abs(a)); }

} // namespace

ImageComparison::ImageComparison(MainWindow& window)
    : QObject(&window), window_(window), menu_(std::make_unique<QMenu>()) {
    menu_->setTitle(tr("&Compare Images"));
    menu_->setObjectName(QStringLiteral("compare_images"));
    menu_->setToolTipsVisible(true);
    menu_->menuAction()->setObjectName(QStringLiteral("compare_images_action"));
    menu_->menuAction()->setStatusTip(
        tr("Chooses open images that keep one zoom and position: zooming or panning one shows "
           "the others alike. Next Image and Previous Image then go through these images only, "
           "to blink between them; their windows can also lie side by side."));
    connect(menu_.get(), &QMenu::aboutToShow, this, &ImageComparison::fill_menu);
    menu_->installEventFilter(this);
    update_actions();
}

bool ImageComparison::eventFilter(QObject* watched, QEvent* event) {
    if (watched != menu_.get()) {
        return QObject::eventFilter(watched, event);
    }
    QAction* action = nullptr;
    if (event->type() == QEvent::MouseButtonRelease) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            action = menu_->actionAt(mouse->position().toPoint());
        }
    } else if (event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space) {
            action = menu_->activeAction();
        }
    }
    // A switch of an image is taken without closing the menu; the other entries close it.
    if (action == nullptr || !action->isCheckable() || !action->isEnabled()) {
        return QObject::eventFilter(watched, event);
    }
    action->toggle();
    return true;
}

void ImageComparison::refresh_menu() {
    if (auto* stop = menu_->findChild<QAction*>(QStringLiteral("stop_comparing"))) {
        stop->setEnabled(!members_.empty());
    }
}

ImageComparison::~ImageComparison() {
    for (const Member& member : members_) {
        disconnect(member.connection);
    }
}

bool ImageComparison::compared(const ImageWindow& window) const {
    return std::any_of(members_.begin(), members_.end(),
                       [&](const Member& member) { return member.window == &window; });
}

ImageComparison::Member* ImageComparison::member_of(const ImageWindow& window) {
    const auto found = std::find_if(members_.begin(), members_.end(),
                                    [&](const Member& member) { return member.window == &window; });
    return found != members_.end() ? &*found : nullptr;
}

void ImageComparison::purge() {
    // A partition, which keeps the members that are gone whole for the disconnect below.
    const auto gone =
        std::stable_partition(members_.begin(), members_.end(),
                              [](const Member& member) { return member.window != nullptr; });
    if (gone == members_.end()) {
        return;
    }
    for (auto it = gone; it != members_.end(); ++it) {
        disconnect(it->connection);
    }
    members_.erase(gone, members_.end());
    update_actions();
    emit changed();
}

std::vector<ImageWindow*> ImageComparison::windows() const {
    std::vector<ImageWindow*> windows;
    for (ImageWindow* window : window_.image_windows()) {
        if (compared(*window)) {
            windows.push_back(window);
        }
    }
    return windows;
}

void ImageComparison::note(Member& member) {
    member.scale = member.window->view().scale();
    member.centre = centre_of(*member.window);
}

void ImageComparison::set_compared(ImageWindow& window, bool on) {
    purge();
    if (on == compared(window)) {
        return;
    }
    if (!on) {
        Member* member = member_of(window);
        disconnect(member->connection);
        members_.erase(members_.begin() + (member - members_.data()));
        window.set_compared(false);
        window_.status_line().showMessage(
            tr("%1 is no longer compared.").arg(quoted(window.session().name())), message_time);
        update_actions();
        emit changed();
        return;
    }
    // The image takes the view of the active image if that is compared, else of the first one.
    ImageWindow* source = nullptr;
    if (ImageWindow* active = window_.active_image_window();
        active != nullptr && active != &window && compared(*active)) {
        source = active;
    } else {
        const std::vector<ImageWindow*> others = windows();
        source = others.empty() ? nullptr : others.front();
    }
    if (source != nullptr) {
        following_ = true;
        match_view(window, *source);
        following_ = false;
    }
    Member member;
    member.window = &window;
    const QPointer<ImageWindow> guarded(&window);
    member.connection = connect(&window.view(), &ImageView::view_changed, this, [this, guarded] {
        if (guarded != nullptr) {
            follow(*guarded);
        }
    });
    members_.push_back(member);
    note(members_.back());
    window.set_compared(true);
    connect(&window, &QObject::destroyed, this, &ImageComparison::purge, Qt::UniqueConnection);
    const auto count = static_cast<int>(members_.size());
    window_.status_line().showMessage(
        count < 2 ? tr("%1 is compared. Choose another image to compare it with.")
                        .arg(quoted(window.session().name()))
                  : tr("%1 is compared with %n other image(s): they keep one zoom and position.",
                       nullptr, count - 1)
                        .arg(quoted(window.session().name())),
        message_time);
    update_actions();
    emit changed();
}

void ImageComparison::clear() {
    purge();
    if (members_.empty()) {
        return;
    }
    std::vector<Member> members;
    members.swap(members_);
    for (Member& member : members) {
        disconnect(member.connection);
        member.window->set_compared(false);
    }
    window_.status_line().showMessage(tr("No image is compared any more."), message_time);
    update_actions();
    emit changed();
}

void ImageComparison::follow(ImageWindow& source) {
    if (following_) {
        return;
    }
    Member* changed_member = member_of(source);
    if (changed_member == nullptr) {
        return;
    }
    // Only a change of the zoom or the centre moves the others.
    const QPointF centre = centre_of(source);
    if (same(changed_member->scale, source.view().scale()) &&
        same(changed_member->centre.x(), centre.x()) &&
        same(changed_member->centre.y(), centre.y())) {
        return;
    }
    note(*changed_member);
    following_ = true;
    for (Member& member : members_) {
        if (member.window == nullptr || member.window == &source) {
            continue;
        }
        match_view(*member.window, source);
        note(member);
    }
    following_ = false;
}

void ImageComparison::fill_menu() {
    purge();
    menu_->clear();
    // What a switch does, said in its tool tip.
    const auto tip = [](const QString& name, bool on) {
        return on ? tr("Takes %1 out of the comparison.").arg(quoted(name))
                  : tr("Compares %1 with the other images chosen here.").arg(quoted(name));
    };
    for (ImageWindow* image : window_.image_windows()) {
        const QString name = image->session().name();
        // A '&' in a name would mark a shortcut letter.
        QAction* entry =
            menu_->addAction(QString(name).replace(QLatin1Char('&'), QStringLiteral("&&")));
        entry->setCheckable(true);
        entry->setChecked(compared(*image));
        entry->setToolTip(tip(name, entry->isChecked()));
        const QPointer<ImageWindow> target(image);
        connect(entry, &QAction::toggled, this, [this, entry, target, name, tip](bool on) {
            if (target != nullptr) {
                set_compared(*target, on);
            }
            // The menu stays open (eventFilter): its words follow.
            entry->setToolTip(tip(name, on));
            refresh_menu();
        });
    }
    menu_->addSeparator();
    QAction* all = menu_->addAction(tr("Compare &All"), this, [this] {
        for (ImageWindow* image : window_.image_windows()) {
            set_compared(*image, true);
        }
    });
    all->setObjectName(QStringLiteral("compare_all_images"));
    all->setEnabled(window_.image_windows().size() > 1);
    QAction* stop = menu_->addAction(tr("&Stop Comparing"), this, &ImageComparison::clear);
    stop->setObjectName(QStringLiteral("stop_comparing"));
    stop->setEnabled(!members_.empty());
}

void ImageComparison::update_actions() {
    const bool possible = window_.image_windows().size() > 1 || !members_.empty();
    QAction* entry = menu_->menuAction();
    entry->setEnabled(possible);
    entry->setToolTip(possible ? entry->statusTip()
                               : tr("Open at least two images to compare them."));
}

} // namespace starbench::app
