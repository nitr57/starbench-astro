<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Auto Stretch

`auto_stretch` · Menu: Stretch · Linear data: yes · GPU: within 5e-7

Auto Stretch makes a linear image visible without asking for any numbers. It measures how bright the
sky background is and how much it varies, sets black a little below it and brings the background to
a chosen brightness.

## When to use it

- Your image comes from stacking and looks almost black, and you want a good first picture at once.
- You like what [Display Stretch](../procedures/display_stretch.md) shows on the screen and want the
  image itself to look so. The automatic display stretch follows the same rule with the same
  defaults.
- The background of a colour image has a cast that should go. Switch **Link channels** off.
- The image has wide black borders, or the background is to become darker than it is: use
  [Statistical Stretch](statistical_stretch.md). It leaves black borders out of the measurement and
  brings the background to the target from either side.
- To set the points yourself, use [Histogram Stretch](midtone_stretch.md).
- To keep the colours of stars and nebulae, use [Arcsinh Stretch](arcsinh_stretch.md). The curve of
  Auto Stretch acts on each channel by itself, so bright colours turn paler.

## In the program

The window has three settings and no histogram. **Shadow clipping** is in the section **Fine tuning**,
which is folded at first. The window does not show the black point and the midtone it finds.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. Applying the stretch to the pixels
switches the display stretch of the window off, so that the image is not brightened twice. Undo
switches it on again.

In the window [Display Stretch](../procedures/display_stretch.md), **Apply to the Image** stretches the
pixels as the image is shown. Which process makes the step depends on where the display stretch comes
from:

- Automatic and following the image: Auto Stretch, with the settings shown in that window.
- Automatic, but from the display function stored in the file, which the window says: Histogram
  Stretch, with the points of the file.
- Set by hand: Histogram Stretch, with these points.

The button is switched off where such a step is not possible, for example if the display stretch
changes nothing or a display function of the file widens the range of the picture. Its tooltip then
gives the reason.

## Parameters

<!-- BEGIN GENERATED PARAMETERS auto_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Background target | `background_target` | | real number from 0.01 to 0.5 | `0.25` | Brightness the sky background should have after the stretch, on the scale from 0 (black) to 1 (white). Around 0.25 shows faint detail well; lower values give a darker, higher-contrast picture, higher values bring out more of the faintest parts together with their noise. |
| Link channels | `link_channels` | | `true` or `false` | `true` | On: every colour channel is stretched with the same settings, which keeps the colour balance of the image, including a colour cast of the background. Off: every channel is stretched on its own, which makes the background neutral grey; use it when the background still has a colour cast that should go. Makes no difference for mono images. |
| Shadow clipping | `shadow_clipping` | Fine tuning | real number from 0.5 to 10 sigma | `2.8` sigma | Distance of the black point below the background in noise widths. Smaller values give more contrast but clip more faint detail. |

<!-- END GENERATED PARAMETERS auto_stretch -->

## Method

1. For each channel measured, that is red, green and blue, or the one channel of a grey image, the
   median of all finite samples is taken as the brightness of the sky, and the median absolute
   deviation (MAD) as the measure of its noise. Both count samples at 0 and below.

   Code: `engine/src/processes/auto_stretch.cpp`, function `statistics_for`.

2. Each channel gets a black point a few noise widths below its sky. With **Link channels** on, all
   channels then take the lowest of these black points and the mean of the medians.

   Code: `engine/src/processes/auto_stretch.cpp`, functions `black_point` and `transfers_for`.

3. The midtone is computed that brings the sky to **Background target**.

   Code: `engine/src/processes/auto_stretch.cpp`, function `settings_for`.

4. Every sample goes through the curve of Histogram Stretch with this black point and midtone and the
   white point 1.

   Code: `engine/src/processes/midtone_transfer.h`, function `apply_transfers`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $M_c$ | median of the finite samples of channel $c$ |
| $D_c$ | MAD of channel $c$: the median of the distances of its finite samples from $M_c$ |
| $k$ | `shadow_clipping`, in noise widths |
| $t$ | `background_target` |
| $b_c$ | black point of channel $c$ by itself |
| $n$ | number of measured channels with a finite sample |
| $b$, $M$ | black point and brightness of the sky that enter the curve |
| $x$ | the sky after the black point |
| $m$ | midtone |

How the median and the MAD are taken is on the page [Robust
statistics](../methods/robust-statistics.md#median-absolute-deviation).

The black point of a channel lies $k$ noise widths below its sky:

$$
b_c = \begin{cases}
\max(0, M_c - k \cdot 1.4826 \thinspace D_c) & D_c > 0 \cr
0 & D_c = 0
\end{cases}
$$

Code: `engine/src/processes/auto_stretch.cpp`, function `black_point`.
Source: [S1] for a black point a number of noise widths below the background; [S3] for the noise
width $1.4826 \thinspace D_c$, which is the standard deviation for normally distributed noise. The black
point 0 for a MAD of 0 is Starbench's choice: there is no noise width to measure with, and so nothing
is clipped. For the lower limit 0 the code gives no reason.

With `link_channels` on, all channels share one black point and one sky:

$$
b = \min_c b_c, \qquad M = \frac{1}{n} \sum_c M_c
$$

Code: `engine/src/processes/auto_stretch.cpp`, function `transfers_for`.
Starbench's choice: a common black point above the sky of the darkest channel would turn most of its
background black and change the colour of the sky, which linking is meant to keep.

With `link_channels` off, $b = b_c$ and $M = M_c$ for each channel.

Black and white point spread the range from $b$ to 1 over 0 to 1. The sky then lies at

$$
x = \frac{M - b}{1 - b}
$$

Code: `engine/src/processes/auto_stretch.cpp`, function `settings_for`.
Source: [S1], through the type `MidtoneTransfer`.

The midtone $m$ for this $x$ and the target $t$, and the curve itself, are on the page
[Midtone transfer](../methods/midtone-transfer.md#the-midtone-for-a-target). A sample equal to $M$
comes out as $t$.

If $M \ge t$, the image was probably stretched before. The process then takes $b = 0$ and
$m = 1/2$, which leaves samples from 0 to 1 as they are. If $M < t$, the curve always brightens:
because $b(1 - M) \ge 0$, $x$ is at most $M$ and so below $t$ too.

The defaults of 2.8 noise widths and a background of 0.25 are those of [S2].

## Edge cases, NaN and colour

- NaN: is left out of the measurement and stays NaN. Infinite samples are left out as well; minus
  infinity becomes 0 and plus infinity 1.
- Values outside 0 to 1: are measured like all others and then clipped, also where the background is
  already at the target and the curve changes nothing else.
- A background at or below 0, as in an image that is more than half black: the process stops with a
  message, and the image stays as it was. With linked channels the mean of the medians decides, with
  separate channels each median.
- A background at or above 1 in any of the channels measured: the process stops with a message,
  because the image is not scaled to 0 to 1. As an adjustment layer it leaves the picture below it
  as it is instead, and says so.
- A background without measurable noise, as in a constant image: the black point is 0. With linked
  channels one such channel sets the black point of all to 0.
- Colour, alpha and further channels: only the channels the program shows are measured, the first
  three, or the first of an image with one or two. With linked channels a further channel, such as an
  alpha channel, goes through the common curve; with separate channels it is left as it is, except
  that values outside 0 to 1 are clipped. A channel without a finite sample does not take part in the
  measurement.
- Selection and mask: the whole image is measured. A selection mixes the stretched sample with the
  old one by its weight. With Layer › Edit Mask the process stretches the mask of the layer.

## GPU

<!-- BEGIN GENERATED GPU auto_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU auto_stretch -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. Auto Stretch has no fast variant, so previews and kept steps on a GPU device both use the
reference path. The sky is always measured on the CPU; the device applies the curve. If a midtone
is below $10^{-9}$, as with an extremely dark background, the CPU applies the curve too.

The bound is that of one midtone transfer in 32-bit floating point; see
[Accuracy](../methods/midtone-transfer.md#accuracy) on the method page.
`tests/midtone_transfer_gpu_test.cpp` checks it for Auto Stretch on images with very small values.

## From the command line and Python

- `starbench-cli apply auto_stretch input.xisf output.xisf --background-target 0.2`; see
  [Command line](../cli.md). A display function stored in the input is left out of the output,
  because it would brighten the result a second time.
- `starbench.auto_stretch(image, background_target=0.2)`; see [Python](../python.md). The image is
  changed in place.

## Sources

- [S1] Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
  (MTF)" and the command "autostretch",
  <https://siril.readthedocs.io/en/stable/processing/stretching.html>. Used for: the curve with black
  and white point, and an automatic stretch set by a clipping of the shadows in noise widths below
  the background and a target for the background. The formulas for the points are derived
  independently.
- [S2] Free-Astro Team, Siril 1.4.4 documentation, "Commands", autostretch (2025),
  <https://siril.readthedocs.io/en/stable/Commands.html>. Used for: the defaults.
- [S3] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283, section 1. Used for: the noise width from
  the MAD.

## See also

- [Midtone transfer](../methods/midtone-transfer.md), the curve and the midtone for a target
- [Statistical Stretch](statistical_stretch.md) and [Balanced Stretch](balanced_stretch.md), which
  measure the sky in other ways
- [Histogram Stretch](midtone_stretch.md), the same curve set by hand
- [Display Stretch](../procedures/display_stretch.md), to see a linear image without changing it
