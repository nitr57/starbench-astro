<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Statistical Stretch

`statistical_stretch` · Menu: Stretch · Linear data: yes · GPU: within 5e-7

Statistical Stretch makes a linear image visible in one step. It measures the sky and its noise where
stars and nebulae do not disturb, sets black a chosen number of noise widths below the sky, and brings
the sky to exactly the brightness you ask for.

## When to use it

- Your image comes from stacking, and you want a first stretch whose black point spares the noise of
  the sky. The window tells you before Apply how many samples become black.
- The background of a colour image has a cast that should go. The default stretches each channel on
  its own and makes the background neutral grey.
- You want strong, true colours in the first stretch. Set **Channels** to **Luminance**.
- The image has black borders from registration. Samples at 0 and below are not measured.
- The background of a stretched image is too bright. This stretch also darkens, while
  [Auto Stretch](auto_stretch.md) leaves such an image as it is.
- To protect faint shadows by the shape of the histogram rather than by the noise, use
  [Balanced Stretch](balanced_stretch.md).

## In the program

The window has no histogram. Below **Shadow clipping**, the row **Clipped to black** says how many
samples the black point turns black, as a count and a percentage. It is measured anew when you change
**Shadow clipping** or **Channels** or when the image changes, and is dimmed meanwhile.

- With the channels each on their own there is one figure for each channel, with **Linked** one for all
  together, and with **Luminance** one for the linked stretch and one for the luminance.
- "nothing" means that no sample is clipped.
- A dash means that the image cannot be measured. The tooltip says why.
- In the window of an adjustment layer, the row measures what the layer receives from the layers
  below it.

**Colour keeping** is switched off unless **Channels** is set to **Luminance**.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. Applying the stretch to the pixels
switches the display stretch of the window off, so that the image is not brightened twice. Undo
switches it on again. After the step the console names each sky, black point and midtone
found and what the black point clipped, and warns where the stretch made the sky darker.

## Parameters

<!-- BEGIN GENERATED PARAMETERS statistical_stretch -->

| Parameter | Identifier | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|
| Background target | `background_target` | real number from 0.001 to 0.99 | `0.25` | | Brightness the sky background should have after the stretch, from 0 (black) to 1 (white). Around 0.25 shows faint detail well; lower values give a darker picture with more contrast, higher values bring out the faintest parts together with their noise. |
| Shadow clipping | `shadow_clipping` | real number from 0.5 to 10 sigma | `5` sigma | | How far below the sky the black point lies, in noise widths: standard deviations of the sky's noise, measured on the darker half of the samples above 0. Smaller values clip more of the noise to black and give a darker, harder background; larger values give a softer one. At 5 next to nothing of plain noise is clipped. The black point never goes below the darkest sample above 0. Statistical Stretch of Seti Astro Suite Pro counts in a narrower width: its value times 0.59 gives the value here (its 5 is about 3). |
| Channels | `channels` | one of `each`, `linked`, `luminance` | `each` | | How the channels of a colour image are stretched. Makes no difference for mono images.<br>`each` (Each on its own): Every channel gets its own black point and curve, so the background becomes neutral grey.<br>`linked` (Linked): All channels get the same black point and curve, so the colour balance stays, including a colour cast of the background.<br>`luminance` (Luminance): The brightness of each pixel is stretched and its colour channels are multiplied by one factor, which keeps the colours of the linear image. |
| Colour keeping | `colour_keeping` | real number from 0 to 1 | `0.6` | `channels` is `luminance` | With Channels set to Luminance: how much of the result keeps the colours of the linear image. 1 takes the luminance stretch alone, which gives the strongest colour; 0 takes the linked stretch; values between mix the two. |

<!-- END GENERATED PARAMETERS statistical_stretch -->

### Which channels to take

- **Each on its own** for an image whose colours are not calibrated yet, or whose background is to be
  neutral. It also changes the colours of stars and nebulae.
- **Linked** for an image whose colours are right, to keep the balance of the channels. Bright colours
  turn paler.
- **Luminance** for an image whose colours are right and are to stay strong. If they become too
  strong, lower **Colour keeping**.

## Method

1. The sky of each channel is measured: the median of its samples above 0 and the noise width of the
   darker half of them.

   Code: `engine/src/processes/statistical_stretch.cpp`, function `channel_skies`;
   `engine/src/processes/sky_measure.cpp`, function `measure_sky`.

2. The black point goes **Shadow clipping** noise widths below the sky, but not below the darkest
   sample above 0. Linked channels share the lowest black point and the mean of the medians.

   Code: `engine/src/processes/sky_measure.cpp`, function `sky_black_point`;
   `engine/src/processes/statistical_stretch.cpp`, function `linked_sky`.

3. The midtone is computed that brings the sky to **Background target**, and every sample goes through
   the curve of Histogram Stretch with the white point 1.

   Code: `engine/src/processes/statistical_stretch.cpp`, function `transfer_of`;
   `engine/src/processes/midtone_transfer.h`, function `apply_transfers`.

4. With **Channels** set to **Luminance**, the luminance of the pixels is measured and stretched in the
   same way. The three colours of a pixel are multiplied by one factor, and the result is mixed with
   the linked stretch.

   Code: `engine/src/processes/statistical_stretch.cpp`, functions `plan_for`, `kept_colour` and
   `stretch_keeping_colour`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $v$ | a sample |
| $M_c$ | median of the finite samples of channel $c$ above 0 |
| $b_c$ | black point of channel $c$ by itself |
| $n$ | number of channels with a finite sample above 0 |
| $b$, $M$ | black point and brightness of the sky that enter the curve |
| $x$ | the sky after the black point |
| $t$ | `background_target` |
| $m$ | midtone |
| $q$ | share of the samples that the black point clips |

### Black point and midtone

$M_c$ and $b_c$ are the median and the black point of the section [From the darker
half](../methods/sky-background.md#from-the-darker-half) of the page Sky background. The factor
called $h$ there is `shadow_clipping`. It counts in standard deviations of the noise.

With `channels` set to `each`, $b = b_c$ and $M = M_c$ for each channel. Linked channels share

$$
b = \min_c b_c, \qquad M = \frac{1}{n} \sum_c M_c
$$

Code: `engine/src/processes/statistical_stretch.cpp`, function `linked_sky`.
Source: [S1] for giving linked channels one black point and one sky; how the two are found is Starbench's
choice: Starbench departs from [S1], which measures the samples of all channels together, and takes
the rule of [Auto Stretch](auto_stretch.md), by which no channel loses more of its sky than
**Shadow clipping** allows.

The sky after the black point is

$$
x = \frac{M - b}{1 - b}
$$

Code: `engine/src/processes/statistical_stretch.cpp`, function `transfer_of`.
Source: [S2], through the type `MidtoneTransfer`.

The midtone $m$ for this $x$ and the target $t$, and the curve, are on the page
[Midtone transfer](../methods/midtone-transfer.md#the-midtone-for-a-target). A sample equal to $M$
comes out as $t$. If $x > t$, $m$ is above 1/2 and the stretch darkens. That a black point, the median
and a midtone transfer make the stretch is the method of [S1].

### What the black point clips

$$
q = \frac{\text{number of samples with } 0 < v \le b}{\text{number of finite samples with } v > 0}
$$

Code: `engine/src/processes/statistical_stretch.cpp`, functions `clipped_samples` and `clip_text`;
`engine/include/starbench/stretch_curve.h`, type `BlackPointClip`.
Source: [S1] for showing what the black point clips; the way of counting is Starbench's choice: samples
at or below 0 are black already, so Starbench departs from [S1] and leaves them out, and it gives each
black point a count of its own.

For linked channels the samples of all channels are counted together, for the luminance the pixels
with a luminance above 0. Where the black point stops at the darkest sample, that sample is clipped.

For normally distributed noise around the sky, the default of 5 clips about 3 in 10 million samples,
and a value of 3 about 1350 in a million. `tests/statistical_stretch_test.cpp` checks both on
simulated noise.

### Luminance

The factor for the three colours, the division by the brightest channel where one passes white, and
the mix with the linked stretch are on the page [Colour-preserving
stretch](../methods/colour-preserving-stretch.md). Here

- the brightness is the luminance of BT.709, rounded to a 32-bit float;
- the curve is the midtone transfer with the black point and the midtone measured on this luminance,
  with the same `shadow_clipping` and `background_target`;
- `colour_keeping` is the share $c$ of the colour-preserving result.

A sample turns black where both parts of the mix are black. With `colour_keeping` at 0 only the linked
stretch counts, at 1 only the luminance.

## Edge cases, NaN and colour

- NaN: is left out of the measurement and stays NaN. Infinite samples are left out as well; minus
  infinity becomes 0 and plus infinity 1.
- Values outside 0 to 1: are clipped. An image kept in data numbers (more than half of the samples of
  a channel above 1) is refused with a message. An adjustment layer takes what lies below it as it
  is, but stops as well if the sky lies at or above 1.
- No finite sample above 0 in the whole image, or a sky at or above 1 in any channel: the process stops
  with a message, and the image stays as it was. With **Luminance** it stops too if no pixel has a
  luminance above 0.
- A single channel without a sample above 0: is only clipped to 0 to 1 when the channels are stretched
  each on their own. Linked channels leave it out of the measurement.
- A sky without measurable noise, as in a constant image: the black point is 0.
- Colour, alpha and further channels: with **Luminance**, channels after the third get the linked
  stretch, and so does a pixel with a NaN or infinite sample among its three colours or with a
  luminance too large for a 32-bit float. With **Luminance**, an image of one or two channels is
  stretched as linked. A mono image gives the same result in every mode.
- Selection and mask: the whole image is measured. A selection mixes the stretched sample with the
  old one by its weight. With Layer › Edit Mask the process stretches the mask of the layer.

## GPU

<!-- BEGIN GENERATED GPU statistical_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU statistical_stretch -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. Statistical Stretch has no fast variant, so previews and kept steps on a GPU device both
use the reference path. The sky is always measured on the CPU; the device applies the curve. The CPU
computes everything

- with **Channels** set to **Luminance** on an image of three channels or more, where the measurement
  takes most of the time;
- if a midtone lies below $10^{-9}$ or above 0.9999.

The bound is that of one midtone transfer in 32-bit floating point; see
[Accuracy](../methods/midtone-transfer.md#accuracy) on the method page.
`tests/statistical_stretch_test.cpp` checks it for this process.

## From the command line and Python

- `starbench-cli apply statistical_stretch input.xisf output.xisf --channels linked`; see
  [Command line](../cli.md). It prints the black points, the midtones and what was clipped. A display
  function stored in the input is left out of the output, because it would brighten the result a
  second time.
- `starbench.statistical_stretch(image, channels="linked")`; see [Python](../python.md). The image is
  changed in place.
- `starbench.statistical_stretch_clipping(image, shadow_clipping=5.0)` says what the black points would
  clip and changes nothing.

The MCP server returns the same figures with the result of the step, as `black_points`.

## Sources

- [S1] Franklin Marek, Statistical Stretch in Seti Astro Suite Pro. Used for: the black point a
  number of noise widths below the median, the midtone that moves the median to the target, the
  stretch of the luminance with its mix, the count of what is clipped, and the defaults of
  **Background target**, **Channels** and **Colour keeping**. Starbench departs from it in these
  points: the noise width is the standard deviation of the noise, so the same **Shadow clipping**
  lies further below the sky; the sky is measured on all samples above 0, without those at 0 and
  below; the black point never goes below 0; linked channels follow the rule of Auto Stretch; the
  luminance always has the weights of BT.709; the clipped samples are counted for each black point,
  without those at or below 0. The options to divide by the maximum, to add an S-shaped curve and to
  compress the highlights are left out, because [Histogram Stretch](midtone_stretch.md) with its
  white point, [Curves](curves.md) and [Dynamic Range Compression](dynamic_range_compression.md) do
  this. `statistical_stretch`: a first stretch of a linear image from the statistics of its sky,
  after Statistical Stretch of Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro, `stat_stretch.py` and `imageops/stretch.py`, read
  in version 2.2.3; written anew, no code taken).
- [S2] Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
  (MTF)", equations 1 and 2, <https://siril.readthedocs.io/en/stable/processing/stretching.html>.
  Used for: the curve with black and white point.

## See also

- [Sky background](../methods/sky-background.md), how the sky and its noise are measured
- [Midtone transfer](../methods/midtone-transfer.md), the curve and the midtone for a target
- [Colour-preserving stretch](../methods/colour-preserving-stretch.md), what **Luminance** does
- [Auto Stretch](auto_stretch.md) and [Balanced Stretch](balanced_stretch.md), which measure the sky in
  other ways
- [Curves](curves.md) and [Dynamic Range Compression](dynamic_range_compression.md), for contrast
  and bright parts after the stretch
