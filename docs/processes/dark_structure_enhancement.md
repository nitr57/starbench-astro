<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dark Structure Enhancement

`dark_structure_enhancement` · Menu: Noise and Detail · Linear data: no · GPU: bit-equal

Dark Structure Enhancement makes dark structures of a chosen size darker: the dust lanes of a
galaxy, dark nebulae, the dark bays at the edge of an emission nebula. It brightens nothing, and the
sky around stars stays nearly as it is.

## When to use it

- Dust lanes or dark nebulae look flat in a stretched image.
- Use it after the stretch and after noise reduction. On a linear image it leaves the faint parts
  nearly as they are and gives a warning.
- To strengthen bright details as well, there are [Multiscale Detail](multiscale_detail.md) or
  [Wavelet Sharpening](wavelet_sharpening.md).

## In the program

The window has no editor of its own; every setting is a row of the form. **Layers** and **Result**
are in the section Fine tuning. To judge the settings, set **Result** to Structure mask: it shows
what would be darkened, and how much.

When the view is zoomed out, a quick preview on a reduced copy may appear first, with both scales
divided to match. The exact one follows. In the study in
`tests/dark_structure_enhancement_test.cpp`, on made-up scenes at a half to an eighth of the size
and with the default settings, the two differed by at most 0.32 of 255 brightness levels in root
mean square and by 7 at a single pixel of the view. In all, the preview deepened lanes and spots 0.96
to 1.01 times as much. With **Layers** set to Median it was up to 24 levels at a single pixel
where the border of the image cuts a star. The structure mask differed by 1 level in root mean
square and by up to 37 at single pixels, because it shows darkened noise more strongly. With
**Smallest scale** below 4 pixels only the exact preview is shown.

The quick preview measures the noise of each layer on the copy. For white noise and Median-wavelet it
agrees with the noise of the layer of the same size in the image within 3 % from the third layer of the
copy on; the two finer ones are noisier. With Median the layers of the copy but the finest are 0.6 to 0.9
times as noisy, so that the preview deepens lanes up to a fifth more
(`engine/src/processes/dark_structure_enhancement.cpp`).

The process can also be an adjustment layer.

## Parameters

<!-- BEGIN GENERATED PARAMETERS dark_structure_enhancement -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0 to 5 | `1` | How much the dark structure is deepened: the part of each layer that lies below its surroundings beyond the noise is taken off again this many times. 1 (the default) is clear, 0.5 gentle, 3 and more strong. |
| Smallest scale | `smallest_scale` | | whole number from 1 to 256 px | `4` px | The smallest structures that are deepened, in pixels: a scale of s pixels holds dark structures up to about s pixels across. Scales double from 1 (2 with Median-wavelet) to 256; at a size between two of them the smaller one counts in part and the larger one in full. |
| Largest scale | `largest_scale` | | whole number from 1 to 256 px | `64` px | The largest structures that are deepened, in pixels; at least Smallest scale. At a size between two scales the larger one counts in part and the smaller one in full. With Median-wavelet 1 changes nothing, since its scales start at 2. Each doubling about doubles the time. |
| Noise threshold | `noise_threshold` | | real number from 0 to 10 sigma | `3` sigma | How many noise widths of each layer a dark structure must lie below its surroundings before it is deepened; the noise is measured from the image. Lower values deepen fainter structure but also the grain of the sky. |
| Shadow protection | `shadow_protection` | | real number from 0 to 1 | `0.1` | The lightness at which the darkening is halved; it fades to nothing towards black, so that what is already dark does not go black. 0 lets the darkening act fully down to black, which it still never passes. |
| Layers | `layers` | Fine tuning | one of `median_wavelet`, `median` | `median_wavelet` | How the lightness is split into layers. Median-wavelet also finds lanes on a slope, such as a dust lane on the flank of a galaxy, and darkens the dark side of bright edges; Median finds only what is darker than most of its surroundings and leaves edges and slopes alone. Neither darkens the sky around stars.<br>`median_wavelet` (Median-wavelet): Medians keep bright stars and cores out of smooth wavelet layers.<br>`median` (Median): Layers of medians alone. |
| Result | `result` | Fine tuning | one of `enhanced`, `structure_mask` | `enhanced` | The enhanced image (the default), or the structure mask: what would be darkened, as the share of the lightness taken at each pixel.<br>`enhanced` (Enhanced image): The image with its dark structure deepened.<br>`structure_mask` (Structure mask): In every channel the share of the lightness that is taken, from 0 (black: nothing) towards 1. |

<!-- END GENERATED PARAMETERS dark_structure_enhancement -->

### Which layers when

- **Median-wavelet** also finds a lane on a slope, such as a dust lane on the flank of a galaxy. It
  darkens the dark side of a bright edge as well, which gives the rim of a nebula more contrast.
- **Median** finds only what is darker than most of its surroundings. Take it if edges and slopes
  must stay as they are.

## Method

1. A colour image gives its luminance. In an image of one, two or more than three channels, each
   channel is treated on its own.

   Code: `engine/src/processes/dark_structure_enhancement.cpp`, function `compute`.

2. This plane is split into layers of details of different sizes. Medians keep stars and bright
   cores out of the layers, so that next to no dark ring forms around them.

   Code: `engine/src/multiscale/median_wavelet.cpp`, function `for_each_median_layer`.

3. In the layers from **Smallest scale** to **Largest scale**, only what lies below its surroundings
   by more than the noise is kept. The noise of each layer is measured in the layer.

   Code: `engine/src/processes/dark_structure_enhancement.cpp`, function `darkening_of_plane`.

4. The sum of these parts, times **Amount**, darkens the plane, less and less towards black.

   Code: `engine/src/processes/dark_structure_enhancement.cpp`, function `ratio_of`.

5. Red, green and blue of a pixel are multiplied by the same factor, so its colour stays.

   Code: `engine/src/processes/dark_structure_enhancement.cpp`, function `compute`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $P$, $P'$ | a sample of the plane before and after: the luminance of a colour image, or a channel |
| $V$, $V'$ | a sample of red, green or blue before and after |
| $i$ | number of a layer, counted from 0 for the finest |
| $w_i$ | detail layer $i$, below 0 where the plane is darker than its surroundings |
| $s_i$ | scale of layer $i$ in pixels |
| $s_{\min}$, $s_{\max}$ | the parameters `smallest_scale` and `largest_scale` |
| $a_i$ | weight of layer $i$, from 0 to 1 |
| $n_i$ | noise of layer $i$ |
| $k$ | the parameter `noise_threshold` |
| $t_i$ | threshold of layer $i$ |
| $g_i$ | what is left of $w_i$ beyond the threshold, never above 0 |
| $q$ | the parameter `amount` |
| $D$ | darkening |
| $b$ | the parameter `shadow_protection` |

### The layers

The parameter `layers` chooses between the [median
transform](../methods/multiscale-median.md#the-median-transform) and the [median-wavelet
transform](../methods/multiscale-median.md#the-median-wavelet-transform); both are described there
[S1] [S2]. With the second one, a pixel that is clearly brighter than most of its surroundings at
some size, by more than 3 noise widths, takes no darkening from the layer of that size. On a made-up
field of stars without noise this rule took the deepest ring around a star from 0.42 to 0.019 of a
noise width of 0.01.

The luminance is described in [Colour spaces](../methods/colour-spaces.md#luminance).

### Which layers take part

$$
s_i = \begin{cases}
2^{i+1} & \text{Median-wavelet} \cr
2^i & \text{Median}
\end{cases}
$$

$$
a_i = \left[\log_2 s_i - \log_2 s_{\min} + 1\right]_0^1 \cdot \left[\log_2 s_{\max} - \log_2 s_i + 1\right]_0^1
$$

Code: `engine/src/processes/dark_structure_enhancement.cpp`, functions `layer_scale` and
`layer_weight`.
Starbench's choice: with a share for a size between two powers of two, the result changes smoothly
with the sizes.

$[\cdot]_0^1$ limits a value to 0 to 1. If both limits are powers of two, the layers from one to the
other count in full and all others not at all. A `smallest_scale` between two powers of two gives
the next smaller layer a share as well: with 6, the layer of scale 4 counts 0.42 and that of 8 in
full. A `largest_scale` between two of them gives the next larger layer a share. The scales end at
256 pixels.

### The darkening

$$
D = -q \sum_i a_i \thinspace g_i, \qquad t_i = k \thinspace n_i
$$

Code: `engine/src/processes/dark_structure_enhancement.cpp`, function `darkening_of_plane`.
Source: [S3] for thresholds from the noise of each layer; adding up only the dark side is a general
idea of image processing.

$g_i$ is $w_i$ shrunk by the [garrote](../methods/detail-layer-thresholds.md#garrote) with the
threshold $t_i$; there it is called $A(w)$ [S4] [S5]. The effect sets in without a step at the
threshold, and a strong lane keeps nearly its full depth. $n_i$ is 1.4826 times the median absolute
deviation of the layer, [clipped](../methods/robust-statistics.md#clipped-median-and-noise) at three
noise widths. It therefore also holds for noise that neighbouring pixels share.

$$
P' = P \thinspace \frac{P + b}{P + b + D}, \qquad 0 < P \le 1
$$

Code: `engine/src/processes/dark_structure_enhancement.cpp`, function `ratio_of`.
Starbench's choice: the darkening fades towards black, and $P'$ always lies between 0 and $P$.

For a small $D$ this is about $P - D \thinspace P / (P + b)$: at $P = b$ half of the darkening acts,
far above it nearly all, and at black nothing. With $b = 0$ it is $P^2 / (P + D)$.

### Colour and the mask

$$
V' = V \thinspace \frac{P'}{P}
$$

Code: `engine/src/processes/dark_structure_enhancement.cpp`, function `compute`.
Starbench's choice: one factor for all three channels keeps the colour of the pixel.

With `result` set to `structure_mask`, every channel gets $1 - P'/P$, the share of the lightness
that is taken.

## Edge cases, NaN and colour

- NaN and infinite samples keep their value and take no part in the medians, the smoothing or the
  noise. In a colour image this holds for the whole pixel if one of its channels has such a sample.
  The structure mask is 0 there.
- Values outside 0 to 1: nothing is clipped. A sample below 0 stays as it is, since a factor below 1
  would raise it. So does a whole pixel whose $P$ is not above 0. A sample above 1 stays as it is;
  in a colour image the whole pixel stays then, so that its colour is kept.
- An image kept in data numbers (more than half of the finite samples of a channel above 1) is
  refused with a message. An adjustment layer takes what lies below it as it is.
- An image that looks linear gives a warning: the median of its luminance, or of its first channel
  if it has no three channels, is below 0.02. The result is computed all the same.
- Alpha and further channels: an image of two or more than three channels is treated channel by
  channel, so an alpha channel is darkened like any other.
- Selection and mask: the layers and their noise are taken from the whole image. A selection mixes
  the result with the old image by its weight.
- **Smallest scale** above **Largest scale** is refused with a message.
- **Largest scale** at 1 with Median-wavelet changes nothing, because the finest scale of these
  layers is 2.
- A level area stays as it is, and lanes are darkened at the border of the image as in the middle.
- Large stars: with Median-wavelet, the medians leave a part of a star that is larger than their
  disc, and the sky beside it can then still darken a little. With Median it does not.

### Accuracy

`tests/dark_structure_enhancement_test.cpp` checks on made-up images, with the default settings
apart from **Layers** in the first case:

- Around a star of 4 pixels width on a sky of 0.1, no pixel is darkened by more than 0.00005 with
  Median-wavelet and by more than 0.000001 with Median. A lane of the same width gets more than half
  of its depth on top.
- In a flat field of pure noise, the root mean square of the darkening stays below 2 % of the noise
  and its mean below 0.2 %.

The result does not depend on the number of threads.

## GPU

<!-- BEGIN GENERATED GPU dark_structure_enhancement -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU dark_structure_enhancement -->

A device computes the medians of radius 8, 16, 32 and 64, which take most of the time. The other
medians, the noise of the layers, the smoothing and the darkening stay on the CPU. The
[Multiscale median](../methods/multiscale-median.md#accuracy) page says why it is these four, and
[GPU exactness](../methods/gpu-exactness.md) when the program takes which device.

The whole process runs on the CPU if **Amount** is 0 or if **Largest scale** is so small that no
median reaches radius 8. It also does so on a device that cannot compute the medians, and then says
why. The device needs fast 64-bit floating point and 16 bytes of its memory for each pixel and up to
64 MiB more; with less memory it takes the image in strips.

`tests/median_gpu_test.cpp` compares the bits of the result with those of the CPU.

## From the command line and Python

- `starbench-cli apply dark_structure_enhancement input.xisf output.xisf --amount 1.5`; see [Command
  line](../cli.md).
- `starbench.dark_structure_enhancement(image, amount=1.5)`; see [Python](../python.md). The image
  is changed in place.

## Sources

- [S1] J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The Multiscale
  Approach", Cambridge University Press (1998), chapter 1. Used for: the median transform.
- [S2] J.-L. Starck, F. Murtagh and J. M. Fadili, "Sparse Image and Signal Processing", Cambridge
  University Press (2010), chapter 6. Used for: layers built on medians, and the median-wavelet
  transform.
- [S3] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
  (2006), chapter 2. Used for: the starlet transform and thresholds from the noise of each layer.
- [S4] L. Breiman, "Better subset regression using the nonnegative garrote", Technometrics 37
  (1995), 373-384. Used for: the garrote.
- [S5] H.-Y. Gao, "Wavelet shrinkage denoising using the non-negative garrote", Journal of
  Computational and Graphical Statistics 7 (1998), 469-488. Used for: the garrote as a threshold for
  coefficients.
- Recommendation ITU-R BT.709-6, "Parameter values for the HDTV standards for production and
  international programme exchange", 2015, item 3.2. Used for: the weights of the luminance.

Deepening the negative part of a band of scales is a general idea of image processing; this form of
it is Starbench's own, and no code was taken from anywhere.

## See also

- [Multiscale median](../methods/multiscale-median.md), the two kinds of layers
- [Detail layer thresholds](../methods/detail-layer-thresholds.md), the garrote among the other
  rules
- [Multiscale Detail](multiscale_detail.md), which strengthens or weakens each size on its own
- [Dynamic Range Compression](dynamic_range_compression.md), for contrast between large bright and
  dark areas
