<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# GPU

This page describes how the engine uses a GPU device: the interface to it, the loop that runs a
kernel over an image, the 64-bit arithmetic of the kernels, the paths of a process, and the kernel
that combines frames. It is for someone who writes or changes a kernel.

What must agree with the CPU, and why it can, is on the page
[GPU exactness](../methods/gpu-exactness.md). Which process runs on a device is in the **GPU** block
of its page; the [index of the processes](../processes/README.md) lists them.

## Files

| File | What it carries |
|---|---|
| `engine/include/starbench/gpu.h` | the public interface: devices, buffers, kernels, errors |
| `engine/src/gpu/gpu_common.h`, `engine/src/gpu/gpu_common.cpp` | what only the engine uses: transfers in parts, kernel sequences, memory allowance and reservations, hooks for tests |
| `engine/src/gpu/vulkan/` | the Vulkan implementation |
| `engine/src/gpu/gpu_unavailable.cpp` | the same interface in a build without Vulkan: no device |
| `engine/src/gpu/tiled_kernel.h`, `engine/src/gpu/tiled_kernel.cpp`, `engine/src/gpu/tile_header.glsl` | the tile loop and the prelude of its kernels |
| `engine/src/tiling/tile_plan.h` | the division of an image into tiles |
| `engine/src/gpu/float64_way.h`, `engine/src/gpu/float64_bits.glsl`, `engine/src/gpu/float64.glsl`, `engine/src/gpu/float64_native.glsl`, `engine/src/gpu/float64_check.comp` | the 64-bit arithmetic in its two ways, the choice and the self-test |
| `engine/src/process/tone_range.glsl` | the weight of a tone range, in the prelude of every tile kernel |
| `engine/src/gpu/median.h`, `engine/src/gpu/median.comp` | the median of samples that lie on the device |
| `engine/src/processes/*.comp` | the kernels of the processes |
| `engine/src/multiscale/disc_median.comp`, `engine/src/multiscale/small_disc_median.comp`, `engine/src/multiscale/median_device.h` | the kernels for the medians of discs, and their host side |
| `engine/src/frames/integration.comp`, `engine/src/frames/integration_device.h` | the kernel that combines frames, and its host side |
| `engine/src/frames/resampling.comp`, `engine/src/frames/resampling_device.h`, `engine/src/frames/resampling_kernel.h` | the kernel that resamples registered frames, its host side, and the arithmetic both share |
| `cmake/StarbenchEmbedKernels.cmake` | turns the kernel files into headers |

## The interface

`starbench/gpu.h` is the whole interface. Its implementation in `engine/src/gpu/vulkan` is the only
code that sees Vulkan.

### Devices

`list_gpu_devices` describes every usable device and never throws. If there is none,
`GpuDeviceList::problem` says why: no Vulkan loader, no driver, no device that meets the
requirements, or a build without GPU support. `open_gpu_device` opens a device by its index. Without
an index it takes the automatic choice: the first discrete device, else an integrated, a virtual or
a software one.

The engine does not link the Vulkan loader. It is opened when devices are listed or one is opened,
so the program starts on a machine without a graphics driver and has no GPU device there.

A device needs Vulkan 1.2 and a queue for computation. The rest is optional, and `GpuDeviceInfo` says
what a device has:

| Field | What the device offers | Used by |
|---|---|---|
| `float64` | 64-bit floating point with rounding to nearest | kernels with doubles of their own; the native way |
| `float64_float_controls` | the other float controls for 32 and 64 bits: subnormal numbers, signed zeros, infinities and NaN are kept, and 32-bit operations round to nearest | the native way |
| `float64_fma` | the fused multiply-add of doubles | the native way of a kernel that divides |

`max_shared_memory` and `max_group_invocations` say how much memory the invocations of a work group may
share and how many of them there may be. The medians of discs ask for both.

`GpuDeviceOptions::float64` set to false opens a device as if it had no doubles. The tests use it.

### Buffers

A buffer holds 32-bit samples in the device's memory. A transfer keeps every bit of every sample.
How the bytes travel depends on the memory of the device (`engine/src/gpu/vulkan/vulkan_device.cpp`):

- **Device memory the host can map and read fast**, as on a device that shares main memory: the
  buffer is mapped and copied directly.
- **Otherwise**: the samples pass through eight staging buffers of 8 MiB. Four threads fill or empty
  one each while the device copies the others.
- **Buffers that the host only writes** (`detail::create_upload_buffer`): they lie in device memory
  that the host can map, where there is any, and are written without a copy on the queue. A copy on
  the queue would wait behind a running kernel. `detail::host_writes_directly` tells whether a buffer
  got such memory. Where it is full, the buffer falls back to staging. Other buffers stay out of this
  memory, because the host reads it very slowly.

`detail::write_buffer` and `detail::read_buffer` hand the parts of a transfer to a function of the
caller. So the bytes go straight between an image and the mapped or staging memory, without a buffer
of the tile's size in main memory. The measurements behind the numbers stand in comments in
`engine/src/gpu/vulkan/vulkan_device.cpp`. With a 460 MB image on a device with memory of its own, and a
64-thread processor busy with other work, the bus carried 24 GB/s each way. With the copies
in main memory on one thread, writing reached 9 to 13 GB/s and reading 8 to 10 GB/s; on four threads both reached 15 GB/s.

### Kernels

A kernel is a GLSL compute shader of a fixed form:

- up to 16 storage buffers at the bindings 0, 1, … of set 0, each an array of `float`, `uint` or
  `int`;
- at most one push constant block, of up to 128 bytes, for parameters;
- a local group size given as numbers.

The implementation reads this form from the compiled module (`read_shader_interface` in
`engine/src/gpu/vulkan/spirv_interface.h`) and refuses a kernel that breaks it. So a kernel and its
callers cannot disagree about buffers or parameters unnoticed.

Special values must be recognised by the bits of a sample, in an array of `uint`: Vulkan lets a
driver assume that no float is NaN or infinite.

A compile error names the kernel and the line. A device compiles a source once and keeps the result.
`GpuKernel::run` returns when the device has finished. The engine can also submit several runs of one
kernel at once without waiting (`detail::submit_kernel_sequence`): each run sees what the runs before
it wrote, and every later operation on the device comes after them. A buffer is destroyed only when
the work that was submitted before has finished.

### Threads

A device, its buffers and its kernels may be used from several threads. An operation holds the
device's mutex while it runs. Compiling happens outside it. Buffers and kernels keep their device
alive.

### Errors

| Exception | When |
|---|---|
| `GpuError` | a problem of the device or the driver, also a lost device; the text names the device and the operation |
| `GpuMemoryError`, a `GpuError` | the device has too little memory |
| `std::invalid_argument`, `std::out_of_range` | a wrong argument, such as a range outside a buffer; found before anything is submitted |

### Validation

`GpuDeviceOptions::validation` opens a device with the Khronos validation layer, including
synchronisation validation. The device collects the messages (`GpuDevice::validation_messages`) and
passes them to `validation_message_handler`.

## Memory of the device

**Allowance.** Everything that sizes buffers by the device's memory asks `gpu_memory_allowance` when the
run starts: the tile loop, Masked Stretch, Dynamic Range Compression, Adaptive Histogram
Equalisation, the medians of discs, the combination of frames and their resampling. Where the driver
reports what is free on the device's own heaps, the allowance is what is free less a reserve. The
reserve is 10 % of the device's memory, at least 512 MiB. Elsewhere the allowance is half of the device's
memory.

**Reservations.** Runs of the program on one device share the allowance through a ledger
(`reserve_gpu_memory`). A run states the least it needs and what it would like, and reserves before it
makes a buffer. So two runs that start together do not count the same free memory twice.

- If the least does not fit only because other runs of the program hold memory, the run waits. It can
  be cancelled meanwhile. `ExecutionContext::waiting` is called with `ExecutionWait::device_memory`,
  which the program shows with the step and the MCP tool `list_images` gives as `waiting_for`.
- If the least would not fit even without them, the run leaves the device at once.
- A run has one reservation. The first function of its call chain that reserves hands it down in
  `GpuExecution::reservation`. A function below it draws from it without waiting, so a run never waits
  for itself. What it takes beyond the reservation is entered in the ledger while it holds it.
- A run that waits holds no reservation, and a run that holds one goes on. So the waits end.
- A run that leaves the device gives its reservation back then, not when it returns.
- The memory of a buffer enters the ledger in one step with its allocation, and leaves it in one step
  with its release, under the mutex of the ledger.

**Refusal.** Another program can take the memory between the question and the allocation. The
allocation then throws `GpuMemoryError`. `Process::apply` catches it, computes the process on the CPU
and says so in a caution. The combination of frames and their resampling go on with the CPU.

For tests, `fix_gpu_memory_allowance` sets the allowance of a device, `fail_gpu_buffer_allocations`
makes allocations fail, and `watch_gpu_buffer_memory` calls a function each time the memory of
a buffer has been allocated or freed.
`GpuDeviceOptions::memory_trace` records the device's memory through a run.

## The tile loop

`detail::run_tile_kernel` (`engine/src/gpu/tiled_kernel.h`) runs a kernel over an image. The image
stays in main memory. No image data is on the device when it returns.

1. `plan_tiles` divides the image into tiles. Their cores cover each pixel once. The padded rectangle of a
   tile is its core and the kernel's margin around it, clipped to the image. The plan is a grid with the
   fewest copied pixels. Strips of the full width are taken where they copy at most an eighth more pixels
   and are at most an eighth more tiles, because their rows lie one after the other in the image.
2. The buffers are made once and used for every tile: the padded tile, the core, and scratch planes
   and constants if the kernel has them.
3. Each tile is copied to the device, the kernel runs, and the core is copied into the result. While
   the device computes one tile, the next is copied into staging memory.
4. The pages of the result are touched on all threads before the first tile comes back. A page fault
   on the threads of the transfer costs more than the copy; the figures stand in
   `engine/src/gpu/tiled_kernel.cpp`.

Progress is reported after each tile. Cancellation is asked before each tile. The passes of one kernel
over a tile go to the device in one submission; a kernel with separately compiled variants takes one
submission for each.

**Size of a tile.** At most 2^24 pixels per channel with the margin (`preferred_tile_pixels`), or
fewer if the largest buffer or the memory allowance asks for it. `GpuExecution::max_tile_pixels`
sets another number in place of 2^24, also a larger one, within the same two limits. A limit too
small for the margin throws `GpuError` with the numbers, or `GpuMemoryError` where the free memory
is the limit. On one device the result does not depend on the size of the tiles; the tests compare
the bits.

### What a tile kernel gets

| Binding | Contents |
|---|---|
| 0 | the padded tile, channel after channel, each row by row |
| 1 | the core, in the same order |
| 2 | the scratch planes, if the kernel asks for any: planes of the size of the padded tile |
| the next | the constants, if there are any: words written once for the run, such as weights |

`tile_kernel_source` inserts a prelude after the `#version` line: the macro `STARBENCH_TILE_HEADER`,
the 64-bit arithmetic and the functions of the tone range. A `#line` directive follows, so that
compiler messages give the lines of the kernel's own file.

The push constant block begins with `STARBENCH_TILE_HEADER`, 60 bytes: size and position of the tile,
of the core and of the image, the origin of the run, and the number of the pass. At most 68 bytes of
the kernel's own parameters follow. There is one block for all channels, or one for each channel.

The local group has a depth of 1 and at most 128 invocations. A run with more groups than the device
allows is split into runs with different origins. The passes before the last cover the padded tile,
the last one covers the core. A pass can be compiled with `#define` lines of its own
(`TileKernel::variants`).

**Kernels compiled for their settings.** `unsharp_mask.comp`, `star_stretch.comp`,
`arcsinh_stretch.comp` and `dynamic_range_compression_image.comp` hold more than one run needs. The
host puts `#define` lines before them for the operation and the settings, and the compiler sees only
that part, which shortens the first run while the driver has nothing cached. Loops of a fixed length
in their logarithm and exponential are written out. A new operation or setting goes into the test of
all variants in `tests/tiled_kernel_test.cpp`.

### Input that is on the device already

A kernel of one pass without margin, scratch planes or constants of its own can take the whole image
and its constants from an earlier step on the device (`TileRunOptions::resident`, type
`ResidentTileInput`). Nothing is copied to the device then. The header of each tile gives the whole
image as the padded rectangle, and only the output is divided into tiles. The caller holds the
reservation for both buffers and at least one pixel of output; the rest of it limits the size of a
tile. An input that does not meet these conditions throws `std::invalid_argument`.

### Consecutive adjustments

`run_tile_chain` runs several pointwise kernels over a tile that is uploaded once and downloaded once.
Two buffers on the device take turns as input and output. It takes kernels of one pass without a
margin, scratch planes, constants or variants.

The renderer uses it for adjustment layers (`adjustment_chain` in `engine/src/document/render.cpp`).
A process takes part if it derives from `detail::PointwiseAdjustment`, whose `prepare` gives the
kernel and its parameters: Invert, Colour Balance and Histogram Stretch. The rules:

- The render uses the reference path on a device.
- An adjustment with a mask, another blend mode than Normal or an opacity below 1 ends a chain, and so
  does one whose `prepare` gives nothing.
- Several adjustments run as one chain only in a stack without groups and clipped layers, and only
  where the render cache would discard the composites between them. The highest composites that fit
  are kept, and so is the input of the active layer (`chain_limit`). Elsewhere a chain has one
  adjustment.
- If the device refuses memory, the same layers are rendered again from the unchanged composite in
  main memory, one after the other.

The kernels are the ones the processes use alone, so the bits are the same.

### Kernel files

- **Kernel files.** Each kernel is a `.comp` file next to the code that uses it, with the
  licence line and a comment that explains the computation. That comment, or the C++ code that uses
  the kernel, names the published sources, where the method has any, and says where a tolerance
  above 0 comes from. CMake embeds the files into the engine as text
  (`cmake/StarbenchEmbedKernels.cmake`, which needs nothing but CMake), rebuilding when a file
  changes; the device compiles a kernel when it is first used and keeps it. A test compiles every
  shipped kernel on every device (a kernel in 64-bit floats on every device that has them), an
  exact kernel in each way the device takes. It leaves out the self-test of the 64-bit arithmetic
  (`float64_check`), which `float64_way` compiles.

The files and the headers they become are listed in `engine/CMakeLists.txt`
(`starbench_embed_kernels`). A header is included as `kernels/<name>.comp.h`. The files must be ASCII.

## 64-bit arithmetic in a kernel

A kernel that repeats the CPU's operations on doubles uses the functions `f64_add`, `f64_mul`,
`f64_div` and their kin from the prelude. They exist twice, and a kernel gets one set whole:

- **`engine/src/gpu/float64.glsl`**: 32-bit integers on pairs of words. It needs no doubles of the
  device. Sums and products of two normal numbers skip the checks for special values. The sum of two
  floats whose exponents are close needs no rounding (`f64_add_floats`). A division is a loop of 64
  steps.
- **`engine/src/gpu/float64_native.glsl`**: the device's doubles. A quotient of the device is
  corrected, as below.

What a kernel needs is declared in the table behind `float64_declarations`
(`engine/src/gpu/tiled_kernel.cpp`): with division or without. A kernel that is not in the table
gets the emulation. `float64_way` chooses for the device:

1. The device must offer what the native way needs: `float64` and `float64_float_controls`, and
   `float64_fma` if the kernel divides.
2. The device must pass the self-test. It runs at the first use of such a kernel, once in a run of the
   program for kernels with division and once for those without. The verdict is kept in memory for the
   device and its driver (`device_identity`).
3. Otherwise the kernel takes the emulation. After a failed self-test the device's `note_handler`
   gets one sentence, which the program writes to its log.

A self-test that finds too little memory decides nothing and throws. For tests,
`force_float64_emulation` makes a device take the emulation.

GLSL cannot declare the float controls for two widths. So `apply_float_controls`
(`engine/src/gpu/vulkan/spirv_float_controls.h`) sets them in the compiled module: subnormal numbers,
signed zeros, infinities and NaN are kept, and operations round to nearest, for 32 and 64 bits. It
also marks every floating-point operation and conversion `NoContraction`, so that a driver neither
joins nor folds them.

Five kernels compute with doubles of their own besides the prelude: `arcsinh_stretch.comp`,
`star_stretch.comp`, `dynamic_range_compression.comp`, `dynamic_range_compression_image.comp` and
`integration.comp`. They ask for rounding to nearest in their source and need
`GpuDeviceInfo::float64`.

### Correcting a quotient

Vulkan does not ask a device to give the nearest double as a quotient. The native way corrects it.

| Symbol | Meaning |
|---|---|
| $x$, $y$ | dividend and divisor |
| $q$ | the quotient $x/y$ as the device gives it |
| $q'$ | the neighbour of $q$ on the side of the exact quotient |
| $\rho(z)$ | remainder $x - zy$ of a quotient $z$ |
| $\mathrm{rd}(z)$ | the double nearest to $z$ |

The remainder tells how far a quotient $z$ is from the exact one:

$$
\rho(z) = x - z y, \qquad \left\lvert \frac{x}{y} - z \right\rvert = \frac{\lvert \rho(z) \rvert}{\lvert y \rvert}
$$

Code: `engine/src/gpu/float64_native.glsl`, function `f64_correct_quotient`.
Starbench's derivation: from the difference $x/y - z$, multiplied by $y$.

Of $q$ and $q'$, the one with the smaller remainder is nearer:

$$
\mathrm{rd}\left(\frac{x}{y}\right) = \begin{cases}
q' & \lvert \rho(q') \rvert < \lvert \rho(q) \rvert \cr
q & \text{otherwise}
\end{cases}
$$

Code: `engine/src/gpu/float64_native.glsl`, function `f64_correct_quotient`.
Starbench's derivation: from the formula above, because $\lvert y \rvert$ is the same for both.

The fused multiply-add gives the remainder exactly. The signs of $\rho(q)$ and $y$ tell on which side
$q'$ lies. There is no tie, because the quotient of two doubles never lies exactly halfway between two
normal doubles. This holds for numbers for which `f64_division_ordinary` is true, and for a $q$ within
one unit in the last place. Other finite numbers are first scaled by powers of two
(`f64_div_scaled`). Zeros, infinities and NaN are decided without the device's quotient.

## A process on a device

### Declaration and choice

A process declares its paths in `ProcessDeclaration::gpu` (`GpuImplementation`) and
`ProcessDeclaration::fast_gpu` (`FastGpuImplementation`) and overrides `compute_on_gpu` and
`compute_fast_on_gpu`. The page [Process declarations](process-declarations.md) lists the fields.

`Process::apply` takes the path from the context (`ExecutionContext::gpu`): the device, the accuracy
and the largest tile. Without a device, or without the path that is asked for, the CPU computes; a
request for a fast variant that a process does not have counts as one for the reference path. The
guarantees of `apply` hold on every path: the image is replaced only by a complete result, progress
runs from 0 to 1, and a failure leaves the image as it was.

A GPU path may hand an image or a setting that its kernel does not cover to the CPU. It then calls
`ExecutionContext::report_processor`.

### Where a process computed

`GpuExecution::use` points to a record that `apply` fills (`GpuUse`): whether the device computed,
whether the CPU did although a device was given, whether a fast variant fell back, and whether its
reference kernel ran. A render does not count a layer as computed on the device if the record says
that only the CPU computed (`RenderStatistics::device_layers`). The texts of the steps in the program
and the field `device` of the MCP tools follow the record too.

### Failures

`apply` computes on the CPU after a `GpuMemoryError` and gives a caution. Every other `GpuError`
goes to the caller, and the image stays as it was. What the program, the command line and the
bindings then do is in the section "When the device fails" of
[GPU exactness](../methods/gpu-exactness.md).

### The device of the program

`app/src/compute_devices.h` holds the choice of the Device menu. `default_device` takes the automatic
choice if it is a discrete or an integrated device, else the CPU. `offered_device` leaves software
drivers out of the menu; `ComputeDevices::choose` still takes one, for the tests. `GpuDevicePool`
opens a device when it is first used and keeps it open.

`step_accuracy` asks for the fast variant only where the declaration has `may_be_kept`.
`ComputeDevices::preview` chooses where a preview runs. While the CPU is chosen, a preview may still
take a device if the variant declares `outweighs_copying`. A variant that may be kept is previewed only
where the step would run, so that preview and step give the same bits.

### Fast variants in layers and in the history

**One rule for every render.** `Document::render` computes an adjustment layer with the fast variant
exactly when the context has a device, asks for `GpuAccuracy::fast`, and the declaration has
`may_be_kept` (`layer_runs_fast` in `engine/src/document/document.cpp`). The image session gives the
choice of the Device menu to all its renders, including flattening, saving and exporting. So the
image shows what flattening and exporting write.

**Render cache.** The variant is part of the key of a cached composite. A render with the other
accuracy computes from the first such layer up and keeps the composites below it. The key names no
device, so a composite of one device serves another.

**History.** A step that a device computed, on either path, is not repeatable (`repeatable` in
`engine/src/document/document.cpp`). Its result is kept in memory or on disk and is never computed
again.

**A new choice in the menu.** `ImageSession::device_choice_changed` renders an image again if its
picture depends on the accuracy (`Document::depends_on_accuracy`) and the shown render asked for the
other one. This is no step of the history.

**A device that fails in a render.** The session renders the layers again on the CPU with the
reference (`run_on_device`). The console says so once in each episode of failures
(`ImageSession::report_render_fallback`). An episode ends when a device computes an adjustment layer
again, or when the choice in the menu changes.

## How single kernels divide the work

Each kernel file explains its computation at its top. This section names what goes beyond one pass
over tiles.

**What the host does first.** Statistics are found on the CPU and handed to the kernel as the bits of
doubles: median and MAD of Neutral Background, the lines of Linear Fit, black point and midtone of
Masked Stretch. The kernels of Curves get the coefficients of the pieces and do not know which
interpolation gave them.

**Gaussian Blur, Unsharp Mask without rules** (`gaussian_smoothing.comp`). Two passes with a margin of
the kernel's reach. Mirroring at the border uses the coordinates of the image, so the edge of a tile is
never mirrored. A channel with NaN or infinite samples takes the normalised convolution with a second
scratch plane; the host looks for such samples first. The sum of the weights is added up only in blocks of
32 x 32 pixels near them, which the host marks; elsewhere it is always the same number (`full_weights`). The
fast variant adds it up everywhere. A radius above 100 stays on the CPU, which uses
a Fourier transform there.

**Unsharp Mask with rules, fast wavelets** (`unsharp_mask.comp`, `unsharp_mask_fast.comp`,
`wavelet_fast.comp`). The kernel is an interpreter. The host writes a list of operations into the
constants (`engine/src/processes/unsharp_mask_gpu.cpp`, `engine/src/processes/wavelet_fast.cpp`),
and pass number $k$ runs operation number $k$. `unsharp_mask.comp` is compiled for each operation on
its own, so a tile takes one submission for each. In `unsharp_mask.comp` an operation covers only
the part of the padded tile that later operations read. The margin is the longest chain of reaches
that leads to a pixel of the result. The noise that the fast wavelets need is measured on the CPU as
the reference measures it.

**Convolution** (`convolution.comp`). The CPU has two ways, direct sums and a Fourier transform in
tiles, which give different bits. So the device computes only where the CPU would sum directly for
every channel, with at most 4096 weights other than 0 (`largest_device_taps`). A kernel of at most 120
such weights always takes the direct way (`taps_always_direct`). For a larger one the host measures
the range of magnitudes as the CPU does. The sides of the image are at most 2^30 pixels
(`largest_device_side`). The tiles shrink as the weights grow (`tile_work` in
`engine/src/processes/convolution_gpu.cpp`): a submission that runs for seconds can make the driver
reset the device.

**SCNR with CIE lightness** (`green_cast_removal.comp`). Three separately compiled passes: to XYZ, the
cube roots, and back. Four scratch planes per channel hold the doubles between them, so a tile
holds six planes per channel instead of two.

**Masked Stretch** (`masked_stretch.comp`, `masked_stretch_fast.comp`). The tiles have at most 2^20
pixels whatever the number of steps, so that a large device stays busy. The steps are split over
several passes that keep the doubles in scratch planes, so that one run stays short. More than four
channels stay on the CPU. The mean of three channels is corrected from a product with 1/3
(`f64_div_by_three`). In the fast variant each pixel carries a bound for its rounding error. A pixel
whose bound passes `fast_masked_marked_bound` is marked, and the CPU computes it again. One channel of
few values takes a table on the CPU before any device (`engine/src/processes/masked_steps_table.h`).

**Curves** (`curves.comp`). One pass for each curve; each works on the float result of the one before,
as on the CPU. The kernel does not loop over the curves of a step: with that loop, Curves hung on the
graphics card of a computer with Windows. A step with a curve in L\*a\*b\* or HSV runs on the CPU as a
whole. A tone range is mixed in the kernel for a step of one curve, unless the range is read from the
lightness, blurred or painted; otherwise the CPU mixes. `curves_fast.comp` takes one curve that acts on
every channel alike and stays within the limits of its error analysis.

**Detail-Preserving Stretch** (`detail_preserving_stretch.comp`). Two passes, and two more for each
layer, over tiles whose margin grows with the layers (`adaptive_stretch_margin`).

**Dynamic Range Compression** (`dynamic_range_compression.comp`,
`dynamic_range_compression_image.comp`). No tiles: the reach of ten layers, 2046 pixels, is too wide.
The path depends on the memory:

| What fits | What runs on the device | Bytes per pixel |
|---|---|---|
| the whole image | everything; only the medians and a few extremes come back between the passes | 48 for one plane, 56 with Lightness or Intensity, 80 for colour; 16 more with NaN or infinite samples; 4 more for each plane beyond four |
| one plane at a time | the smoothings and their sum | 32; 48 with NaN or infinite samples |
| less, or no 64-bit floating point | nothing | |

The medians come from `device_median` and `device_upper_median` (`engine/src/gpu/median.h`), a radix
selection in four passes of 8 bits that gives the CPU's median. The power, the cube root and the hue
come from a logarithm and an exponential in double-double arithmetic; with them the result is within
the declared tolerance, without them it has the CPU's bits. The passes are submitted without waiting for
each one; the host waits at each scale, where it reports progress and asks for cancellation.

An iteration can make samples NaN that had a value: rounding can carry a white or a black sample a little out of
0 to 1, where the next iteration has a number below 0 and no power of it, and a midtone that rounds to 1 has no
curve. The iteration after must leave them out as the CPU does, so the host first has the finite samples counted
(`device_finite_count`). If the image itself has NaN or infinite samples, the buffers for that are there.
Otherwise the whole-image path starts again one plane at a time, with these buffers for the wavelets, and
reports the rest of the progress from where it was. A run that began one plane at a time, or that takes
medians, leaves the sums of such a plane to the CPU.

With the smoothing by medians the same two paths run with `DevicePlaneMedian` (next section) in place of the
wavelet passes, which takes up to 64 MiB more, or beyond a width of 65,536 pixels 32 KiB for each tile across.
As with the wavelets, `GpuExecution::max_tile_pixels` has no effect there. The result must have the CPU's bits,
so settings that need the power, the cube root or the hue go one plane at a time (`whole_image_is_exact`). A
scale of radius 128 or more comes back to the CPU and its result goes to the device again. With NaN or infinite
samples, or without room for one plane at a time, the planes stay on the CPU and `DeviceMedian` computes single
scales (`with_medians_on_device`).

**Adaptive Histogram Equalisation** (`adaptive_histogram_equalisation.comp` and five kernels for the
tables). The tables of all nodes must be complete before the first sample is computed. The path
depends on the memory (`equalisation_plan` and `adaptive_histogram_equalisation_on_processor` in
`engine/src/processes/adaptive_histogram_equalisation.cpp`):

| What fits | What runs on the device |
|---|---|
| the whole image, the tables and the working memory | the tables and the samples; the image is uploaded once and stays for the sample kernel |
| the tables and a tile | the samples, tile by tile, with tables from the CPU as constants |
| less | nothing |

The kernels for the tables run one after the other (`equalisation_buffers` in
`engine/src/processes/adaptive_histogram_equalisation_device.cpp`):

1. `equalisation_places.comp`: the place of each column and row between the nodes, with its weights.
2. `equalisation_blocks.comp`: the histogram of each block of D × D pixels, with atomic additions of
   whole numbers, which are exact in any order.
3. `equalisation_nodes.comp`: the sum of the up to 16 blocks of a node, and the height at which its
   bins are cut. The CPU goes over groups of equal counts. The kernel halves an interval of whole
   heights, compares whole numbers and divides once, which gives the same double.
4. `equalisation_sums.comp`: the running sums of a node, one after the other in the order of the CPU.
5. `equalisation_tables.comp`: the division and the rounding to float, in parallel.

Blocks and nodes belong to the image and never to a tile. Every submission has bounded work: at most
2^22 samples of blocks, 2^22 bins of nodes or 2^18 places, and 3 × 2^24 samples of the result
(`adaptive_histogram_equalisation_tile_limit`). The noise for Brightness is measured on the CPU.

**Where a comment says why there is no kernel.** The top of `engine/src/processes/pixel_math.cpp`
gives the reason for expressions.

### Medians of discs

`engine/src/multiscale/median_device.h` computes scales of the
[multiscale median](../methods/multiscale-median.md) in two ways:

- `DeviceMedian` is for planes in the memory of the CPU. It takes the radii 8, 16, 32 and 64, with two discs or
  one, for Dark Structure Enhancement and Multiscale Detail, and for Dynamic Range Compression where its planes
  stay on the CPU. A process keeps one object, and so one set of buffers, for all its layers and channels.
  `median_scale_with` asks it for each scale and computes on the CPU what it does not take.
- `DevicePlaneMedian` is for planes that stay on the device, with two discs and finite samples only. It also
  takes the radii 1, 2 and 4, which are not worth a copy there and back. Dynamic Range Compression uses it.

`small_disc_median.comp` computes the radii 1, 2 and 4. Every invocation selects the two medians of its sample by
itself, in registers, with a fixed sequence of comparisons that `selection_network` in `median_device.cpp` writes
for each number of samples. It selects the upper 32 bits first and then the lower 32 bits among the samples that
share them.

For the larger radii a work group of `disc_median.comp` computes a tile of 32 x 32 samples from the tile and the
radius around it:

1. It sorts 1024 samples spread over this region and takes the middle one as a threshold.
2. A bit mask with running counts for each row says how many samples of each disc lie below the threshold.
   So it is known how many ranks each median is away from it.
3. It gathers the samples next to the threshold in order, at most 1024 at a time, and counts them away from
   it until every median is passed. A disc covers an interval of each row of the tile, so 32 counts advance
   at once in bit planes. A value that alone would fill the list is counted with a mask of its own.

The 1024 samples decide only how long this takes. Every rank is counted from the samples themselves, so the
medians are those of the CPU bit for bit.

- The searches of a tile are limited (`most_scans`), so that no image keeps the device busy. A scale with a
  tile beyond the limit is computed on the CPU.
- One submission holds 2048 tiles, or 4 million samples of the small radii, but at least one row: more than
  that only in an image wider than 65,536 pixels. The run can be cancelled between two of them.
- The kernels of a run, one for each radius, are compiled together when the first is needed, on the threads
  the run may use.
- A plane that does not fit goes in strips of rows with `DeviceMedian`.
- A device without the native 64-bit arithmetic, with less than 30 KiB of shared memory or 256 invocations
  for a work group, or with too little free memory leaves the process to the CPU, which says so.

## Combining frames

`integrate_frames` and `combine_frames` use one device path: `engine/src/frames/integration.comp` and
`DeviceIntegration` in `engine/src/frames/integration_device.h`. The device rejects and combines.
Reading, statistics, noise, weights and the spline rows of the local normalisation stay on the CPU.

### The kernel

One invocation computes one pixel of one channel, with the samples of all frames. The method, the
number of frames and the options are `#define` lines that the host inserts. The host hands over the
settings, and the offset, scale and weight of each frame, as doubles.

- The samples are ranked and rejected in the order of operations of
  `engine/src/frames/integration_pixel.cpp`. Most methods reject a run at each end of the ranked
  samples. Linear fit clipping, generalised ESD and sensor noise clipping keep a fate for each sample.
- Averaged sigma clipping runs the kernel three times on a chunk: the terms of each pixel, the factor
  of each row, and the rejection. It needs whole rows, so a region narrower than the frames stays on
  the CPU.
- The critical values of generalised ESD are computed on the CPU.
- `combine_frames` uses the methods it has in common with the kernel and a weight of 1. A master to
  subtract goes along as one more plane.
- Large-scale rejection of `integrate_frames` shares both passes over the frames. In the first the kernel
  only rejects and returns a bit for each sample and side. The CPU grows the areas. In the second pass the
  kernel gets them in the same form and rejects the samples inside them before it combines. The marks take
  the place of the results in the buffers, and the areas follow the samples. The speed of the device is
  measured apart for the two passes, and `device_rows` and `device_cpu_pixels` count the second. The flats
  of `combine_frames` stay on the CPU with it.

The CPU's code is compiled without fused operations, and the kernel's sums and products are `precise`
and round to nearest. A quotient or square root of the device is checked against the midpoints next to
it in exact integer arithmetic. If a pixel does not settle, or a normalised sample is -0 or lies
outside 2^-200 to 2^200 in magnitude, the kernel lists the pixel, and the CPU computes it
(`device_cpu_pixels` in the report).

### When the CPU takes the whole run

`device_integration_refusal` refuses a run with more than 512 frames, a device without 64-bit
floating point, a run whose normalisation, weights or settings hold a number that is neither 0 nor
between 2^-200 and 2^200 in magnitude, and a device whose memory does not hold one row of all frames.
The run is then the CPU's, and `device_note` in the report says why.

A device that fails during the run leaves the rows it had taken and all the rest to the CPU.

### Chunks and sharing

Main memory holds a strip of rows of all frames. The device works through it in chunks of rows of one
channel:

- **Where the host can write the device's memory directly**: two sets of buffers with at most 2^20
  pixels each. The host fills one while the kernel works on the other.
- **Elsewhere**: one set with at most 2^24 pixels. A copy through staging would wait for the running
  kernel, and each chunk costs the tail of a kernel.

Each buffer stays within the largest the device allows, and all of them within the memory allowance
(`device_integration_buffers`).

`DeviceIntegration::share` shares a strip between the device and the threads as a queue. The device
takes whole rows from the top, on a thread of its own. The threads take parts of a row from the bottom,
at least 512 pixels, until the two meet. How many rows the device takes at once follows from the
speeds of both, which the run measures. If the device does not shorten a strip by more than 2 %, it
takes nothing but a row now and then to be measured again. The speeds at the end of a run are kept in
memory for the next run of the same kind. The comment at the top of
`engine/src/frames/integration_device.cpp` gives the rule in full. Which rows the device takes changes
nothing in the result.

## Resampling frames

`register_frames` gives the first pass of the resampling, every pixel of the result from the samples of the
frame, to `engine/src/frames/resampling.comp` through `DeviceResampling`
(`engine/src/frames/resampling_device.h`), with Lanczos-3 and bicubic. The CPU keeps reading, measuring,
matching, fitting and writing.

**The same bits.** The kernel repeats the operations of the CPU with the functions of the prelude. The sine
of the Lanczos kernel and the widening are fixed sequences of basic operations in
`engine/src/frames/resampling_kernel.h`, which the CPU uses too; [Interpolation](../methods/interpolation.md)
says why the last place of the widening matters. Vulkan does not ask a device to round a square root
correctly. So the kernel finds it from an inverse root by four Newton steps, corrects it by its residual, and
decides the last place by the exact residual.

**The light of the clamp.** The kernel notes the light its clamp changes, with the pixel, and the CPU
[gives it back](../methods/compensated-clamp.md). A piece with more notes than their buffer holds is computed
again in smaller pieces.

**Buffers.** The frames in work share two sets of buffers: one is copied while the kernel computes the other.
A frame that does not fit goes in strips of rows of the result, each with the rows of the frame it needs.

**What the CPU takes.** Nearest neighbour and bilinear, frames whose scale reduces them by 2 or more, frames
of more than four channels, everything on a device without the native 64-bit arithmetic or with too little
memory, and the rest of a run in which the device fails. `RegistrationReport` says what happened in
`device`, `device_frames` and `device_note`.

## Adding a GPU path

1. Write `engine/src/processes/<name>.comp`. Begin with the licence line and a comment that explains
   the computation, cites its published description and derives the largest difference from the CPU.
   Follow the convention in `engine/src/gpu/tiled_kernel.h`. Decide special values by bits, and mark
   results whose order of operations matters `precise`.
2. For the same bits as the CPU, repeat its operations in its order with the `f64_` functions, and add
   the kernel to the table behind `float64_declarations`.
3. Add the file to `starbench_embed_kernels` in `engine/CMakeLists.txt`.
4. Set `ProcessDeclaration::gpu` with the tolerance, or `fast_gpu` with its tolerance, its share of
   outliers, `may_be_kept` and `outweighs_copying`.
5. Override `compute_on_gpu` or `compute_fast_on_gpu`: compute the parameters on the host and call
   `detail::run_tile_kernel`. Give work on the CPU a part of the context, so that progress runs from 0
   to 1 once. Hand what the kernel does not cover to the CPU and call `report_processor`.
6. A pointwise process that is used as an adjustment can derive from `PointwiseAdjustment`.
7. Add a test that tries to break the tolerance with extreme parameters and samples.

## Tests

The tests with a device run on every usable device, with validation, and fail on any validation
message. Without a device they are skipped, and without the validation layer they run without it.
`STARBENCH_REQUIRE_GPU=1` and `STARBENCH_REQUIRE_VALIDATION=1` turn both into failures; the
continuous integration sets them on Linux.

| Test | What it covers |
|---|---|
| `tests/gpu_test.cpp` | the interface: devices, transfers, the rules for kernels, sequences, threads, lifetimes |
| `tests/tile_plan_test.cpp`, `tests/tiled_kernel_test.cpp` | plans; margins, passes, chains, memory allowance and reservations, progress, cancellation; that every shipped kernel compiles, and every variant of those compiled for their settings |
| `tests/float64_gpu_test.cpp` | each `f64_` operation in each way against the CPU, and the self-test |
| `tests/spirv_float_controls_test.cpp` | the float controls in the compiled module, and whether each kernel divides as declared; needs no device |
| `tests/exact_gpu_processes_test.cpp` | the bits of reference paths with a tolerance of 0 |
| `tests/adaptive_histogram_equalisation_gpu_test.cpp` | the bits of Adaptive Histogram Equalisation: results, tables and cut heights; its memory plan and the bounds on a submission |
| `tests/midtone_transfer_gpu_test.cpp`, `tests/arcsinh_stretch_gpu_test.cpp`, `tests/dynamic_range_compression_gpu_test.cpp` | reference paths with a tolerance |
| `tests/fast_gpu_processes_test.cpp`, `tests/masked_stretch_fast_test.cpp` | the fast variants |
| `tests/process_test.cpp` | for each process with a GPU path: tolerance on difficult images, tiles, progress, cancellation, failures |
| `tests/document_gpu_test.cpp` | layers, renders, cache and history with a device |
| `tests/integration_gpu_test.cpp`, `tests/frame_combination_gpu_test.cpp` | the combination of frames: each method, small devices, any sharing, failures at each step |
| `tests/median_gpu_test.cpp` | the medians of discs: difficult planes, strips, little memory, cancellation, and the processes that use them |
| `tests/resampling_gpu_test.cpp` | the resampling of frames: maps of every kind, strips, failures, several frames at once, whole runs |
| `cli.integrate_gpu_result`, `cli.combine_gpu_result` | the files that the command line writes with and without a device |

`tests/engine_benchmark.cpp` measures and is no test. `process <image> <process> gpu` times the parts
of the tile loop. `chain cpu|gpu 24|60 1|3 1|2|4` renders a stack of one, two or four adjustments
without a render cache. With `slider`, for two or four adjustments, it times changes to the top layer with
the cache.
