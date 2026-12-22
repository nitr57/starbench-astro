<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Seams

Used by: [Join Fields](../processes/field_join.md)

Where two fields of a mosaic overlap, a seam line decides which of them each pixel comes from. The
line runs where the fields agree and around the stars, and the fields are mixed only in a narrow
band along it, so that as a rule a star comes whole from one field.

## Symbols

| Symbol | Meaning |
|---|---|
| $f$ | a field of the mosaic |
| $d_f$ | depth: how far a pixel lies inside the data of field $f$, in pixels |
| $r$ | distance to the edge of the data, in cells of 8 by 8 pixels |
| $d_1$, $d_2$ | depths of the deepest and the second deepest field at a pixel |
| $L$ | level of a pixel: the order in which the pixels are given to the fields, low levels first |
| $\Delta_c$ | mean difference of the two deepest fields in channel $c$, over the 3 by 3 pixels around the pixel |
| $n$ | number of those pixels at which both fields have data |
| $\sigma_{f,c}$ | noise of field $f$ in channel $c$, its [multiscale estimate](noise-estimation.md) |
| $M_c$ | largest absolute sample of the two fields in channel $c$ among those pixels |
| $C$ | number of channels |
| $z$ | difference of the two fields in units of its noise |
| $a$ | agreement of the two fields, from 0 to 1 |
| $m$ | nearness to the middle of the overlap, from 0 to 1 |
| $\rho$ | radius of the disc around a star |
| $F$ | full width at half maximum of the star (FWHM), in pixels |
| $q$ | 2 for a saturated star, else 1 |
| $e$ | distance of a pixel from a star's centre |
| $\delta$ | distance from the seam line, above 0 inside the field's own part, below 0 outside |
| $S(t)$ | smooth step from 0 to 1 |
| $s_f$ | share of field $f$ in a pixel |
| $g_{f,c}$ | weight of field $f$ by its noise |
| $w_{f,c}$ | weight of field $f$ in a pixel |
| $v_{f,c}$ | sample of field $f$ |
| $R_c$ | sample of the mosaic |
| $\sigma_{R,c}$ | noise of the mosaic at a pixel |

A field has data at a pixel if every one of its channels holds a finite number there. All pixels are
pixels of the common sky grid.

## Which one to take

The parameter Seam (`seam`) of Join Fields offers two ways:

| Seam | What an overlap holds | When |
|---|---|---|
| Feathered mean (`mean`), the default | the weighted mean of all fields | the fields agree in star size and placement; the noise is lower |
| Seam lines (`seam_line`) | one field per pixel, by the method of this page | the fields differ in star size or placement, and the stars are to stay sharp |

The price of a seam line is noise; see [Noise](#noise). The feathered mean is described on the page
of [Join Fields](../processes/field_join.md).

## Depth and markers

The depth tells how far a pixel lies from the edge of a field's data. It is measured on cells of 8
by 8 pixels. A cell in which any pixel lacks data counts as edge, and so does everything outside the
field's box. For a cell at the distance $r$ from the nearest edge cell, counted in cells from centre
to centre,

$$
d_f = \max\left(0, 8\left(r - \frac{1}{2}\right)\right)
$$

Code: `engine/src/mosaic/seam.cpp`, functions `depth_of` and `squared_distance_line`.
Source: [S3] for the distances; the cells of 8 pixels are Starbench's choice: the code gives no
reason.

Between the centres of the cells the depth is interpolated linearly in both directions.

Two kinds of pixels are given to a field at once, before any line is sought. They are the markers:

- a pixel that only one field covers belongs to that field;
- a pixel with $d_1 - d_2 > 128$ belongs to the deepest field.

What remains is a corridor along the middle of each overlap. The seam lines run in it. The 128
pixels leave them room to pass round bright stars and their halos. Between two fields side by side
one depth grows by as much as the other falls, so the corridor reaches 64 pixels to each side of the
middle.

## Levels

Every pixel of the corridor gets a level. The method below makes the seam lines run over high
levels, so the level is high where a line does no harm: where the two deepest fields agree, and near
the middle of the overlap.

$$
z = \frac{1}{C} \sum_{c} \frac{\lvert \Delta_c \rvert}
{\max\left(\sqrt{\sigma_{1,c}^2 + \sigma_{2,c}^2} \thinspace / \sqrt{n}, 10^{-4} M_c, 10^{-12}\right)}
$$

$$
a = \frac{1}{1 + z^2/4}, \qquad
m = 1 - \min\left(1, \frac{d_1 - d_2}{128}\right)
$$

$$
L = 1 + \mathrm{round}\left(1022 \left(\frac{a}{2} + \frac{m}{2}\right)\right)
$$

Code: `engine/src/mosaic/seam.cpp`, type `Canvas`, function `level`.
Starbench's choice: the lines are to lie where the fields agree and towards the middle of the
overlap; for the equal parts of the two the code gives no reason.

A difference of twice its noise ($z = 2$) halves the agreement. The square root is the noise of the
difference of two fields, and dividing it by $\sqrt{n}$ gives the noise of the mean over $n$ pixels.

Near the edge of a field's data the level is 128 instead: where $d_2 < 16$ and $d_1 > d_2 + 8$. Low
levels are taken first, by the deeper field, so that a line does not run along the edge of a field's
data.

## Stars

Stars are searched in the overlap of every two fields, in each of the two, by the
[star measurement](star-detection.md). A star that either field shows counts. Around each star lies
a disc:

$$
\rho = (2F + 2) q + 4
$$

Code: `engine/src/mosaic/seam.cpp`, function `seam_labels`.
Starbench's choice: the 4 pixels are half the width of the band; for the other numbers the code
gives no reason.

If a star has no measured width, the median width of the stars found in the same field in this
overlap takes the place of $F$; if there is none either, the star is passed over. In the discs the
level rises from 0 at the star to 127 at the rim. Where discs overlap, the smallest value counts:

$$
L = \mathrm{round}\left(127 \min\left(1, \min_{\text{discs}} \frac{e}{\rho}\right)\right)
$$

Code: `engine/src/mosaic/seam.cpp`, function `seam_labels`.
Starbench's choice: the first field that reaches a disc is to take the whole of it.

## The lines

The fields now grow from their markers into the corridor, like water that rises from several springs
in a landscape whose heights are the levels. A seam line is where the waters of two fields meet.

1. Every pixel of the corridor next to a marker goes to the marker's field, if that field has data
   there.
2. Of all pixels taken so far whose neighbours have not been looked at, the one with the lowest
   level comes next; among equal levels, the one taken first. Its field takes those of its four
   neighbours that belong to no field yet and at which it has data.
3. This goes on until no pixel is left. A pixel that no field could reach goes to the deepest field
   with data there.

Code: `engine/src/mosaic/seam.cpp`, function `seam_labels`.
Source: [S1] for the flooding from markers; [S2] for its use on the seams of a mosaic.

A disc has low levels, so as a rule the field that enters it, or a group of discs that touch, takes
all of it. This is not certain: where the fields disagree far from the middle, $L$ can lie below 127
outside the discs too, and another field can then move first. If a chain of touching discs reaches
across the whole corridor, a line has to cross it. It then crosses where the level in the chain is
highest: farthest from the stars, measured in radii of their discs.

Any number of fields can meet. Each pixel with data gets exactly one field, one that has data there,
so the corners where four or more fields meet have no holes.

## The band

Across the line the fields are mixed over 8 pixels, 4 on each side, so that the change from the
noise of one field to that of the other shows no edge. $\delta$ is measured from pixel centre to
pixel centre, less half a pixel: inside the field's own part to the nearest pixel of another field,
outside it to the nearest pixel of its own part, with a minus sign.

$$
S(t) = t^2 (3 - 2t), \qquad
s_f = S\left(\frac{4 + \delta}{8}\right)
$$

Code: `engine/src/mosaic/seam.cpp`, functions `seam_share` and `smooth_step`.
Source: [S4] for the smooth step; its place on the seam line is Starbench's choice: the shares of
two fields across a straight line add up to 1.

The argument of $S$ is limited to 0 to 1, so $s_f$ is 1 deeper than 4 pixels inside the field's part
and 0 farther than 4 pixels outside it. The width is fixed. It is wider than the two to three pixels
over which [Lanczos-3](interpolation.md) correlates the noise of a resampled field.

The mosaic is the weighted mean of the fields that have data at the pixel:

$$
g_{f,c} = \left(\frac{\min_k \sigma_{k,c}}{\sigma_{f,c}}\right)^2, \qquad
w_{f,c} = s_f \thinspace g_{f,c}, \qquad
R_c = \frac{\sum_f w_{f,c} v_{f,c}}{\sum_f w_{f,c}}
$$

Code: `engine/src/mosaic/join.cpp`, function `join_fields`.
Source: [S5] for the weighted mean with a smooth feather and the inverse variance of the noise; the
share $s_f$ in place of the feather is Starbench's choice: outside the band every pixel is to come
from one field.

With Weights by noise (`noise_weights`) switched off, $g_{f,c} = 1$. No weight is below 0, so a
pixel of the mosaic lies between the smallest and the largest value of the fields that have data
there. Outside the band one field has all the weight, and the mosaic has its value.

## Noise

Join Fields reports for each overlap the noise of the mosaic, the median of $\sigma_{R,c}$ over the
pixels where both fields have data (over a regular sample of them in a large overlap):

$$
\sigma_{R,c} = \frac{\sqrt{\sum_f w_{f,c}^2 \sigma_{f,c}^2}}{\sum_f w_{f,c}}
$$

Code: `engine/src/mosaic/join.cpp`, function `join_fields`.
Starbench's derivation: from the weighted mean above, by adding the variances of fields whose noise
is independent.

For two fields of equal noise $\sigma$ and equal weight this is $\sigma / \sqrt{2}$. With seam
lines, outside the band, one weight is 0, and it is $\sigma$. The feathered mean is thus quieter by
up to $\sqrt{2} = 1.41$ times where two fields overlap, and by up to 2 times where four meet.

With seam lines the report also gives, for each overlap, the share of its pixels that come from one
field alone, and once for all overlaps how many of their stars lie near a line: those with a pixel
of another field within $4 + 1.5F$ pixels, rounded up.

## Edge cases

- A pixel without data in any field is NaN. A pixel where only some channels of a field are finite
  counts as without data in that field.
- If the noise of a field cannot be measured in a channel, or is 0, all fields count alike in that
  channel ($g_{f,c} = 1$), and a caution says so.
- Without noise, as in identical made-up fields, the lower limits $10^{-4} M_c$ and $10^{-12}$ in
  $z$ keep the division defined.
- In an overlap narrower or lower than 8 pixels no stars are searched. The line is still sought by
  the levels.
- Where more than two fields overlap, the level compares only the two deepest.
- Seam lines join at most 16000 fields at once. More are refused.
- Seam lines need about 4 bytes of memory more for each pixel of the mosaic. The process adds this
  up before it starts.

## Accuracy

`tests/join_seam_test.cpp` checks the method on made-up fields, on the CPU. A star counts as whole
if every pixel of a disc with a radius of twice the larger FWHM of the two fields equals one and the
same field within $10^{-6}$ of its value.

- Two fields with stars 3 and 4.5 pixels wide: every star of the overlap is whole with seam lines,
  none is counted near a line, and fewer than a quarter are whole with the feathered mean. More than
  85 % of the overlap comes from one field alone.
- An overlap so crowded that discs touch from one side to the other: at least 90 % of the stars are
  whole, and at most 10 % are counted near a line.
- Corners of 2 by 2 and 3 by 3 noisy fields with different gains and backgrounds: no holes, and no
  pixel outside the range of its fields. Identical fields without noise give the true image within
  $10^{-6}$.
- Flat fields of equal noise: the noise measured in the overlap agrees within 6 % with
  $\sigma/\sqrt{2}$ for the feathered mean and within 8 % with $\sigma$ for seam lines.

## Sources

- [S1] F. Meyer and S. Beucher, "Morphological segmentation", Journal of Visual Communication and
  Image Representation 1 (1990), 21-46. Used for: the watershed by flooding from markers.
- [S2] P. Soille, "Morphological image compositing", IEEE Transactions on Pattern Analysis and
  Machine Intelligence 28 (2006), 673-683. Used for: the watershed as the seam of a mosaic.
- [S3] P. F. Felzenszwalb and D. P. Huttenlocher, "Distance transforms of sampled functions", Theory
  of Computing 8 (2012), 415-428. Used for: the depth.
- [S4] The cubic Hermite step of computer graphics, named so in the code, without a publication.
  Used for: the smooth step across a line.
- [S5] The join of the mosaic study made for Starbench. Its sources are Siril 1.4,
  `src/stacking/blending.c` and `median_and_mean.c`, and Seti Astro Suite Pro, `mosaic_master.py`,
  both GPL-3.0, read for the study; no code of either is used. Used for: the weighted mean.

The programs read for the mosaic methods are listed under the sources of
[Mosaic placement](mosaic-placement.md).
