// SPDX-License-Identifier: GPL-3.0-or-later

// The threads behind the engine's parallel loops (process/parallel.h): started once and kept,
// rather than started anew for every loop.

#pragma once

#include <starbench/process.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace starbench::detail {

/// A set of worker threads that help the threads which run loops (WorkerPool::run).
///
/// The thread that runs a loop takes part in it, and the workers of the pool help: the blocks of
/// a loop are handed out one at a time to its calling thread and to at most thread_count() - 1
/// workers at once. A free worker takes the loop with the fewest helpers among those that want
/// more; when a loop starts while others run, helpers of a loop with more help move to it after
/// their block, so loops that run at once share the workers evenly. A loop started inside a block
/// of another (a nested loop) is run like any other: the thread that started it takes part and
/// free workers help. No thread waits for a worker to become free, so no loop waits for another,
/// and the threads that work at once are the workers and the threads that run loops.
///
/// Workers are started when loops want them, up to most_workers, and then kept; sleeping workers
/// are woken in the reverse order of falling asleep, so that a run that wants few threads keeps to
/// the same few workers (and their arenas of the C library). A worker releases its working memory
/// (ScratchBuffer) when it has nothing to do and a loop or task called from outside the pool, and
/// not from within a block of another loop, has ended since it last took work; or when it has had
/// nothing to do for a while (a second in the process's pool).
class WorkerPool {
  public:
    /// The block body of a loop: body(slot, begin, end).
    using Body = std::function<void(std::size_t slot, std::size_t begin, std::size_t end)>;

    /// A pool that starts at most most_workers threads (none until a loop wants them), whose
    /// workers release their working memory at the latest after release_after without work.
    explicit WorkerPool(std::size_t most_workers,
                        std::chrono::milliseconds release_after = std::chrono::seconds(1));
    /// Stops the workers and waits for them. No loop may run on the pool, and no task may be
    /// pending.
    ~WorkerPool();
    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;
    WorkerPool(WorkerPool&&) = delete;
    WorkerPool& operator=(WorkerPool&&) = delete;

    /// The pool of the process, made on first use with one worker fewer than the processor has
    /// threads (none on a processor with one), and never destroyed: its workers wait for work
    /// until the process ends. While they wait they touch nothing but the pool's own state, so
    /// the destruction of static objects at the end of the process cannot harm them, and no
    /// thread is joined while the system unloads a library.
    static WorkerPool& process_pool();

    /// parallel_for (process/parallel.h) on this pool, with the slot of the thread that runs each
    /// block: 0 for the calling thread, 1 to slot_count(count, block_size, context) - 1 for the
    /// helpers; no two blocks that run at the same time have the same slot.
    void run(std::size_t count, std::size_t block_size, const ExecutionContext& context,
             const Body& body);

    /// The number of slots of run: min(blocks, context.thread_count()), at least 1.
    [[nodiscard]] static std::size_t slot_count(std::size_t count, std::size_t block_size,
                                                const ExecutionContext& context) noexcept;

    /// The workers started so far.
    [[nodiscard]] std::size_t worker_count() const;

    /// The most workers the pool starts.
    [[nodiscard]] std::size_t most_workers() const noexcept { return most_workers_; }

    /// The working memory its workers hold (ScratchBuffer), in bytes.
    [[nodiscard]] std::size_t scratch_bytes() const;

    struct Job;
    struct Worker;

  private:
    friend class ParallelTask;

    /// Lists the job and wakes or starts workers for it; false if it could not be listed.
    bool post(Job& job);
    /// Takes the job out of the list and waits until no helper works on it.
    void retire(Job& job);
    /// The job a free worker should help: the one with the fewest helpers among those that want
    /// more, the earliest of equals; or one with at least two helpers fewer than the job the
    /// worker helps (null for a free worker). Under mutex_.
    Job* pick(const Job* helping) const;
    /// A helper joins or leaves the job; attach returns its slot. Under mutex_.
    std::size_t attach(Job& job);
    void detach(Job& job, std::size_t slot);
    /// The life of a worker thread.
    void work(Worker& worker);
    /// After a loop or task has been retired: if it was called from outside the pool and not
    /// within a block of another loop, idle workers release their working memory.
    void loop_ended();
    /// Runs blocks of the job with the slot as a helper until there are none left or another job
    /// needs the helper more. Called without mutex_; returns with it held, having left the job,
    /// and with the job it has joined instead (and its slot in next_slot), if any.
    Job* help(Job& job, std::size_t slot, Worker& worker, std::unique_lock<std::mutex>& lock,
              std::size_t& next_slot);

    const std::size_t most_workers_;
    const std::chrono::milliseconds release_after_;
    mutable std::mutex mutex_;
    std::vector<Job*> jobs_;
    std::vector<std::unique_ptr<Worker>> workers_;
    /// The workers that sleep, the one that went to sleep last at the end.
    std::vector<Worker*> idle_;
    std::uint64_t posted_count_ = 0; // under mutex_
    /// Loops and tasks called from outside the pool that have ended, and the idle workers that
    /// hold working memory; under mutex_.
    std::uint64_t ended_ = 0;
    std::size_t idle_holding_ = 0;
    bool stopping_ = false;
    /// Changes when a job is posted, so that helpers notice it after their block.
    std::atomic<std::uint64_t> posted_{0};
};

/// Work that runs on a worker of a pool (the process's by default) while the thread that made it
/// does other things, such as reading the next strip of frames while the one before is combined.
///
/// wait() returns when the work is done and rethrows what it threw; if no worker has taken it
/// yet, wait() runs it on the calling thread, so it never waits for a free worker. The destructor
/// waits as wait() does and drops what the work threw.
class ParallelTask {
  public:
    explicit ParallelTask(std::function<void()> work);
    ParallelTask(std::function<void()> work, WorkerPool& pool);
    ~ParallelTask();
    ParallelTask(const ParallelTask&) = delete;
    ParallelTask& operator=(const ParallelTask&) = delete;
    ParallelTask(ParallelTask&&) = delete;
    ParallelTask& operator=(ParallelTask&&) = delete;

    void wait();

  private:
    void finish() noexcept;

    WorkerPool& pool_;
    std::function<void()> work_;
    WorkerPool::Body body_;
    std::unique_ptr<WorkerPool::Job> job_;
    bool listed_ = false;
    bool finished_ = false;
};

/// The place in the code that a ScratchBuffer serves, as a static object of that place.
struct ScratchSite {
    /// For messages and tests only.
    const char* name;
};

/// Working memory of at least the bytes asked for, with unspecified contents. On a worker of a
/// pool it is the worker's own for the site, kept from use to use until the worker releases it
/// (WorkerPool), as long as all a worker keeps stays within 2 MiB; on any other
/// thread, for larger uses, and for a use of a site that starts while another use of it on the
/// same thread lasts, it is allocated for the use and released after it.
class ScratchBuffer {
  public:
    ScratchBuffer(const ScratchSite& site, std::size_t bytes);
    ScratchBuffer(const ScratchBuffer&) = delete;
    ScratchBuffer& operator=(const ScratchBuffer&) = delete;
    ScratchBuffer(ScratchBuffer&&) = delete;
    ScratchBuffer& operator=(ScratchBuffer&&) = delete;
    ~ScratchBuffer();

    [[nodiscard]] std::byte* data() const noexcept { return data_; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }

    /// The bytes held by the calling thread's worker for all sites (0 on other threads).
    [[nodiscard]] static std::size_t held_by_this_thread() noexcept;

  private:
    std::unique_ptr<std::byte[]> owned_;
    std::byte* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t held_index_ = 0;
};

} // namespace starbench::detail
