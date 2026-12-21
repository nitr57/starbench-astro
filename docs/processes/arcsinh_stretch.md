<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Arcsinh Stretch

This page holds text moved from the former documentation and is not rewritten yet.

`arcsinh_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS arcsinh_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Strength from | `strength_from` | | one of `given`, `background` | `given` | | Given value: Strength is used as it is. Background target: the strength is found from the image, so that its median brightness after the black point becomes Background target; the value found is reported.<br>`given` (Given value): Strength is used as it is.<br>`background` (Background target): The strength that brings the median brightness to Background target. |
| Background target | `background_target` | | real number from 0.01 to 0.5 | `0.15` | `strength_from` is `background` | Brightness the background should have after the stretch, from 0 (black) to 1 (white): the median brightness after the black point, leaving out pixels at 0 or below (empty borders). For Strength from Background target and the button Strength below the histogram. 0.15 leaves room for curves. |
| Strength | `strength` | | real number from 0.001 to 100000 | `1` | `strength_from` is `given` | How strongly faint parts are brightened. The faintest values become about 19 times brighter at 100, 130 times at 1000 and 1000 times at 10000, while bright parts are compressed so that white stays white. A linear image straight from stacking typically needs between about 50 and 5000; the darker its background, the more. Small values change little; at the minimum the curve is a straight line and only the black point and the clipping at white change the image. |
| Black point from | `black_point_from` | | one of `given`, `sky` | `given` | | Given value: Black point is used as it is. Sky background: the black point is found from the image, Shadow clipping noise widths below the sky background of the darkest channel; the value found is reported.<br>`given` (Given value): Black point is used as it is.<br>`sky` (Sky background): A few noise widths below the sky background. |
| Shadow clipping | `shadow_clipping` | Fine tuning | real number from 0.5 to 10 sigma | `2.8` sigma | | How many noise widths below the sky background the black point found from the image lies. The noise width is measured on the darker half of the sky's samples, which stars and nebulae hardly change; the lowest channel decides. Smaller values clip more of the dark noise, larger ones leave a greyer background. |
| Black point | `black_point` | | real number from 0 to 0.99 | `0` | `black_point_from` is `given` | Brightness that becomes pure black, subtracted before the stretch. Everything at or below it is clipped to black. Set it just below the darkest part of the sky background, not into it, or faint detail is lost; a black point slightly too low leaves a grey background that the stretch brightens too. 0 keeps all dark values. |
| Keep colour | `keep_colour` | Colour | `true` or `false` | `true` | | On: every channel of a pixel is brightened by the same factor, taken from its brightness, so colours stay as they are and stars keep their colour. Off: every channel is stretched on its own, which turns bright, colourful parts paler and saturated stars white; the other settings under Colour then have no effect. Has no effect on images with one channel. |
| Brightness | `brightness` | Colour | one of `mean`, `luminance` | `mean` | | The brightness of a pixel that the curve stretches and that Background target measures. Mean: the mean of the channels. Luminance: the weighted sum 0.2126 red + 0.7152 green + 0.0722 blue of BT.709, which follows the eye; blue stars then become brighter than with the mean. Images with other than three channels always use the mean.<br>`mean` (Mean of the channels): Every channel counts the same.<br>`luminance` (Luminance (BT.709)): Red, green and blue weighted as the eye sees them. |
| Highlights | `highlights` | Colour | one of `keep_colour`, `white` | `keep_colour` | | Keep colour: bright parts keep their colour up to white, and a pixel whose brightest channel would pass white is darkened as a whole. Turn white: as the stretched brightness L approaches 1, the colour fades towards a grey of the same brightness, by the share L to the power Whitening power, so that the cores of bright stars end white instead of in a strong, clipped colour.<br>`keep_colour` (Keep colour): The colour is kept up to white.<br>`white` (Turn white): The brightest parts fade to white. |
| Whitening power | `whitening_power` | Colour | real number from 1 to 20 | `5` | `highlights` is `white` | How close to white the colour starts to fade, with Highlights Turn white: the share of grey is the stretched brightness to this power. At 5 a pixel of brightness 0.5 loses 3 % of its colour, one of 0.9 more than half; larger values keep the colour closer to white. |
| Colour keeping | `colour_keeping` | Colour | real number from 0 to 1 | `1` | | Mixes the colour-keeping result with the stretch of each channel on its own: 1 keeps the colour fully, 0 gives the stretch of each channel, as with Keep colour off. Values in between soften strong colours. |
| Shadow falloff | `shadow_falloff` | Colour | real number from 0 to 3 | `0` | | Weakens Colour keeping in the dark parts: its share is Colour keeping times the stretched brightness to this power, so that the background moves towards the stretch of each channel, which calms its colour noise. 0 keeps the same share everywhere. |

<!-- END GENERATED PARAMETERS arcsinh_stretch -->

## Method

<!-- MOVED FROM docs/architecture.md 349-370 -->

  - `arcsinh_stretch` keeps colour as Lupton et al., PASP 116 (2004) 133, describe: every
    channel of a pixel is multiplied by asinh(s L) / (L asinh(s)) of its brightness L, the mean
    of the channels or the BT.709 luminance (for three channels); a pixel whose largest channel
    would pass 1 is scaled down as a whole. It can find its settings from the image
    (`strength_from`, `black_point_from`): the black point Shadow clipping noise widths below the
    sky, per channel the median m of the samples above 0 less k times 1.4826 (m - q), q the median
    of the samples at or below m (the MAD of the darker half, which stars do not widen), the
    lowest over the channels so that no channel's sky is clipped; and the strength by bisection
    on its logarithm so that the median brightness after the black point becomes the background
    target (default 0.15). Both are rounded to the decimals of their parameters, so that the
    values the stretch editor fills in give the same result; `arcsinh_stretch_settings`
    (`starbench/stretch_curve.h`) finds them without stretching. Highlights can turn white
    (k = L^p of the stretched brightness moves the pixel towards neutral, white at 1), and the
    colour-keeping result can be mixed with the stretch of each channel by g L^f. The solver,
    the histogram black point that was compared, the convergence to white and the mix follow
    the method of VeraLux HyperMetric Stretch 1.5.2 by Riccardo Paterniti (GPL-3.0-or-later,
    https://gitlab.com/free-astro/siril-scripts), written anew from its description. On
    synthetic skies (12 seeds; narrow, quantised and dark sky peaks, nebulae, gradients) the
    statistic of the darker half met the pedestal less k noise widths within 0.4 noise widths
    except under a gradient, while the left flank of the histogram at a fraction of its peak
    (65536 bins, smoothed) missed by up to 7 noise widths for narrow or quantised peaks. The
    defaults are the first version's, bit for bit.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU arcsinh_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 1.2E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU arcsinh_stretch -->

## From the command line and Python

## Sources

## See also
