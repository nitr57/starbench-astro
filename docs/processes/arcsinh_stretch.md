<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Arcsinh Stretch

`arcsinh_stretch` · Menu: Stretch · Linear data: yes · GPU: within 1.2e-7

Arcsinh Stretch lifts faint parts strongly, compresses bright ones and keeps the colours. Stars keep
their colour instead of turning white, because all channels of a pixel are brightened by the same
factor.

## When to use it

- Your linear image has calibrated colours, and stars and nebulae are to keep them.
- Bright cores of galaxies burn out with other stretches. The curve compresses bright parts like a
  logarithm.
- The stars look too colourful after the stretch, or their cores show odd colours. Set **Highlights** to
  **Turn white**, or lower **Colour keeping**.
- The colours of the image are not calibrated yet: the process keeps a colour cast as well. Calibrate
  them first, or use [Statistical Stretch](statistical_stretch.md) with each channel on its own.
- To choose where the contrast goes, use [Generalised Hyperbolic
  Stretch](generalised_hyperbolic_stretch.md).

## In the program

The upper plot shows the histogram of the image with the curve over it, and the lower plot the
histogram that the curve gives. Both plots apply the curve to each channel by itself, also with
**Keep colour** on, so the preview is the better guide to bright, coloured parts. A triangle marks the
black point. Drag it, or click into the plot to set it there. The wheel zooms, and dragging the plot
moves the part shown.

- The button **Black point** finds the black point in the sky background, and the button **Strength**
  finds the strength whose curve brings the background to **Background target**. Both fill in what they
  find as a given value, which you can then change. While **Black point from** is **Sky background**, the
  button **Strength** fills in the black point as well.
- With **Black point from** set to **Sky background** or **Strength from** set to
  **Background target**, the process finds the value anew in every image it is applied to. The
  window shows below the plots what it finds in this one. While the black point is found this way,
  there is no triangle.
- **Whole range** switches between the whole histogram and the part zoomed into, **Log** counts on a
  logarithmic scale, and **Pointer** marks the pixel under the pointer in the image window.
- A line says how many samples lie at or below the black point and how many at or above 1.

A setting that is not used at the moment is switched off. **Background target** and **Shadow clipping**
stay on with a given value too, because the buttons **Strength** and **Black point** use them. The
sections **Colour** and **Fine tuning**, which holds **Shadow clipping**, are folded at first.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. Applying the stretch to the pixels
switches the display stretch of the window off, so that the image is not brightened twice. Undo
switches it on again. After a step that found its settings, the console names them.

## Parameters

<!-- BEGIN GENERATED PARAMETERS arcsinh_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Strength from | `strength_from` | | one of `given`, `background` | `given` | | Given value: Strength is used as it is. Background target: the strength is found from the image, so that the curve takes its median brightness after the black point to Background target; the value found is reported. The median of the result can lie beside the target in a colour image: below it where strong colours are darkened at white, and on either side where the channels are stretched on their own.<br>`given` (Given value): Strength is used as it is.<br>`background` (Background target): The strength whose curve takes the median brightness to Background target. |
| Background target | `background_target` | | real number from 0.01 to 0.5 | `0.15` | | Brightness the background should have after the stretch, from 0 (black) to 1 (white): the median brightness after the black point, leaving out pixels at 0 or below (empty borders). For Strength from Background target and the button Strength below the histogram. 0.15 leaves room for curves. |
| Strength | `strength` | | real number from 0.001 to 100000 | `1` | `strength_from` is `given` | How strongly faint parts are brightened. The faintest values become about 19 times brighter at 100, 130 times at 1000 and 1000 times at 10000, while bright parts are compressed so that white stays white. A linear image straight from stacking typically needs between about 50 and 5000; the darker its background, the more. Small values change little; at the minimum the curve is a straight line and only the black point and the clipping at white change the image. |
| Black point from | `black_point_from` | | one of `given`, `sky` | `given` | | Given value: Black point is used as it is. Sky background: the black point is found from the image, Shadow clipping noise widths below the sky background of the darkest channel; the value found is reported.<br>`given` (Given value): Black point is used as it is.<br>`sky` (Sky background): A few noise widths below the sky background. |
| Shadow clipping | `shadow_clipping` | Fine tuning | real number from 0.5 to 10 sigma | `2.8` sigma | | How many noise widths below the sky background the black point found from the image lies. The noise width is measured on the darker half of the sky's samples, which stars and nebulae hardly change; the lowest channel decides. Smaller values clip more of the dark noise, larger ones leave a greyer background. |
| Black point | `black_point` | | real number from 0 to 0.99 | `0` | `black_point_from` is `given` | Brightness that becomes pure black, subtracted before the stretch. Everything at or below it is clipped to black. Set it just below the darkest part of the sky background, not into it, or faint detail is lost; a black point slightly too low leaves a grey background that the stretch brightens too. 0 keeps all dark values. |
| Keep colour | `keep_colour` | Colour | `true` or `false` | `true` | | On: every channel of a pixel is brightened by the same factor, taken from its brightness, so colours stay as they are and stars keep their colour. Off: every channel is stretched on its own, which turns bright, colourful parts paler and saturated stars white; of the other settings under Colour only Brightness then has an effect, on what Background target measures. Has no effect on images with one channel. |
| Brightness | `brightness` | Colour | one of `mean`, `luminance` | `mean` | | The brightness of a pixel that the curve stretches and that Background target measures. Mean: the mean of the channels. Luminance: the weighted sum 0.2126 red + 0.7152 green + 0.0722 blue of BT.709, which follows the eye; blue stars then become brighter than with the mean. Images with other than three channels always use the mean.<br>`mean` (Mean of the channels): Every channel counts the same.<br>`luminance` (Luminance (BT.709)): Red, green and blue weighted as the eye sees them. |
| Highlights | `highlights` | Colour | one of `keep_colour`, `white` | `keep_colour` | | Keep colour: bright parts keep their colour up to white, and a pixel whose brightest channel would pass white is darkened as a whole. Turn white: as the stretched brightness L approaches 1, the colour fades towards a grey of the same brightness, by the share L to the power Whitening power, so that the cores of bright stars end white instead of in a strong, clipped colour.<br>`keep_colour` (Keep colour): The colour is kept up to white.<br>`white` (Turn white): The brightest parts fade to white. |
| Whitening power | `whitening_power` | Colour | real number from 1 to 20 | `5` | `highlights` is `white` | How close to white the colour starts to fade, with Highlights Turn white: the share of grey is the stretched brightness to this power. At 5 a pixel of brightness 0.5 loses 3 % of its colour, one of 0.9 more than half; larger values keep the colour closer to white. |
| Colour keeping | `colour_keeping` | Colour | real number from 0 to 1 | `1` | | Mixes the colour-keeping result with the stretch of each channel on its own: 1 keeps the colour fully, 0 gives the stretch of each channel, as with Keep colour off. Values in between soften strong colours. |
| Shadow falloff | `shadow_falloff` | Colour | real number from 0 to 3 | `0` | | Weakens Colour keeping in the dark parts: its share is Colour keeping times the stretched brightness to this power, so that the background moves towards the stretch of each channel, which calms its colour noise. 0 keeps the same share everywhere. |

<!-- END GENERATED PARAMETERS arcsinh_stretch -->

Which setting for the colours:

- The defaults keep the colour of every pixel up to white.
- **Turn white** is for bright stars whose cores were cut off by the camera. Their measured colour is no
  longer the colour of the star.
- **Shadow falloff** calms colour noise in the background, at the price of paler colours there. A lower
  **Colour keeping** makes the colours paler in the whole image.

## Method

1. If the settings ask for it, the black point is found in the sky background of the image, and then
   the strength whose curve brings the median brightness to the target. Both are rounded to the
   decimals of their settings, so that the same numbers typed in give the same result.

   Code: `engine/src/processes/arcsinh_stretch.cpp`, functions `sky_black_point`, `median_brightness`,
   `strength_for` and `settings_for`.

2. The black point is subtracted and the rest spread so that white stays white.

   Code: `engine/src/processes/arcsinh_stretch.cpp`, function `normalised`.

3. With **Keep colour** on, the curve is applied to the brightness of each pixel, and all channels are
   multiplied by the factor by which the brightness grew. Then highlights turn white if that is chosen,
   a pixel with a channel beyond white is darkened as a whole, and the result is mixed with the stretch
   of each channel on its own as far as **Colour keeping** and **Shadow falloff** ask for it.

   Code: `engine/src/processes/arcsinh_stretch.cpp`, function `stretch_keeping_colour`.

4. With **Keep colour** off, or in an image of one channel, the curve is applied to every sample.

   Code: `engine/src/processes/arcsinh_stretch.cpp`, function `stretch_channels`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $v$ | a sample |
| $b$ | black point: `black_point`, or the value found in the sky |
| $x$ | the sample after the black point |
| $s$ | strength: `strength`, or the value found for the target |
| $f$ | the curve |
| $t$ | `background_target` |
| $X$ | median brightness of the image after the black point |

### Black point and curve

$$
x = \max\left(0, \frac{v - b}{1 - b}\right)
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, type `Stretch`, function `normalised`.
Source: [S1], equation 1.

$$
f(x) = \frac{\text{asinh}(s x)}{\text{asinh}(s)}
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, type `Stretch`, function `curve`.
Source: [S1], equation 1 and the arcsinh form that follows equation 2.

The source maps the range from a minimum $b$ to a maximum of 1 by $F(v - b) / F(1 - b)$ with
$F(u) = \text{asinh}(u / \beta)$, where $\beta$ sets where the curve bends. Writing
$s = (1 - b) / \beta$ gives the two formulas above.

The curve has $f(0) = 0$ and $f(1) = 1$. Near black it is almost a straight line that multiplies faint
values by $s / \text{asinh}(s)$: about 19 for a strength of 100, 130 for 1000 and 1000 for 10000. For
bright values it grows like a logarithm. For a small $s$ it becomes the straight line $f(x) = x$; at
the smallest strength, 0.001, it differs from it by less than $10^{-7}$.

### The strength for a target

With `strength_from` set to `background`, $s$ is the strength whose curve brings the median brightness
to the target:

$$
\frac{\text{asinh}(s X)}{\text{asinh}(s)} = t
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, functions `strength_for` and `median_brightness`.
Source: [S2] for finding the strength for a target of the background. Not from it: $s$ is the strength
of the curve above, without an offset.

The left side rises with $s$ from $X$ to 1, so there is one solution for $X < t < 1$. $X$ is measured
on the pixels whose brightness is above 0 before the black point is subtracted. The brightness is the
one chosen by `brightness`, also with `keep_colour` off. The strength is rounded to three decimals.

This equation holds for the curve alone. In a colour image, two things can move the median of the result
away from the target:

- Channels stretched on their own, with `keep_colour` off, `colour_keeping` below 1 or `shadow_falloff`
  above 0. The mean of the stretched channels is not the stretched mean.
- Strongly coloured areas over much of the image. Where a channel would pass white, the whole pixel is
  darkened, and the median can end below the target.

If the background does not come out as you want it, set **Strength** by hand.

### The black point from the sky

With `black_point_from` set to `sky`, the black point lies `shadow_clipping` noise widths below the sky.
Of the black points of the channels the lowest is taken, so that no channel loses more of its sky than
`shadow_clipping` asks for, and it is never below 0. A channel whose noise width is 0 has the black
point 0. The formula is in the section
[From the darker half](../methods/sky-background.md#from-the-darker-half) of the page Sky background,
where `shadow_clipping` is called $h$. The result is rounded to seven decimals and is at most 0.99.

The default of 2.8 noise widths is that of [Auto Stretch](auto_stretch.md).

Remove a gradient first. What it adds to the spread of the darker half counts as noise, and the
black point then no longer fits the sky. `tests/arcsinh_stretch_test.cpp` checks on simulated skies
with stars and even noise that the black point found lies within 0.3 noise widths of the true one.

### Colour

The brightness, the common factor, the highlights that turn white, the division by the brightest channel
and the mix are on the page [Colour-preserving stretch](../methods/colour-preserving-stretch.md). They
go back to [S1], equation 2 and the rule after it, and to [S2] for the highlights and the mix. The
parameters are its symbols:

| Parameter | Role on that page |
|---|---|
| `brightness` | the mean of the channels, or the luminance with the weights of BT.709 [S3]; an image with another number of channels than three always takes the mean |
| `highlights` set to `white` | highlights turn white with the weight $h$ |
| `whitening_power` | the power $p$ in this weight |
| `colour_keeping` | $c$ |
| `shadow_falloff` | $d$ |

## Edge cases, NaN and colour

- NaN: stays NaN. With **Keep colour** on, the other channels of the pixel are stretched without it.
- Values outside 0 to 1: samples at or below the black point become 0, if the highlights keep their
  colour. A sample above 1 becomes 1 when the channels are stretched on their own. With **Keep colour**
  on it takes part with its full value, and the pixel is then darkened until its brightest channel is
  1. Minus infinity counts as 0 after the black point, plus infinity and whatever is larger than the
  largest 32-bit float as that number.
- An image kept in data numbers (more than half of the finite samples of a channel above 1) is
  refused with a message. An adjustment layer takes what lies below it as it is.
- The background is already at or above the target: the smallest strength is used. If even the largest
  one does not reach the target, that is used. The console says so in both cases.
- No pixel above 0, or a median brightness at or below the black point, when the strength is to be
  found: the process stops with a message, and the image stays as it was.
- The black point taken from the sky is 0 for an image without a sample above 0, and for one whose
  noise width is 0: a constant image, or one with steps so coarse that more than half of the darker
  half lies on one value.
- Colour, alpha and further channels: with **Keep colour** on, all channels of the image enter the mean
  and are multiplied by the factor.
- Selection and mask: settings are found on the whole image. A selection mixes the stretched sample
  with the old one by its weight. With Layer › Edit Mask the process stretches the mask of the layer.

## GPU

<!-- BEGIN GENERATED GPU arcsinh_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 1.2E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU arcsinh_stretch -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. Arcsinh Stretch has no fast variant, so previews and kept steps on a GPU device both use the
reference path. Settings to be found in the image are always found on the CPU. The CPU computes the
stretch as well, with a warning, if the device has no 64-bit floating point or the image has more than
four channels.

The device repeats the steps of the CPU in 64-bit arithmetic. Only the arcsinh and the powers can differ
in their last digits, so a sample can be rounded to a neighbouring 32-bit float. That is a difference of
at most $2^{-24}$, about 6e-8, and the bound is twice that. The analysis stands at the top of
`engine/src/processes/arcsinh_stretch.comp`, and `tests/arcsinh_stretch_gpu_test.cpp` checks the bound.

## From the command line and Python

- `starbench-cli apply arcsinh_stretch input.xisf output.xisf --strength-from background --black-point-from sky`;
  see [Command line](../cli.md). It prints the settings found. A display function stored in the
  input is left out of the output, because it would brighten the result a second time.
- `starbench.arcsinh_stretch(image, strength=500, black_point=0.001)`; see [Python](../python.md). The
  image is changed in place.

## Sources

- [S1] R. Lupton, M. R. Blanton, G. Fekete, D. W. Hogg, W. O'Mullane, A. Szalay, N. Wherry, "Preparing
  Red-Green-Blue Images from CCD Data", PASP 116:133-137 (2004), arXiv astro-ph/0312483, equations 1 and
  2 and the rule after equation 2. Used for: the curve, the common factor and the division by the
  brightest channel.
- [S2] Riccardo Paterniti, VeraLux HyperMetric Stretch 1.5.2. Used for: the automatic settings, the
  highlights that turn white and the mix. Not from it are: the noise measured on the darker half of
  the samples (see [Sky background](../methods/sky-background.md)); the lowest of the channels'
  black points; the strength as that of the curve of [S1]; and the division by the brightest channel
  after [S1], which stays in force after highlights turn white. The solver, the histogram black
  point that was compared, the convergence to white and the mix follow the method of VeraLux
  HyperMetric Stretch 1.5.2 by Riccardo Paterniti (GPL-3.0-or-later,
  https://gitlab.com/free-astro/siril-scripts), written anew from its description.
- [S3] Recommendation ITU-R BT.709-6, "Parameter values for the HDTV standards for production and
  international programme exchange", 2015, item 3.2. Used for: the weights of the luminance.

## See also

- [Colour-preserving stretch](../methods/colour-preserving-stretch.md), how the colour is kept
- [Sky background](../methods/sky-background.md), how the sky and its noise are measured
- [Generalised Hyperbolic Stretch](generalised_hyperbolic_stretch.md), which can keep the colour too
- [Star Stretch](star_stretch.md), for an image of stars alone
- [Saturation](saturation.md), for more or less colour after the stretch
