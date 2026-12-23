<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Crop

`crop` · Menu: Geometry · Linear data: either · GPU: CPU only

Crop keeps a part of the image and cuts the rest away. The part can be an upright or a turned
rectangle, and Crop can also add a border.

## When to use it

- A stack has ragged edges where only some of the frames overlap. They are darker or noisier than the
  rest and spoil the measurement of the background. Crop them before gradient removal and stretch.
- You want to frame the object for the finished picture, or straighten it at the same time.
- The image needs room around it, or a size you have in mind.
- To turn the whole image without cutting, use [Rotate](rotate.md). To change only the number of pixels,
  use [Resample](resample.md).

## In the program

While the window is open and its preview is off, the image shows the frame of the crop, with everything
outside it shaded. The corner that becomes the top left of the result has the accent colour.

- **Drag inside the frame** to move it. Shift keeps the move horizontal or vertical.
- **Drag a handle** to resize it. The opposite side stays, and Shift keeps the proportions.
- **Drag just outside a corner** to turn it about its centre. Shift turns in steps of 15°. The mode then
  becomes Turned rectangle.
- **Esc** takes back the drag in progress, and after it the changes made on the image. **Enter** applies
  a frame that you have dragged. Both need the keyboard focus in the image window.

The fields follow at once, without computing the image. A dragged frame that stands upright becomes a
Rectangle in pixels, also if the mode was fractions, margins or canvas size before. Only a turned
rectangle that is scaled or mirrored keeps its mode.

**A dragged rectangle ends at the edges of the image.** If you set a border with Margins or Canvas size and
then drag the frame, the border is gone, without a message. The values stay in their fields: press Esc
until the old settings are back, or choose the mode again. A click on the frame without a drag changes
nothing.

The sections Margins and Canvas and Fill start folded, and fields that the mode does not use are switched
off. The preview computes the whole result.

**To the Area All Frames Cover** sets the rectangle to the area that enough frames of a stack cover, as
Integration or Drizzle Integration recorded it. For an image without that record it looks for the largest
rectangle that leaves out an empty border, of pixels without a value or else of exact zeros. If a border of
zeros cannot be told from black sky, it says so and sets nothing. See
[The area all frames cover](../procedures/common_area.md).

The line **Result** gives the size of the result, the memory that one layer of it takes, and whether the
pixels are copied or interpolated.

After a crop the image window shows the new size fitted to the window. For a size it has shown before, for
example after Undo, it returns to the zoom and place you last had there.

### Which mode to take

| Mode | Take it when | On an image of another size |
|---|---|---|
| Rectangle in pixels | you know the pixels or drag the frame | refused if the rectangle does not fit |
| Rectangle in fractions | the same share should be kept of images of any size | takes the same share |
| Margins | you want to cut or add a number of pixels at the edges | works, unless nothing of the image is left |
| Canvas size | the result should have a given size | works; the anchor places the image |
| Turned rectangle | you want to straighten, cut and scale in one step | needs the centre on the image |

The last column matters for process icons and steps that you apply to other images.

## Parameters

<!-- BEGIN GENERATED PARAMETERS crop -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Mode | `mode` | | one of `rectangle`, `fractions`, `margins`, `canvas`, `turned` | `rectangle` | | How the part to keep is given.<br>`rectangle` (Rectangle in pixels): Left, Top, Width and Height in pixels; the rectangle must lie inside the image.<br>`fractions` (Rectangle in fractions): The rectangle in fractions of the image's width and height, for any size of image.<br>`margins` (Margins): Pixels to cut away (negative) or add (positive) at each edge.<br>`canvas` (Canvas size): A new width and height, with the image anchored at a corner, an edge or the centre.<br>`turned` (Turned rectangle): A rectangle about its centre, turned, scaled and mirrored as the handles on the image set it. |
| Left | `left` | Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `rectangle` | Number of pixel columns cut away at the left edge: the column where the kept rectangle starts, counted from 0 at the left edge of the image. |
| Top | `top` | Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `rectangle` | Number of pixel rows cut away at the top edge: the row where the kept rectangle starts, counted from 0 at the top edge of the image. |
| Width | `width` | Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `rectangle` | Width of the kept rectangle in pixels. 0 keeps everything from Left to the right edge of the image. |
| Height | `height` | Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `rectangle` | Height of the kept rectangle in pixels. 0 keeps everything from Top to the bottom edge of the image. |
| Left (fraction) | `relative_left` | Rectangle | real number from 0 to 1 | `0` | `mode` is `fractions` | Where the kept rectangle starts, as a fraction of the image's width from its left edge (0.1 cuts away a tenth). Used with Rectangle in fractions. |
| Top (fraction) | `relative_top` | Rectangle | real number from 0 to 1 | `0` | `mode` is `fractions` | Where the kept rectangle starts, as a fraction of the image's height from its top edge. Used with Rectangle in fractions. |
| Width (fraction) | `relative_width` | Rectangle | real number from 0 to 1 | `1` | `mode` is `fractions` | The width of the kept rectangle as a fraction of the image's width; its edges are rounded to the nearest pixel. Used with Rectangle in fractions. |
| Height (fraction) | `relative_height` | Rectangle | real number from 0 to 1 | `1` | `mode` is `fractions` | The height of the kept rectangle as a fraction of the image's height. Used with Rectangle in fractions. |
| Left margin | `margin_left` | Margins and Canvas | whole number from -1000000 to 1000000 px | `0` px | `mode` is `margins` | Pixels at the left edge. Positive adds that many pixels of the fill, negative cuts that many away. Used with Margins. |
| Top margin | `margin_top` | Margins and Canvas | whole number from -1000000 to 1000000 px | `0` px | `mode` is `margins` | Pixels at the top edge. Positive adds that many pixels of the fill, negative cuts that many away. Used with Margins. |
| Right margin | `margin_right` | Margins and Canvas | whole number from -1000000 to 1000000 px | `0` px | `mode` is `margins` | Pixels at the right edge. Positive adds that many pixels of the fill, negative cuts that many away. Used with Margins. |
| Bottom margin | `margin_bottom` | Margins and Canvas | whole number from -1000000 to 1000000 px | `0` px | `mode` is `margins` | Pixels at the bottom edge. Positive adds that many pixels of the fill, negative cuts that many away. Used with Margins. |
| Canvas width | `canvas_width` | Margins and Canvas | whole number from 0 to 1000000 px | `0` px | `mode` is `canvas` | The width of the result in pixels; 0 keeps the image's. Wider adds the fill, narrower cuts away, on the sides Anchor says. Used with Canvas size. |
| Canvas height | `canvas_height` | Margins and Canvas | whole number from 0 to 1000000 px | `0` px | `mode` is `canvas` | The height of the result in pixels; 0 keeps the image's. Used with Canvas size. |
| Anchor | `anchor` | Margins and Canvas | one of `top_left`, `top`, `top_right`, `left`, `centre`, `right`, `bottom_left`, `bottom`, `bottom_right` | `centre` | `mode` is `canvas` | Where the image stays on the new canvas; the canvas grows or shrinks on the other sides. At the centre, an odd difference goes to the right or bottom. Used with Canvas size.<br>`top_left` (top left): The image stays at the top left of the canvas.<br>`top` (top): The image stays at the top of the canvas.<br>`top_right` (top right): The image stays at the top right of the canvas.<br>`left` (left): The image stays at the left of the canvas.<br>`centre` (centre): The image stays at the centre of the canvas.<br>`right` (right): The image stays at the right of the canvas.<br>`bottom_left` (bottom left): The image stays at the bottom left of the canvas.<br>`bottom` (bottom): The image stays at the bottom of the canvas.<br>`bottom_right` (bottom right): The image stays at the bottom right of the canvas. |
| Centre X | `centre_x` | Turned Rectangle | real number from -1000000 to 1000000 px | `0` px | `mode` is `turned` | The centre of the turned rectangle, in pixels from the left edge of the image (the centre of an image 1000 pixels wide is 500). It must lie on the image. Used with Turned rectangle. |
| Centre Y | `centre_y` | Turned Rectangle | real number from -1000000 to 1000000 px | `0` px | `mode` is `turned` | The centre of the turned rectangle, in pixels from the top edge of the image. Used with Turned rectangle. |
| Rectangle width | `turned_width` | Turned Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `turned` | The width of the turned rectangle in pixels of the image; 0 takes the image's width. Used with Turned rectangle. |
| Rectangle height | `turned_height` | Turned Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `turned` | The height of the turned rectangle in pixels of the image; 0 takes the image's height. Used with Turned rectangle. |
| Angle | `angle` | Turned Rectangle | real number from -180 to 180 ° | `0` ° | `mode` is `turned` | How far the rectangle is turned anticlockwise on the image, in degrees (clockwise if negative); the result shows it upright, so the picture turns the other way. Used with Turned rectangle. |
| Scale | `scale` | Turned Rectangle | real number from 1 to 10000 % | `100` % | `mode` is `turned` | The size of the result in percent of the rectangle: 50 % makes each side half as long. Used with Turned rectangle. |
| Mirror left to right | `flip_horizontal` | Turned Rectangle | `true` or `false` | `false` | `mode` is `turned` | Mirrors the result left to right. Used with Turned rectangle. |
| Mirror top to bottom | `flip_vertical` | Turned Rectangle | `true` or `false` | `false` | `mode` is `turned` | Mirrors the result top to bottom. Used with Turned rectangle. |
| Interpolation | `interpolation` | Turned Rectangle | one of `auto`, `nearest`, `bilinear`, `bicubic`, `bspline`, `mitchell`, `lanczos3`, `lanczos4` | `auto` | `mode` is `turned` | How the new pixels are computed from the pixels of the image for a turned or scaled rectangle (used with Turned rectangle). When the image is reduced, every method but Nearest neighbour averages over the pixels that one new pixel covers, so that fine detail and noise do not alias. Crops by whole pixels, quarter turns and mirror images copy the pixels exactly whatever is chosen.<br>`auto` (Automatic): Lanczos-3, the sharpest, where the image keeps its scale, is enlarged or reduced a little; Mitchell-Netravali where it is reduced to half its size or less, which keeps the noise from turning into coarse grain.<br>`nearest` (Nearest neighbour): Takes the value of the nearest pixel unchanged: no new values, but jagged edges, and stars that shift by up to half a pixel.<br>`bilinear` (Bilinear): Mixes the four nearest pixels: smooth, a little soft, never overshoots.<br>`bicubic` (Bicubic): Keys' cubic convolution (Catmull-Rom): sharper than bilinear; held within the range of its pixels so that no dark rings appear around stars.<br>`bspline` (Cubic B-spline): The cubic B-spline: very smooth and free of rings, but softens stars and noise noticeably; it does not keep the values of existing pixels.<br>`mitchell` (Mitchell-Netravali): The cubic filter of Mitchell and Netravali: a balance of sharpness and smoothness, good for strong reductions.<br>`lanczos3` (Lanczos-3): Three-lobed Lanczos: keeps stars and fine detail sharpest; held within the range of its pixels so that no dark rings appear around stars.<br>`lanczos4` (Lanczos-4): Four-lobed Lanczos: a little sharper still and slower than Lanczos-3, held within the range of its pixels in the same way. |
| Fill with | `fill` | Fill | one of `zero`, `value`, `none` | `zero` | `mode` is `margins`, `canvas` or `turned` | What the pixels hold where the part reaches beyond the image (margins, a larger canvas, a turned rectangle over an edge). In an image with layers, masks and the selection get 0 there, so that layers above the bottom one leave it to the bottom layer and it is not selected.<br>`zero` (Black): 0 in every channel.<br>`value` (Colour): The values of Red, Green and Blue below; an image of one channel takes Red.<br>`none` (No value): Pixels without a value (NaN), which statistics, stretches and integration leave out, as the borders of registered frames. |
| Red | `fill_red` | Fill | real number from 0 to 1 | `0` | `fill` is `value`, and `mode` is `margins`, `canvas` or `turned` | The value of the first channel (the only one of a grey image) where the image is filled, from 0 to 1. |
| Green | `fill_green` | Fill | real number from 0 to 1 | `0` | `fill` is `value`, and `mode` is `margins`, `canvas` or `turned` | The value of the second channel where the image is filled. |
| Blue | `fill_blue` | Fill | real number from 0 to 1 | `0` | `fill` is `value`, and `mode` is `margins`, `canvas` or `turned` | The value of the third channel (and of any further one) where the image is filled. |

<!-- END GENERATED PARAMETERS crop -->

- With Left, Top, Width and Height all 0, a rectangle in pixels keeps the whole image.
- In the mode Turned rectangle, Centre X and Centre Y start at 0, the top left corner of the image. Drag
  the frame, or set both.
- The page [Interpolation](../methods/interpolation.md#which-interpolation-to-take) says which
  `interpolation` suits what.

## Method

1. The mode and its parameters give the size of the result and the place of its pixels in the image. A
   part that does not fit is refused with a message.

   Code: `engine/src/processes/crop.cpp`, functions `crop_plan`, `rectangle_plan`, `fractions_plan`,
   `margins_plan`, `canvas_plan` and `turned_plan`.

2. The pixels are copied if they land on whole pixels, which is always so in the first four modes. A
   turned or scaled rectangle is interpolated, once for turn, scale and cut together. Pixels beyond the
   image take the fill.

   Code: `engine/src/processes/geometry.cpp`, functions `finish_plan`, `copy_samples` and
   `interpolate_samples`.

3. The header follows the pixels as far as it can; see [The header](#the-header) below.

   Code: `engine/src/processes/geometry.cpp`, functions `apply_geometry`, `follow_colour_filter_array`,
   `move_world_coordinates` and `scale_pixel_keywords`; `engine/src/frames/common_area.cpp`, function
   `move_common_area`.

## Mathematics

The map of the turned rectangle is on the page
[Geometric transforms](../methods/geometric-transforms.md#the-maps-of-the-processes), with the parameters
that feed it. The other modes move the image by whole pixels. They differ in how they find the first column
$x_0$, the first row $y_0$ and the size. The formulas are for the width; the height follows in the same way
from the parameters for top, bottom and height.

| Symbol | Meaning |
|---|---|
| $W$, $W'$ | width of the image and of the result in pixels |
| $x_0$, $y_0$ | column and row of the image that become the first of the result; negative with an added border |
| $u$, $g$ | `relative_left` and `relative_width` |
| $m_l$, $m_r$ | margins at the left and right, `margin_left` and `margin_right`; positive adds, so $x_0 = -m_l$ |
| $W_c$ | `canvas_width`, or $W$ if that is 0 |
| $\operatorname{round}(a)$ | $\lfloor a + 1/2 \rfloor$ |
| $\operatorname{trunc}(a)$ | $a$ without its fraction, rounded towards 0 |

**Rectangle in pixels.** $x_0$ is `left` and $W'$ is `width`, or $W - x_0$ if `width` is 0.

**Rectangle in fractions.** Both edges are rounded to the nearest pixel edge:

$$
x_0 = \operatorname{round}(u W), \qquad W' = \operatorname{round}((u + g) W) - x_0
$$

Code: `engine/src/processes/crop.cpp`, functions `fractions_plan` and `rounded`.
Starbench's choice: with both edges rounded in this way, one set of parameters crops images of any size
alike.

$u + g$ may not be above 1, and at least one pixel must be left.

**Canvas size.** The difference in size is shared out as margins:

$$
m_l = \begin{cases}
0 & \text{anchor at the left} \cr
W_c - W & \text{anchor at the right} \cr
\operatorname{trunc}\left(\dfrac{W_c - W}{2}\right) & \text{otherwise}
\end{cases}
\qquad m_r = (W_c - W) - m_l
$$

Code: `engine/src/processes/crop.cpp`, function `canvas_plan`.
Starbench's choice: the image stays where the anchor says. Around the centre, the odd pixel of a difference
is added or cut at the right or the bottom.

**Turned rectangle.** The sides are `turned_width` and `turned_height` in pixels of the image, or those of
the image if they are 0. The result has these sides times `scale`, rounded. At a multiple of 90° and 100 %
the samples are copied, if the pixels of the rectangle fall on those of the image.

## Edge cases, NaN and colour

- NaN: is copied like any other sample. Where pixels are interpolated, the rules under
  [Samples without a value](../methods/interpolation.md#samples-without-a-value) hold.
- Values outside 0 to 1: stay as they are.
- Colour, alpha and further channels: every channel is treated alike. With the fill Colour, channels after
  the third take the value of Blue.
- Selection and mask: Crop acts on the whole image, with every layer, every mask and the selection. A
  selection does not limit it. Where a border is added, masks and the selection get 0. Crop cannot be an
  adjustment layer.
- Raw data of a colour filter array: an image of one channel with `BAYERPAT` in its header counts as raw. It
  can be cropped or widened by whole pixels, mirrored and turned by quarter turns, and `BAYERPAT` is
  rewritten if the pattern starts differently at the new corner; `XBAYROFF` and `YBAYROFF` are then removed.
  Anything that would interpolate it is refused. A pattern other than 2 × 2 allows changes only at the right
  and the bottom edge.
- Size: a result with a side above 1,000,000 pixels is refused.

### The header

- **Astrometric solution.** An upright crop at 100 % and without a mirror image only shifts the reference
  pixel. The solution stays, also one that Starbench cannot read. A turned, scaled or mirrored rectangle
  needs a solution that Starbench can read, which it then carries over with its distortion. World
  coordinates it cannot read are removed, and a caution says so; solve the result again. See
  [When the pixels move](../methods/world-coordinates.md#when-the-pixels-move).
- **Flux calibration.** After a turned rectangle with a `scale` other than 100 the zero points and the pixel
  scale written beside them (`PHOTZP`, `FLUXPSCL`) follow the new pixels, with or without an astrometric
  solution: at 50 % the zero points are 1.505 magnitudes lower. Magnitudes of stars from the sum of their
  samples stay the same. Every other crop leaves the keywords as they are. See
  [When the image is resampled](../methods/flux-scale.md#when-the-image-is-resampled).
- **Pixel size and pixel scale.** `XPIXSZ`, `YPIXSZ`, `PIXSCALE` and the related keywords follow the scale. A
  quarter turn exchanges the values for x and y.
- **The area all frames cover.** Its record moves with the crop and is cut to what is left of it. It is
  removed without a message if nothing of it is left, or if the rectangle is turned by an angle that is not a
  multiple of 90°.

Code: `engine/src/processes/geometry.cpp`, functions `move_world_coordinates` and `scale_pixel_keywords`;
`engine/src/spectra/flux_scale.cpp`, function `rescale_flux_scale`; `engine/src/frames/common_area.cpp`,
function `move_common_area`.

## GPU

<!-- BEGIN GENERATED GPU crop -->

The process runs on the CPU only.

<!-- END GENERATED GPU crop -->

With a GPU device chosen, the CPU computes Crop all the same. The command line says so in a note.

## From the command line and Python

- `starbench-cli apply crop input.xisf output.xisf --left 120 --top 80 --width 3000 --height 2000`; see
  [Command line](../cli.md). With `--common-area` in place of the rectangle it crops to the area all frames
  cover.
- `starbench.crop(image, left=120, top=80, width=3000, height=2000)`; see [Python](../python.md). The image
  is changed in place and has the new size afterwards. `starbench.crop_area(image)` finds the area all
  frames cover and gives the parameters for it.

## Sources

The code names no source for the modes and the cuts by whole pixels. The sources for the map of the turned
rectangle and for the interpolation are on the pages
[Geometric transforms](../methods/geometric-transforms.md#sources) and
[Interpolation](../methods/interpolation.md#sources).

## See also

- [Rotate](rotate.md) and [Resample](resample.md)
- [Geometric transforms](../methods/geometric-transforms.md)
- [The area all frames cover](../procedures/common_area.md)
- [Gradient Removal](gradient_removal.md), a step to take after the crop
