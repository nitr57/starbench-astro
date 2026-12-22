<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# The area all frames cover

Frames of one target never lie exactly on top of each other. The stack therefore has a ragged edge
where fewer frames contribute and the noise is higher, or where there is no data at all. Integration
and Drizzle Integration look for the largest upright rectangle in which enough frames have data at
every pixel. They write it into the header of the stack, and you crop to it when you like.

## When to use it

- You have a stack and want to cut away its noisy or empty edges. Do it early, before the steps that
  measure the whole image.
- You want to know which frame costs you the most of the picture. The report names it.
- Not for the stacks of one target that become a colour image. Each stack has an area of its own, and
  cropped each to its own they no longer have one size. Combine first and crop the colour image, or
  crop all of them by the same rectangle.

## In the program

**While stacking.** Process › Preprocessing › Integration and Drizzle Integration always look for the
area. Two options belong to it:

- **Frames for the area** (`common_area_share`, 0.9 at first) says how large the share of the frames
  is that must have data at a pixel. With 1 every frame counts, also one that lies far off.
- **Crop to the area all frames cover** (`crop_to_common_area`, off at first) crops the result and its
  maps at once.

The console gives the size of the area and names the frames that limit it most. The header of the
result records the rectangle. Without the crop the samples of the stack stay as they are; only
the header gains the record.

**Later, with Crop.** In the window of [Crop](../processes/crop.md) the button
**To the Area All Frames Cover** fills in the rectangle. The line under it says where the rectangle
comes from. Apply then crops as an ordinary step that Undo takes back. If the record is missing, the
button looks at the samples instead; see [Without a record](#without-a-record).

**In Preprocessing.** [Preprocessing](preprocess.md) records the area too. Its presets leave the crop
off. If you switch it on for stacks that are to become a colour image, the check warns you.

## Method

1. For each frame, find the pixels of the result that it covers (`footprint_run` in Integration,
   `frame_footprint` in Drizzle Integration).
2. Count the frames at every pixel and keep the pixels with enough of them (`required_frames`,
   `find_common_area`).
3. Find the largest upright rectangle of kept pixels (`histogram_row`).
4. Name the frames that keep it from being larger (`limiting_frames`).
5. Write the rectangle into the header (`write_common_area`), or crop to it (`crop_to_area`).

Code: `engine/src/frames/common_area.cpp`, functions `footprint_run`, `frame_footprint`,
`required_frames`, `find_common_area`, `histogram_row`, `limiting_frames`, `write_common_area` and
`crop_to_area`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $N$ | Number of frames that are counted |
| $s$ | The share of the frames that must have data, the parameter `common_area_share` |
| $m$ | Number of frames that must have data at a pixel |
| $c(x, y)$ | Number of frames with data at the pixel in column $x$ and row $y$ |
| $H(x, y)$ | Height of the column of kept pixels that ends at $(x, y)$ and goes upwards |
| $A$ | Number of pixels in a rectangle |
| $\delta$ | Margin inside the edge of a frame, in pixels of the frame |
| $d$ | Size of a drop in pixels of the frame, the parameter `drop_shrink` of Drizzle Integration |

### How many frames are enough

$$m = \min\left(N, \max\left(1, \left\lfloor s N + \tfrac{1}{2} \right\rfloor\right)\right)$$

Code: `engine/src/frames/common_area.cpp`, function `required_frames`.
Source: [S1] for the share in place of all frames; the rounding, halves upwards, is Starbench's choice:
the code gives no reason.

With the default of 0.9, 9 of 10 frames are enough, 7 of 8, and all of 5. One frame far off then does
not shrink the area. The price is small: with equal weights the noise falls with the square root of the
number of frames, so where only the share $s$ of them has data it is higher by

$$\frac{1}{\sqrt{s}} - 1$$

Starbench's derivation: the noise of a mean of $m$ frames is $1 / \sqrt{m}$ of that of one frame, and
$m \approx s N$. For 0.9 this gives 5.4 %. It is an estimate for you; the program does not compute it.

### Which pixels a frame covers

**Integration** looks at the samples of the registered frame. In each row a frame covers everything
from its first to its last pixel with data. A pixel has data where the sample of every channel is
finite and, with `range` set to `low` or `both`, above `range_low`. At the defaults a border of zeros
therefore counts as no data. A hole between the first and the last pixel does not split the row.

Code: `engine/src/frames/common_area.cpp`, function `footprint_run`.
Starbench's choice: the outline of a shifted, turned, scaled or projected frame is convex, so each row of
it is one run, says the comment of the code. With distortion one run is close.

**Drizzle Integration** has no registered samples. It maps the outline of each frame into the result
with the transformation of the registration record and takes the pixels whose centre lies inside. The
outline is first moved inwards by the margin

$$\delta = \begin{cases} \frac{1}{2} & \text{kernel point} \cr
\max\left(0, \frac{1}{2} - \frac{d}{\sqrt{\pi}}\right) & \text{kernel circular} \cr
\frac{1}{2} (1 - d) & \text{the other kernels} \end{cases}$$

Code: `engine/src/frames/drizzle.cpp`, function `drizzle_frames`; `engine/src/frames/common_area.cpp`,
function `frame_footprint`.
Starbench's derivation: the drops at the edge of a frame end this far inside the edge. A round drop with
the area of a square of side $d$ has the radius $d / \sqrt{\pi}$.

With a distortion model the outline has a point at least every 8 pixels along each edge. If a point
cannot be mapped back, every pixel of the result is tested through the transformation instead.

### The largest rectangle

A pixel is kept where $c(x, y) \ge m$. Row by row the heights of the columns follow:

$$H(x, y) = \begin{cases} H(x, y - 1) + 1 & c(x, y) \ge m \cr 0 & \text{otherwise} \end{cases}$$

The largest rectangle whose lower edge lies in row $y$ is the largest one that fits under these
heights:

$$A = \max_{x_1 \le x_2} (x_2 - x_1 + 1) \min_{x_1 \le x \le x_2} H(x, y)$$

Code: `engine/src/frames/common_area.cpp`, functions `find_common_area` and `histogram_row`.
Source: [S2].

The largest over all rows is the area. If several are equally large, the topmost is taken, and of
those the leftmost. A test compares the result with a search of every rectangle
(`tests/common_area_test.cpp`).

### The frames that limit it

The program looks at the pixels just outside each side of the rectangle, as far as they lie in the
result. Where fewer than $m$ frames have data, it notes every frame that has none there. The report
names the five frames that lack the most pixels, with the sides.

Code: `engine/src/frames/common_area.cpp`, function `limiting_frames`.
Starbench's choice: the code gives no reason for the number five.

## The record in the header

| Keyword | Content |
|---|---|
| CAREAX, CAREAY | Left and upper edge of the rectangle, counted from 0 |
| CAREAW, CAREAH | Its width and height |
| CAREANX, CAREANY | Width and height of the image that it belongs to |
| CAREAFRM | Number of frames counted |
| CAREAREQ | Number of frames that must have data |
| CAREASHR | The share asked for |

Crop to the area uses the record only if CAREANX and CAREANY are the size of the image and the rectangle
lies inside it. Later steps treat the record like this:

- [Crop](../processes/crop.md), [Rotate](../processes/rotate.md) and
  [Resample](../processes/resample.md) move the rectangle along as long as rows and columns stay
  upright: a cut, a scale, a quarter turn, a mirror. Parts of pixels at its edge are left out. They do
  not compare CAREANX and CAREANY with the image, and write its new size there. A record that belongs to
  an image of another size is therefore moved too, and counts as valid afterwards.
- After any other turn, or if nothing of the rectangle is left, the record is removed.
- Registration of the stack onto another image removes it too.

Code: `engine/src/frames/common_area.cpp`, functions `write_common_area`, `read_common_area` and
`move_common_area`.

If a stack is cropped to the area while stacking, its astrometric solution moves with it, HISTORY names
the crop and the record then covers the whole image.

## Without a record

An image from elsewhere, or a mosaic of [Join Fields](../processes/field_join.md), has no record. Crop
then looks at the samples:

1. A pixel is empty if the sample of any channel is NaN or infinite. If no such pixel lies at the
   edge, pixels that are exactly 0 in every channel count as empty instead.
2. If no empty pixel lies at the edge, the area is the whole image.
3. Empty pixels that hang together with the edge are outside, also over a corner. So is a hole of more
   than 64 pixels inside. Smaller holes stay in the picture.
4. The area is the largest rectangle without pixels outside.

A border of zeros is accepted only if the picture itself has hardly any zeros: no hole of more than
64 pixels, and at most $10^{-5}$ of its pixels. Otherwise black sky and border look the same, and Crop
refuses with a message.

Code: `engine/src/frames/common_area.cpp`, functions `find_area_with_values` and `fill_from_edge`.
Starbench's choice: a few zeros are allowed because a dark can take off more than the light at single
pixels, says the comment of the code. It gives no reason for the 64 pixels.

For a stack this takes away only the border that no frame covers. The samples do not tell how many
frames contributed, so the noisy edge stays.

## Edge cases, NaN and colour

- **Frames left out.** Integration counts the frames that it used. If the frames are averaged, a frame
  whose weight is 0 in every channel does not count. A frame with a small weight counts in full.
  Drizzle Integration counts every frame that it used.
- **No pixel with enough frames.** The run warns, writes no record and does not crop.
- **Colour.** A pixel has data only if all channels have it. All channels get the same rectangle.
- **Maps.** Rejection maps get the same record and the same crop, and so does the weight map of
  Drizzle Integration.
- **Part of a frame.** If you integrate only a region, the area is looked for in that region.
- **Order.** The crop at the end changes no sample: the cropped stack holds the samples of the uncropped
  one in the rectangle (`tests/common_area_test.cpp`).

## From the command line and Python

- `starbench-cli integrate` and `starbench-cli drizzle` have `--common-area-share` and
  `--crop-to-common-area`; the share can be any number above 0 up to 1. The windows take 0.5 to 1.
- `starbench-cli apply crop --common-area input.xisf output.xisf` crops an image to the area and prints
  the rectangle. See [Command line](../cli.md).
- `starbench.integrate_frames` and `starbench.drizzle_frames` have `common_area_share` and
  `crop_to_common_area`. Their report holds the area under `common_area`.
- `starbench.crop_area(image)` finds the area of one image. It returns the rectangle, whether it comes
  from the record or the samples, the reason if it is refused, and the parameters for Crop. See
  [Python](../python.md).

```python
area = starbench.crop_area(stack)
if area["usable"]:
    starbench.apply(stack, "crop", **area["parameters"])
```

## Sources

- [S1] Seti Astro Suite Pro, by Franklin Marek, `src/setiastro/saspro/stacking_suite.py`, named in full
  below. Used for: a share of the frames in place of all of them.
- [S2] The largest rectangle under a histogram, a textbook method; the code names no publication. Used
  for: the search for the rectangle.

What was read for the search, the record and the crop:

Read, at their versions of 2026-12-12: Siril (team free-astro, GPL-3.0-or-later), Seti Astro Suite Pro (Franklin Marek, GPL-3.0) and DeepSkyStacker (BSD-3-Clause). Taken from
them: a share of the frames rather than all (Seti Astro Suite Pro), the largest rectangle of a
coverage count, and the drizzled result cropped alike.

**Sources.** Read for comparison, no code taken: Siril (team free-astro, GPL-3.0-or-later,
https://gitlab.com/free-astro/siril, commit 6eda4f8d of 2026-12-11), `src/registration/applyreg.c`
(`compute_framing`), and its documentation,
https://siril.readthedocs.io/en/latest/preprocessing/registration.html,
https://siril.readthedocs.io/en/latest/Commands.html,
https://siril.readthedocs.io/en/latest/preprocessing/stacking.html and
https://siril.readthedocs.io/en/latest/preprocessing/drizzle.html; Seti Astro Suite Pro (Franklin
Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro, commit f7ae9f47),
`src/setiastro/saspro/stacking_suite.py` and `src/setiastro/saspro/docs/stacking_suite.html`;
DeepSkyStacker (BSD-3-Clause, https://github.com/deepskystacker/DSS, commit 51b86ddb),
`DeepSkyStackerKernel/StackingEngine.cpp` (`computeSmallestRectangle`). Read as well, nothing
taken: Pleiades Astrophoto, "ImageIntegration", generated 2014-02-18, copy of 2024-04-19,
https://web.archive.org/web/20240419123811/https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html;
Pleiades Astrophoto, PixInsight forum, thread "WBPP 2.5.4 released", 2022-11-21,
https://pixinsight.com/forum/index.php?threads/wbpp-2-5-4-released.19604/.
[Siril's registration guide][siril-register] describes cropping to the common area with
`-framing=min`. No code was taken. The largest rectangle under a histogram is the textbook method.

## See also

- [Integration](integration.md) and [Drizzle Integration](drizzle_integration.md), which find the area
- [Crop](../processes/crop.md), which cuts to it afterwards
- [Star Alignment](star_alignment.md), whose transformations decide where the frames lie
- [Frame Review](frame_review.md), to leave out a frame that lies far off
- [Geometric transforms](../methods/geometric-transforms.md)

[siril-register]: https://siril.readthedocs.io/en/latest/preprocessing/registration.html
