// SPDX-License-Identifier: GPL-3.0-or-later

// Stopping a run of items at the first that fails in their order, the same with any number of
// threads: the items are worked on at once, but each takes effect (joins a series, is written,
// fails) only once every item before it is decided, and not at all after an earlier failure.

#pragma once

#include <starbench/process.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <vector>

namespace starbench::detail {

/// The items 0 to count - 1 of a run that stops at its first failure. The parallel loops hand out
/// their items in increasing order (process/parallel.h), so an item that waits for those before
/// it waits only for items that are at work, and the first undecided item never waits. Inactive
/// (a run that does not stop), it neither waits nor stops anything.
class FirstFailure {
  public:
    FirstFailure(std::size_t count, bool active) : active_(active), decided_(active ? count : 0) {}

    /// Whether an item before item i has failed, without waiting: i need not start.
    [[nodiscard]] bool failed_before(std::size_t i) const {
        if (!active_) {
            return false;
        }
        const std::lock_guard lock(mutex_);
        return first_failed_ < i;
    }

    /// Waits until every item before item i is decided; whether none of them failed, so that i
    /// may take effect. Throws ProcessCancelled when the run is cancelled while it waits.
    [[nodiscard]] bool wait_turn(std::size_t i, const ExecutionContext& context) {
        if (!active_) {
            return true;
        }
        std::unique_lock lock(mutex_);
        while (first_failed_ >= i && lowest_undecided_ < i) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            changed_.wait_for(lock, std::chrono::milliseconds(20));
        }
        return first_failed_ >= i;
    }

    /// Records item i as decided, failed or not; each item once.
    void decide(std::size_t i, bool failed) {
        if (!active_) {
            return;
        }
        {
            const std::lock_guard lock(mutex_);
            if (decided_[i] != 0) {
                return;
            }
            decided_[i] = 1;
            if (failed) {
                first_failed_ = std::min(first_failed_, i);
            }
            while (lowest_undecided_ < decided_.size() && decided_[lowest_undecided_] != 0) {
                ++lowest_undecided_;
            }
        }
        changed_.notify_all();
    }

    /// Decides item i when it goes out of scope without having been decided (an exception, a
    /// cancellation), as failed, so that the items after it do not wait for it.
    class Turn {
      public:
        Turn(FirstFailure& run, std::size_t i) : run_(run), i_(i) {}
        Turn(const Turn&) = delete;
        Turn& operator=(const Turn&) = delete;
        ~Turn() {
            if (!done_) {
                run_.decide(i_, true);
            }
        }
        void decide(bool failed) {
            done_ = true;
            run_.decide(i_, failed);
        }

      private:
        FirstFailure& run_;
        std::size_t i_;
        bool done_ = false;
    };

  private:
    bool active_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::uint8_t> decided_;
    std::size_t lowest_undecided_ = 0;
    std::size_t first_failed_ = std::numeric_limits<std::size_t>::max();
};

} // namespace starbench::detail
