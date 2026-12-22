<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Mosaic placement

Used by: [Reproject to Sky Grid](../processes/sky_grid_reprojection.md)

The astrometric solution of a field says where each of its pixels lies on the sky grid of a mosaic.
Solutions that are off by a fraction of a pixel put a star twice into the overlap of two fields;
mosaic placement gives each field a small correction that brings the stars of the overlaps together,
and finds the corrections of all fields at once.

## Symbols

| Symbol | Meaning |
|---|---|
| $p$, $q$ | places on the sky grid, in pixels of the grid |
| $x$, $y$ | coordinates of a place |
| $x_0$, $y_0$, $W$, $H$ | left edge, top edge, width and height of a field's box: the pixels of the grid the field covers by its solution alone |
| $u$, $w$ | position in the box, from -1 at the left or top edge to 1 at the right or bottom edge |
| $D_f(p)$ | correction of field $f$: by how much its content is moved at $p$ |
| $t_0 \ldots t_5$ | terms of a correction along $x$; along $y$ there are six of their own |
| $a$, $b$ | the two fields of an overlap |
| $P_{a,i}$, $P_{b,i}$ | where the solutions of the fields $a$ and $b$ put star $i$ |
| $r_i$ | residual of star pair $i$, a distance along $x$ and one along $y$ |
| $w_i$ | weight of star pair $i$ |
| $s$ | scatter of the star pairs along one axis |
| $z_i$ | residual in units of the scatter |
| $c_{f,k}$ | factor that turns term $k$ of field $f$ into pixels per pixel |
| $N$ | matrix of the [normal equations](least-squares.md) |
| $\sigma_0$ | error of a shift |
| $n$ | number of star pairs of an overlap that count |
| $d_\mathrm{before}$, $d_\mathrm{after}$ | distance of the star pairs of an overlap before and after the correction |

## Which one to take

The parameter Placement (`placement`) of Reproject to Sky Grid decides whether this method runs. As
solved (`solved`), the default, uses the solutions alone. Refined from overlap stars (`refined`)
runs it. Recorded (`recorded`) repeats corrections found before, which are kept in
`placement_corrections`.

Correction (`placement_model`) says which terms a field may have:

| Correction | Terms | Corrects | When |
|---|---|---|---|
| Shift (`shift`) | $t_0$ | a displacement of the whole field | only a displacement is to be corrected |
| Affine (`affine`), the default | $t_0$ to $t_2$ | also scale, rotation and shear | the solutions differ in scale or rotation as well |
| Second degree (`second_degree`) | $t_0$ to $t_5$ | also a bend | a distortion is missing in the solutions; the report then still shows stars apart after an affine correction |

Keep in place (`placement_gauge`) decides about what no overlap can tell. If all fields move alike,
their stars stay together.

| Keep in place | What stays | When |
|---|---|---|
| Mean of the fields (`mean`), the default | the mean of the corrections is 0 | the mosaic as a whole is to stay where the solutions put it |
| Most connected field (`most_connected`) | the field with the most star pairs | one field is to stay exactly where its solution puts it; the program chooses which |

## The correction of a field

$$
u = \frac{x - x_0 - W/2}{W/2}, \qquad
w = \frac{y - y_0 - H/2}{H/2}
$$

$$
D_x(x, y) = t_0 + t_1 u + t_2 w + t_3 u^2 + t_4 uw + t_5 w^2
$$

Code: `engine/src/mosaic/reprojection.cpp`, type `PlacementCorrection`, function `displacement`.
Starbench's choice: the code gives no reason.

In $u$ and $w$ every term is the size of a displacement in pixels at the edge of the box.

$D_y$ has the same form with its own six terms. $t_0$ is the shift at the centre of the box. $t_1$
and $t_2$ of both axes together are scale, rotation and shear. $t_3$ to $t_5$ bend the field.

The correction moves the content of the field: what the solution puts at $q$ is shown at
$p = q + D(q)$. To fill a pixel $p$ of the grid, the reprojection needs the $q$ belonging to it. It
finds $q$ by three steps from $q = p$:

$$
q \leftarrow p - D(q)
$$

Code: `engine/src/mosaic/reprojection.cpp`, function `uncorrected`.
Starbench's derivation: from $p = q + D(q)$, solved for the $q$ outside $D$. $D$ changes by far less
than a pixel from one pixel to the next, so every step shrinks the error by that factor.

From $q$ the way goes through the grid to the sky and through the field's solution to a place in the
field, where the field is [interpolated](interpolation.md). The correction is thus a part of the
map, and the field is resampled only once. A second resampling would widen the stars again and
correlate the noise once more.

## Star pairs

Two fields overlap if their boxes share at least 16 by 16 pixels. For each overlap,

1. both fields are put onto the grid by their solutions alone, with the interpolation chosen for the
   process;
2. [stars are searched](star-detection.md) in the first field;
3. the place of each star is measured in both, in the second within 12 pixels of the place in the
   first, by the measurement of [aperture photometry](aperture-photometry.md).

A star gives a pair $P_{a,i}$, $P_{b,i}$ only if it is found in both fields and measured in every
channel of both, is not saturated, is not blended with another star, and lies far enough from the
edge of the overlap and from pixels without data.

A pair can join two different stars. Such pairs are found within the overlap: an affine map in the
coordinates $u$, $w$ of the overlap's box is fitted to the differences $P_{b,i} - P_{a,i}$ with
[weights that fall with the residual](least-squares.md), and pairs whose weight ends at 0 are
dropped. With fewer than 6 pairs only a shift is fitted. The residuals are measured in units of

$$
z_i = \frac{\lvert r_i \rvert}{\max(s, 0.1)}, \qquad
s = 1.4826 \thinspace \mathrm{med} \lvert r \rvert
$$

Code: `engine/src/mosaic/placement.cpp`, function `reject_outliers`;
`engine/src/mosaic/least_squares.h`, functions `robust_scale` and `robust_weight`.
Source: [S2] and [S3] for the weights; the limit of 0.1 pixel is Starbench's choice: it is the
scatter below which the rejection of outliers does not go.

$\lvert r_i \rvert$ is the length of the residual, the median goes over the residuals along $x$ and
$y$ together. At $z_i \ge 4.685$ a pair is dropped, so a pair within 0.46 pixel of the fit is kept,
however small the scatter is.

## All fields together

After the correction both fields must show the star at the same place:
$P_{a,i} + D_a(P_{a,i}) = P_{b,i} + D_b(P_{b,i})$. Sorted by what is known and what is sought, each
pair gives one equation along $x$ and one along $y$:

$$
D_a(P_{a,i}) - D_b(P_{b,i}) = P_{b,i} - P_{a,i}
$$

Code: `engine/src/mosaic/placement.cpp`, function `refine_placement`.
Source: [S1] for adjusting all images together from the matches of their overlaps; the equation for
places on the grid is Starbench's choice: the corrections have to bring the two places of a star
together.

All pairs of all overlaps go into one [least-squares](least-squares.md) solution, which gives the
terms of every field:

$$
\min \left( \sum_i w_i \lvert r_i \rvert^2 + \sum_k \frac{t_k^2}{1000^2} \right), \qquad
r_i = D_a(P_{a,i}) - D_b(P_{b,i}) - (P_{b,i} - P_{a,i})
$$

Code: `engine/src/mosaic/placement.cpp`, function `refine_placement`;
`engine/src/mosaic/least_squares.h`, type `Normal`.
Starbench's derivation: least squares over the equations above; the second sum, over all terms of
all fields and both axes, is a weak prior of 1000 pixels that keeps the equations solvable.

Because no field is placed after another, the errors do not add up along a row of fields.

The weights $w_i$ start at 1 and are renewed six times by the two rules of
[least squares](least-squares.md), with $z_i = \lvert r_i \rvert / \max(s, 0.05)$, where $s$ now
goes over the pairs of all overlaps that still have a weight. Both axes of a pair share its weight.

## What is held

A term that the stars of a field cannot determine stays 0. Which ones these are is counted from the
pairs of the field in all its overlaps with at least 3 pairs:

| Term | Free if the field has |
|---|---|
| shift $t_0$ | an overlap with at least 3 pairs |
| $t_1$ (along $u$) | 5 pairs with $u < -1/3$ and 5 with $u > 1/3$ |
| $t_2$ (along $w$) | 5 pairs with $w < -1/3$ and 5 with $w > 1/3$ |
| $t_3$ ($u^2$) | $t_1$ free and 5 pairs with $\lvert u \rvert \le 1/3$ |
| $t_4$ ($uw$) | $t_1$ and $t_2$ free |
| $t_5$ ($w^2$) | $t_2$ free and 5 pairs with $\lvert w \rvert \le 1/3$ |

A field at the end of a row, whose only neighbour overlaps it by less than two thirds of its width,
therefore has no slope along the row: it has no stars on its other side. A field without an overlap
of 3 pairs keeps its solution. So does a field that lies on the same grid already: it is copied, not
resampled again, and the others are placed against it.

## What stays in place

Fields joined through overlaps form a group. Each group is solved with a condition of its own.

With Mean of the fields, the corrections of the $F$ fields of a group add up to 0, term by term:

$$
\sum_{f=1}^{F} c_{f,k} \thinspace t_{f,k} = 0, \qquad
c_{f,k} = 1, \frac{2}{W_f}, \frac{2}{H_f}, \frac{4}{W_f^2}, \frac{4}{W_f H_f}, \frac{4}{H_f^2}
\quad (k = 0 \ldots 5)
$$

Code: `engine/src/mosaic/placement.cpp`, functions `refine_placement` and `term_scale`.
Starbench's choice: the mean leaves the mosaic where the solutions put it as a whole.

The factors $c_{f,k}$ turn a term from the units of the box into pixels per pixel of the grid, so
that boxes of different size count rightly. A term is bound this way only if every field of the
group has it free, together with the lower terms that a common change of it moves. Otherwise a held
field already fixes it.

With Most connected field, all terms of the field with the most star pairs stay 0. Of several with
the same number the first in the list is taken. If a field of the group lies on the grid already,
that one stays in place, with either setting.

## Report

The error of a field's shift follows from the scatter of the pairs that are left and from how well
they determine the shift:

$$
\sigma_0 = s \sqrt{(N^{-1})_{00}}
$$

Code: `engine/src/mosaic/placement.cpp`, function `refine_placement`.
Starbench's derivation: the [error of a least-squares result](least-squares.md), with the robust
scatter in place of the standard deviation. $(N^{-1})_{00}$ is the entry of the diagonal that
belongs to $t_0$ of the field.

For each overlap the report gives the distance of its star pairs before and after:

$$
d_\mathrm{before} = \sqrt{\frac{1}{n} \sum_i \lvert P_{b,i} - P_{a,i} \rvert^2}, \qquad
d_\mathrm{after} = \sqrt{\frac{1}{n} \sum_i \lvert r_i \rvert^2}
$$

Code: `engine/src/mosaic/placement.cpp`, function `refine_placement`.
Starbench's choice: the root mean square is also what [Match Fields](../processes/field_match.md)
gives for the same overlap, so the two can be compared.

Both are given in pixels of the grid and in arcseconds, with the number of pairs that count and of
pairs that were dropped. An overlap is named as one that still disagrees if it has at least 3 pairs
and $d_\mathrm{after}$ is above 0.25 pixel and above three times the median of all overlaps.
Possible causes are a wrong solution, a distortion that the chosen correction cannot follow, or
different seeing.

The report also gives for each field its shift, its largest displacement (looked up at 5 by 5 points
of the box), its number of pairs and what was held.

## Edge cases

- Fewer than two fields are refused: there is no overlap to measure.
- An overlap in which fewer than 256 pixels have data in both fields gives no pairs.
- If no overlap gives 3 pairs, no field is moved, and the report names each field.
- If the fields fall into several groups, a caution says so. The groups keep the errors of their
  solutions against each other.
- If the equations cannot be solved, the process stops with a message that advises As solved.
- Recorded corrections belong to one grid and to the boxes of their fields. An image whose box is
  none of them, or another grid, is refused.

## Accuracy

`tests/field_placement_test.cpp` checks the method on the CPU, on made-up fields whose solutions
carry known errors. Stars there are 3 pixels wide.

- Four fields, one of them shifted by 0.8 and -0.5 pixel, one turned by 0.15° and one scaled by
  1.003: the root mean square distance of the pairs is below 0.06 pixel in every overlap with at
  least 3 pairs, and the reported error of each shift along $x$ is below 0.05 pixel. In the joined
  mosaic no star of an overlap is more than 2 % wider than in the true image; with the solutions
  alone the widest is more than 5 % wider. A comment of the test gives about 1 % for what resampling
  with Lanczos-3 alone does to such a star.
- A row of eight fields with errors of up to 0.9 pixel, corrected by shifts: what remains of each
  error differs by less than 0.06 pixel from the mean of all eight, at both ends as in the middle.
- Nine fields, the middle one with a distortion that its solution leaves out: with Second degree the
  largest distance in its overlaps is below 0.15 pixel, and below 0.6 times what Affine leaves.
- Four fields that are only shifted: the distances before and after agree with those of Match Fields
  within 0.03 pixel.

## Sources

- [S1] M. Brown and D. G. Lowe, "Automatic panoramic image stitching using invariant features",
  International Journal of Computer Vision 74 (2007), 59-73. Used for: the joint adjustment of all
  fields.
- [S2] P. J. Huber, "Robust estimation of a location parameter", Annals of Mathematical Statistics
  35 (1964), 73-101. Used for: the weights of the first two repetitions.
- [S3] A. E. Beaton and J. W. Tukey, "The fitting of power series, meaning polynomials, illustrated
  on band-spectroscopic data", Technometrics 16 (1974), 147-185. Used for: the weights of the
  others.

The following list holds for all mosaic methods: placement, matching, joining and
[seams](seams.md).

**Sources.** The method is that of a study of mosaic tools made for Starbench; read for it, with
no code taken:
- Siril 1.4 (free-astro team, GPL-3.0-or-later, https://gitlab.com/free-astro/siril):
  `src/registration/astrometric.c` (the canvas), `src/registration/applyreg.c` (the map from the
  output pixel to the input), `src/stacking/blending.c` and `median_and_mean.c` (the feather).
- Seti Astro Suite Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro):
  `mosaic_master.py`; for Match Fields its `solve_global_panel_match`, whose rules of a gain used
  only where the overlaps pin it to 2 % and a slope only along an axis with overlaps on both
  sides the process follows, with weak priors for what the overlaps leave open.
- Siril 1.4, `src/stacking/normalization.c`.
- Montage (California Institute of Technology, BSD-3-Clause, http://montage.ipac.caltech.edu):
  `mBgModel`.
- For the placement and the seam lines, Siril 1.4.5 (addresses above):
  `src/registration/astrometric.c`, `applyreg.c` and `distorsion.c` and `src/stacking/blending.c`;
  Seti Astro Suite Pro 2.2.3 (addresses above), `src/setiastro/saspro/mosaic_master.py`. Read, nothing taken; the placement solves all fields together.
- F. Meyer and S. Beucher, "Morphological segmentation", Journal of Visual Communication and
  Image Representation 1 (1990), 21-46: the watershed by flooding from markers; P. Soille,
  "Morphological image compositing", IEEE Transactions on Pattern Analysis and Machine
  Intelligence 28 (2006), 673-683: its use for the seams of a mosaic.
- M. Brown and D. G. Lowe, "Automatic panoramic image stitching using invariant features",
  International Journal of Computer Vision 74 (2007), 59-73: gain compensation over all overlaps
  with a prior on gains of 1.
- P. J. Huber, Annals of Mathematical Statistics 35 (1964), 73-101, and A. E. Beaton and J. W.
  Tukey, Technometrics 16 (1974), 147-185: the weights of the reweighted least squares.
- [Montage's M101 tutorial][montage-planes] illustrates background fitting on overlaps.
- PixInsight's PhotometricMosaic script as described by its author (J. Murphy, PixInsight
  Forum), the reference documents of PixInsight's MosaicByCoordinates and StarAlignment
  (Pleiades Astrophoto), and, for the
  catalogue as the gauge, the use of PixInsight's SpectrophotometricFluxCalibration for the
  tiles of a mosaic as J. Conejero describes it (PixInsight Forum, thread "The New
  MultiscaleGradientCorrection Tool", 2024-12-03): read, nothing taken.
- SWarp (E. Bertin, Institut d'Astrophysique de Paris, https://www.astromatic.net/software/swarp):
  its user guide.
- P. F. Felzenszwalb and D. P. Huttenlocher, "Distance transforms of sampled functions", Theory
  of Computing 8 (2012), 415-428.

[montage-planes]: https://irsa.ipac.caltech.edu/Montage/docs/m101tutorial.html
