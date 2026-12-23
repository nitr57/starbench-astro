<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Wavelet Sharpening

`wavelet_sharpening` · Menu: Noise and Detail · Linear data: either · GPU: CPU, fast variant

Wavelet Sharpening makes the fine structure of galaxies, nebulae and dust lanes more distinct, and stars
smaller and crisper. It strengthens only what stands out from the noise, so the background does not
become grainier, and it limits the dark rings that sharpening draws around stars.

## When to use it

- Fine structure looks soft after stacking. Apply the process after the noise reduction, on the linear
  image or after stretching.
- Do not use it on an image you want to measure afterwards. Sharpened stars gain light.
- To choose the amount for each size of detail, or to keep the light of the stars while you strengthen a
  nebula, use [Multiscale Detail](multiscale_detail.md).
- For a last touch on a stretched image with a radius in pixels, use [Unsharp Mask](unsharp_mask.md).
- To deepen dark nebulae and dust lanes only, use
  [Dark Structure Enhancement](dark_structure_enhancement.md).

## In the program

Judge the result at 100 %. Stars that look hard and structure that looks etched are signs of too much
**Amount**.

The section **Fine tuning**, which holds **Falloff** and **Deringing**, is folded at first. The preview
always computes the whole image at full size, because the noise is measured in the finest details of the
whole image. It is measured once for each image, so later changes of the settings show sooner.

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

- **Each channel** or **Brightness only**: keep Each channel where the colour of faint edges matters,
  such as the rim of a coloured star against the sky. Brightness only sharpens the three channels
  together, so bright pixels keep the ratios of their channels.
- **Deringing** also limits how dark a dust lane can become. If lanes hardly change, lower it.

## Method

1. Each channel is a plane of its own. With **Brightness only** the brightness of an image of three
   channels is the one plane treated.

   Code: `engine/src/processes/wavelet_sharpening.cpp`, type `WaveletSharpening`.

2. The plane is split into layers of details of 1 to 2 pixels, 2 to 4, 4 to 8 and so on. The noise of
   the plane is measured, and from it follow the noise and the threshold of every layer.

   Code: `engine/src/processes/wavelet_sharpening.cpp`, function `sharpen_plane`.

3. In each layer the part of a detail beyond the threshold is multiplied and added to the image.

   Code: `engine/src/processes/wavelet_sharpening.cpp`, function `sharpen_plane`.

4. Where the image would become darker than the darkest smoothed level nearby, **Deringing** takes back
   the excess, all of it or a share.

   Code: `engine/src/processes/wavelet_sharpening.cpp`, function `sharpened`.

5. With **Brightness only** the new brightness is put back into the three channels.

   Code: `engine/src/processes/wavelet_sharpening.cpp`, type `WaveletSharpening`.

## Mathematics

The split into layers $w_j$ and smoothed planes $c_j$ is the
[starlet transform](../methods/starlet-transform.md) [S1]. The noise $\sigma$ of the plane comes
[from the multiresolution support](../methods/noise-estimation.md#from-the-multiresolution-support), and
[Detail layer thresholds](../methods/detail-layer-thresholds.md#soft-threshold) describes the part
$A(w_j)$ beyond a threshold.

| Symbol | Meaning |
|---|---|
| $j$, $J$ | number of a layer, counted from 0 for the finest; number of layers, Scales (`scales`) |
| $x$ | a sample of the plane |
| $w_j$, $c_j$ | detail layers and smoothed planes at this sample |
| $\sigma$ | noise of the plane, as a standard deviation |
| $\sigma_j$ | noise of layer $j$: $\sigma$ times the noise factor $e_j$ of the starlet transform |
| $k$ | Noise threshold (`noise_threshold`), in noise widths |
| $t_j$ | threshold of layer $j$ |
| $a$ | Amount (`amount`) |
| $f$ | Falloff (`falloff`) |
| $\delta$ | change of the sample by the layers |
| $s$ | the sharpened sample before the deringing |
| $y$ | floor: the darkest smoothed level nearby |
| $r$ | texture: the finest detail of the sample itself, limited to the noise |
| $b$ | bound below which the deringing acts |
| $D$ | Deringing (`deringing`) |
| $x'$ | the result |

### Strengthening the layers

$$
\delta = \sum_{j=0}^{J-1} a f^j A(w_j), \qquad
A(w_j) = \operatorname{sign}(w_j) \max(\lvert w_j \rvert - t_j, 0), \qquad t_j = k \sigma_j
$$

Code: `engine/src/processes/wavelet_sharpening.cpp`, function `sharpen_plane`.
Source: [S2] for strengthening the coefficients of the layers; the threshold in this form is Starbench's
choice: the noise is not amplified, and the change grows continuously from the threshold on, so that no
edge appears there.

At the default of 3 noise widths almost all noise stays as it is. With $a = 1$ the part of the finest
details beyond the noise is doubled. The bright core of a star lies far above the threshold and grows; the
faint dark ring around it in each layer lies mostly below and does not. So sharpened stars gain light.

### Deringing

The ring of a bright star does stand out from the noise, and becomes darker. The process takes the
darkest level it finds in the lightly smoothed plane around each sample as the floor $y$:

- The start is $c_2$, the plane after two smoothings (about 9 × 9 pixels), or $c_1$ if only one layer is
  strengthened.
- Its smallest value within $2(2^J - 1)$ pixels to each side is taken
  ([erosion](../methods/morphology.md#dilation-and-erosion)). That is how far the strengthened layers
  reach.
- The result is smoothed with the first $J$ kernels of the starlet transform, so that it has no steps.

$$
r = \min(\max(x - c_1, -t_0), t_0), \qquad b = \min(x, y + r)
$$

$$
s = x + \delta, \qquad x' = \begin{cases}
s + D (b - s) & \delta < 0 \text{ and } s < b \cr
s & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/wavelet_sharpening.cpp`, functions `sharpen_plane` and `sharpened`.
Starbench's choice: with $D = 1$ no pixel becomes darker than the darkest smoothed level nearby, give or
take the noise. $r$ lets a pixel at the bound keep its grain, so that the area does not look flat. $c_2$
stands in place of $c_1$ because the minimum of a noisier plane lies further below the background, which
would allow a visible ring.

In a real stacked image the minimum of $c_1$ lay about 2 noise widths below the background, that of $c_2$
1.4, as the comment in the code states. Two consequences:

- The bright side is not limited. The peaks of stars rise, also above 1.
- A dark lane cannot become darker than the darkest smoothed level within reach either. A lower $D$
  allows it.

### Brightness only

Only the brightness $I_1$ is sharpened, as above. [Putting a new brightness
back](../methods/opponent-colour.md#putting-a-new-brightness-back) describes how the three channels follow:
in bright pixels they are multiplied, near black the change is added, and between two and six noise
widths of the sky above black the two are mixed. A change that would bring the brightness to 0 or below is
always added. The noise for these limits is measured
[from neighbouring samples](../methods/noise-estimation.md#brightness-of-a-colour-image), that for the
thresholds as for a channel.

### What it does to stars and sky

`tests/wavelet_sharpening_test.cpp` measures the default settings on a made-up sky of 300 × 240 pixels with
white noise and twelve stars, whose peaks are 20 to 100 noise widths and whose profile has a standard
deviation of 1.6 pixels:

- The light within 8 pixels of a star rises to 1.5 to 1.6 times.
- The width of a star at half maximum, 3.8 pixels before, shrinks by 7 to 14 %.
- The noise of the background, away from the stars, grows by 0.5 %.

A second image of the test holds one star without noise on an even background, sharpened with an Amount of 1
and of 3. With Deringing at 1 no pixel falls below the background, apart from rounding. With Deringing at 0 the
ring is deeper than 2 % of the peak.

## Edge cases, NaN and colour

- NaN and infinite values: stay as they are and do not affect their neighbours. With **Brightness only**
  this holds for the whole pixel if one of its channels has no finite value.
- Values outside 0 to 1: nothing is clipped. Sharpened stars can become brighter than white.
- No noise to measure, or **Noise threshold** at 0: every detail is strengthened. A constant image has no
  details and stays as it is.
- Colour, alpha and further channels: an image of three channels follows **Colour**. Any other image is
  sharpened channel by channel.
- Selection and mask: the noise is measured in the whole image. A selection mixes the sharpened sample
  with the old one by its weight.
- A flux calibration in the header stays, because a unit of the samples still stands for the same light.
  The light of single stars changes all the same.

## GPU

<!-- BEGIN GENERATED GPU wavelet_sharpening -->

The reference result is computed on the CPU only.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.001 in every finite sample, except near values that lie within rounding of a threshold and may be decided the other way; the tests allow this for a fraction of 0.0001 of the samples of their images. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU wavelet_sharpening -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. This process has only the fast variant. Previews use it, also while the CPU is chosen if the
computer has a discrete or integrated graphics card. The command line uses it with
`--device gpu --gpu-accuracy fast`, and Python with a device and `gpu_accuracy="fast"`. Apply,
adjustment layers and the MCP server always compute on the CPU.

Errors in the layers grow with their gains. The bound therefore holds only while the gains $a f^j$ of all
layers add up to at most 20; with stronger settings the CPU computes the variant's result too. The noise
is always measured on the CPU, by the same functions.

The derivation of the bound stands at the top of `engine/src/processes/wavelet_fast.cpp`. On the test
images and on two images of 20 and 26 million pixels the largest difference was 6e-6. With **Brightness
only** a pixel can differ by more where its sharpened brightness is almost 0, because rounding then decides
whether the change is added or multiplied.

## From the command line and Python

- `starbench-cli apply wavelet_sharpening input.xisf output.xisf --amount 0.8 --scales 2`; see
  [Command line](../cli.md).
- `starbench.wavelet_sharpening(image, amount=0.8, scales=2)`; see [Python](../python.md). The image is
  changed in place.

## Sources

- [S1] J. L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer 2006,
  chapter 2. Used for: the starlet transform.
- [S2] Starck, Murtagh and Bijaoui, "Image Processing and Data Analysis: The Multiscale Approach",
  Cambridge University Press 1998, on enhancing wavelet coefficients. Used for: sharpening by
  strengthening the layers.

The noise threshold in this form and the deringing are Starbench's own rules. The sources of the noise
measurement and of the brightness are on the method pages linked above.

## See also

- [Starlet transform](../methods/starlet-transform.md),
  [Detail layer thresholds](../methods/detail-layer-thresholds.md) and
  [Opponent colour](../methods/opponent-colour.md), the mathematics
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), to be used before
- [Multiscale Detail](multiscale_detail.md), with settings for each scale and a protection of stars
- [Unsharp Mask](unsharp_mask.md), the simpler sharpening
