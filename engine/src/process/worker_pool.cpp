// SPDX-License-Identifier: GPL-3.0-or-later

#include "process/worker_pool.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <thread>
#include <utility>

namespace starbench::detail {

/// One loop (or task) that helpers may work on. The fields above the line are set when it is
/// made; next, done, stop and error are shared by the threads that run its blocks; helpers and
/// the slots in use are kept under the pool's mutex.
struct WorkerPool::Job {
    Job(std::size_t count_, std::size_t block_size_, std::size_t blocks_, std::size_t want_,
        const ExecutionContext& context_, const Body& body_)
        : count(count_), block_size(block_size_), blocks(blocks_), want(want_), context(context_),
          body(body_), slot_used(want_ + 1, 0) {
        slot_used[0] = 1; // the calling thread's
    }

    const std::size_t count;
    const std::size_t block_size;
    const std::size_t blocks;
    /// The most helpers at once.
    const std::size_t want;
    const ExecutionContext& context;
    const Body& body;
    // ---
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> done{0};
    std::atomic<bool> stop{false};
    std::mutex error_mutex;
    std::exception_ptr error;
    // --- under the pool's mutex
    std::size_t helpers = 0;
    std::vector<std::uint8_t> slot_used;
    std::condition_variable left; // notified when helpers falls to 0

    /// Whether a helper could take a block now.
    [[nodiscard]] bool open() const noexcept {
        return helpers < want && !stop.load(std::memory_order_relaxed) &&
               next.load(std::memory_order_relaxed) < blocks;
    }

    /// Runs blocks with the slot until none is left, the loop stops or, after a block,
    /// leave() is true. Exceptions of body are kept in error (the first one) and stop the loop.
    template <typename Leave, typename Done>
    void run_blocks(std::size_t slot, const Leave& leave, const Done& after_block) noexcept {
        try {
            while (!stop.load(std::memory_order_relaxed)) {
                if (context.cancel_requested()) {
                    stop.store(true, std::memory_order_relaxed);
                    break;
                }
                const std::size_t block = next.fetch_add(1, std::memory_order_relaxed);
                if (block >= blocks) {
                    break;
                }
                const std::size_t begin = block * block_size;
                body(slot, begin, begin + std::min(block_size, count - begin));
                const std::size_t finished = done.fetch_add(1, std::memory_order_relaxed) + 1;
                after_block(finished);
                if (leave()) {
                    break;
                }
            }
        } catch (...) {
            const std::lock_guard lock(error_mutex);
            if (!error) {
                error = std::current_exception();
            }
            stop.store(true, std::memory_order_relaxed);
        }
    }
};

/// The thread of a worker and what it keeps: the count of jobs posted it has seen, and its working
/// memory.
struct WorkerPool::Worker {
    struct Scratch {
        const ScratchSite* site = nullptr;
        std::unique_ptr<std::byte[]> data;
        std::size_t size = 0;
        bool in_use = false;
    };

    std::thread thread;
    /// Woken by post (under the pool's mutex) when it is given work.
    std::condition_variable wake;
    bool woken = false;
    std::uint64_t seen_posted = 0;
    /// The loops called from outside the pool that had ended when it last took work.
    std::uint64_t seen_ended = 0;
    std::vector<Scratch> scratch; // used by its own thread only
    std::atomic<std::size_t> scratch_bytes{0};

    void release_scratch() noexcept {
        scratch.clear();
        scratch_bytes.store(0, std::memory_order_relaxed);
    }
};

namespace {

/// The most working memory a worker keeps for all sites; larger uses get memory of their own.
constexpr std::size_t most_scratch_bytes = std::size_t{2} << 20U;

/// The worker the calling thread is, if any. A plain pointer: nothing to destroy at the end of a
/// thread.
thread_local WorkerPool::Worker* this_worker = nullptr;

/// The loops the calling thread runs at the moment (as their caller), so that the end of a loop
/// nested in a block of another is not taken for the end of a run.
thread_local unsigned loops_running = 0;

struct Running {
    Running() noexcept { ++loops_running; }
    ~Running() { --loops_running; }
    Running(const Running&) = delete;
    Running& operator=(const Running&) = delete;
    Running(Running&&) = delete;
    Running& operator=(Running&&) = delete;
};

} // namespace

WorkerPool::WorkerPool(std::size_t most_workers, std::chrono::milliseconds release_after)
    : most_workers_(most_workers), release_after_(release_after) {
    // So that a worker never fails to list itself as idle.
    idle_.reserve(most_workers);
}

WorkerPool::~WorkerPool() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    for (const auto& worker : workers_) {
        worker->wake.notify_all();
    }
    for (const auto& worker : workers_) {
        worker->thread.join();
    }
}

WorkerPool& WorkerPool::process_pool() {
    static WorkerPool* const pool = [] {
        const unsigned threads = std::thread::hardware_concurrency();
        return new WorkerPool(threads > 1 ? threads - 1 : 0);
    }();
    return *pool;
}

std::size_t WorkerPool::slot_count(std::size_t count, std::size_t block_size,
                                   const ExecutionContext& context) noexcept {
    if (block_size == 0) {
        return 1;
    }
    const std::size_t blocks = count / block_size + (count % block_size != 0 ? 1 : 0);
    return std::max<std::size_t>(
        std::min(blocks, static_cast<std::size_t>(std::max(context.thread_count(), 1U))), 1);
}

std::size_t WorkerPool::worker_count() const {
    const std::lock_guard lock(mutex_);
    return workers_.size();
}

std::size_t WorkerPool::scratch_bytes() const {
    const std::lock_guard lock(mutex_);
    std::size_t bytes = 0;
    for (const auto& worker : workers_) {
        if (worker) {
            bytes += worker->scratch_bytes.load(std::memory_order_relaxed);
        }
    }
    return bytes;
}

bool WorkerPool::post(Job& job) {
    const std::lock_guard lock(mutex_);
    try {
        jobs_.push_back(&job);
    } catch (...) {
        return false;
    }
    ++posted_count_;
    posted_.store(posted_count_, std::memory_order_relaxed);
    // Wake the sleeping workers the job wants, those that went to sleep last first (so that a run
    // that wants few threads keeps to the same few workers, their caches and their arenas of the
    // C library), and start more if they are too few.
    std::size_t wanted = job.want;
    while (wanted > 0 && !idle_.empty()) {
        Worker* const sleeping = idle_.back();
        idle_.pop_back();
        sleeping->woken = true;
        sleeping->wake.notify_one();
        --wanted;
    }
    while (wanted > 0 && workers_.size() < most_workers_ && !stopping_) {
        try {
            auto worker = std::make_unique<Worker>();
            Worker& made = *worker;
            workers_.push_back(nullptr);
            try {
                made.thread = std::thread([this, &made] { work(made); });
            } catch (...) {
                workers_.pop_back();
                throw;
            }
            workers_.back() = std::move(worker);
        } catch (...) {
            // No thread could be started (std::system_error, std::bad_alloc): the loop runs on the
            // threads there are.
            break;
        }
        --wanted;
    }
    return true;
}

void WorkerPool::retire(Job& job) {
    std::unique_lock lock(mutex_);
    const auto listed = std::find(jobs_.begin(), jobs_.end(), &job);
    if (listed != jobs_.end()) {
        jobs_.erase(listed);
    }
    job.left.wait(lock, [&] { return job.helpers == 0; });
}

WorkerPool::Job* WorkerPool::pick(const Job* helping) const {
    Job* best = nullptr;
    for (Job* job : jobs_) {
        if (job != helping && job->open() && (best == nullptr || job->helpers < best->helpers)) {
            best = job;
        }
    }
    if (helping != nullptr && best != nullptr && best->helpers + 1 >= helping->helpers) {
        return nullptr;
    }
    return best;
}

std::size_t WorkerPool::attach(Job& job) {
    ++job.helpers;
    // open() let at most want helpers in, and there are want slots besides the caller's.
    const auto free = std::find(job.slot_used.begin() + 1, job.slot_used.end(), std::uint8_t{0});
    *free = 1;
    return static_cast<std::size_t>(free - job.slot_used.begin());
}

void WorkerPool::detach(Job& job, std::size_t slot) {
    job.slot_used[slot] = 0;
    if (--job.helpers == 0) {
        job.left.notify_all();
    }
}

WorkerPool::Job* WorkerPool::help(Job& job, std::size_t slot, Worker& worker,
                                  std::unique_lock<std::mutex>& lock, std::size_t& next_slot) {
    Job* move_to = nullptr;
    job.run_blocks(
        slot,
        [&] {
            // A job posted since the last look: move to it if it has much less help. The worker
            // joins it at once, so that it stays alive (retire waits for its helpers) until the
            // worker has left this one.
            const std::uint64_t posted = posted_.load(std::memory_order_relaxed);
            if (posted == worker.seen_posted) {
                return false;
            }
            // Nested loops are posted all the time; while another thread holds the mutex the
            // worker goes on and looks after its next block rather than wait for it.
            const std::unique_lock look(mutex_, std::try_to_lock);
            if (!look.owns_lock()) {
                return false;
            }
            worker.seen_posted = posted;
            move_to = pick(&job);
            if (move_to != nullptr) {
                next_slot = attach(*move_to);
            }
            return move_to != nullptr;
        },
        [](std::size_t) {});
    lock.lock();
    detach(job, slot);
    return move_to;
}

void WorkerPool::work(Worker& worker) {
    this_worker = &worker;
    // The worker's first request for memory is a small one: the GNU C library makes the arena of a
    // new thread with room for its first request, so a working plane asked for first would come
    // from the arena instead of being mapped on its own, and could stay resident there after it
    // is freed for as long as the worker lives.
    try {
        worker.scratch.reserve(4);
    } catch (const std::bad_alloc&) {
        // It is made when needed.
    }
    std::unique_lock lock(mutex_);
    while (true) {
        Job* job = pick(nullptr);
        std::size_t slot = job != nullptr ? attach(*job) : 0;
        while (job != nullptr) {
            worker.seen_posted = posted_count_;
            worker.seen_ended = ended_;
            lock.unlock();
            std::size_t next_slot = 0;
            job = help(*job, slot, worker, lock, next_slot);
            if (job != nullptr) {
                slot = next_slot;
            } else {
                job = pick(nullptr);
                slot = job != nullptr ? attach(*job) : 0;
            }
        }
        if (stopping_) {
            break;
        }
        worker.woken = false;
        idle_.push_back(&worker);
        const auto woken = [&] { return worker.woken || stopping_; };
        if (worker.scratch.empty()) {
            worker.wake.wait(lock, woken);
        } else {
            // The working memory goes back once a loop called from outside the pool has ended
            // since the worker took work (the run it served is over, or at least a part of it),
            // or after a while without work.
            const auto run_over = [&] { return ended_ != worker.seen_ended; };
            bool release = run_over();
            if (!release) {
                ++idle_holding_;
                release = !worker.wake.wait_for(lock, release_after_, [&] {
                    return woken() || run_over();
                }) || run_over();
                --idle_holding_;
            }
            if (release && pick(nullptr) == nullptr && !stopping_) {
                lock.unlock();
                worker.release_scratch();
                lock.lock();
            }
        }
        // Still listed unless post woke it.
        const auto listed = std::find(idle_.begin(), idle_.end(), &worker);
        if (listed != idle_.end()) {
            idle_.erase(listed);
        }
    }
    lock.unlock();
    worker.release_scratch();
    this_worker = nullptr;
}

void WorkerPool::run(std::size_t count, std::size_t block_size, const ExecutionContext& context,
                     const Body& body) {
    if (block_size == 0) {
        throw std::invalid_argument("parallel_for: the block size must be at least 1");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const std::size_t blocks = count / block_size + (count % block_size != 0 ? 1 : 0);
    if (blocks == 0) {
        return;
    }
    const std::size_t want = std::min(slot_count(count, block_size, context) - 1, most_workers_);

    Job job(count, block_size, blocks, want, context, body);
    bool posted = false;
    double reported = 0.0;
    {
        const Running running;
        posted = want > 0 && post(job);
        job.run_blocks(
            0, [] { return false; },
            [&](std::size_t finished) {
                reported = static_cast<double>(finished) / static_cast<double>(blocks);
                context.report_progress(reported);
            });
        if (posted) {
            retire(job);
        }
    }
    if (posted) {
        loop_ended();
    }
    // The helpers' writes are visible here: they detached under the mutex retire took.

    if (job.error) {
        std::rethrow_exception(job.error);
    }
    if (job.done.load(std::memory_order_relaxed) != blocks) {
        throw ProcessCancelled();
    }
    // The helpers may have done the last blocks.
    if (reported < 1.0) {
        context.report_progress(1.0);
    }
}

void WorkerPool::loop_ended() {
    if (this_worker != nullptr || loops_running != 0) {
        return;
    }
    const std::lock_guard lock(mutex_);
    ++ended_;
    if (idle_holding_ > 0) {
        for (Worker* const sleeping : idle_) {
            sleeping->wake.notify_one();
        }
    }
}

namespace {

const ExecutionContext& task_context() {
    static const ExecutionContext context;
    return context;
}

} // namespace

ParallelTask::ParallelTask(std::function<void()> work)
    : ParallelTask(std::move(work), WorkerPool::process_pool()) {}

ParallelTask::ParallelTask(std::function<void()> work, WorkerPool& pool)
    : pool_(pool), work_(std::move(work)),
      body_([this](std::size_t, std::size_t, std::size_t) { work_(); }) {
    job_ = std::make_unique<WorkerPool::Job>(1, 1, 1, pool_.most_workers_ > 0 ? 1 : 0,
                                             task_context(), body_);
    listed_ = job_->want > 0 && pool_.post(*job_);
}

ParallelTask::~ParallelTask() { finish(); }

void ParallelTask::finish() noexcept {
    if (finished_) {
        return;
    }
    finished_ = true;
    // Runs the work here unless a worker has taken it.
    job_->run_blocks(0, [] { return false; }, [](std::size_t) {});
    if (listed_) {
        pool_.retire(*job_);
        pool_.loop_ended();
    }
}

void ParallelTask::wait() {
    finish();
    if (job_->error) {
        std::rethrow_exception(std::exchange(job_->error, nullptr));
    }
}

ScratchBuffer::ScratchBuffer(const ScratchSite& site, std::size_t bytes) : size_(bytes) {
    if (bytes == 0) {
        return;
    }
    WorkerPool::Worker* const worker = this_worker;
    if (worker != nullptr && bytes > 0) {
        auto& held = worker->scratch;
        auto found = std::find_if(held.begin(), held.end(),
                                  [&](const auto& entry) { return entry.site == &site; });
        std::size_t others = 0;
        for (const auto& entry : held) {
            others += entry.site != &site ? entry.size : 0;
        }
        if ((found == held.end() || !found->in_use) && others + bytes <= most_scratch_bytes) {
            if (found == held.end()) {
                held.push_back({&site, nullptr, 0, false});
                found = held.end() - 1;
            }
            if (found->size < bytes) {
                found->data.reset();
                found->size = 0;
                worker->scratch_bytes.store(others, std::memory_order_relaxed);
                found->data = std::make_unique_for_overwrite<std::byte[]>(bytes);
                found->size = bytes;
                worker->scratch_bytes.store(others + bytes, std::memory_order_relaxed);
            }
            found->in_use = true;
            data_ = found->data.get();
            held_index_ = static_cast<std::size_t>(found - held.begin());
            return;
        }
    }
    owned_ = std::make_unique_for_overwrite<std::byte[]>(bytes);
    data_ = owned_.get();
}

ScratchBuffer::~ScratchBuffer() {
    if (!owned_ && data_ != nullptr) {
        // Entries are removed only while the worker is idle, when no buffer of it lives.
        this_worker->scratch[held_index_].in_use = false;
    }
}

std::size_t ScratchBuffer::held_by_this_thread() noexcept {
    std::size_t bytes = 0;
    if (this_worker != nullptr) {
        for (const auto& held : this_worker->scratch) {
            bytes += held.size;
        }
    }
    return bytes;
}

} // namespace starbench::detail
