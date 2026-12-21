<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Multiscale Detail

This page holds text moved from the former documentation and is not rewritten yet.

`multiscale_detail` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS multiscale_detail -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Result | `result` | | one of `image`, `details` | `image` | The changed image (the default), or the details: what the settings change, around 0.<br>`image` (Image): The image with its scales changed.<br>`details` (Details): The sum of the changes of all scales, around 0, in every channel. |
| Layers | `layers` | | one of `median_wavelet`, `wavelet` | `median_wavelet` | How the image is split into scales. Median-wavelet keeps stars and bright cores out of the larger scales, so that a boost draws far weaker dark rings around them than Wavelet; Wavelet is faster, but strengthening its small scales draws dark rings around bright stars.<br>`median_wavelet` (Median-wavelet): Medians keep bright stars and cores out of smooth wavelet layers.<br>`wavelet` (Wavelet): Smooth wavelet layers alone: faster, and linear. |
| Colour | `colour` | | one of `each_channel`, `brightness`, `colour` | `each_channel` | How a colour image is treated. Each channel (the default) treats red, green and blue on their own. Brightness keeps their ratios in bright pixels and their differences near black. Colour changes only the colour, for colour noise, and leaves an image of one channel as it is. Images of two or more than three channels are treated channel by channel.<br>`each_channel` (Each channel): Treats red, green and blue each on its own.<br>`brightness` (Brightness): Changes red, green and blue by the same factor in bright pixels and by the same amount near black or when the result falls to black or below.<br>`colour` (Colour): Treats the colour and keeps the brightness of every pixel. |
| Protect stars | `protect_stars` | | `true` or `false` | `false` | Strengthens everything but the stars, which keep their light: without it, strengthening the scales of 1 and 2 pixels makes bright stars brighter. Off by default. |
| 1 px | `scale_1_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 2 px | `scale_2_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 4 px | `scale_4_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 8 px | `scale_8_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 16 px | `scale_16_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 32 px | `scale_32_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 64 px | `scale_64_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 128 px | `scale_128_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 1 px | `scale_1_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 2 px | `scale_2_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 4 px | `scale_4_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 8 px | `scale_8_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 16 px | `scale_16_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 32 px | `scale_32_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 64 px | `scale_64_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 128 px | `scale_128_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 1 px | `scale_1_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 2 px | `scale_2_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 4 px | `scale_4_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 8 px | `scale_8_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 16 px | `scale_16_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 32 px | `scale_32_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 64 px | `scale_64_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 128 px | `scale_128_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |

<!-- END GENERATED PARAMETERS multiscale_detail -->

## Method

<!-- MOVED FROM docs/architecture.md 1221-1326 -->

  - `multiscale_detail`: strengthens, weakens, removes and denoises each scale of 1, 2, 4, ...,
    128 pixels on its own, with an amount, a noise threshold and a noise reduction per scale
    (identifiers and scales in `starbench/multiscale_detail.h`). Each plane (each channel by
    default, the brightness I1, or the colour planes I2 and I3) is taken apart by the
    median-wavelet transform of `multiscale/median_wavelet.h` (the default) or the starlet,
    only up to the largest scale that is set, and the layers are worked on one at a time as the
    transform hands them over, never all held. Its medians, and those of the model of compact
    sources below, are each of one disc, dx^2 + dy^2 <= r^2 + r / 2 (`MedianDiscs::one` of
    `multiscale/median_transform.h`), not the mean of the medians of the discs r^2 and r^2 + r
    that `dark_structure_enhancement` takes: a mean of two medians is no median and, beside a
    bright star whose wing the two discs share differently, overshoots the sky more; with it a
    boost of 1 and 2 pixels dug a ring about twice as deep around the brightest star of the
    study's scenes. The noise of each scale is not measured on the
    scale: `multiscale/neighbour_noise.h` takes the noise of one sample and the width b of a
    Gaussian blur of it from the clipped MAD of the differences of neighbours at lags 1 and 2
    (the ratio fits b on a grid of 0.05 px; samples in areas without noise, a 5 by 5 block of
    one value and the equal samples up to two steps from it, such as a border of zeros or a
    clipped core, take no part there or in `noise_level.h`, and an image without such a block
    gives the bits it gave without the rule; an area that holds no complete block, such as a
    strip narrower than 5 samples, squares of side 4 or an area with an unusable sample in
    every fifth row and column, still takes part, and at a sky on a whole step with less than
    about half a step of noise most differences are 0 and the noise is 0), and the noise of
    layer s is sigma e_s(b), the
    exact factor of the starlet for noise so blurred, so that registered and stacked images with
    correlated noise get the right thresholds at every scale and a nebula is never taken for
    noise. `multiscale/noise_level.h` fits sigma^2 = a + b level (level the plane smoothed to 16
    pixels, 24 quantile bins of at least 2000 samples, the clipped MAD of the finest layer per
    bin, weighted least squares, b >= 0), and the thresholds of the noise reduction and of the
    model below are multiplied by f = sigma(level) / sigma(sky) >= 1: linear data, whose photon
    noise grows with the light, get higher thresholds on a bright nebula; stretched data get f
    near 1. A boost keeps the threshold t_s = threshold_s sigma_s of the sky, so that a nebula's
    detail is boosted as much as one on the sky and the gain needs no larger amount, which would
    deepen the rings and raise the sky noise (on the made-up scenes of the study with f in the
    boost too, the boost of 1 and 2 pixels needed up to twice the ring depth and 4 to 8 % more
    sky noise for the same gain); f is fitted only where the model is needed. With a noise
    reduction (or Protect stars and a boost) `multiscale/compact_sources.h` builds the model S of
    the stars and compact knots: the estimate by iterative filtering with the multiresolution
    support (`multiscale/support_estimate.h`), above the four finest scales of its median
    transform, cut to a window of discs about the local maxima of the starlet layers of 2 and 4
    pixels whose radius follows the ring profile, and smoothed where the source is faint; and
    the core weight kappa = exp(-d^2 / (2 0.7^2)) about the centres. Its detection is reckoned in
    the noise of the layers, its profile floor and blend in sigma, the noise of one sample as
    measured, also for correlated noise, where sigma_0 / e_0 would be only a part of it (about
    0.47 for a blur of width 1). On the colour planes I2 and I3, where a star of another colour
    than its surroundings stands above or below them, S is the model of the plane minus that of
    its negative and kappa the larger of the two core weights, so that Protect stars and the
    noise reduction keep such a star's colour; every other plane takes the sources above their
    surroundings alone. The noise part
    n_s = clamp(w^R_s, -u_s, u_s), u_s = t_s f, is taken from the layers of the rest R = x - S, so
    that the
    reduction r_s = reduction_s n_s (1 - kappa) takes no light from stars and draws no halo, and
    the change of scale s is amount_s (w_s - clamp(w_s, -t_s, t_s)) - r_s for amounts of 0 and
    above and (1 + amount_s)(w_s - r_s) - w_s below: a boost strengthens only what stands out of
    the noise, each part is continuous in its coefficient, and -1 removes the scale. With
    Protect stars a boost acts on the layers of the rest and S keeps its height. `result`
    `details` gives the sum of the changes. Brightness uses the colour rule of
    `wavelet_sharpening` above, testing for zero also on the float plane it took apart.
    No ring limit acts on the boosts. Median-wavelet layers draw far weaker dark rings than
    wavelet layers, within about one sigma of the sky
    noise at a contrast gain of 1.5 on the made-up star fields of the tests, deeper for stronger
    boosts and beside saturated areas, whose flat tops the medians keep in the smoothing (a
    square of 5 x 5 at 1 on black, its layer of 1 pixel boosted by 1, loses 9/32 beside its edge,
    5/16 with the starlet); the description says so. Neutral settings copy the image bit for bit
    and compute nothing; samples that are not finite keep their values and take part in nothing;
    nothing is clipped; the changes are summed as floats, so that a layer, a change or a sum of
    changes beyond the range of a float (samples near the largest float) gives an infinite
    sample, also where the exact result would be finite; the result does not depend on the
    threads. On made-up scenes after the study of the method (the regression tests of
    `tests/multiscale_detail_test.cpp`; the hidden case `[multiscale_detail_values]` prints
    their measures): denoising with thresholds 3, 2, 1, 0.5
    and reductions 1, 0.7, 0.5, 0.3 leaves 0.14 of the sky noise and keeps 97 % of the peak and
    99 % of the flux of faint stars, with halos of bright stars below 1 % of their flux; a boost
    of 1 and 2 pixels at threshold 3 to a contrast gain of 1.5 on the nebula leaves rings of at
    most 0.10 noise widths and raises the sky noise 0.9 %, to a gain of 2 rings of 0.32 and 1.7 %,
    and dark lanes beside stars deepen as without the star;
    the median keeps a bright star's core in those scales, so that its flux within 8 pixels rises
    1.4 to 3 times unless Protect stars keeps it (x1.00); removing 1 and 2 pixels takes most of
    a bright star's flux. With full reduction at threshold 3 on every scale, correlated noise
    keeps 2.3 (median-wavelet) to 3 times the noise power white noise keeps, mostly the noise
    that the model of compact sources holds. The peak memory above the image and the result, per
    pixel of one plane, measured on 6000 x 4000 x 3, is 8 bytes with Wavelet and only boosts and
    33 with a reduction, 25 to 31 bytes with median-wavelet layers up to 16 to 128 pixels and only
    boosts, and 37 to 44 with a reduction (45 up to 16 pixels with Colour, whose two models of
    a colour plane are held together for a while). Median-wavelet layers up to 128 pixels take
    about four times as long as up to 16, and fifteen (up to 16 pixels) to fifty times (up to
    128) as long as the starlet; a reduction, or Protect stars, adds the noise-level fit and the
    model of compact sources, about ten times a starlet boost. Sources: J.-L. Starck, F. Murtagh
    and A. Bijaoui
    (1998, above), chapter 1, and J.-L. Starck, F. Murtagh and J. M. Fadili (2010, above), chapter 6
    (the transforms and changing their layers); J.-L. Starck and F. Murtagh (2006, above), chapters
    2 and 6, and J.-L. Starck, F. Murtagh and A. Bijaoui, "Multiresolution support applied to image
    filtering and restoration", Graphical Models and Image Processing 57 (1995), 420-431 (thresholds
    from the noise, the iterative filtering with the support); J. Rice, Annals of Statistics 12
    (1984), 1215-1230, and P. Hall, J. W. Kay and D. M. Titterington, Biometrika 77 (1990), 521-528
    (noise from differences of neighbours); A. Foi, M. Trimeche, V. Katkovnik and K. Egiazarian,
    IEEE Transactions on Image Processing 17 (2008), 1737-1754 (a noise-level function fitted from
    one image); J.-L. Starck, M. Elad and D. L. Donoho, IEEE Transactions on Image Processing 14
    (2005), 1570-1582 (point-like and extended content apart). The two-lag model with the exact
    factors of blurred noise, the model of compact sources, the core weight, the change of a scale
    with its noise reduction and Protect stars are Starbench's own construction.
    The eye in `MultiscaleEditor` requests `multiscale_detail_preview`, a process outside the
    registry with its own identifier so its result cannot serve as a prepared edit. It uses
    the chosen decomposition and colour mode. A unit boost on just one scale with zero
    threshold and star protection off gives that layer in the Details output. The preview
    maps each signed sample x to 0.5 + 0.5 x / (|x| + k), with zero at 0.5 and k three times
    the mean absolute value of all finite samples across channels. It reuses the layer buffer.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU multiscale_detail -->

The process runs on the CPU only.

<!-- END GENERATED GPU multiscale_detail -->

## From the command line and Python

## Sources

## See also
