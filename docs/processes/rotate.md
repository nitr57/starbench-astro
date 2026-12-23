<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Rotate

`rotate` · Menu: Geometry · Linear data: either · GPU: CPU only

Rotate turns the whole image by any angle or by quarter turns, or mirrors it.

## When to use it

- The camera was turned, and the picture should have north at the top or the object upright.
- The image is mirrored, for example by a diagonal mirror.
- To turn and cut in one step, use the mode Turned rectangle of [Crop](crop.md). The pixels are then
  interpolated only once.
- To turn or mirror a single layer, use Layer › Transform; see
  [Layers and masks](../user/layers-and-masks.md#move-tool-and-layer-transform). There a positive angle
  turns clockwise, here anticlockwise.

## In the program

The window has the parameters below; the section Fill starts folded. The line **Result** gives the size
of the result, the memory that one layer of it takes, and whether the pixels are copied or interpolated.
The preview computes the whole image.

Quarter turns, the half turn and the mirror images copy every sample. Any other angle computes new pixels
and softens the image a little, so turn an image once by the whole angle rather than in several steps.

## Parameters

<!-- BEGIN GENERATED PARAMETERS rotate -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Rotation | `operation` | | one of `angle`, `anticlockwise`, `clockwise`, `half`, `mirror_horizontal`, `mirror_vertical` | `angle` | | Turn by an angle, by a quarter or a half turn, or mirror the image. Quarter turns, the half turn and the mirror images keep every sample exactly.<br>`angle` (By an angle): Turns the picture anticlockwise by Angle (clockwise if negative).<br>`anticlockwise` (90° anticlockwise): A quarter turn anticlockwise, exact.<br>`clockwise` (90° clockwise): A quarter turn clockwise, exact.<br>`half` (180°): A half turn, exact.<br>`mirror_horizontal` (Mirror left to right): The left edge becomes the right edge, exact.<br>`mirror_vertical` (Mirror top to bottom): The top edge becomes the bottom edge, exact. |
| Angle | `angle` | | real number from -180 to 180 ° | `0` ° | `operation` is `angle` | Degrees to turn the picture anticlockwise (clockwise if negative). Multiples of 90 degrees keep every sample exactly. Used with By an angle. |
| Canvas | `canvas` | | one of `expand`, `keep` | `expand` | | Whether the result grows to hold the whole turned image, or keeps the image's size and cuts away the corners.<br>`expand` (Expand): The result holds the whole turned image; its corners take the fill.<br>`keep` (Keep): The result has the image's size; what the turned image leaves empty takes the fill. |
| Interpolation | `interpolation` | | one of `auto`, `nearest`, `bilinear`, `bicubic`, `bspline`, `mitchell`, `lanczos3`, `lanczos4` | `auto` | `operation` is `angle` | How the new pixels are computed from the pixels of the image at an angle that is not a multiple of 90 degrees (used with By an angle). When the image is reduced, every method but Nearest neighbour averages over the pixels that one new pixel covers, so that fine detail and noise do not alias. Crops by whole pixels, quarter turns and mirror images copy the pixels exactly whatever is chosen.<br>`auto` (Automatic): Lanczos-3, the sharpest, where the image keeps its scale, is enlarged or reduced a little; Mitchell-Netravali where it is reduced to half its size or less, which keeps the noise from turning into coarse grain.<br>`nearest` (Nearest neighbour): Takes the value of the nearest pixel unchanged: no new values, but jagged edges, and stars that shift by up to half a pixel.<br>`bilinear` (Bilinear): Mixes the four nearest pixels: smooth, a little soft, never overshoots.<br>`bicubic` (Bicubic): Keys' cubic convolution (Catmull-Rom): sharper than bilinear; held within the range of its pixels so that no dark rings appear around stars.<br>`bspline` (Cubic B-spline): The cubic B-spline: very smooth and free of rings, but softens stars and noise noticeably; it does not keep the values of existing pixels.<br>`mitchell` (Mitchell-Netravali): The cubic filter of Mitchell and Netravali: a balance of sharpness and smoothness, good for strong reductions.<br>`lanczos3` (Lanczos-3): Three-lobed Lanczos: keeps stars and fine detail sharpest; held within the range of its pixels so that no dark rings appear around stars.<br>`lanczos4` (Lanczos-4): Four-lobed Lanczos: a little sharper still and slower than Lanczos-3, held within the range of its pixels in the same way. |
| Fill with | `fill` | Fill | one of `zero`, `value`, `none` | `zero` | | What the pixels hold where the turned image leaves the canvas empty. In an image with layers, masks and the selection get 0 there, so that layers above the bottom one leave it to the bottom layer and it is not selected.<br>`zero` (Black): 0 in every channel.<br>`value` (Colour): The values of Red, Green and Blue below; an image of one channel takes Red.<br>`none` (No value): Pixels without a value (NaN), which statistics, stretches and integration leave out, as the borders of registered frames. |
| Red | `fill_red` | Fill | real number from 0 to 1 | `0` | `fill` is `value` | The value of the first channel (the only one of a grey image) where the image is filled, from 0 to 1. |
| Green | `fill_green` | Fill | real number from 0 to 1 | `0` | `fill` is `value` | The value of the second channel where the image is filled. |
| Blue | `fill_blue` | Fill | real number from 0 to 1 | `0` | `fill` is `value` | The value of the third channel (and of any further one) where the image is filled. |

<!-- END GENERATED PARAMETERS rotate -->

- The mirror images do not use `canvas` and the fill.
- With `canvas` on `keep`, a quarter turn of an image that is not square cuts off two sides and fills the
  other two.
- The page [Interpolation](../methods/interpolation.md#which-interpolation-to-take) says which
  `interpolation` suits what.

## Method

1. The angle and the canvas give the size of the result and the map from its pixels to the image.

   Code: `engine/src/processes/rotate.cpp`, function `rotate_plan`.

2. Quarter and half turns and mirror images are copied, also when `angle` is a multiple of 90. Any other
   angle is interpolated. What the turned image does not cover takes the fill.

   Code: `engine/src/processes/geometry.cpp`, functions `finish_plan`, `copy_samples` and
   `interpolate_samples`.

3. The header follows the pixels as far as it can; see [The header](#the-header) below.

   Code: `engine/src/processes/geometry.cpp`, functions `apply_geometry`, `follow_colour_filter_array`,
   `move_world_coordinates` and `scale_pixel_keywords`; `engine/src/frames/common_area.cpp`, function
   `move_common_area`.

## Mathematics

The turn about the centre and the size of the expanded canvas are on the page
[Geometric transforms](../methods/geometric-transforms.md#the-maps-of-the-processes). The parameters feed
its symbols:

| Symbol | Meaning |
|---|---|
| $W$, $H$ | width and height of the image in pixels |
| $W'$, $H'$ | width and height of the result in pixels |
| $\alpha$ | the angle: `angle` in degrees, or by `operation` 90 for `anticlockwise`, $-90$ for `clockwise` and 180 for `half` |
| $p$, $q$ | a point of the result and the point of the image it shows |

A positive angle turns the picture anticlockwise, the sense in which position angles count.

An image of 3000 × 2000 pixels turned by 10° on an expanded canvas gives 3302 × 2491 pixels.

The mirror images keep the size:

$$
q = (W - p_x, p_y) \thinspace \text{left to right}, \qquad q = (p_x, H - p_y) \thinspace \text{top to bottom}
$$

Code: `engine/src/processes/rotate.cpp`, function `rotate_plan`.
Starbench's derivation: from the reflection of a point at the middle of the image.

## Edge cases, NaN and colour

- NaN: is copied like any other sample. Where pixels are interpolated, the rules under
  [Samples without a value](../methods/interpolation.md#samples-without-a-value) hold.
- Values outside 0 to 1: stay as they are and are interpolated like any others.
- Colour, alpha and further channels: every channel is treated alike. With the fill Colour, channels after
  the third take the value of Blue.
- Selection and mask: Rotate acts on the whole image, with every layer, every mask and the selection. A
  selection does not limit it. Masks and the selection get 0 in the empty corners. Rotate cannot be an
  adjustment layer.
- Raw data of a colour filter array: an image of one channel with `BAYERPAT` in its header counts as raw.
  Quarter turns, the half turn and mirror images move the pattern with the pixels, and `BAYERPAT` is
  rewritten if it changes; `XBAYROFF` and `YBAYROFF` are then removed. Other angles are refused. A pattern
  other than 2 × 2 is refused at every turn and mirror image.
- Size: a result with a side above 1,000,000 pixels is refused.

### The header

- **Astrometric solution.** A solution that Starbench can read turns with the pixels, with its distortion.
  World coordinates it cannot read are removed, also by a quarter turn or a mirror image, and a caution says
  so; solve the result again. See
  [When the pixels move](../methods/world-coordinates.md#when-the-pixels-move).
- **Flux calibration.** Its keywords stay as they are and stay right, because the size of the pixels on the
  sky does not change.
- **Pixel size.** A quarter turn exchanges `XPIXSZ` with `YPIXSZ`, and `PIXSIZE1` with `PIXSIZE2`,
  where the header has both.
- **The area all frames cover.** Its record moves with quarter turns, the half turn and mirror images. Any
  other angle removes it without a message.

Code: `engine/src/processes/geometry.cpp`, functions `move_world_coordinates` and `scale_pixel_keywords`;
`engine/src/spectra/flux_scale.cpp`, function `rescale_flux_scale`; `engine/src/frames/common_area.cpp`,
function `move_common_area`.

## GPU

<!-- BEGIN GENERATED GPU rotate -->

The process runs on the CPU only.

<!-- END GENERATED GPU rotate -->

With a GPU device chosen, the CPU computes Rotate all the same. The command line says so in a note.

## From the command line and Python

- `starbench-cli apply rotate input.xisf output.xisf --angle -12.5`; see [Command line](../cli.md).
- `starbench.rotate(image, angle=-12.5)`; see [Python](../python.md). The image is changed in place and may
  have another size afterwards.

## Sources

The code names no source for the turn and the mirror images. The sources for the way the pixels are
computed are on the pages [Geometric transforms](../methods/geometric-transforms.md#sources) and
[Interpolation](../methods/interpolation.md#sources).

## See also

- [Crop](crop.md) and [Resample](resample.md)
- [Geometric transforms](../methods/geometric-transforms.md)
- [Interpolation](../methods/interpolation.md)
