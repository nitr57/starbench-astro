<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Colour-preserving stretch

Used by: [Arcsinh Stretch](../processes/arcsinh_stretch.md),
[Generalised Hyperbolic Stretch](../processes/generalised_hyperbolic_stretch.md),
[Star Stretch](../processes/star_stretch.md),
[Statistical Stretch](../processes/statistical_stretch.md),
[Detail-Preserving Stretch](../processes/detail_preserving_stretch.md),
[Curves](../processes/curves.md),
[LRGB Combination](../processes/lrgb_combination.md)

A stretch that treats red, green and blue each on its own pulls the three channels of a bright pixel
together and turns coloured stars white. A colour-preserving stretch applies the curve to one
brightness per pixel and multiplies all channels of the pixel by the same factor, so that their
ratios, and with them the colour, stay.

The processes above share this idea. They differ in what they take as brightness, in what they do
with a channel that would become brighter than white, and in whether they mix the result with the
stretch of each channel on its own.

## Symbols

| Symbol | Meaning |
|---|---|
| $v_i$ | sample of channel $i$ of a pixel; 0 is black and 1 is white |
| $x_i$ | the value of channel $i$ that enters the stretch, after the black point where the process has one |
| $n$ | number of channels of the pixel that have a value |
| $w_i$ | weight of channel $i$ in the brightness |
| $I$ | brightness of the pixel before the stretch |
| $f$ | the curve of the process |
| $L$ | brightness after the stretch, $f(I)$ |
| $k$ | the common factor of the channels |
| $y_i$ | channel $i$ after the common factor |
| $z_i$ | channel $i$ after the rule for colours beyond white |
| $r_i$ | channel $i$ of the result |
| $M$, $m$ | largest and smallest of the $y_i$ of the pixel |
| $W$ | the white a channel may not exceed; 1 except in Curves |
| $h$ | weight with which highlights turn white, from 0 to 1 |
| $p$ | whitening power, the parameter `whitening_power` of Arcsinh Stretch |
| $g$ | share of the colour-preserving result in the mix, from 0 to 1 |
| $c$ | the parameter `colour_keeping` |
| $d$ | the parameter `shadow_falloff` |
| $s$ | the parameter `colour_saturation` of Detail-Preserving Stretch |
| $\lambda$ | factor of the distance from grey, from 0 to 1 |

## Which process does what

| Process | Setting | Brightness $I$ | A channel beyond white | Mix with each channel alone |
|---|---|---|---|---|
| Arcsinh Stretch | **Keep colour** (`keep_colour`) on | mean of the channels, or luminance (`brightness`) | divide by the brightest channel; before that, highlights can turn white | yes, `colour_keeping` and `shadow_falloff` |
| Generalised Hyperbolic Stretch | **Keep colour** (`keep_colour`) on | mean of the channels | divide by the brightest channel | no |
| Star Stretch | **Colour keeping** (`colour_keeping`) above 0 | mean of the channels | move towards grey | yes, `colour_keeping` and `shadow_falloff` |
| Statistical Stretch | **Channels** (`channels`) set to luminance | luminance | divide by the brightest channel | yes, `colour_keeping` |
| Detail-Preserving Stretch | always, for two channels or more | luminance with three channels, mean with another number | move towards grey | no |
| Curves | the curve of the luminance | luminance | move towards grey | no |
| LRGB Combination | the method by the luminance ratio | luminance | move towards grey, if the result is to stay from 0 to 1 | no |

Masked Stretch is not in the table. Its protection gives all channels of a pixel the same weight,
but each channel still goes through the curve on its own, so the ratios change.

## The brightness

The mean of the channels weighs red, green and blue alike:

$$
I = \frac{1}{n}\sum_i x_i
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, function `brightness`;
`engine/src/processes/generalised_hyperbolic_stretch.cpp`, function `stretch_keeping_colour`;
`engine/src/processes/star_stretch.cpp`, function `stretch_keeping_colour`.
Source: [S1] for Arcsinh Stretch and Generalised Hyperbolic Stretch; the mean in Star Stretch is
Starbench's choice: it counts every channel alike and works for any number of channels.

The luminance weighs them as the eye does, with $w_1 = 0.2126$ for red, $w_2 = 0.7152$ for green and
$w_3 = 0.0722$ for blue. These weights add up to 1.

$$
I = w_1 x_1 + w_2 x_2 + w_3 x_3
$$

Code: `engine/src/processes/statistical_stretch.cpp`, function `kept_colour`;
`engine/src/processes/curves.cpp`, function `colour_pixel`;
`engine/src/processes/detail_preserving_stretch.cpp`, function `brightness_of`.
Source: [S2].

Arcsinh Stretch computes this sum too if **Brightness** (`brightness`) is set to luminance and the
image has three channels. It divides the sum by the weights of the channels that have a value.

What $x_i$ is depends on the process:

- Arcsinh Stretch subtracts the black point $b$ (`black_point`) and spreads the rest:
  $x_i = \max(0, (v_i - b)/(1 - b))$.
- Detail-Preserving Stretch subtracts an offset $o_i$ per channel, which makes the sky grey and is 0
  with **Neutral background** off, and then its black point $b$. It spreads the rest:
  $x_i = (v_i - o_i - b)/(1 - b)$. It limits $I$, not $x_i$, to 0 to 1 before the curve. Its
  curve also depends on the surroundings of the pixel.
- Star Stretch limits the sample to 0 to 1.
- Generalised Hyperbolic Stretch takes the sample as it is. If single channels have a stretch of their
  own, it takes the result of that, except when it undoes a stretch.
- Curves takes the sample as the curves before this one in the same step leave it.
- Statistical Stretch and LRGB Combination take the sample as it is. In Statistical Stretch the black
  point is part of the curve $f$.

## One factor for all channels

$$
k = \frac{f(I)}{I}, \qquad y_i = k \thinspace x_i
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, function `factor`;
`engine/src/processes/generalised_hyperbolic_stretch.cpp`, function `stretch_keeping_colour`;
`engine/src/processes/star_stretch.cpp`, function `stretch_keeping_colour`;
`engine/src/processes/statistical_stretch.cpp`, function `kept_colour`;
`engine/src/processes/detail_preserving_stretch.cpp`, function `finish_tile`;
`engine/src/processes/curves.cpp`, function `colour_pixel`.
Source: [S1] for Arcsinh Stretch, Generalised Hyperbolic Stretch and Detail-Preserving Stretch, [S5]
for Statistical Stretch; the factor in Star Stretch and Curves is Starbench's choice: it keeps the
ratios of the channels, and with them hue and saturation.

The ratio $y_i / y_j = x_i / x_j$ does not depend on the curve. Because the brightness is a weighted
mean, the brightness of the result is $kI = f(I) = L$: the pixel is as bright as the curve says, as
long as no channel passes white. The next sections deal with the pixels where one does.

Statistical Stretch and Detail-Preserving Stretch raise a channel that would come out negative to 0.

## Beyond white: divide by the brightest channel

In a strongly coloured bright pixel the brightest channel can pass 1 while the brightness is still
below 1. The first rule divides the whole pixel by that channel:

$$
z_i = \frac{y_i}{\max(1, M)}
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, function `stretch_keeping_colour`;
`engine/src/processes/generalised_hyperbolic_stretch.cpp`, function `stretch_keeping_colour`;
`engine/src/processes/statistical_stretch.cpp`, function `kept_colour`.
Source: [S1] for Arcsinh Stretch and Generalised Hyperbolic Stretch, [S5] for Statistical Stretch.

The ratios of the channels stay exactly as they were. The pixel becomes darker than $L$, by the
factor $1/M$. In a star whose colour is the same everywhere, every pixel beyond this point gets the
same value, so its core becomes an even disc.

## Beyond white: move towards grey

The second rule keeps the brightness and gives up saturation. The channels move towards the grey of
brightness $L$, all by the same share, until the brightest one is white:

$$
z_i = L + \frac{W - L}{M - L}(y_i - L) \qquad \text{for } M > W
$$

Code: `engine/src/processes/star_stretch.cpp`, function `stretch_keeping_colour`;
`engine/src/processes/curves.cpp`, function `colour_pixel`.
Starbench's choice: it keeps the brightness the curve asks for and the hue, and a star keeps its
profile instead of becoming a disc.

The factor follows from the demand that the brightest channel ends at $W$: setting $y_i = M$ gives
$z_i = W$. The weighted mean of the $y_i$ is $L$, so the weighted mean of the differences $y_i - L$ is
0, and the brightness of the result is again $L$.

In Star Stretch $W = 1$. In Curves $W = \max(1, x_1, x_2, x_3)$, so that a pixel that was brighter
than white before is not cut, and the rule applies only where $L \le W$.

Detail-Preserving Stretch joins this rule with a control of the saturation. It takes $L$ anew as the
brightness of the $y_i$, scales the distance from grey by $s$, and then brings back what leaves the
range at either end:

$$
u_i = L + s(y_i - L)
$$

$$
\lambda = \min\left(1, \frac{1 - L}{\max_i u_i - L}, \frac{L}{L - \min_i u_i}\right), \qquad
z_i = L + \lambda(u_i - L)
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `finish_tile`.
Starbench's choice: highlights turn white instead of changing their hue; $s$ sets the saturation
without changing the brightness.

Here $u_i$ is channel $i$ after the saturation. The second term of the minimum counts only where a
$u_i$ is above 1, the third only where one is below 0. $\lambda$ is never below 0, and each $z_i$ is
cut to the range 0 to 1, so a pixel with $L$ above 1 becomes white. With $s = 1$ the saturation
stays, 0 gives a grey image, and values above 1 strengthen the colours.

LRGB Combination multiplies the colour by the ratio of the new luminance to the old one and uses the
rule `move_into_range`, which [Colour spaces](colour-spaces.md) describes.

## Highlights that turn white

With **Highlights** (`highlights`) set to **Turn white**, Arcsinh Stretch lets the colour fade as the
pixel approaches white, before it divides by the brightest channel:

$$
h = \min(L, 1)^p, \qquad y_i' = (1 - h) \thinspace y_i + h L
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, function `stretch_keeping_colour`.
Source: [S3].

At $L = 1$ the pixel is white. A large $p$ confines the change to the brightest parts; a small one
lets it begin earlier. The $y_i'$ then take the place of the $y_i$ in the division.

## Mixing with the stretch of each channel

In the dark sky the colour of a pixel is mostly noise, and a common factor lifts that noise with
the signal. Three processes can therefore mix the colour-preserving result with the stretch of each
channel on its own.

$$
g = c \thinspace \min(L, 1)^d, \qquad r_i = g z_i + (1 - g) \thinspace f(\min(x_i, 1))
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, function `stretch_keeping_colour`;
`engine/src/processes/star_stretch.cpp`, function `stretch_keeping_colour`.
Source: [S3] for Arcsinh Stretch, [S4] for Star Stretch.

With $c = 1$ and $d = 0$ the result is the colour-preserving one, with $c = 0$ that of each channel
alone. A falloff $d$ above 0 lowers the share in dark pixels and leaves it near $c$ in bright ones.

Statistical Stretch has no falloff. Its second part is the linked stretch $f_i$, whose curve is the
same for all channels and is measured from the channels, not from the luminance:

$$
r_i = (1 - c) \thinspace f_i(v_i) + c \thinspace z_i
$$

Code: `engine/src/processes/statistical_stretch.cpp`, function `stretch_keeping_colour`.
Source: [S5].

## Which rule to take when

- To keep the colour of stars and bright cores as exactly as possible, take a process that divides
  by the brightest channel: Arcsinh Stretch or Generalised Hyperbolic Stretch with **Keep colour**, or
  Statistical Stretch on the luminance. Very bright coloured parts come out somewhat darker and
  flatter.
- To keep the profile of stars and the brightness the curve gives, take one that moves towards grey:
  Star Stretch with **Colour keeping**, the luminance curve of Curves, or Detail-Preserving Stretch.
  Very bright coloured parts come out paler.
- If saturated cores show odd colours, let the highlights turn white in Arcsinh Stretch. In a core
  where all channels were cut off by the camera the measured ratio is no longer the colour of the
  star.
- If the sky shows colour noise after the stretch, raise **Shadow falloff** or lower
  **Colour keeping**.
- To treat all channels alike without regard to colour, switch the colour setting off. Bright
  colours then pale.

## Edge cases

- **A black pixel stays black.** Where $I$ is 0, Arcsinh Stretch, Star Stretch and
  Detail-Preserving Stretch set the factor to 0, or the pixel to black. In Statistical Stretch the
  colour-preserving part is 0 where the luminance is at or below its black point; the share $1 - c$ of
  the linked stretch remains.
- **No brightness above 0.** Generalised Hyperbolic Stretch stretches the channels of such a pixel
  each on its own. Curves adds $f(I) - I$ to all three channels. LRGB Combination gives the grey of
  the new luminance.
- **NaN.** In the processes that take the mean, a channel without a value stays NaN and is left out
  of $I$ and of $M$, so the other channels still get a defined result. In Statistical Stretch such a
  pixel gets the linked stretch, in Curves and Detail-Preserving Stretch each of its samples goes
  through the curve alone, and in LRGB Combination all three channels become NaN.
- **Infinities.** Arcsinh Stretch counts plus infinity as the largest number a 32-bit float holds and
  Star Stretch as 1. In Generalised Hyperbolic Stretch, Statistical Stretch, Curves and
  Detail-Preserving Stretch the channels of a pixel with an infinite sample are stretched without the
  common factor.
- **One channel.** With one channel both ways of stretching are the same.
- **Two channels, or more than three.** The mean takes all channels. Curves sends every channel through
  the curve of the luminance on its own. Statistical Stretch gives an image of two channels, and the
  channels after the third, the linked stretch.

## Accuracy

All forms are computed in double precision and rounded once to a 32-bit float at the end. In
Statistical Stretch the luminance is rounded to a float before the curve, as it is when the curve is
measured.

| Process | Agreement of the GPU kernel with the CPU |
|---|---|
| Arcsinh Stretch | within 1.2e-7; an image of more than four channels, or a device without 64-bit floating point, runs on the CPU |
| Star Stretch | within 5e-7; the same two cases run on the CPU |
| Detail-Preserving Stretch | within 2e-5 for the whole process |
| Curves, luminance | bit-equal |
| Generalised Hyperbolic Stretch | CPU only |
| Statistical Stretch on the luminance | CPU only |
| LRGB Combination, luminance ratio | CPU only |

`tests/arcsinh_stretch_test.cpp`, `tests/star_stretch_test.cpp` and
`tests/statistical_stretch_test.cpp` check that the ratios of the channels stay and what happens to
them beyond white. How the two paths relate is described in [GPU exactness](gpu-exactness.md).

## Sources

- [S1] R. Lupton, M. R. Blanton, G. Fekete, D. W. Hogg, W. O'Mullane, A. Szalay, N. Wherry, "Preparing
  Red-Green-Blue Images from CCD Data", PASP 116:133-137 (2004), arXiv astro-ph/0312483, equation 2
  with its intensity $I$, and the rule after it. Used for: the mean as brightness, the common factor,
  the division by the brightest channel.
- [S2] Recommendation ITU-R BT.709-6 (2015), item 3.2. Used for: the weights of the luminance.
- [S3] Riccardo Paterniti, VeraLux HyperMetric Stretch 1.5.2 (GPL-3.0-or-later),
  `VeraLux/VeraLux_HyperMetric_Stretch.py`, <https://gitlab.com/free-astro/siril-scripts>. Used
  for: the highlights that turn white and the mix in Arcsinh Stretch. Written from the description
  of the method, not translated from the script.
- [S4] Riccardo Paterniti, VeraLux StarComposer (GPL-3.0-or-later),
  <https://gitlab.com/free-astro/siril-scripts>, `VeraLux_StarComposer.py`, read in version 2.1.2.
  Used for: the mix in Star Stretch and its weakening in the dark. No code was taken.
- [S5] Franklin Marek, Statistical Stretch in Seti Astro Suite Pro (GPL-3.0),
  <https://github.com/setiastro/setiastrosuitepro>, read in version 2.2.3. Used for: the common
  factor, the division by the brightest channel and the mix with the linked stretch in Statistical
  Stretch. No code was taken.
