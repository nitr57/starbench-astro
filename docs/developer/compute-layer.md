<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Compute layer

How the engine computes on the CPU: its threads and their working memory, the rules that make a result
independent of both, the filters that several processes share, and the parts of single processes whose code
is laid out for speed or memory. The device side is on [GPU](gpu.md).

## Files

| File | What it holds |
|---|---|
| `engine/src/process/parallel.h` | The parallel loop: `parallel_for`, `parallel_for_slots`, `parallel_slot_count` |
| `engine/src/process/worker_pool.h` | The threads behind it: `WorkerPool`, `ParallelTask`, `ScratchBuffer` |
| `engine/include/starbench/memory_allocator.h` | `configure_memory_allocator`: when freed memory goes back to the system |
| `engine/src/radix_selection.h`, `engine/src/statistics_range.h` | Exact medians and ranks on several threads |
| `engine/src/multiscale/plane_filters.h` | Separable smoothing of one plane, border rule, masks of usable samples |
| `engine/src/multiscale/fourier.h`, `engine/src/multiscale/convolution_2d.h` | Fourier transform; convolution with any kernel |
| `engine/src/multiscale/starlet.h`, `engine/src/multiscale/median_transform.h`, `engine/src/multiscale/median_wavelet.h` | Decomposition into scales |
| `cmake/StarbenchFloatingPoint.cmake` | The compiler options for exact arithmetic |

## The CPU is the reference

- Every process has a CPU implementation. A process may have a device implementation besides
  (`GpuImplementation` in `starbench/process_declaration.h`), which is held to the CPU's result: see
  [GPU exactness](../methods/gpu-exactness.md) for the rule and [GPU](gpu.md) for the code.
- An image lives in main memory. No image data stays on the device when `apply` returns; only steps that are
  computed as one chain (`run_tile_chain`) hand samples on there. See
  [Consecutive adjustments](gpu.md#consecutive-adjustments).
- The engine is compiled without fusing a product and a sum into one rounding
  (`cmake/StarbenchFloatingPoint.cmake`). The promises of equal bits on this page rest on it.

## The parallel loop

Files: `engine/src/process/parallel.h`, `engine/src/process/parallel.cpp`.

`parallel_for(count, block_size, context, body)` cuts the range from 0 to `count` into blocks and calls
`body(begin, end)` once for each.

- **The split** depends on `count` and `block_size` alone, never on the number of threads. A body that
  computes each index from its inputs alone therefore gives the same result with any number of threads. The
  order of the blocks is not defined.
- **Threads.** At most `context.thread_count()` threads work on a loop, the calling thread among them.
- **Progress** is reported from the calling thread only.
- **Cancellation** is looked for before each block. The running blocks finish, then `ProcessCancelled` is
  thrown.
- **Exceptions.** After the first exception of a block no further block starts, and the caller gets that
  exception.

`parallel_for_slots` passes the body a slot as well. No two blocks that run at the same time have the same
slot, and slot 0 is the calling thread's. A run makes its working memory once per slot
(`parallel_slot_count`) and the blocks use it again.

## The worker pool

Files: `engine/src/process/worker_pool.h`, `engine/src/process/worker_pool.cpp`.

The loops of one program share one pool. It starts workers when loops want them, at most one fewer than the
processor has threads, and keeps them until the program ends.

- **The caller always works.** A loop never waits for a free worker, also not a loop started inside a block
  of another one. The threads at work are the workers and the threads that called a loop.
- **Sharing.** A free worker helps the loop with the fewest helpers. After a block, if
  another loop has started meanwhile, a helper moves to the open loop with the fewest helpers, provided that
  loop has at least two fewer.
- **Waking.** Sleeping workers are woken in the reverse order of falling asleep. A run that wants few
  threads so keeps to the same few workers and their arenas; see
  [Memory over a long session](#memory-over-a-long-session).
- **The end.** The pool of the program is never destroyed. Its workers touch nothing but the pool while they
  wait, so the destruction of static objects cannot harm them, and no thread is joined when the Python
  module is unloaded.

`ParallelTask` is work beside its caller on the same workers: reading the next strip of frames while one is
combined (`read_strips` in `engine/src/frames/frame_set.cpp`), or reading the next frame of a drizzle. If no
worker has taken the task when the caller needs the result, the caller runs it itself.

### Threads outside the pool

These have threads of their own:

| Thread | Where |
|---|---|
| Releasing the buffers of strips, removing decoded copies of frames | `BackgroundTasks` in `engine/src/frames/frame_set.h` |
| Driving a GPU device while frames are integrated | `engine/src/frames/integration_device.cpp` |
| Writing the history's data to the disk | `engine/src/document/history_store.cpp` |
| Watching for a cancellation while a raw file is decoded | `engine/src/io/raw_format.cpp` |
| The work of the windows, such as saving, previews and runs on frames | `QThreadPool`: that of the program from `app/src/main.cpp`, and some of their own, as in `app/src/frame_review_window.cpp` |
| Downloading a part of the star catalogue | `app/src/catalogue_download.cpp` |
| Quick previews in the window | `app/src/quick_preview.cpp`, `app/src/transform_preview.cpp` |

### Working memory

| Kind | For | Lifetime |
|---|---|---|
| Memory per slot (`parallel_for_slots`) | Planes and rows that a run uses again for each block and each frame | The run |
| `ScratchBuffer` | Short-lived memory of many small blocks, such as the rows the FITS reader decodes | Kept by the worker, at most 2 MiB in all |
| `PlaneBuffer` (`plane_filters.h`) | A plane that is written before it is read | The caller's; the samples are left unset, so the threads that write them touch the memory first |

An idle worker releases its scratch memory when a loop or task called from outside the pool has ended since
the worker last took work, or after a second without work. Other threads, and uses above the limit, allocate
for each use.

## Memory over a long session

Files: `engine/include/starbench/memory_allocator.h`, `engine/src/process/memory_allocator.cpp`.

A memory budget bounds what a run holds at once. What a run leaves behind depends on the allocator of the C
library. The GNU C library gives threads arenas of their own. Each time a mapped block is freed, it raises
the size from which blocks are mapped on their own, up to 32 MiB, and the free memory an arena may keep at
its end, up to 64 MiB. Working planes of 16 MiB then come from the arenas and stay resident there after they
are freed. `malloc_trim` does not release the end of an arena other than the first.

`configure_memory_allocator` fixes both thresholds for the whole program:

| Constant | Value | Effect |
|---|---|---|
| `allocator_mapping_threshold` | 4 MiB | Blocks of at least this size are mapped on their own and returned when freed |
| `allocator_trim_threshold` | 1 MiB | Free memory beyond this at the end of an arena is returned |

The window, the command line and the Python module call it at their start, before other threads allocate. It
changes no result. With another C library it does nothing and returns false.

One more rule is in `WorkerPool::work`: the first memory a new worker asks for is a small block. The GNU C
library makes the arena of a new thread with room for its first request, so a working plane asked for first
would lie in the arena, out of reach of the thresholds.

## Results that do not depend on the threads

A few patterns keep a result the same, bit for bit on the CPU, for every number of threads and every memory
budget:

- **Each sample from its inputs alone**, in double precision with sums in a fixed order, rounded once to a
  32-bit float. The processes on single pixels and the filters do so, and so do combining, splitting and
  extracting channels (`engine/src/channels`).
- **Sums per block, added in the order of the blocks.** `image_statistics` sums blocks of $2^{16}$ samples
  in double precision and combines them in order (`engine/src/statistics.cpp`).
- **Whole numbers where the order cannot be fixed.** The histograms of the radix selection hold counts, and
  the series of [Cosmetic Correction](../procedures/cosmetic_correction.md) holds whole multiples of a share
  of the noise, so any order of the threads gives the same sum.
- **Counts under a lock.** Pixel Math counts the samples outside 0 to 1 per block and adds the counts under
  a mutex; counts and extremes do not depend on the order.
- **One thread** where an order matters and the work is small, as for gathering the rings of a halo.

### Exact medians

`select_ranks` (`engine/src/radix_selection.h`) finds the sample of a rank without sorting. It maps the
values to whole numbers of the same order, counts the top 16 bits in a histogram, and looks in the next
pass only at the bin that holds the rank. When at most $2^{18}$ keys are left, `std::nth_element` selects
among them. It keeps no buffer of all keys, only of those left at the end.

`engine/src/statistics_range.h` builds on it: the median and the median absolute deviation of the samples
in a range (`range_statistics`), a sample of a given rank, the clipped background. The masters take their
medians with it (`engine/src/frames/frame_combination.cpp`), except in three cases: a master is subtracted,
the places of a colour filter array are measured apart, or a sample is -0. -0 and +0 compare equal, and
`std::nth_element` may pick either.

### Statistics of an image

`engine/src/statistics.cpp`. One pass gives count, extremes, mean and standard deviation, and counts the
samples that equal an extreme. The other values are computed only if they are asked for or another value
needs them. The whole image, or a region of whole rows without a mask, is measured in place. A narrower
region or a mask is first gathered into a copy in the order of the rows.

### Repeated measurements

Files: `engine/src/processes/auto_stretch.cpp`, `engine/src/processes/wavelet_fast.cpp`.

A preview runs the same process again and again on the same image. Two caches keep what such a process
measures first: the statistics of the channels for Auto Stretch, and the noise and the background of the
planes for Wavelet Noise Reduction and Wavelet Sharpening, for the CPU and the device alike.

- An entry is found by a weak reference to the unchanged original (`ExecutionContext::immutable_input`), so
  the cache keeps no image alive. Each cache holds at most eight entries.
- A call of a wavelet process without that reference is recognised by a hash of all its samples.

## Several samples side by side

Three inner loops compute several samples at once in the vector types of GCC and Clang:

| Loop | Interface | Lanes |
|---|---|---|
| Steps of Masked Stretch | `engine/src/processes/masked_steps_vector.h` | 2; with AVX2 and AVX-512F more |
| Arithmetic of a calibration | `engine/src/frames/calibration_vector.h` | 2; with AVX2 more |
| Judging of drizzle samples | `engine/src/frames/drizzle_vector.h` | 2 |

- **One file per instruction set.** Files such as `masked_steps_avx2.cpp` include the code of the lanes
  (`masked_steps_lanes.h`) and are compiled for their instruction set. The rest of the engine keeps the
  build's own. `engine/CMakeLists.txt` adds the files on x86-64 and AArch64; elsewhere, and with other
  compilers, the scalar code runs.
- **Chosen at run time** by what the processor has (`masked_stretch.cpp`, `calibration.cpp`).
- **Internal linkage, no function of the standard library** in the code of the lanes. An inline function
  compiled for an instruction set that a processor lacks could otherwise be the copy the linker keeps for
  the whole program.
- **The bits of the scalar code.** Each lane does the operations of the scalar code on the same doubles in
  the same order. Where the scalar code branches, a lane computes both sides and selects bit for bit.

The statistics of defects (`engine/src/frames/defects.cpp`) use SSE2 instructions directly; see
[Defective pixels](preprocessing.md#defective-pixels).

## Shared filters

What the filters compute is on the method pages. The comment at the top of each header gives the algorithm,
the bound of its error with its derivation, and its memory.

`FourierTransform` in `engine/src/multiscale/fourier.h` is Starbench's own code and runs on the CPU. It
transforms lines whose length is a power of two.

### Smoothing one plane

`smooth_plane` in `engine/src/multiscale/plane_filters.h` runs a symmetric kernel along the rows and then
along the columns, with the [mirror rule and the normalised
convolution](../methods/convolution-and-boundaries.md).

- A kernel of at most 400 weights beyond the centre (`largest_direct_taps`) is summed directly. That is a
  Gaussian of radius up to 100.
- A wider one goes line by line through `WideLines` in `plane_filters.cpp`: sums over the folded kernel for
  short lines where that costs less, else the Fourier transform. The bound of a transform is relative to the
  largest sample of the whole line. The samples of each range of magnitudes are therefore transformed on
  their own, and a result is kept only where a sample of its range lies within the reach.
- The wide sums take about 80 bytes per sample of the extended line for each line computed at once.

### Convolution with any kernel

`engine/src/multiscale/convolution_2d.h`, for [Convolution](../processes/convolution.md). `convolution_way`
chooses between two ways by their cost:

- direct sums in double precision, for small kernels;
- overlap-save Fourier transforms in tiles of up to 4096 x 4096 samples, for large ones, again by ranges of
  magnitudes. Tiles of up to 512 x 512 are computed several at once, larger ones one after another with
  their lines on the threads. This way takes about 750 MiB at most besides the image and the result.

Each kernel of a kernel image with the image's channels takes its own way.

### Scales

- **Starlet.** `for_each_starlet_layer` in `engine/src/multiscale/starlet.h` hands a process one layer after
  the other. It holds two planes, a third for the sums of the weights where samples are unusable, and a few
  rows per thread. A process adds or subtracts what it changes and never adds the layers up again. One that
  changes nothing returns its input bit for bit. See [Starlet transform](../methods/starlet-transform.md).
- **Medians over discs.** `median_scale` in `engine/src/multiscale/median_transform.h` cuts the plane into
  blocks, ranks the values each block's discs reach, and lets the discs travel through the block while it
  updates counts over the ranks. The header cites the papers the algorithm comes from; so does
  [Multiscale median](../methods/multiscale-median.md). A scale of radius $r$ costs about $8r + 4$ updates
  per sample with two discs and about half with one.
  - `MedianDiscs::two_mean` is the mean of the medians of two discs, `MedianDiscs::one` the median of one
    disc. [Multiscale Detail](../processes/multiscale_detail.md) takes one disc: beside a bright star the
    mean of two medians overshoots the sky more.
  - `median_scratch_bytes` bounds the working memory: so many bytes per pixel, or where that is less, one
    block for every thread, at most 512 MiB. Without that floor the threads would share one block on a small
    plane at a large radius: on 1024 x 1024 pixels at radius 64 that took 35 times as long. A thread's block
    takes about 0.7 MB at radius 64, 2.4 MB at 128 and 8.3 MB at 256, as the header states. The bound
    changes the time and not the result.
  - `median_scale_with` (`engine/src/multiscale/median_device.h`) gives a scale to a GPU device where it can
    take it; see [Medians of discs](gpu.md#medians-of-discs).
- **Area of a large-scale rejection.** `large_scale_area_rows` in `engine/src/frames/large_scale_area.h` works
  in whole numbers up to three layers: a window of rows passes over blocks of 256 rows in parallel, and the
  square grows in words of 64 pixels. From four layers on the floats round, and `smooth_plane` does the work.

## Parts of single processes

What a process computes is on its page. This section names the files and the choices that matter to whoever
changes the code.

### Pixel Math

`engine/src/processes/pixel_math_language.h` holds the language, `engine/src/processes/pixel_math.cpp` the
loop. The text is split into tokens and parsed by recursive descent. The expression is compiled for each
channel into a program whose registers are rows of 512 doubles. Statistics of the input enter as constants.
An expression that is only a sample is copied, so that every bit stays. Each block counts what it writes
outside 0 to 1, and only if someone hears the report.

It has no kernel. The comment at the top of `pixel_math.cpp` gives the reason: functions such as `exp` and
`pow` do not round alike in every library, and an expression can enlarge such a difference without bound, so
no tolerance holds for expressions in general.

### Curves and stretches

`engine/src/processes/curves.cpp` finds the factor that brings a colour back into range by bisection, and
the factor that gives a pixel its lightness back by Newton's method within an interval that holds the
solution. The formulas and the reasons stand on [Curves](../processes/curves.md) and at the top of the file.
The CPU and the kernel of [Detail-Preserving Stretch](../processes/detail_preserving_stretch.md) compute the
same tiles, each with a margin of the reach of its smoothings
(`engine/src/processes/detail_preserving_stretch.h`).

### Halo Removal

`engine/src/processes/halo_removal.cpp`; the comment at its top lists the steps with every threshold.

- Every measurement takes each pixel closer than 512 pixels to its centre and one in $k^2$ beyond,
  $k$ the radius over 256, rounded down. A hash of the position chooses it, so no periodic pattern
  of the image falls on a grid. The statistics so need little memory for any reach.
- The trials of a free halo centre run on the threads, as many at once as 256 MiB of working memory allows.
- The rings are gathered in a fixed order, and the fit of the reflection disc runs on one thread.
- With several stars, each is measured on the image less the latest models of the others.

### Processes with other images

How a declaration names other images is on [Process declarations](process-declarations.md#other-images).

- **LRGB Combination** (`engine/src/processes/lrgb_combination.cpp`) also serves `lrgb_combine`
  (`starbench/lrgb_combine.h`), which makes a new image from red, green and blue.
- **Continuum Subtraction** settles its measured weights, blur and share, but the settled step still reads
  the continuum images. The document therefore keeps its result and does not compute it again
  (`engine/src/document/document.cpp`). `measure_continuum` warns if the brighter and the fainter half of
  its stars disagree; the check is below.
- **Add Narrowband** (`engine/src/processes/add_narrowband.cpp`) depends on its source throughout and
  settles nothing.

The check of `measure_continuum` compares the medians $q_1$ and $q_2$ of measured over fitted light
in the fainter half of the stars used by their fitted light, $n_1$ of them, and in the brighter
half, $n_2$, which has one more if their number is odd. $S$ is the scatter of the fit. With at least
10 stars it warns if

$$
\left\lvert \ln \frac{q_2}{q_1} \right\rvert > \max\left(0.1, \thinspace 3 \sqrt{\frac{\pi}{2}}
\thinspace S \sqrt{\frac{1}{n_1} + \frac{1}{n_2}}\right)
$$

Code: `engine/src/spectra/continuum_fit.cpp`, function `measure_continuum`.
Starbench's derivation: three times the [error of a median](../methods/robust-statistics.md#error-of-a-median)
for each half; the limit 0.1 is Starbench's choice: the code gives no reason.

### Mosaics

| File | What it holds |
|---|---|
| `starbench/sky_mosaic.h` | The sky grid, the reprojection of a field, the join |
| `starbench/field_placement.h` | Where each field lands, from the stars of the overlaps |
| `starbench/field_matching.h` | Gains and backgrounds of the fields |
| `engine/src/mosaic/match.cpp` | The measurement of an overlap and both solutions; its comment gives the cells and the limits |
| `engine/src/mosaic/least_squares.h` | The dense equations of the fields together |
| `engine/src/mosaic/solve_cache.h` | The latest joint solutions |

Three processes use them: [Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
[Match Fields](../processes/field_match.md) and [Join Fields](../processes/field_join.md).

- The header of a field records its grid (`SKYGRIDA`, `SKYGRIDD`, `SKYGRIDS`, `SKYGRIDR`).
  `sky_grid_placement` finds the field's box on it from the solution alone. A crop moves the solution by
  whole pixels and keeps a field on its grid.
- Apply to All Fields settles every field against the same images. `SolveCache` keeps the latest solutions
  by their parameters and images, so the fields are solved once and the other steps wait for that solution.
- `join_fields` works in strips of 128 rows. `join_memory` estimates what a join takes besides the fields,
  and a join that needs more than its limit, by default half of the computer's memory, is refused before it
  starts.

### Spectra

Files: `engine/src/spectra`.

| Header | What it holds |
|---|---|
| `starbench/spectral_curves.h` | Curves over wavelength: built-in, collections, files, the user's folder |
| `starbench/synthetic_photometry.h` | The signal a spectrum gives in a channel |
| `starbench/star_colour.h` | The colours of stars without a spectrum |
| `starbench/star_photometry.h` | The light of stars at given positions in every channel |
| `starbench/spectral_calibration.h` | The fit of the factors, `calibrate_colour_from_spectra`, `apply_colour_factors` |

- This part takes positions and spectra from its caller. It needs neither a catalogue nor the image's
  coordinates on the sky.
- A `Curve` is a list of points joined by straight lines and 0 outside them. `integral` is the trapezoidal
  rule on the points, which is the exact integral of that function. `resampled` gives the values on a grid,
  `curve_product` samples the product of several curves. `band_pass`, `narrowband_filter` and `black_body`
  make curves.
- `read_curve_text` reads a curve file; `CurveError` names the line that breaks a rule. The format is on
  [Spectral curves](../formats/spectral-curves.md).
- `engine/src/processes/camera_description.h` turns the answers about a camera into its channel responses,
  for the colour calibration, Broadband Star Colour and Dual-Band Separation. Older settings without
  `camera` count as a mono camera (`ChoiceParameter::implied_by`).
- `engine/src/processes/broadband_star_colour.cpp` recolours the stars in bands of rows in parallel; pixels
  outside the footprints stay bit for bit.

### Series of frames

How the commands on frame files read, share memory and combine is on [Preprocessing](preprocessing.md).

## Tests

| Test | What it covers |
|---|---|
| `tests/parallel_test.cpp` | The split, the thread limit, exceptions, cancellation, progress |
| `tests/worker_pool_test.cpp` | Nested loops, sharing and moving of workers, slots, tasks, release of scratch memory |
| `tests/memory_allocator_test.cpp` | By the allocator's own count of free bytes: no working planes stay after loops, new workers and four integrations |
| `tests/statistics_test.cpp`, `tests/statistics_options_test.cpp` | Statistics, regions and masks |
| `tests/masked_stretch_test.cpp`, `tests/calibration_arithmetic_test.cpp`, `tests/drizzle_test.cpp` | Each vector path against the scalar code |
| `tests/fourier_test.cpp`, `tests/convolution_test.cpp` | The transform and both ways of a convolution |
| `tests/starlet_test.cpp`, `tests/median_transform_test.cpp`, `tests/median_wavelet_test.cpp` | The decompositions |
| `tests/pixel_math_test.cpp`, `tests/pixel_math_images_test.cpp` | The language, and expressions with other images |
| `tests/sky_mosaic_test.cpp`, `tests/field_placement_test.cpp`, `tests/field_match_test.cpp`, `tests/field_anchor_test.cpp` | Mosaics |
| `tests/spectral_curves_test.cpp`, `tests/spectral_calibration_test.cpp`, `tests/star_colour_test.cpp` | Spectra |

How to run them is on [Testing](testing.md).

## See also

- [GPU](gpu.md)
- [Process declarations](process-declarations.md)
- [Images](images.md)
- [Preprocessing](preprocessing.md)
