// SPDX-License-Identifier: GPL-3.0-or-later

// configure_memory_allocator: working blocks that worker threads hold for a moment go back to the
// system when freed, rather than staying with the threads' arenas, also for the kept workers of a
// pool and over several integrations in one process. Measured with the allocator's own accounting
// (mallinfo2: the free bytes it keeps), which neither the load of the machine nor the pages the
// system chooses to keep change.

#include "frame_test_support.h"
#include "process/worker_pool.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/integration.h>
#include <starbench/memory_allocator.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define STARBENCH_TEST_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define STARBENCH_TEST_SANITIZED 1
#endif
#endif

namespace {

#if defined(__GLIBC__) && !defined(STARBENCH_TEST_SANITIZED)
constexpr bool glibc_accounting = true;

/// The free bytes the allocator keeps in its arenas.
std::size_t kept_free_bytes() { return mallinfo2().fordblks; }
#else
constexpr bool glibc_accounting = false;

std::size_t kept_free_bytes() { return 0; }
#endif

constexpr std::size_t mib = std::size_t{1} << 20U;

/// Where a block's address goes, so that the compiler keeps its allocation.
std::atomic<void*> escape{nullptr};

/// Allocates a block of the size on the calling thread, writes every byte and frees it.
void hold_for_a_moment(std::size_t bytes) {
    auto block = std::make_unique_for_overwrite<char[]>(bytes);
    std::memset(block.get(), 1, bytes);
    escape.store(block.get());
}

} // namespace

TEST_CASE("Blocks held for a moment by worker threads are not kept by the allocator", "[memory]") {
    const bool configured = starbench::configure_memory_allocator();
    if (!glibc_accounting) {
        SKIP("only with the GNU C library and without a sanitizer, whose allocator is measured");
    }
    REQUIRE(configured);
    // Without fixed thresholds the GNU C library would raise them when this mapped block is freed,
    // and every block below its size would come from the arenas afterwards.
    hold_for_a_moment(24 * mib);
    const std::size_t before = kept_free_bytes();
    constexpr std::size_t threads = 8;
    for (int round = 0; round < 3; ++round) {
        std::vector<std::thread> workers;
        for (std::size_t t = 0; t < threads; ++t) {
            workers.emplace_back([] { hold_for_a_moment(16 * mib); });
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
    }
    const std::size_t after = kept_free_bytes();
    CAPTURE(before, after);
    // Without the fixed thresholds each thread's arena keeps its 16 MiB (128 MiB in all).
    CHECK(after <= before + 16 * mib);
}

TEST_CASE("Workers of a pool keep no working plane that they asked for first", "[memory][pool]") {
    const bool configured = starbench::configure_memory_allocator();
    if (!glibc_accounting) {
        SKIP("only with the GNU C library and without a sanitizer, whose allocator is measured");
    }
    REQUIRE(configured);
    hold_for_a_moment(24 * mib);
    const std::size_t before = kept_free_bytes();
    {
        // New workers, whose first block takes a working plane at once and then a small block
        // that outlives it (as the measurement of a frame takes its rows after its samples): a
        // plane taken from an arena made for it would stay there, below the small block.
        constexpr std::size_t workers = 8;
        starbench::detail::WorkerPool pool(workers);
        starbench::ExecutionContext context;
        context.thread_limit = workers + 1;
        std::vector<std::unique_ptr<char[]>> small(64);
        pool.run(small.size(), 1, context, [&](std::size_t, std::size_t begin, std::size_t) {
            auto plane = std::make_unique_for_overwrite<char[]>(16 * mib);
            std::memset(plane.get(), 1, 16 * mib);
            escape.store(plane.get());
            small[begin] = std::make_unique<char[]>(64);
        });
        const std::size_t after = kept_free_bytes();
        CAPTURE(before, after, pool.worker_count());
        CHECK(after <= before + 16 * mib);
    }
}

TEST_CASE("Integrations in one process leave no working planes with the allocator",
          "[memory][integration]") {
    const bool configured = starbench::configure_memory_allocator();
    if (!glibc_accounting) {
        SKIP("only with the GNU C library and without a sanitizer, whose allocator is measured");
    }
    REQUIRE(configured);
    // Frames large enough for working planes of 16 MiB: the statistics and the noise of a frame
    // are measured on 2^21 and 2^22 samples.
    constexpr std::size_t width = 2048;
    constexpr std::size_t height = 2048;
    constexpr std::size_t frames = 5;
    const std::filesystem::path folder = starbench::test::fresh_directory("memory_allocator");
    std::vector<std::filesystem::path> paths;
    std::mt19937 random(7);
    std::normal_distribution<float> noise(0.1F, 0.01F);
    for (std::size_t k = 0; k < frames; ++k) {
        starbench::Image frame = starbench::Image::uninitialized(width, height, 1);
        for (float& sample : frame.plane(0)) {
            sample = noise(random);
        }
        paths.push_back(
            starbench::test::save_frame(frame, folder / ("frame_" + std::to_string(k) + ".fits")));
    }
    starbench::IntegrationOptions options;
    options.temporary_directory = folder;
    starbench::ExecutionContext context;
    context.thread_limit = 8;

    const std::size_t before = kept_free_bytes();
    std::size_t most = 0;
    for (int run = 0; run < 4; ++run) {
        const starbench::Integration result = starbench::integrate_frames(paths, options, context);
        REQUIRE(result.image.width() == width);
        const std::size_t kept = kept_free_bytes();
        most = kept > most ? kept : most;
    }
    CAPTURE(before, most);
    // Without the fixed thresholds the arenas of the 8 threads and of the threads that read the
    // next strip keep working planes of 16 MiB, well beyond this bound.
    CHECK(most <= before + 64 * mib);
    std::filesystem::remove_all(folder);
}
