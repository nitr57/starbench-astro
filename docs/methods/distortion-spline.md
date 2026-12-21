<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Distortion spline

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Registering frames

<!-- MOVED FROM docs/architecture.md 4603-4656 -->

**Distortion** (`StarMatchingOptions::distortion`, off by default in the engine, the command line,
Python and the Star Alignment window; `engine/src/frames/distortion.{h,cpp}`). What the
optics distort differs between frames that are turned or shifted against each other, and no
matrix follows it: a field flattener's residual curvature leaves stars in the corners of a frame
turned by 180 degrees a pixel or more from their pairs. With the option, after the fit, a
thin-plate spline for each axis (J. Duchon, Lecture Notes in Mathematics 571, 1977; F. L.
Bookstein, IEEE Transactions on Pattern Analysis and Machine Intelligence 11, 1989) is fitted to
what the matrix leaves of the offsets of the pairs, with smoothing: weights w and an affine part a
solve (K + lambda V) w + P a = d, P^T w = 0, with K_ij = phi(|n_i - n_j|), phi(r) = r^2 ln r, V
the variances of the pairs relative to their mean and P the rows (1, u, v), the spline that
minimises the weighted squared misfit plus lambda times its bending energy (G. Wahba, Spline
Models for Observational Data, SIAM 1990). The nodes are the pairs, at most 300 spread over a grid
of 16 x 16 cells (the most precise of each cell first, in turns), in coordinates centred on them
and scaled to a root mean square distance of 1. lambda is chosen from 10 to 1e-5 in decades by
five-fold cross-validation, each held-out pair weighted by the inverse of its variance. The model
is kept only where it predicts held-out pairs clearly better than no correction at all (a
weighted error below 0.8 of it; the matrix fitted to all pairs already took what it can, so a
spline that fits only noise predicts worse) and where its correction, anywhere within the nodes,
reaches no further than the largest offset of the pairs plus half a pixel; it needs at least 30
pairs. The pairs that are not nodes (beyond the 300, the fainter ones of each cell) took no part in
the fit and test it once more: where there are at least 30 of them, each one's weighted squared
offset without the spline less the one with it is its gain, and the mean gain must lie 3 standard
errors above 0 (a paired test, which the noise of faint pairs dilutes but does not tip). So
frames without distortion keep the plain matrix, bit for bit. Pairs, matrix and spline
are then made again in turns (at most 10 rounds, until the pairs no longer change), so pairs the
matrix alone could not make, such as those in the corners, join as the spline predicts them.
Outside the rectangle of the nodes the correction is that of its nearest edge, never an
extrapolation. `FrameTransform::apply` adds the correction to the image of the matrix;
`invert` inverts the matrix and refines by fixed-point iteration (to 1e-9 pixels, at most 50
rounds), which a drizzle integration needs. The report gives the residual with and without the
spline. In the test with a cubic distortion of up to 1.8 pixels and a turn of 179.3 degrees the
matrix alone is 0.9 pixels off the true map at worst and 0.2 as root mean square; with the spline
0.06 and 0.02.

The spline is off by default because it cannot tell a distortion from a shift of the measured
positions. Where the stars are lopsided, as coma or a tilted sensor make them towards the corners,
the fitted centre lies off the centre of light by an amount fixed to the sensor, growing outwards
from the optical axis. Frames on the same side of the meridian share it, and their map is
unchanged; after a meridian flip the camera is turned by 180 degrees against the sky, so the shift
turns round with it, and where the optical axis is not the centre of the frame (a field flattener
at the wrong distance, a tilt) the two shifts do not cancel. That is what the stars of the flipped
frames show beyond the matrix, and the spline, seeing the same field on every pair, follows it as
it would a distortion: on synthetic frames with coma growing to the corners around an axis off the
centre, turned by 180 degrees, the projective matrix was 0.06 pixels off the true map as root mean
square (0.17 at worst), with the spline 0.065 (0.23 at worst). The
paired test above now leaves the matrix there on frames of the usual noise and keeps a spline for
a real lens distortion across the flip (0.01 to 0.02 pixels from the true map against 0.05 to 0.1
for the matrix), but on frames of very low noise the coma's field is measured as clearly as a
distortion and the spline is kept. Positions measured on the core alone (a centroid weighted by a
Gaussian narrower than the star) take less of the coma: a window of 0.85 times the star's width
lowered the error across the flip from 0.033 to 0.028 pixels, one of 0.5 times to 0.020, but on
symmetric stars the same windows widened the scatter of each position by 5 to 60 % (a window as
wide as the star is the maximum-likelihood position of a Gaussian, as the fit), so the positions
stay those of the fit.

## Edge cases

## Accuracy

## Sources
