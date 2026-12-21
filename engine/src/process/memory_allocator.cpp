// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/memory_allocator.h>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace starbench {

bool configure_memory_allocator() noexcept {
#if defined(__GLIBC__)
    // Setting either threshold stops the allocator from raising both by itself (mallopt(3)). The
    // trim threshold is above the library's default of 128 KiB so that the buffers of up to 1 MiB
    // that the readers take and free for each call stay with their arenas instead of being
    // returned and faulted in again each time.
    const bool mapping =
        mallopt(M_MMAP_THRESHOLD, static_cast<int>(allocator_mapping_threshold)) == 1;
    const bool trim = mallopt(M_TRIM_THRESHOLD, static_cast<int>(allocator_trim_threshold)) == 1;
    return mapping && trim;
#else
    return false;
#endif
}

} // namespace starbench
