<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Interpolation

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Registering frames

<!-- MOVED FROM docs/architecture.md 4658-4703 -->

**Resampling** (`resample_frame`) computes every pixel of the result on the reference's grid
from the frame at the transformed position, with the interpolations of the layer transforms
(`engine/src/sampling/interpolation.h`, moved there from the layer transform and used by both):
nearest, bilinear, bicubic or Lanczos-3 (default), the last two clamped to the range of the samples
they use, and widened by the scale of the map along each axis when it shrinks. A result pixel whose
source lies outside the frame is NaN. A NaN or infinite sample of the frame (from calibration, a
dead flat pixel) makes NaN only the result pixels whose source lies inside that very pixel; for the
other pixels whose kernel reaches it, it counts as unknown: the value is the sum over the finite
samples divided by the sum of their weights (normalised convolution, H. Knutsson and C.-F. Westin,
CVPR 1993), the nearest sample if those weights sum to less than a quarter, and clamped to the
range of the finite samples used. So a NaN spreads no further than itself and no Lanczos ringing
comes from the hole; where all samples are finite and the ringing limit is 1, the value is the
same as the layer transform's.

- *Ringing limit* (`ringing_limit`, 0 to 1; 0.3 by default wherever frames are resampled onto a
  reference or a sky grid: registration in the engine, Python, Star Alignment, MCP and the command
  line, the Preprocessing plan, the sky mosaic and Sky Grid Reprojection). Layer transforms and
  the geometry processes (Rotate, Resample, Crop) have no ringing limit: they clamp to the range of
  all the samples the kernel uses, so their results differ from registration's at the default.
  Next to a bright star the negative lobes of Lanczos and bicubic kernels dig dark rings into the
  sky, which the clamp to the range of the samples used does not stop, since the kernel reaches
  the dark sky beyond the ring. With a limit t below 1 the value is held to [n_lo - t (n_lo -
  s_lo), n_hi + t (s_hi - n_hi)], with n_lo and n_hi the lowest and highest of the nearest samples
  and s_lo and s_hi those of all samples the kernel uses: 0 allows nothing beyond the nearest
  samples (as bilinear, but with the kernel's sharpness inside), 1 is the clamp alone. The nearest
  samples are the two on each side of the source point along each axis, and along an axis where
  the kernel is widened by f >= 2 (a reduction), floor(f) on each side: the most that always lie
  within the widened kernel's central lobe, which reaches f samples each way. The value of a
  widened kernel is an average over that lobe; held to the four nearest samples it could lie far
  from it (rows 0, 1, 1, 0 reduced by four gave 0.7 against the kernel's 0.5, and the light made
  could not be taken back: the mean of binary noise rose by 0.047 of its standard deviation at a
  reduction by 4, 0.006 at 3; periodic patterns of periods 2 to 10 rose by up to 0.11 at 4, 0.05
  at 3 and 0.004 at 2, nothing measurable below 2). With floor(f) every one of those patterns and
  noises keeps the unclamped kernel's sum to rounding, at reductions by 1.3 to 4. Below a
  widening of 2, which covers registration at ordinary scales, the result is the same as with the
  four nearest samples, bit for bit; round(f) would also take samples from the negative lobes from
  1.5 on, ceil(f) already at 1.03 (rings next to a 500 σ star 5 % deeper there). Measured with
  Lanczos-3 and t = 0.3 at reductions by 1.5 / 2 / 3 / 4 (by 1.5 the rule is that of the four
  nearest): the level of Gaussian and Poisson noise within 0.0001 of the result's standard
  deviation of the unclamped kernel's and its standard deviation within 0.1 % of it (0.9995
  of it at 4 with the four nearest); the light of Gaussian stars of FWHM 1.2 to 8 on a flat sky
  kept exactly (with the plain clamp 1.18 / 1.34 / 1.52 / 1.59 at FWHM 1.2); next to 500 σ stars
  of FWHM 1.2 on noise the darkest pixel within 6 result pixels −3.5 / −5.6 / −8.8 / −13.3 times
  the result's noise (the four nearest −3.5 / −4.9 / −7.0 / −10.4, the clamp alone −4.5 / −6.5 /
  −10.1 / −14.8, the unclamped kernel −25 / −29 / −26 / −21), the light within 8 pixels that of the
  unclamped kernel (the four nearest kept 0.4 % more at 3).

## Edge cases

## Accuracy

## Sources
