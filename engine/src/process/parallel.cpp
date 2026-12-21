// SPDX-License-Identifier: GPL-3.0-or-later

#include "process/parallel.h"

#include "process/worker_pool.h"

namespace starbench::detail {

void parallel_for(std::size_t count, std::size_t block_size, const ExecutionContext& context,
                  const std::function<void(std::size_t begin, std::size_t end)>& body) {
    WorkerPool::process_pool().run(
        count, block_size, context,
        [&body](std::size_t, std::size_t begin, std::size_t end) { body(begin, end); });
}

void parallel_for_slots(
    std::size_t count, std::size_t block_size, const ExecutionContext& context,
    const std::function<void(std::size_t slot, std::size_t begin, std::size_t end)>& body) {
    WorkerPool::process_pool().run(count, block_size, context, body);
}

std::size_t parallel_slot_count(std::size_t count, std::size_t block_size,
                                const ExecutionContext& context) noexcept {
    return WorkerPool::slot_count(count, block_size, context);
}

} // namespace starbench::detail
