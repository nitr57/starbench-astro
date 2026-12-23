<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Invert

`invert` · Menu: Tone · Linear data: no · GPU: bit-equal

Invert turns the image into its negative: bright becomes dark and dark becomes bright. Every sample
$v$ becomes $1 - v$.

## When to use it

- You look for faint structure in a stretched mono image, such as a hydrogen-alpha stack. Dark dust
  and the edges of faint halos are often easier to see dark on a light ground.
- You want to invert part of a layer mask. Choose Layer › Edit Mask, select the part and then choose
  Invert. To invert the whole mask, use Layer › Invert Mask.
- To swap what is selected and what is protected, use Invert Selection in the Selection menu. It
  leaves the image alone.
- Do not invert an image before steps that need linear data, such as
  [Gradient Removal](gradient_removal.md) or
  [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md). The samples of
  an inverted image no longer grow with the light. Make the image visible with
  [Histogram Stretch](midtone_stretch.md) or [Auto Stretch](auto_stretch.md) first, and invert then.

## In the program

Invert has nothing to set, so it has no window and no preview. It applies at once, as one step that
Edit › Undo takes back. You can start it from:

- the entry **Invert** in the group Tone of the Process menu;
- Ctrl+I;
- the entry in the Processes panel; dragged onto an image window, it inverts that image;
- a process icon of Invert on the workspace, by opening it or dragging it onto an image window;
- a step of a workflow that holds Invert.

It acts on the active layer of the active image, or on the layer's mask while Layer › Edit Mask is
chosen. The status line says what happened. The entry is greyed out while no image is open, while
another step runs on the image, and while the active layer is a group or an adjustment layer without
a pixel layer to act on. Its tip gives the reason.

Invert can also be an adjustment layer (Layer › New Adjustment Layer). It then inverts what lies
below it and leaves the pixels of the layers as they are.

The display stretch of the window stays as you set it. The automatic display stretch does not
brighten an image whose background is already bright, and an inverted deep-sky image is one.

## Parameters

<!-- BEGIN GENERATED PARAMETERS invert -->

This process has no parameters.

<!-- END GENERATED PARAMETERS invert -->

## Method

1. Each sample of each channel is subtracted from 1 and rounded to a 32-bit float. No sample depends
   on another one.

   Code: `engine/src/processes/invert.cpp`, type `Invert`, function `compute`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $v$ | a sample of the image; 0 is black and 1 is white |
| $v'$ | the same sample in the result |

$$
v' = 1 - v
$$

Code: `engine/src/processes/invert.cpp`, type `Invert`, function `compute`;
`engine/src/process/float_result.h`, function `float_result`.
Starbench's choice: the difference to 1 swaps black (0) and white (1) and keeps the distances
between all brightnesses.

The difference is computed in double precision and rounded once, so the result is always the 32-bit
float nearest to $1 - v$. How exactly inverting twice gives a sample back depends on its value:

- Values from 0.5 to 2 come back bit for bit, and so do all multiples of $2^{-24}$ from 0 to 1. Only
  -0 comes back as +0.
- Other values from 0 to 0.5 are stored in finer steps than their inverses. They come back within
  $2^{-25}$, about 0.00000003.
- Values below 0 or above 2 come back within the rounding of the two differences.

`tests/invert_test.cpp` checks the first two.

## Edge cases, NaN and colour

- NaN: stays NaN. An infinite value becomes infinite with the other sign.
- Values outside 0 to 1: nothing is clipped. A value above 1 becomes negative, and a negative value
  becomes larger than 1; 1.25 becomes -0.25. An image kept in data numbers, with values up to 65535,
  is not refused, and nearly all its values become negative. The program scales such a file to 0 to
  1 when it opens it, unless you switched that off in the settings.
- Colour, alpha and further channels: every channel is inverted alike, also those after the third. A
  colour image turns into its complementary colours.
- Selection and mask: a selection mixes the inverted sample with the old one by its weight. A pixel
  outside the selection keeps its bits. A mask holds values from 0 to 1 and stays within them.

## GPU

<!-- BEGIN GENERATED GPU invert -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU invert -->

Invert has a reference path and no fast variant. With a GPU device chosen in the Device menu, Invert
runs there, as a step and as an adjustment layer. On the command line it needs `--device gpu`, and
in Python `device=`; without them the CPU computes. The MCP server takes the device of the Device
menu unless the call names one. Asking for the fast variant changes nothing, and Invert has no
preview. The result is the same on every path. The general rule, also for a device that fails, is on
the page [GPU exactness](../methods/gpu-exactness.md).

The result is bit-equal because the kernel multiplies the sample by -1 and adds 1 with 64-bit
arithmetic. The product is exact, so the sum is rounded once to the same double, and then to the
same float, as on the CPU. The analysis stands at the top of
`engine/src/processes/channel_scale.comp`, and `tests/exact_gpu_processes_test.cpp` compares the
bits. There is no fast variant because its kernel would leave the sign of infinite values as it is,
and because inverting costs less than taking the image to the device.

## From the command line and Python

- `starbench-cli apply invert input.xisf output.xisf`; see [Command line](../cli.md). A display
  function stored in the input is left out of the output, because it was made for the image before.
  A floating-point input in data numbers is divided by 65535 first, unless you add `--as-stored`.
- `starbench.invert(image)`; see [Python](../python.md). The image is changed in place.

## Sources

There is no outside source. The code names none for this process.

## See also

- [Curves](curves.md), for a curve of your own, on all channels or on one
- [Histogram Stretch](midtone_stretch.md), to make a linear image visible first
- [Layers and masks](../user/layers-and-masks.md)
- [Selections and tools](../user/selections-and-tools.md)
- [GPU exactness](../methods/gpu-exactness.md)
