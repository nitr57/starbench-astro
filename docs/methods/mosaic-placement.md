<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Mosaic placement

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Mosaics

<!-- MOVED FROM docs/architecture.md 8446-8490 -->

**Placement from the stars of the overlaps.** Solutions that are off by a fraction of a pixel,
or that leave a distortion, show stars twice where two fields overlap. With Placement "refined"
`refine_placement` gives each field a correction D(u, w) of the grid pixels where its solution
puts its content, along x and y the sum of the terms 1, u, w, u^2, u w, w^2 (u and w from -1 to 1
across the field's box), of which the model keeps the first (Shift), three (Affine, the default:
shift, scale, rotation and shear) or all six (Second degree). *Pairs*: each overlap of two
boxes is put onto the grid from both fields by their solutions alone; the stars are found in the
first and measured at their places in both with the star measurement of Match Fields, the
second with a search radius of 12 pixels, so that the distances before the refinement are those
Match Fields reports for the same overlap; within each overlap an affine fit with Huber's and
then Tukey's weights drops pairs taken for another star. *Solution*: every pair gives D_a(P_a) -
D_b(P_b) = P_b - P_a; one weighted least squares over all pairs of all overlaps, reweighted as
Match Fields' solves are, gives every free term of every field at once, never field by field
along a chain, with a weak prior of 1000 pixels on each term. *What is held*: a field whose
overlaps give fewer than 3 pairs keeps its solution; a slope along x needs at least 5 pairs at u
< -1/3 and 5 at u > 1/3 (likewise along y), a square term its slope and 5 pairs in the middle
third, the cross term both slopes; a field on the grid already keeps its place and the others
are placed against it. *Gauge*: per group of fields connected by overlaps, either the mean
correction is none (a constraint row of large weight per term that every field of the group has
free), or the field with the most pairs keeps its solution. The errors are the scatter of the
pairs (1.4826 times their median absolute residual) times the root of the diagonal of the
inverse normal matrix. The correction is composed into the map of the reprojection, so a field
is resampled once. *Report*: per field its shift at the centre with its error, its largest
correction over the box, its pairs and what was held; per overlap the root mean square distance
of its pairs before and after, in pixels of the grid and arcseconds, its rejected pairs, and
whether it disagrees: an rms after the refinement above both 0.25 pixel and three times the
median of all overlaps (a field whose solution is wrong, or a distortion the model cannot
follow). On made-up fields with known errors of up to 0.8 pixel, a rotation and a scale
(`tests/field_placement_test.cpp`) the pairs of every overlap end within 0.06 pixel rms, a row of
eight fields shows no growth of the error along the row, and in the joined mosaic no star of an
overlap is wider than the truth's by 2 % or more (Lanczos-3 alone widens a star of 3 pixels by
about 1 %), where the solutions alone widen them by more than 5 %.

**Where the refinement lives.** In Reproject to Sky Grid, not in a process of its own after it.
A field on the grid is never resampled again, and a correction applied after the reprojection
would resample every field twice, which widens stars and correlates the noise once more. In the
reprojection the correction is one more term of the map. The parameter Placement "refined" is
settled like the automatic grid: the step and a process icon keep Placement "recorded" with the
text of every field's correction (`placement_solution_text`: the grid, then per field its box,
six terms along x and six along y and its name), so undo takes one field back, a replay and an
icon need none of the other fields, and an icon dropped on any field of the mosaic finds that
field's correction by its box. A field whose box is none of the recorded ones is refused, as is
a recorded text of another grid. The user sees one step per field with its correction in the
console; a process of its own would have shown a second step per field that changes nothing
visible but the next resampling.

## Edge cases

## Accuracy

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 8668-8676; 8677-8680 segments 1, 2 reworded, 3, 4 reworded; 8681-8686 segments 1, 3, 5, 7, 8 reworded, 9; 8687-8706 -->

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

<!-- LINK DEFINITIONS FROM docs/architecture.md 15172 -->

[montage-planes]: https://irsa.ipac.caltech.edu/Montage/docs/m101tutorial.html
