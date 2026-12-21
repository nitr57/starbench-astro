// SPDX-License-Identifier: GPL-3.0-or-later

// The parallel loop helper of the engine (internal interface).

#include "process/parallel.h"

#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::ProcessCancelled;
using starbench::detail::parallel_for;

namespace {

ExecutionContext with_threads(unsigned threads) {
    ExecutionContext context;
    context.thread_limit = threads;
    return context;
}

} // namespace

TEST_CASE("parallel_for covers every index exactly once", "[parallel]") {
    const std::size_t count = GENERATE(as<std::size_t>{}, 0, 1, 7, 64, 65, 1000, 100003);
    const std::size_t block_size = GENERATE(as<std::size_t>{}, 1, 3, 64, 4096);
    const unsigned threads = GENERATE(1U, 2U, 5U, 0U);
    CAPTURE(count, block_size, threads);

    const auto hits = std::make_unique<std::atomic<int>[]>(count + 1);
    std::atomic<std::size_t> bad_blocks{0};
    parallel_for(count, block_size, with_threads(threads), [&](std::size_t begin, std::size_t end) {
        // Blocks are aligned to the block size and never empty.
        if (begin % block_size != 0 || end <= begin || end - begin > block_size ||
            (end - begin < block_size && end != count)) {
            ++bad_blocks;
        }
        for (std::size_t i = begin; i < end; ++i) {
            ++hits[i];
        }
    });
    CHECK(bad_blocks == 0);
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < count; ++i) {
        wrong += hits[i] == 1 ? std::size_t{0} : std::size_t{1};
    }
    CHECK(wrong == 0);
}

TEST_CASE("parallel_for uses at most the allowed number of threads", "[parallel]") {
    const unsigned limit = GENERATE(1U, 2U, 3U, 8U);
    CAPTURE(limit);
    std::mutex mutex;
    std::set<std::thread::id> ids;
    std::atomic<int> running{0};
    std::atomic<int> most_running{0};
    parallel_for(400, 1, with_threads(limit), [&](std::size_t, std::size_t) {
        const int now = ++running;
        int seen = most_running.load();
        while (now > seen && !most_running.compare_exchange_weak(seen, now)) {
        }
        {
            const std::lock_guard lock(mutex);
            ids.insert(std::this_thread::get_id());
        }
        std::this_thread::yield();
        --running;
    });
    CHECK(ids.size() <= limit);
    CHECK(most_running <= static_cast<int>(limit));
    if (limit == 1) {
        CHECK(ids == std::set<std::thread::id>{std::this_thread::get_id()});
    }
}

TEST_CASE("parallel_for with thread limit 0 uses one thread per core", "[parallel]") {
    const ExecutionContext context;
    const unsigned cores = std::thread::hardware_concurrency();
    CHECK(context.thread_count() == (cores == 0 ? 1U : cores));
    CHECK(with_threads(3).thread_count() == 3);
}

TEST_CASE("parallel_for passes the first exception to the caller", "[parallel]") {
    const unsigned threads = GENERATE(1U, 4U);
    CAPTURE(threads);
    std::atomic<std::size_t> calls{0};
    std::atomic<bool> failed{false};
    CHECK_THROWS_AS(parallel_for(1000, 1, with_threads(threads),
                                 [&](std::size_t begin, std::size_t) {
                                     ++calls;
                                     if (begin == 10) {
                                         failed = true;
                                         throw std::runtime_error("block 10 failed");
                                     }
                                     // Later blocks run only after the failure and slowly, so
                                     // that the other threads cannot finish the range first.
                                     if (begin > 10) {
                                         while (!failed) {
                                             std::this_thread::yield();
                                         }
                                         std::this_thread::sleep_for(std::chrono::milliseconds(2));
                                     }
                                 }),
                    std::runtime_error);
    // No new blocks are started after the failure; running ones finish.
    CHECK(calls < 1000);
    if (threads == 1) {
        CHECK(calls == 11);
    }

    // Every block failing: exactly one exception arrives.
    try {
        parallel_for(1000, 1, with_threads(threads),
                     [](std::size_t, std::size_t) { throw std::logic_error("failed"); });
        FAIL("no exception");
    } catch (const std::logic_error& error) {
        CHECK(std::string(error.what()) == "failed");
    }
}

TEST_CASE("parallel_for stops when cancelled", "[parallel]") {
    SECTION("before the start") {
        std::atomic<bool> cancel{true};
        ExecutionContext context;
        context.cancel = &cancel;
        bool called = false;
        CHECK_THROWS_AS(
            parallel_for(100, 1, context, [&](std::size_t, std::size_t) { called = true; }),
            ProcessCancelled);
        CHECK_FALSE(called);
    }

    SECTION("while running") {
        const unsigned threads = GENERATE(1U, 4U, 0U);
        CAPTURE(threads);
        std::atomic<bool> cancel{false};
        ExecutionContext context = with_threads(threads);
        context.cancel = &cancel;
        std::atomic<std::size_t> calls{0};
        CHECK_THROWS_AS(parallel_for(100000, 1, context,
                                     [&](std::size_t begin, std::size_t) {
                                         ++calls;
                                         if (begin == 5) {
                                             cancel = true;
                                         }
                                         // Later blocks wait for the request, so each thread
                                         // sees it before taking another block.
                                         while (begin > 5 && !cancel) {
                                             std::this_thread::yield();
                                         }
                                     }),
                        ProcessCancelled);
        // Blocks 0 to 5, and at most one more per thread.
        CHECK(calls <= 6 + context.thread_count());
        if (threads == 1) {
            CHECK(calls == 6);
        }
    }

    SECTION("after the last block: no exception") {
        std::atomic<bool> cancel{false};
        ExecutionContext context = with_threads(1);
        context.cancel = &cancel;
        CHECK_NOTHROW(parallel_for(10, 1, context, [&](std::size_t begin, std::size_t) {
            if (begin == 9) {
                cancel = true;
            }
        }));
    }
}

TEST_CASE("parallel_for reports rising progress from the calling thread", "[parallel]") {
    const unsigned threads = GENERATE(1U, 4U);
    CAPTURE(threads);
    std::vector<double> fractions;
    bool other_thread = false;
    const auto caller = std::this_thread::get_id();
    ExecutionContext context = with_threads(threads);
    context.progress = [&](double fraction) {
        fractions.push_back(fraction);
        other_thread = other_thread || std::this_thread::get_id() != caller;
    };
    parallel_for(1000, 10, context, [](std::size_t, std::size_t) { std::this_thread::yield(); });
    CHECK_FALSE(other_thread);
    REQUIRE_FALSE(fractions.empty());
    bool rising = true;
    for (std::size_t i = 1; i < fractions.size(); ++i) {
        rising = rising && fractions[i] > fractions[i - 1];
    }
    CHECK(rising);
    CHECK(fractions.front() > 0.0);
    CHECK(fractions.back() == 1.0);
    if (threads == 1) {
        CHECK(fractions.size() == 100);
    }
}

TEST_CASE("parallel_for rejects a block size of 0", "[parallel]") {
    CHECK_THROWS_AS(parallel_for(10, 0, {}, [](std::size_t, std::size_t) {}),
                    std::invalid_argument);
}

TEST_CASE("a part of the execution context maps its progress into a sub-range", "[parallel]") {
    std::atomic<bool> cancel{false};
    std::vector<double> fractions;
    ExecutionContext whole = with_threads(3);
    whole.cancel = &cancel;
    whole.progress = [&](double fraction) { fractions.push_back(fraction); };

    const ExecutionContext first = whole.part(0.0, 0.3);
    const ExecutionContext second = whole.part(0.3, 1.0);
    CHECK(first.thread_limit == 3);
    CHECK(first.cancel == &cancel);
    first.report_progress(0.0);
    first.report_progress(0.5);
    first.report_progress(1.0);
    second.report_progress(0.5);
    second.report_progress(1.0);
    REQUIRE(fractions.size() == 5);
    CHECK(fractions[0] == 0.0);
    CHECK_THAT(fractions[1], WithinAbs(0.15, 1e-15));
    CHECK(fractions[2] == 0.3); // exactly the end
    CHECK_THAT(fractions[3], WithinAbs(0.65, 1e-15));
    CHECK(fractions[4] == 1.0);

    // Parts of parts, and fractions that never step backwards at the end of a range.
    fractions.clear();
    const ExecutionContext nested = whole.part(0.1, 0.7).part(0.5, 1.0);
    for (int i = 0; i <= 1000; ++i) {
        nested.report_progress(i / 1000.0);
    }
    CHECK_THAT(fractions.front(), WithinAbs(0.4, 1e-15));
    CHECK(fractions.back() == 0.7);
    bool rising = true;
    for (std::size_t i = 1; i < fractions.size(); ++i) {
        rising = rising && fractions[i] >= fractions[i - 1] && fractions[i] <= 0.7;
    }
    CHECK(rising);

    // Without a progress callback, a part has none either.
    CHECK_FALSE(with_threads(2).part(0.2, 0.4).progress);
}
