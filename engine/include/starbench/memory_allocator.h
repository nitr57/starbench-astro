// SPDX-License-Identifier: GPL-3.0-or-later

// How the C library's allocator gives freed memory back to the system in a program that runs many
// integrations, calibrations and processes one after the other (docs/developer/compute-layer.md,
// "Memory over a long session").

#pragma once

#include <cstddef>

namespace starbench {

/// Blocks of at least this many bytes are mapped from the system on their own and returned to it
/// when freed, after configure_memory_allocator.
inline constexpr std::size_t allocator_mapping_threshold = std::size_t{4} << 20U;

/// Free memory at the end of an arena of the allocator beyond this many bytes is returned to the
/// system, after configure_memory_allocator.
inline constexpr std::size_t allocator_trim_threshold = std::size_t{1} << 20U;

/// Fixes the two thresholds above in the C library's allocator, for the whole process.
///
/// Without it, the GNU C library raises both each time a mapped block is freed, up to 32 and
/// 64 MiB: from then on blocks of up to 32 MiB come from the arenas of the threads, and an arena
/// keeps up to 64 MiB of free memory at its end. A worker thread that holds a working plane of
/// 16 MiB for a moment then leaves those 16 MiB resident in its arena. The engine's loops start
/// their threads anew, which take the arenas in another order each time, so over the first runs
/// nearly every arena comes to hold the most its threads ever held, and there are up to two
/// arenas per processor thread (the threads that read a strip run while those that combine the
/// one before do). malloc_trim does not release the end of an arena other than the first, and
/// the end of a thread does not release its arena either.
///
/// Call once at the start of a program, before other threads allocate. Changes no result, only
/// where memory comes from. Returns whether the thresholds were set: true with the GNU C library,
/// false with other C libraries, which have their own rules and are left as they are.
bool configure_memory_allocator() noexcept;

} // namespace starbench
