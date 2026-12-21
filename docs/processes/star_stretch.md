<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Stretch

This page holds text moved from the former documentation and is not rewritten yet.

`star_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS star_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0 to 8 | `5` | How strongly faint stars are lifted. The curve starts from black 3 to the power of the amount times as steep as the image (at 5, 243 times) and flattens towards white. 0 leaves the image as it is; 4 to 6 suits most images of stars from a linear image. |
| Profile hardness | `profile_hardness` | | real number from 0.5 to 2 | `1` | How sharply stars fall off towards the sky. Above 1 the faint wings become darker and the cores brighter, which gives crisp, compact stars; below 1 the wings become brighter and the stars softer. The outline of a star at half brightness stays where it is, so this does not replace Amount. 1 leaves the curve as it is. |
| Colour keeping | `colour_keeping` | Colour | real number from 0 to 1 | `0` | How much of the stars' colour is kept. 0 stretches every channel on its own, which turns bright stars paler; 1 stretches the brightness and keeps the ratios between the channels until one reaches white. Brighter cores gradually lose saturation while keeping their hue. About 0.5 gives coloured stars with bright cores. Has no effect on images with one channel. |
| Shadow falloff | `shadow_falloff` | Colour | real number from 0 to 3 | `0` | Weakens Colour keeping in the dark parts: its share is Colour keeping times the stretched brightness to this power, which calms colour noise around the stars and in their wings. 0 keeps the same share everywhere. Has no effect while Colour keeping is 0. |

<!-- END GENERATED PARAMETERS star_stretch -->

## Method

<!-- MOVED AND REWORDED FROM docs/architecture.md 525-529; 530-533 segments 1, 3 reworded, 4 reworded; 534-542; 543-550 segments 1, 2, 3 reworded, 5 reworded, 6 reworded -->

  - `star_stretch`: the stretch for an image of stars alone, after Star Stretch of Seti Astro
    Suite Pro (same source, `star_stretch.py` and `applyPixelMath_numba` in
    `legacy/numba_utils.py`; no code taken): g(x) = k x / ((k - 1) x + 1) with k = 3^Amount (0 to
    8, default 5), which is the midtone transfer function with m = 1 / (k + 1) and black and
    white points 0 and 1, so with the defaults of its other settings it is computed by
    `MidtoneTransfer` on the CPU and the GPU. It is pointwise. Every sample below 0 is
    black. A colour boost and green removal are left to Saturation (away from the BT.709 luminance) and SCNR.
    Profile hardness h (0.5 to 2, default 1) raises r = k x / (1 - x), of which the curve is
    r / (1 + r), to the power h: the sample that becomes 1/2 stays, the slope there is h times as
    steep, so a star keeps its outline at half brightness while its wings darken and its core
    brightens (h > 1) or the reverse. Colour keeping c (0 to 1, default 0) mixes the curve on each
    channel with a result that applies it to the mean I of the channels. The latter has the
    share c g(I)^p, with Shadow falloff p (0 to 3, default 0). It scales the channels by
    L / I with L = g(I). If the brightest scaled channel M exceeds 1, each channel's distance
    from L is reduced by the factor (1 - L) / (M - L). This keeps the hue and mean L, so a
    bright star keeps getting brighter towards its centre even where its colour changes as
    individual channels saturate. The mix and its weakening in the dark follow Color
    Grip and Shadow Convergence of VeraLux StarComposer 2.1.2 by Riccardo Paterniti
    (GPL-3.0-or-later, https://gitlab.com/free-astro/siril-scripts; no code taken). A setting that divides r by a fixed
    factor t would repeat Amount (a change of -log3(t)), hence the power. Removal of large
    structures, blur of the chroma and erosion of the stars are not part of the process.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU star_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU star_stretch -->

## From the command line and Python

## Sources

## See also
