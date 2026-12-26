<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Colour spaces

Used by: [Combine Channels, Split Channels, Extract Luminance](../procedures/channels.md),
[LRGB Combination](../processes/lrgb_combination.md), [Curves](../processes/curves.md),
[Saturation](../processes/saturation.md), [Colour Ranges](../processes/colour_ranges.md),
[SCNR](../processes/green_cast_removal.md),
[Dynamic Range Compression](../processes/dynamic_range_compression.md),
[Broadband Star Colour](../processes/broadband_star_colour.md),
[Add Narrowband](../processes/add_narrowband.md),
[Range Selection](../processes/brightness_selection.md),
[Mixing and tone range](mixing-and-tone-range.md); for the luminance also
[Arcsinh Stretch](../processes/arcsinh_stretch.md),
[Statistical Stretch](../processes/statistical_stretch.md),
[Detail-Preserving Stretch](../processes/detail_preserving_stretch.md),
[Dark Structure Enhancement](../processes/dark_structure_enhancement.md),
[Halo Removal](../processes/halo_removal.md), [Star Selection](../processes/star_selection.md),
[Annotation](../processes/annotate.md), [Linear Fit](../processes/linear_fit.md),
[Statistics](../procedures/statistics.md), [Astronomy tools](../procedures/astronomy_tools.md),
[Layers and masks](../user/layers-and-masks.md), [Blend modes](blend-modes.md),
[Colour-preserving stretch](colour-preserving-stretch.md), [Star detection](star-detection.md),
[Star profiles](star-profiles.md)

A colour space describes a pixel by other numbers than red, green and blue, such as its brightness,
its hue and its saturation. Several parts of the program change one of these numbers and keep the
others, so they share the conversions.

The page also says what happens to a colour that the screen's red, green and blue cannot show, since
every change of brightness or saturation can lead to one.

## Symbols

| Symbol | Meaning |
|---|---|
| $R$, $G$, $B$ | samples of the pixel as they are |
| $R'$, $G'$, $B'$ | the samples decoded to linear light |
| $v$, $v'$ | one sample, encoded and decoded |
| $M$, $N$ | largest and smallest of $R$, $G$, $B$ |
| $V$, $I$ | value of HSV, intensity of HSI |
| $S_V$, $S_I$ | saturation of HSV and of HSI |
| $H$ | hue as a fraction of a full turn, from 0 up to 1 |
| $j$, $\varphi$ | sector of the hue circle, and place within the sector |
| $X$, $Y$, $Z$ | CIE XYZ, each divided by its value for white; $Y$ is the relative luminance |
| $f$ | function of CIE L\*a\*b\* |
| $L^*$ | CIE lightness, 0 for black and 100 for white |
| $a^*$, $b^*$ | CIE colour axes: green to red, blue to yellow |
| $C^*$, $h$ | CIE chroma and hue angle |
| $\ell$ | sample of the image that gives a new lightness |
| $s$ | strength with which the lightness is replaced, from 0 to 1 |
| $n$, $x$ | lower and upper end of the range a colour is kept in |
| $\kappa$ | factor of the distance from grey, from 0 to 1 |
| $a$, $b$ | the two axes of the chroma plane of Saturation and Colour Ranges |
| $k$ | factor of the saturation |
| $\bar{Y}$ | luminance of the samples as they are |

## Which space to take when

| Space | Works on | Take it to |
|---|---|---|
| HSV, HSI | the samples as they are | change hue or saturation quickly; the value and the intensity are not the brightness the eye sees |
| CIE XYZ | linear light | work with the luminance as light |
| CIE L\*a\*b\* | linear light, scaled to the eye | change the brightness and keep the colour, or treat the two colour axes apart |
| CIE L\*c\*h\* | the same, by chroma and hue | change the strength of the colour or the hue and keep the lightness |

The CIE spaces take the samples as sRGB-encoded, so they belong to stretched images. On linear data
they are defined as well, but the lightness of a dark sky is then very small. For linear images the
luminance $\bar{Y}$ is the fitting brightness.

## Luminance

For samples that are to be taken as they are, the brightness is the weighted sum

$$
\bar{Y} = 0.2126 \thinspace R + 0.7152 \thinspace G + 0.0722 \thinspace B
$$

Code: `engine/src/processes/brightness.h`, function `brightness_plane`.
Source: [S1].

The program assumes the primaries of sRGB and BT.709 for every colour image. An image whose ICC profile
says otherwise has to be converted first: with [Convert to sRGB](../processes/convert_to_srgb.md) if the
image is stretched and the process can read the profile, else in the program the image comes from. On a
linear image $\bar{Y}$ is proportional to the light. An image of one or two channels gives its first sample.

## Decoding and encoding sRGB

An sRGB sample is not proportional to light. Before the CIE conversions each sample is decoded, and
the result is encoded again. Negative samples go through the same curve with their sign put back.

$$
v' = \begin{cases}
\dfrac{\lvert v \rvert}{12.92} & \lvert v \rvert \le 0.04045 \cr
\left(\dfrac{\lvert v \rvert + 0.055}{1.055}\right)^{2.4} & \text{otherwise}
\end{cases}
\qquad \text{with the sign of } v
$$

Code: `engine/src/channels/lightness.h`, function `srgb_decode`.
Source: [S2]; the extension to negative samples, by symmetry, is Starbench's choice: samples below 0 go
through the same curve and can be encoded again.

$$
v = \begin{cases}
12.92 \thinspace \lvert v' \rvert & \lvert v' \rvert \le 0.0031308 \cr
1.055 \thinspace \lvert v' \rvert^{1/2.4} - 0.055 & \text{otherwise}
\end{cases}
\qquad \text{with the sign of } v'
$$

Code: `engine/src/channels/lightness.h`, function `srgb_encode`.
Source: [S2]; the extension to negative values is Starbench's choice, as for decoding.

## CIE XYZ

$$
X = \frac{0.4124 R' + 0.3576 G' + 0.1805 B'}{0.9505}, \qquad
Y = 0.2126 R' + 0.7152 G' + 0.0722 B'
$$

$$
Z = \frac{0.0193 R' + 0.1192 G' + 0.9505 B'}{1.0890}
$$

Code: `engine/src/channels/lightness.h`, function `through_green`, constant `srgb_to_xyz`.
Source: [S2].

The divisors are the sums of the rows, which are the white of sRGB (D65). White is therefore
$(1, 1, 1)$. With weights $w_r$, $w_g$, $w_b$ that add up to 1, a row is computed as
$G' + w_r(R' - G') + w_b(B' - G')$. This gives the same sum, and a grey pixel gives exactly its own
decoded sample three times. The way back uses the inverse matrix, whose rows add up to 1 as well
(`srgb_from_xyz`).

## CIE L\*a\*b\* and L\*c\*h\*

The eye sees equal ratios of light roughly as equal steps. A cube root expresses that, with a
straight line near black:

$$
f(t) = \begin{cases}
\sqrt[3]{t} & t > (6/29)^3 \cr
\dfrac{t}{3 \thinspace (6/29)^2} + \dfrac{4}{29} & \text{otherwise}
\end{cases}
$$

Code: `engine/src/channels/lightness.h`, function `lab_f`.
Source: [S3].

$$
L^* = 116 f(Y) - 16, \qquad a^* = 500 \thinspace (f(X) - f(Y)), \qquad
b^* = 200 \thinspace (f(Y) - f(Z))
$$

Code: `engine/src/channels/colour_spaces.h`, function `lab_from_xyz`.
Source: [S3].

A grey has $a^* = b^* = 0$. The chroma is the distance from grey, and the hue is an angle:

$$
C^* = \sqrt{{a^*}^2 + {b^*}^2}, \qquad h = \mathrm{atan2}(b^*, a^*)
$$

Code: `engine/src/channels/colour_spaces.h`, function `colour_components`.
Source: [S3].

The way back solves the three equations: $f(Y) = (L^* + 16)/116$, $f(X) = f(Y) + a^*/500$ and
$f(Z) = f(Y) - b^*/200$. Then the function $f$ is undone:

$$
t = \begin{cases}
f^3 & f > 6/29 \cr
3 \thinspace (6/29)^2 \left(f - \dfrac{4}{29}\right) & \text{otherwise}
\end{cases}
$$

Code: `engine/src/channels/lightness.h`, function `lab_f_inverse`;
`engine/src/channels/colour_spaces.h`, function `xyz_from_lab`.
Starbench's derivation: from $f$ above, solved for $t$ in each of its two parts.

Dynamic Range Compression uses the same transfer function and the same $f$ with a matrix of its own
for a white of D50, so its lightness differs slightly from the one here. SCNR, which can put the
lightness back after it has lowered a channel, applies the matrix and $f$ to the samples as they are,
without decoding them.

## HSV

HSV describes the samples as they are, on a hexagon of the pure colours.

$$
V = M, \qquad S_V = \frac{M - N}{M}
$$

$$
6H = \begin{cases}
\dfrac{G - B}{M - N} & M = R \cr
2 + \dfrac{B - R}{M - N} & M = G \cr
4 + \dfrac{R - G}{M - N} & M = B
\end{cases}
$$

Code: `engine/src/channels/colour_spaces.h`, function `hsv_from_rgb`.
Source: [S4].

Of several channels with the largest sample, the first in this order decides. A negative $H$ becomes
$H + 1$. Red lies at 0, yellow at 1/6, green at 1/3, cyan at 1/2, blue at 2/3 and magenta at 5/6.

For the way back, $j$ is the whole part of $6H$ and $\varphi$ its fraction. Three helper values and the
sector give the samples:

$$
p = V(1 - S_V), \qquad q = V(1 - S_V \varphi), \qquad u = V(1 - S_V(1 - \varphi))
$$

| $j$ | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| $R$ | $V$ | $q$ | $p$ | $p$ | $u$ | $V$ |
| $G$ | $u$ | $V$ | $V$ | $q$ | $p$ | $p$ |
| $B$ | $p$ | $p$ | $u$ | $V$ | $V$ | $q$ |

Code: `engine/src/channels/colour_spaces.h`, function `rgb_from_hsv`.
Source: [S4].

## HSI

HSI takes the mean as brightness and measures the hue as a true angle.

$$
I = \frac{R + G + B}{3}, \qquad S_I = 1 - \frac{N}{I}
$$

$$
H = \frac{1}{2\pi} \thinspace \mathrm{atan2}\left(\sqrt{3} \thinspace (G - B), (R - G) + (R - B)\right)
$$

Code: `engine/src/channels/colour_spaces.h`, function `hsi_from_rgb`.
Source: [S5] for $I$, $S_I$ and the angle; the form with atan2 is Starbench's choice: the textbook
gives the angle as an arc cosine, which loses digits near 0 and half a turn.

Both forms give the same angle: the cosine of the textbook has $((R - G) + (R - B))/2$ above the line,
and its denominator squared is the sum of the squares of that and of $\sqrt{3}(G - B)/2$.

The way back works in thirds of the circle. $j$ is the whole part of $3H$, and
$\varphi = (3H - j) \cdot 120°$ the angle within the third:

$$
p = I(1 - S_I), \qquad q = I\left(1 + \frac{S_I \cos\varphi}{\cos(60° - \varphi)}\right), \qquad
u = 3I - (p + q)
$$

| $j$ | 0 | 1 | 2 |
|---|---|---|---|
| $R$ | $q$ | $p$ | $u$ |
| $G$ | $u$ | $q$ | $p$ |
| $B$ | $p$ | $u$ | $q$ |

Code: `engine/src/channels/colour_spaces.h`, function `rgb_from_hsi`.
Source: [S5].

## Components as images

Split Channels writes the numbers of a space as three images, and Combine Channels reads them. The
processes expect samples from 0 to 1, so the numbers are scaled. Samples outside 0 to 1 can give
components outside it. A negative angle has a whole turn added
first, for $h$ as for the $H$ of HSV and HSI:

| Space | First | Second | Third |
|---|---|---|---|
| HSV | $H$ | $S_V$ | $V$ |
| HSI | $H$ | $S_I$ | $I$ |
| CIE XYZ | $X$ | $Y$ | $Z$ |
| CIE L\*a\*b\* | $L^*/100$ | $0.5 + a^*/256$ | $0.5 + b^*/256$ |
| CIE L\*c\*h\* | $L^*/100$ | $C^*/200$ | $h/2\pi$ |

Code: `engine/src/channels/colour_spaces.h`, functions `colour_components` and
`colour_from_components`.
Starbench's choice: with these scales every colour of samples from 0 to 1 gives components from 0 to
1, and a grey has 0.5 for $a^*$ and $b^*$.

The strongest colour in this range is the blue primary, with $C^*$ about 134 and $b^*$ about -108.
Curves draws its curves for these quantities on the same scales.

## Replacing the lightness

A deep luminance image is joined with the colour of another image by giving each pixel a new $L^*$ and
keeping $a^*$ and $b^*$. The new lightness is that of a grey pixel with the sample $\ell$. Because $L^*$
is a straight line in $f(Y)$, a part of the way for $L^*$ is the same part of the way for $f(Y)$:

$$
f_Y = (1 - s) \thinspace f(Y) + s \thinspace f(\ell')
$$

$$
f_X = f_Y + (f(X) - f(Y)), \qquad f_Z = f_Y + (f(Z) - f(Y))
$$

Code: `engine/src/channels/lightness.h`, function `lightness_replaced_pixel`.
Starbench's derivation: from the formulas of $L^*$, $a^*$ and $b^*$ above; the differences carry
$a^*/500$ and $-b^*/200$, so keeping them keeps both.

$\ell'$ is the decoded sample, and $s$ the parameter `strength` of `replace_lightness`. From $f_X$,
$f_Y$ and $f_Z$ the way back above leads to the new samples. A pixel that becomes darker keeps its
chroma and so looks more saturated, one that becomes brighter looks paler.

Extract Luminance does the opposite. As lightness it gives the sample of the grey that has the $L^*$
of the pixel, which is $Y$ encoded again (`pixel_lightness` in the same file). Put back with
$s = 1$, it returns the image within rounding. As luminance it gives $\bar{Y}$.

## Colours outside the range

A new brightness or a stronger saturation can ask for a channel below 0 or above 1. Cutting the
channel off would change hue and brightness. Instead the whole pixel moves in linear light towards
the grey of its own luminance, just far enough:

$$
\kappa = \min\left(1, \frac{Y - n}{Y - \min(R', G', B')}, \frac{x - Y}{\max(R', G', B') - Y}\right)
$$

$$
R'_{\text{new}} = Y + \kappa \thinspace (R' - Y), \qquad \text{and likewise for } G' \text{ and } B'
$$

Code: `engine/src/channels/lightness.h`, function `move_into_range`.
Starbench's choice: the luminance, and with it $L^*$, stays exactly, and so does the dominant
wavelength; only the saturation drops.

The second term counts only where the smallest channel is below $n$, the third only where the largest
is above $x$. The luminance stays because its weights add up to 1. The dominant wavelength stays
because the colour moves on a straight line towards white in the chromaticity diagram. Where $Y$
itself lies at or beyond the end of the range that was passed, the result is the grey.

The range depends on the place:

| Used for | Range from $n$ to $x$ |
|---|---|
| Combine Channels in a space other than RGB | 0 to 1, widened to $Y$ |
| Replacing the lightness | 0 to 1, widened to the decoded samples of the pixel and to $\ell'$ |
| LRGB Combination, if the result is to stay from 0 to 1 | 0 to 1, widened to the samples of the pixel and to the new luminance |
| Broadband Star Colour | 0 to 1, widened to the samples of the pixel |

So samples that were outside 0 to 1 before are not cut. When components are combined, a channel that
lies outside by no more than $2^{-18}$ is put on the limit first. That much comes from rounding the
components to 32-bit floats, and moving the pixel for it would spread the error to its dark channel.

## The same task with the hue angle kept

When a curve of the chroma strengthens colours, some no longer fit the range and have to give back
part of the new strength. The rule of the section before can turn their hue as the eye sees it, most
of all in blues and purples. Curves uses a rule that keeps this hue.

In terms of the formulas, a straight line in linear light keeps the dominant wavelength, but not the
hue angle $h$ of CIE L\*c\*h\*. For blues and purples whose colour is strengthened, the angle can turn
by up to 17 degrees in the tests. For its CIE curves, Curves therefore keeps $L^*$ and lowers $a^*$ and
$b^*$ together, until the colour fits the range. For a curve of $a^*$ or $b^*$ alone it lowers only the
change of that axis (`encoded_within` in `engine/src/processes/curves.cpp`).

## The chroma plane of Saturation and Colour Ranges

Both processes work on the samples as they are. Saturation keeps the luminance $\bar{Y}$; Colour Ranges
keeps it too, unless its lightness setting multiplies the whole pixel by a factor. They look at the
pixel along the grey axis. In that view a grey is the point 0, the distance from it is the strength of
the colour, and the direction is the hue:

$$
a = R - \frac{G + B}{2}, \qquad b = \frac{\sqrt{3}}{2}(G - B)
$$

Code: `engine/src/processes/saturation.cpp`, function `hue_weight`;
`engine/src/processes/colour_ranges.cpp`, function `changed`.
Source: [S5].

The angle of $(a, b)$ is the hue $H$ of HSI, since both coordinates are half the arguments of atan2
there. A change of the saturation moves the pixel away from its grey or towards it:

$$
R_{\text{new}} = \bar{Y} + k \thinspace (R - \bar{Y}), \qquad \text{and likewise for } G \text{ and } B
$$

Code: `engine/src/processes/saturation.cpp`, function `saturated`;
`engine/src/processes/colour_ranges.cpp`, function `changed`.
Source: [S6].

With $k = 0$ the pixel becomes grey, $k = 1$ leaves it, and a larger $k$ strengthens the colour. The
luminance stays, as the weights add up to 1. Greys have $a = b = 0$ and do not change, and
$(a, b)$ is multiplied by $k$, so the hue stays, unless Colour Ranges turns it.

With **Keep within 0 to 1** a $k$ above 1 is lowered for each pixel until no channel leaves the range.
That is the rule of the section on colours outside the range, here on the samples as they are:

$$
k \le \frac{x - \bar{Y}}{c - \bar{Y}} \quad \text{for } c > \bar{Y}, \qquad
k \le \frac{n - \bar{Y}}{c - \bar{Y}} \quad \text{for } c < \bar{Y}
$$

Code: `engine/src/processes/saturation.cpp`, function `saturated`;
`engine/src/processes/colour_ranges.cpp`, function `changed`.
Starbench's derivation: from the formula before, set equal to the end of the range and solved for $k$.

Here $c$ stands for each of $R$, $G$ and $B$, $n = \min(0, R, G, B)$ and $x = \max(1, R, G, B)$.
The lightness factor of Colour Ranges comes after this limit and can still take a channel above 1.

If a hue is to change, Colour Ranges first turns the differences $R - \bar{Y}$, $G - \bar{Y}$ and
$B - \bar{Y}$ about the grey axis. It then uses the turned differences in both formulas, and applies the
limit also for a $k$ of 1 or less. How $k$ follows from the settings, and how the turn is made, is on
the pages of the two processes.

## Edge cases

- **Grey.** A hue is 0 where it is not defined, that is for a grey pixel. The saturation is 0 where
  $V$ or $I$ is not above 0.
- **Any hue is allowed** as a component: only its fraction of a turn counts. A hue that would round to
  1 when it is written becomes 0.
- **A luminance above white.** Combining components with $Y$ or $L^*$ above white gives the grey of
  that luminance, above 1.
- **HSV and HSI** act on the samples as they are. Only a result outside 0 to 1 is decoded, moved into
  the range and encoded again.
- **NaN and infinities.** A sample or component that is not finite makes all three results of the pixel
  NaN, also when the lightness is replaced. Saturation and Colour Ranges leave such a pixel as it is.

## Accuracy

The conversions compute in double precision and round once to a 32-bit float.

An image split into components and combined again has each sample from 0 to 1 within 5e-7 of the
original for HSV and HSI, and within 5e-6 for the CIE spaces (`tests/channel_spaces_test.cpp`). The
largest differences occur in the dark channel of a bright colour.

The test takes 40960 colours, nearly all random, with the primaries, their mixtures, greys, black and
white among them. The largest differences measured are 1.8e-7 for HSV, 2.4e-7 for HSI, 1.4e-6 for XYZ,
1.1e-6 for L\*a\*b\* and 2.6e-6 for L\*c\*h\*. In the CIE spaces the rounding of the components to
floats goes through the inverse matrix, and the encoding of sRGB multiplies it by up to 12.92 near black.

`tests/channels_test.cpp` checks the replaced lightness. At strength 1 each pixel has the new $L^*$
within $10^{-4}$. At strength 0 the image comes back within one unit in the last place of a float. A
grey pixel stays grey bit for bit on the CPU.

Combine Channels, Split Channels, Extract Luminance and LRGB Combination run on the CPU. A process with
a GPU kernel computes in it what it needs of this page, such as the luminance or the chroma plane; the
page of the process gives the agreement with the CPU.

## Sources

- [S1] Recommendation ITU-R BT.709-6 (2015), item 3.2. Used for: the weights of the luminance.
- [S2] IEC 61966-2-1 (1999). Used for: the transfer function, the matrix and the white of sRGB.
- [S3] CIE 15:2004, "Colorimetry", 3rd ed., 8.2.1; G. Wyszecki and W. S. Stiles, "Color Science", 2nd
  edition (Wiley 1982), section 3.3.9. Used for: CIE L\*a\*b\* and L\*c\*h\*.
- [S4] A. R. Smith, "Color gamut transform pairs", Computer Graphics (SIGGRAPH '78 Proceedings) 12(3),
  1978, pp. 12-19. Used for: HSV and its inverse.
- [S5] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed. (Pearson 2008), section
  6.2.3. Used for: HSI and its inverse, the hue in the chroma plane.
- [S6] P. Haeberli and D. Voorhies, "Image processing by linear interpolation and extrapolation", IRIS
  Universe 28 (Silicon Graphics, 1994); a shorter version stands at
  http://www.graficaobscura.com/interp/index.html. Used for: the change of the saturation.
