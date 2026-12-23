<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Adaptive Histogram Equalisation

`adaptive_histogram_equalisation` · Menu: Tone · Linear data: no · GPU: bit-equal

Adaptive Histogram Equalisation brings out local contrast in a stretched image. Every place gets a
tone curve of its own, made from the histogram of the square region around it, and a limit keeps
these curves from becoming too steep. The method is known as contrast-limited adaptive histogram
equalisation, or CLAHE.

## When to use it

- Faint structure in a nebula or in the arms of a galaxy hardly stands out from its surroundings,
  in dark and bright parts of the image alike.
- The image is still linear. Stretch it first: in a linear image almost everything lies in the
  darkest tones.
- The image is noisy. Reduce the noise first, for example with [Wavelet Noise
  Reduction](wavelet_noise_reduction.md). The process has no noise threshold, and the noise of the
  sky grows as faint structure does.
- Only the core of a galaxy or a bright nebula lacks structure. [Dynamic Range
  Compression](dynamic_range_compression.md) works on bright areas.
- Contrast should change by brightness alone, the same everywhere in the image. Use
  [Curves](curves.md).

## In the program

The window shows **Region**, **Region Size** and **Contrast Limit** as rows. **Amount** and
**Colour** are in the folded section **Fine tuning**. **Region Size** is switched off while
**Region** is set to Automatic. The process list also finds the process by the word CLAHE.

The preview is computed on the whole image, also when you see only a part of it. The region is a
length in pixels, so a reduced copy would show another result.

## Parameters

<!-- BEGIN GENERATED PARAMETERS adaptive_histogram_equalisation -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Region | `region` | | one of `fixed`, `automatic` | `fixed` | | How the size of the regions is set. Fixed (the default) takes Region Size. Automatic takes one eighth of the shorter side of the image, rounded to a multiple of 4 pixels and kept within 64 to 4096 pixels.<br>`fixed` (Fixed): Region Size gives the size.<br>`automatic` (Automatic): One eighth of the shorter side of the image, from 64 to 4096 pixels. |
| Region Size | `region_size` | | whole number from 64 to 4096 px | `256` px | `region` is `fixed` | The side of the square region whose histogram sets the tone curve at each place, in pixels, a multiple of 4: structures up to about this size gain contrast against their surroundings, larger ones gain little. Used with Region Fixed. |
| Contrast Limit | `contrast_limit` | | real number from 1 to 10 | `2` | | The steepest a tone curve may become, as a factor on the contrast. On the sky, whose tones are the most common in their region, the noise grows by about this factor with Amount 1, as faint structure does. 1 changes nothing, 2 (the default) is moderate, 4 and more are strong. |
| Amount | `amount` | Fine tuning | real number from 0 to 1 | `0.5` | | How much of the equalised result replaces the image: 1 all of it, 0.5 (the default) half, 0 nothing. |
| Colour | `colour` | Fine tuning | one of `brightness`, `each_channel` | `brightness` | | How a colour image is equalised. Brightness (the default) equalises the mean of red, green and blue and keeps the colour: in bright pixels the ratios of the channels, near black their differences, so that colour noise does not grow; no channel is raised above 1. Each channel equalises red, green and blue on their own, which can shift the colour balance locally. Mono images and images with other than three channels are always equalised channel by channel.<br>`brightness` (Brightness): Equalises the mean of red, green and blue and keeps the colours.<br>`each_channel` (Each channel): Equalises red, green and blue each on its own. |

<!-- END GENERATED PARAMETERS adaptive_histogram_equalisation -->

A **Region Size** that is not a multiple of 4 is refused with a message that names the two nearest
sizes. It is not rounded, so the size you give is always the size that is used. With **Region** set to
Automatic, **Region Size** is not checked.

### Where to start

- Set **Region Size** to about the size of the structures that should gain contrast. An area larger
  than the region gains little contrast, but its brightness can shift.
- Raise **Contrast Limit** for a stronger effect and lower **Amount** for a weaker one. On the sky the
  noise grows by up to about $1 + a(S - 1)$, with the amount $a$ and the contrast limit $S$: 1.5 with
  the defaults, 2 with **Amount** at 1.
- Look at the sky around large bright objects. A region there holds much of the object, so the sky can
  become darker over about the region size. The cores of galaxies can be raised towards white. Protect
  what should stay with a selection.

## Method

1. The region size, the spacing of the nodes and the number of bins are set. The nodes lie on a square
   grid, four to a region size, and reach beyond the image.

   Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, functions `bin_count` and
   `settings_of`, type `Grid`.

2. Each node gets the histogram of the square region around it. Only pixels inside the image count.
   Neighbouring regions overlap by three quarters.

   Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, functions `bins_of` and
   `node_tables`.

3. Bins above the limit are cut, and what was cut off is spread evenly over all bins. The sums of the
   limited histogram are the tone curve of the node.

   Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `node_table`.

4. Each sample is taken through the curves of the 16 nodes around it, and the results are averaged with
   smooth weights. The new value is then mixed with the old one by **Amount**.

   Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, functions `axis_places` and
   `equalised`.

5. In a colour image with **Brightness**, steps 2 to 4 work on the mean of the three channels, and the
   channels then get their new values from it.

   Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, functions `brightness_result`
   and `kept_below_white`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $W$ | side of the region in pixels, `region_size` or the automatic size |
| $s$ | shorter side of the image in pixels |
| $D$ | spacing of the nodes in pixels |
| $n$ | number of bins of a histogram |
| $S$ | `contrast_limit` |
| $a$ | `amount` |
| $v$ | a sample before the process |
| $b$, $f$ | bin of a sample and its place within the bin, from 0 to 1 |
| $h_k$ | number of samples in bin $k$ of a node, $k$ from 0 to $n - 1$ |
| $N$ | number of samples in the histogram of a node |
| $C$ | greatest height of a bin after the limit |
| $P$ | height at which the bins are cut |
| $h_k'$ | height of bin $k$ after the limit |
| $m_k$ | tone curve of a node at the lower edge of bin $k$ |
| $x$ | column of a pixel, counted from 0; rows alike |
| $t$ | place of a pixel between two nodes, from 0 to 1 |
| $w_0$ to $w_3$ | weights of the four nodes along a row |
| $M$ | mean of the 16 curves at the sample |
| $J$ | the new sample |
| $c$, $c'$, $c_{\text{new}}$ | a channel of a colour pixel before, as proposed, and after |
| $\lambda$ | share of the proposed change that is made |

### Region, nodes and bins

With **Region** set to Automatic, the region is one eighth of the shorter side of the image:

$$
W = \min\left(4096, \max\left(64, \thinspace 4 \left\lfloor \frac{s}{32} + \frac{1}{2} \right\rfloor\right)\right)
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.h`, function
`automatic_equalisation_region`.
Starbench's choice: a multiple of 4 keeps the spacing of the nodes a whole number of pixels.

$$
D = \frac{W}{4}, \qquad
n = \min\left(4096, \max\left(256, \thinspace 2^{\lfloor \log_2 (W^2/16) \rfloor}\right)\right)
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, functions `settings_of` and
`bin_count`.
Starbench's choice: the code gives no reason.

The nodes lie at the corners between pixels, at whole multiples of $D$, from one spacing before the
image to at least one behind it. The region of a node reaches $W/2$ to each side of it.

### Bin of a sample

$$
b = \min\left(n - 1, \lfloor \bar v n \rfloor\right), \qquad f = \bar v n - b, \qquad
\bar v = \min(\max(v, 0), 1)
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `bin_place`.
Starbench's choice: samples outside 0 to 1 count at the nearer end.

### Contrast limit

The slope of a tone curve in a bin is the height of the bin over the mean height $N/n$. So a limit on
the slope is a limit on the height:

$$
C = \frac{S N}{n}
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `node_table`.
Source: [S1], section 4.2.

If no bin is higher than $C$, the histogram stays as it is. Otherwise every bin is cut at a height $P$
below $C$, and all bins are raised by the same amount, so that the total stays $N$ and the cut bins
end at $C$:

$$
h_k' = \min(h_k, P) + (C - P), \qquad \sum_{k=0}^{n-1} h_k' = N
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `node_table`.
Source: [S1], section 4.2, for the limited histogram; solving for $P$ exactly instead of by a binary
search is Starbench's choice: the CPU and a GPU device then get the same number.

### Tone curve of a node

$$
m_0 = 0, \qquad m_k = \frac{1}{N} \sum_{i=0}^{k-1} h_i', \qquad m_n = 1
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `node_table`.
Source: [S1].

Within a bin the curve is a straight line from $m_b$ to $m_{b+1}$, so fine steps of brightness are
kept:

$$
m(v) = m_b + f \thinspace (m_{b+1} - m_b)
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `equalised`.
Starbench's choice: the code gives no reason.

### Between the nodes

$$
t = \frac{x + 1/2}{D} - \left\lfloor \frac{x + 1/2}{D} \right\rfloor
$$

$$
w_0 = \frac{(1 - t)^3}{6}, \qquad w_1 = \frac{3t^3 - 6t^2 + 4}{6}, \qquad
w_2 = \frac{-3t^3 + 3t^2 + 3t + 1}{6}, \qquad w_3 = \frac{t^3}{6}
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `axis_places`.
Starbench's choice: these weights of the uniform cubic B-spline are positive and have continuous first
and second derivatives, so no edges appear along the lines of the nodes.

$M$ is the sum of $m(v)$ over the four by four nodes around the pixel, each times its weight along the
row and its weight along the column. The weights add up to 1.

### Amount

$$
J = v + a \thinspace (M - v) \qquad \text{for } 0 < v < 1
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `equalised`.
Starbench's choice: the code gives no reason.

No curve is steeper than $S$, so $J$ rises with $v$ within a bin at a slope of at most
$1 + a(S - 1)$, up to rounding. From one bin to the next a sample's own count moves along, which can
lower its curve by about $1/N$.

### Colour

With **Brightness**, $v$ is the mean of red, green and blue, the $I_1$ of [Opponent
colour](../methods/opponent-colour.md#the-transform). The channels get their new values by the rule
for [putting a new brightness
back](../methods/opponent-colour.md#putting-a-new-brightness-back): bright pixels keep the ratios of
their channels, pixels near black the differences.

This can take a channel above 1. The change of the whole pixel is then made smaller:

$$
\lambda = \min\left(1, \min_{c' > c} \frac{\max(1, c) - c}{c' - c}\right), \qquad
c_{\text{new}} = c + \lambda (c' - c)
$$

Code: `engine/src/processes/adaptive_histogram_equalisation.cpp`, function `kept_below_white`.
Starbench's choice: one factor for all three channels keeps the colour of a bright pixel, and a channel
that is above 1 already does not rise further.

With **Each channel**, every channel has histograms and curves of its own.

## Edge cases, NaN and colour

- **NaN and infinite samples** keep their values and count in no histogram. With **Each channel** the
  other channels of the pixel are treated as usual. With **Brightness** the whole pixel keeps its
  values and does not count.
- **Values at or below 0 and at or above 1** keep their values and count in the histograms as 0 and 1.
  With **Brightness** this goes by the mean of the pixel, not by its channels: a pixel with one channel
  above 1 is changed if its mean lies between 0 and 1.
- **An image in data numbers** (more than half of the finite samples of a channel above 1) is refused
  with a message. As an adjustment layer the process takes what lies below it as it is.
- **Contrast Limit at 1 or Amount at 0** return the image bit for bit. A linear image then counts as
  linear still, and a flux calibration in the header stays. With every other setting the result no
  longer counts as linear, and the calibration is removed.
- **At the borders** a region holds only the pixels that lie in the image. Nothing is mirrored or
  repeated. In an image smaller than the region, some or all regions hold the whole image.
- **Mono images and images of two or more than three channels**: every channel is treated on its own,
  and **Colour** has no effect.
- **A part of the image** treated by itself gives another result than the same part of the whole
  image.
- **Selection and mask**: a selection mixes the new sample with the old one by its weight. The
  histograms still take in the whole image.

## GPU

<!-- BEGIN GENERATED GPU adaptive_histogram_equalisation -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU adaptive_histogram_equalisation -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. The process has no fast variant, so previews and kept steps on a GPU device use the same
path. It needs no 64-bit floating point of the device.

What runs on the device depends on its memory:

- As a rule the device makes the histograms, the curves and the new samples.
- If the whole image and the working memory do not fit, the CPU makes the curves, and the device
  computes the samples tile by tile.
- If not even the curves fit, the CPU computes everything, and the process says why in a message.

With **Brightness** the noise of the image is measured on the CPU in every case. With **Contrast
Limit** at 1 or **Amount** at 0 there is nothing to compute, and the CPU returns the image.

The kernels repeat the operations of the CPU in the same order in 64-bit arithmetic. Only $P$ is found
in another way, by halving an interval of whole numbers and one division, which gives the same number.
`tests/adaptive_histogram_equalisation_gpu_test.cpp` compares the results, the curves and $P$ bit for
bit. How the work is divided is on the page [GPU](../developer/gpu.md#how-single-kernels-divide-the-work).

## From the command line and Python

- `starbench-cli apply adaptive_histogram_equalisation input.xisf output.xisf --contrast-limit 3`; see
  [Command line](../cli.md).
- `starbench.adaptive_histogram_equalisation(image, region_size=128, contrast_limit=3)`; see
  [Python](../python.md). The image is changed in place.

## Sources

- [S1] S. M. Pizer, E. P. Amburn, J. D. Austin, R. Cromartie, A. Geselowitz, T. Greer, B. ter Haar
  Romeny, J. B. Zimmerman and K. Zuiderveld, "Adaptive histogram equalization and its variations",
  Computer Vision, Graphics, and Image Processing 39 (1987), 355-368, DOI
  10.1016/S0734-189X(87)80186-X. Used for: the equalisation by the histogram of the region around each
  place, and the contrast limit with the excess spread over all bins (section 4.2).
- K. Zuiderveld, "Contrast Limited Adaptive Histogram Equalization", in "Graphics Gems IV", Academic
  Press (1994), 474-485. Used for: the name CLAHE only.

The grid of overlapping regions with its weights and the colour rule are Starbench's own.

## See also

- [Opponent colour](../methods/opponent-colour.md), how the brightness goes back into the channels
- [Dynamic Range Compression](dynamic_range_compression.md), for structure in bright cores
- [Curves](curves.md), for one tone curve for the whole image
- [Multiscale Detail](multiscale_detail.md), to strengthen structures of a chosen size
- [Dark Structure Enhancement](dark_structure_enhancement.md), for dust lanes and dark nebulae
- [Star Selection](star_selection.md), to protect the stars
