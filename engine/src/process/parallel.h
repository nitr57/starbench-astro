// SPDX-License-Identifier: GPL-3.0-or-later

// A parallel loop over an index range for the CPU implementations of processes.

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <functional>

namespace starbench::detail {

/// Calls body(begin, end) once for every block of the index range [0, count) and returns when all
/// blocks are done.
///
/// The range is split into consecutive blocks of block_size indices (the last block may be
/// shorter). The split depends only on count and block_size, never on the number of threads, so a
/// body that computes each index from its inputs alone gives the same result with any number of
/// threads. Blocks are handed out one at a time to at most context.thread_count() threads, the
/// calling thread among them; the order in which blocks run is not defined. The other threads are
/// workers of the process's pool (process/worker_pool.h), which are started once and kept, at most
/// one fewer than the processor has threads: a limit above that runs on that many. Loops that run
/// at once, from several threads or nested in a block of another loop, share the workers; the
/// calling thread always takes part, so a loop never waits for a free worker.
///
/// Progress is reported through context.progress as the fraction of blocks done, from the calling
/// thread only, after each block that thread did and once more with 1 at the end if the last
/// report was below 1.
///
/// Before each block the cancellation flag is polled. If it is set, no further block is started;
/// once the running blocks have finished, ProcessCancelled is thrown (unless every block was done
/// already). If body throws, no further block is started and, once the running blocks have
/// finished, the first exception is rethrown to the caller. If a worker cannot be started, the
/// loop runs on the threads there are.
///
/// Throws std::invalid_argument if block_size is 0.
void parallel_for(std::size_t count, std::size_t block_size, const ExecutionContext& context,
                  const std::function<void(std::size_t begin, std::size_t end)>& body);

/// As parallel_for, with body(slot, begin, end): slot numbers the threads that work on the loop
/// at once, from 0 (the calling thread) to parallel_slot_count(count, block_size, context) - 1, and
/// no two blocks that run at the same time have the same slot. For working memory that a run makes
/// once per slot, at most as much as the loop's threads would hold at once, and that the blocks
/// reuse instead of allocating their own.
void parallel_for_slots(
    std::size_t count, std::size_t block_size, const ExecutionContext& context,
    const std::function<void(std::size_t slot, std::size_t begin, std::size_t end)>& body);

/// The slots of parallel_for_slots: the number of blocks or context.thread_count(), whichever is
/// smaller, at least 1.
[[nodiscard]] std::size_t parallel_slot_count(std::size_t count, std::size_t block_size,
                                              const ExecutionContext& context) noexcept;

} // namespace starbench::detail
