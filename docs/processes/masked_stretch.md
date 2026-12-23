<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Masked Stretch

`masked_stretch` · Menu: Stretch · Linear data: yes · GPU: bit-equal, fast variant

Masked Stretch brightens a linear image in many small steps until its sky has the brightness you ask
for. In each step a pixel is held back by its own brightness, so the sky rises by a large factor,
and the brighter a pixel already is, the smaller its factor. A pixel near white hardly changes.
Stars end smaller and, unless they are white already, less bright than with one strong curve to the
same sky.

## When to use it

- As the first stretch of a linear image, when the stars should stay smaller and further from white
  than under one strong curve.
- Not as the only step. The result looks flat, because bright parts rise by a smaller factor than
  dark ones. Give it contrast afterwards with [Curves](curves.md) or
  [Histogram Stretch](midtone_stretch.md).
- To keep the ratios between the colour channels, use [Arcsinh Stretch](arcsinh_stretch.md) or
  [Detail-Preserving Stretch](detail_preserving_stretch.md).

## In the program

For most images it is enough to choose **Background target** and press **Apply**.

- If a galaxy or nebula fills much of the frame, it raises the median that stands for the sky. Set
  **Measured on** to **Rectangle** and give the rectangle of a dark patch with **Left**, **Top**,
  **Width** and **Height**. These rows are switched off for **Whole image**.
- If the process says that the sky lies above **Ceiling**, raise Ceiling to the value it suggests.
  This happens under a bright sky.
- Borders of 0, as registration leaves them, do not count as sky, since they are not above
  **Floor**.

After Apply the process reports the black point, the level of the background and the midtone of the
steps.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. The preview computes the whole
image. Applying the stretch to the pixels switches the display stretch of the window off, so that
the image is not brightened twice. Undo switches it on again.

## Parameters

<!-- BEGIN GENERATED PARAMETERS masked_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Background target | `background_target` | | real number from 0.001 to 0.99 | `0.125` | | Value of the sky's median after the last step, from 0 (black) to 1 (white); 0.125 by default. A higher target shows fainter outer structure, at the price of a brighter and noisier sky. |
| Steps | `steps` | | whole number from 1 to 1000 | `100` | | Into how many weighted parts the stretch is split, 1 to 1000; 100 by default. More parts hold the stars back more evenly and take proportionally longer. With few parts, if the sky is very dark or Background target high, the curve can turn downwards, so that a brighter part of a star ends darker than a fainter one; more parts prevent it. |
| Clipped to black | `clipped_to_black` | Fine tuning | real number from 0 to 1 % | `0.05` % | | At 0 the black point is the darkest sample, so that one dead pixel can decide it. Above 0, that percentage of all samples, the darkest ones, is set to 0 instead (up to 1 %; 0.05 % by default), which puts the black point a little under the sky. |
| Protect by | `protect_by` | Fine tuning | one of `mean`, `brightest` | `mean` | | Which value of a pixel decides how much of each step it takes. It makes no difference for mono images.<br>`mean` (Mean of the channels): The average of the channels. Stars end a little brighter than with Brightest channel.<br>`brightest` (Brightest channel): Use the largest of all channels of the image. A single bright channel then protects all of them, which keeps more of the colour of vivid stars. |
| Measured on | `background_area` | Background | one of `whole`, `rectangle` | `whole` | | Which pixels the sky's median is taken from. Choose Rectangle when a large object would raise the median of the whole image.<br>`whole` (Whole image): All pixels.<br>`rectangle` (Rectangle): The pixels inside Left, Top, Width and Height. |
| Left | `area_left` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Column where the rectangle starts, counted from 0 at the left edge of the image. Only for Measured on Rectangle. |
| Top | `area_top` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Row where the rectangle starts, counted from 0 at the top edge of the image. Only for Measured on Rectangle. |
| Width | `area_width` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many columns the rectangle spans; 0 takes every column up to the right edge. Only for Measured on Rectangle. |
| Height | `area_height` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many rows the rectangle spans; 0 takes every row down to the bottom edge. Only for Measured on Rectangle. |
| Floor | `background_floor` | Background | real number from 0 to 0.5 | `0` | | Samples of the measured area at or under this value do not count as sky, for instance the zero borders that registration leaves. From 0 to 0.5; 0 by default. |
| Ceiling | `background_ceiling` | Background | real number from 0.0001 to 1 | `0.05` | | Samples of the measured area above this value do not count as sky, up to 1. The default 0.05 leaves out the stars and bright nebulosity of a linear image; under a bright sky raise it (the process asks for that when it finds the sky above it). |

<!-- END GENERATED PARAMETERS masked_stretch -->

Floor must lie below Ceiling, and the rectangle must lie inside the image. Otherwise the process
refuses to run.

The midtone in the report tells whether the curve rises everywhere. Below a midtone of about 0.047
it falls over part of its range, and a brighter part of a star can end darker than a fainter part
around it. This can happen with few steps, a dark sky or a high **Background target**. If the
midtone is lower than that, raise **Steps**: more steps give a higher midtone.

## Method

1. **Black point.** The samples of all channels together are sorted. The value below which the share
   **Clipped to black** (`clipped_to_black`) lies becomes black, but never less than 0. The rest is
   spread so that 1 stays 1.

   Code: `engine/src/processes/masked_stretch.cpp`, functions `plan_for` and `black_point_rank`.

2. **Background.** In each channel the median of the samples above Floor and up to Ceiling is the
   level of the sky. It is measured in the whole image or in the rectangle, on the image as it is.
   The black point is then applied to it.

   Code: `engine/src/processes/masked_stretch.cpp`, function `plan_for`;
   `engine/src/processes/background_area.h`, functions `background_area_in` and `area_samples`.

3. **Midtone.** One midtone is found for all steps, so that a pixel as bright as the sky has the
   value **Background target** (`background_target`) after the last one.

   Code: `engine/src/processes/masked_stretch.cpp`, functions `step_midtone_for` and `mean_after`.

4. **Steps.** Each step computes the midtone curve for the pixel and mixes it with the value the
   pixel had. The brighter the pixel is at that moment, the more of its old value stays. This is
   repeated **Steps** (`steps`) times.

   Code: `engine/src/processes/masked_stretch.cpp`, functions `protection`, `masked_step` and
   `masked_steps`.

Besides the black point and the midtone, which hold for the whole image, a pixel uses only its own
values and not those of its neighbours.

## Mathematics

| Symbol | Meaning |
|---|---|
| $v$ | a sample of the image |
| $N$ | number of finite samples of all channels together |
| $v_{(i)}$ | the finite sample at rank $i$, counted from 0 for the smallest |
| $p$ | share clipped to black: Clipped to black (`clipped_to_black`), given in per cent, divided by 100 |
| $b$ | black point |
| $x$ | a sample after the black point, from 0 to 1, and its value from step to step |
| $\lfloor \cdot \rfloor$ | rounded down |
| $F$, $H$ | Floor (`background_floor`) and Ceiling (`background_ceiling`) |
| $q_c$ | level of the sky in channel $c$, before the black point |
| $m$ | the midtone of every step |
| $r$ | rank of the black point |
| $x_c$ | $x$ in channel $c$ |
| $t$ | $x$ after the midtone curve of the step, before the mix |
| $k$ | protection of a pixel in a step, from 0 (none) to 1 (full) |
| $u_c$ | lower quartile of the samples of channel $c$ between Floor and Ceiling |
| $n$ | Steps (`steps`) |
| $B$ | Background target (`background_target`) |
| $C$, $C_s$ | number of channels that have a value at the pixel, and of those that have a sky level |

### The black point

$$
b = \max\left(0, v_{(r)}\right), \qquad r = \min(\lfloor pN \rfloor, N - 1)
$$

Code: `engine/src/processes/masked_stretch.cpp`, functions `black_point_rank` and `plan_for`.
Source: [S2] for a black point by a share of the samples; its rank and the limit at 0 are
Starbench's choice: the code gives no reason. A black point below 0 would lift samples of 0.

$$
x = \begin{cases}
0 & v \le b \cr
\dfrac{v - b}{1 - b} & b < v < 1 \cr
1 & v \ge 1
\end{cases}
$$

Code: `engine/src/processes/masked_stretch.h`, function `masked_normalised`.
Source: [S1], through `engine/src/processes/midtone_transfer.h`, with the white point at 1.

### The background

$$
q_c = \text{median} \lbrace v \text{ in channel } c : F < v \le H \rbrace
$$

Code: `engine/src/processes/masked_stretch.cpp`, function `plan_for`.
Source: [S2] for a background between two limits; the median and the place of the limits are
Starbench's choice: with limits on the image as it is, a sky above Ceiling is noticed whatever the
black point is. For the median the code gives no reason.

The median is exact, the mean of the two middle values for an even number of samples; see
[Robust statistics](../methods/robust-statistics.md#median-the-mean-of-the-two-middle-values). A
channel without a sample above Floor is left out.

### One step

The step uses the
[midtone transfer](../methods/midtone-transfer.md#black-point-white-point-and-curve) with the
midtone $m$. The protection $k$ comes from the values $x_c$ of the pixel's channels before the step:

$$
k = \frac{1}{C}\sum_c x_c \quad \text{(mean)}, \qquad k = \max_c x_c \quad \text{(brightest)}
$$

Code: `engine/src/processes/masked_stretch.cpp`, function `protection`.
Source: [S2] for a mask made of the image as the step before left it; one weight for all channels is
Starbench's choice: their order stays.

$$
t = \frac{(m - 1)x}{(2m - 1)x - m}, \qquad x \leftarrow t + k(x - t)
$$

Code: `engine/src/processes/masked_stretch.cpp`, function `masked_step`.
Source: [S1] for $t$, through `engine/src/processes/midtone_transfer.h`, and [S2] for masking it by
the image; the form of the mix is Starbench's choice: with $k = 0$ the pixel takes the whole step,
with $k = 1$ it stays.

Which of the two weights is used is set by **Protect by** (`protect_by`). The brightest channel is
never below the mean, so it holds a pixel back more: coloured stars end darker and more saturated
than with the mean.

### The midtone

$m$ is the value between $10^{-12}$ and $1/2$ for which a pixel that starts at the sky levels ends,
after $n$ steps, with

$$
\frac{1}{C_s}\sum_c x_c = B
$$

Code: `engine/src/processes/masked_stretch.cpp`, functions `step_midtone_for` and `mean_after`.
Source: [S2] for steps towards a chosen background; one midtone for all steps, found by bisection on
the levels of all channels, is Starbench's choice: the sky then ends at the target.

In a colour image the mean of the channels reaches the target, not each single channel.

A few steps cannot reach every target, because each one spares the sky by its own brightness.

### Where the curve falls

In a mono image, and in a grey pixel, $k = x$, and one step becomes

$$
x \leftarrow t(1 - x) + x^2
$$

Code: `engine/src/processes/masked_stretch.cpp`, function `masked_step`.
Starbench's derivation: the formula of a step with $k = x$, sorted by $t$.

For a small midtone $t$ is near 1 almost everywhere. What remains is $1 - x + x^2$, which falls up
to $x = 1/2$. The curve falls somewhere if $m$ is below about 0.047, for any number of steps.

### Measured on a star field

`tests/masked_stretch_test.cpp` stretches a made-up star field to a background of 0.125. A star with
a peak of 0.6 ends at 0.836 after 100 steps, and at 0.994 after one midtone curve to the same
background. Its width at half of the peak grows from 3.5 to 8.1 pixels with the steps, and to 8.6
with the one curve. Between 100 and 1000 steps no sample of this field changes by more than 0.0021.

A brighter star gives the clearer case: with 100 steps one with a peak of 0.9 ends at about 0.93, where
a single curve to the same sky takes it to 1, and its width at half of the peak comes out about a tenth
smaller (help text in `engine/src/processes/masked_stretch.cpp`).

## Edge cases, NaN and colour

- NaN: stays NaN. A channel without a value is left out of the protection, and the other channels
  are still stretched.
- Values outside 0 to 1: are clipped. Minus infinity becomes 0 and plus infinity becomes 1. An image
  kept in data numbers (more than half of the finite samples of a channel above 1) is refused with a
  message.
- Colour: all channels of a pixel take a step with the same weight, so the brightest channel stays
  the brightest. The ratios between the channels do change. Each channel goes through the curve on
  its own, which makes colours paler in the parts that rise much.
- Alpha and further channels: are treated like colour channels. They count for the black point, the
  sky and the protection.
- Selection and mask: a selection mixes the stretched sample with the old one by its weight, and a
  pixel outside it keeps its bits. The measurements use the whole image, or the rectangle, in any
  case.
- As an adjustment layer the process measures the picture below it, and measures it again when that
  changes.

The process leaves the image as it is, with a message, if the image looks stretched already:

- the sky after the black point is at or above the target; or
- no sample of the area lies between Floor and Ceiling, but the median of those above Floor, as the
  mean of the channels, is at or above the target. For an even number of samples this median is the
  upper of the two middle values.

It stops with a message, and changes nothing, in these cases:

- The image has no finite sample, or the area has none above Floor.
- The sky is at or below the black point.
- The target cannot be reached in the given number of steps.
- The sky of a channel lies above Ceiling.

### How a sky above Ceiling is noticed

If Ceiling lies below the sky, only the dark end of its noise is left between the limits, and the
background would be measured too low. A channel is refused when fewer than half of its samples above
Floor lie at or below Ceiling, and one of these holds as well:

- they are fewer than 5 % of those samples;
- they crowd against Ceiling:

$$
H - q_c < 1.35 \thinspace (q_c - u_c)
$$

Code: `engine/src/processes/masked_stretch.cpp`, function `sky_above_ceiling`.
Starbench's choice: for a sky with normally distributed noise the ratio of the two distances is 1.08
to 1.27 with Ceiling 0.5 to 4 noise widths below the sky, and at least 2 with Ceiling one noise
width above it.

A channel with no sample between the limits is refused too, if another channel has a sky there or
the sky lies below the target. The message names the measured sky and suggests about twice its value
for Ceiling, at most 1.

## GPU

<!-- BEGIN GENERATED GPU masked_stretch -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU masked_stretch -->

The page [GPU exactness](../methods/gpu-exactness.md) says in general which path runs when. Masked
Stretch is the one process whose fast variant the program may also keep. With a GPU device chosen in
the Device menu, previews, Apply and adjustment layers all use it. With the CPU chosen the preview
runs on the CPU as well, so that it shows what Apply gives. The command line and Python take the
bit-equal path with `--device gpu` or `device="gpu"`, unless you ask for the fast one. The MCP
server does the same.

The black point, the sky and the midtone are always measured on the CPU. The steps go to the device,
with these exceptions:

- Images of more than four channels are computed on the CPU, and the process says so.
- In a one-channel image with few different values, as 8-bit and 16-bit data have, each value is
  computed once on the CPU and looked up. This is exact.

Where rounding could take the fast variant too far, a pixel is computed again on the CPU. So every
sample stays within 0.0001 of the exact result, about 6.5 levels of 16-bit data.

Code: `engine/src/processes/masked_stretch.cpp`, functions `compute_on_gpu`, `compute_fast_on_gpu`,
`by_value` and `masked_steps_fast_on_device`.

## From the command line and Python

- `starbench-cli apply masked_stretch input.xisf output.xisf --background-target 0.1`; see
  [Command line](../cli.md). A display function stored in the input is left out of the output,
  because it would brighten the result a second time.
- `starbench.masked_stretch(image, background_target=0.1)`; see [Python](../python.md). The image is
  changed in place.

## Sources

- [S1] Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
  (MTF)", <https://siril.readthedocs.io/en/stable/processing/stretching.html>. Used for: the curve
  of a step, with its black point.
- [S2] The following public descriptions. Used for: repeated weaker curves, each masked by the image
  the one before left; a background target; a black point by a share of the samples; limits for the
  background and a region to measure it in; the default values. No code was read.

The public sources include the announcement of
the tool MaskedStretch of
PixInsight 1.8.1 by Juan Conejero (Pleiades Astrophoto), thread "New MaskedStretch Tool" of
the PixInsight Forum, 23 January 2014,
https://pixinsight.com/forum/index.php?threads/new-maskedstretch-tool.6420/ (weaker midtone
transfer functions one after another, each masked with the result of the previous one, a
point operation, up to a target background, which a region of interest may measure);
V. Peris, "Dynamic Range and Local Contrast", tutorial, Pleiades Astrophoto,
https://pixinsight.com/tutorials/NGC7023-HDR/ (masked histogram transformations repeated up
to a chosen mean background). [C. van den Berge, CEDIC 2017, slide 30][cedic-masked]
shows target, iteration count, mask type and limits.

[cedic-masked]: https://www.cedic.at/arc/c17/dwn/pub/CEDIC17_L04_Christian_vd_Berge.pdf#page=30

The announcement credits the technique to Carlos Sonnenstein.

The descriptions leave open how a step mixes, whether the limits act before or after the black
point, and how the midtone is found. These parts are Starbench's own, as marked above.

## See also

- [Midtone transfer](../methods/midtone-transfer.md), the curve of a step
- [Sky background](../methods/sky-background.md#measuring-in-a-rectangle), measuring in a rectangle
- [Detail-Preserving Stretch](detail_preserving_stretch.md), a curve that follows the surroundings
- [Faint Stars](faint_stars.md), to lift faint stars after the stretch
