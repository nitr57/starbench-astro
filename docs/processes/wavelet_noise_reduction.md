<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Wavelet Noise Reduction

This page holds text moved from the former documentation and is not rewritten yet.

`wavelet_noise_reduction` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS wavelet_noise_reduction -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Strength | `strength` | | real number from 0.5 to 10 sigma | `2.5` sigma | Threshold for the finest details, in noise widths: details weaker than this are taken for noise. 1.5 removes little, 2.5 (the default) most of the grain, 4 and more also weak real detail such as the faintest stars. |
| Scales | `scales` | | whole number from 1 to 6 | `4` | How many layers of detail are treated, from the finest: 1 treats details of 1 to 2 pixels only, each further layer details twice as large. 4 (the default) reaches details of about 16 pixels, which covers the blotches of a typical stacked image. |
| Amount | `amount` | | real number from 0.05 to 1 | `0.7` | How much of the noise found is removed. 1 removes all of it, which can look plastic. Less, such as 0.7 (the default), leaves some fine grain for a natural look. Colour strength adjusts this amount for colour noise. |
| Colour | `colour` | | one of `brightness_and_colour`, `each_channel` | `brightness_and_colour` | How a colour image is treated. Brightness and colour (the default) reduces the noise of the brightness and of the colour separately, by default more strongly for colour. Each channel treats red, green and blue alike. Mono images and images with other than three channels are always treated channel by channel.<br>`brightness_and_colour` (Brightness and colour): Treats brightness and colour separately. Colour strength sets how strongly colour noise is reduced.<br>`each_channel` (Each channel): Treats red, green and blue alike, each on its own. |
| Falloff | `falloff` | Fine tuning | real number from 0.3 to 1 | `0.6` | Factor by which the threshold changes from one layer to the next larger one. Below 1, larger details are kept more readily, which protects faint extended structure; 1 treats all layers alike. The default 0.6 leaves the thresholds of the larger layers below the noise width, so that they smooth the blotches a little without eating faint nebulosity. |
| Colour strength | `colour_strength` | Fine tuning | real number from 0.5 to 4 | `1.5` | With Brightness and colour, this factor multiplies the thresholds for colour noise. Below 1 it also multiplies Amount for colour. Above 1 it divides the share of colour noise left over. |
| Shrinkage | `shrinkage` | Fine tuning | one of `soft`, `hard` | `soft` | How details at the threshold are treated. Soft (the default) gives smooth results; Hard keeps strong details at their full value, so stars keep their peaks exactly, but the remaining noise can look speckled.<br>`soft` (Soft): Reduces every detail by up to the threshold: smooth transitions.<br>`hard` (Hard): Removes details below the threshold and keeps the others unchanged. |
| Protect bright areas | `protection` | Fine tuning | real number from 0 to 10000 sigma | `0` sigma | Leaves areas alone that are brighter than the background by more than this many noise widths, such as star cores and the cores of galaxies, and treats areas below half of it fully. 0 (the default) switches the protection off; otherwise it must be at least 10. |

<!-- END GENERATED PARAMETERS wavelet_noise_reduction -->

## Method

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 1100-1106 -->

  - `wavelet_noise_reduction`: shrinks the small coefficients of the starlet decomposition (soft
    or hard thresholding) with thresholds in units of the noise, which it estimates from the
    multiresolution support ("Statistics", the noise estimate) and the propagation factors of the
    transform. Significant coefficients
    and their surroundings are kept, so that stars keep their rings and flux; bright areas can
    be protected. Colour images are treated as brightness and two colour planes (Ohta's I1 I2 I3)
    or channel by channel.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU wavelet_noise_reduction -->

The reference result is computed on the CPU only.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0003 in every finite sample, except near values that lie within rounding of a threshold and may be decided the other way; the tests allow this for a fraction of 0.001 of the samples of their images. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU wavelet_noise_reduction -->

## From the command line and Python

## Sources

## See also
