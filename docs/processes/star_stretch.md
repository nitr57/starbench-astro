<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Stretch

`star_stretch` · Menu: Stretch · Linear data: yes · GPU: within 5e-7

Star Stretch brightens an image that holds only stars. One strong curve lifts faint stars and the faint
wings of bright ones, and compresses bright cores so that they do not burn out.

## When to use it

- You took the stars out of a linear image and stretched the image without stars. Stretch the stars with
  this process, and put them back with the blend mode Screen.
- The stars should look crisper or softer. Set **Profile hardness**.
- The stars turned white when they were stretched. Raise **Colour keeping**.
- Do not use it on an image with a sky background. It sets no black point, and the curve would
  lift the sky as strongly as the faintest stars. Use [Auto Stretch](auto_stretch.md) or
  [Arcsinh Stretch](arcsinh_stretch.md) there.

## In the program

The window has the settings and no histogram. The two settings for the colour have a section of their
own.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. Applying the stretch to the pixels
switches the display stretch of the window off, so that the image is not brightened twice. Undo
switches it on again.

## Parameters

<!-- BEGIN GENERATED PARAMETERS star_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0 to 8 | `5` | How strongly faint stars are lifted. The curve starts from black 3 to the power of the amount times as steep as the image (at 5, 243 times) and flattens towards white. 0 leaves the image as it is; 4 to 6 suits most images of stars from a linear image. |
| Profile hardness | `profile_hardness` | | real number from 0.5 to 2 | `1` | How sharply stars fall off towards the sky. Above 1 the faint wings become darker and the cores brighter, which gives crisp, compact stars; below 1 the wings become brighter and the stars softer. The outline of a star at half brightness stays where it is, so this does not replace Amount. 1 leaves the curve as it is. |
| Colour keeping | `colour_keeping` | Colour | real number from 0 to 1 | `0` | How much of the stars' colour is kept. 0 stretches every channel on its own, which turns bright stars paler; 1 stretches the brightness and keeps the ratios between the channels until one reaches white. Brighter cores gradually lose saturation while keeping their hue. About 0.5 gives coloured stars with bright cores. Has no effect on images with one channel. |
| Shadow falloff | `shadow_falloff` | Colour | real number from 0 to 3 | `0` | Weakens Colour keeping in the dark parts: its share is Colour keeping times the stretched brightness to this power, which calms colour noise around the stars and in their wings. 0 keeps the same share everywhere. Has no effect while Colour keeping is 0. |

<!-- END GENERATED PARAMETERS star_stretch -->

What **Amount** does to a faint sample, with **Profile hardness** at 1:

| Amount | Slope at black | Sample that becomes middle grey |
|---|---|---|
| 0 | 1 | 0.5 |
| 2 | 9 | 0.1 |
| 4 | 81 | 0.0122 |
| 5 | 243 | 0.0041 |
| 6 | 729 | 0.00137 |
| 8 | 6561 | 0.000152 |

**Profile hardness** leaves that sample where it is and changes how steeply the curve passes through it.

## Method

1. Each sample is limited to 0 to 1.

   Code: `engine/src/processes/star_stretch.cpp`, function `limited`.

2. The curve is applied to every channel on its own. **Amount** sets how steeply it leaves black, and
   **Profile hardness** how steeply it passes middle grey.

   Code: `engine/src/processes/star_stretch.cpp`, type `StarCurve`, function `stretch_channels`.

3. With **Colour keeping** above 0 and several channels, the curve is also applied to the mean of the
   channels, and all channels of the pixel are multiplied by the same factor. Where a channel would pass
   white, the pixel moves towards grey just far enough. The result is mixed with that of step 2.

   Code: `engine/src/processes/star_stretch.cpp`, function `stretch_keeping_colour`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $a$ | `amount` |
| $k$ | slope of the curve at black with a hardness of 1 |
| $h$ | `profile_hardness` |
| $x$ | a sample, limited to 0 to 1 |
| $r$ | the ratio that the curve is written with, from 0 at black to infinity at white |
| $g(x)$ | the curve |

### Amount

$$
k = 3^a
$$

Code: `engine/src/processes/star_stretch.cpp`, function `curve_for`.
Source: [S1].

With $h = 1$ the curve is the midtone transfer with the slope $k$ at black, the black point 0 and the
white point 1; see [By the slope at black](../methods/midtone-transfer.md#by-the-slope-at-black).
It keeps black and white and brings $x = 1/(k + 1)$ to middle grey.

### Profile hardness

With the ratio $r$, the curve of the method page reads $r/(1 + r)$. The hardness raises $r$ to a power:

$$
r = \frac{k x}{1 - x}, \qquad g(x) = \frac{r^h}{1 + r^h}
$$

Code: `engine/src/processes/star_stretch.cpp`, type `StarCurve`;
`engine/src/processes/star_stretch.comp`, function `curve`.
Source: [S1] for the curve with $h = 1$, [S2] for a setting of the hardness; the power is Starbench's
choice: Starbench departs from [S2], where the setting is a constant factor on $r$, because such a factor
would only be another **Amount**.

$g(0) = 0$ and $g(1) = 1$ hold for every $h$. At $x = 1/(k + 1)$ the ratio is 1, so its power is 1
and the sample becomes 1/2 with every hardness. The slope there is $h$ times that of the curve with
$h = 1$, because the derivative of $r^h/(1 + r^h)$ by $r$ at $r = 1$ is $h/4$. So a star keeps its
outline at half brightness. With $h > 1$ its wings become darker and its core brighter, with $h < 1$
the reverse.

### Colour

The mean as brightness, the common factor, the move towards grey and the mix are on the page
[Colour-preserving stretch](../methods/colour-preserving-stretch.md), where the curve is called $f$;
here it is $g$ with its hardness. `colour_keeping` is $c$ there and `shadow_falloff` is $d$. The mix and
its weakening in the dark come from [S2].

Moving towards grey keeps the brightness that the curve asks for, so a bright star gets brighter towards
its centre even where single channels reach white.

## Edge cases, NaN and colour

- NaN: stays NaN. With **Colour keeping** above 0 the other channels of the pixel are stretched without
  it.
- Values outside 0 to 1: every sample below 0 becomes 0 and every sample above 1 becomes 1, also at
  amount 0. Infinities count the same way. An image kept in data numbers (more than half of the samples
  of a channel above 1) is refused with a message. An adjustment layer takes what lies below it as it
  is, and clips it.
- Black pixels stay black.
- Colour, alpha and further channels: every channel gets the same curve. With **Colour keeping** above 0
  all channels of the image enter the mean. In an image of one channel the colour settings do nothing.
- Selection and mask: a selection mixes the stretched sample with the old one by its weight. With Layer ›
  Edit Mask the process stretches the mask of the layer.

## GPU

<!-- BEGIN GENERATED GPU star_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU star_stretch -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. Star Stretch has no fast variant, so previews and kept steps on a GPU device both use the
reference path. Which kernel runs depends on the settings:

- With **Profile hardness** at 1 and **Colour keeping** at 0, or an image of one channel with hardness 1,
  the device computes the midtone transfer in 32-bit floating point. The declared bound is the one of
  this kernel; see [Accuracy](../methods/midtone-transfer.md#accuracy) on the method page.
- With other settings a kernel of its own repeats the steps of the CPU in 64-bit arithmetic. Its result
  differs by at most $2^{-24}$, about 6e-8. The CPU computes instead, with a warning, if the device has
  no 64-bit floating point, or if **Colour keeping** is above 0 and the image has more than four
  channels.

`tests/star_stretch_test.cpp` checks both bounds.

## From the command line and Python

- `starbench-cli apply star_stretch input.xisf output.xisf --amount 5 --colour-keeping 0.5`; see
  [Command line](../cli.md). A display function stored in the input is left out of the output, because
  it would brighten the result a second time.
- `starbench.star_stretch(image, amount=5, colour_keeping=0.5)`; see [Python](../python.md). The image is
  changed in place.

## Sources

- [S1] Franklin Marek, Star Stretch in Seti Astro Suite Pro (GPL-3.0),
  <https://github.com/setiastro/setiastrosuitepro>, read in version 2.2.3. Used for: the curve, the
  amount as the exponent of 3, its range and its default. Starbench departs from it for samples
  below 0, all of which become black, and leaves the change of colour and the removal of green to
  [Saturation](saturation.md) and [SCNR](green_cast_removal.md). The next entry names the files.
- `star_stretch`: the stretch for an image of stars alone, after Star Stretch of Seti Astro
  Suite Pro (same source, `star_stretch.py` and `applyPixelMath_numba` in
  `legacy/numba_utils.py`; no code taken): g(x) = k x / ((k - 1) x + 1) with k = 3^Amount (0 to
  8, default 5), which is the midtone transfer function with m = 1 / (k + 1) and black and
  white points 0 and 1, so with the defaults of its other settings it is computed by
  `MidtoneTransfer` on the CPU and the GPU.
- [S2] Riccardo Paterniti, VeraLux StarComposer, `VeraLux/VeraLux_StarComposer.py`. Used for: the
  mix of the colour-keeping result with the stretch of each channel, its weakening in the dark, and
  a setting called Profile Hardness. Starbench departs from it in these points: the hardness is a
  power and not a factor; a pixel with a channel beyond white moves towards grey, where [S2] limits
  each channel to 1; the brightness is the mean of the channels, without weights for a sensor; the
  stars are not blurred, and no background is subtracted. The mix and its weakening in the dark
  follow Color Grip and Shadow Convergence of VeraLux StarComposer 2.1.2 by Riccardo Paterniti
  (GPL-3.0-or-later, https://gitlab.com/free-astro/siril-scripts; no code taken).

## See also

- [Midtone transfer](../methods/midtone-transfer.md), the curve
- [Colour-preserving stretch](../methods/colour-preserving-stretch.md), how the colour is kept
- [Blend modes](../methods/blend-modes.md), Screen among them, for putting the stars back
- [Saturation](saturation.md), for stronger colours in the stars
- [SCNR](green_cast_removal.md), for a green cast in the stars
- [Faint Stars](faint_stars.md), which lifts faint stars in a stretched image
