<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Match Fields

This page holds text moved from the former documentation and is not rewritten yet.

`field_match` · Menu: Mosaic · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1685-1716 -->

**Match Fields** brings fields on one grid to one brightness and background, so that the join
shows no seams. Each field gets one correction, value × gain + background, and all corrections
come from one solution over every overlap at once, so that an error does not pile up along a
row of fields. With Gains on, the gain of each channel comes from the stars that can be measured
in both fields of an overlap (saturated stars and stars with a neighbour left out, outliers
weighed down); a gain the stars do not pin to 2 % stays 1 and the console says so, as it does
for narrowband fields with few stars. The background comes from the differences of the fields in
small cells of the overlaps, stars left out: a Constant, a Plane (the default) or Curved, a
plane with a gentle bend. A slope needs overlaps on both sides of the field; one that no overlap
shows stays 0, and the console names it. Reference names the field that keeps its values (the
one with the most overlaps by default), or none, when the corrections are 0 on average, or
Catalogue stars: the stars of the star catalogue with a spectrum say how bright each field's
stars should be (through the star gathering and photometry of the Spectrophotometric Colour
Calibration), which measures every gain once more. Gains the overlaps cannot pin are then found,
and fields that no overlap ties share one brightness; the mean gain stays 1 and the backgrounds
are 0 on average. Each field needs at least 10 catalogue stars with a spectrum that it shows
unsaturated. A field taken through a narrowband filter is refused, and so is every field when
the catalogue cannot give its stars (offline, without them stored); the fields are then not
matched another way: choose another reference. The catalogue gives no sky background, so a
gradient all fields share stays. Fields that overlap none of the others are matched as groups of
their own, with a warning. Tick the
fields and press Apply to All Fields: every field gets a step of its own history, and every
step keeps the whole solution, so a process icon from any of them corrects any of the fields
again without the others, and undo takes one field back. A field not among the ticked ones is
refused. The table under the settings lists each field's gain and its error, the stars that
measured it, its offset, the slopes held at 0, its noise after the correction and its misfit;
the console lists the same and, for every overlap, the step between its fields in units of the
noise before and after, and names an overlap or a field that fits none of its neighbours. The
noise in the header is scaled by the gain, so that Join Fields weighs the fields by their noise
after the matching. Join the fields afterwards, then take off a gradient that all fields share,
which the matching cannot see, with Gradient Removal on the mosaic. With a selection on, only
the selected part of a field is corrected: switch it off first.

## Parameters

<!-- BEGIN GENERATED PARAMETERS field_match -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Solution | `solution` | Fine tuning | one of `solve`, `given` | `solve` | | Solve finds the corrections from the fields. Given takes them from Given solution and reads no other image; every step stores its solution in this form.<br>`solve` (Solve): Solves the corrections from the fields.<br>`given` (Given): Uses the corrections in Given solution; the image must be one of its fields. |
| Fields | `fields` | | text of at most 32000 bytes: the names of images, one per line | empty | | The fields of the mosaic, among the open images on one sky grid (one name per line on the command line), the image the process acts on among them. Match every field of one mosaic together: one filter at a time. |
| Gains from stars | `gains` | | `true` or `false` | `true` | `solution` is `solve` | On (the default), each field's gain is measured, channel by channel, from the stars of its overlaps. Off, every gain stays 1 and only the backgrounds are matched: for fields of one night through one sky. |
| Background | `background` | | one of `constant`, `plane`, `curved` | `plane` | `solution` is `solve` | The background each field may differ by: a constant, a plane (the default), or a gently curved surface for fields whose overlaps surround them.<br>`constant` (Constant): An offset per field.<br>`plane` (Plane): An offset and a slope along each axis; a slope the overlaps cannot show stays 0.<br>`curved` (Curved): A plane and a second-degree bend, held gently towards the plane: for fields with overlaps all round. |
| Reference | `reference` | | one of `most_connected`, `field`, `mean`, `catalogue` | `most_connected` | `solution` is `solve` | Which field keeps its values: the one with the most overlaps (the default), the field named below, or none, so that the corrections are 0 on average; or the star catalogue ties the gains.<br>`most_connected` (Most overlaps): The field with the most overlaps keeps its values.<br>`field` (Field): The field named in Reference field.<br>`mean` (None (mean of all)): No field keeps its values; the corrections are 0 on average.<br>`catalogue` (Catalogue stars): The spectra of the catalogue's stars tie every field's gain; the mean gain is 1, the backgrounds 0 on average. Asks the star catalogue. |
| Reference field | `reference_field` | | text of at most 1024 bytes: the name of an image | empty | `reference` is `field`, and `solution` is `solve` | The field that keeps its values, one of the fields. Used with Reference: Field.<br>Examples: `Panel 1` |
| Given solution | `given_solution` | Fine tuning | text of at most 32000 bytes | empty | `solution` is `given` | The corrections of every field of a mosaic, as a step stores them: the grid on the first line, then one line per field with its box on the grid, per channel its gain and six background terms, and its name. |

<!-- END GENERATED PARAMETERS field_match -->

## Method

## Mosaics

<!-- MOVED FROM docs/architecture.md 8564-8666 -->

**Match Fields: the model.** Each field f gets one correction per channel, v' = g_f v + B_f(u,
w), with u and w running from -1 to 1 across the field's box: B = b0 + b1 u + b2 w for a plane
(the default), b0 alone for a constant, and b3 u^2 + b4 u w + b5 w^2 besides for Curved, the
second degree held small by a prior (below). The corrections come from one solution over every
overlap at once, never field by field along a chain: an error of one overlap then spreads over
all fields instead of piling up along a row (on a row of 8 made-up fields the error of the last
is about five times smaller than when each is matched to its neighbour,
`tests/field_match_test.cpp`). An overlap is a pair of fields whose boxes meet and share at
least 64 pixels with data.

**Two solves.** The gains come first, from stars, because the backgrounds of the cells depend
on them; the gains do not depend on the backgrounds, which the annulus of each star takes off.
*Gains*, per channel: the stars of each overlap are found in the first field and both fields
are measured at those places with one aperture (`measure_star_fluxes`); both fields lie on one
grid, so no pattern matching is needed, and a pair counts only where the two fitted centres lie
within max(1, FWHM / 2) pixels, the star is usable in both (not saturated, not blended, not at
an edge) and its annulus has data in both. Each pair gives r = ln F_a - ln F_b with the variance
of its two relative uncertainties plus 0.01^2; the unknowns ln g are solved by weighted least
squares with a prior of standard deviation 0.3 on ln g = 0, reweighted (one round of equal
weights, two of Huber's with k = 2, three of Tukey's biweight with c = 4.685, the residuals in
units of 1.4826 times their median absolute value). *Backgrounds*, per channel: each overlap is
cut into cells of a quarter of its shorter side (8 to 64 pixels), the stars masked (1.5 FWHM + 1
pixel, twice that for a saturated star), the difference g_a v_a - g_b v_b clipped three times at
three robust standard deviations, and a cell with a quarter of its pixels left (at least 16)
gives its median at the centroid of its pixels, with the uncertainty 1.2533 sigma / sqrt(n). The
terms of all fields are solved together by the same reweighted least squares, with priors of 10
times the field's noise on the slopes, 3 times on the second-degree terms and 10^6 times on the
constant. Both solves are dense normal equations of the size of the number of fields (times six
for Curved), solved by Cholesky decomposition; for mosaics of tens of fields that takes far less
than the measurement.

**What is held.** A gain is held at 1 where the overlaps of its field give fewer than 5 pairs of
stars, or where its standard error (from the normal matrix, times the reduced chi-square where
above 1) is 2 % or more, and the system is solved again without it until no more are held; so
are all gains with Gains off. Narrowband fields often hold too few unsaturated stars in their
overlaps: their gains stay 1 and only the background is matched, which the console says, since
a gain from cell statistics would mix gain, background and seeing. A slope along x is held at 0
unless at least 4 cells of the field's overlaps lie at u < -1/3 and 4 at u > 1/3 (likewise along
y); a square term needs its slope free and 4 cells in the middle third as well, the cross term
both slopes. A field at the end of a row so keeps the slope along the row free and holds the
other. The report names every held term.

**The gauge.** The overlaps fix only the differences of the corrections. With a reference field
(the one with the most overlaps by default, else the one named), that field keeps g = 1 and B =
0. With none ("mean"), the measured gains are divided by their geometric mean, and the surface
the overlaps cannot see (the constant and the terms every field of a group has free) is chosen so
that the corrections, sampled on a 5 x 5 lattice of every box, have the least sum of squares.
Fields are split into groups connected by overlaps; each group is solved with a reference of its
own and named in a warning, and a field alone keeps its values. A gradient all fields share is
invisible to the overlaps: Gradient Removal on the joined mosaic takes it off.

**The catalogue as the gauge.** With Reference "catalogue" the stars of the star catalogue tie
the gains. `catalogue_anchors` asks, per field, the spectrophotometric colour calibration
(`fit_colour_to_catalogue`, the same star query, catalogue spectra, photometry and rejection;
no second path) with the camera not known, so ideal red, green and blue bands, and with stars
with a catalogue spectrum only (a black body from a colour index has no scale of its own). Per
channel the anchor is the median over the usable stars of ln(measured / expected), its error
1.2533 times 1.4826 times their median absolute deviation over the root of their number; a mono
field is measured as three equal channels against the sum of the three bands. The camera's own
curve differs from that, but alike in every field, so the differences between fields, the only
part that counts, stay. In the gain solve each anchored field gets one more row, ln g_f = -anchor
with the weight 1 / (error^2 + 0.01^2), the floor standing for the colour term that the mix of
star colours leaves between fields; no field is fixed, the solution is shifted so that the mean
log gain is 0, and the backgrounds take the mean gauge. So gains that the overlaps pin follow
them (their pairs are many and precise), gains the overlaps leave open follow the catalogue
instead of being held at 1, and groups that no overlap connects come onto one scale. A field
needs at least 10 stars with a spectrum that it shows unsaturated. Refused, with "Choose another
Reference", and never replaced by another gauge: a field whose header names a narrowband filter
(FILTER, or FILTER_R, _G, _B: H-alpha, [O III], [S II]; its band holds a line the catalogue's
continuum spectra do not), a field of other than 1 or 3 channels, too few stars, and every field
when the catalogue gives no stars (offline without them stored). The anchors are measured when
the solution is settled, so a replay of the step needs no catalogue. The catalogue gives gains
only: a sky background from star catalogues is not possible (they hold the light of the stars,
not the surface brightness between them; that would need a survey image of the sky, as a
gradient reference does, which is not built here).

**Settling and replay.** With Solution "solve" the process solves the fields its parameter names
once (a cache keyed by the parameters and the identity of the images serves all fields of one
Apply to All Fields), and `settle_with_images` writes the whole solution into the parameters as
Solution "given" with its text: the grid and per field its box, channels and per channel the gain
and six terms. Each field finds its correction by its box. The history and a process icon so
correct any of the fields again without the others, and an icon from any field's step corrects
every field, as Apply to All Fields did. `ExecutionContext::target_name` gives the name of the
target; a target not among the fields is refused, and a field whose box is none of the
solution's as well. The correction scales the noise keywords (NOISEnn, MNOISEnn) by the gain, so
that Join Fields weighs the fields by their noise after the matching, and adds a HISTORY line.

**The report.** Per field its gains with their errors and stars (and those held), the pairs'
centre distance, its background terms and the held ones, its noise after the matching and its
misfit; per overlap the step before and after in the units of Join Fields (the median difference
over the noise of the difference, the noise after a correction being the noise before times the
gain). An overlap disagrees when 1.4826 times the median absolute value of its cells' residuals
over their uncertainties exceeds 3 and three times the median of all overlaps; a field's misfit
is the median of its overlaps', and a field all of whose two or more overlaps disagree is named
as fitting none of its neighbours (a field with a gradient of its own that the model cannot
follow, or with a wrong solution). The process window shows the same as a table
(`app/src/match_panel.cpp`).

**Masks, selections, devices.** A mask has no place on a sky grid and is refused; a selection
limits the correction as for every process, which the help advises to switch off. There is no
GPU path: the time goes into finding and measuring stars on the CPU, and the correction itself
is one multiply and add per sample, which a device would not speed up beyond the cost of the
transfer. Memory: the fields, which are open anyway, and per overlap two crops.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU field_match -->

The process runs on the CPU only.

<!-- END GENERATED GPU field_match -->

## From the command line and Python

## Sources

## See also
