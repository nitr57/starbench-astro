<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Compute layer

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM docs/architecture.md 10485-10505 -->

- Every process has a CPU implementation first. It is the reference.
- GPU implementations use **native Vulkan** behind a thin backend interface of Starbench's own
  (`starbench/gpu.h`, described below). No Vulkan type appears outside that interface, so another
  backend can be added later without touching the processes.
- FFTs on the GPU use **VkFFT** (MIT licence, vendored).
- Shaders are written in GLSL and compiled to SPIR-V with glslang when the program runs.
- Images are processed in tiles from the first day, so image size is not limited by a single buffer.
- Main memory is authoritative. The GPU copy of an image is a cache.
- Image data stays on the GPU between steps. For display, only the visible region is read back and
  shown through ordinary Qt drawing. Direct sharing of GPU memory with the display is added only if
  measurement demands it.
- CPU and GPU results are compared against a tolerance stated per process; a tolerance of 0
  means bit equality.
- All tests run with the Vulkan validation layers enabled, including synchronisation validation.
  Machines without a graphics card use a software Vulkan driver.
- macOS has no native Vulkan. It is built without GPU support.

These choices rest on measurements made before the project started: for the same shader, a WebGPU
implementation (Dawn) and native Vulkan were equally fast; VkFFT was several times faster than a
simple hand-written FFT and handles arbitrary image sizes; and moving a whole image to or from the
card costs more than a typical computation on it.

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 293-326 -->

- **The threads of the parallel loop** (`detail::parallel_for`, `process/parallel.h`) are the
  workers of one pool per process (`process/worker_pool.h`), started when loops first want them, up
  to one fewer than the processor has threads, and kept until the process ends. The thread that
  calls a loop takes part in it, and at most thread limit - 1 workers help it; a limit above the
  processor's threads gets no more workers than there are. A loop started within a block of another
  (the frame processes measure several frames at once and divide the threads left over within each
  frame) is run like any other: its caller works on it and free workers help, so no thread waits for
  a free worker and the threads at work are never more than the workers and the callers. Loops
  called at once from several threads share the workers: a free worker helps the loop with the
  fewest helpers, and after a block a helper moves to a loop started since that has at least two
  fewer. Sleeping workers are woken in the reverse order of falling asleep, so that a run that wants
  few threads keeps to the same few workers and their arenas ("Memory over a long session"). The
  first exception of a block reaches the caller, cancellation is looked for before every block, and
  progress is reported by the calling thread. Work that runs beside its caller, such as reading the
  next strip of frames while one is combined, is a task on the same workers (`ParallelTask`), which
  the caller runs itself if no worker has taken it when it needs the result. The pool is never
  destroyed: its workers wait for work until the process ends and touch only the pool while they
  wait, so neither the destruction of static objects at the end of a program nor the unloading of
  the Python module joins a thread (on Windows, joining threads while a library is unloaded
  deadlocks). Threads of their own are kept where a thread waits on something else than the
  processor: the thread that drives a GPU device in the integration, the threads that release the
  buffers of strips and remove decoded copies of frames (`BackgroundTasks`), and the history
  storage's thread, which writes to the disk.
- **Working memory of the loops.** What each thread of a loop needs is made once per run for each
  slot of the loop (`parallel_for_slots`: slot 0 is the caller's, 1 to n - 1 the helpers', and no
  two blocks that run at once share one) and reused for every block and every frame that slot works
  on: the rows and planes with which integration and the masters measure frames, the band and the
  tiles of the noise estimate, the frame that drizzle reads with its mask and deviations. The rows
  the FITS reader decodes, short-lived memory taken by many small blocks, are a `ScratchBuffer`:
  each worker keeps its own for each such place, at most 2 MiB in all, and releases it once it is
  idle and the outermost loop or task it served has ended, or after a second without work; other
  threads and larger uses allocate it for each use. The strips of the column passes of the filters
  are not: a worker would keep one through a whole calibration and raise its peak memory. None of it
  changes a result.

## Memory over a long session

<!-- MOVED FROM docs/architecture.md 10509-10547 -->

The memory budgets of the frame processes bound what a run holds at once; what a run leaves behind
depends on the C library's allocator. The GNU C library gives each thread that allocates an arena
of its own (up to eight per processor thread), and the workers of the engine's pool ("The threads
of the parallel loop" above) keep theirs for as long as they live. Left to itself, the library
raises its mapping threshold to the size of each mapped block that is freed (up to 32 MiB) and its
trim threshold to twice that: from then on the working planes of the statistics and the noise of a
frame (16 MiB each, `values`, the noise band and the copy for the scale) come from the arenas, and
an arena keeps up to 64 MiB of free memory at its end. Each arena then comes to hold the most its
threads ever held at once, and the resident memory of a program grows over the first runs by that
much per arena and levels off; none of it is in use (the allocator's own count of bytes in use
stays flat), and `malloc_trim` does not release the end of an arena other than the first.
Integration, the masters, calibration and drizzle show it, with kept workers as with threads
started for each loop; registration keeps what its first run left; a session of processes on a
document, whose images are too large for the arenas, does not show it.

`configure_memory_allocator` (`starbench/memory_allocator.h`) fixes both thresholds for the whole
process: blocks of 4 MiB or more are mapped on their own and returned when freed, and free memory
at the end of an arena beyond 1 MiB is returned (the library's default of 128 KiB would return, and
fault in again, the blocks below 4 MiB that the loops take for a moment). The graphical program,
the command line program and the Python module call it at their start. It changes no result, only
where memory comes from; with other C libraries it does nothing. The price is that each run faults
its working planes in anew instead of finding them resident from the run before; since the working
memory of the loops is made once per run and slot and reused for every frame ("Working memory of
the loops"), that happens once per run and thread rather than once per frame. With the pool and
that working memory, leaving the thresholds to the library still lets the resident memory of a
program grow by several hundred MiB to more than a GiB over a few integrations, and a trim
threshold of 4 MiB keeps more after each run without saving time, so both thresholds stay as they
are. Kept workers add to what a program keeps after a run the free memory that the trim threshold
leaves at the end of each worker's arena, less than a MiB per worker that took part.

The library also makes a new arena with room for the first request of the thread that makes it: a
working plane that a new thread asks for first is then taken from its arena instead of being mapped
on its own, and once smaller blocks have been taken after it, the plane stays resident in the arena
when it is freed, beyond the reach of the thresholds and for as long as the thread lives. A
worker's first request is therefore a small one (`WorkerPool::work`).

The test `memory_allocator_test.cpp` checks with the allocator's own count of free bytes
(`mallinfo2`) that blocks held for a moment by worker threads, the first working planes of new
workers of a pool, and four integrations in one process leave no working planes behind.
