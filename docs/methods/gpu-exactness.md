<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# GPU exactness

Used by: [Adaptive Histogram Equalisation](../processes/adaptive_histogram_equalisation.md),
[Arcsinh Stretch](../processes/arcsinh_stretch.md),
[Auto Stretch](../processes/auto_stretch.md),
[Balanced Stretch](../processes/balanced_stretch.md),
[Colour Balance](../processes/colour_balance.md),
[Colour Ranges](../processes/colour_ranges.md),
[Convolution](../processes/convolution.md),
[Curves](../processes/curves.md),
[Dark Structure Enhancement](../processes/dark_structure_enhancement.md),
[Detail-Preserving Stretch](../processes/detail_preserving_stretch.md),
[Dynamic Range Compression](../processes/dynamic_range_compression.md),
[Gaussian Blur](../processes/gaussian_blur.md),
[Histogram Stretch](../processes/midtone_stretch.md),
[Invert](../processes/invert.md),
[Linear Fit](../processes/linear_fit.md),
[Masked Stretch](../processes/masked_stretch.md),
[Multiscale Detail](../processes/multiscale_detail.md),
[Neutral Background](../processes/neutral_background.md),
[Saturation](../processes/saturation.md),
[SCNR](../processes/green_cast_removal.md),
[Star Stretch](../processes/star_stretch.md),
[Statistical Stretch](../processes/statistical_stretch.md),
[Unsharp Mask](../processes/unsharp_mask.md),
[Wavelet Noise Reduction](../processes/wavelet_noise_reduction.md),
[Wavelet Sharpening](../processes/wavelet_sharpening.md),
[Star Alignment](../procedures/star_alignment.md),
[Integration](../procedures/integration.md),
[Masters](../procedures/masters.md),
[Preprocessing](../procedures/preprocess.md),
[Local Normalisation](../procedures/local_normalisation.md),
[Drizzle Integration](../procedures/drizzle_integration.md).
For every process that Starbench computes itself, the section GPU of its page says whether it has a
path for a GPU device or runs on the CPU only.

A graphics card can compute many processes faster than the processor, but its arithmetic follows
looser rules. This page says when Starbench uses a GPU device, how far a result from it can differ
from the result of the CPU, and how many processes give the same result to the last bit.

## Symbols

| Symbol | Meaning |
|---|---|
| $a$ | a sample of the result of the CPU |
| $b$ | the same sample of the result of the GPU device |
| $\tau$ | tolerance: the bound a process declares |
| $\mathrm{rd}(z)$ | the 64-bit floating-point number nearest to $z$; of two equally near ones, the one whose last bit is 0 |
| $x$, $y$ | two 64-bit floating-point numbers |

## Which path runs when

The CPU computes the result that everything else is measured against. For a GPU device a process can
declare two computations:

- **Reference path** (`ProcessDeclaration::gpu`). Its declared tolerance bounds the difference to the
  CPU for every input and every valid setting. A tolerance of 0 means the same bits, where every NaN
  counts as equal to every other NaN.
- **Fast variant** (`ProcessDeclaration::fast_gpu`). It computes in 32-bit floating point and has a
  larger tolerance, which holds for samples from 0 to 1. Processes that decide something at a
  threshold may exceed it in a few samples; their declaration says how many the tests allow.

A process can have both, one of them, or none:

| Paths | Processes |
|---|---|
| Reference path and fast variant | Colour Balance, Convolution, Curves, Gaussian Blur, Masked Stretch, Neutral Background, Unsharp Mask |
| Reference path only | Adaptive Histogram Equalisation, Arcsinh Stretch, Auto Stretch, Balanced Stretch, Colour Ranges, Dark Structure Enhancement, Detail-Preserving Stretch, Dynamic Range Compression, SCNR, Histogram Stretch, Invert, Linear Fit, Multiscale Detail, Saturation, Star Stretch, Statistical Stretch |
| Fast variant only | Wavelet Noise Reduction, Wavelet Sharpening |
| None | every other process; it runs on the CPU |

Where the reference path is asked for and a process has none, the CPU computes. The fast variant runs
only with a GPU device, when it is asked for, and when the process has one. Otherwise the request
counts as one for the reference path. Both paths can hand over settings or images they do not cover;
the section on edge cases says to whom.

Code: `engine/src/process/process.cpp`, functions `apply` and `compute_reference`;
`engine/include/starbench/process.h`, type `GpuAccuracy`;
`engine/include/starbench/process_declaration.h`, types `GpuImplementation` and
`FastGpuImplementation`.

| Where | Device | What is asked for |
|---|---|---|
| Apply in the program | the one chosen in the Device menu | The reference path. Only a process whose declaration lets a program keep the fast variant (`may_be_kept`) applies with it; today that is Masked Stretch alone. |
| Exact preview in a process window | the one chosen in the Device menu | The fast variant if there is one, otherwise the reference path. While the CPU is chosen, processes whose work outweighs copying the image (`outweighs_copying`) preview with the fast variant all the same, if there is a discrete or integrated graphics card: Convolution, Gaussian Blur, Unsharp Mask, Wavelet Noise Reduction and Wavelet Sharpening. Masked Stretch does not, so that its preview shows the bits Apply gives. |
| Reduced preview that may appear first | always the CPU | |
| Adjustment layers | the one chosen in the Device menu | as for Apply |
| `starbench-cli apply` | the CPU; a GPU device with `--device gpu` or `--device gpu:<index>` | The reference path; the fast variant with `--gpu-accuracy fast`, which needs a GPU device. A note says when a process does not have what was asked for. |
| Python | the CPU; a GPU device with `device=` | The reference path; the fast variant with `gpu_accuracy="fast"`. |
| MCP server | the one chosen in the Device menu, or `cpu` or `gpu` in the call | The reference path. `accuracy` set to `fast` acts only for a process whose fast variant may be kept. |

So Wavelet Noise Reduction and Wavelet Sharpening use a GPU device for previews, and on the command
line and in Python when the fast variant is asked for. Apply, adjustment layers and the MCP server
compute them on the CPU.

Without a stored choice the program starts with the device chosen automatically if it is a discrete
or an integrated graphics card, otherwise with the CPU. The Device menu does not offer software
drivers.

Code: `app/src/compute_devices.cpp`, functions `step_accuracy`, `preview`, `default_device` and
`offered_device`; `app/src/image_session.cpp`, functions `start_quick` and `apply_to_document`;
`engine/src/document/document.cpp`, functions `layer_runs_fast` and `layer_context`;
`cli/main.cpp`, function `run_apply`; `python/starbench/_processes.py`, function `apply`;
`app/src/mcp_tools.cpp`, function `run_process`.

### When the device fails

- Too little memory on the device: the CPU computes the result, and the process says so in a caution.
- Any other failure of the device goes to the caller; the engine does not change to the CPU by itself.
  - A step or a preview with the fast variant is computed again as it would be without that variant.
  - A preview without that variant ends with a message.
  - A step with the reference path stops, and the image stays as it was. A process window offers to
    run it on the CPU. A process without a window, such as Invert, reports the failure in the status
    line; choose the CPU in the Device menu and apply it again.
  - Adjustment layers are computed again on the CPU, with a warning in the console.
  - `starbench-cli` writes no output and names `--device cpu`. Python raises `GpuError`. The MCP server
    reports the failure and names the device `cpu`.

Code: `engine/src/process/process.cpp`, function `apply`; `app/src/image_session.cpp`, functions
`run_on_device` and `render_fallback_text`; `app/src/process_window.cpp`, function `offer_cpu`.

### Combining frames

Combining frames is no process of this kind, and the tables above do not cover it. It has no fast
variant, and its device is chosen on its own:

- Integration, Masters, Local Normalisation, Drizzle Integration and Preprocessing use the device chosen
  in the Device menu, from their windows and through the MCP server.
- The commands `integrate`, `combine`, `normalise`, `drizzle` and `preprocess` use the CPU, or a GPU
  device with `--device`. In Python the argument `device` does the same.
- Of Local Normalisation a device combines the reference made from the best frames, of Drizzle
  Integration the first result. The rest of these two runs on the CPU.
- Preprocessing hands its device on to its steps.

If the device fails while it combines frames, the CPU takes over the remaining rows, and the report
says from which row on. The result is the same, since both give the same bits.

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`;
`engine/src/frames/frame_combination.cpp`, function `combine_frames`;
`engine/src/preprocessing/preprocessing_run.cpp`, function `run_plan`.

### Registering frames

Star Alignment is no process of this kind either. A device resamples its frames, with Lanczos-3 and bicubic;
everything else runs on the CPU. The window, the MCP server and Preprocessing use the device chosen in the
Device menu, the commands `register` and `preprocess` and Python the one they are given.

If the device fails, the CPU resamples the frames that were not finished, and the report says so. The
result is the same, since both give the same bits.

Code: `engine/src/frames/registration.cpp`, function `register_frames`;
`engine/src/frames/resampling_device.cpp`, function `first_pass`.

## What the words mean

The pages of the processes describe a result from a device with these words.

**Within a bound.** Every finite sample of the two results differs by at most the declared tolerance:

$$
\lvert a - b \rvert \le \tau
$$

Code: `engine/include/starbench/process_declaration.h`, type `GpuImplementation`.
Starbench's choice: one number for each process, derived from an analysis of the rounding errors of
its kernel, so that it holds for every input and every valid setting.

A sample without a value (NaN) in one result has none in the other either. A sample that is infinite
in one is the same infinity in the other. A zero counts as 0 whatever its sign.

**Bit-equal.** $\tau = 0$, and more: the bits of every sample are the same, including the sign of a
zero. Only a NaN is not compared bit by bit; every NaN counts as equal to every other NaN.

**Fast variant.** A second, quicker computation in the 32-bit floating point of the device. Its
tolerance holds for samples from 0 to 1. Samples outside this range can differ by more, in proportion
to their size. Where a process decides at a threshold, a value very near to it can be decided the
other way, and that sample changes by more than the tolerance. The declaration then names the share
of samples (`outlier_fraction`) the tests accept beyond the tolerance on their images. How many
there are depends on the image, so this share is no bound.

**CPU only.** There is no kernel for the computation. A chosen device changes nothing.

## Which accuracy to take

Take the reference path for results you keep. Apply, the command line, Python and the MCP server use
it unless something else is asked for. The fast variant serves
to look at a result while you change the settings, and on the command line and in Python where
speed matters more than the last digits. For Masked Stretch the program keeps results of the fast
variant. Choose the CPU in the Device menu if you want the exact result there.

## The bound of each kernel

A kernel is a small program that runs on the device. The bounds are those the processes declare,
each for the whole process.

| Process | Kernel | Agreement with the CPU |
|---|---|---|
| Colour Balance, Neutral Background, Linear Fit, Invert | `engine/src/processes/channel_scale.comp` | bit-equal |
| Adaptive Histogram Equalisation | `engine/src/processes/adaptive_histogram_equalisation.comp`; for the curves `engine/src/processes/equalisation_places.comp`, `engine/src/processes/equalisation_blocks.comp`, `engine/src/processes/equalisation_nodes.comp`, `engine/src/processes/equalisation_sums.comp`, `engine/src/processes/equalisation_tables.comp` | bit-equal |
| Colour Ranges | `engine/src/processes/colour_ranges.comp` | bit-equal |
| Convolution | `engine/src/processes/convolution.comp` | bit-equal |
| Curves | `engine/src/processes/curves.comp` | bit-equal |
| Gaussian Blur; Unsharp Mask without its additional rules; Convolution with a round Gaussian | `engine/src/processes/gaussian_smoothing.comp` | bit-equal |
| SCNR | `engine/src/processes/green_cast_removal.comp` | bit-equal |
| Masked Stretch | `engine/src/processes/masked_stretch.comp` | bit-equal |
| Saturation | `engine/src/processes/saturation.comp` | bit-equal |
| Dark Structure Enhancement, Multiscale Detail: the medians of radius 8 to 64, the rest on the CPU | `engine/src/multiscale/disc_median.comp` | bit-equal |
| Dynamic Range Compression with Medians | `engine/src/multiscale/disc_median.comp`, `engine/src/multiscale/small_disc_median.comp`, and the two kernels of the process | bit-equal |
| Unsharp Mask with Deringing, with Star protection, or with Brightness only on a colour image | `engine/src/processes/unsharp_mask.comp` | bit-equal |
| Arcsinh Stretch | `engine/src/processes/arcsinh_stretch.comp` | within 1.2e-7 |
| Dynamic Range Compression with Wavelets | `engine/src/processes/dynamic_range_compression.comp`, `engine/src/processes/dynamic_range_compression_image.comp` | within 2e-7 |
| Histogram Stretch, Auto Stretch, Balanced Stretch, Statistical Stretch, Star Stretch without Profile hardness and Colour keeping | `engine/src/processes/midtone_transfer.comp` | within 5e-7 |
| Star Stretch with Profile hardness or Colour keeping | `engine/src/processes/star_stretch.comp` | within 5e-7 |
| Detail-Preserving Stretch | `engine/src/processes/detail_preserving_stretch.comp` | within 2e-5 |
| Integration, Masters, the reference of Local Normalisation, the first result of Drizzle Integration, also in Preprocessing | `engine/src/frames/integration.comp` | bit-equal |
| Star Alignment, also in Preprocessing: the resampling with Lanczos-3 and bicubic | `engine/src/frames/resampling.comp` | bit-equal |

One more kernel, `engine/src/gpu/median.comp`, finds the median of samples on the device for Dynamic
Range Compression. It gives exactly the median the CPU finds for the same samples.

The fast variants:

| Process | Kernel | Agreement with the CPU for samples from 0 to 1 |
|---|---|---|
| Colour Balance, Neutral Background | `engine/src/processes/channel_scale_fast.comp` | within 2e-6 |
| Gaussian Blur | `engine/src/processes/gaussian_smoothing_fast.comp` | within 2.5e-5 |
| Unsharp Mask | `engine/src/processes/gaussian_smoothing_fast.comp`, `engine/src/processes/unsharp_mask_fast.comp` | within 1e-4; the tests accept a share of 1e-5 of the samples beyond it |
| Convolution | `engine/src/processes/convolution_fast.comp`, `engine/src/processes/gaussian_smoothing_fast.comp` | within 1e-4 |
| Curves | `engine/src/processes/curves_fast.comp` | within 1e-4 |
| Masked Stretch | `engine/src/processes/masked_stretch_fast.comp` | within 1e-4 |
| Wavelet Noise Reduction | `engine/src/processes/wavelet_fast.comp` | within 3e-4; the tests accept a share of 1e-3 of the samples beyond it |
| Wavelet Sharpening | `engine/src/processes/wavelet_fast.comp` | within 1e-3; the tests accept a share of 1e-4 of the samples beyond it |

For comparison: one step of a 16-bit file is 1/65535, about 1.5e-5.

## Why the bits can be the same

The CPU computes the bit-equal processes in 64-bit floating point and rounds to 32-bit floats at
fixed places, at the latest at the result. The standard for floating point fixes the result of every
basic operation: it is the exact result, rounded once. For $\circ$ as one of $+$, $-$, $\times$ and
$/$:

$$
\text{result of } (x \circ y) = \mathrm{rd}(x \circ y)
$$

Code: `engine/src/gpu/float64.glsl`, functions `f64_add`, `f64_sub`, `f64_mul` and `f64_div`.
Source: [S1], clauses 4.3.1 and 5.4.1.

A kernel that carries out the same operations on the same numbers in the same order therefore gets
the same bits. Two things have to hold. The CPU must not join a product and a sum into one operation
with a single rounding, as many processors can; Starbench is compiled so that it does not
(`cmake/StarbenchFloatingPoint.cmake`). And the device must round as the standard says, which the
interface for GPU devices does not promise.

Functions such as the logarithm and the power are not fixed by the standard. Kernels that need them,
such as that of Arcsinh Stretch, are within a bound and not bit-equal.

## Two ways to compute with 64 bits

The operations with 64-bit numbers exist in two forms. A kernel takes these operations in one form and
never mixes the two. Five kernels also compute with the device's own 64-bit numbers besides them; they
are named at the end of this section.

- **Emulation.** The numbers are taken apart, and everything is computed with 32-bit integers.
  Integer arithmetic is exact on every device, so this form needs no 64-bit floating point of the
  device.
- **Native.** The device computes with its own 64-bit numbers. The kernel asks the device to round to
  the nearest number, to keep very small numbers, and to join no operations. This form runs faster.
  A device may return a quotient that is not the nearest number. The native form therefore compares it
  with its neighbour and takes the nearer of the two.

Code: `engine/src/gpu/float64_way.cpp`, function `float64_way`; `engine/src/gpu/float64.glsl`,
function `f64_round_pack`; `engine/src/gpu/float64_native.glsl`, functions `f64_add` and
`f64_correct_quotient`.

A device gets the native form only if it offers what that form needs and passes a self-test. The
test runs when such a kernel is first used after the start of the program. It computes every
operation that the kernel may use on 45,056 pairs of numbers: 11 kinds, such as random bits, very
small and very large numbers and ties of the rounding, with 4096 pairs each. Every result must be
the one of the CPU. Kernels that divide and kernels that do not are judged apart. Where the device
fails, that kind of kernel gets the emulation, and the program's log says so. So the choice changes
the speed and never the result of a bit-equal process.

Five kernels need 64-bit floating point of the device in any case: that of Arcsinh Stretch, that of
Star Stretch with Profile hardness or Colour keeping, the two of Dynamic Range Compression, and that
of combining frames. On a device without it the CPU computes.

The medians of discs and the resampling of frames use the native form only. The emulation would take longer
than the CPU, so the CPU computes where the device does not get the native form.

## Edge cases

- **NaN** stays NaN on both sides. The bits inside a NaN can differ.
- **Infinities, zeros with a sign and very small numbers** are treated by the 64-bit arithmetic as
  the standard says ([S1], clause 6), in both forms.
- **Settings or images a kernel does not cover** go to the CPU on the reference path, so its bound
  holds for all of them. A fast variant hands them to the reference path, which can hand them on to
  the CPU, or directly to the CPU. Its bound holds for samples from 0 to 1, but for the share given in
  the table. The page of each process names these cases.
- **Large images** are computed in tiles. The result does not depend on the size of the tiles.

## Accuracy

The reasoning behind each bound stands at the top of the kernel's file, or of the file of its
process. The tests compare results of the CPU and of the device, on images that also hold NaN,
infinities and very small and large numbers. They run on every device of the machine that
Starbench can use:

- `tests/exact_gpu_processes_test.cpp` compares the bits of most bit-equal processes, with the native
  form and with the emulation.
- `tests/adaptive_histogram_equalisation_gpu_test.cpp` does the same for Adaptive Histogram
  Equalisation.
- `tests/integration_gpu_test.cpp` and `tests/frame_combination_gpu_test.cpp` do the same for
  combining frames.
- `tests/median_gpu_test.cpp` and `tests/resampling_gpu_test.cpp` do the same for the medians of discs and
  for resampling.
- `tests/midtone_transfer_gpu_test.cpp`, `tests/arcsinh_stretch_gpu_test.cpp`,
  `tests/dynamic_range_compression_gpu_test.cpp`, `tests/star_stretch_test.cpp` and
  `tests/detail_preserving_stretch_test.cpp` check bounds.
- `tests/fast_gpu_processes_test.cpp` checks each fast variant against its tolerance and its share of
  samples beyond it.
- `tests/float64_gpu_test.cpp` compares every operation with 64-bit numbers, in both forms.

What a developer needs to know to write a kernel is on the page [GPU](../developer/gpu.md).

## Sources

- [S1] IEEE 754-2019, the standard for floating-point arithmetic, clauses 4.3.1, 5.4.1 and 6. Used
  for: the result of the basic operations and the treatment of infinities, NaN and signed zeros.
