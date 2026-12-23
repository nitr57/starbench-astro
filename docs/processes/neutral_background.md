<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Neutral Background

`neutral_background` · Menu: Background · Linear data: yes · GPU: bit-equal, fast variant

Neutral Background takes a colour cast out of the sky. It measures how bright the sky is in each
colour channel and shifts or scales the channels until all of them show the same sky level, so that
the background becomes grey.

## When to use it

- The sky of your stacked colour image is orange from street lights or green from the camera.
- You want to stretch a linear image and the channels start at different levels, so that the stretch
  would strengthen the cast.
- If the cast changes across the image, take the gradients out first with
  [Gradient Removal](gradient_removal.md). Neutral Background has one setting per channel for the
  whole image, so it cannot make a sky neutral that is red on one side and blue on the other.
- To give the stars their right colours, use
  [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md). It can bring
  the background together with this process as well.

## In the program

The window has no editor of its own; every setting is a row of the form. The rectangle of
**Measured on** is typed in as numbers, and its four rows count only while **Rectangle** is chosen.

The preview always computes the whole image at full size, because the sky level is measured on all
of it. The process can also be an adjustment layer. It then measures what lies below the layer.

A selection limits where the result is applied. It does not limit what is measured; for that, choose
**Rectangle**.

## Parameters

<!-- BEGIN GENERATED PARAMETERS neutral_background -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Correction | `correction` | | one of `shift`, `scale` | `shift` | | How the channels are brought together. Shift adds a constant to each channel, right for light pollution. Scale multiplies each channel, like a white balance on the background.<br>`shift` (Shift): Adds a constant to each channel, so that its background reaches the target. Keeps the colour of stars and objects.<br>`scale` (Scale): Multiplies each channel, so that its background reaches the target. Changes the colour of everything by the same factors. |
| Target | `target` | | one of `average`, `darkest` | `average` | | The background level all channels end up with: the average of their levels (keeps the brightness of the background) or the level of the darkest channel (the background only gets darker).<br>`average` (Average): The mean of the channels' background levels.<br>`darkest` (Darkest channel): The lowest of the channels' background levels. |
| Tolerance | `tolerance` | Fine tuning | real number from 1 to 10 sigma | `3` sigma | | How far from the typical sky a pixel may be and still count as background, in noise widths (standard deviations of the background noise). Smaller values leave out more of the faint outskirts of objects; larger values let more of them in. 3 suits most images. |
| Ceiling | `ceiling` | Fine tuning | real number from 1E-05 to 1 | `1` | | Pixels brighter than this never count as background, in any channel. Leave it at 1 unless an object fills most of the frame; then set it just above the brightness of the sky between the stars. |
| Measured on | `background_area` | Background | one of `whole`, `rectangle` | `whole` | | Which pixels the sky's median is taken from. Choose Rectangle when a large object would raise the median of the whole image.<br>`whole` (Whole image): All pixels.<br>`rectangle` (Rectangle): The pixels inside Left, Top, Width and Height. |
| Left | `area_left` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Column where the rectangle starts, counted from 0 at the left edge of the image. Only for Measured on Rectangle. |
| Top | `area_top` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Row where the rectangle starts, counted from 0 at the top edge of the image. Only for Measured on Rectangle. |
| Width | `area_width` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many columns the rectangle spans; 0 takes every column up to the right edge. Only for Measured on Rectangle. |
| Height | `area_height` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many rows the rectangle spans; 0 takes every row down to the bottom edge. Only for Measured on Rectangle. |

<!-- END GENERATED PARAMETERS neutral_background -->

**Shift** or **Scale**: light pollution and sky glow add light to every pixel of a channel, so a
constant takes their colour off again, and the light of the stars above the sky stays as it was.
**Scale** is a white balance made on the sky. The ratio of the channels changes for everything in
the image, stars included.

**Average** or **Darkest channel**: with the average, the sky keeps its mean brightness; it gets
darker in some channels and brighter in others. With the darkest channel, it only gets darker.

## Method

1. In each channel, the level of the sky is measured as a clipped median: the median of the samples,
   taken again and again without those far from it, until stars, nebulae and dark borders have
   dropped out. [Sky background](../methods/sky-background.md#the-clipped-median) describes it.

   Code: `engine/src/processes/neutral_background.cpp`, function `background_level`.

2. The mean or the smallest of these levels becomes the target, and each channel gets the constant
   or the factor that brings its level there.

   Code: `engine/src/processes/neutral_background.cpp`, function `measure`.

3. All samples of a channel are shifted or scaled by it. A channel that is at the target already is
   copied.

   Code: `engine/src/processes/neutral_background.cpp`, function `compute`.

## Mathematics

The formulas of the clipped median are on the method page [S1] [S2]. There, `tolerance` is $k$ and
`ceiling` is $c$, the upper limit. `background_area` with `area_left`, `area_top`, `area_width` and
`area_height` decides which pixels are measured.

| Symbol | Meaning |
|---|---|
| $q$ | a channel of the image |
| $m_q$ | sky level of channel $q$, the last median of its clipping |
| $n$ | number of channels with a level |
| $t$ | target level |
| $o_q$ | constant that is added to channel $q$ |
| $f_q$ | factor that channel $q$ is multiplied by |
| $v$, $v'$ | a sample of channel $q$ before and after the process |

The parameter `target` chooses the common level:

$$
t = \begin{cases}
\frac{1}{n} \sum_q m_q & \text{Average} \cr
\min_q m_q & \text{Darkest channel}
\end{cases}
$$

Code: `engine/src/processes/neutral_background.cpp`, function `measure`.
Starbench's choice: the mean keeps the background as bright as it was, the smallest level only
darkens.

The parameter `correction` chooses between a constant and a factor:

$$
o_q = t - m_q, \quad f_q = 1 \quad \text{(Shift)} \qquad \text{or} \qquad
o_q = 0, \quad f_q = \frac{t}{m_q} \quad \text{(Scale)}
$$

Code: `engine/src/processes/neutral_background.cpp`, function `measure`.
Starbench's choice: the simplest correction that makes the levels agree; a sample at $m_q$ becomes
$t$ in both cases.

Every sample of the channel is then changed alike:

$$
v' = f_q v + o_q
$$

Code: `engine/src/processes/neutral_background.cpp`, function `compute`.
Starbench's derivation: the shift and the factor above in one formula.

It is computed in 64-bit arithmetic and rounded once to a 32-bit float.

With **Shift**, the difference between a star and the sky around it, $v - m_q$, stays the same in
every channel. With **Scale**, it is multiplied by $f_q$.

## Edge cases, NaN and colour

- NaN stays NaN, and infinite samples stay infinite. Neither is used for the measurement.
- Nothing is clipped. With **Shift**, samples darker than the sky can fall below 0; a stretch shows
  them as black.
- Mono images and masks: with a single channel there is nothing to bring together, and the image
  stays as it is.
- Further channels: every channel is measured, counts for the target and is corrected in the same
  way, also in an image of two or of more than three channels.
- With **Whole image**, a channel without any finite sample stays as it is and does not count for
  the target. If no channel has one, nothing changes.
- No sky below the ceiling: if a channel has finite samples but none of them is at or below
  `ceiling`, the process stops with a message. This also happens to an image in data numbers, whose
  samples lie far above 1; scale it to the range 0 to 1 first.
- **Scale** needs a sky level above 0 in every measured channel. Otherwise the process stops with a
  message; use **Shift** for such an image.
- Rectangle: it has to lie inside the image. If a channel has no finite sample at or below the
  ceiling in it, the process stops and asks for another area.
- An object that fills most of the measured area is taken for the sky.
  `tests/neutral_background_test.cpp` shows it with a nebula of brightness 0.5 on 60 % of the
  pixels: with a ceiling of 1 the process measures the nebula, with a ceiling of 0.1 the sky.
- Flux calibration: the process does not count as one that keeps the scale, so the keywords of
  [Flux Calibration](flux_calibration.md) are removed from the result.

## GPU

<!-- BEGIN GENERATED GPU neutral_background -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 2E-06 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU neutral_background -->

[GPU exactness](../methods/gpu-exactness.md#which-path-runs-when) says when the program takes the
CPU and when the GPU device. The reference path is used for Apply and for adjustment layers, the
fast variant for previews.

The sky levels are always measured on the CPU, on both paths. The device gets the constants and
factors and computes $v'$ from them. The reference path gets them as the bits of 64-bit numbers and
computes in 64-bit arithmetic, so nothing is lost on the way.

The fast variant computes $v'$ in 32-bit arithmetic. Its error grows with the factor and the
constant. If a channel has a factor above 4 or a constant beyond ±1, the exact kernel therefore
takes the place of the fast one. `tests/exact_gpu_processes_test.cpp` checks that the reference path
is bit-equal, `tests/fast_gpu_processes_test.cpp` checks the bound of the fast variant.

## From the command line and Python

- `starbench-cli apply neutral_background input.xisf output.xisf --correction shift`; see
  [Command line](../cli.md).
- `starbench.neutral_background(image, correction="shift")`; see [Python](../python.md). The image
  is changed in place.

## Sources

- [S1] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", Astronomy and
  Astrophysics Supplement Series 117 (1996), 393-404, section on background estimation. Used for:
  clipping around the median until the level settles.
- [S2] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283, section 1. Used for: the median absolute
  deviation as the width of the noise.

## See also

- [Sky background](../methods/sky-background.md), how the level is measured
- [Gradient Removal](gradient_removal.md), for a cast that changes across the image
- [Colour Balance](colour_balance.md), to set the factors of the channels yourself
- [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md), for the colour
  of the stars
