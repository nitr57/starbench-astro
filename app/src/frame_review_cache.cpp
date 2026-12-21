// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_review_cache.h"

#include "background.h"

#include <QDateTime>
#include <QFileInfo>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <functional>

namespace starbench::app::review {

namespace {

/// The threads of the reviews' reads, apart from the program's: a read that a slow drive holds
/// keeps one of them and nothing else. Never destroyed, so that closing a review waits for
/// nothing; what a read of a closed review delivers is dropped.
QThreadPool& read_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 2, 4));
        return made;
    }();
    return *pool;
}

/// The thread that looks whether files changed, so that a look never waits behind a read.
QThreadPool& check_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(1);
        return made;
    }();
    return *pool;
}

std::pair<std::int64_t, std::int64_t> stat_file(const QString& path) {
    const QFileInfo info(path);
    if (!info.exists()) {
        return {-1, -1};
    }
    return {info.size(), info.lastModified().toMSecsSinceEpoch()};
}

} // namespace

FrameCache::FrameCache(QObject* parent)
    : QObject(parent), parallel_(read_pool().maxThreadCount()), reduced_reader_(read_reduced),
      full_reader_(read_full), stat_(stat_file) {}

FrameCache::~FrameCache() { forget_all(); }

void FrameCache::set_files(const QStringList& paths) {
    forget_all();
    entries_.clear();
    entries_.resize(static_cast<std::size_t>(paths.size()));
    for (int index = 0; index < paths.size(); ++index) {
        entries_[static_cast<std::size_t>(index)].path = paths[index];
    }
    wanted_.clear();
    kept_.clear();
    current_ = -1;
    started_ = 0;
    full_started_ = 0;
}

void FrameCache::add_files(const QStringList& paths) {
    entries_.reserve(entries_.size() + static_cast<std::size_t>(paths.size()));
    for (const QString& path : paths) {
        Entry entry;
        entry.path = path;
        entries_.push_back(std::move(entry));
    }
}

void FrameCache::remove(std::vector<int> indices) {
    std::sort(indices.begin(), indices.end(), std::greater<>());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    // What runs now was started for the places before: its result is dropped, and the frames it
    // read for are read again when wanted.
    ++generation_;
    for (Entry& entry : entries_) {
        if (entry.stop) {
            entry.stop->store(true);
            entry.stop.reset();
        }
        if (entry.state == State::reading) {
            entry.state = State::unread;
        }
        if (entry.full_stop) {
            entry.full_stop->store(true);
            entry.full_stop.reset();
        }
        entry.full_reading = false;
    }
    for (const int index : indices) {
        if (index >= 0 && index < count()) {
            entries_.erase(entries_.begin() + index);
        }
    }
    wanted_.clear();
    kept_.clear();
    current_ = -1;
}

const QString& FrameCache::path(int index) const {
    return entries_.at(static_cast<std::size_t>(index)).path;
}

void FrameCache::rename(int index, const QString& path) {
    if (index < 0 || index >= count()) {
        return;
    }
    Entry& entry = entries_[static_cast<std::size_t>(index)];
    entry.path = path;
    // A read of the old place, running or failed meanwhile, is made again at the new one.
    if (entry.state == State::reading || entry.state == State::failed) {
        forget(entry);
    } else if (entry.full_reading) {
        entry.full_stop->store(true);
        entry.full_stop.reset();
        entry.full_reading = false;
    }
    pump();
}

void FrameCache::set_look(MosaicLook look) {
    if (look == look_) {
        return;
    }
    look_ = look;
    forget_all();
    pump();
}

void FrameCache::set_longest_side(std::size_t pixels) {
    if (pixels == longest_side_ || pixels == 0) {
        return;
    }
    longest_side_ = pixels;
    forget_all();
    pump();
}

void FrameCache::set_budget(std::size_t bytes) {
    budget_ = bytes;
    trim();
    pump();
}

void FrameCache::set_read_ahead(int frames) { read_ahead_ = std::max(0, frames); }

void FrameCache::set_parallel_reads(int reads) { parallel_ = std::max(1, reads); }

void FrameCache::set_readers(ReducedReader reduced, FullReader full, FileStat stat) {
    reduced_reader_ = reduced ? std::move(reduced) : ReducedReader(read_reduced);
    full_reader_ = full ? std::move(full) : FullReader(read_full);
    stat_ = stat ? std::move(stat) : FileStat(stat_file);
    forget_all();
}

void FrameCache::forget(Entry& entry) {
    if (entry.stop) {
        entry.stop->store(true);
        entry.stop.reset();
    }
    if (entry.full_stop) {
        entry.full_stop->store(true);
        entry.full_stop.reset();
    }
    entry.state = State::unread;
    entry.problem.clear();
    entry.reduced.reset();
    entry.full.reset();
    entry.full_reading = false;
    entry.full_problem.clear();
    entry.failed_key.reset();
}

void FrameCache::forget_all() {
    // Reads that run belong to the generation before: what they deliver is dropped.
    ++generation_;
    for (Entry& entry : entries_) {
        forget(entry);
    }
}

void FrameCache::show(int index, const std::vector<int>& order, int direction,
                      const std::vector<int>& kept) {
    if (index < 0 || index >= count()) {
        return;
    }
    stopped_ = false;
    current_ = index;
    kept_ = kept;
    entries_[static_cast<std::size_t>(index)].used = ++clock_;
    wanted_.clear();
    wanted_.push_back(index);
    const auto place = std::find(order.begin(), order.end(), index);
    const int size = static_cast<int>(order.size());
    const auto add = [this](int frame) {
        if (frame >= 0 && frame < count() &&
            std::find(wanted_.begin(), wanted_.end(), frame) == wanted_.end()) {
            wanted_.push_back(frame);
        }
    };
    if (place != order.end() && size > 0) {
        const int at = static_cast<int>(place - order.begin());
        const int step = direction < 0 ? -1 : 1;
        for (int k = 1; k <= read_ahead_ && k < size; ++k) {
            add(order[static_cast<std::size_t>(((at + step * k) % size + size) % size)]);
        }
        for (const int frame : kept) {
            add(frame);
        }
        if (size > 1) {
            add(order[static_cast<std::size_t>(((at - step) % size + size) % size)]);
        }
    } else {
        for (const int frame : kept) {
            add(frame);
        }
    }
    // Reads of frames no longer wanted stop.
    for (int frame = 0; frame < count(); ++frame) {
        if (wanted(frame)) {
            continue;
        }
        Entry& entry = entries_[static_cast<std::size_t>(frame)];
        if (entry.state == State::reading && entry.stop) {
            entry.stop->store(true);
            entry.stop.reset();
            entry.state = State::unread;
        }
        if (entry.full_reading && entry.full_stop) {
            entry.full_stop->store(true);
            entry.full_stop.reset();
            entry.full_reading = false;
        }
    }
    trim();
    pump();
}

void FrameCache::set_full_wanted(bool wanted) {
    if (wanted == full_wanted_) {
        return;
    }
    full_wanted_ = wanted;
    if (!wanted) {
        // Full frames other than the one shown give their memory back.
        for (int frame = 0; frame < count(); ++frame) {
            Entry& entry = entries_[static_cast<std::size_t>(frame)];
            if (frame == current_) {
                continue;
            }
            if (entry.full_stop) {
                entry.full_stop->store(true);
                entry.full_stop.reset();
            }
            entry.full_reading = false;
            entry.full.reset();
        }
    }
    pump();
}

void FrameCache::check(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    const Entry& looked = entries_[static_cast<std::size_t>(index)];
    if (looked.state != State::ready && looked.state != State::failed) {
        return;
    }
    const QString path = looked.path;
    const std::uint64_t generation = generation_;
    run_in_background<std::pair<std::int64_t, std::int64_t>>(
        check_pool(), this,
        [stat = stat_, path](const std::function<void(double)>&) { return stat(path); },
        [this, index, generation, path](Outcome<std::pair<std::int64_t, std::int64_t>> outcome) {
            const auto* key = std::get_if<std::pair<std::int64_t, std::int64_t>>(&outcome);
            if (key == nullptr || generation != generation_ || index >= count()) {
                return;
            }
            Entry& entry = entries_[static_cast<std::size_t>(index)];
            if (entry.path != path) {
                return;
            }
            bool changed = false;
            if (entry.state == State::ready && entry.reduced) {
                changed =
                    key->first != entry.reduced->size || key->second != entry.reduced->modified;
            } else if (entry.state == State::failed) {
                // A file that could not be read is read again once it has changed.
                if (!entry.failed_key) {
                    entry.failed_key = *key;
                }
                changed = *key != *entry.failed_key;
            }
            if (!changed) {
                return;
            }
            forget(entry);
            emit this->changed(index);
            pump();
        });
}

void FrameCache::stop() {
    stopped_ = true;
    for (Entry& entry : entries_) {
        if (entry.stop) {
            entry.stop->store(true);
            entry.stop.reset();
        }
        if (entry.state == State::reading) {
            entry.state = State::unread;
        }
        if (entry.full_stop) {
            entry.full_stop->store(true);
            entry.full_stop.reset();
        }
        entry.full_reading = false;
    }
}

FrameCache::State FrameCache::state(int index) const {
    return index >= 0 && index < count() ? entries_[static_cast<std::size_t>(index)].state
                                         : State::unread;
}

QString FrameCache::problem(int index) const {
    return index >= 0 && index < count() ? entries_[static_cast<std::size_t>(index)].problem
                                         : QString();
}

const Reduced* FrameCache::reduced(int index) const {
    if (index < 0 || index >= count()) {
        return nullptr;
    }
    const auto& reduced = entries_[static_cast<std::size_t>(index)].reduced;
    return reduced ? &*reduced : nullptr;
}

std::shared_ptr<const Image> FrameCache::full(int index) const {
    return index >= 0 && index < count() ? entries_[static_cast<std::size_t>(index)].full : nullptr;
}

bool FrameCache::reading_full(int index) const {
    return index >= 0 && index < count() && entries_[static_cast<std::size_t>(index)].full_reading;
}

std::size_t FrameCache::memory() const {
    std::size_t bytes = 0;
    for (const Entry& entry : entries_) {
        if (entry.reduced) {
            bytes += entry.reduced->bytes();
        }
        if (entry.full) {
            bytes += entry.full->sample_count() * sizeof(float);
        }
    }
    return bytes;
}

bool FrameCache::wanted(int index) const {
    return std::find(wanted_.begin(), wanted_.end(), index) != wanted_.end();
}

bool FrameCache::protected_frame(int index) const {
    return index == current_ || std::find(kept_.begin(), kept_.end(), index) != kept_.end();
}

std::size_t FrameCache::estimate(bool full) const { return full ? last_full_ : last_reduced_; }

void FrameCache::trim() {
    const auto over = [this] { return memory() > budget_; };
    if (!over()) {
        return;
    }
    // Full frames other than the one shown first.
    for (int frame = 0; frame < count() && over(); ++frame) {
        Entry& entry = entries_[static_cast<std::size_t>(frame)];
        if (frame != current_ && entry.full) {
            entry.full.reset();
        }
    }
    drop_unwanted(budget_);
    // Then copies wanted, farthest ahead first.
    for (auto frame = wanted_.rbegin(); frame != wanted_.rend() && over(); ++frame) {
        if (!protected_frame(*frame)) {
            Entry& entry = entries_[static_cast<std::size_t>(*frame)];
            if (entry.reduced) {
                forget(entry);
            }
        }
    }
}

void FrameCache::drop_unwanted(std::size_t limit) {
    if (memory() <= limit) {
        return;
    }
    // Copies not wanted, the one used longest ago first.
    std::vector<int> unwanted;
    for (int frame = 0; frame < count(); ++frame) {
        if (entries_[static_cast<std::size_t>(frame)].reduced && !wanted(frame) &&
            !protected_frame(frame)) {
            unwanted.push_back(frame);
        }
    }
    std::sort(unwanted.begin(), unwanted.end(), [this](int a, int b) {
        return entries_[static_cast<std::size_t>(a)].used <
               entries_[static_cast<std::size_t>(b)].used;
    });
    for (const int frame : unwanted) {
        if (memory() <= limit) {
            return;
        }
        forget(entries_[static_cast<std::size_t>(frame)]);
    }
}

void FrameCache::pump() {
    if (stopped_) {
        return;
    }
    // Room for a read of the frame at place in wanted_: copies not wanted any more make way, then
    // copies of frames wanted after it, the farthest first.
    const auto free_room = [this](std::size_t place, std::size_t needed) {
        const auto fits = [&] { return memory() + needed <= budget_; };
        if (!fits() && needed <= budget_) {
            drop_unwanted(budget_ - needed);
        }
        for (std::size_t later = wanted_.size(); later > place + 1 && !fits(); --later) {
            const int frame = wanted_[later - 1];
            Entry& entry = entries_[static_cast<std::size_t>(frame)];
            if (!protected_frame(frame) && entry.state == State::ready) {
                forget(entry);
            }
        }
        return fits();
    };
    int full_frames = 0;
    for (std::size_t place = 0; place < wanted_.size(); ++place) {
        const int frame = wanted_[place];
        if (running_ >= parallel_) {
            return;
        }
        Entry& entry = entries_[static_cast<std::size_t>(frame)];
        const bool shown = frame == current_;
        if (entry.state == State::unread) {
            // Reading ahead ends where the copy would not fit; the frame shown is always read.
            if (!shown && !protected_frame(frame) && !free_room(place, estimate(false))) {
                return;
            }
            start_reduced(frame);
            continue;
        }
        // Full frames for the frame shown and the next two ahead, while the view needs them.
        if (full_wanted_ && full_frames < 3 && entry.state == State::ready) {
            ++full_frames;
            if (!entry.full && !entry.full_reading && entry.full_problem.isEmpty()) {
                if (!shown && !free_room(place, estimate(true))) {
                    continue;
                }
                start_full(frame);
            }
        }
    }
}

void FrameCache::start_reduced(int index) {
    Entry& started = entries_[static_cast<std::size_t>(index)];
    started.state = State::reading;
    started.stop = std::make_shared<std::atomic<bool>>(false);
    ++running_;
    ++started_;
    const std::uint64_t generation = generation_;
    const QString path = started.path;
    run_in_background<Reduced>(
        read_pool(), this,
        [reader = reduced_reader_, path, longest = longest_side_, look = look_,
         stop = started.stop](const std::function<void(double)>&) {
            return reader(path, longest, look, *stop);
        },
        [this, index, generation, path, stop = started.stop](Outcome<Reduced> outcome) {
            --running_;
            if (generation != generation_ || index >= count()) {
                pump();
                return;
            }
            Entry& entry = entries_[static_cast<std::size_t>(index)];
            if (entry.stop != stop || entry.path != path) {
                // Stopped, or the frame was forgotten meanwhile.
                pump();
                return;
            }
            entry.stop.reset();
            if (auto* read = std::get_if<Reduced>(&outcome)) {
                entry.reduced = std::move(*read);
                entry.state = State::ready;
                last_reduced_ = entry.reduced->bytes();
                last_full_ = entry.reduced->width * entry.reduced->height *
                             entry.reduced->image->channels() * sizeof(float);
            } else {
                const Failure& failure = std::get<Failure>(outcome);
                if (failure.kind == Failure::Kind::cancelled) {
                    entry.state = State::unread;
                    pump();
                    return;
                }
                entry.state = State::failed;
                entry.problem = failure.message;
            }
            entry.used = ++clock_;
            trim();
            emit reduced_ready(index);
            pump();
        });
}

void FrameCache::start_full(int index) {
    Entry& started = entries_[static_cast<std::size_t>(index)];
    started.full_reading = true;
    started.full_stop = std::make_shared<std::atomic<bool>>(false);
    ++running_;
    ++full_started_;
    const std::uint64_t generation = generation_;
    const QString path = started.path;
    run_in_background<std::shared_ptr<const Image>>(
        read_pool(), this,
        [reader = full_reader_, path, look = look_, stop = started.full_stop](
            const std::function<void(double)>&) { return reader(path, look, *stop); },
        [this, index, generation, path,
         stop = started.full_stop](Outcome<std::shared_ptr<const Image>> outcome) {
            --running_;
            if (generation != generation_ || index >= count()) {
                pump();
                return;
            }
            Entry& entry = entries_[static_cast<std::size_t>(index)];
            if (entry.full_stop != stop || entry.path != path) {
                pump();
                return;
            }
            entry.full_stop.reset();
            entry.full_reading = false;
            if (auto* read = std::get_if<std::shared_ptr<const Image>>(&outcome)) {
                entry.full = std::move(*read);
                if (entry.full) {
                    last_full_ = entry.full->sample_count() * sizeof(float);
                }
            } else {
                const Failure& failure = std::get<Failure>(outcome);
                if (failure.kind == Failure::Kind::cancelled) {
                    pump();
                    return;
                }
                entry.full_problem = failure.message;
            }
            trim();
            emit full_ready(index);
            pump();
        });
}

} // namespace starbench::app::review
