<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Wavelet Noise Reduction

`wavelet_noise_reduction` · Menu: Noise and Detail · Linear data: either · GPU: CPU, fast variant

Wavelet Noise Reduction smooths the grain and the larger blotches of noise in the sky background and
in faint areas, and keeps stars and real structure sharp. It measures the noise in the image itself and
reduces, size by size, only what is not stronger than the noise.

## When to use it

- Stretching has made grain or blotches visible in the background. Apply the process to the linear
  image after gradient removal and colour calibration, before stretching. It also works on a stretched
  image, and its settings mean the same there, because it measures the noise anew.
- A colour image shows coloured speckles. The default setting reduces colour noise more strongly than
  the noise of the brightness.
- To set the noise reduction for each size of detail yourself, or if registration and stacking have
  spread the noise over neighbouring pixels, use [Multiscale Detail](multiscale_detail.md). This
  process takes the noise to be independent from pixel to pixel.
- For horizontal or vertical stripes, use [Line Pattern Removal](line_pattern_removal.md).

## In the program

Judge the result stretched and at 100 %:

- Faint stars or fine faint structure fade: lower **Strength** or **Amount**.
- The background looks smeared or blotchy: use fewer **Scales**.
- The result looks plastic: lower **Amount**, so that some fine grain stays.

The section **Fine tuning**, which holds **Falloff**, **Colour strength**, **Shrinkage** and **Protect
bright areas**, is folded at first. The preview always computes the whole image at full size, because
the noise of single pixels decides. The noise is measured once for each image, so later changes of the
settings show sooner.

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
| Protect bright areas | `protection` | Fine tuning | 0, or a real number from 10 to 10000 sigma | `0` sigma | Leaves areas alone that are brighter than the background by more than this many noise widths, such as star cores and the cores of galaxies, and treats areas below half of it fully. 0 (the default) switches the protection off; otherwise it must be at least 10. |

<!-- END GENERATED PARAMETERS wavelet_noise_reduction -->

- **Strength** and **Falloff** act together. With the defaults the thresholds of the first four layers
  are 2.5, 1.5, 0.9 and 0.54 noise widths.
- **Soft** or **Hard**: take Soft for a smooth result. Take Hard where details above the
  threshold, such as the peaks of stars, must keep their full value; the noise that is left can look
  speckled.
- **Protect bright areas** is for smooth bright areas, such as the core of a galaxy, whose finest
  structure lies within the noise. Stars do not need it, because step 3 below spares them. A value
  above 0 and below 10 is refused, since it would protect the noise itself.

## Method

1. A colour image of three channels is split into its brightness and two colour planes, if **Colour** is
   set to **Brightness and colour**. Otherwise each channel is a plane of its own.

   Code: `engine/src/processes/wavelet_noise_reduction.cpp`, type `WaveletNoiseReduction`.

2. Each plane is split into layers of details of 1 to 2 pixels, 2 to 4, 4 to 8 and so on. The noise of
   the plane is measured, and from it follow the noise and the threshold of every layer.

   Code: `engine/src/processes/wavelet_noise_reduction.cpp`, function `reduce_plane`.

3. In each layer the places with clearly significant details are marked, together with their
   surroundings. There nothing is removed, so stars and edges keep their shape and their light.

   Code: `engine/src/processes/wavelet_noise_reduction.cpp`, function `reduce_plane`.

4. Elsewhere the part of each detail that lies within the threshold counts as noise, and the share
   **Amount** of it is removed. With **Protect bright areas** less or nothing is removed where the image
   is much brighter than the background.

   Code: `engine/src/processes/wavelet_noise_reduction.cpp`, functions `removed_part` and
   `reduce_plane`.

5. What was removed in all layers is subtracted from the image. The image is not rebuilt from its
   layers, so it changes only by what was removed.

   Code: `engine/src/processes/wavelet_noise_reduction.cpp`, type `WaveletNoiseReduction`.

## Mathematics

The split into layers $w_j$ and smoothed planes $c_j$ is the
[starlet transform](../methods/starlet-transform.md) [S1], and the noise $\sigma$ of a plane comes
[from the multiresolution support](../methods/noise-estimation.md#from-the-multiresolution-support) [S2].
The planes of a colour image are those of [Opponent colour](../methods/opponent-colour.md#the-transform).
The thresholds, and what counts as noise with **Soft** and **Hard**, stand on the page
[Detail layer thresholds](../methods/detail-layer-thresholds.md).

| Symbol | Meaning |
|---|---|
| $j$, $J$ | number of a layer, counted from 0 for the finest; number of layers, Scales (`scales`) |
| $x$, $x'$ | a sample of the plane before and after |
| $w_j$ | detail layer $j$ at this sample |
| $c_1$ | the plane after the first smoothing |
| $\sigma$ | noise of the plane, as a standard deviation |
| $\sigma_j$ | noise of layer $j$: $\sigma$ times the noise factor $e_j$ of the starlet transform |
| $k$ | Strength (`strength`) |
| $f$ | Falloff (`falloff`) |
| $q$ | Colour strength (`colour_strength`) in the two colour planes, 1 in every other plane |
| $t_j$ | threshold of layer $j$ |
| $B(w_j)$ | the part of $w_j$ that counts as noise, chosen by Shrinkage (`shrinkage`) |
| $a_q$ | share of the noise that is removed, from Amount (`amount`) and $q$ |
| $n_j$ | nearness to a significant detail, from 0 to 1 |
| $m$ | brightness of the background: the median of the plane |
| $p$ | Protect bright areas (`protection`), in noise widths |
| $u$ | place of the sample in the transition of the protection, from 0 to 1 |
| $g$ | share that the protection lets through, from 0 to 1; 1 without protection |

### The threshold

$$
t_j = q \thinspace k f^j \sigma_j
$$

Code: `engine/src/processes/wavelet_noise_reduction.cpp`, function `reduce_plane`.
Source: [S1] for the noise of each layer; the factors $k$, $f$ and $q$ are Starbench's choice: large
structures stand out from the noise more easily, and colour noise can be reduced more strongly without
blurring detail.

### What is spared

The transform turns a star into a bright core with a dark ring around it. The ring of a faint star lies
within the noise. A threshold alone would remove the ring and keep the core, and a halo of light would
appear around the star. The process therefore marks a detail as significant where

$$
\lvert w_j \rvert > \max(t_j, \thinspace 4 \sigma_j)
$$

Code: `engine/src/processes/wavelet_noise_reduction.cpp`, function `reduce_plane`.
Source: [S4] for marking coefficients above a multiple of the noise; the limit of at least 4 noise widths
is Starbench's choice: white noise exceeds it in only 6 of 100000 coefficients.

Every mark grows to a square that reaches $4 \cdot 2^j$ pixels to each side
([dilation](../methods/morphology.md#dilation-and-erosion)), a little beyond the ring. The marked area
is 1 and the rest 0. This picture is smoothed with the kernel of layer $j$ and gives $n_j$, which falls
gradually from 1 to 0 at the rim of the marks.

### What is removed

$$
x' = x - \sum_{j=0}^{J-1} a_q \thinspace B(w_j) \thinspace (1 - n_j) \thinspace g
$$

Code: `engine/src/processes/wavelet_noise_reduction.cpp`, functions `removed_part` and `reduce_plane`,
type `WaveletNoiseReduction`.
Source: [S3] for $B$ with Soft; the source for Hard stands under the
[Sources of Detail layer thresholds](../methods/detail-layer-thresholds.md#sources); the factors $a_q$,
$1 - n_j$ and $g$ are Starbench's
choice: they leave some grain, keep the light of stars, and spare bright areas.

How $a_q$ follows from Amount and Colour strength is written under [How much of the noise is
removed](../methods/detail-layer-thresholds.md#how-much-of-the-noise-is-removed). With the defaults the
colour planes lose 0.8 of their noise instead of 0.7, with thresholds 1.5 times as high.

### Protection of bright areas

$$
u = \min\left(\max\left(\frac{2 (c_1 - m)}{p \sigma} - 1, \thinspace 0\right), 1\right), \qquad
g = 1 - (3u^2 - 2u^3)
$$

Code: `engine/src/processes/wavelet_noise_reduction.cpp`, functions `reduce_plane` and `smooth_step`.
Starbench's choice: the finest structure of a smooth bright area, such as the core of a galaxy, lies
within the noise and would be smoothed; a $p$ below 10 would protect the noise itself.

Up to half of $p$ noise widths above the background everything is treated, from $p$ on nothing, and
in between the removal fades out. The brightness is that of the smoothed plane $c_1$, not of the
sample. With **Brightness and colour** the brightness plane decides $g$ for all three planes. If
that plane has no noise, $g$ is 0 above the background and 1 elsewhere.

### What it does to stars and sky

`tests/wavelet_noise_reduction_test.cpp` measures the default settings on a made-up sky of 300 × 240
pixels with white noise and twelve stars, whose peaks are 20 to 100 noise widths and whose profile has a
standard deviation of 1.6 pixels:

- At least 15 pixels from every star the noise falls to about 0.34 of its width, and to 0.31 to 0.36 from
  one noise pattern to the next.
- The light within 8 pixels of a star rises by at most 1.6 %, for the faintest stars, and by 0.2 % for the
  brightest, over six noise patterns.
- The brightest pixel of a star keeps its height.

The comment at the top of `engine/src/processes/wavelet_noise_reduction.cpp` gives further results of tests:

- The noise at 6 to 12 pixels from a star falls only to 0.57 of its width. This is the price for the shape
  of the star.
- With the thresholds alone the light within 8 pixels would rise by about 8 %, for stars of 20 to 60 noise
  widths.
- The square of $4 \cdot 2^j$ pixels is a compromise. With 3 in place of 4 the halo of a star holds 3.5 %
  of its light; with 5 the noise beside stars falls only to 0.66.

## Edge cases, NaN and colour

- NaN and infinite values: stay as they are and do not affect their neighbours. With **Brightness and
  colour** this holds for the whole pixel if one of its channels has no finite value.
- Values outside 0 to 1: nothing is clipped.
- No noise to measure: the image stays unchanged. This happens in a constant image, and where
  unbroken black covers more than half of the frame.
- Brighter areas of a linear image have more noise than the sky. The process measures one noise for the
  whole plane, so they keep a little more of it.
- Colour, alpha and further channels: an image of three channels follows **Colour**. Any other image is
  treated channel by channel, and **Colour strength** has no effect on it.
- Selection and mask: the noise is measured in the whole image. A selection mixes the result with the
  old sample by its weight.
- A flux calibration in the header stays, because the process does not change what a unit of the samples
  stands for.

## GPU

<!-- BEGIN GENERATED GPU wavelet_noise_reduction -->

The reference result is computed on the CPU only.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0003 in every finite sample, except near values that lie within rounding of a threshold and may be decided the other way; the tests allow this for a fraction of 0.001 of the samples of their images. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU wavelet_noise_reduction -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. This process has only the fast variant. Previews use it, also while the CPU is chosen if the
computer has a discrete or integrated graphics card. The command line uses it with
`--device gpu --gpu-accuracy fast`, and Python with a device and `gpu_accuracy="fast"`. Apply,
adjustment layers and the MCP server always compute on the CPU.

The variant covers every setting. The noise is measured on the CPU by the same function, so both use the
same thresholds. If the tiles of the device cannot hold the reach of the layers, the variant fails, and
the program computes the preview on the CPU.

The bound adds up the rounding errors of all steps at the most unfavourable settings; the derivation
stands at the top of `engine/src/processes/wavelet_fast.cpp`. On the test images and on two images of 20
and 26 million pixels the largest difference was 9e-5. A sample can differ by more where a detail lies so
close to the limit of a significant detail that rounding decides on which side it falls. This changes the
samples up to $6 \cdot 2^j$ pixels around the detail as well. With Hard the same holds for the threshold, for
the sample itself.

## From the command line and Python

- `starbench-cli apply wavelet_noise_reduction input.xisf output.xisf --strength 2 --amount 0.8`; see
  [Command line](../cli.md).
- `starbench.wavelet_noise_reduction(image, strength=2, amount=0.8)`; see [Python](../python.md). The
  image is changed in place.

## Sources

- [S1] J. L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer 2006,
  chapter 2. Used for: the starlet transform and its noise factors.
- [S2] J.-L. Starck and F. Murtagh, PASP 110 (1998) 193-199; in full under the
  [Sources of Noise estimation](../methods/noise-estimation.md#sources). Used for: the noise of a plane.
- [S3] D. L. Donoho, "De-noising by soft-thresholding", IEEE Transactions on Information Theory 41
  (1995), 613-627. Used for: the soft threshold.
- [S4] J.-L. Starck, F. Murtagh and A. Bijaoui, "Multiresolution support applied to image filtering and
  restoration", Graphical Models and Image Processing 57 (1995), 420-431. Used for: marking the
  significant coefficients.

Sparing the surroundings of significant details, the protection of bright areas, and lowering Amount
for a Colour strength below 1 are Starbench's own rules.

## See also

- [Detail layer thresholds](../methods/detail-layer-thresholds.md),
  [Starlet transform](../methods/starlet-transform.md) and
  [Noise estimation](../methods/noise-estimation.md), the mathematics
- [Multiscale Detail](multiscale_detail.md), which reduces the noise of each scale on its own
- [Wavelet Sharpening](wavelet_sharpening.md), after the noise reduction
- [Noise Reduction (DeepSNR)](deepsnr_noise_reduction.md) and
  [Denoising (GraXpert)](graxpert_denoising.md)
