// SPDX-License-Identifier: GPL-3.0-or-later

// What Frame Review (frame_review_window.h) keeps of its frames, and how it reads them without
// ever holding the window.
//
// Each frame of the set is read as a reduced copy (frame_review_frames.h: read_reduced) on the
// threads of the review's own pool, never on the thread of the window; the full frame is read
// only where the view shows more than the copy holds (zoomed in beyond it). Reads go in the order
// of need: the frame shown, then the frames ahead of it in the direction of travel (by default
// eight, wrapping round at the end of the list as playing does), then the frames kept besides
// (the reference), then the one behind; full frames for the frame shown and the next two ahead
// only. A read for a frame that is no longer wanted (the user jumped far) is stopped between two
// bands of rows; at most as many reads run at once as the pool has threads.
//
// Memory. What is kept is bounded by a budget, which the window takes from the program's memory
// setting (half the render cache budget of Edit › Settings, at least 256 MB). Reading ahead
// drops copies of frames no longer wanted to make room, and stops where a copy would still not
// fit; when the budget is exceeded, full frames other than the one shown go first, then the
// copies of frames not wanted, the one used longest ago first, then the copies wanted farthest
// ahead. The frame shown and the frames kept are never dropped.
//
// The set grows at its end (add_files) and loses frames anywhere (remove) without forgetting what
// is kept of the others.
//
// Changes. A copy remembers the size and the time of change its file had when it was read. Each
// time a frame is shown its file is looked at again on a thread of its own (check); a file that
// changed is forgotten and read anew. Choosing another look for mosaics or another size of the
// copies forgets everything.
//
// A read that fails keeps its reason; the frame is shown as such, and playing passes it over.

#pragma once

#include "frame_review_frames.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace starbench::app::review {

class FrameCache : public QObject {
    Q_OBJECT

  public:
    enum class State { unread, reading, ready, failed };

    using ReducedReader = std::function<Reduced(const QString& path, std::size_t longest_side,
                                                MosaicLook look, const std::atomic<bool>& stop)>;
    using FullReader = std::function<std::shared_ptr<const Image>(
        const QString& path, MosaicLook look, const std::atomic<bool>& stop)>;
    /// The size and the time of change of a file, as read_reduced records them.
    using FileStat = std::function<std::pair<std::int64_t, std::int64_t>(const QString& path)>;

    explicit FrameCache(QObject* parent = nullptr);
    ~FrameCache() override;

    FrameCache(const FrameCache&) = delete;
    FrameCache& operator=(const FrameCache&) = delete;
    FrameCache(FrameCache&&) = delete;
    FrameCache& operator=(FrameCache&&) = delete;

    /// The frames, in any order; forgets everything kept.
    void set_files(const QStringList& paths);
    /// More frames after those there, whose indices and what is kept of them stay.
    void add_files(const QStringList& paths);
    /// Forgets the frames of these indices; the frames after them move down by as many places,
    /// with what is kept of them. Reads that run are stopped and made again at the next show.
    void remove(std::vector<int> indices);
    [[nodiscard]] int count() const noexcept { return static_cast<int>(entries_.size()); }
    [[nodiscard]] const QString& path(int index) const;
    /// The file of a frame moved: what is kept of it stays.
    void rename(int index, const QString& path);

    /// How mosaics are shown, and the longest side of the copies (2048 by default); a change
    /// forgets everything.
    void set_look(MosaicLook look);
    [[nodiscard]] MosaicLook look() const noexcept { return look_; }
    void set_longest_side(std::size_t pixels);
    [[nodiscard]] std::size_t longest_side() const noexcept { return longest_side_; }
    /// The bound of memory in bytes; trims at once.
    void set_budget(std::size_t bytes);
    [[nodiscard]] std::size_t budget() const noexcept { return budget_; }
    /// How many frames ahead are read (8 by default).
    void set_read_ahead(int frames);
    /// How many reads run at once (the pool's threads by default).
    void set_parallel_reads(int reads);
    /// For tests: other readers.
    void set_readers(ReducedReader reduced, FullReader full, FileStat stat = {});

    /// The frame shown, in the order of travel: the frames ahead of it are those of order after
    /// it in direction (1 or -1), wrapping round; kept are frames never dropped (the reference).
    /// Starts the reads wanted.
    void show(int index, const std::vector<int>& order, int direction,
              const std::vector<int>& kept = {});
    /// Whether the view needs full frames (zoomed in beyond the copies).
    void set_full_wanted(bool wanted);
    [[nodiscard]] bool full_wanted() const noexcept { return full_wanted_; }
    /// Looks whether the frame's file changed since it was read; one that did is forgotten
    /// (changed) and read again.
    void check(int index);
    /// Stops every read; nothing starts until the next show.
    void stop();

    [[nodiscard]] State state(int index) const;
    [[nodiscard]] QString problem(int index) const;
    [[nodiscard]] const Reduced* reduced(int index) const;
    [[nodiscard]] std::shared_ptr<const Image> full(int index) const;
    [[nodiscard]] bool reading_full(int index) const;
    /// Bytes kept: copies and full frames.
    [[nodiscard]] std::size_t memory() const;
    /// Reads running now, and started since the files were set (for tests and measurements).
    [[nodiscard]] int running() const noexcept { return running_; }
    [[nodiscard]] int reads_started() const noexcept { return started_; }
    [[nodiscard]] int full_reads_started() const noexcept { return full_started_; }

  signals:
    /// The copy of the frame was read, or its read failed.
    void reduced_ready(int index);
    void full_ready(int index);
    /// The frame's file changed since it was read; it is read again.
    void changed(int index);

  private:
    struct Entry {
        QString path;
        State state = State::unread;
        QString problem;
        std::optional<Reduced> reduced;
        std::shared_ptr<const Image> full;
        bool full_reading = false;
        QString full_problem;
        std::shared_ptr<std::atomic<bool>> stop;
        std::shared_ptr<std::atomic<bool>> full_stop;
        std::uint64_t used = 0;
        /// The size and time of change of a file that failed, when first looked at.
        std::optional<std::pair<std::int64_t, std::int64_t>> failed_key;
    };

    void forget(Entry& entry);
    void forget_all();
    void pump();
    void trim();
    /// Drops copies (and full frames) of frames not wanted, the one used longest ago first, until
    /// what is kept is within limit.
    void drop_unwanted(std::size_t limit);
    void start_reduced(int index);
    void start_full(int index);
    [[nodiscard]] bool wanted(int index) const;
    [[nodiscard]] bool protected_frame(int index) const;
    [[nodiscard]] std::size_t estimate(bool full) const;

    std::vector<Entry> entries_;
    MosaicLook look_ = MosaicLook::grey;
    std::size_t longest_side_ = 2048;
    std::size_t budget_ = std::size_t{1} << 30U;
    int read_ahead_ = 8;
    int parallel_ = 2;
    ReducedReader reduced_reader_;
    FullReader full_reader_;
    FileStat stat_;
    /// The frames in the order they are wanted, and the frames never dropped.
    std::vector<int> wanted_;
    std::vector<int> kept_;
    int current_ = -1;
    bool full_wanted_ = false;
    bool stopped_ = false;
    /// Which set of files and which look the reads belong to.
    std::uint64_t generation_ = 0;
    std::uint64_t clock_ = 0;
    int running_ = 0;
    int started_ = 0;
    int full_started_ = 0;
    /// What the last copy and full frame took, for the estimate of the next.
    std::size_t last_reduced_ = 0;
    std::size_t last_full_ = 0;
};

} // namespace starbench::app::review
