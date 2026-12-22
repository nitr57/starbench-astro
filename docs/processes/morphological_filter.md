<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Morphological Filter

`morphological_filter` · Menu: Selection · Linear data: either · GPU: CPU only

Morphological Filter gives every pixel the brightest or the darkest value within a disk around it.
Bright areas grow or shrink by the radius of the disk, and their edges stay as sharp or as soft as they
were.

## When to use it

- A mask image is too tight around the stars or the object, or too wide. Grow it with **Dilate**, or
  shrink it with **Erode**.
- A mask image has specks you do not want, such as single stars in a mask of a nebula. **Open** removes
  bright details smaller than the disk, **Close** fills dark gaps smaller than it.
- To grow or shrink the selection of an image, use Selection › Grow Selection... and Shrink
  Selection... They run this filter on the selection.
- On the picture itself **Erode** is a crude way to make stars smaller, because it also darkens fine
  detail. Select the stars with [Star Selection](star_selection.md) first, so that the rest is left
  alone.
- To soften an edge, not move it, use [Gaussian Blur](gaussian_blur.md).
- It works the same way on linear and on stretched images, but its result counts as a stretched image.

## In the program

Morphological Filter is in the group Selection of the Process menu and in the Processes panel. Although
it stands beside the two processes that make a selection, it makes none: it changes the samples of its
target. This is the active layer of the active image, or the mask of that layer while Layer › Edit Mask
is chosen.

The preview is always computed on the whole image at full resolution, because the filter acts on single
pixels and on stars of a few pixels. It can also be an adjustment layer (Layer › New Adjustment Layer).

Which operation to take when:

| Operation | Bright areas | What else happens |
|---|---|---|
| **Dilate** | grow by the radius | dark gaps narrower than the disk close |
| **Erode** | shrink by the radius | bright details smaller than the disk vanish |
| **Open** | keep about their size | bright details into which the disk does not fit vanish |
| **Close** | keep about their size | dark gaps into which the disk does not fit are filled |

## Parameters

<!-- BEGIN GENERATED PARAMETERS morphological_filter -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Operation | `operation` | one of `dilate`, `erode`, `open`, `close` | `dilate` | What is taken within the disk.<br>`dilate` (Dilate): The brightest pixel: bright areas grow.<br>`erode` (Erode): The darkest pixel: bright areas shrink.<br>`open` (Open): Erode, then dilate: removes bright details smaller than the disk.<br>`close` (Close): Dilate, then erode: fills dark gaps smaller than the disk. |
| Radius | `radius` | real number from 0.5 to 100 px | `2` px | Radius of the disk in pixels: how far bright areas grow or shrink. Below 1 the disk is the pixel itself and nothing changes. |

<!-- END GENERATED PARAMETERS morphological_filter -->

- **Radius** need not be a whole number, but the disk consists of whole pixels. So the result changes
  only at the radii at which further pixels come into the disk: 1 adds the 4 edge neighbours, about
  1.42 the 4 diagonal ones as well.
- **Open** and **Close** run two passes with the same disk.

## Method

1. For every pixel, the largest (**Dilate**) or the smallest (**Erode**) sample of the same channel
   within the disk is taken.

   Code: `engine/src/multiscale/morphology.cpp`, function `disk_extreme`. Source: [S1].

2. **Open** erodes first and dilates the result; **Close** dilates first and erodes the result.

   Code: `engine/src/processes/morphological_filter.cpp`, type `MorphologicalFilter`.
   Source: [S1].

## Mathematics

The formulas are on the page [Morphology](../methods/morphology.md#dilation-and-erosion). The parameters
enter there as follows:

| Symbol | Meaning |
|---|---|
| $v(x, y)$ | sample of one channel in column $x$ and row $y$ |
| $r$ | parameter `radius`: radius of the disk in pixels, 0.5 to 100, default 2 |
| $\delta(v)$ | the result with `operation` set to `dilate` |
| $\varepsilon(v)$ | the result with `operation` set to `erode` |
| $\operatorname{open}(v)$, $\operatorname{close}(v)$ | the results with `open` and `close`, see [Opening and closing](../methods/morphology.md#opening-and-closing) |

The disk holds the pixels whose centre lies within $r$ of the centre of the pixel. Every result is one of
the samples of the image, so nothing is rounded. `tests/morphology_test.cpp` compares the filter bit for
bit on the CPU with a plain search of the whole disk.

## Edge cases, NaN and colour

- NaN: NaN and infinite samples keep their value and take no part in the results of their neighbours.
- Values outside 0 to 1: nothing is clipped. As every result is a sample of the image, no value appears
  that was not there before.
- Colour, alpha and further channels: every channel is filtered on its own, also an alpha channel and
  those after the third. The brightest red and the brightest green can come from different pixels, so
  new colours can appear at edges of a colour image.
- Selection and mask: a selection mixes the result with the image before by its weight. Apply the filter
  with Edit Mask on to change a layer mask.
- Borders: the disk is cut off at the border of the image.
- A radius below 1 changes nothing.

## GPU

<!-- BEGIN GENERATED GPU morphological_filter -->

The process runs on the CPU only.

<!-- END GENERATED GPU morphological_filter -->

There is one computation, on the CPU, whichever device is chosen; see
[GPU exactness](../methods/gpu-exactness.md).

## From the command line and Python

- `starbench-cli apply morphological_filter mask.xisf wider.xisf --operation dilate --radius 3`; see
  [Command line](../cli.md).
- `starbench.morphological_filter(image, operation="dilate", radius=3)`; see [Python](../python.md). The
  image is changed in place.

## Sources

- [S1] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008), section
  9.6. Used for: dilation, erosion, opening and closing of images with grey levels.

The sources of the fast computation, which does not change the result, are on the page
[Morphology](../methods/morphology.md#sources).

## See also

- [Star Selection](star_selection.md) and [Range Selection](brightness_selection.md), which make the
  masks this filter widens or tightens
- [Gaussian Blur](gaussian_blur.md), to soften a mask
- [Selections and tools](../user/selections-and-tools.md)
- [Morphology](../methods/morphology.md)
