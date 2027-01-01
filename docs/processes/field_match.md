<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Match Fields

`field_match` · Menu: Mosaic · Linear data: yes · GPU: CPU only

Match Fields brings the fields of a mosaic to one brightness and one background, so that the joined
image shows no seams. Each field gets one correction: its values are multiplied by a gain, and a
smooth background is added. The corrections of all fields are found together from all overlaps.

## When to use it

- The fields of your mosaic were taken on different nights, at different heights above the horizon
  or under different skies, and differ in brightness or background.
- [Join Fields](field_join.md) reports a step between two fields.
- It is the second step of a mosaic. [Reproject to Sky Grid](sky_grid_reprojection.md) comes before
  it, Join Fields after it. Match linear data, before any stretch.
- A gradient that all fields share stays, because the overlaps cannot show it. Take it off the
  joined mosaic with [Gradient Removal](gradient_removal.md).

## In the program

The window is in the menu Process › Mosaic. **Fields** lists the open images; tick all fields of one
mosaic, and only one filter at a time.

- **Apply to All Fields** corrects every ticked image at once, each in its own history. The button
  is switched off while no field is ticked, a setting has a problem or a step runs.
- **Apply** corrects only the target, which must be one of the ticked fields.
- There is no preview, because the process reads all fields. It cannot be an adjustment layer.
- With a selection on, only the selected part of a field is corrected. Switch it off first.

After a run the table below the settings lists for each field its gain with the error in percent,
the stars that gave it, the offset, the slopes held at 0, the noise after the correction and the
misfit. The console holds the full report with every overlap. The [Report](#report) says how to read
these figures. In a low window the table scrolls together with the settings and comes into view
after the run: scroll up for the settings.

### Which background

| Background | When |
|---|---|
| Constant | the fields differ only by an even brightness of the sky |
| Plane | each field may have a gradient of its own; the usual case |
| Curved | gradients are bent, and the fields have overlaps all round |

### Which reference

Reference names the field that keeps its values (the one with the most overlaps by default), or
none, when the corrections are 0 on average, or Catalogue stars: the stars of the star catalogue
with a spectrum say how bright each field's stars should be (through the star gathering and
photometry of the Spectrophotometric Colour Calibration), which measures every gain once more. Gains
the overlaps cannot pin are then found, and fields that no overlap ties share one brightness; the
mean gain stays 1 and the backgrounds are 0 on average. Each field needs at least 10 catalogue stars
with a spectrum that it shows unsaturated. A field whose header names a narrowband filter is
refused, and so is every field when the catalogue cannot give its stars (offline, without them
stored); the fields are then not matched another way: choose another reference. The catalogue gives
no sky background, so a gradient all fields share stays.

| Reference | When |
|---|---|
| Most overlaps | the usual case |
| Field | you choose the field whose values the others are to take |
| None (mean of all) | no field is to stand out; the corrections are 0 on average |
| Catalogue stars | groups of fields do not overlap each other, or the overlaps hold too few stars for the gains |

Fields that overlap none of the others are matched as groups of their own, with a warning. Only
Catalogue stars brings such groups to one brightness.

## Parameters

<!-- BEGIN GENERATED PARAMETERS field_match -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Solution | `solution` | Fine tuning | one of `solve`, `given` | `solve` | | Solve finds the corrections from the fields. Given takes them from Given solution and reads no other image; every step stores its solution in this form.<br>`solve` (Solve): Solves the corrections from the fields.<br>`given` (Given): Uses the corrections in Given solution; the image must be one of its fields. |
| Fields | `fields` | | text of at most 32000 bytes: the names of images, one per line | empty | | The fields of the mosaic, among the open images on one sky grid (one name per line on the command line), the image the process acts on among them. Match every field of one mosaic together: one filter at a time. |
| Gains from stars | `gains` | | `true` or `false` | `true` | `solution` is `solve` | On (the default), each field's gain is measured, channel by channel, from the stars of its overlaps. Off, every gain stays 1 and only the backgrounds are matched: for fields of one night through one sky. |
| Background | `background` | | one of `constant`, `plane`, `curved` | `plane` | `solution` is `solve` | The background each field may differ by: a constant, a plane (the default), or a gently curved surface for fields whose overlaps surround them.<br>`constant` (Constant): An offset per field.<br>`plane` (Plane): An offset and a slope along each axis; a slope the overlaps cannot show stays 0.<br>`curved` (Curved): A plane and a second-degree bend, held gently towards the plane: for fields with overlaps all round. |
| Reference | `reference` | | one of `most_connected`, `field`, `mean`, `catalogue` | `most_connected` | `solution` is `solve` | Which field keeps its values: the one with the most overlaps (the default), the field named below, or none, so that the corrections are 0 on average; or the star catalogue ties the gains.<br>`most_connected` (Most overlaps): The field with the most overlaps keeps its values.<br>`field` (Field): The field named in Reference field.<br>`mean` (None (mean of all)): No field keeps its values; the corrections are 0 on average.<br>`catalogue` (Catalogue stars): The spectra of the catalogue's stars tie every field's gain; the mean gain is 1, the backgrounds 0 on average. Asks the star catalogue if Gains from stars is on. |
| Reference field | `reference_field` | | text of at most 1024 bytes: the name of an image | empty | `reference` is `field`, and `solution` is `solve` | The field that keeps its values, one of the fields. Used with Reference: Field.<br>Examples: `Panel 1` |
| Given solution | `given_solution` | Fine tuning | text of at most 32000 bytes | empty | `solution` is `given` | The corrections of every field of a mosaic, as a step stores them: the grid on the first line, then one line per field with its box on the grid, per channel its gain and six background terms, and its name. |

<!-- END GENERATED PARAMETERS field_match -->

When a step is applied, it stores the corrections of all fields: `solution` turns into Given, and
`given_solution` holds the text. Undo takes one field back. A process icon made of the step corrects
any field of the same mosaic without reading the others or the catalogue, because each field is
recognised by its box on the grid.

With `gains` off, every gain stays 1, also with Reference at Catalogue stars. The catalogue is then not
asked, and the setting gives what None (mean of all) gives.

## Method

1. Every pair of fields that shares at least 64 pixels with data is an overlap. The stars of each
   overlap, found in one field and measured in both, give the **gains**.

   Code: `engine/src/mosaic/match.cpp`, functions `measure_overlap` and `solve_gains`.

2. With the gains applied, small cells of each overlap, without the stars, give the **backgrounds**.

   Code: `engine/src/mosaic/match.cpp`, functions `measure_cells` and `solve_backgrounds`.

3. Each field is corrected. The noise in its header is multiplied by the gain. Join Fields does
   not read it; it measures the noise of the corrected field.

   Code: `engine/src/mosaic/match.cpp`, function `correct_field`.

All fields are solved together, so that errors do not grow from field to field along a row. What the
overlaps cannot show is held: a gain at 1, a slope or bend at 0.

## Mathematics

The gains and backgrounds of each channel are found separately. The index of the channel is left out.

| Symbol | Meaning |
|---|---|
| $v$, $v'$ | a sample of a field before and after the correction |
| $g_f$ | gain of field $f$; 1 with `gains` off |
| $B_f$ | background of field $f$, with the terms $b_0$ to $b_5$ |
| $x$, $y$ | column and row of a pixel of the grid |
| $X$, $Y$, $W$, $H$ | left edge, top edge, width and height of the field's box on the grid |
| $u$, $w$ | position in the box, from -1 at the left or top edge to 1 at the right or bottom edge |
| $p$, $q$ | the two fields of an overlap |
| $F_{p,i}$, $F_{q,i}$ | light of star $i$ in the two fields, by [aperture photometry](../methods/aperture-photometry.md) |
| $\varepsilon_{p,i}$, $\varepsilon_{q,i}$ | uncertainties of this light, from the same page |
| $r_i$, $V_i$ | logarithm of the ratio of star $i$, and its variance |
| $l_f$ | natural logarithm of the gain $g_f$ |
| $\omega_i$, $\omega_j$ | weight of star pair $i$ or cell $j$, from 0 to 1; it falls with the residual |
| $t_i$ | residual of star pair $i$ in units of its uncertainty |
| $N$ | matrix of the [normal equations](../methods/least-squares.md) of the gains |
| $\chi$ | weighted mean of the $t_i^2$ |
| $e_f$ | standard error of $l_f$ |
| $D_j$, $S_j$ | difference of the two fields in cell $j$, and its uncertainty |
| $\sigma_j$, $n_j$ | robust spread and number of the differences in cell $j$ that are left after clipping |
| $L_f$ | scale of field $f$, which sets the priors of its background |
| $\sigma_f$ | [noise](../methods/noise-estimation.md) of field $f$, the multiscale estimate |
| $P_k$ | width of the prior of term $k$, in units of $L_f$ |
| $h$, $M$ | the fields of a group with a measured gain, and their number |
| $A_f$, $\eta_f$ | anchor of field $f$ from the catalogue, and its error |
| $E_s$ | light that the spectrum of catalogue star $s$ gives |
| $F_{f,s}$ | light of catalogue star $s$ measured in field $f$ |
| $m$ | number of catalogue stars used in a field |
| $R$ | disagreement of an overlap |

### The correction

$$
v' = g_f \thinspace v + B_f(u, w), \qquad
B_f(u, w) = b_0 + b_1 u + b_2 w + b_3 u^2 + b_4 u w + b_5 w^2
$$

$$
u = \frac{x - X + \frac{1}{2} - \frac{W}{2}}{W/2}, \qquad
w = \frac{y - Y + \frac{1}{2} - \frac{H}{2}}{H/2}
$$

Code: `engine/src/mosaic/match.cpp`, functions `corrected_sample` and `field_background`.
Source: [S3] for planes; the terms of the second degree are Starbench's choice: they suit fields
whose overlaps surround them.

`background` at Constant uses $b_0$ alone, at Plane $b_0$ to $b_2$, at Curved all six.

### Star pairs

The stars of an overlap are [found](../methods/star-detection.md) in the first field and measured in
both fields at the same places, with the same circle and the same ring for the background. Both
follow the star width (FWHM) of the field with the wider stars, up to 2.5 times what the narrower
ones would ask for. On a nebula the background from the ring is not quite right; with the same ring
the error is nearly the same in both fields and drops out of the ratio. A star counts if it is
usable in both (not saturated, not blended, not at an edge), if both measured centres lie within
half a star width (FWHM) or 1 pixel of each other, whichever is more, and if its surroundings have
data in both fields. In each channel its light must be more than three times its uncertainty in
both. It then gives

$$
r_i = \ln F_{p,i} - \ln F_{q,i}, \qquad
V_i = \left(\frac{\varepsilon_{p,i}}{F_{p,i}}\right)^2 +
\left(\frac{\varepsilon_{q,i}}{F_{q,i}}\right)^2 + 0.01^2
$$

Code: `engine/src/mosaic/match.cpp`, function `measure_overlap`.
Starbench's choice: the 1 % stands for what a stack does to stars beyond its noise.

### The gains

If the gains are right, star $i$ is equally bright in both fields: $l_p - l_q = -r_i$. All pairs of
all overlaps go into one solution:

$$
\min \left( \sum_i \frac{\omega_i}{V_i} \left(l_p - l_q + r_i\right)^2 +
\sum_f \frac{l_f^2}{0.3^2} \right)
$$

Code: `engine/src/mosaic/match.cpp`, function `solve_gains`.
Source: [S1] for the solution over all overlaps with a prior on gains of 1; [S4] and [S5] for the
weights $\omega_i$; the star pairs are Starbench's choice: the sky around each star is taken off, so
the gains do not depend on the backgrounds; the logarithms and the width 0.3 of the prior are
Starbench's choice: the code gives no reason.

[Least squares](../methods/least-squares.md) describes how the weights are renewed, so that a wrong
pair loses its influence. A gain is used only if the stars pin it:

$$
e_f = \sqrt{\left(N^{-1}\right)_{ff} \max(1, \chi)}, \qquad
\chi = \frac{\sum_i \omega_i t_i^2}{\sum_i \omega_i}, \qquad
t_i = \frac{l_p - l_q + r_i}{\sqrt{V_i}}
$$

Code: `engine/src/mosaic/match.cpp`, function `solve_gains`.
Source: [S2] for using a gain only where it is known to 2 %; the error is Starbench's derivation: the
[error of a least-squares result](../methods/least-squares.md), enlarged where the pairs scatter
more than their uncertainties say.

A gain with $e_f \ge 0.02$ is held at 1, and the others are solved again. So is a gain with fewer
than 5 star pairs, unless the catalogue ties it. This often happens to narrowband fields, which show
few stars; only their background is matched. The console names these fields.

### The cells

Each overlap is cut into square cells of 8 to 64 pixels. Stars are left out if `gains` is on.
Outliers are clipped three times: values more than three robust standard deviations from the median
of the cell. A cell counts only if at least a quarter of its pixels, and no fewer than 16, can be used
before and after the clipping. The pixels that are left in a cell give

$$
D_j = \mathrm{med}\left(g_p v_p - g_q v_q\right), \qquad
S_j = \frac{1.2533 \thinspace \sigma_j}{\sqrt{n_j}}
$$

Code: `engine/src/mosaic/match.cpp`, function `measure_cells`.
Starbench's derivation: $S_j$ is the [error of a median](../methods/robust-statistics.md); $\sigma_j$
is 1.4826 times the median absolute deviation. A very small least value keeps $S_j$ above 0 in data
without noise.

### The backgrounds

After the correction the two fields must agree in each cell: $B_p - B_q = -D_j$. Again everything
goes into one solution, with $B_p$ and $B_q$ taken at the centroid of the pixels used:

$$
\min \left( \sum_j \frac{\omega_j}{S_j^2} \left(B_p - B_q + D_j\right)^2 + \sum_f \sum_k
\frac{b_{f,k}^2}{\left(P_k L_f\right)^2} \right), \qquad L_f = \max\left(\sigma_f, \thinspace
\frac{\mathrm{med} \lvert v \rvert}{1000}, \thinspace 10^{-9}\right)
$$

Code: `engine/src/mosaic/match.cpp`, functions `solve_backgrounds` and `match_fields`.
Source: [S3] for planes from the differences of overlapping images, solved together; [S2] for weak
priors; [S4] and [S5] for the weights $\omega_j$; the widths $P_k$ are Starbench's choice: data that
pin a term outweigh them.

Here $k$ is the number of the term, with $P_0 = 10^6$, $P_1 = P_2 = 10$ and
$P_3 = P_4 = P_5 = 3$: the solution expects slopes of up to about ten times $L_f$, and smaller
bends. A term that the overlaps of a field cannot show is held at 0. The cells of the first channel
decide for all channels, so that every channel of a field has the same terms:

| Term | Free if the field has |
|---|---|
| $b_0$ | an overlap |
| $b_1$ (slope along $u$) | 4 cells with $u < -1/3$ and 4 with $u > 1/3$ |
| $b_2$ (slope along $w$) | 4 cells with $w < -1/3$ and 4 with $w > 1/3$ |
| $b_3$ ($u^2$) | $b_1$ free and 4 cells with $\lvert u \rvert \le 1/3$ |
| $b_4$ ($u w$) | $b_1$ and $b_2$ free |
| $b_5$ ($w^2$) | $b_2$ free and 4 cells with $\lvert w \rvert \le 1/3$ |

Code: `engine/src/mosaic/match.cpp`, function `free_terms`.
Source: [S2] for a slope only along an axis with overlaps on both sides; the third of the half width
from which a cell counts as lying on one side is the same as there, and the numbers of cells are
Starbench's choice: the code gives no reason.

A field at the end of a row, with its cells on one side only, therefore has no slope along the row.
The report names the held gains, the held slopes and, with Curved, the held bends as `x^2`, `x y` and
`y^2`.

### What stays in place

The overlaps fix only the differences between the corrections. Reference (`reference`) decides about
the rest, for each group of fields that hang together through overlaps:

- **Most overlaps** or **Field** (`reference_field`): this field keeps $g = 1$ and $B = 0$. In a
  group without the named field, the one with the most overlaps does.
- **None (mean of all)**: the measured gains of a group are divided by their geometric mean, and one
  common surface is added to its backgrounds, so that they are 0 on average.
- **Catalogue stars**: as with None for the backgrounds; the gains are tied as described below.

$$
g_f \leftarrow \frac{g_f}{\left(\prod_h g_h\right)^{1/M}}
$$

Code: `engine/src/mosaic/match.cpp`, functions `match_fields` and `centre_backgrounds`.
Starbench's choice: no field keeps its values, and the corrections are 0 on average.

### Catalogue stars

With Reference "catalogue" the stars of the star catalogue tie the gains. `catalogue_anchors` asks,
per field, the spectrophotometric colour calibration (`fit_colour_to_catalogue`, the same star
query, catalogue spectra, photometry and rejection; no second path) with the camera not known, so
ideal red, green and blue bands, and with stars with a catalogue spectrum only (a black body from a
colour index has no scale of its own).

Per channel, the anchor of a field says how bright its stars are against their spectra:

$$
A_f = \mathrm{med}_s \ln \frac{F_{f,s}}{E_s}, \qquad
\eta_f = \frac{1.2533 \cdot 1.4826}{\sqrt{m}} \thinspace \mathrm{med}_s
\left\lvert \ln \frac{F_{f,s}}{E_s} - A_f \right\rvert
$$

Code: `engine/src/mosaic/anchor.cpp`, function `catalogue_anchors`.
Source: [S6] for tying every field of a mosaic to one scale through spectra; the median is
Starbench's choice: the code gives no reason. $\eta_f$ is the
[error of a median](../methods/robust-statistics.md).

$E_s$ is the [light of the spectrum](../methods/synthetic-photometry.md) in the band of the channel.
A mono field is compared with the sum of the three bands. Your camera sees other bands, but the same
ones in every field, so the differences between the fields hold as long as the colours of their
stars are alike. Between neighbouring fields these differ little. In the solution of the gains each
field gets one more term,

$$
\frac{\left(l_f + A_f\right)^2}{\eta_f^2 + 0.01^2}
$$

Code: `engine/src/mosaic/match.cpp`, function `solve_gains`.
Starbench's choice: the 1 % is the uncertainty of the catalogue's scale from one field to the next
and keeps the catalogue from outweighing well-measured overlaps.

No field is fixed. At the end all measured gains, across the groups, are divided by their geometric
mean. A gain that the overlaps pin follows the overlaps, and one that they leave open follows the
catalogue.

### Report

The step between two fields is given before and after the matching, in the units of
[Join Fields](field_join.md#the-step-between-two-fields). For each overlap the residuals of the
cells tell whether the correction fits:

$$
R = 1.4826 \thinspace \mathrm{med}_j \left\lvert \frac{B_p - B_q + D_j}{S_j} \right\rvert
$$

Code: `engine/src/mosaic/match.cpp`, function `match_fields`; `engine/src/mosaic/least_squares.h`,
function `robust_scale`.
Starbench's choice: the code gives no reason.

Near 1 the differences that are left are as large as the noise of the cells makes them. The cells of
all channels count together. Two fields **disagree** if $R$ is above 3 and above three times the
median of all overlaps. The **misfit** of a field is the median $R$ of its overlaps. A field with
two or more overlaps that all disagree is named as one that fits none of its neighbours: its
background has a shape that the correction cannot follow, or it is damaged, for example by clouds or
a bad flat. Look at it, or leave it out.

The report also gives the distance of the star pairs of each overlap, as a root mean square in pixels
of the grid. If it is large, refine the placement in
[Reproject to Sky Grid](sky_grid_reprojection.md).

### Accuracy

Where the seeing of the fields differs, the common circle holds a little more of the light of the
narrower stars, because real stars have wide wings. The gains between such fields are then off by
1 % to 4 % with widths of 3 and 4 pixels, also without a nebula. This is a calculation for Moffat
profiles with exponents from 4 (1 %) down to 2.5 (4 %); where the widths differ more, so do the
gains. Fields of equal star width have no such error.

Tests on made-up fields, on the CPU:

- `tests/field_match_test.cpp`: in a mosaic of nine fields every gain is found to better than 1 %,
  and the steps that are left are below 0.1 times the noise.
- The same file: over a bright nebula of narrow knots, with Gaussian stars of 3 and of 4 pixels, the
  gains are found to better than 2 %.
- The same file: in a row of eight fields the error of the last one is less than a quarter of what it
  is when each field is matched to the one before it.
- `tests/field_anchor_test.cpp`: groups without a common overlap, tied by made-up catalogue stars,
  end up equally bright within 1 %.

## Edge cases, NaN and colour

Refused, with a message that says what to do:

- fewer than two fields, a field on no sky grid, fields on different grids, fields with different
  numbers of channels, and two fields with the same box;
- an image that is not one of the fields, and a reference field that is not among them;
- with Catalogue stars: a field with other than one or three channels, a field in which fewer than 10
  stars with a spectrum can be measured, and a field whose header names a narrowband filter;
- the mask of a layer, which has no place on a sky grid.

To know the filter, the program reads the header keywords FILTER, FILTER_R, FILTER_G and FILTER_B.
It knows H-alpha, O III and S II by names such as Ha, H-alpha, O3, OIII, S2 and SII, also with a
bandwidth behind them ("Ha 7nm"). A field without these keywords, or with another name in them, is
not refused by this check.

What happens to the pixels:

- NaN: stays NaN. A pixel counts as data in an overlap only if all its channels are finite.
- Values outside 0 to 1: are kept, and the correction can create them. Nothing is clipped to that
  range.
- Colour, alpha and further channels: each channel has its own gain and background.
- A field whose correction is none keeps every bit of its samples on the CPU.
- A field that overlaps no other keeps its values; with Catalogue stars it gets its gain and keeps
  its background.

## GPU

<!-- BEGIN GENERATED GPU field_match -->

The process runs on the CPU only.

<!-- END GENERATED GPU field_match -->

The time goes into finding and measuring the stars. The page
[GPU exactness](../methods/gpu-exactness.md) describes the processes that use a GPU device.

## From the command line and Python

- `starbench-cli match-fields matched grid1.xisf grid2.xisf grid3.xisf --background plane` writes the
  corrected fields into the folder `matched` under their own names; see [Command line](../cli.md).
  `--reference` takes one of the files, `mean` or `catalogue`.
- `starbench.match_fields({"Field 1": field1, "Field 2": field2}, background="plane")` returns the
  corrected images under `"fields"` and the report under `"messages"`; see [Python](../python.md).
  The images given stay as they are.

## Sources

The code names these sources for the study of mosaics and for this process; no code was taken from
any.

- [S1] M. Brown and D. G. Lowe, "Automatic panoramic image stitching using invariant features",
  International Journal of Computer Vision 74 (2007), 59-73. Used for: gains by least squares over
  all overlaps with a prior on gains of 1.
- [S2] Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  <https://github.com/setiastro/setiastrosuitepro>), `mosaic_master.py`,
  `solve_global_panel_match`. Used for: a gain only where the overlaps pin it to 2 %, a slope only
  along an axis with overlaps on both sides of the centre, and weak priors for the rest.
- [S3] Montage (California Institute of Technology, BSD-3-Clause,
  <http://montage.ipac.caltech.edu>), `mBgModel`, and its
  [tutorial](https://irsa.ipac.caltech.edu/Montage/docs/m101tutorial.html). Used for: planes fitted
  to the differences of overlapping images and solved together.
- [S4] P. J. Huber, "Robust estimation of a location parameter", Annals of Mathematical Statistics 35
  (1964), 73-101. Used for: the first weights.
- [S5] A. E. Beaton and J. W. Tukey, "The fitting of power series, meaning polynomials, illustrated
  on band-spectroscopic data", Technometrics 16 (1974), 147-185. Used for: the last weights.
- [S6] J. Conejero, PixInsight Forum, thread "The New MultiscaleGradientCorrection Tool", post of
  2024-12-03,
  <https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/>
  (prose only; no code read). Used for: the tie of every field to one flux scale through spectra.

## See also

- [Mosaics](../user/mosaics.md), the three steps together
- [Reproject to Sky Grid](sky_grid_reprojection.md) and [Join Fields](field_join.md)
- [Least squares](../methods/least-squares.md), how all fields are solved together
- [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md), which measures
  the catalogue stars
- [Linear Fit](linear_fit.md), to match two images of the same field
