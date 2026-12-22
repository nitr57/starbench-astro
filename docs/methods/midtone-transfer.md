<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Midtone transfer

Used by: [Histogram Stretch](../processes/midtone_stretch.md),
[Auto Stretch](../processes/auto_stretch.md),
[Statistical Stretch](../processes/statistical_stretch.md),
[Balanced Stretch](../processes/balanced_stretch.md),
[Star Stretch](../processes/star_stretch.md),
[Masked Stretch](../processes/masked_stretch.md),
[Detail-Preserving Stretch](../processes/detail_preserving_stretch.md),
[Generalised Hyperbolic Stretch](../processes/generalised_hyperbolic_stretch.md),
[Dynamic Range Compression](../processes/dynamic_range_compression.md),
[LRGB Combination](../processes/lrgb_combination.md),
[Range Selection](../processes/brightness_selection.md),
[Display Stretch](../procedures/display_stretch.md),
[Frame Review](../procedures/frame_review.md),
[Star Measurement and Aberration Inspector](../procedures/star_measurement.md),
[Combine Channels, Split Channels, Extract Luminance](../procedures/channels.md)

The midtone transfer function is a smooth curve that keeps black and white in place and moves one
chosen brightness, the midtone, to middle grey. The stretches and the display stretch share it, so
that the same settings give the same picture in each of them.

## Symbols

| Symbol | Meaning |
|---|---|
| $v$ | a sample of the image; 0 is black and 1 is white |
| $b$ | black point: samples at or below it become 0 |
| $w$ | white point: samples at or above it become 1; $b < w$ |
| $m$ | midtone: the value of $x$ that becomes 1/2; $0 < m < 1$ |
| $x$ | the value the curve is applied to: the sample after black and white point, from 0 to 1. Only the continued form takes values outside 0 to 1 |
| $f(x)$ | the midtone transfer function |
| $t$ | target: the value $f(x)$ is to have |
| $p$, $q$ | distance of the sample from the black point and from the white point |
| $E$ | exponent of the white point in the kernel: $2^{E - 1} \le w < 2^E$ |
| $l$, $h$ | ends of the range expansion of a display function; $l \le 0$, $h \ge 1$ |
| $z$ | the value shown on the screen, from 0 to 1 |
| $D$ | factor of the hyperbolic curves, at least 0; the parameter Stretch factor (`stretch_factor`) is $\ln(D + 1)$ |
| $s$ | distance from the symmetry point of the hyperbolic curves, at least 0 |
| $G(s)$ | base function of the hyperbolic curves |
| $k$ | slope of the curve of Star Stretch at black, at least 1 |
| $\sigma$ | semi-saturation: the value of $x$ at which the curve reaches $(1 + \sigma)/2$ |
| $u$ | $2^{-24}$, the largest relative rounding error of a 32-bit float |

## Black point, white point and curve

First the range from the black point to the white point is spread over 0 to 1. What lies outside it
is clipped.

$$
x = \begin{cases}
0 & v \le b \cr
\min\left((v - b) \cdot \dfrac{1}{w - b}, 1\right) & b < v < w \cr
1 & v \ge w
\end{cases}
$$

Code: `engine/src/processes/midtone_transfer.h`, type `MidtoneTransfer`, function `unrounded`.
Source: [S1].

Then the curve is applied.

$$
f(x) = \frac{(m - 1)x}{(2m - 1)x - m}
$$

Code: `engine/src/processes/midtone_transfer.h`, type `MidtoneTransfer`, function `unrounded`.
Source: [S1].

The curve has $f(0) = 0$, $f(1) = 1$ and $f(m) = 1/2$. A midtone below 1/2 brightens, one above 1/2
darkens, and $m = 1/2$ leaves $x$ as it is. The curve rises everywhere; its slope is $(1 - m)/m$ at
black and $m/(1 - m)$ at white, so a small midtone gives faint detail much contrast and bright
detail little. From 0 to 1 the denominator lies between $-m$ and $m - 1$ and is never 0.

`MidtoneTransfer` is the reference for every other form that has a black and a white point. The
function `apply_transfers` in the same file applies one transfer per channel to an image.

## The midtone for a target

The automatic stretches know a brightness $x$, such as that of the sky background, and the
brightness $t$ it is to get. Setting $f(x) = t$ and collecting the terms with $m$ gives
$m(x + t - 2tx) = x(1 - t)$, and so the midtone:

$$
m = \frac{x(1 - t)}{x(1 - t) + t(1 - x)}
$$

Code: `engine/src/processes/midtone_transfer.h`, function `midtone_for`.
Starbench's derivation: from the curve above, set equal to $t$ and solved for $m$.

It needs $0 < x < 1$ and $0 < t < 1$. Both terms of the denominator are then above 0, so $m$ lies
between 0 and 1. For $x < t$ the midtone is below 1/2 and the curve brightens. For $x = t$ it is
1/2.

Auto Stretch, Statistical Stretch, Balanced Stretch, Detail-Preserving Stretch and the automatic
display stretch find their midtone this way, and Dynamic Range Compression finds that of its
automatic balance. Masked Stretch applies the curve many times and has no closed form for its
midtone; it searches for it by bisection (`step_midtone_for` in
`engine/src/processes/masked_stretch.cpp`).

## The form of the GPU kernel

The kernel computes in 32-bit floating point. There the denominator above would lose digits where
its two terms nearly cancel. Multiplying numerator and denominator by $-1$ and sorting the terms
gives a denominator whose two terms are both positive:
$f(x) = (1 - m)x / ((1 - m)x + m(1 - x))$. With the distances $p = v - b$ and $q = w - v$,
$x = p/(w - b)$ and $1 - x = q/(w - b)$. Multiplying both sides of the fraction by $w - b$ makes
that factor drop out:

$$
f = \frac{(1 - m)p}{(1 - m)p + mq}
$$

Code: `engine/src/processes/midtone_transfer.comp`, function `transfer`;
`engine/src/processes/midtone_transfer.cpp`, function `kernel_parameters`.
Starbench's derivation: from the curve above, by the two multiplications just described.

The kernel computes $p$ and $q$ as 64-bit integers, in units of $2^{E - 64}$, and converts each to a
float with one rounding. The result is limited to 0 to 1. Two cases are simpler:

- For $m = 1/2$ the result is $p$ times the reciprocal of $w - b$.
- For $b = 0$, $m = 1/2$ and $w = 1$ the bits of samples between 0 and 1 are kept.

## On the screen

The display stretch applies the reference curve to what is drawn and leaves the samples of the image
alone. A display function stored in an XISF file can also hold a range expansion, which is applied
to the curve before it is rounded:

$$
z = \frac{f(x) - l}{h - l}
$$

Code: `engine/src/display/display.cpp`, type `ChannelTransfer`.
Source: [S2], through the type `DisplayFunction` in `engine/include/starbench/image.h`.

The display stretches Starbench suggests or lets you set by hand have $l = 0$ and $h = 1$. The shown
value is then exactly $f(x)$, the value the stretch as a process gives.

The automatic transfers come from `suggest_display_transfers` in the same file, for every part of
the program that shows or measures an image as the display stretch shows it. Among them are the
image windows, thumbnails, the pictures of the Aberration Inspector, the previews of the channel
dialogs and of Narrowband Studio, and the comparison of variants. Two selections measure through
them: Range Selection with **Measured on** set to **As shown stretched**, and the Magic Wand with
**As shown**. For an image kept in data numbers the white point is 65535 in place of 1.

## Continued beyond 0 and 1

LRGB Combination applies the curve to the lightness and to the chroma of a colour in CIE L\*a\*b\*.
Here $x$ is the lightness divided by 100 or the chroma divided by 200 (`lrgb_lightness_transfer` and
`lrgb_chroma_factor` in `engine/src/channels/lrgb.h`), and it can lie outside 0 to 1. There is no
black or white point. Beyond the ends the curve goes on along its tangents, so that nothing is
clipped and the curve still rises everywhere:

$$
f(x) = \begin{cases}
x\dfrac{1 - m}{m} & x < 0 \cr
\dfrac{(m - 1)x}{(2m - 1)x - m} & 0 \le x \le 1 \cr
1 + (x - 1)\dfrac{m}{1 - m} & x > 1
\end{cases}
$$

Code: `engine/src/channels/lrgb.h`, function `midtones_balance`.
Starbench's choice: the tangents keep the curve defined, continuous and rising beyond both ends; the
part from 0 to 1 is the function above.

For $m = 1/2$ the value is returned unchanged, bit for bit.

## By the factor of the hyperbolic curves

Generalised Hyperbolic Stretch offers the curve as one of its base functions, set by a factor $D$ in
place of the midtone. The parameter Stretch factor (`stretch_factor`) is not $D$ but $\ln(D + 1)$,
so $D = e^{\text{stretch factor}} - 1$.

$$
G(s) = \frac{(2D + 1)s}{1 + 2D \thinspace s}
$$

Code: `engine/src/processes/hyperbolic_curve.h`, type `HyperbolicCurve`, function `base`.
Source: [S3].

This is $f(s)$ with $m = 1/(2(D + 1))$: inserting it and multiplying numerator and denominator by
$-2(D + 1)$ turns $m - 1$ into $2D + 1$, $2m - 1$ into $2D$ and $-m$ into 1. The process mirrors
$G$ at its symmetry point and continues it by straight lines, as its own page describes. With the
symmetry point and the shadow protection at 0 and the highlight protection at 1, the whole curve is
the midtone transfer function.

This is the only form for which the code also holds the inverse, which takes a result back to the
sample:

$$
s = \frac{G}{(2D + 1) - 2D \thinspace G}
$$

Code: `engine/src/processes/hyperbolic_curve.h`, type `HyperbolicCurve`, function `inverse_base`.
Source: [S3].

Where the denominator is not above 0, no $s$ gives this $G$, and the function returns infinity.

## By the slope at black

Star Stretch sets the curve by its slope $k$ at black, a power of 3:

$$
f(x) = \frac{kx}{kx + (1 - x)}
$$

Code: `engine/src/processes/star_stretch.cpp`, type `StarCurve`;
`engine/src/processes/star_stretch.comp`, function `curve`.
Source: [S4].

This is the curve with $m = 1/(k + 1)$: inserting it into $(1 - m)x / ((1 - m)x + m(1 - x))$
and multiplying numerator and denominator by $k + 1$ turns $1 - m$ into $k$ and $m$ into 1. Where
neither the hardness nor the colour keeping of the process changes it, the process runs
`MidtoneTransfer` with $b = 0$ and $w = 1$, and on a GPU device the kernel above.

## By a semi-saturation

Detail-Preserving Stretch writes the curve with $\sigma = m/(1 - 2m)$, for $m < 1/2$. Dividing
numerator and denominator of $(1 - m)x / ((1 - 2m)x + m)$ by $1 - 2m$ turns $1 - m$ into
$1 + \sigma$ and $m$ into $\sigma$:

$$
f(x) = \frac{x(1 + \sigma)}{x + \sigma}
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `response`;
`engine/src/processes/detail_preserving_stretch.comp`, function `response`.
Source: [S5] for $x/(x + \sigma)$; the factor $1 + \sigma$ is Starbench's choice: it keeps white at
1.

In this form one number sets the curve, and the process gives each pixel a $\sigma$ of its own that
follows the brightness of its surroundings. For $x = 0$ the function returns 0.

## Repeated in other processes

Two processes hold the curve once more, without black and white point, because they apply it to
values in the middle of a longer computation:

- Masked Stretch computes $f(x)$ in every step and mixes it with the value before the step
  (`masked_step` in `engine/src/processes/masked_stretch.cpp`). The black point is applied once
  before the first step, by `masked_normalised` in `engine/src/processes/masked_stretch.h`, by the
  rule of the section on black point, white point and curve with $w = 1$.
- Dynamic Range Compression applies $f(x)$ after each pass as its midtones balance (`balanced` in
  `engine/src/processes/dynamic_range_compression.cpp` and in
  `engine/src/processes/dynamic_range_compression_image.comp`).

Both compute the fraction of the reference with the same terms.

## Edge cases

These hold for `MidtoneTransfer` and its kernel, and so for every page above that uses them:

- NaN stays NaN.
- Samples at or below the black point, minus infinity among them, become 0. Samples at or above the
  white point, plus infinity among them, become 1. This is decided by comparing, before anything is
  divided, so a black point very close to the white point does no harm.
- A black point at or above the white point is not allowed. The processes that let you set both
  refuse it with a message.
- The kernel is made for $0 \le b < w \le 1$ and midtones from $10^{-9}$ to 0.9999. If the midtone
of any channel lies outside that range, the CPU computes the whole image, also when a GPU device is
  chosen (`apply_transfers_on_gpu` in `engine/src/processes/midtone_transfer.cpp`).

The continued form of LRGB Combination clips nothing.

## Accuracy

`MidtoneTransfer` computes in double precision and rounds once to float. For midtones from $10^{-9}$
to 0.9999 its double result is within $10^{-11}$ of the exact curve.

| Kernel | Used by | Agreement with the CPU |
|---|---|---|
| `engine/src/processes/midtone_transfer.comp` | Histogram Stretch, Auto Stretch, Balanced Stretch, Star Stretch with hardness 1 and without colour keeping, Statistical Stretch except with the channels set to luminance (that runs on the CPU) | within 5e-7 |
| `engine/src/processes/star_stretch.comp` | Star Stretch with a hardness other than 1 or with colour keeping | within 5e-7 for the whole process |
| `engine/src/processes/masked_stretch.comp` | Masked Stretch | bit-equal (every NaN counts as equal to every other NaN) |
| `engine/src/processes/masked_stretch_fast.comp` | Masked Stretch, fast variant | within 1e-4 |
| `engine/src/processes/detail_preserving_stretch.comp` | Detail-Preserving Stretch | within 2e-5 for the whole process |
| `engine/src/processes/dynamic_range_compression_image.comp` | Dynamic Range Compression | within 2e-7 for the whole process |

The other forms, those of the display, of LRGB Combination and of Generalised Hyperbolic Stretch,
run on the CPU only.

The bound of the first kernel adds up as follows. The rounded operations of the kernel change the
result by at most $7.5u$, and the reference rounds its result once, by at most $0.5u$. The integers
$p$ and $q$ and the double precision of the reference add less than $2.4 \cdot 10^{-10}$. Together
that is about 4.771e-7, and the processes declare 5e-7. The analysis stands at the top of
`engine/src/processes/midtone_transfer.comp`. `tests/midtone_transfer_gpu_test.cpp` checks the bound
at the smallest and largest midtones, next to the black point and on images with very small values.

## Sources

- [S1] Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
  (MTF)", equations 1 and 2, <https://siril.readthedocs.io/en/stable/processing/stretching.html>.
  Used for: black point, white point and curve.
- [S2] XISF Version 1.0 Specification, revision 2 (version 1.02, October 2026), sections 8.5.6 and
  11.9 (display function). Used for: the range expansion.
- [S3] D. Payne and M. Cranfield, "Generalized Hyperbolic Stretch" (2021 to 2022), documentation of
  version 3.0.4 (2023), section 5 "Transformation equations". Used for: the curve by the
  factor of the hyperbolic curves and its inverse.
- [S4] Franklin Marek, Star Stretch in Seti Astro Suite Pro (GPL-3.0),
  <https://github.com/setiastro/setiastrosuitepro>, read in version 2.2.3. Used for: the curve by
  its slope at black. No code was taken.
- [S5] K. I. Naka and W. A. H. Rushton, J. Physiol. 185, 1966. Used for: the curve by a
  semi-saturation.
