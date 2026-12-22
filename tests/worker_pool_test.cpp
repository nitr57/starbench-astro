// SPDX-License-Identifier: GPL-3.0-or-later

// The pool of worker threads behind the engine's parallel loops (internal interface): nested
// loops, loops from several threads at once, slots, tasks, working memory and the end of a pool.

#include "process/parallel.h"
#include "process/worker_pool.h"

#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::ProcessCancelled;
using starbench::detail::parallel_for;
using starbench::detail::parallel_for_slots;
using starbench::detail::parallel_slot_count;
using starbench::detail::ParallelTask;
using starbench::detail::ScratchBuffer;
using starbench::detail::ScratchSite;
using starbench::detail::WorkerPool;

namespace {

ExecutionContext with_threads(unsigned threads) {
    ExecutionContext context;
    context.thread_limit = threads;
    return context;
}

/// The threads of the process, where the system says (0 elsewhere). Threads of other tests may
/// still be leaving it, so the tests check that it does not grow rather than that it is equal.
std::size_t process_threads() {
#if defined(__linux__)
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.rfind("Threads:", 0) == 0) {
            return std::stoul(line.substr(8));
        }
    }
#endif
    return 0;
}

/// Waits until done() is true, for at most a minute (a failure rather than a test that hangs).
template <typename Done> bool eventually(const Done& done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(1);
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

/// Thread ids seen by the blocks of a loop.
struct Seen {
    std::mutex mutex;
    std::set<std::thread::id> ids;
    void add() {
        const std::lock_guard lock(mutex);
        ids.insert(std::this_thread::get_id());
    }
    std::size_t size() {
        const std::lock_guard lock(mutex);
        return ids.size();
    }
};

const ScratchSite test_site{"worker pool test"};

} // namespace

TEST_CASE("Nested loops cover every index once, with no more threads than the pool's",
          "[parallel][pool]") {
    const unsigned outer_threads = GENERATE(1U, 3U, 0U);
    const unsigned inner_threads = GENERATE(1U, 4U, 0U);
    CAPTURE(outer_threads, inner_threads);
    constexpr std::size_t outer = 40;
    constexpr std::size_t inner = 500;
    const auto hits = std::make_unique<std::atomic<int>[]>(outer * inner);
    Seen seen;
    parallel_for(outer, 1, with_threads(outer_threads), [&](std::size_t begin, std::size_t end) {
        for (std::size_t o = begin; o < end; ++o) {
            parallel_for(inner, 7, with_threads(inner_threads),
                         [&](std::size_t first, std::size_t last) {
                             seen.add();
                             for (std::size_t i = first; i < last; ++i) {
                                 ++hits[o * inner + i];
                             }
                         });
        }
    });
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < outer * inner; ++i) {
        wrong += hits[i] == 1 ? 0U : 1U;
    }
    CHECK(wrong == 0);
    const WorkerPool& pool = WorkerPool::process_pool();
    CHECK(pool.worker_count() <= pool.most_workers());
    CHECK(seen.size() <= pool.most_workers() + 1);
}

TEST_CASE("Loops nested three deep in a small pool finish", "[parallel][pool]") {
    // More loops waiting for their blocks than the pool has workers: each runs on its caller.
    WorkerPool pool(2);
    std::atomic<std::size_t> leaves{0};
    const ExecutionContext context = with_threads(8);
    pool.run(8, 1, context, [&](std::size_t, std::size_t, std::size_t) {
        pool.run(8, 1, context, [&](std::size_t, std::size_t, std::size_t) {
            pool.run(8, 1, context, [&](std::size_t, std::size_t begin, std::size_t end) {
                leaves += end - begin;
            });
        });
    });
    CHECK(leaves == 512);
    CHECK(pool.worker_count() <= 2);
}

TEST_CASE("Loops from several threads at once all finish and share the workers",
          "[parallel][pool]") {
    constexpr std::size_t callers = 6;
    constexpr std::size_t loops = 50;
    std::vector<std::thread> threads;
    std::atomic<std::size_t> total{0};
    for (std::size_t t = 0; t < callers; ++t) {
        threads.emplace_back([&, t] {
            for (std::size_t loop = 0; loop < loops; ++loop) {
                parallel_for(1000 + t, 3, with_threads(t % 2 == 0 ? 0U : 5U),
                             [&](std::size_t begin, std::size_t end) { total += end - begin; });
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    std::size_t expected = 0;
    for (std::size_t t = 0; t < callers; ++t) {
        expected += loops * (1000 + t);
    }
    CHECK(total == expected);
}

TEST_CASE("A loop is not held up by another that keeps every worker busy", "[parallel][pool]") {
    WorkerPool pool(4);
    std::atomic<bool> second_done{false};
    std::atomic<bool> stalled{false};
    std::thread first([&] {
        // Every block waits until the second loop has finished.
        pool.run(64, 1, with_threads(8), [&](std::size_t, std::size_t, std::size_t) {
            if (!eventually([&] { return second_done.load(); })) {
                stalled = true;
            }
        });
    });
    // The second loop's calling thread does its blocks even when no worker is free.
    std::atomic<std::size_t> blocks{0};
    pool.run(100, 1, with_threads(8), [&](std::size_t, std::size_t, std::size_t) { ++blocks; });
    second_done = true;
    first.join();
    CHECK(blocks == 100);
    CHECK_FALSE(stalled);
}

TEST_CASE("Workers of a busy loop move to a loop that starts after it", "[parallel][pool]") {
    WorkerPool pool(4);
    std::atomic<bool> cancel{false};
    ExecutionContext busy = with_threads(5);
    busy.cancel = &cancel;
    // Checked on this thread: Catch2's assertions are for one thread.
    std::atomic<bool> first_cancelled{false};
    std::thread first([&] {
        // Short blocks without end until cancelled.
        try {
            pool.run(std::size_t{1} << 40U, 1, busy,
                     [](std::size_t, std::size_t, std::size_t) { std::this_thread::yield(); });
        } catch (const ProcessCancelled&) {
            first_cancelled = true;
        }
    });
    const bool workers_started = eventually([&] { return pool.worker_count() == 4; });
    if (!workers_started) {
        // The thread is joined before the assertion fails.
        cancel = true;
        first.join();
    }
    REQUIRE(workers_started);
    // The second loop's first block waits until a block of the loop runs on a worker: only a
    // worker that left the first loop can do that.
    const auto caller = std::this_thread::get_id();
    std::atomic<bool> helped{false};
    std::atomic<bool> stalled{false};
    pool.run(32, 1, with_threads(5), [&](std::size_t, std::size_t begin, std::size_t) {
        if (std::this_thread::get_id() != caller) {
            helped = true;
        }
        if (begin == 0 && !eventually([&] { return helped.load(); })) {
            stalled = true;
        }
    });
    cancel = true;
    first.join();
    CHECK(first_cancelled);
    CHECK(helped);
    CHECK_FALSE(stalled);
}

TEST_CASE("Thread limits of 1 and above the processor's threads", "[parallel][pool]") {
    SECTION("1: the calling thread only, without the pool") {
        Seen seen;
        parallel_for(1000, 1, with_threads(1), [&](std::size_t, std::size_t) { seen.add(); });
        CHECK(seen.size() == 1);
    }
    SECTION("above the processor: at most the pool's workers and the caller") {
        const unsigned cores = std::max(std::thread::hardware_concurrency(), 1U);
        Seen seen;
        std::atomic<std::size_t> covered{0};
        parallel_for(100000, 1, with_threads(4 * cores + 3),
                     [&](std::size_t begin, std::size_t end) {
                         seen.add();
                         covered += end - begin;
                     });
        CHECK(covered == 100000);
        CHECK(seen.size() <= WorkerPool::process_pool().most_workers() + 1);
        CHECK(WorkerPool::process_pool().most_workers() + 1 == cores);
    }
}

TEST_CASE("The pool keeps its threads over many loops", "[parallel][pool]") {
    parallel_for(10000, 1, {}, [](std::size_t, std::size_t) {});
    const std::size_t workers = WorkerPool::process_pool().worker_count();
    const std::size_t threads = process_threads();
    for (int loop = 0; loop < 2000; ++loop) {
        parallel_for(256, 1, with_threads(loop % 2 == 0 ? 0U : 3U),
                     [](std::size_t, std::size_t) {});
    }
    CHECK(WorkerPool::process_pool().worker_count() == workers);
    CHECK(process_threads() <= threads);
}

TEST_CASE("The end of a pool joins its workers", "[parallel][pool]") {
    const std::size_t before = process_threads();
    {
        WorkerPool pool(3);
        std::atomic<std::size_t> covered{0};
        for (int loop = 0; loop < 20; ++loop) {
            pool.run(
                1000, 1, with_threads(4),
                [&](std::size_t, std::size_t begin, std::size_t end) { covered += end - begin; });
        }
        CHECK(covered == 20000);
        CHECK(pool.worker_count() == 3);
        if (before > 0) {
            CHECK(process_threads() <= before + 3);
        }
    }
    // A joined thread can be listed for a moment after it has ended.
    CHECK(eventually([&] { return process_threads() <= before; }));
}

TEST_CASE("Slots number the threads of a loop at once", "[parallel][pool]") {
    const unsigned threads = GENERATE(1U, 2U, 5U, 0U);
    CAPTURE(threads);
    const ExecutionContext context = with_threads(threads);
    const std::size_t slots = parallel_slot_count(5000, 3, context);
    CHECK(slots == std::min<std::size_t>(1667, context.thread_count()));
    CHECK(parallel_slot_count(5, 3, context) == std::min<std::size_t>(2, context.thread_count()));
    CHECK(parallel_slot_count(0, 3, context) == 1);
    const auto busy = std::make_unique<std::atomic<int>[]>(slots);
    std::atomic<std::size_t> clashes{0};
    std::atomic<std::size_t> outside{0};
    std::atomic<std::size_t> covered{0};
    const auto caller = std::this_thread::get_id();
    std::atomic<std::size_t> caller_not_zero{0};
    parallel_for_slots(5000, 3, context, [&](std::size_t slot, std::size_t begin, std::size_t end) {
        if (slot >= slots) {
            ++outside;
            return;
        }
        if (busy[slot].fetch_add(1) != 0) {
            ++clashes;
        }
        if ((std::this_thread::get_id() == caller) != (slot == 0)) {
            ++caller_not_zero;
        }
        std::this_thread::yield();
        covered += end - begin;
        busy[slot].fetch_sub(1);
    });
    CHECK(outside == 0);
    CHECK(clashes == 0);
    CHECK(caller_not_zero == 0);
    CHECK(covered == 5000);
}

TEST_CASE("Exceptions and cancellation of loops on the pool reach their callers",
          "[parallel][pool]") {
    WorkerPool pool(3);
    SECTION("the first exception, while other loops go on") {
        std::atomic<std::size_t> other{0};
        std::thread beside([&] {
            pool.run(
                20000, 1, with_threads(4),
                [&](std::size_t, std::size_t begin, std::size_t end) { other += end - begin; });
        });
        CHECK_THROWS_AS(pool.run(1000, 1, with_threads(4),
                                 [](std::size_t, std::size_t begin, std::size_t) {
                                     if (begin == 17) {
                                         throw std::runtime_error("block 17");
                                     }
                                 }),
                        std::runtime_error);
        beside.join();
        CHECK(other == 20000);
    }
    SECTION("cancellation inside a nested loop") {
        std::atomic<bool> cancel{false};
        ExecutionContext context = with_threads(4);
        context.cancel = &cancel;
        std::atomic<std::size_t> calls{0};
        CHECK_THROWS_AS(pool.run(100, 1, context,
                                 [&](std::size_t, std::size_t begin, std::size_t) {
                                     pool.run(100, 1, context,
                                              [&](std::size_t, std::size_t first, std::size_t) {
                                                  ++calls;
                                                  if (begin == 3 && first == 5) {
                                                      cancel = true;
                                                  }
                                              });
                                 }),
                        ProcessCancelled);
        CHECK(calls < 100 * 100);
    }
}

TEST_CASE("A task runs on a worker or, if none takes it, on the thread that waits",
          "[parallel][pool]") {
    SECTION("on a worker of the pool") {
        WorkerPool pool(2);
        std::atomic<bool> ran{false};
        std::thread::id where;
        ParallelTask task(
            [&] {
                where = std::this_thread::get_id();
                ran = true;
            },
            pool);
        REQUIRE(eventually([&] { return ran.load(); }));
        task.wait();
        CHECK(where != std::this_thread::get_id());
    }
    SECTION("without workers: on the thread that waits") {
        WorkerPool pool(0);
        std::thread::id where;
        ParallelTask task([&] { where = std::this_thread::get_id(); }, pool);
        task.wait();
        CHECK(where == std::this_thread::get_id());
    }
    SECTION("its exception is rethrown by wait, dropped by the destructor") {
        WorkerPool pool(1);
        {
            ParallelTask task([] { throw std::runtime_error("task"); }, pool);
            CHECK_THROWS_AS(task.wait(), std::runtime_error);
        }
        {
            const ParallelTask dropped([] { throw std::runtime_error("dropped"); }, pool);
        }
    }
    SECTION("a task that runs a loop on the pool") {
        std::atomic<std::size_t> covered{0};
        ParallelTask task([&] {
            parallel_for(10000, 10, {},
                         [&](std::size_t begin, std::size_t end) { covered += end - begin; });
        });
        parallel_for(10000, 10, {}, [](std::size_t, std::size_t) {});
        task.wait();
        CHECK(covered == 10000);
    }
}

TEST_CASE("A worker's working memory is reused and released when it is idle", "[parallel][pool]") {
    WorkerPool pool(2, std::chrono::milliseconds(0));
    std::mutex mutex;
    std::set<const std::byte*> addresses;
    std::atomic<std::size_t> nested_distinct{0};
    const auto caller = std::this_thread::get_id();
    pool.run(2000, 1, with_threads(3), [&](std::size_t, std::size_t, std::size_t) {
        const ScratchBuffer buffer(test_site, 4096);
        buffer.data()[0] = std::byte{1};
        buffer.data()[4095] = std::byte{2};
        {
            // A second use of the same site while the first lasts gets memory of its own.
            const ScratchBuffer inner(test_site, 100);
            if (inner.data() != buffer.data()) {
                ++nested_distinct;
            }
        }
        if (std::this_thread::get_id() != caller) {
            const std::lock_guard lock(mutex);
            addresses.insert(buffer.data());
        }
    });
    CHECK(nested_distinct == 2000);
    // One buffer per worker for the site, used by all its blocks.
    CHECK(addresses.size() <= 2);
    // Released once the workers have nothing to do.
    CHECK(eventually([&] { return pool.scratch_bytes() == 0; }));
    // Not on a thread outside the pool.
    const ScratchBuffer here(test_site, 64);
    CHECK(ScratchBuffer::held_by_this_thread() == 0);
}

TEST_CASE("A worker keeps at most 2 MiB of working memory, until the loop ends",
          "[parallel][pool]") {
    static const ScratchSite other_site{"worker pool test, another place"};
    constexpr std::size_t mib = std::size_t{1} << 20U;
    WorkerPool pool(3, std::chrono::hours(1));
    std::atomic<std::size_t> most_held{0};
    std::atomic<std::size_t> uses{0};
    std::atomic<std::size_t> unlike{0};
    std::atomic<std::size_t> most_in_pool{0};
    const auto caller = std::this_thread::get_id();
    const std::vector<std::pair<const ScratchSite*, std::size_t>> asked{
        {&test_site, mib + mib / 2}, {&other_site, mib}, {&test_site, 3 * mib}};
    pool.run(400, 1, with_threads(4), [&](std::size_t, std::size_t begin, std::size_t) {
        // The caller can finish all blocks before a worker wakes. Leave work for a worker
        // until we have observed its retained buffer.
        if (begin == 0 && std::this_thread::get_id() == caller) {
            eventually([&] { return most_in_pool.load() > 0; });
        }
        for (const auto& [site, bytes] : asked) {
            const ScratchBuffer buffer(*site, bytes);
            buffer.data()[0] = std::byte{1};
            buffer.data()[bytes - 1] = std::byte{2};
            uses += buffer.size() == bytes ? 1 : 0;
            const std::size_t held = ScratchBuffer::held_by_this_thread();
            std::size_t seen = most_held.load();
            while (held > seen && !most_held.compare_exchange_weak(seen, held)) {
            }
            // On a worker the first use of the first place stays; the others do not fit beside
            // it and get memory of their own.
            if (std::this_thread::get_id() != caller && held != mib + mib / 2) {
                ++unlike;
            }
        }
        const std::size_t all = pool.scratch_bytes();
        std::size_t seen = most_in_pool.load();
        while (all > seen && !most_in_pool.compare_exchange_weak(seen, all)) {
        }
    });
    CHECK(uses == 1200);
    CHECK(unlike == 0);
    CHECK(most_held <= 2 * mib);
    CHECK(most_in_pool > 0);
    CHECK(most_in_pool <= pool.worker_count() * 2 * mib);
    // The loop was called from outside the pool: once it has ended, the workers release their
    // memory without waiting for the hour.
    CHECK(eventually([&] { return pool.scratch_bytes() == 0; }));
}

TEST_CASE("A worker keeps its working memory over the loops nested in one run",
          "[parallel][pool]") {
    WorkerPool pool(3, std::chrono::hours(1));
    std::mutex mutex;
    std::map<std::thread::id, std::set<const std::byte*>> addresses;
    const auto caller = std::this_thread::get_id();
    // Every block of the outer loop runs inner loops one after the other, as calibration runs
    // the filters of a frame; the end of an inner loop is not the end of the run, even where the
    // caller of the outer loop called it.
    // On a busy machine the caller may do a whole run before a worker wakes: such a run shows
    // nothing and is done again.
    for (int attempt = 0; attempt < 200 && addresses.empty(); ++attempt) {
        pool.run(4, 1, with_threads(4), [&](std::size_t, std::size_t, std::size_t) {
            for (int loop = 0; loop < 50; ++loop) {
                pool.run(16, 1, with_threads(4), [&](std::size_t, std::size_t, std::size_t) {
                    const ScratchBuffer buffer(test_site, 8192);
                    buffer.data()[8191] = std::byte{3};
                    if (std::this_thread::get_id() != caller) {
                        const std::lock_guard lock(mutex);
                        addresses[std::this_thread::get_id()].insert(buffer.data());
                    }
                });
            }
        });
    }
    REQUIRE_FALSE(addresses.empty());
    for (const auto& [thread, used] : addresses) {
        CHECK(used.size() == 1);
    }
    CHECK(eventually([&] { return pool.scratch_bytes() == 0; }));
}
