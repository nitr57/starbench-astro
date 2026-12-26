<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dynamic Range Compression

`dynamic_range_compression` · Menu: Tone · Linear data: no · GPU: within 2e-7

Dynamic Range Compression brings out the structure inside bright areas, such as the core of a galaxy
or of a bright nebula. It strengthens the local contrast at several scales, the more the closer to
white, and then brings the background back to its brightness.

## When to use it

- The stretch has left the core of a galaxy or a bright nebula as a pale blob. The nucleus, dust
  lanes and filaments in it become visible again.
- The image is still linear. Stretch it first: the process works on differences close to white, and
  in a linear image hardly anything lies there.
- A core is pure white over a large area. Where neighbouring samples are all 1, there is no
  difference left to strengthen. In a colour image, a channel that is not clipped can still bring
  something back. Choose a stretch that keeps the core just below white; [Edge
  cases](#edge-cases-nan-and-colour) says what a white area does to the rest.
- Single hot pixels are left in the image. Remove them first, for example with [Cosmetic
  Correction](../procedures/cosmetic_correction.md) before stacking. The strongest structure of the
  whole image sets the scale, so one such pixel can change the result everywhere.
- The sky is noisy. The noise is strengthened with the rest: reduce it first, or turn on
  **Lightness mask**.
- Only the brightness of the core matters, not its structure. A curve does that more simply; see
  [Curves](curves.md).

## In the program

The window shows the parameters as rows. **Invert every second iteration**, **Lightness mask**, the
two ringing corrections and **Amount** are in the folded section **Fine tuning**. **Midtone** is
switched off unless **Midtones balance** is set to Manual, and **Preserve hue** unless **Colour** is
set to Red, green and blue.

The preview is computed on the whole image, also when you see only a part of it, because the result
depends on the whole image.

## Parameters

<!-- BEGIN GENERATED PARAMETERS dynamic_range_compression -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Layers | `layers` | | whole number from 2 to 10 | `6` | | How many scales take part: structures up to about 2 to the power of Layers pixels across gain contrast against their surroundings, larger ones are scaled down with the rest of the image. 6 (the default) reaches about 64 pixels. Raise it for a large core in a large image, lower it to act on fine structure only. The shorter side of the image needs at least 33 pixels for 4 layers, 129 for 6, 513 for 8 and 2049 for 10; with more layers than it has room for, the result follows only its large-scale brightness and loses the local structure. This holds for Wavelets; Medians have no such limit. |
| Smoothing | `smoothing` | | one of `wavelet`, `median` | `wavelet` | | How the surroundings of each pixel are found at each scale. Wavelets (the default) take a weighted mean, which is fast. Medians take the middle value of a disc around each pixel, which a small bright star cannot pull up: on the sky they leave shallower dark rings around stars, and they keep sharp edges. Medians take longer, the more so the more layers: on the processor about 3 times as long as Wavelets with 6 layers, 6 times with 8 and 30 times with 10. A GPU device computes the medians of the first seven layers, the processor those of the others.<br>`wavelet` (Wavelets): The surroundings as a weighted mean at each scale: fast.<br>`median` (Medians): The surroundings as the median of a disc at each scale: fewer rings around stars, far slower. |
| Iterations | `iterations` | | whole number from 1 to 8 | `1` | | How often the treatment is repeated on its own result. Each repetition brings out the structure further; 1 (the default) is usually enough. |
| Invert every second iteration | `inverted_iterations` | Fine tuning | `true` or `false` | `true` | | Used with two or more iterations: every second iteration treats the negative of the image and turns the result back, so that it brings out dark structure where the others bring out bright structure. On by default, since at Overdrive 0 each iteration on the image itself darkens it and each one on its negative brightens it, so that the two kinds take turns rather than darkening it further every time; with one iteration it changes nothing. |
| Overdrive | `overdrive` | | real number from 0 to 1 | `0` | | Makes the effect stronger by keeping less of the brightness of the input: at 0 (the default) the input is scaled by its local contrast, at 1 only the local contrast is left and the image looks like a relief of its structure. |
| Lightness mask | `lightness_mask` | Fine tuning | `true` or `false` | `false` | | Protects the dark parts: the result of each iteration is mixed with what the iteration started from, weighted by its brightness, so that the sky and other dark areas keep their values and their noise while bright areas take the full effect. The brightness is that of the pixel: in RGB the lightness L\* of its colour, the same for its three channels; in Lightness and Intensity the plane treated; in a mono image the sample. Off by default. |
| Midtones balance | `midtones` | | one of `automatic`, `manual`, `none` | `automatic` | | How the brightness is set after each iteration of the treatment, which darkens the image as a whole, before the lightness mask. Automatic (the default) brings the median, usually the sky, back to where it was before the iteration; Manual applies the midtone given below; None leaves the result as dark as the treatment made it.<br>`automatic` (Automatic): A midtone curve that brings the median of each iteration's result back to the median of its input, all channels together.<br>`manual` (Manual): A midtone curve with the midtone given as Midtone, after each iteration.<br>`none` (None): The result as the treatment gives it, usually much darker than the image. |
| Midtone | `midtones_balance` | | real number from 0.001 to 0.999 | `0.5` | `midtones` is `manual` | Used when Midtones balance is Manual: the brightness of the result that becomes middle grey. Values below 0.5 brighten, values above 0.5 darken, and 0.5 (the default) changes nothing. Black and white do not move. |
| Fine ringing correction | `fine_ringing` | Fine tuning | real number from 0 to 1 | `0` | | Evens out how strongly the treatment changed each pixel against its input: pixels it darkened more than most, such as the dark rims it can leave around stars and sharp edges, are brightened, and pixels it darkened less are darkened. Applied after the midtones balance with ten times this strength; if that takes the image out of the range from black to white, the whole image is scaled back into it, which at high values makes it look like its negative. 0 (the default) leaves it out; start with about 0.01. |
| Broad ringing correction | `broad_ringing` | Fine tuning | real number from 0 to 1 | `0` | | Brightens pixels that the treatment left darker than the large-scale brightness of the image around them, such as a dark halo around a bright core: by this value where the result lies furthest below that brightness, not at all where it lies furthest above. Applied after the fine ringing correction; if it takes the image above white, the whole image is scaled back into the range from black to white. 0 (the default) leaves it out. |
| Amount | `amount` | Fine tuning | real number from 0 to 1 | `1` | | How much of the result replaces the image: 1 (the default) the whole result, 0.5 the mean of the image and the result, 0 nothing. |
| Colour | `colour` | | one of `rgb`, `lightness`, `intensity` | `rgb` | | How a colour image is treated. Red, green and blue (the default) treats the three channels together, with one scale for all, which also brings back the colours of a core that the stretch made white; Lightness treats the CIE lightness and keeps a\* and b\*; Intensity treats the mean of the brightest and the darkest channel and keeps hue and saturation. Mono images and images with other than three channels are treated as Red, green and blue is: all channels together, with one scale for all.<br>`rgb` (Red, green and blue): The three channels together, with one scale for all.<br>`lightness` (Lightness): The CIE L\* of each pixel (sRGB, D50 white); a\* and b\* stay.<br>`intensity` (Intensity): The mean of each pixel's brightest and darkest channel; hue and saturation stay. |
| Preserve hue | `preserve_hue` | | `true` or `false` | `false` | `colour` is `rgb` | Used with Red, green and blue: every pixel gets back the hue it had (the hue angle of CIE LCh) with its new lightness and chroma, so that colours do not shift. A grey or white pixel has no hue and stays without colour; a nearly grey one gets little. Off by default. |

<!-- END GENERATED PARAMETERS dynamic_range_compression -->

### Where to start

Start with the defaults and change **Layers** first: a larger number brings out larger structures.
For a stronger effect use two iterations or raise **Overdrive**.

**Wavelets or Medians.** Take Wavelets as a rule. Medians leave a bright star out of its
surroundings once it fills less than half of the disc. The dark rings around stars can then be
shallower, but not everywhere. In a made-up star field in
`tests/dynamic_range_compression_test.cpp`, with 4 to 6 layers, the rings on the sky were 6 to 30
times shallower. On the slope of a bright core they were 3 times shallower with 4 layers, 1.5 times
deeper with 5 and a little shallower with 6: there a star that fills a part of the disc moves the
median along the slope.

**Colour.** Red, green and blue also brings back the colours of a core the stretch has made nearly
white; add **Preserve hue** if hues shift. A core that is grey or pure white in all channels then
stays without colour, and one that is nearly grey gets little (see
[Edge cases](#edge-cases-nan-and-colour)). Lightness and Intensity change one brightness per pixel.
With Lightness, a\* and b\* stay, with Intensity, hue and saturation of HSL, as far as no sample is
clipped.

## Method

1. The planes to treat are made from the image: its channels, or one plane with the lightness or the
   intensity. Samples are clipped to 0 to 1.

   Code: `engine/src/processes/dynamic_range_compression.cpp`, type `Source`, function
   `treatment_of`.

2. For each pixel the distance from white is taken, and it is smoothed step by step, each time over
   larger surroundings. At every scale the process measures how much closer to white the pixel is
   than its surroundings, relative to the distance of the surroundings. The measures are added up.

   Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `detail_sums` and
   `median_detail_sums`.

3. The sums are scaled to 0 to 1 over the whole image, and the image is multiplied by them. Smooth
   areas that are not pure white all get about the same factor. A pixel brighter than its
   surroundings gets a larger one, a darker pixel a smaller one.

   Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `extremes` and
   `pass_value`.

4. The midtones balance makes up for the darkening, and the lightness mask, if it is on, keeps the
   dark parts as they were.

   Code: `engine/src/processes/dynamic_range_compression.cpp`, function `iterate`.

5. Steps 2 to 4 are repeated as often as **Iterations** says, every second time on the negative.

   Code: `engine/src/processes/dynamic_range_compression.cpp`, function `compressed`.

6. The fine ringing correction, then the broad one, act on the result, each if its value is above 0.

   Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `correct_fine` and
   `correct_broad`.

7. The result is mixed with the image by **Amount**, and in a colour image the colour is put back.

   Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `compressed`, `from_lab`,
   `with_hsl_lightness` and `with_hue_of`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $y_0$ | sample of a treated plane before the process, clipped to 0 to 1 |
| $x$ | the same sample after the iterations done so far; $y_0$ at the start |
| $y$ | sample that enters a pass: $x$, or $1 - x$ in a pass on the negative |
| $L$ | number of scales, `layers` |
| $j$ | number of a scale, from 0 to $L - 1$ |
| $c_j$ | distance from white, smoothed $j$ times |
| $t_j$ | relative contrast at scale $j$ |
| $J$ | sum of the relative contrasts of a pixel |
| $N$ | the sum scaled to 0 to 1 |
| $o$ | `overdrive` |
| $z$ | result of a pass before balance and mask |
| $T_m$ | [midtone transfer](../methods/midtone-transfer.md) with the midtone $m$, black point 0 and white point 1 |
| $w$ | weight of the lightness mask |
| $f$, $b$ | `fine_ringing` and `broad_ringing` |
| $d$, $Q$, $q$ | offset, ratio of result to input, and this ratio scaled to 0 to 1 |
| $A$ | how far the result lies above the large-scale brightness, up to a constant |
| $\alpha$ | `amount` |
| $R'$, $G'$, $B'$ | decoded samples of a pixel |
| $X$, $Y$, $Z$ | its CIE XYZ, with the white of D50 at 1 |
| $L^*$, $a^*$, $b^*$, $C^*$, $h$ | lightness, colour axes, chroma and hue angle of CIE |
| $M$, $K$ | largest and smallest of the three samples of a pixel |
| $\ell$, $S$ | lightness and saturation of HSL |
| $g$, $u$ | the share of the chroma that **Preserve hue** leaves, and what it is made of |

All minima and maxima are taken over the whole image and over all planes treated together, unless a
line says otherwise.

### Contrast at one scale

$$
c_0 = 1 - y, \qquad
t_j = \begin{cases}
1 - \dfrac{c_j}{c_{j+1}} & c_{j+1} > 0 \cr
1 & \text{otherwise}
\end{cases}, \qquad
J = \sum_{j=0}^{L-1} t_j
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `start_smoothing`,
`detail_sums`, `start_medians` and `median_detail_sums`.
Starbench's choice: a difference counts relative to the distance from white, so the same difference
counts more the closer to white it lies.

$t_j$ is above 0 where the pixel is closer to white than its surroundings, and below 0 where it is
farther. Inside a pure white area both distances are 0, and $t_j$ is 1. What $J$ measures shows best
for small differences. There $1 - c_j/c_{j+1}$ is about $\ln(c_{j+1}/c_j)$, and in the sum all
distances but the first and the last cancel:

$$
J \approx \ln\frac{c_L}{c_0}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, function `detail_sums`.
Starbench's derivation: from the sum above, with $1 - 1/r \approx \ln r$ for a ratio $r$ near 1.

An example: a filament of 0.98 in surroundings of 0.96 is half as far from white as they are. In the
sky, 0.12 in surroundings of 0.10 is a difference of the same size, but its distance from white is
only 2 % smaller.

### Smoothing

How $c_{j+1}$ is made from $c_j$ is chosen by `smoothing`:

- **Wavelets**: the smoothing of the [starlet
  transform](../methods/starlet-transform.md#smoothing-step-by-step) with the weights
  $(1, 4, 6, 4, 1)/16$ along columns and rows, $2^j$ pixels apart (`smooth`) [S1] [S2].
- **Medians**: the [median over two discs](../methods/multiscale-median.md#the-median-over-a-disc)
  of radius $2^j$, one step of the multiscale median transform (`median_step`) [S3].

Beyond the border the image continues as its mirror image [with the border sample
repeated](../methods/convolution-and-boundaries.md#mirror-with-the-border-sample-repeated).

The kernel of the wavelets is $4 \cdot 2^j + 1$ pixels wide. If it is wider than the shorter side of
the image, there is no smoothing at this scale:

$$
c_{j+1} = 0, \qquad t_j = 1 - \frac{c_j}{10^{-7}}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `kernel_fits` and
`detail_sums`.
Starbench's choice: the code gives no reason.

This term is so large that it outweighs all others, and the result then follows only the large-scale
brightness. For $L$ layers the shorter side therefore needs at least $2^{L+1} + 1$ pixels. Medians
have no such limit.

### One pass

$$
N = \begin{cases}
\dfrac{J - \min J}{\max J - \min J} & \max J > \min J \cr
0 & \text{otherwise}
\end{cases}, \qquad
z = y^{1 - o} N
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `extremes` and `pass_value`.
Starbench's choice: large-scale brightness is scaled down as a whole and not bent by a tone curve,
while structure gains contrast.

In smooth areas that are not pure white, $J$ is about 0, so they all get about the factor
$-\min J/(\max J - \min J)$. With $o = 0$ the image is multiplied by $N$, which never brightens.
With $o = 1$ the input drops out, and only $N$ is left, a relief of the structure.

### Midtones balance and lightness mask

$$
y_{\text{new}} = y + w \thinspace (T_m(z) - y), \qquad w = \begin{cases}
1 & \text{lightness mask off} \cr
L^*/100 & \text{on, red, green and blue together} \cr
y & \text{on, otherwise}
\end{cases}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `iterate`, `balanced`,
`lightness_weighted` and `lightness_weights`.
Source: [S4] for $T_m$, through `engine/src/processes/midtone_transfer.h`; the mask is Starbench's
choice: dark parts keep their values, and a pixel is protected by its lightness, not each channel by
its own value.

$L^*$ is that of the pixel that enters the pass, as in the section on colour below. The midtone $m$
depends on `midtones`:

- **Automatic**: the median of $z$ is brought to the median of $y$, both over all planes together.
  The formula for $m$ is on the page [Midtone
  transfer](../methods/midtone-transfer.md#the-midtone-for-a-target). The median is mostly the sky,
  so the sky keeps its brightness. If one of the two medians is not between 0 and 1, the balance is
  left out.
- **Manual**: $m$ is `midtones_balance`.
- **None**: $T_m(z)$ is $z$.

### Iterations

$$
x_{\text{new}} = \begin{cases}
1 - y_{\text{new}}, \quad y = 1 - x & \text{pass 2, 4, 6, 8 with inverted iterations} \cr
y_{\text{new}}, \quad y = x & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `compressed` and `iterate`.
Starbench's choice: with $o = 0$ a pass darkens and one on the negative brightens; in turn they
bring out bright and dark structure alike.

`iterations` is the number of passes and `inverted_iterations` the switch. Every pass measures $J$,
the extremes and the medians anew.

### Ringing corrections

The fine correction compares result and input at each pixel. Pixels that were darkened more than
most are raised, the others are lowered:

$$
d = \min x + 0.001, \qquad Q = \frac{x + d}{y_0 + d}, \qquad
q = \frac{Q - \min Q}{\max Q - \min Q}
$$

$$
x_{\text{new}} = x - 10 f \left(q - \mathrm{med} \thinspace q\right)
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `correct_fine` and
`upper_median`.
Starbench's choice: the dark rims next to stars and sharp edges are filled; the offset keeps the
ratio above 0.

The median is taken in each plane by itself, as the [upper of the two middle
values](../methods/robust-statistics.md#median-one-of-the-two-middle-values). If all $Q$ are equal,
nothing is done.

The broad correction compares the result with the smoothed input. $c_k$ are here the distances from
white of $y_0$, smoothed $k$ times as above:

$$
A = 3x + c_{L-1} + c_L + c_{L+1}, \qquad
x_{\text{new}} = x + b \left(1 - \frac{A - \min A}{\max A - \min A}\right)
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `coarse_sums`,
`median_coarse_sums` and `correct_broad`.
Starbench's choice: pixels left furthest below the large-scale brightness, such as a dark halo
around a core, gain $b$, those furthest above it nothing.

Each $c_k$ is 1 less the smoothed input. So $A$ is, up to a constant, three times the distance of
the result from the mean of the input smoothed $L - 1$, $L$ and $L + 1$ times. With Wavelets, a
smoothing whose last kernel is wider than the shorter side of the image is left out of $A$. If all
$A$ are equal, every pixel gains $b$.

After each correction the image is checked. If a sample lies below 0 or above 1, all are scaled:

$$
x_{\text{new}} = \frac{x - \min x}{\max x - \min x}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, function `into_range`.
Starbench's choice: the code gives no reason.

A strong correction therefore changes the brightness of the whole image. If all samples are equal,
they are clipped to 0 to 1 instead.

### Amount

$$
x_{\text{new}} = \alpha x + (1 - \alpha) y_0
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, function `compressed`.
Starbench's choice: the code gives no reason.

### Colour

With **Red, green and blue** the three channels are three planes with one scale and one median.

With **Lightness** the treated plane is $L^*/100$. The [formulas of CIE
L\*a\*b\*](../methods/colour-spaces.md#cie-lab-and-lch) and the decoding of the samples are the
usual ones, but the white is D50 and not the D65 of that page, so the lightness differs a little
from the one there:

$$
X = \frac{0.4360747 R' + 0.3850649 G' + 0.1430804 B'}{0.9642200}, \qquad
Y = 0.2225045 R' + 0.7168786 G' + 0.0606169 B'
$$

$$
Z = \frac{0.0139322 R' + 0.0971045 G' + 0.7141733 B'}{0.8252100}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, function `to_lab`.
Source: [S5] for CIE L\*a\*b\*, [S6] for the transfer function, [S7] for the white, [S8] for the
adaptation to it and [S9] for the numbers.

The divisors are the sums of the rows, so white is at 1. The new $L^*$ goes back with the old $a^*$
and $b^*$.

With **Intensity** the treated plane is the lightness of HSL. Hue and saturation of HSL are kept:

$$
\ell = \frac{M + K}{2}, \qquad
S = \begin{cases}
\dfrac{M - K}{M + K} & \ell \le 0.5 \cr
\dfrac{M - K}{2 - M - K} & \text{otherwise}
\end{cases}
$$

$$
M_{\text{new}} = \begin{cases}
\ell_{\text{new}} (1 + S) & \ell_{\text{new}} \le 0.5 \cr
\ell_{\text{new}} + S - \ell_{\text{new}} S & \text{otherwise}
\end{cases}, \qquad
K_{\text{new}} = 2 \ell_{\text{new}} - M_{\text{new}}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, functions `hsl_lightness` and
`with_hsl_lightness`.
Source: [S10], whose double cone has this height; (max + min) / 2 follows from its geometry.

Each channel keeps its place between the smallest and the largest, which keeps the hue. A grey has
$S = 0$.

With **Preserve hue** the pixel of the result keeps its $L^*$ and gets the hue angle $h$ of the
image before. It keeps its $C^*$ as well, times a weight $g$, which is 1 for every pixel that is not
nearly grey:

$$
a^*_{\text{new}} = g C^* \cos h, \qquad b^*_{\text{new}} = g C^* \sin h
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, function `with_hue_of`.
Source: [S5] for chroma and hue angle.

A grey pixel has no hue angle, and close to grey the angle is that of the rounding or the noise. So
the colour is faded in with $M - K$, the distance of the pixel's largest from its smallest sample
before:

$$
g = u^2 (3 - 2 u), \qquad u = \frac{(M - K) - 2^{-20}}{2^{-8} - 2^{-20}} \text{ limited to 0 to 1}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, function `hue_weight`.
Starbench's choice: up to $2^{-20}$, about a sixteenth of a step of a 16-bit image, a pixel counts as
grey and stays without colour. This lies above the rounding of 32-bit samples. From $2^{-8}$ on it
keeps the whole chroma. This is 256 steps of a 16-bit image and just less than one step of an 8-bit
image. The table shows how far the hue angle turns, in degrees, measured on made-up pixels with random
hues.

| $M - K$ in steps of a 16-bit image | One sample wrong by one step: largest | Noise of 16 steps in each sample: median | $g$ |
|---|---|---|---|
| 1 | 142 | 86 | 0.00004 |
| 4 | 27 | 76 | 0.0007 |
| 16 | 7 | 43 | 0.011 |
| 64 | 1.7 | 12 | 0.16 |
| 128 | 0.9 | 6 | 0.50 |
| 256 | 0.4 | 3 | 1 |

CPU and GPU device compare the same two samples, so they take the same pixels as grey.

After these three the samples are clipped to 0 to 1.

## Edge cases, NaN and colour

- **NaN and infinite samples** keep their values and do not affect the others. The smoothing [leaves
  them out](../methods/convolution-and-boundaries.md#samples-without-a-value), and they do not count
  for extremes and medians. With Lightness and Intensity this holds for the whole pixel if one of
  its samples has no value. With Red, green and blue the other channels of the pixel are treated;
  the lightness mask then weights them by their own values, and **Preserve hue** leaves the pixel
  out.
- **Samples lost on the way**: with the midtones balance, rounding can leave a few samples without a value
  after an iteration. With **Overdrive** between 0 and 1 and two or more iterations these are pure white or
  black areas. In an almost black image the automatic midtone can round to 1, and the brightest results of
  an iteration are lost. Such a sample is treated like one without a value from there on, and keeps the
  value it had in the image.
- **Values outside 0 to 1** are clipped first, also with **Amount** at 0. An image kept in data
  numbers (more than half of the finite samples of a channel above 1) is refused with a message. As
  an adjustment layer the process takes what lies below it as it is, and clips it.
- **Pure white areas**: in the middle of a white area that is wider than the reach of all scales,
  every $t_j$ is 1. $J$ is then $L$, the largest value it can have, and $N$ is 1. The pass leaves
  the area white, without structure, and scales the rest of the image down more than it would
  without such an area. A core below white cannot reach this value, so keep it below white in the
  stretch.
- **Grey and white pixels with Preserve hue**: they have no hue angle and stay without colour, also
  where the treatment would give them one because their channels have different surroundings. Leave
  the switch off if a core that the stretch made white should get its colour back.
- **Nearly grey pixels with Preserve hue**: they get only a part of the chroma, so that the noise of a
  bright core does not colour it. This also takes colour from pixels whose faint colour is real: half
  of it where the brightest and the darkest sample are 0.002 apart. From 0.0039 on, nothing is taken
  away. Noise that is stronger than this still chooses the hue of a grey area. An 8-bit image has no
  colour fainter than that, so in it one step of noise is enough.
- **A flat image** has the same $J$ everywhere, so $N$ is 0 and one pass makes it black, unless
  **Lightness mask** or **Amount** keeps a part of it. The median of $z$ is then 0, so the automatic
  balance is left out.
- **A shorter side below 5 pixels**: with Wavelets no kernel fits, and $N$ is the image stretched
  linearly from its darkest to its brightest sample.
- **Mono images and images of two or more than three channels**: all channels are treated together
  with one scale, and **Colour** and **Preserve hue** have no effect.
- **A part of the image** treated by itself gives another result than the same part of the whole
  image.
- **Selection and mask**: a selection mixes the new sample with the old one by its weight, and a
  pixel outside it keeps its bits. The measuring still takes in the whole image.

## GPU

<!-- BEGIN GENERATED GPU dynamic_range_compression -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 2E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU dynamic_range_compression -->
The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when
the GPU device. Dynamic Range Compression has no fast variant, so previews and kept steps on a GPU
device use the same reference path.

With **Smoothing** set to Medians the result has the bits of the CPU with every setting. A device computes
the medians of radius 1 to 64, those of the first seven layers, and the CPU those of the further ones. The
rest of the process also runs on the device, except with **Overdrive** between 0 and 1, **Lightness**,
**Preserve hue**, or **Lightness mask** with **Red, green and blue**: the device would only come close to the
CPU's bits there, so the CPU computes the rest.

If the image has NaN or infinite samples, or the device has no room for even one channel at a time, the device
computes only the medians of radius 8 to 64, those of the 4th to the 7th layer. With fewer than 4 layers there
is no such median, and the CPU computes everything; with the broad ringing correction, which takes one median
more, this holds for fewer than 3 layers.

What follows is about Wavelets. The CPU computes everything, and the process says so in a message, on
a device without 64-bit floating point that rounds to nearest, or if not even one plane fits into the
memory of the device. The whole process runs on the device if the whole image fits; a colour image of
24 megapixels needs 1.9 GB. If only single planes fit, device and CPU share the work. They also do if an
iteration [loses samples](#edge-cases-nan-and-colour) of an image that had a value everywhere; the run then
starts again and takes longer.

The whole image takes 48 bytes for each pixel of a mono image and 80 for a colour image, or 56 with
**Lightness** or Intensity, and 16 more if there are NaN or infinite samples. That is 1.15 GB for 24
and 2.9 GB for 60 megapixels in mono, 1.9 GB and 4.8 GB in colour. Beyond four channels treated, each
further one takes 4 bytes more for each pixel (`engine/src/processes/dynamic_range_compression.cpp`).

The bound of 2e-7 applies when the whole image is on the device and a step needs a power, a cube
root, the transfer function of sRGB or the hue: with **Overdrive** between 0 and 1, **Lightness**,
**Preserve hue**, or **Lightness mask** with Red, green and blue. Otherwise the result has the bits
of the CPU. `tests/dynamic_range_compression_gpu_test.cpp` checks both.

On synthetic images of 24 megapixels the results had the bits of the CPU with **Overdrive**. With
**Lightness** and **Preserve hue** they were at most 1.5e-8 apart, in at most five samples of 72
million. Single precision throughout would not do. It differed by up to 3e-6 after one iteration on
images with large areas close to white, by 5e-5 after three, and by 6e-4 with **Preserve hue**, ten
layers and two iterations (`engine/src/processes/dynamic_range_compression.cpp`).

## From the command line and Python

- `starbench-cli apply dynamic_range_compression input.xisf output.xisf --layers 5 --iterations 2`;
  see [Command line](../cli.md).
- `starbench.dynamic_range_compression(image, layers=5, iterations=2)`; see [Python](../python.md).
  The image is changed in place.

## Sources

The way the scales are combined and the two ringing corrections follow no publication. The building
blocks are taken from:

- [S1] M. Holschneider, R. Kronland-Martinet, J. Morlet and Ph. Tchamitchian, "A real-time algorithm
  for signal analysis with the help of the wavelet transform", in "Wavelets: Time-Frequency Methods
  and Phase Space", Springer (1989), 286-297. Used for: the smoothing of the wavelets.
- [S2] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
  (2006), chapter 2. Used for: the smoothing of the wavelets.
- [S3] J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The Multiscale
  Approach", Cambridge University Press (1998), chapter 1. Used for: the multiscale median
  transform.
- [S4] Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
  (MTF)", equations 1 and 2, <https://siril.readthedocs.io/en/stable/processing/stretching.html>.
  Used for: the curve of the midtones balance.
- [S5] CIE 15:2004, "Colorimetry", 3rd ed., 8.2.1. Used for: CIE L\*a\*b\*, chroma and hue angle.
- [S6] IEC 61966-2-1 (1999). Used for: the transfer function and the primaries of sRGB.
- [S7] ICC.1:2010. Used for: the white D50 of the profile connection space and, from its Annex E,
  the Bradford transform.
- [S8] K. M. Lam, "Metamerism and colour constancy", PhD thesis, University of Bradford 1985. Used
  for: the Bradford transform.
- [S9] B. Lindbloom, "RGB/XYZ Matrices", http://www.brucelindbloom.com/Eqn_RGB_XYZ_Matrix.html.
  Used for: the matrix to seven decimals.
- [S10] G. H. Joblove and D. Greenberg, "Color spaces for computer graphics", Computer Graphics
  12(3) (Proceedings of SIGGRAPH 78), 20-25, p. 22, equation 4 and figure 5. Used for: the
  lightness of HSL as the height in a double cone.

## See also

- [Multiscale median](../methods/multiscale-median.md) and
  [Starlet transform](../methods/starlet-transform.md), the two kinds of smoothing
- [Midtone transfer](../methods/midtone-transfer.md), the curve of the midtones balance
- [Curves](curves.md), for brightness and contrast without regard to the surroundings
- [Multiscale Detail](multiscale_detail.md) and [Wavelet Sharpening](wavelet_sharpening.md), to
  strengthen structures of a chosen size
- [Dark Structure Enhancement](dark_structure_enhancement.md), for dust lanes and dark nebulae
