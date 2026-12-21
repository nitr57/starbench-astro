<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# GPU exactness

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Processes on a GPU device

<!-- MOVED FROM docs/architecture.md 10698-10783 -->

**Exact kernels in two ways.** The prelude's functions (`f64_add`, `f64_div` and the others) have
two definitions, and a kernel takes one of them whole, never a mix (`gpu/float64_way.h`):

- *The emulation* (`gpu/float64.glsl`) computes in 32-bit integers on pairs of words, which needs
  no 64-bit support of the device and does not depend on its rounding, flushing of subnormal
  numbers or fusing of operations. Sums and products of two normal numbers, the usual case, skip
  the checks for special values and round with constant shifts, the sum of two floats whose
  exponents differ by at most 29 is exact in a double and needs no rounding at all
  (`f64_add_floats`, for the pairs of samples of the Gaussian), and a division is a loop of 64
  steps.
- *The native way* (`gpu/float64_native.glsl`) computes with the device's doubles. The compiled
  kernel gets the float controls for 32 and 64 bits (preserving subnormal numbers, signed zeros,
  infinities and NaN, rounding to nearest) and `NoContraction` on every floating-point
  conversion and operation, set on the SPIR-V by `gpu/vulkan/spirv_float_controls.h` because
  GLSL cannot declare the modes for two widths, so sums, products and conversions are correctly
  rounded and never fused or folded. A quotient comes from the device's division, which Vulkan
  does not require to be correctly rounded, and is corrected with the remainder that one fused
  multiply-add (`OpFmaKHR`) gives exactly; operands whose remainder could leave the normal range
  (subnormal, huge or tiny quotients), zeros, infinities and NaN take a scaled or a decided path.
  Kernels without a division need no fused multiply-add and take this way also on a device
  without it.

Each exact kernel declares whether it divides (`float64_declarations` in `gpu/tiled_kernel.h`,
proved by a test: a kernel declared to divide does not compile with the prelude without division).
On a device a kernel takes the native way if the device offers what that way needs (64-bit
floats, the float controls, and for a kernel that divides the fused multiply-add) and has passed
the self-test of that way, else the emulation. The self-test runs at the first use of an exact
kernel on a device, once per process for kernels with division and once for those without: a
kernel (`gpu/float64_check.comp`) computes every operation of the prelude on eleven classes of
4096 pairs of doubles from a fixed seed (random bits, nearby exponents, values of images, results
near the subnormal range and near overflow, special values, floats at the ends of their range,
ties of the rounding to float, subnormal quotients and operands), and every result must be the
CPU's. The verdicts stay in memory for the device and its driver. A device that fails takes the
emulation for that kind of kernel, and the program's log says so in one line; the choice never
depends on the Vulkan version or the device's name. The software device has neither the float
controls nor the fused multiply-add and always takes the emulation. In both ways NaN results are
a NaN, whose payload and sign are not part of the bit equality. `tests/float64_gpu_test.cpp`
compares every operation of both preludes with the CPU, and the tests of the exact processes run
in every way the device takes, the native one and the emulation forced.
The engine is compiled without fusing a product and a sum
(`-ffp-contract=off`, `/fp:precise`), so that the CPU keeps the order of operations of its source.
Statistics stay on the CPU: `neutral_background` measures its median and MAD there and passes the
corrections to the kernel as the bits of doubles, and `linear_fit` fits its lines there.
`gaussian_blur` and `unsharp_mask` (each channel on its own, without deringing and star
protection; Brightness only of other than three channels is the same computation) run in two
passes with a margin of the kernel's reach (a blur above radius 100, through the Fourier transform,
stays on the CPU); the mirroring at the image's borders uses image
coordinates, and the folding moves no position farther than its neighbour lies, so tile edges are
never mirrored. A pixel whose whole reach lies inside the image skips the mirroring, whose integer
divisions took longer than the arithmetic of the fast variant. A channel with a NaN or infinite
sample uses the normalised convolution, as on the CPU, after a scan for such samples on the CPU. A
tile limit smaller than the reach is refused with `GpuError`. `unsharp_mask` with Deringing,
Star protection or Brightness only runs `unsharp_mask.comp`, a program of passes in the
constant buffer like `wavelet_fast.comp` (`unsharp_mask_gpu.cpp` writes it): the Gaussian and
starlet smoothings, the local minima and maxima of the openings (windows clipped to the image,
large ones split into an inner window and spread centres), the bright compact parts, the share
with its division, the 9 x 9 spread, the protected part with the ramp's division, and the result,
each step the CPU's in the prelude's 64-bit arithmetic, on every channel at once; the steps on
the brightness (the joint weight of three channels, Brightness only) run on channel 0, whose
planes the channels then read. The final pass of Brightness only takes the same two limits
from the host for every tile, each as both words of a double. Each pass covers only the part
of the padded tile that the passes after it read. The margin is the reach of the whole chain
(ceil(4 radius) + 4 +
2 max(ceil(2 radius), 8) + 2 with the star protection, 406 pixels at radius 50); the scratch
buffer holds only the planes still to be read, each given back after its last reader. The
results are the CPU's bit for bit for every tiling; a tile limit below the margin is refused
with `GpuError`. `convolution` computes on the device exactly where the CPU takes the direct
sums, since the Fourier transform in tiles gives other bits: the separable Gaussian (shape 2,
aspect ratio 1) through the kernel of `gaussian_blur`, the factor of the sum without Keep
brightness on the CPU, and every other kernel of at most 4096 weights other than 0 through
`convolution.comp`, which adds the CPU's products in its order (rows from the top, weights from
the left) in the prelude's arithmetic, with the CPU's rules for samples without a value (the
division of the normalised convolution included) in the channels that have one, and the margin
of the kernel's reach. A kernel of at most 120 such weights takes the direct way on every image
(`taps_always_direct`, the smallest cost of the tiled way); for a larger one the run measures
the ranges of magnitudes as the CPU does, for a kernel image with the image's channels each
kernel on its own channel. The device computes a run only where every channel's kernel takes
the direct way and the image's sides are at most 2^30 pixels (`device_takes_image`: the
kernels compute positions and the mirror's period of twice a side as 32-bit signed integers).
A kernel without a weight other than 0 (a flat kernel image less its background) gives 0, as
on the CPU. Tiles hold at most about 1.3e10 / weights pixels, so that one submission works no
longer than one of the widest Gaussian, also where the caller allows larger tiles. Absolute
and Rescaled are applied on the CPU to either result. Where the CPU transforms for any
channel, the CPU computes the run and the step says so. `wavelet_noise_reduction`,
`wavelet_sharpening` and `pixel_math` have no GPU implementation (but the first two have a fast
variant, below); `pixel_math.cpp` says why no tolerance can hold for expressions.

## Fast variants

<!-- MOVED FROM docs/architecture.md 10793-10878 -->

- **Fast variants.** A process may also have a fast variant (`ProcessDeclaration::fast_gpu`): a
  kernel in native 32-bit floating point that agrees with the CPU result within a declared
  tolerance on samples from 0 to 1, rather than bit for bit. The caller asks for it explicitly
  with `ExecutionContext::gpu.accuracy = GpuAccuracy::fast`; the default,
  `GpuAccuracy::reference`, is what the command line, Python and MCP use unless they are asked
  for the fast variant (`apply --gpu-accuracy fast`, `gpu_accuracy="fast"`, the `accuracy`
  argument of `apply_process`). The program's previews ask for it. Its steps ask for it only
  where the declaration allows a program to keep the variant's results
  (`FastGpuImplementation::may_be_kept`), which only `masked_stretch` does: there the tolerance
  is far below one level of 16-bit data and the variant is many times faster than the exact
  kernel, whose work grows with the steps. The step then runs on the device chosen in the Device
  menu with the variant, and the preview of such a process runs only where the step runs (not on
  the preview device while the processor is chosen), so that preview and step give the same bits
  (`step_accuracy` in `app/src/compute_devices.h`); a GpuError of the variant makes the step
  fall back to the reference, as the preview does. The history keeps a step computed on a device,
  with either accuracy, as it came out: such a step is not repeatable, so its result stays in
  memory or goes to disk and is never recomputed on another path (`repeatable` in
  `document.cpp`); undo and redo give it back bit for bit also without the device. The step's
  message in the console says that the result was computed on the GPU in 32-bit floating point
  and gives the bound; the exact result comes from choosing the processor in the Device menu.
  An adjustment layer of such a process renders with the variant as well, by one rule for every
  render: `Document::render` computes a layer with the fast variant exactly when the context names
  a device, asks for `GpuAccuracy::fast` and the declaration has `may_be_kept`
  (`layer_runs_fast` in `document.cpp`); a process whose fast variant may not be kept, used as a
  layer, keeps computing with the reference. The program's image session passes the Device menu's
  choice to every render of the layers alike (the preview of a layer being edited, each change,
  undo and redo, flattening and merging, saving and exporting, the render after a step and in its
  preview), so what the image shows while a layer is edited is, bit for bit, what flattening or
  exporting writes; the processor, or a device with the exact accuracy, renders the reference.
  The variant is part of the key of a cached composite (a mark after the layer in its chain): a
  render with the other accuracy takes no composite of the variant and computes from the first
  such layer up, while everything below it, and every document without such a layer, keeps its
  composites. A layer flattened with the variant keeps the pixels the image showed (kept or on
  disk, not recomputed); flattened on the processor it is the reference, recomputed. Nothing in
  the document records the variant: a layer is computed again with whatever the next render
  asks for, and pixels it was flattened into stay as they are. A failure of the device (lost,
  out of memory, an image too large) renders the layers again on the processor with the
  reference, with either accuracy and also in the render after a step (the step itself is done),
  and the console says so once in each failure episode, not at each render: an episode ends when
  a render of the image or of its preview computes an adjustment layer on the device without
  failing, and when the choice in the Device menu changes (`ImageSession::report_render_fallback`).
  A new choice in the Device menu renders again at once every open image whose picture depends
  on the accuracy (`Document::depends_on_accuracy`: a shown layer with such a variant) and whose
  render asked for the other one, fast against reference
  (`ImageSession::device_choice_changed`), as a change that is no step: the history and its
  steps are not computed again. An image with a step or render running follows when it ends;
  every other image is left alone, since its cache gives the same composite under either choice
  (the fast mark names no device, so a fast composite of one GPU serves another).
  Python's `Document.render`, `flattened_image` and the merging functions take `gpu_accuracy`
  as `apply` does; the MCP tools for layers render with the Device menu's choice. The variants
  are `colour_balance` and
  `neutral_background` (one scaling kernel), `curves` (each channel, either curve; the luminance
  mode, the identity and curves steeper than a secant of 8 use the exact kernel), `gaussian_blur`
  and `unsharp_mask` (two passes, sums in blocks of 16 taps; with its rules
  `unsharp_mask_fast.comp`, the exact kernel's program in 32-bit floats, where the bound it
  derives for the settings, the radius and the special values stays within 1e-4 and, with the
  star protection, no sample lies above 0 and below 2^-100 in magnitude (a share of such samples
  has no relative bound), and the exact kernel elsewhere. Brightness only blends scaling
  with addition near black, as in the fast wavelet kernel. A sharpened brightness within the
  bound of 0 can fall on the other side of 0 and take addition alone, so the declaration
  states an outlier fraction), `convolution` (`convolution_fast.comp`: the direct sums in 32-bit
  floats in blocks of 16 taps, whatever way the CPU takes, where the bound the kernel file
  derives for the number and magnitudes of the weights stays within 1e-4, decided for each
  channel with its own kernel and the way the CPU takes for it; Rescaled, kernels beyond that
  bound and the normalised convolution of a channel with samples without a value where the CPU
  transforms that channel's kernel or where the kernel has a weight other than 0 below 2^-64
  (`smallest_fast_normalised_weight`: as a float such a weight could vanish, and the usable
  share with it) take the exact way for the whole run; the separable Gaussian through the fast
  kernel of `gaussian_blur`), `wavelet_noise_reduction` and
  `wavelet_sharpening` (`wavelet_fast.comp`: the starlet decomposition, thresholds, dilation and
  reconstruction in one tile kernel driven by a list of operations, with a margin of the whole
  chain's reach; the noise is measured on the CPU exactly as the reference measures it and kept
  for the latest images, so that both use the same thresholds; sharpening whose gains add up to
  more than 20 runs on the CPU), and `masked_stretch` (`masked_stretch_fast.comp`: the black
  point, the sky and the midtone are measured on the CPU exactly as the reference measures them;
  the steps in 32-bit floats with a running error bound per pixel, and the pixels whose bound
  passes 8e-5 computed again exactly on the CPU; one-channel images of few values take the exact
  table of `masked_steps_table.h` instead; more than four channels run on the CPU). Each kernel
  file derives its tolerance. The noise reduction and sharpening decide at thresholds, and a
  coefficient within the error of its threshold can be decided the other way, which changes
  samples by up to the threshold: the declaration states the fraction of such samples the tests
  allow (`outlier_fraction`). Whether a variant is worth the copies to the device while the CPU
  is chosen is declared too (`outweighs_copying`): the pointwise variants are not, since the
  transfers take most of their time. The other stretches keep their 32-bit GPU implementation
  and have no fast variant, nor have `green_cast_removal` and `saturation`, pointwise processes
  whose previews the processor computes at about the speed of its memory.

## Edge cases

## Accuracy

## Sources
