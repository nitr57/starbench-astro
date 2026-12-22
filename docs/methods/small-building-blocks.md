<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Small building blocks

Used by: [Colour Balance](../processes/colour_balance.md),
[Neutral Background](../processes/neutral_background.md),
[Invert](../processes/invert.md),
[Linear Fit](../processes/linear_fit.md),
[Annotation](../processes/annotate.md),
[Star catalogue](../procedures/star_catalogue.md)

This page holds short formulas that several processes and procedures share and that fit into none of
the larger method pages: the rounding of a result to a sample, a factor and an offset for each
channel, and two changes of sky coordinates.

## Symbols

| Symbol | Meaning |
|---|---|
| $v$, $v'$ | a sample before and after |
| $\mathrm{fl}(y)$ | the number $y$ rounded to a 32-bit float |
| $f$, $d$ | factor and offset of a channel |
| $l$, $b$ | galactic longitude and latitude |
| $\alpha$, $\delta$ | right ascension and declination in ICRS, or at the equinox named |
| $\alpha'$, $\delta'$ | the same at the equinox looked for |
| $G$ | rotation from ICRS to galactic coordinates |
| $X$, $Y$, $Z$ | components in ICRS of the vector of length 1 towards a position |
| $B$ | Besselian epoch, such as 1950 |
| $J$ | Julian date of a Besselian epoch |
| $J_0$, $J_1$ | Julian dates of the equinox given and of the one looked for |
| $T$ | time from J2000 to $J_0$, in centuries of 36525 days |
| $t$ | time from $J_0$ to $J_1$, in the same centuries |
| $\zeta$, $z$, $\theta$ | the three angles of precession, in arcseconds |
| $k$ | first term that $\zeta$ and $z$ have in common |
| $p$, $q$, $r$ | components of the rotated vector, before the turn by $z$ |

## Rounding to a sample

Images hold 32-bit floats, and most processes compute in 64-bit numbers. At the end each result is
rounded once, to the nearest float. A result too large for a float becomes infinity with its sign:

$$
\mathrm{fl}(y) = \pm\infty \quad \text{for} \quad \lvert y \rvert \ge 2^{128} - 2^{103}
$$

Code: `engine/src/process/float_result.h`, function `float_result`.
Starbench's derivation: the largest float is $2^{128} - 2^{104}$; from halfway between it and
$2^{128}$ on, IEEE 754 rounds to infinity.

NaN stays NaN. Processes that multiply, divide or add use this function, because their results can
leave the range of a float.

## Factor and offset for each channel

Several corrections are the same for every pixel of a channel: a factor, or a factor and an offset.

$$
v' = \mathrm{fl}(vf + d)
$$

Code: `engine/src/processes/channel_scale.h`, type `ChannelScale`;
`engine/src/processes/channel_scale.comp`, function `main`;
`engine/src/processes/channel_scale_fast.comp`, function `main`.
Starbench's choice: one kernel serves all processes with this step.

| Process | $f$ | $d$ |
|---|---|---|
| Colour Balance | the factor of the channel | none |
| Neutral Background | 1 or the factor found | the offset found or 0 |
| Linear Fit | slope of the line | intercept of the line |
| Invert | $-1$ | 1 |

A channel with $f = 1$ and $d = 0$ is copied. How the numbers are found is described on the pages of
the processes.

## Galactic coordinates

Some catalogues of nebulae give positions by the plane of the Milky Way. A position is written as a
vector of length 1, rotated, and read as an angle again:

$$
\begin{pmatrix} X \cr Y \cr Z \end{pmatrix} = G^{\mathsf{T}}
\begin{pmatrix} \cos b \cos l \cr \cos b \sin l \cr \sin b \end{pmatrix}, \qquad
\alpha = \mathrm{atan2}(Y, X), \qquad
\delta = \mathrm{atan2}\left(Z, \sqrt{X^2 + Y^2}\right)
$$

Code: `engine/src/annotation/sky_frames.cpp`, function `from_galactic`.
Source: [S1].

$X$, $Y$ and $Z$ are the components of the vector in ICRS, and $\mathrm{atan2}(Y, X)$ is the angle
of the point $(X, Y)$ in its proper quadrant. The rotation is

$$
G = \begin{pmatrix}
-0.0548755604 & -0.8734370902 & -0.4838350155 \cr
+0.4941094279 & -0.4448296300 & +0.7469822445 \cr
-0.8676661490 & -0.1980763734 & +0.4559837762
\end{pmatrix}
$$

Code: `engine/src/annotation/sky_frames.cpp`, function `from_galactic`;
`engine/src/catalogue/sky_density.h`, function `relative_sky_density`.
Source: [S1], equation 1.5.11.

Annotation uses it for the catalogues that give galactic positions. The star catalogue goes the
other way, from ICRS to galactic, to estimate how many stars a part of the sky holds
([Star catalogue](../procedures/star_catalogue.md)); it needs only the first and the third row of
$G$, with more digits.

## Precession from old equinoxes

The axis of the Earth turns slowly, and with it the grid of right ascension and declination. Older
catalogues give positions for the grid of 1875 or 1950. Annotation brings them to J2000, and for the
borders of the constellations also back to 1875.

The Julian date of a Besselian epoch is

$$
J = 2415020.31352 + 365.242198781 \thinspace (B - 1900)
$$

Code: `engine/src/annotation/sky_frames.cpp`, function `besselian_epoch_date`.
Source: [S2].

With $T = (J_0 - 2451545)/36525$ and $t = (J_1 - J_0)/36525$ the angles are

$$
\begin{aligned}
k &= 2306.2181 + 1.39656 \thinspace T - 0.000139 \thinspace T^2 \cr
\zeta &= kt + (0.30188 - 0.000344 \thinspace T)t^2 + 0.017998 \thinspace t^3 \cr
z &= kt + (1.09468 + 0.000066 \thinspace T)t^2 + 0.018203 \thinspace t^3 \cr
\theta &= (2004.3109 - 0.85330 \thinspace T - 0.000217 \thinspace T^2)t \cr
&\quad - (0.42665 + 0.000217 \thinspace T)t^2 - 0.041833 \thinspace t^3
\end{aligned}
$$

Code: `engine/src/annotation/sky_frames.cpp`, function `precessed`.
Source: [S3], table 5.

The new position follows from three rotations:

$$
\begin{aligned}
p &= \cos\delta \sin(\alpha + \zeta) \cr
q &= \cos\theta \cos\delta \cos(\alpha + \zeta) - \sin\theta \sin\delta \cr
r &= \sin\theta \cos\delta \cos(\alpha + \zeta) + \cos\theta \sin\delta \cr
\alpha' &= \mathrm{atan2}(p, q) + z, \qquad
\delta' = \mathrm{atan2}\left(r, \sqrt{p^2 + q^2}\right)
\end{aligned}
$$

Code: `engine/src/annotation/sky_frames.cpp`, function `precessed`.
Source: [S4], equation 21.4; $\delta'$ from the arctangent is Starbench's choice: it stays accurate
near the poles.

The result is taken as ICRS. The old grid also differs from ICRS by up to 0.34 arcseconds through
the aberration in its definition and by about half an arcsecond in its zero point. Both are left
out: the catalogues give their positions to a tenth of a minute of time or an arcminute at best.

## Edge cases

- **Infinite samples.** With a factor above 0 an infinite sample stays as it is; a factor below 0
  turns its sign.
- **Right ascension** is brought to the range from 0 to below 360 degrees.
- **At a pole** the right ascension has no meaning; the formulas still give a number.

## Accuracy

| Kernel | Used by | Agreement with the CPU |
|---|---|---|
| `engine/src/processes/channel_scale.comp` | Colour Balance, Neutral Background, Linear Fit, Invert | bit-equal (every NaN counts as equal to every other NaN) |
| `engine/src/processes/channel_scale_fast.comp` | fast variant of Colour Balance and Neutral Background | within 2e-6 for samples from 0 to 1 |

The fast variant computes in 32-bit floating point. Its bound holds for factors up to 4 and offsets
up to 1; an image with a larger one goes to the exact kernel. The analysis stands at the top of
`engine/src/processes/channel_scale_fast.comp`.

The coordinates are computed on the CPU. `tests/annotation_sets_test.cpp` checks that the galactic
centre and the north galactic pole come out within 2 arcseconds of their known places, that M 31
comes from its place of 1950 to that of J2000 within 3 arcseconds, and that a position taken to 1875
and back returns to within $10^{-8}$ degrees.

## Sources

- [S1] ESA, "The Hipparcos and Tycho Catalogues", SP-1200, 1997, volume 1, section 1.5.3. Used for:
  the rotation between galactic coordinates and ICRS.
- [S2] J. H. Lieske, Astronomy and Astrophysics 73 (1979), 282. Used for: the length of the year in
  the Besselian epoch.
- [S3] J. H. Lieske, T. Lederle, W. Fricke and B. Morando, "Expressions for the Precession
  Quantities Based upon the IAU (1976) System of Astronomical Constants", Astronomy and Astrophysics
  58 (1977), 1-16. Used for: the angles of precession.
- [S4] J. Meeus, "Astronomical Algorithms", 2nd edition, 1998, chapter 21. Used for: the rotation by
  the three angles.
