<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Resample

`resample` · Menu: Geometry · Linear data: either · GPU: CPU only

Resample changes the number of pixels of the image. The field of view stays the same, apart
from a few columns and rows that an integer reduction can leave out at the edge.

## When to use it

- The image has more pixels than the seeing fills. A reduction averages neighbouring pixels, which lowers
  the noise and makes the image smaller. Reduce it before noise reduction and sharpening.
- The finished picture needs a certain width or height.
- An image should be enlarged for display or print. That adds pixels and no detail.
- To cut away a part or to add a border, use [Crop](crop.md).
- To bring frames onto each other, use [Star Alignment](../procedures/star_alignment.md).

## In the program

The window has the parameters below; fields that the choice in **Size by** does not use are switched off. The
line **Result** gives the size of the result, the memory that one layer of it takes, and how the pixels are
computed. The preview computes the whole image.

### Which way to take

| Size by | Take it for |
|---|---|
| Scale, Width, Height | a size of your choice with the proportions kept |
| Width and height | a size whose proportions may differ from those of the image; it can distort the picture |
| Integer reduction | binning by 2, 3 and so on after the exposure |
| Integer enlargement | looking at single pixels, or a size several times larger without new values |

For an integer reduction, **Average** lowers the noise most. **Median** ignores a single hot pixel or
cosmic ray in blocks of at least 2 × 2 pixels.

## Parameters

<!-- BEGIN GENERATED PARAMETERS resample -->

| Parameter | Identifier | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|
| Size by | `size_by` | one of `scale`, `width`, `height`, `width_and_height`, `integer_reduction`, `integer_enlargement` | `scale` | | How the new size is given.<br>`scale` (Scale): Both sides by the same percentage.<br>`width` (Width): A width in pixels; the height follows in proportion.<br>`height` (Height): A height in pixels; the width follows in proportion.<br>`width_and_height` (Width and height): Both in pixels; the proportions may change.<br>`integer_reduction` (Integer reduction): Blocks of Factor x Factor pixels become one, as binning does.<br>`integer_enlargement` (Integer enlargement): Each pixel becomes Factor x Factor pixels of its value. |
| Scale | `scale` | real number from 1 to 10000 % | `50` % | `size_by` is `scale` | The new size in percent of the image's: 50 % halves each side. Used with Scale. |
| Width | `width` | whole number from 1 to 1000000 px | `1000` px | `size_by` is `width` or `width_and_height` | The width of the result in pixels. Used with Width (the height follows in proportion) and with Width and height. |
| Height | `height` | whole number from 1 to 1000000 px | `1000` px | `size_by` is `height` or `width_and_height` | The height of the result in pixels. Used with Height (the width follows in proportion) and with Width and height. |
| Factor | `factor` | whole number from 2 to 64 | `2` | `size_by` is `integer_reduction` or `integer_enlargement` | How many pixels along each side become one (reduction) or how many one becomes (enlargement). Used with Integer reduction and Integer enlargement. |
| Combine by | `statistic` | one of `average`, `median`, `minimum`, `maximum` | `average` | `size_by` is `integer_reduction` | How a block of pixels becomes one: the average lowers the noise most; the median ignores a hot pixel or a cosmic ray; the minimum and maximum keep the darkest or brightest. Pixels without a value are left out. Used with Integer reduction.<br>`average` (Average): The mean of the block.<br>`median` (Median): The middle value of the block.<br>`minimum` (Minimum): The smallest value of the block.<br>`maximum` (Maximum): The largest value of the block. |
| Interpolation | `interpolation` | one of `auto`, `nearest`, `bilinear`, `bicubic`, `bspline`, `mitchell`, `lanczos3`, `lanczos4` | `auto` | `size_by` is `scale`, `width`, `height` or `width_and_height` | How the new pixels are computed from the pixels of the image (used with Scale, Width, Height and Width and height). When the image is reduced, every method but Nearest neighbour averages over the pixels that one new pixel covers, so that fine detail and noise do not alias. Crops by whole pixels, quarter turns and mirror images copy the pixels exactly whatever is chosen.<br>`auto` (Automatic): Lanczos-3, the sharpest, where the image keeps its scale, is enlarged or reduced a little; Mitchell-Netravali where it is reduced to half its size or less, which keeps the noise from turning into coarse grain.<br>`nearest` (Nearest neighbour): Takes the value of the nearest pixel unchanged: no new values, but jagged edges, and stars that shift by up to half a pixel.<br>`bilinear` (Bilinear): Mixes the four nearest pixels: smooth, a little soft, never overshoots.<br>`bicubic` (Bicubic): Keys' cubic convolution (Catmull-Rom): sharper than bilinear; held within the range of its pixels so that no dark rings appear around stars.<br>`bspline` (Cubic B-spline): The cubic B-spline: very smooth and free of rings, but softens stars and noise noticeably; it does not keep the values of existing pixels.<br>`mitchell` (Mitchell-Netravali): The cubic filter of Mitchell and Netravali: a balance of sharpness and smoothness, good for strong reductions.<br>`lanczos3` (Lanczos-3): Three-lobed Lanczos: keeps stars and fine detail sharpest; held within the range of its pixels so that no dark rings appear around stars.<br>`lanczos4` (Lanczos-4): Four-lobed Lanczos: a little sharper still and slower than Lanczos-3, held within the range of its pixels in the same way. |

<!-- END GENERATED PARAMETERS resample -->

- The page [Interpolation](../methods/interpolation.md#which-interpolation-to-take) says which
  `interpolation` suits what.
- `nearest` takes one pixel for each new one and averages nothing, also in a reduction. It keeps the noise
  and can skip small stars.

## Method

1. The parameters give the size of the result. The edges of the result lie on the edges of the
   image, because pixels count as areas and not as points. An integer reduction starts at the top
   left corner and leaves out what does not fill a block.

   Code: `engine/src/processes/resample.cpp`, functions `resample_plan` and `rounded_side`.

2. With Scale, Width, Height or both, the new pixels are interpolated. If the size does not change, the
   samples are copied. An integer reduction combines blocks of pixels, and an integer enlargement repeats
   each pixel.

   Code: `engine/src/processes/geometry.cpp`, functions `finish_plan`, `interpolate_samples`,
   `copy_samples`, `bin_samples` and `replicate_samples`.

3. The header follows the pixels as far as it can; see [The header](#the-header) below.

   Code: `engine/src/processes/geometry.cpp`, functions `apply_geometry`, `move_world_coordinates` and
   `scale_pixel_keywords`; `engine/src/frames/common_area.cpp`, function `move_common_area`.

## Mathematics

The map, the size by `scale` and the formulas of the integer reduction and enlargement are on the page
[Geometric transforms](../methods/geometric-transforms.md): under
[The maps of the processes](../methods/geometric-transforms.md#the-maps-of-the-processes) and
[How the pixels are computed](../methods/geometric-transforms.md#how-the-pixels-are-computed).

| Symbol | Meaning |
|---|---|
| $W$, $H$ | width and height of the image in pixels |
| $W'$, $H'$ | width and height of the result in pixels: `width` and `height` where they are used |
| $z$ | `scale` divided by 100 |
| $n$ | `factor` |
| $\operatorname{round}(a)$ | $\lfloor a + 1/2 \rfloor$ |

With **Width** given, the height keeps the proportions:

$$
H' = \max\left(1, \operatorname{round}\left(\frac{H W'}{W}\right)\right)
$$

Code: `engine/src/processes/resample.cpp`, functions `resample_plan` and `rounded_side`.
Starbench's derivation: from equal proportions, $H'/W' = H/W$, rounded to whole pixels.

With **Height** given, $W'$ follows in the same way.

The samples keep their level: apart from an integer reduction with Minimum or Maximum, the brightness of the
sky and of extended objects stays as it was. The sum of the samples over a star changes with the number of
pixels it covers.

## Edge cases, NaN and colour

- NaN: an integer reduction leaves samples without a value out, and a block without any value becomes NaN.
  An integer enlargement repeats it. For interpolated pixels the rules under
  [Samples without a value](../methods/interpolation.md#samples-without-a-value) hold.
- Values outside 0 to 1: stay as they are and are computed like any others.
- Colour, alpha and further channels: every channel is treated alike.
- Selection and mask: Resample acts on the whole image, with every layer, every mask and the selection. A
  selection does not limit it. Resample cannot be an adjustment layer.
- Raw data of a colour filter array: an image of one channel with `BAYERPAT` in its header counts as raw and
  is refused, unless the size does not change. [Debayer](../procedures/debayer.md) it first.
- Size: columns and rows that do not fill a block of an integer reduction are left out at the right and at
  the bottom. An image smaller than one block is refused, and so is a result with a side above 1,000,000
  pixels.

### The header

- **Astrometric solution.** A solution that Starbench can read is scaled with the pixels, with its
  distortion. World coordinates it cannot read are removed if the size changes, and a caution says
  so; solve the result again. See [When the pixels
  move](../methods/world-coordinates.md#when-the-pixels-move).
- **Flux calibration.** The zero points and the pixel scale written beside them (`PHOTZP`,
  `FLUXPSCL`) follow the new pixels, with or without an astrometric solution: after a reduction to
  half the width and height the zero points are 1.505 magnitudes lower. Magnitudes of stars from the
  sum of their samples stay the same. See
  [When the image is resampled](../methods/flux-scale.md#when-the-image-is-resampled).
- **Pixel size.** `XPIXSZ`, `YPIXSZ`, `PIXSIZE1` and `PIXSIZE2` follow the new pixels.
- **Pixel scale.** `PIXSCALE` and `SCALE` follow while the proportions are kept. Both sides are rounded to
  whole pixels, so the pixels can then differ a little from squares; the keywords get the mean of the two
  scales. If rounding alone does not explain the difference, the keywords are removed, and a caution says so.
- **Binning.** An integer reduction multiplies `XBINNING` and `YBINNING` by `factor`. The other ways leave them
  as they are.
- **The area all frames cover.** Its record is scaled with the pixels and rounded inwards to whole pixels.

Code: `engine/src/processes/geometry.cpp`, functions `move_world_coordinates` and `scale_pixel_keywords`;
`engine/src/spectra/flux_scale.cpp`, function `rescale_flux_scale`; `engine/src/frames/common_area.cpp`,
function `move_common_area`.

## GPU

<!-- BEGIN GENERATED GPU resample -->

The process runs on the CPU only.

<!-- END GENERATED GPU resample -->

With a GPU device chosen, the CPU computes Resample all the same. The command line says so in a note.

## From the command line and Python

- `starbench-cli apply resample input.xisf output.xisf --size-by integer_reduction --factor 2`; see
  [Command line](../cli.md).
- `starbench.resample(image, size_by="integer_reduction", factor=2)`; see [Python](../python.md). The image
  is changed in place and has the new size afterwards.

## Sources

The code names no source for the sizes, the blocks and the repeated pixels. The sources for the
interpolation and its widening in a reduction are on the pages
[Geometric transforms](../methods/geometric-transforms.md#sources) and
[Interpolation](../methods/interpolation.md#sources).

## See also

- [Crop](crop.md) and [Rotate](rotate.md)
- [Geometric transforms](../methods/geometric-transforms.md)
- [Interpolation](../methods/interpolation.md)
- [Drizzle Integration](../procedures/drizzle_integration.md), to gain resolution from many frames
