// SPDX-License-Identifier: GPL-3.0-or-later

// One memory budget for the render caches of all open images (Document::render keeps the
// composite up to each layer; Document::set_render_cache_limit). Each image gets a limit from
// the budget, so that many open images cannot add up past it.
//
// Division: the images are ordered by use, the image used last first (the active image, or a
// newly opened one). The first may hold the whole budget; each following one may hold what the
// ones before it leave, and is trimmed to that at once. While all images fit, nothing is
// trimmed, so switching between images that fit together computes nothing again. When they do
// not, the images used longest ago give way first, and the active one keeps what it is working
// with. The limits are applied again whenever an image has rendered (its history changed) or
// taken the composites of a preview, the active image changes, an image closes, or the budget
// changes. An image whose render is still
// running keeps the limit it had when the render started; the active image may then exceed its
// share by what that render adds until it has finished, after which the others are trimmed.

#pragma once

#include <QObject>
#include <QPointer>

#include <cstddef>
#include <functional>
#include <vector>

namespace starbench::app {

class ImageSession;

class RenderCacheBudget : public QObject {
    Q_OBJECT

  public:
    /// What the budget reads and sets of an open image. It leaves when owner is destroyed.
    struct Member {
        QObject* owner = nullptr;
        /// Bytes the image's render cache holds (Document::render_cache_memory).
        std::function<std::size_t()> memory;
        /// Limits the image's render cache, which drops composites at once to keep it.
        std::function<void(std::size_t)> set_limit;
    };

    explicit RenderCacheBudget(std::size_t budget, QObject* parent = nullptr);

    /// The budget in bytes.
    [[nodiscard]] std::size_t budget() const noexcept { return budget_; }
    /// Sets the budget and applies it to every image at once.
    void set_budget(std::size_t bytes);

    /// Adds an image as the one used last, applies the budget, and applies it again whenever its
    /// history changes (after each step, undo, redo and render) and whenever its render cache
    /// takes the composites of a preview or keeps the result of an ended one
    /// (ImageSession::render_cache_grown).
    void add(ImageSession& session);
    void add(Member member);

    /// Makes an image the one used last (the active one), and applies the budget.
    void use(const QObject* owner);

    /// Sets the limits of all images as the division at the top of this file says.
    void rebalance();

    /// Bytes the render caches of all images hold together.
    [[nodiscard]] std::size_t memory() const;

    /// The images, the one used last first.
    [[nodiscard]] std::vector<const QObject*> order() const;

  private:
    struct Entry {
        Member member;
        QPointer<QObject> guard;
    };
    void remove(const QObject* owner);

    std::size_t budget_;
    std::vector<Entry> members_;
};

} // namespace starbench::app
