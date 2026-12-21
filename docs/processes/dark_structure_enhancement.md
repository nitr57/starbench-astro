<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dark Structure Enhancement

This page holds text moved from the former documentation and is not rewritten yet.

`dark_structure_enhancement` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS dark_structure_enhancement -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0 to 5 | `1` | How much the dark structure is deepened: the part of each layer that lies below its surroundings beyond the noise is taken off again this many times. 1 (the default) is clear, 0.5 gentle, 3 and more strong. |
| Smallest scale | `smallest_scale` | | whole number from 1 to 256 px | `4` px | The smallest structures that are deepened, in pixels: a scale of s pixels holds dark structures up to about s pixels across. Scales double from 1 (2 with Median-wavelet) to 256; a size between two of them takes a share of the larger. |
| Largest scale | `largest_scale` | | whole number from 1 to 256 px | `64` px | The largest structures that are deepened, in pixels, as for Smallest scale; at least Smallest scale. Each doubling about doubles the time. |
| Noise threshold | `noise_threshold` | | real number from 0 to 10 sigma | `3` sigma | How many noise widths of each layer a dark structure must lie below its surroundings before it is deepened; the noise is measured from the image. Lower values deepen fainter structure but also the grain of the sky. |
| Shadow protection | `shadow_protection` | | real number from 0 to 1 | `0.1` | The lightness at which the darkening is halved; it fades to nothing towards black, so that what is already dark does not go black. 0 lets the darkening act fully down to black, which it still never passes. |
| Layers | `layers` | Fine tuning | one of `median_wavelet`, `median` | `median_wavelet` | How the lightness is split into layers. Median-wavelet also finds lanes on a slope, such as a dust lane on the flank of a galaxy, and darkens the dark side of bright edges; Median finds only what is darker than most of its surroundings and leaves edges and slopes alone. Neither darkens the sky around stars.<br>`median_wavelet` (Median-wavelet): Medians keep bright stars and cores out of smooth wavelet layers.<br>`median` (Median): Layers of medians alone. |
| Result | `result` | Fine tuning | one of `enhanced`, `structure_mask` | `enhanced` | The enhanced image (the default), or the structure mask: what would be darkened, as the share of the lightness taken at each pixel.<br>`enhanced` (Enhanced image): The image with its dark structure deepened.<br>`structure_mask` (Structure mask): In every channel the share of the lightness that is taken, from 0 (black: nothing) towards 1. |

<!-- END GENERATED PARAMETERS dark_structure_enhancement -->

## Method

<!-- MOVED FROM docs/architecture.md 1124-1220 -->

  - `dark_structure_enhancement`: makes dark structures of middle sizes darker on a stretched
    image (dust lanes, dark nebulae, the dark bays and rims of emission nebulae) and brightens
    nothing. The plane is the luminance (BT.709) of a colour image, each channel of other images.
    It is taken apart into detail layers by one of two transforms (Layers). `median_wavelet`
    (the default) merges the starlet and the multiscale median transform: at scale i the median
    residual m = c_i - M(c_i) over the discs of radius 2^(i+1) (`multiscale/median_transform.h`,
    the reach of the smoothing) marks what is brighter or darker than most of its surroundings,
    its significant part (|m| above 3 times its own clipped MAD noise) is kept out of the B3
    smoothing that makes c_(i+1), and a sample with m significantly above 0 takes no darkening
    from that layer; so stars and bright cores are not spread into the layers and dig no
    negative ring, while a lane on a slope and the dark side of a bright edge still show, as in
    the starlet. `median` is the multiscale median transform alone (radius 2^i): a profile that
    falls off from its centre has no negative coefficient there at all, nor do slopes and
    straight edges, so only local minima are deepened. Both transforms, with the marks of the
    bright samples, live in `multiscale/median_wavelet.h` (`for_each_median_layer`, a visitor per
    layer as for the starlet), where other processes can use them. In the band of layers from
    `smallest_scale` to `largest_scale` (pixels, powers of two weighted by their log2 distance,
    so that sizes between them blend), each layer's noise is its clipped MAD
    (`clipped_background`, 3 widths), its negative coefficients beyond `noise_threshold` times
    that noise are shrunk by the non-negative garrote (Breiman 1995; Gao 1998), and the sum D,
    times `amount`, darkens the plane as P' = P (P + b) / (P + b + D) (b `shadow_protection`):
    halved where P = b, nothing at black, never below 0, never above P; a sample above 1 stays
    as it is, and nothing is clipped. Colour follows as the ratio P' / P on all three channels
    (a sample below 0 stays, a pixel with a sample above 1 stays whole).
    `result` `structure_mask` gives 1 - P' / P. Samples that are not finite take no part and
    keep their values. A median luminance below 0.02 gives the caution that the image looks
    linear (the threshold of Annotation): the method is meant for stretched data, where the
    shadow protection leaves the faint parts of a linear image nearly as they are. The reduced
    preview is scaled: the block means of k x k pixels with both scales divided by k, each
    layer's noise measured on the copy as on the image (for white noise it matches the image's
    layer of the same size within 3 % from the copy's third layer on with `median_wavelet`; the
    finest layers differ, and with `median` the copy's layers are 0.6 to 0.9 times as noisy, so it
    deepens lanes up to a fifth more). Layers finer than the copy's finest are left out (they
    cover a pixel or two of the view), a stride that is not a power of two puts the copy's
    layers between those of the image with the band's weights for their sizes, and a
    `smallest_scale` below 4 previews at full size (`previewed_full_with`: layers of one or two
    pixels judge single pixels). Against the block means of the exact result, on made-up lanes,
    dark spots, stars and noise at strides 2 to 8 (hidden case `[dark_structure_preview_study]`):
    with the defaults at most 0.32 levels of 255 in root mean square and 7 at a single pixel of
    the view (up to 24 at the border, where the edge cuts a star, with `median`), lanes and spots
    deepened 0.96 to 1.01 times as much; the structure mask 1 level in root mean square and up to
    37 at single pixels, where it magnifies darkened noise. On 6000 x 4000 x 3 the quick pass at
    a quarter of the size takes about a twentieth of the exact preview's time. No GPU path: a port would need the median transform on the device
    (a sort or radix selection per block, see `dynamic_range_compression`) and the clipped MAD
    per layer; the smoothing and the per-sample steps would be simple kernels. The medians'
    working memory is 16 bytes per pixel or, where that is less, enough for every thread to
    have a block of its own (`median_scratch_bytes`, as for Dynamic Range Compression). On 6000 x 4000 x 3 with 64 threads: scales 4 to 16 in
    1.7 s, 4 to 64 in 3.4 s, 4 to 256 in 12 s, at a peak of 1.1, 1.2 and 1.7 GB with the
    image read and the result (median alone: 1.6, 3.2, 10.9 s).

    The defaults come from a study on made-up scenes of 1024 x 1024 with white noise of 0.01
    (three realisations each; the hidden test case `[dark_structure_study]` of
    `tests/dark_structure_enhancement_test.cpp` prints it): a galaxy disc with a narrow (FWHM 5)
    and a broad (FWHM 14) dust lane on its flanks, an emission nebula with a straight edge and
    three dark bays, a field of 100 stars (FWHM 2 to 7, peaks up to 1, the brightest flat) and a
    flat field of noise. Lanes and bays: the depth added as a share of the depth they had; sky
    by the edge and around stars: the darkening in noise widths (mean; ring max with noise and
    without); star: the share taken from the stars' cores; flat: root mean square, mean and
    largest darkening in noise widths. The baseline is the plain starlet form (the negative part
    of starlet layers 2 to 64 pixels added, no threshold, clipped at 0) and the same with the
    garrote and the shadow protection.

    | method | narrow lane | broad lane | bays | edge sky | ring max | ring max, no noise | star | flat rms | flat mean | flat max |
    |---|---|---|---|---|---|---|---|---|---|---|
    | starlet, plain | 0.45 | 0.52 | 0.47 | 9.1 | 6.7 | 6.1 | 0.017 | 0.21 | 0.14 | 1.4 |
    | starlet, garrote, b 0.1 | 0.25 | 0.29 | 0.20 | 3.5 | 2.9 | 2.8 | 0.006 | 0.004 | 0.0002 | 0.44 |
    | median, amount 1 | 0.20 | 0.03 | 0.23 | 0.003 | 0.40 | 0.0003 | 0 | 0.014 | 0.002 | 0.52 |
    | median-wavelet, amount 1 | 0.23 | 0.14 | 0.21 | 2.7 | 0.54 | 0.019 | 0 | 0.008 | 0.0007 | 0.54 |
    | **median-wavelet, amount 1.5** | **0.33** | **0.20** | **0.27** | **3.6** | **0.79** | **0.029** | **0** | **0.012** | **0.0010** | **0.80** |
    | median-wavelet, amount 2 | 0.43 | 0.26 | 0.32 | 4.2 | 1.0 | 0.038 | 0 | 0.016 | 0.0013 | 1.0 |
    | 1.5, noise threshold 2 | 0.36 | 0.23 | 0.27 | 3.6 | 0.91 | 0.029 | 0 | 0.032 | 0.006 | 0.91 |
    | 1.5, noise threshold 4 | 0.31 | 0.18 | 0.27 | 3.5 | 0.62 | 0.029 | 0 | 0.003 | 0.0001 | 0.64 |
    | 1.5, shadow protection 0 | 0.45 | 0.28 | 0.34 | 5.1 | 1.4 | 0.056 | 0 | 0.021 | 0.0017 | 1.4 |
    | 1.5, shadow protection 0.2 | 0.27 | 0.16 | 0.22 | 2.7 | 0.56 | 0.019 | 0 | 0.009 | 0.0007 | 0.56 |
    | 1.5, scales 2 to 64 | 0.34 | 0.20 | 0.27 | 3.6 | 1.6 | 0.36 | 0.0001 | 0.043 | 0.003 | 2.2 |
    | 1.5, scales 8 to 64 | 0.16 | 0.20 | 0.25 | 3.6 | 0.51 | 0.007 | 0 | 0.006 | 0.0005 | 0.37 |
    | 1.5, scales 4 to 32 | 0.33 | 0.20 | 0.25 | 2.6 | 0.79 | 0.029 | 0 | 0.012 | 0.0010 | 0.80 |
    | 1.5, scales 4 to 128 | 0.33 | 0.20 | 0.27 | 3.9 | 0.79 | 0.029 | 0 | 0.012 | 0.0010 | 0.80 |

    The median-wavelet layers deepen the lanes as far as the starlet with the same garrote and
    protection does (0.33 and 0.20 at amount 1.5 against 0.25 and 0.29 at amount 1) and dig a
    hundredth of its rings around stars (0.029 against 2.8 noise widths without noise); the
    medians alone dig none (0.0003) but miss the broad lane on the galaxy's flank (0.03), which
    is no local minimum. The sky beside the nebula's straight edge is darkened by the
    median-wavelet layers as by the starlet (3.6 noise widths), which gives the rim of the
    nebula contrast; the medians leave it (0.003). Neither touches the cores of stars or of the
    galaxy, and the bright side of the edge loses 0.001 noise widths on average. Measured
    with median-wavelet, amount 1.5 (the default is 1), scales 4 to 64, noise threshold 3, shadow protection 0.1. Scale
    2 lets the noise in (largest darkening of a flat field 2.2 noise widths against 0.8); scales
    above 32 left the lanes and the noise of these scenes as they were and widened only the
    rim of the nebula, and are kept in the default for dark nebulae larger than these lanes.
    Sources: J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The
    Multiscale Approach", Cambridge University Press (1998), chapter 1; J.-L. Starck, F. Murtagh
    and J. M. Fadili, "Sparse Image and Signal Processing", Cambridge University Press (2010),
    chapter 6; J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed.,
    Springer (2006), chapter 2; L. Breiman, Technometrics 37 (1995), 373-384; H.-Y. Gao, Journal
    of Computational and Graphical Statistics 7 (1998), 469-488.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU dark_structure_enhancement -->

The process runs on the CPU only.

<!-- END GENERATED GPU dark_structure_enhancement -->

## From the command line and Python

## Sources

## See also
