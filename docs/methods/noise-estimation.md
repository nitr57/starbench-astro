<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Noise estimation

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Image statistics

<!-- MOVED FROM docs/architecture.md 1765-1793 -->

The noise is the engine's noise estimate (`detail::estimate_noise_support` in
`multiscale/noise_estimate.h`), the one of the calibration's NOISE keywords, of the integration's
noise weights and of the thresholds of Wavelet Noise Reduction, Wavelet Sharpening and the
chrominance noise reduction of LRGB Combination. It follows J.-L. Starck and F. Murtagh,
"Automatic noise estimation from the multiresolution support", PASP 110 (1998) 193-199: a
coefficient of starlet layer j is significant when |w_j| ≥ 3 σ e_j, and σ is the standard
deviation of w_1 / e_1 over the samples where none of the first J layers is significant, divided
by c_J, the narrowing that the cut itself gives white Gaussian noise (0.98529 for J = 2 to 4,
computed by quadrature of the correlated layers). Since the support depends on σ, the estimate is
the σ that reproduces itself, searched from the first-layer MAD (1.4826 × MAD of w_1 / e_1, D. L.
Donoho and I. M. Johnstone, Biometrika 81, 1994) by the iteration of the paper, safeguarded by
bisection where the iteration cycles. J = 4 is tried first, then 3 and 2: an estimate counts when
at least 5 % of the usable samples (and 64) are outside the support, which on a field crowded
with stars needs fewer layers. If none qualifies the first-layer MAD is the result. Where the MAD
alone reads stars, nebulae and hot pixels as noise, and misreads uniform and quantised noise (by
up to a half for noise of 0.3 of a quantisation step), the support leaves the structure out and
the standard deviation measures any noise that is independent from pixel to pixel; it is right
to within about one percent on such planes. The layers are computed per tile of 256 × 256 samples
with a margin, in single precision, without holding planes; each thread takes tiles in turn and
keeps its own layers and counts, which are added at the end; the sums are of integers, so the
result does not depend on the threads (its bits on fixed planes are tested); planes above 2^16
usable samples finish the search on
fine bins of the significance, within a few 1e-5 of the exact search (the comment at the top of
`multiscale/noise_estimate.h`). Of a region the estimate takes the rectangle, with the mirror rule
at its edges; with a mask or a range, or where samples are not finite, the smoothing is
normalised over the usable pixels (those chosen, finite and in range) and only usable pixels are
measured. It assumes noise that is independent from pixel to pixel, as in a linear image before
any smoothing: noise correlated by interpolation (demosaicing, registration, resampling) has less
power in the first layer and reads low, by about half after bilinear-like interpolation.

## Edge cases

## Accuracy

## Sources
