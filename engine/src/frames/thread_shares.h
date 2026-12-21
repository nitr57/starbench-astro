// SPDX-License-Identifier: GPL-3.0-or-later

// The threads of frames that are worked on at once (docs/architecture.md, "Registering frames",
// memory and threads).

#pragma once

#include <algorithm>
#include <cstddef>
#include <mutex>

namespace starbench::detail {

/// Divides the threads of a run among the frames it works on at once, so that the shares together
/// are never more than the threads of the run, and are all of them once the frames have renewed
/// theirs: also where the threads are no multiple of the places, where there are fewer frames than
/// places, and for the last frames of a run. Only the time a frame takes depends on its share,
/// never its result (process/parallel.h).
class ThreadShares {
  public:
    /// threads: those of the run, at least 1. frames: the frames of the run, each of which takes
    /// one Place. at_once: the most places taken at the same time, from 1 to threads.
    ThreadShares(unsigned threads, std::size_t frames, std::size_t at_once)
        : threads_(threads), at_once_(at_once), waiting_(frames) {}

    ThreadShares(const ThreadShares&) = delete;
    ThreadShares& operator=(const ThreadShares&) = delete;

    /// The place of a frame, from its start to its end.
    class Place {
      public:
        explicit Place(ThreadShares& shares) : shares_(shares) {
            const std::lock_guard lock(shares_.mutex_);
            --shares_.waiting_;
            ++shares_.taken_;
        }
        ~Place() {
            const std::lock_guard lock(shares_.mutex_);
            give_back();
            --shares_.taken_;
        }
        Place(const Place&) = delete;
        Place& operator=(const Place&) = delete;

        /// The frame's threads from now on, at least 1, in place of those it had: the free
        /// threads by the places without a share, but no more than all threads by all places, both
        /// rounded up. The places of frames still to start count, so that a frame does not take
        /// the threads of those about to start, nor all that are free while others have few and
        /// have yet to renew theirs. To be called before each long step, as threads become free
        /// when frames end.
        unsigned renew() {
            const std::lock_guard lock(shares_.mutex_);
            give_back();
            // Every place without a share has at least one free thread: there are no more places
            // than threads, and the share taken here leaves one for each of the others.
            const std::size_t places =
                std::min(shares_.at_once_, shares_.taken_ + shares_.waiting_);
            const auto without = static_cast<unsigned>(places - shares_.holding_);
            const unsigned idle = shares_.threads_ - shares_.in_use_;
            const auto all = static_cast<unsigned>(places);
            // Rounded up without a sum that could exceed the type.
            share_ = std::min(1 + (idle - 1) / without, 1 + (shares_.threads_ - 1) / all);
            shares_.in_use_ += share_;
            ++shares_.holding_;
            return share_;
        }

      private:
        void give_back() {
            if (share_ > 0) {
                shares_.in_use_ -= share_;
                --shares_.holding_;
                share_ = 0;
            }
        }

        ThreadShares& shares_;
        unsigned share_ = 0;
    };

  private:
    std::mutex mutex_;
    unsigned threads_;
    std::size_t at_once_;
    std::size_t waiting_;
    std::size_t taken_ = 0;
    std::size_t holding_ = 0;
    unsigned in_use_ = 0;
};

} // namespace starbench::detail
