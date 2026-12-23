<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Opponent colour

Used by: [Wavelet Sharpening](../processes/wavelet_sharpening.md),
[Unsharp Mask](../processes/unsharp_mask.md),
[Multiscale Detail](../processes/multiscale_detail.md),
[Wavelet Noise Reduction](../processes/wavelet_noise_reduction.md),
[Faint Stars](../processes/faint_stars.md),
[Adaptive Histogram Equalisation](../processes/adaptive_histogram_equalisation.md),
[Noise estimation](noise-estimation.md)

Opponent colour splits a pixel into one value for its brightness and two for its colour: red against
blue, and green against magenta. Processes that sharpen or smooth share it, because brightness and
colour often need different treatment: detail lies mostly in the brightness, and colour noise in the
other two.

The page also describes the rule by which a sharpened brightness is put back into the three
channels, so that bright pixels keep their colour and the colour noise of the dark sky does not grow.

## Symbols

| Symbol | Meaning |
|---|---|
| $R$, $G$, $B$ | samples of the pixel |
| $I_1$ | brightness |
| $I_2$ | red against blue; 0 where red and blue are equal |
| $I_3$ | green against magenta; 0 where green is the mean of red and blue |
| $I_1'$ | brightness after the process has worked on it |
| $\delta$ | change of the brightness, $I_1' - I_1$ |
| $\sigma$ | noise of the sky in $I_1$, as a standard deviation |
| $l$, $h$ | brightness up to which the change is added, and from which it is multiplied |
| $t$ | place of $I_1$ between $l$ and $h$, from 0 to 1 |
| $q$ | share of the multiplied change, from 0 to 1 |
| $C$, $C'$ | one of the three samples before and after |

## The transform

$$
I_1 = \frac{R + G + B}{3}, \qquad I_2 = \frac{R - B}{2}, \qquad I_3 = \frac{2G - R - B}{4}
$$

Code: `engine/src/multiscale/opponent_colour.h`, function `to_opponent`.
Source: [S1].

Solving the three equations for the samples gives the way back:

$$
R = I_1 + I_2 - \frac{2}{3}I_3, \qquad G = I_1 + \frac{4}{3}I_3, \qquad
B = I_1 - I_2 - \frac{2}{3}I_3
$$

Code: `engine/src/multiscale/opponent_colour.h`, function `from_opponent`.
Source: [S1].

A grey pixel has $I_2 = I_3 = 0$. A change of $I_1$ alone changes red, green and blue by the same
amount.

The brightness weighs the three channels alike. That suits linear camera data, whose channels have
no fixed relation to the colours of a screen. The transform is linear, so it can be used on linear
and on stretched images. If the noise of the three channels is independent and equally strong, the
noise of $I_1$ is that of one channel divided by $\sqrt{3}$.

## How the processes use it

| Process and setting | What is treated | How it is put back |
|---|---|---|
| Wavelet Sharpening, **Brightness only** | $I_1$ | by the rule of the next section |
| Unsharp Mask, **Brightness only** | $I_1$ | by the rule of the next section |
| Unsharp Mask, **Each channel** with **Star protection** | nothing | $I_1$ gives the weight of the protection that all three channels share |
| Multiscale Detail, **Brightness** | $I_1$ | by the rule of the next section |
| Multiscale Detail, strengthening with **Hard light** | $I_1$ | by [a rule of its own](../processes/multiscale_detail.md#hard-light) with the share $q$ of the next section; no channel leaves 0 to 1 |
| Multiscale Detail, **Colour** | $I_2$ and $I_3$ | by the way back above; $I_1$ stays |
| Adaptive Histogram Equalisation, **Brightness** | $I_1$ | by the rule of the next section, and no channel is raised above 1 |
| Wavelet Noise Reduction, **Brightness and colour** | $I_1$, $I_2$ and $I_3$, each with its own noise | what was removed is subtracted from each, then the way back |
| Faint Stars | nothing | $I_1$ is only the plane in which stars are looked for |

These settings act on images of three channels. Images with another number of channels are treated
channel by channel. Only Faint Stars differs: it takes the first channel of an image of one or two
channels, and of an image of more than three the first three.

## Putting a new brightness back

Two simple ways exist to give a pixel the brightness $I_1'$. Multiplying all channels by $I_1'/I_1$
keeps their ratios and so the colour. In the dark sky, however, $I_1$ is close to 0 and mostly noise:
a small chance value in the denominator makes the factor very large, and with it the differences
between the channels, which are colour noise. Adding $\delta$ to every channel keeps those
differences as they are, but pales the colour of a bright star.

Starbench therefore adds in the dark, multiplies in the bright, and blends the two in between. The
limits lie at two and six times the noise of the sky:

$$
l = 2\sigma, \qquad h = 6\sigma
$$

Code: `engine/src/multiscale/opponent_colour.h`, type `BrightnessGuard`.
Starbench's choice: close to the noise a ratio would magnify the colour noise; far above it the ratio
keeps the colour.

$$
t = \frac{I_1 - l}{h - l}, \qquad q = t^2(3 - 2t) \qquad \text{for } l < I_1 < h
$$

$$
C' = \begin{cases}
C + \delta & I_1 \le l \text{ or } I_1' \le 0 \cr
C + \delta\left((1 - q) + q\dfrac{C}{I_1}\right) & l < I_1 < h \cr
C\dfrac{I_1'}{I_1} & I_1 \ge h
\end{cases}
$$

Code: `engine/src/multiscale/opponent_colour.h`, functions `ratio_share` and `with_brightness`.
Source: [S2] for the cubic step $q$; the rule is Starbench's choice: the ratio keeps the colour, the sum
keeps colour noise from growing, and the smooth step leaves no visible edge between them.

The middle row contains the other two: $q = 0$ gives $C + \delta$, and $q = 1$ gives
$C + \delta C/I_1 = C I_1'/I_1$. The mean of $\delta C/I_1$ over the three channels is $\delta$, as
the mean of $C$ is $I_1$. So the new pixel has exactly the brightness $I_1'$ in every row.

$\sigma$ is measured in the image by `brightness_noise` in
`engine/src/multiscale/neighbour_noise.cpp`, from the differences of neighbouring pixels;
[Noise estimation](noise-estimation.md) belongs to it.

## Edge cases

- **No measurable noise** ($\sigma = 0$): every pixel with $I_1 > 0$ takes the ratio.
- **A new brightness of 0 or below** is always reached by adding, however bright the pixel was.
- **Multiscale Detail** also adds where the brightness it decomposed, which is rounded to a 32-bit
  float, or that brightness with its change is not above 0.
- **NaN and infinities.** In these settings a pixel with such a sample in any channel takes no part
  in the measurement and the filters and keeps its three samples. The shared weight of Unsharp Mask is
  found without such a pixel too, but there its finite samples are still sharpened.
- Nothing is limited to 0 to 1 by this rule. Adaptive Histogram Equalisation adds a [limit of its
  own](../processes/adaptive_histogram_equalisation.md#colour).

## Accuracy

The transform and the rule are computed in double precision; the results are rounded once to a
32-bit float. The planes the filters work on are rounded to floats as well.

`tests/multiscale_building_blocks_test.cpp` checks the rule. The mean of the new channels meets
$I_1'$ within $10^{-14}$, and the change of a channel runs without a step from the sum to the ratio.
On a synthetic noisy sky at five levels, among them black, the test sharpens with Wavelet Sharpening,
Unsharp Mask and Multiscale Detail: the width of the colour noise grows by at most 10 percent, and
bright stars keep the ratios of their channels. The measured $\sigma$ meets the channel noise divided
by $\sqrt{3}$ within 4 percent there.

| Process | Path on a GPU device |
|---|---|
| Adaptive Histogram Equalisation | bit-equal |
| Unsharp Mask | bit-equal; in addition a fast variant within 1e-4 |
| Wavelet Sharpening | only a fast variant, within 1e-3 |
| Wavelet Noise Reduction | only a fast variant, within 3e-4 |
| Multiscale Detail | CPU only |

A fast variant may exceed its bound in a small share of the samples. In Unsharp Mask that can happen
where the new brightness lies within the bound of 0, because one path then adds and the other
multiplies.
[GPU exactness](gpu-exactness.md) describes the kinds of path.

## Sources

- [S1] Y. Ohta, T. Kanade and T. Sakai, "Color information for region segmentation", Computer Graphics
  and Image Processing 13 (1980), 222-241. Used for: the transform and its inverse.
- [S2] D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2. Used for: the
  cubic step.
