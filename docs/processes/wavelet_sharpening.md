<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Wavelet Sharpening

This page holds text moved from the former documentation and is not rewritten yet.

`wavelet_sharpening` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS wavelet_sharpening -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0.05 to 5 | `1` | How strongly details are strengthened: 0.5 is gentle, 1 (the default) doubles the part of the finest details that stands out from the noise, 3 and more is strong. |
| Scales | `scales` | | whole number from 1 to 5 | `3` | How many layers of detail are strengthened, from the finest: 1 sharpens details of 1 to 2 pixels only, each further layer details twice as large. 2 or 3 suit most images; more brings out larger structure. |
| Noise threshold | `noise_threshold` | | real number from 0 to 10 sigma | `3` sigma | Details weaker than this many noise widths are left as they are, so that the noise is not strengthened. Lower values sharpen fainter detail but also make the background grainier. |
| Colour | `colour` | | one of `each_channel`, `brightness` | `each_channel` | How a colour image is sharpened. Each channel (the default) sharpens red, green and blue on their own, so that the details keep their colour. Brightness only keeps the ratios of the channels in bright pixels and their differences near black to avoid amplifying colour noise. On a linear image the faint rim of a coloured star therefore keeps the star's colour where it should take that of the sky, wherever the rim lies six or more widths of the sky noise above black and its sharpened brightness stays above black. Mono images and images with other than three channels are always sharpened channel by channel.<br>`each_channel` (Each channel): Sharpens red, green and blue each on its own.<br>`brightness` (Brightness only): Changes red, green and blue by the same factor in bright pixels and by the same amount near black or when the result falls to black or below. |
| Falloff | `falloff` | Fine tuning | real number from 0.25 to 2 | `1` | Factor by which the strength changes from one layer to the next larger one: below 1 the finest details are strengthened most, above 1 the larger ones. |
| Deringing | `deringing` | Fine tuning | real number from 0 to 1 | `1` | How much of a dark ring around stars and bright edges is prevented: where sharpening would make the image darker than the darkest smoothed background nearby, 1 (the default) stops it there and 0 lets it go. |

<!-- END GENERATED PARAMETERS wavelet_sharpening -->

## Method

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 1107-1123 -->

  - `wavelet_sharpening`: strengthens the part of each detail layer above a noise threshold, with
    a deringing bound that keeps sharpened pixels from falling below the darkest smoothed level
    nearby. Brightness only changes I1 = (R + G + B) / 3. It shares the colour rule of
    `multiscale/opponent_colour.h` with Brightness in `multiscale_detail` and Brightness only in
    `unsharp_mask`. For a change d of I1, multiplying the channels by (I1 + d) / I1 keeps their
    ratios but can amplify colour noise without limit where the sky lies near zero. Up to two
    widths of the sky noise of I1 above zero, each channel gets d added instead, keeping their
    differences. From two to six widths a smooth step q blends the changes, giving channel c
    the value c + d ((1 - q) + q c / I1). Above that the ratio applies. A change to zero or
    below is always added. With zero noise every positive I1 that stays positive takes the ratio.
    `brightness_noise` in `multiscale/neighbour_noise.h` measures the noise once on the CPU
    from the input image, by the same clipped differences at lags 1 and 2 as for the layers
    of `multiscale_detail`, taking up to 32768 pairs per lag across the whole image and leaving
    out the same areas without noise. Where fewer than a quarter of the pairs of a lag remain
    (an image flat almost everywhere), it measures the whole brightness plane by
    `neighbour_noise` instead; an image with enough pairs keeps the bits it gave before. The
    thresholds of the layers keep their own measurements.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU wavelet_sharpening -->

The reference result is computed on the CPU only.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.001 in every finite sample, except near values that lie within rounding of a threshold and may be decided the other way; the tests allow this for a fraction of 0.0001 of the samples of their images. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU wavelet_sharpening -->

## From the command line and Python

## Sources

## See also
