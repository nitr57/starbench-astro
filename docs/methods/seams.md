<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Seams

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Mosaics

<!-- MOVED FROM docs/architecture.md 8510-8546 -->

**Seam lines.** With Seam "seam_line" (off by default) each pixel of an overlap comes from one
field, chosen by `seam_labels` (`engine/src/mosaic/seam.cpp`): a watershed by flooding from
markers. A pixel one field covers alone is that field's; in an overlap each field's depth is its
distance from the edge of its data (a distance transform on cells of 8 x 8 pixels, interpolated),
and where the deepest field is deeper than the next by more than 128 pixels the pixel is the
deepest field's marker. The corridor between, across the middle of every overlap, is flooded
from the markers in the order of a level of 1024 steps: high where the two deepest fields agree
(the mean of their difference over 3 x 3 pixels small against its noise) and towards the middle,
so the fronts meet there. Stars, found in both fields of every overlap, are basins: discs of 2
FWHM + 2 pixels (twice that when saturated) widened by half the band, whose level rises from 0
at the star to 127 at the rim, below every other level, so the first front to reach a disc, or a
group of touching discs, takes all of it. Within 16 pixels of the edge of the shallower field's
data the level is 128, so no line runs along a field's edge. Every pixel with data gets exactly
one field that has data there, so corners of four or nine fields have no holes; a pocket no front
reaches takes the deepest field with data. *The band*: across each line the fields are mixed over
8 pixels by the smooth step of (4 + delta) / 8, delta the signed distance from the line, the
shares times the noise weights: wider than the two to three pixels over which Lanczos-3
correlates resampled noise, so the change of noise shows no edge, and narrower than the gaps
between the stars the line passes, so none of them falls into it. A star split by the line
would show the two fields' different profiles; a star whole from one field shows one profile
whatever the seeing of the other. The test measure: every pixel of a disc of 2 FWHM round the
star equals one field's value within 1e-6 (`tests/join_seam_test.cpp`); on a sparse sky every
star of the overlap is whole, on a crowded one at least 90 %; a group of discs that spans the
whole overlap is cut along its lowest ridge between stars, and the report counts the stars in
the band.

**The noise of a seam line.** The mean of two fields of equal noise sigma has sigma / sqrt(2);
a seam line keeps one field's sigma, sqrt(2) = 1.41 times as much, and at a corner of four fields
2 times. The report gives per overlap the noise of the result, the median over the pixels of
the overlap of sqrt(sum(w_f^2 sigma_f^2)) / sum(w_f), the share of them that come from one
field alone, and the stars in the band; the test measures the noise of flat fields after the
join against it.
Coverage, the field index map, the step of every overlap and the HISTORY line are those of the
mean, the line named in it. Memory: one label of 16 bits per pixel of the canvas besides the
join, which `join_memory` adds. The flooding is sequential; the band and the join are parallel
by strips as for the mean. A GPU path would not help the labels (a priority queue), and the
join's weighted sum is memory-bound.

## Edge cases

## Accuracy

## Sources
