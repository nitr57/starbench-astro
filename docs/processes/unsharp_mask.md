<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Unsharp Mask

This page holds text moved from the former documentation and is not rewritten yet.

`unsharp_mask` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS unsharp_mask -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Radius | `radius` | real number from 0.3 to 50 px | `1.5` px | The standard deviation (sigma) of the blur, in pixels: details of about this size and smaller are sharpened. |
| Amount | `amount` | real number from 0.05 to 5 | `0.5` | How much of the difference to the blurred copy is added: 0.5 (the default) is moderate, 1 doubles the fine detail. |
| Threshold | `threshold` | real number from 0 to 0.5 | `0` | Differences smaller than this, in the units of the image (0 to 1), are not sharpened, and larger ones only by what exceeds it. 0 (the default) sharpens everything, noise included. |
| Colour | `colour` | one of `each_channel`, `brightness` | `each_channel` | How a colour image is sharpened. Each channel (the default) sharpens red, green and blue on their own, so that the details keep their colour. Brightness only keeps the ratios of the channels in bright pixels and their differences near black to avoid amplifying colour noise. On a linear image the faint rim of a coloured star therefore keeps the star's colour where it should take that of the sky, wherever the rim lies six or more widths of the sky noise above black and its sharpened brightness stays above black. Mono images and images with other than three channels are always sharpened channel by channel.<br>`each_channel` (Each channel): Sharpens red, green and blue each on its own.<br>`brightness` (Brightness only): Changes red, green and blue by the same factor in bright pixels and by the same amount near black or when the result falls to black or below. |
| Deringing | `deringing` | real number from 0 to 1 | `0` | How much of the dark ring around stars and other small bright objects is prevented: the part of the darkening that the bright object itself causes. 1 prevents it, 0 (the default) lets it go. Dark lanes and the edges of larger structures are sharpened either way, except right beside a bright object. |
| Star protection | `star_protection` | real number from 0 to 1 | `0` | How much stars are kept as they are: bright compact objects that make up most of their pixels' value are left unsharpened, so their cores do not brighten or grow, while fainter detail is sharpened as before. 0 (the default) sharpens stars as well; 1 holds them almost unchanged: their peaks rise by at most a few percent and no pixel turns white, though at large radii a wide star on bright nebula can still gain up to a tenth in flux or lose some of its core. Bright compact nebula detail, such as bright knots and filaments on dark sky, and the cores of galaxies are held like stars. |

<!-- END GENERATED PARAMETERS unsharp_mask -->

## Method

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 1327-1354 -->

  - `unsharp_mask`: adds the softly thresholded difference to a Gaussian blur; each channel on
    its own or, with Brightness only, I1 with the same guard against colour noise near black as
    `wavelet_sharpening`. Brightness only measures the sky noise of the image it treats, and
    for a preview on a reduced copy that of the copy, so its preview scales like Each channel.
    Deringing (Starbench's own rule): the bright, compact part
    s = max(f - o, 0), o the opening (local minimum, then local maximum of `plane_filters.h`,
    square of half width ceil(2 radius)) of f smoothed with the first starlet kernel, is taken
    out, and where the result lies below f the undershoot that s alone would cause,
    max(a (G * s) - (1 + a) s, 0), is given back, times Deringing, up to f. Dark structures
    beyond the blur's reach of bright compact objects have no s and no G * s and keep their
    deepening, those right beside them lose some or all of it. Deringing itself needs no
    measurement and scales with the radius on a reduced copy.
    Sources for the opening and f minus its opening (the white top-hat): R. Fisher, S. Perkins,
    A. Walker and E. Wolfart, "Hypermedia Image Processing Reference" (HIPR2), University of
    Edinburgh (2003), "Morphology - Opening", https://homepages.inf.ed.ac.uk/rbf/HIPR2/open.htm;
    "Top-hat transform", English Wikipedia, https://en.wikipedia.org/wiki/Top-hat_transform. The
    link to the undershoot is Starbench's own. Star protection (Starbench's own rule): the
    bright, compact part sp of an opening of half width max(ceil(2 radius), 8) is weighted by its
    share of the value, W from the largest sp / max(f, sp) within 9 x 9 (0 below 0.3, 1 from
    0.6), and the mask of p = Star protection W sp is taken out, d = (f - G * f) - (p - G * p),
    before the threshold: held stars keep their peak and, within a few percent, their flux (two
    cases of wide stars on bright nebula at radius 20 are documented in the file), faint detail
    keeps its gain, and
    bright compact nebula detail and galaxy cores are held like stars. Three channels share the
    weight of their brightness I1; with it the preview is full (`previewed_full_with`), as its
    two lengths do not scale. On a device every setting gives the CPU's bits: without the rules
    `gaussian_smoothing.comp` as for Gaussian Blur, with Deringing, Star protection or Brightness
    only `unsharp_mask.comp` (below).

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU unsharp_mask -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample, except near values that lie within rounding of a threshold and may be decided the other way; the tests allow this for a fraction of 1E-05 of the samples of their images. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU unsharp_mask -->

## From the command line and Python

## Sources

## See also
