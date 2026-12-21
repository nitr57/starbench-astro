<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# GPU

This page holds text moved from the former documentation and is not rewritten yet.

## Combining frames

<!-- MOVED FROM docs/architecture.md 2221-2239 -->

**On a GPU device.** With `ExecutionContext::gpu.device` (the command line's `combine --device`,
Python's `device`, the Device menu for Make Master and the Preprocessing window) the rejection and
the mean of each strip run on the device code of `integrate_frames` ("On a GPU device" under
"Integrating frames" below), shared with the threads in the same way. The combiner's methods are
the kernel's `none`, `min_max`, `percentile_clipping` and `sigma_clipping`, both with the rule that
rejects nothing where every kept sample would go, `robust_sigma_clipping` and
`robust_winsorised_sigma_clipping` (for `winsorised_sigma_clipping`), all with the arithmetic of
`pixel_rejection.cpp`, and an average of weight 1, which is the combiner's mean; the master to
subtract goes to the device as one more plane of the chunk, and the kernel subtracts it from every
sample first (a sample counts as non-finite where the difference is not finite, as on the CPU).
The statistics and the normalisation stay on the CPU; the per-frame offsets and scales go to the
device as doubles. The
master and the report are the CPU's bit for bit; a device that cannot do it exactly, or fails,
leaves the work to the CPU, and `FrameCombinationReport::device_note` says why.
`tests/frame_combination_gpu_test.cpp` compares every rejection with every normalisation, with
and without a master to subtract (with NaN in it), on grey, colour and CFA frames with NaN and
infinite samples, one to four and 70 frames, several strips and small chunks on 1, 3 and all
threads with the rows measured, shared half each or all on the device, a refused and a failing
device and a slow one; `cli.combine_gpu_result` compares the files of the command line.

## Integration on a device

<!-- MOVED FROM docs/architecture.md 2858-2859 segment 2; 2860-2914 -->

A division or a square root from the device is taken as a guess:
the kernel checks it against the neighbouring midpoints with exact integer products of the
significands and steps to the correctly rounded value, and a pixel where that does not settle is
listed and computed on the CPU, as is any pixel whose values leave the range where these checks
hold (0 and magnitudes from 2^-200 to 2^200; the report counts such pixels). Settings,
normalisations or weights outside that range, more than 512 frames, a device without 64-bit
floating point with rounding to nearest, or one too small for a single row of all frames leave
the whole integration to the CPU, and `IntegrationReport::device_note` says why; so does a device
that fails during the run, at any step of any chunk, whose rows the CPU then combines again from
the same samples. The device works through chunks of rows of one channel. Where the host can
write the device's memory directly (`detail::create_upload_buffer`: device-local memory the host
maps, resizable BAR on a discrete GPU, or the shared memory of an integrated or software device),
it holds two sets of chunk buffers of at most 2^20 pixels and streams: the host writes the next
chunk's samples into one set while the kernel combines the chunk in the other, then the device's
thread reads that chunk's results and starts the kernel on the next, so a chunk's upload overlaps
the kernel before it and only the download (a twentieth or less of a chunk's time) does not.
Elsewhere it holds one set of chunks of at most 2^24 pixels, uploaded through its staging memory,
whose upload, kernel and download follow one another: a copy enters the device's one queue after
the running kernel, and each extra chunk costs a kernel's tail, so smaller chunks would not help
there. Either way each buffer of the chunks (the samples', the results' with as many planes as
the run has, the coefficients' and the counters') stays within the device's largest buffer, and
all of them within what a process may take of its memory when the run starts (see "GPU
interface"; the two smaller sets need less than the one large set), the planner counting every
buffer the device makes, also the word that a buffer without contents still takes, one per set
for the coefficients without local normalisation; the samples go from the strip
buffers into the device's memory or its staging memory, and the results straight into the result
and the maps, so the host holds nothing beyond
what the CPU path holds but the spline coefficients of one chunk. A mapped buffer is written once
the kernels that use it have finished, not every kernel (the device layer remembers the last
kernel sequence that used each buffer).

**Sharing a strip.** A share of each strip decided in advance leaves either side waiting for the
other at the end of every strip, the more so as the device's feeding slows the threads and their
work slows the feeding. The strip is shared as a queue instead (`DeviceIntegration::share`): the
device takes whole rows from the top, as many at a time as it will combine while the threads
combine the rest, after its first piece of a strip at most a chunk at a time so that its next
chunks follow both speeds, and the threads take parts of a row of one channel (at least 512
pixels, at most 16 to a row) from the bottom, one at a time, until the two meet; whoever finishes
early takes more of what is left, so neither waits longer than the device's last chunk or a
thread's last part, which keeps the waiting small with few strips and with many. The speeds come
from the run: the device's as a latency plus a time per row, fitted by least squares through its
times from the start of a stream (rows taken while it was idle) to the end of each block of rows
it took (whose sizes differ at first for it); while a stream runs, what the device still needs
is that line at the rows taken in the stream less the time since it started. The threads' speeds
are their time per row, kept apart for rows combined while the device was working and while it
was not; older measurements count half at each strip. Where the device does not shorten the strip by
more than 2 % over the threads alone, as with a software device that runs on the same cores, it
takes nothing but one row now and then to measure it again, where the threads have more than
eight times as long to work, so that a slow device holds up nothing. The speeds at the end of a
run are kept in the process, never on disk, for the next run of the same kind (device, kernel,
frames, width, channels, threads), which starts from them with its first piece halved; its own
first measurements replace them, so that a change of load since costs at most part of a first
strip. One thread fewer works for the CPU while the device does, so that the thread that feeds the
device has a core. Which rows the device takes changes nothing in the result, since every pixel is
computed alike on either; a device that took no rows is named in `device_note` ("would not have
made it faster").

## GPU interface

<!-- MOVED FROM docs/architecture.md 10551-10664 -->

`starbench/gpu.h` is the whole interface; the Vulkan implementation lives in `engine/src/gpu/vulkan`
and is the only code that sees Vulkan.

- **Devices.** `list_gpu_devices` describes every usable device (name, kind, driver, Vulkan
  version, device memory, largest buffer) and never throws: when there is none, it says why (no
  Vulkan loader, no driver, no device that meets the requirements, or a build without GPU
  support). `open_gpu_device` opens a device by its index or, without one, the first discrete,
  else integrated, virtual and software device.
- **Requirements.** A device needs Vulkan 1.2 and a queue for computation. Vulkan 1.2 is the
  oldest version whose core properties tell the driver's name and version and the largest
  allocation; every current driver for desktop graphics cards offers it. 64-bit floating point
  in kernels is optional: where the device offers it (`shaderFloat64`) together with rounding to
  nearest for it (`shaderRoundingModeRTEFloat64`), it is enabled and `GpuDeviceInfo::float64`
  says so; `GpuDeviceOptions::float64` opens a device as if it had none, for tests. The rest of
  the float controls for 32 and 64 bits (preserving subnormal numbers, signed zeros, infinities
  and NaN, and rounding to nearest for 32 bits) give `GpuDeviceInfo::float64_float_controls`, and
  the fused multiply-add of 64-bit floats (`VK_KHR_shader_fma` with `shaderFmaFloat64`), enabled
  where offered, gives `GpuDeviceInfo::float64_fma`; both decide the way of the exact kernels.
- **Loading.** The engine does not link the Vulkan loader. volk opens it when a device is listed
  or opened, so the program starts on machines without a graphics driver and simply has no GPU
  devices there.
- **Buffers** hold 32-bit samples in device memory. Writing and reading go through eight staging
  buffers of 8 MiB in host memory, which four threads fill or empty while the device copies the
  others, so that copying in main memory and the transfer over the bus overlap; on devices that
  share main memory, buffers are mapped and copied directly, also on four threads. One thread
  copies main memory more slowly than the bus carries data (on an RX 7900 XT: 9 to 13 GB/s
  against 24 GB/s); four reach 15 GB/s each way. Transfers keep every bit of every sample. The
  largest buffer depends on the device: 4 GiB on an RX 7900 XT, 128 MiB on lavapipe. Buffers
  that the host only writes (`detail::create_upload_buffer`) go, where the device offers it,
  into device-local memory that the host maps (resizable BAR) and are written there directly on
  the four threads, with no copy on the queue, so that they can be filled while a kernel runs
  (a copy through staging would wait behind it); `detail::host_writes_directly` tells whether a
  buffer got such memory, and where that memory is full they fall back to staging. Other buffers
  stay out of it, since the host reads it very slowly. A write into or a read from mapped memory
  waits only for the kernel sequences that use that buffer.
- **Kernels** are GLSL compute shaders with a fixed form: storage buffers of `float` at the
  bindings 0, 1, … of set 0 (or of `uint` or `int`, for kernels that decide on the bits of the
  samples: Vulkan lets a driver assume that no float is NaN or infinite, so special values can
  only be recognised reliably by their bits), at most one push constant block of up to 128 bytes
  for parameters, and a local group size given as numbers. The interface checks this form from
  the compiled SPIR-V, so a kernel and its callers cannot disagree about buffers or parameters
  unnoticed.
  Compiler errors name the kernel and the line. Each device compiles a given source once and keeps
  the pipeline. A run is synchronous: it returns when the device has finished. Inside the engine
  (`engine/src/gpu/gpu_common.h`), the tile loop below also submits a sequence of runs of one
  kernel at once without waiting for it, every run seeing the writes of those before; later
  operations on the device are ordered after it, and a buffer is destroyed only once it has
  finished. It also writes and reads buffers part by part through functions that copy straight
  between its image and the staging memory.
- **Threads.** A device, its buffers and its kernels may be used from several threads; each
  operation holds the device for its duration. Compiling a kernel does not block other work.
- **Memory a process may take.** A process asks the device how much memory it may take when it
  decides where it runs and how large its buffers are (`detail::gpu_memory_allowance`, one
  function for all: the tile loop, Masked Stretch, Dynamic Range Compression and the integration
  of frames). Where the driver reports what is free on the device's own heaps
  (`VK_EXT_memory_budget`, enabled where offered; budget less usage, summed over the
  device-local heaps), a process may take what is free less a reserve of 10 % of the device's
  memory, at least 512 MiB, which the desktop and other programs keep; elsewhere half of the
  device's memory. The answer is the driver's at that moment, not at the opening of the device,
  so memory that this program or another holds is left alone. Messages that refuse the device
  for lack of memory say what was free (or the half) and what was needed. Where another program
  takes the memory between the question and the allocation, the allocation fails with
  `GpuMemoryError`: `Process::apply` then computes the process on the CPU and says so through
  the context's cautions, and the integration of frames combines on the CPU, as it does for any
  failure of the device. Tests fix the allowance per device (`detail::fix_gpu_memory_allowance`)
  and make allocations fail (`detail::fail_gpu_buffer_allocations`), so that they decide alike on
  every machine.
- **Runs of this program share the memory.** Every run that sizes its buffers by the allowance
  reserves before it makes them (`detail::reserve_gpu_memory`, a ledger per device of the
  reservations and of the buffers that exist): it states the least it needs and what it would
  like, and gets what a run may take with none of this program's runs on the device (what the
  driver reports free, plus what those runs hold of their reservations, less the reserve) less
  what the other runs have reserved, so that two runs that start together do not count the same
  free memory twice. Where the least does not fit only because other runs of this program hold
  or have reserved memory, the run waits for them (cancellable; through `ExecutionContext::waiting`
  with `ExecutionWait::device_memory` the step's text and the console say it waits for device
  memory, and `list_images` gives `step.waiting_for` as `{"device_memory": true, "seconds": …}`);
  where it would not fit even without them, it
  leaves the device at once with the message as before. One reservation per run: the first
  function on a run's call chain that reserves hands it down (`GpuExecution::reservation`), and
  a function below it (the tile loop under Masked Stretch) draws from it without waiting, so a run
  never waits for itself; what it takes beyond the run's reservation is entered in the ledger
  while it holds it, so that no other run counts that memory as free. A run that waits holds no
  reservation, and every run that holds one goes on, so the waits end. A run that is cancelled
  gives its reservation back when it notices, after its buffers; one that leaves the device (the
  integration of frames and `combine_frames` when the device fails or refuses its buffers) gives
  it back then, not when it returns. Dynamic Range Compression polls cancellation before each
  kernel. A buffer's memory is allocated and entered in the ledger in one step under the ledger's
  mutex, and freed and taken out of it in one step, so that a run deciding meanwhile never counts
  it twice or not at all. In the program, a step that starts stops the exact preview it makes
  obsolete (and starts it again if the step leaves the image as it was), so that the step does
  not wait for it; until the step has ended no pass of that preview starts, and what was asked
  meanwhile computes once afterwards, with the latest request.
- **Where a process computed.** `Process::apply` records in the context's `GpuExecution::use`
  whether a process given a device computed there or on the processor: on the processor where it
  does not compute on the device with its parameters, where its GPU implementation hands the work
  to the CPU for the image or for want of the device's memory
  (`ExecutionContext::report_processor`), or where the device refused memory while it ran; a
  reservation of device memory marks work on the device. A document's render counts a layer
  whose process computed on the processor so among the processed layers but not the device
  layers. The program's step lines,
  the MCP tools' `device` and the end of a failure episode of the layers follow the record: a step
  that left the device names the CPU, one that left it for part of its work names both.
- **Errors.** Problems of the device or the driver, including a lost device, throw `GpuError`
  with the device's name and the failed operation; memory the device refuses throws its subclass
  `GpuMemoryError`. Wrong arguments, such as a buffer range outside the buffer or the wrong
  number of buffers for a kernel, are found before anything is submitted and throw the standard
  exceptions for them.
- **Validation.** A device can be opened with the Khronos validation layer, including
  synchronisation validation; its messages are collected per device. The GPU tests run every
  test on every usable device with validation and fail on any message. Without a device they are
  skipped, unless `STARBENCH_REQUIRE_GPU=1`; without the validation layer they run without it,
  unless `STARBENCH_REQUIRE_VALIDATION=1`. Continuous integration sets both on Linux, where the
  software driver lavapipe provides the device.

## Processes on a GPU device

<!-- MOVED FROM docs/architecture.md 10668-10696 -->

A process may have a GPU implementation besides its CPU implementation. Its declaration then says
so (`ProcessDeclaration::gpu`) and states the tolerance: the largest difference between a sample of
the GPU result and the same sample of the CPU result, derived from an error analysis of the kernel
and tested at extreme parameters and samples. A sample without a value (NaN) in one result is
without a value in the other, an infinite sample is the same infinity in both, and finite samples
differ by at most the tolerance, a zero of either sign counting as 0. Where the analysis of a
kernel does not cover a setting or an image, the GPU implementation computes it with the CPU
implementation, so that the tolerance holds without exception: the kernel of the stretches covers
midtones from 1e-9 to 0.9999, and `auto_stretch` chooses a smaller one only for an image whose
background is a billionth of white or less. `describe` shows the tolerance, and `processes` marks
the processes that have a GPU implementation.

The processes with a GPU implementation are `midtone_stretch`, `auto_stretch`,
`balanced_stretch`, `star_stretch` and
`statistical_stretch` (one 32-bit kernel with a derived tolerance; the luminance mode of the last
on the CPU; `star_stretch` with Profile hardness or Colour keeping has a kernel of its own in
native 64-bit floats, `star_stretch.comp`, with the power of `arcsinh_stretch`, up to four
channels with the colour kept),
`detail_preserving_stretch` (32-bit floats, tolerance 2e-5, derived; above),
`dynamic_range_compression` (native 64-bit floats, tolerance 2e-7;
above), `arcsinh_stretch` (native 64-bit floats with the double-double logarithm and exponential
of the dynamic range compression, tolerance 1.2e-7, up to four channels; the settings found from
the image are found on the CPU first), and `colour_balance`, `neutral_background`, `invert`,
`linear_fit`, `curves` (both modes), `green_cast_removal`, `saturation`, `gaussian_blur`,
`unsharp_mask`, `convolution` and `masked_stretch` with tolerance 0:
their kernels repeat the CPU's operations on doubles in the same order with the 64-bit
arithmetic of the prelude (for `invert` the product with -1, which is exact, and the sum with 1,
the same double as the CPU's difference), so the results are the CPU's bit for bit, special
values, signed zeros and subnormal numbers included, on every device.

<!-- MOVED FROM docs/architecture.md 10785-10792 -->

- **Choosing the device.** `apply` runs the GPU implementation when the context names a device
  (`ExecutionContext::gpu.device`) and the declaration has one; otherwise it runs on the CPU. A
  process without a GPU implementation gives exactly its CPU result. All guarantees of `apply` hold
  on both paths: the image is replaced only by a complete result, progress runs from 0 to 1,
  cancellation is honoured, and a failure leaves the image as it was.
- **No silent fallback.** When the device fails, `apply` throws the `GpuError` unchanged. Running
  the process again on the CPU is the caller's decision; the command line says so in its message
  and writes no output.

<!-- MOVED FROM docs/architecture.md 10879-10947 -->

- **Tiles.** Main memory stays authoritative. A GPU implementation runs a tile kernel over the
  image with `detail::run_tile_kernel` (`engine/src/gpu/tiled_kernel.h`): the image is split into
  tiles whose core pixels together cover it once (`engine/src/tiling/tile_plan.h`); for each tile
  the padded rectangle, the core plus the kernel's margin clipped to the image, is copied to the
  device, the kernel computes the core, and the core is copied back into the result. Plans are
  balanced grids with the fewest copied pixels; full-width strips are preferred when they copy at
  most an eighth more, because their rows are contiguous in the image and are copied in long
  pieces. Every tile is copied on four threads straight between the image and the staging memory
  of the device (`gather_tile_part`, `scatter_tile_part`), without a buffer of its own in main
  memory. The device buffers are created once per run and reused for every tile. Each tile
  takes one submission per separately compiled kernel. Passes, parameter blocks and split runs
  of the same kernel share a submission. While the device computes a tile, the next one is
  copied into staging memory. The device takes it from there when the last kernel has finished.
  The pages of the result are touched on all threads before the first tile comes back, since a
  page fault on the threads of a transfer costs more than the copy. Progress is reported after
  each tile and cancellation is polled before each tile's kernel and before each tile is copied.
- **Tile size.** Each tile holds at most 2^24 pixels per channel, margins included, or fewer if
  the device's largest buffer or what a process may take of its memory when the run starts (see
  "GPU interface") for the buffers of a run (two, and the scratch planes of a kernel in several
  passes) requires it
  (`tiled_kernel.cpp` gives the measurements behind the number). `ExecutionContext::gpu
  .max_tile_pixels` can lower the limit; a limit too small for the kernel's margins is reported as
  `GpuError` with the numbers, as `GpuMemoryError` where the memory free is what limits it. The
  result does not depend on the tiling: on one device it is bit-identical for every tile size,
  which the tests check.
- **Tile kernel convention.** Binding 0 is the padded tile of all channels, binding 1 the core of
  all channels, both planar (channel after channel, each row by row). The push constant block
  starts with `STARBENCH_TILE_HEADER` (`engine/src/gpu/tile_header.glsl`, inserted after the
  `#version` line, with a `#line` directive so that compiler messages keep the kernel's own line
  numbers): the tile's size and position, the core's position and size in it, the image size and
  the origin of the run and the pass. At most 68 bytes of the kernel's own parameters follow, one
  block for all channels or one per channel. The local group has z = 1 and at most 128
  invocations; a run whose groups would exceed the device's limit in a dimension is split into
  several runs with different origins. A kernel may run in several passes per tile (the passes
  before the last cover the padded tile, the last the core) with scratch planes of the padded
  tile's size at binding 2, and may read constants (such as weights or coefficients, written
  once per run) at the next binding. The prelude also inserts IEEE 754 binary64 arithmetic on
  pairs of 32-bit words, in the way the device takes for the kernel (see "Exact kernels in two
  ways" above). The header file `tiled_kernel.h` gives the details.
- **Kernel files.** Each kernel is a `.comp` file next to the process that uses it, with the
  licence line, a comment that explains the computation and cites its published description, and
  the error analysis behind the tolerance. CMake embeds the files into the engine as text
  (`cmake/StarbenchEmbedKernels.cmake`, which needs nothing but CMake), rebuilding when a file
  changes; the device compiles a kernel when it is first used and keeps it. A test compiles every
  shipped kernel on every device (a kernel in 64-bit floats on every device that has them), an
  exact kernel in each way the device takes.
- **Data on the device.** `apply` works on images in main memory: a process run on a device
  copies each tile there and its result back, and no image data stays on the device when `apply`
  returns. The device copy of an image that lasts from one step to the next (see "Compute layer")
  is not part of `apply`. For processes that compute little per sample, such as the stretches, the
  transfers take almost all of the time, and the CPU on all threads is faster than the transfer
  of the image to the device and back: for a 460 MB image on an RX 7900 XT, the copies take
  30 ms each way and touching the pages of the result 20 ms, while the CPU stretches it in
  25 ms on 64 threads. `tests/engine_benchmark.cpp` measures these steps for any process.

**Adjustment layers.** In a reference render, Invert, Colour Balance and Histogram Stretch
can read the immutable composite directly. For a simple stack, the renderer also groups
consecutive eligible adjustments whose intermediate composites would be discarded. Each
tile is uploaded once. The existing kernels alternate between two device buffers and only
the last result is read back. No kernel arithmetic changes. Masks, non-normal blending,
partial opacity and operations requiring a measurement end a chain. The renderer keeps
the input to the active layer when space permits and preserves the upper cache entries.
On device memory pressure it retries from the unchanged host composite via the ordinary
process path. No buffers or device copies of the image survive the render.

`engine_benchmark chain cpu|gpu 24|60 1|3 1|2|4` renders one, two or four adjustments
without a composite cache. After two warm-up runs it times five renders and profiles
five more. Append `slider` for two or four layers to time five changes to the top layer
with the normal cache, each paired with a render after clearing the cache.
