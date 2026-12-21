// SPDX-License-Identifier: GPL-3.0-or-later

#include "render_cache_budget.h"

#include "image_session.h"

#include <algorithm>
#include <utility>

namespace starbench::app {

RenderCacheBudget::RenderCacheBudget(std::size_t budget, QObject* parent)
    : QObject(parent), budget_(budget) {}

void RenderCacheBudget::set_budget(std::size_t bytes) {
    budget_ = bytes;
    rebalance();
}

void RenderCacheBudget::add(ImageSession& session) {
    ImageSession* const image = &session;
    add(Member{.owner = image,
               .memory = [image] { return image->render_cache_memory(); },
               .set_limit = [image](std::size_t bytes) { image->set_render_cache_limit(bytes); }});
    connect(image, &ImageSession::history_changed, this, &RenderCacheBudget::rebalance);
    connect(image, &ImageSession::render_cache_grown, this, &RenderCacheBudget::rebalance);
}

void RenderCacheBudget::add(Member member) {
    QObject* const owner = member.owner;
    remove(owner);
    members_.insert(members_.begin(), Entry{std::move(member), QPointer<QObject>(owner)});
    connect(owner, &QObject::destroyed, this, [this, owner] {
        remove(owner);
        rebalance();
    });
    rebalance();
}

void RenderCacheBudget::use(const QObject* owner) {
    const auto found = std::find_if(members_.begin(), members_.end(), [owner](const Entry& entry) {
        return entry.member.owner == owner;
    });
    if (found != members_.end() && found != members_.begin()) {
        std::rotate(members_.begin(), found, found + 1);
    }
    rebalance();
}

void RenderCacheBudget::remove(const QObject* owner) {
    std::erase_if(members_, [owner](const Entry& entry) { return entry.member.owner == owner; });
}

void RenderCacheBudget::rebalance() {
    std::size_t left = budget_;
    for (const Entry& entry : members_) {
        if (entry.guard.isNull()) {
            continue;
        }
        entry.member.set_limit(left);
        left -= std::min(left, entry.member.memory());
    }
}

std::size_t RenderCacheBudget::memory() const {
    std::size_t bytes = 0;
    for (const Entry& entry : members_) {
        if (!entry.guard.isNull()) {
            bytes += entry.member.memory();
        }
    }
    return bytes;
}

std::vector<const QObject*> RenderCacheBudget::order() const {
    std::vector<const QObject*> owners;
    for (const Entry& entry : members_) {
        if (!entry.guard.isNull()) {
            owners.push_back(entry.member.owner);
        }
    }
    return owners;
}

} // namespace starbench::app
