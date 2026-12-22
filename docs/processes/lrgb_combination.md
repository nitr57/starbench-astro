<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# LRGB Combination

`lrgb_combination` · Menu: Channels · Linear data: either · GPU: CPU only

LRGB Combination gives a colour image the brightness of a second, deeper image and keeps its colour.
It can also put the colour together from three separate images for red, green and blue.

## When to use it

- You took a long exposure through a clear filter (the luminance, L) and shorter ones through red,
  green and blue. The luminance has the fine detail and little noise; the colour image needs to
  supply only the colour.
- You have red, green and blue as three separate images and want to combine them with the luminance
  in one step.
- The colour of an image is grainy while its brightness is clean. The noise reduction of this
  process smooths only the colour, also without a luminance image.
- To combine red, green and blue without a luminance, or narrowband images into a palette, use
  [Combine Channels](../procedures/channels.md).
- To put a single H-alpha or O III image into a finished colour image, use [Add
  Narrowband](add_narrowband.md).

The images must show the same field at the same size, pixel on pixel. Register them with [Star
Alignment](../procedures/star_alignment.md) first and crop them alike.

### Which method to take

| Your images | Method | Why |
|---|---|---|
| stretched | CIE L\*a\*b\* (stretched) | It exchanges the brightness as the eye sees it. Only this method has the curves for lightness and saturation and the noise reduction. |
| linear | Luminance ratio (linear) | It scales each pixel as a whole, so the proportions of red, green and blue stay. Stretch the result afterwards. |

Stretch the luminance and the colour image to about the same brightness before you use the first
method. A luminance that is much brighter than the colour makes the colours pale, a much darker one
makes them heavy. **Match the luminance** evens out such a difference in the middle tones.

On linear images the first method runs too, but its lightness and colour are then not those you see
on the screen. The program cannot tell a linear image from a stretched one and gives no warning.

The luminance ratio multiplies dark pixels by large and uneven factors, because their own brightness
is close to 0. The colour noise of a dark background grows with that.

## In the program

**Luminance image**, **Red image**, **Green image** and **Blue image** list the open images, each
with **None** at the top. A colour without an image stays that of the target. So you can exchange
the luminance alone, or a single colour.

**Result**, above the settings, says what **Apply** does:

- **Change the target image** changes the colour image, as one step of its history.
- **Make a new image** needs no target. It takes red, green and blue from the images chosen, and the
  luminance if you name one, and opens the result as a new image. Its history starts with a line
  that names the images it was made of. There is no preview for this choice.

The sections **Channels**, **Colour Noise Reduction** and **Fine tuning** are folded when the window
opens. The curves and the noise reduction are greyed out while the method is **Luminance ratio
(linear)**, and the two layer counts while **Noise reduction** is off.

If a chosen image has another size or more than one channel, a line in the window names it, and
**Apply** is off. The preview computes the whole image at full size with the open images as they are
at that moment.

A step keeps the names of the images and its result. Undo and redo therefore work after you have
closed them. A process icon keeps the names as well and reads the images that are open under these
names when you apply it. The process cannot be an adjustment layer, because a layer would have to
read the other images again and again.

## Parameters

<!-- BEGIN GENERATED PARAMETERS lrgb_combination -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Luminance image | `luminance` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the lightness: a one-channel image such as the clear-filter stack, chosen by name among the open images in the program, or as a file path on the command line. Empty: the colour image keeps its own lightness.<br>Examples: `M42_L` |
| Red image | `red` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the red of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own red is used.<br>Examples: `M42_R` |
| Green image | `green` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the green of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own green is used.<br>Examples: `M42_G` |
| Blue image | `blue` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the blue of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own blue is used.<br>Examples: `M42_B` |
| Method | `method` | | one of `lab`, `luminance_ratio` | `lab` | | CIE L\*a\*b\* (the default) exchanges the lightness of stretched images; Luminance ratio scales the pixels of linear images.<br>`lab` (CIE L\*a\*b\* (stretched)): For stretched images: L\* is exchanged, a\* and b\* are kept. Only this method has the curves and the noise reduction.<br>`luminance_ratio` (Luminance ratio (linear)): For linear images: every pixel is scaled by its new luminance over its old one, which keeps the proportions of its channels; stretch afterwards. No curves, no noise reduction. |
| Lightness | `lightness` | | real number from 0.001 to 0.999 | `0.5` | `method` is `lab` | Midtones balance of the new lightness, from 0.001 to 0.999. At 0.5, the default, it changes nothing; under 0.5 the image gets brighter, over it darker, with black and white fixed. CIE L\*a\*b\* method only. |
| Saturation | `saturation` | | real number from 0.001 to 0.999 | `0.5` | `method` is `lab` | Midtones balance of the chroma, the strength of the colour, from 0.001 to 0.999. At 0.5, the default, it changes nothing; under 0.5 colours get stronger, over it weaker. Hues are kept and greys stay grey. A value a little under 0.5 gives back the colour that a brighter luminance has paled. CIE L\*a\*b\* method only. |
| Luminance | `luminance_weight` | Channels | real number from 0 to 1 | `1` | | How far the lightness moves from the colour's own towards that of the luminance image, from 0 to 1: at 1, the default, all the way; at 0.5 halfway; at 0 not at all. No effect without a luminance image. |
| Match the luminance | `match_luminance` | Channels | `true` or `false` | `false` | | Before the combination, multiplies the luminance image by the median of the colour's own lightness (of its luminance with Luminance ratio) over the luminance image's median, so that the two agree in the middle tones and the colour is neither paled nor darkened. Off by default; stretching both images to a similar level does the same. |
| Red | `red_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the red image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own red. |
| Green | `green_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the green image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own green. |
| Blue | `blue_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the blue image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own blue. |
| Uniform RGB ranges | `uniform_rgb` | Channels | `true` or `false` | `true` | | On (the default), the three weights are divided by the largest one, so that the strongest channel is used at full scale and the ratios between them stay. With all weights at 1 it changes nothing. |
| Noise reduction | `chrominance_noise_reduction` | Colour Noise Reduction | one of `off`, `on` | `off` | `method` is `lab` | Smooths a\* and b\* of CIE L\*a\*b\* in their finest scales, where colour noise is; the lightness is not touched. Off by default; CIE L\*a\*b\* method only.<br>`off` (Off): The colour is used unchanged.<br>`on` (On): The finest scales of a\* and b\* are removed. |
| Smoothed layers | `smoothed_layers` | Colour Noise Reduction | whole number from 1 to 6 | `4` | `chrominance_noise_reduction` is `on`, and `method` is `lab` | Number of fine scales removed from a\* and b\*, from 1 to 6. Each scale is twice the size of the one before (1 to 2 pixels, 2 to 4, and so on), so the default 4 acts up to about 16 pixels. Only with Noise reduction on. |
| Protected layers | `protected_layers` | Colour Noise Reduction | whole number from 0 to 5 | `2` | `chrominance_noise_reduction` is `on`, and `method` is `lab` | In this many of the finest removed scales, from 0 to 5 and at most Smoothed layers (2 by default), coefficients more than 3 noise widths strong are kept, so that small stars and sharp edges keep their colour. Only with Noise reduction on. |
| Keep within 0 to 1 | `keep_in_range` | Fine tuning | `true` or `false` | `true` | | On (the default), a colour that the new lightness or saturation pushes outside 0 to 1 moves towards the grey of the same lightness until it fits: lightness and hue stay, saturation drops. Off, nothing is limited. |

<!-- END GENERATED PARAMETERS lrgb_combination -->

**Lightness** and **Saturation** work like the midtone slider of a stretch: below 0.5 is more, above
0.5 is less. A luminance that brightens the image also pales its colours. A **Saturation** a little
under 0.5 brings them back.

The weights **Red**, **Green** and **Blue** act on the images named above only. To change the
balance of the target's own channels, use [Colour Balance](colour_balance.md) first.

## Method

1. The colour of each pixel is put together. A named red, green or blue image replaces the channel
   of the target, multiplied by its weight.
   Code: `engine/src/processes/lrgb_combination.cpp`, functions `rgb_weights` and `colour_source`.
2. With **Match the luminance**, the luminance image is multiplied by one factor, so that its median
   equals that of the colour's own brightness. A message states the factor.
   Code: `engine/src/processes/lrgb_combination.cpp`, function `matching_factor`.
3. With **Noise reduction** on, the finest structures of the two colour axes a\* and b\* are
   smoothed over the whole image. The lightness takes no part in this.
   Code: `engine/src/processes/lrgb_combination.cpp`, function `reduce_chrominance`.
4. Each pixel gets its new brightness and keeps its colour. With CIE L\*a\*b\* the curves for the
   lightness and for the saturation act here, after the noise reduction.
   Code: `engine/src/channels/lrgb.h`, functions `lrgb_pixel` and `lrgb_ratio_pixel`.
5. With **Keep within 0 to 1**, a colour that no longer fits moves towards grey just far enough. Its
   brightness stays.
   Code: `engine/src/channels/lightness.h`, function `move_into_range`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $c$ | channel: red, green or blue |
| $S_c$ | sample of the image named for channel $c$; parameters `red`, `green`, `blue` |
| $w_c$ | weight of that image (`red_weight`, `green_weight`, `blue_weight`) |
| $q_c$ | factor that multiplies it |
| $R$, $G$, $B$ | samples of the colour after step 1 |
| $\ell_0$, $\ell$ | sample of the image named in `luminance`, before and after the matching |
| $\mu$ | factor of the matching (`match_luminance`) |
| $s$ | share of the luminance image in the new brightness; parameter `luminance_weight` |
| $Y$ | relative luminance of the colour in linear light |
| $f$ | function of CIE L\*a\*b\* |
| $f_Y$ | value of $f$ for the new lightness |
| $L^*$, $L^*_1$, $L^*_2$ | lightness of the colour, after the luminance image, and after the curve |
| $a^*$, $b^*$, $C^*$ | colour axes and chroma of the colour, after the noise reduction if it is on |
| $T_m(x)$ | midtone curve with the balance $m$ |
| $m_L$, $m_S$ | balance of the lightness and of the chroma; parameters `lightness`, `saturation` |
| $k$ | factor of the chroma |
| $\bar{Y}$, $\bar{Y}_2$ | luminance of the samples as they are, before and after |
| $u$ | sample of the plane of $a^*$ or $b^*$ before the noise reduction |
| $d_j$, $\sigma_j$ | detail layer $j$ of this plane, 0 for the finest, and its noise |
| $g_j$ | part of layer $j$ that is taken away |
| $J$, $P$ | number of layers smoothed and protected; parameters `smoothed_layers`, `protected_layers` |

### The colour

$$
q_c = \begin{cases}
w_c / \max(w_R, w_G, w_B) & \text{with Uniform RGB ranges} \cr
w_c & \text{without}
\end{cases}
$$

Code: `engine/src/processes/lrgb_combination.cpp`, function `rgb_weights`.
Starbench's choice: divided by the largest weight, the strongest channel is used at full scale and
the ratios between the three stay.

The new sample of the channel is $q_c S_c$. A channel without an image keeps its own sample, and its
weight does not act; it still counts for the largest. If all weights are 0, they stay 0.

### Matching the luminance

$$
\ell = \mu \ell_0, \qquad
\mu = \frac{\text{median of the colour's own brightness}}{\text{median of } \ell_0}
$$

Code: `engine/src/processes/lrgb_combination.cpp`, function `matching_factor`.
Source: [S7]

The own brightness of a pixel is $\bar{Y}$ (below) for the luminance ratio. For CIE L\*a\*b\* it is
the sample of the grey that has the same lightness, which is what [Extract
Luminance](../procedures/channels.md) gives. The medians are taken over all finite samples. If one
of them is not above $10^{-8}$, $\mu$ is 1 and a message says so. Without the matching, $\mu$ is 1.

### CIE L\*a\*b\*

The samples are taken as sRGB-encoded. [Colour
spaces](../methods/colour-spaces.md#decoding-and-encoding-srgb) holds the decoding, the way to [CIE
L\*a\*b\*](../methods/colour-spaces.md#cie-lab-and-lch) and the way back, and [why the lightness is
mixed through $f$](../methods/colour-spaces.md#replacing-the-lightness). With $\ell'$ for the
decoded luminance sample, the new lightness is

$$
f_Y = (1 - s) \thinspace f(Y) + s \thinspace f(\ell'), \qquad L^*_1 = 116 f_Y - 16
$$

$$
L^*_2 = 100 \thinspace T_{m_L}\left(\frac{L^*_1}{100}\right)
$$

Code: `engine/src/channels/lrgb.h`, functions `lrgb_pixel` and `lrgb_lightness_transfer`.
Source: [S1] and [S2] for the colour space, [S3] for replacing the lightness in it, [S4] for the
share $s$ of the lightness and for its control by a midtones balance with 0.5 as the neutral value;
the scale of the curve on $L^*$ is Starbench's choice: the curve is the midtone curve of the
stretches.

$T_m$ is the [midtone curve continued beyond 0 and
1](../methods/midtone-transfer.md#continued-beyond-0-and-1), with $m_L$ or $m_S$ as its $m$. Black
and white stay where they are.

Without a luminance image, $s$ is 0. $a^*$ and $b^*$ keep their values while the lightness changes.
The saturation curve multiplies both by the same factor, so the hue angle stays:

$$
C^* = \sqrt{{a^*}^2 + {b^*}^2}, \qquad
k = \frac{T_{m_S}(C^* / 200)}{C^* / 200}, \qquad
(a^*, b^*) \to (k a^*, k b^*)
$$

Code: `engine/src/channels/lrgb.h`, functions `lrgb_pixel` and `lrgb_chroma_factor`.
Source: [S1] for the chroma, [S4] for its control by a midtones balance with 0.5 as the neutral
value; the scale of the curve on it is Starbench's choice: with 200 as the scale, 1 lies beyond
every colour of sRGB.

A grey pixel has $C^* = 0$ and takes $k = 1$. From $f_Y$ of the new lightness $L^*_2$ and the new
$a^*$ and $b^*$ the way back leads to the samples.

### Luminance ratio

Here the samples are used as they are, without decoding:

$$
\bar{Y} = 0.2126 R + 0.7152 G + 0.0722 B, \qquad
\bar{Y}_2 = (1 - s) \bar{Y} + s \ell
$$

$$
(R, G, B) \to \frac{\bar{Y}_2}{\bar{Y}} \thinspace (R, G, B)
$$

Code: `engine/src/channels/lrgb.h`, functions `linear_luminance` and `lrgb_ratio_pixel`.
Source: [S5] for the weights of the luminance; [S7] for the ratio.

A pixel with $\bar{Y} \le 0$ has no ratio to scale by. If its brightness is to change, it becomes
the grey $\bar{Y}_2$.

### Keeping the range

The rule is on the page [Colour spaces](../methods/colour-spaces.md#colours-outside-the-range): the
pixel moves in a straight line towards the grey of its new luminance. The range is 0 to 1, widened
to the samples of the colour and to the new luminance. So a new brightness is never cut, and a
sample outside 0 to 1 stays possible. The ratio method applies the rule to the samples as they are.

### Noise reduction of the colour

The planes of $a^*$ and $b^*$ are split into [starlet
layers](../methods/starlet-transform.md#the-layers), each on its own, and the finest ones are taken
away:

$$
u_{\text{new}} = u - \sum_{j=0}^{J-1} g_j, \qquad
g_j = \begin{cases}
0 & j < P \text{ and } \lvert d_j \rvert > 3 \sigma_j \cr
d_j & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/lrgb_combination.cpp`, function `reduce_chrominance`.
Source: [S6] for three noise widths as the limit; the wavelet, the noise estimate and the order
(before the saturation curve) are Starbench's choice: the code gives no reason.

This is the [hard threshold](../methods/detail-layer-thresholds.md#hard-threshold) in the protected
layers, so that small stars and sharp edges keep their colour, and plain smoothing in the others.
$\sigma_j$ is the noise of the plane [from the multiresolution
support](../methods/noise-estimation.md#from-the-multiresolution-support), times the [factor of the
layer](../methods/starlet-transform.md#the-noise-of-a-layer).

### Accuracy

The CPU computes in 64-bit arithmetic and rounds each sample once to a 32-bit float; the planes of
$a^*$ and $b^*$ are 32-bit as well. The result does not depend on the number of threads, bit for
bit.

`tests/lrgb_combination_test.cpp` measures the noise reduction in a simulation: a flat grey of 0.4
with independent noise of 0.02 in each channel. With four smoothed layers, two of them protected,
the spread of $a^*$ falls from 3.73 to 0.58 and that of $b^*$ from 3.65 to 0.56, while $L^*$ moves
by less than 1e-3. A coloured star of 4 × 4 pixels keeps 41 of its 76 units of chroma with two
protected layers, and only 2.2 without them.

## Edge cases, NaN and colour

- NaN and infinite samples: if a sample of the pixel is not finite, in the image or in an image that
  takes part, the pixel becomes NaN in all three channels. The noise reduction leaves such pixels
  out of the smoothing of their neighbours.
- Values outside 0 to 1: without **Keep within 0 to 1** nothing is limited. With it, the result lies
  from 0 to 1 where the samples of the colour and the new luminance do.
- Mono images: an image of one channel stays as it is if no other image is named. With images named
  the process refuses it, because there is no colour to keep.
- Further channels: an image with two channels, or with more than three, is refused.
- The other images must have one channel each and the size of the target. The process does not
  resample; it stops with a message that names the image.
- Protected layers: more protected than smoothed layers are refused while the noise reduction is on.
- Selection and mask: a selection mixes the combined sample with the old one by its weight, and a
  pixel outside it keeps its bits.
- Stretched or not: the program counts the result as stretched, also after the luminance ratio on a
  linear image. The image itself is then still linear.
- Flux calibration: the process does not count as one that keeps the scale, so the keywords of [Flux
  Calibration](flux_calibration.md) are removed from the result.

## GPU

<!-- BEGIN GENERATED GPU lrgb_combination -->

The process runs on the CPU only.

<!-- END GENERATED GPU lrgb_combination -->

[GPU exactness](../methods/gpu-exactness.md) describes the general rule. The colour space needs a
power, a cube root and the length of $(a^*, b^*)$ for each pixel, which a GPU device reproduces only
within a tolerance. The noise reduction needs a starlet transform and a median of whole planes, and
these have no GPU path of their own.

## From the command line and Python

- `starbench-cli apply lrgb_combination input.xisf output.xisf --luminance luminance.xisf`; the
  other images are given as paths. See [Command line](../cli.md).
- `starbench-cli lrgb output.xisf --red red.xisf --green green.xisf --blue blue.xisf --luminance luminance.xisf`
  makes a new image.
- `starbench.lrgb_combine(colour=image, luminance=luminance)` returns a new image and leaves `image`
  as it is. With `red`, `green` and `blue` in place of `colour` it makes the image from these.
  Further settings go into `parameters`, such as `parameters={"saturation": 0.4}`. See
  [Python](../python.md).
- `starbench.lrgb_combination(image, saturation=0.4)` reads no other images. It applies the curves
  and the noise reduction to the image's own colour and changes it in place.

A new image takes over the header entries on which its images agree and their [astrometric
solution](../methods/world-coordinates.md). A `HISTORY` entry names the images and the settings.

## Sources

- [S1] CIE 15:2004, "Colorimetry", 3rd edition, section 8.2.1; ISO/CIE 11664-4:2019, "Colorimetry -
  Part 4: CIE 1976 L\*a\*b\* colour space". Used for: $L^*$, $a^*$, $b^*$ and the chroma.
- [S2] IEC 61966-2-1:1999, "Multimedia systems and equipment - Colour measurement and management -
  Part 2-1: Default RGB colour space - sRGB". Used for: the transfer function, the primaries and the
  white.
- [S3] [Siril RGB Composition][siril-rgbcomp] describes replacing lightness in CIE L\*a\*b\*. Used
  for: replacing the lightness.
- [S4] PixInsight Forum (Pleiades Astrophoto), replies by Juan Conejero of 5 May 2009 in the thread
  *L-(L)RGB Combines*, <https://pixinsight.com/forum/index.php?threads/l-l-rgb-combines.1092/>, of
  26 October 2010 in *LRGB combination*,
  <https://pixinsight.com/forum/index.php?threads/lrgb-combination.2409/>, and of 17 January 2011 in
  *Brain dead, I think*, <https://pixinsight.com/forum/index.php?threads/brain-dead-i-think.2667/>.
  Used for: the luminance weight as a share of the lightness, the controls of lightness and
  saturation as midtones balances with 0.5 as the neutral value, the noise reduction of the
  chrominance, the option of uniform ranges of the channels, and the defaults of lightness 0.5,
  weights of 1 and uniform ranges switched on.
- [S5] Recommendation ITU-R BT.709-6 (2015), item 3.2. Used for: the weights of the luminance.
- [S6] U.-L. Pen (1999), <https://arxiv.org/abs/astro-ph/9904170>, p. 2. Used for: three noise
  widths as an example of a wavelet threshold.
- [S7] Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro), its documentation of luminance recombination.
  Used for: the luminance ratio and the matching of the luminance by the ratio of medians, which
  are as in that program; no code of it is used.

Read as well: the tutorial *Combining Monochrome R, G and B Images into a Colour RGB Image and
applying Luminance* of Light Vortex Astronomy (<https://www.lightvortexastronomy.com>, no longer
served, read in the copy of 2023-03-28 at <https://web.archive.org>).

[siril-rgbcomp]: https://siril.readthedocs.io/en/latest/processing/rgbcomp.html

## See also

- [Combine Channels, Split Channels, Extract Luminance](../procedures/channels.md), to make a colour
  image, or the luminance of one
- [Add Narrowband](add_narrowband.md), one line in a colour of your choice
- [Curves](curves.md), curves for the lightness and the chroma drawn by hand
- [Saturation](saturation.md), a stronger or weaker colour for the finished image
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), noise reduction of brightness and colour
- [Colour spaces](../methods/colour-spaces.md), the mathematics of the lightness
