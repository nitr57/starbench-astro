// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_review_link.h"

#include "form_layout.h"
#include "style.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QSet>

#include <utility>

namespace starbench::app {

FrameReviews& FrameReviews::instance() {
    static FrameReviews relay;
    return relay;
}

bool FrameReviews::request(const FrameReviewRequest& request) const {
    if (!handler_) {
        return false;
    }
    handler_(request);
    return true;
}

FrameReviewButtons::FrameReviewButtons(Hooks hooks, QWidget* parent)
    : QWidget(parent), hooks_(std::move(hooks)) {
    setObjectName(QStringLiteral("frame_review_buttons"));
    review_button_ = new QPushButton(tr("Review..."), this);
    review_button_->setObjectName(QStringLiteral("review_frames"));
    review_button_->setToolTip(
        tr("Opens Frame Review on the frames of the list, to look through them quickly at one "
           "zoom and stretch and mark the ones to leave out."));
    undo_button_ = new QPushButton(tr("Undo Review"), this);
    undo_button_->setObjectName(QStringLiteral("undo_review"));
    set_button_look(*undo_button_, ButtonLook::quiet);
    undo_button_->setToolTip(
        hooks_.by_hand
            ? tr("Gives the stack back the lights it had left out by hand before Frame Review's "
                 "Leave Out.")
        : hooks_.unticks ? tr("Ticks again the frames that Frame Review left out of the list.")
                         : tr("Puts back the frames that Frame Review removed from the list."));
    // Hidden while there is nothing to undo, it keeps its room, so that nothing moves.
    QSizePolicy policy = undo_button_->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    undo_button_->setSizePolicy(policy);
    undo_button_->hide();
    auto* row = new QHBoxLayout(this);
    form_layout::set_row(*row);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(review_button_);
    row->addWidget(undo_button_);
    connect(review_button_, &QPushButton::clicked, this, [this] { review(); });
    connect(undo_button_, &QPushButton::clicked, this, [this] { undo(); });
    list_changed();
}

bool FrameReviewButtons::review(bool unasked) {
    const QStringList files = hooks_.frames();
    if (files.isEmpty()) {
        return false;
    }
    FrameReviewRequest request;
    request.files = files;
    request.list = this;
    request.unasked = unasked;
    if (hooks_.prepare) {
        hooks_.prepare(request);
    }
    return FrameReviews::instance().request(request);
}

int FrameReviewButtons::take_marks(const QStringList& rejected) {
    const QStringList frames = hooks_.frames();
    const QSet<QString> in_list(frames.begin(), frames.end());
    QStringList leaving;
    for (const QString& path : rejected) {
        if (in_list.contains(path)) {
            leaving << path;
        }
    }
    if (leaving.isEmpty() && !hooks_.by_hand) {
        hooks_.message(tr("Frame Review rejected none of the frames of this list."));
        return 0;
    }
    std::function<void()> restore = hooks_.keep();
    const int changed = hooks_.leave_out(leaving);
    if (changed == 0) {
        if (!hooks_.by_hand) {
            hooks_.message(tr("The frames rejected in Frame Review are left out already."));
        }
        return 0;
    }
    if (hooks_.by_hand) {
        // The list said what it did.
        restore_ = std::move(restore);
        left_out_ = changed;
        after_ = hooks_.state();
        undo_button_->show();
        return changed;
    }
    restore_ = std::move(restore);
    left_out_ = changed;
    after_ = hooks_.state();
    undo_button_->show();
    hooks_.message(hooks_.unticks
                       ? tr("Unticked %n frame(s) rejected in Frame Review; Undo Review ticks "
                            "them again.",
                            nullptr, changed)
                       : tr("Removed %n frame(s) rejected in Frame Review from the list; Undo "
                            "Review puts them back.",
                            nullptr, changed));
    return changed;
}

bool FrameReviewButtons::undo() {
    if (!restore_ || hooks_.state() != after_) {
        return false;
    }
    const std::function<void()> restore = std::move(restore_);
    restore_ = nullptr;
    undo_button_->hide();
    restore();
    hooks_.message(
        hooks_.by_hand
            ? tr("The stack has the lights left out by hand back as they were before Frame "
                 "Review's Leave Out.")
        : hooks_.unticks
            ? tr("Ticked again the %n frame(s) Frame Review had left out.", nullptr, left_out_)
            : tr("Put back the %n frame(s) Frame Review had removed.", nullptr, left_out_));
    return true;
}

void FrameReviewButtons::list_changed() {
    const bool any = !hooks_.frames().isEmpty();
    review_button_->setEnabled(any);
    review_button_->setStatusTip(any ? QString() : tr("Add frames to review them."));
    if (restore_ && hooks_.state() != after_) {
        restore_ = nullptr;
        undo_button_->hide();
    }
}

} // namespace starbench::app
