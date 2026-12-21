<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Pixel rejection

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Combining frames

<!-- MOVED FROM docs/architecture.md 2265-2326 -->

**Rejection** works on the normalised samples of each pixel; the result is the mean of the samples
kept, summed in double precision in the order of the frames:

- `none`: every sample counts.
- `min_max`: the `min_max_low` lowest and `min_max_high` highest samples (1 and 1) are left out if
  at least one sample remains; equal samples are ordered by frame, so the same frames are counted on
  every run.
- `percentile_clipping`: in one pass, samples with m - x > `percentile_low` |m| or x - m >
  `percentile_high` |m| (0.2 and 0.1), m the median of the pixel's samples, are left out, unless
  that would leave out every sample (which takes an even number of samples, both middle ones
  beyond the limits). The code is `integrate_frames`' `percentile_clipping`
  (`detail::percentile_clipping` in `pixel_rejection.cpp`), which leaves out every sample there.
- `sigma_clipping`: samples with (median - x) / σ > `sigma_low` or (x - median) / σ > `sigma_high`
  (4 and 3), with σ the standard deviation (n - 1) of the samples kept, are left out, and the test
  is repeated while it leaves out samples, more than three remain and σ is above 0; it starts with
  three samples or more. This is `integrate_frames`' `sigma_clipping` (section "Integration"), with
  the same arithmetic; a pass that would leave out every sample leaves out none.
- `robust_sigma_clipping`: as `sigma_clipping`, with σ = 1.4826 x MAD of the samples kept and the
  test repeated until none is left out, fewer than three remain or σ is 0. `integrate_frames` names
  it the same.
- `winsorised_sigma_clipping`: as `robust_sigma_clipping`, with centre and spread from the samples
  winsorised at 1.5 σ: starting from the median and σ (or the standard deviation if the MAD is 0),
  the samples are clipped to centre ± 1.5 σ, centre and spread are set to the mean and the standard
  deviation (n - 1) of the clipped samples, the spread multiplied by 1.1334, and this is repeated
  until the spread changes by less than 0.05 % (at most 50 times). Winsorising follows J. W. Tukey
  and D. H. McLaughlin (Sankhya A 25, 1963) and its iteration P. J. Huber, Robust Statistics
  (1981); the factor 1.1334 = 1 / sqrt(0.778465) makes the spread estimate the standard deviation
  of normally distributed samples, 0.778465 being the variance of a standard normal variable
  winsorised at ± 1.5.
- `automatic` (default): `none` for 1 or 2 frames; for 3 to 5 `percentile_clipping`, and
  `min_max` for frames without a normalisation (bias and dark frames, for the reason measured
  below); `robust_sigma_clipping` for 6 to 9 and `winsorised_sigma_clipping` from 10. The choice
  from 6 frames on rests on simulations of the
  methods with normally distributed samples (limits 4 and 3), clean, with 1 % of the samples hit
  by cosmic rays of 5 to 100 σ, and with one frame 5 σ too bright. `sigma_clipping` leaves out
  almost no good sample (0.1 % or less) and gives the noise of the plain mean on clean data, but
  one outlier among n samples lies at most (n - 1) / sqrt(n) of their standard deviations from
  their mean, below 3 up to 10 frames: up to 9 frames it leaves every cosmic ray in, with 10 it
  leaves 27 %, with 15 4 % and with 30 0.4 %. With few samples the MAD varies much from pixel to
  pixel, so `robust_sigma_clipping` leaves out more good samples than the nominal tails (0.14 %),
  mostly from the high side: 4.8 % with 6 frames, 3.7 % with 9, 1.9 % with 15, a noise 8 to 10 %
  above the plain mean's up to 9 frames; but it leaves only 1 to 2 % of the cosmic rays in.
  `winsorised_sigma_clipping` leaves out 0.2 to 0.4 % of good samples, and from 10 frames on
  leaves fewer cosmic rays in than `sigma_clipping` (1.6 % with 10) with a noise within 1.5 % of
  the plain mean's from 12 frames on; below 9 frames it misses 5 to 25 % of them. Fewer than 6
  frames give no usable spread. For them the automatic rejection of a published preprocessing
  script takes percentile clipping (Sources below), which `automatic` follows from 3 frames on
  for frames that are normalised.
  Its limits are shares of the pixel's level, not of its noise. On frames whose level L lies far
  above the noise σ, such as flats, it keeps the good samples. In runs of `combine_frames` on 3 to
  5 frames of normally distributed samples (the error of the master measured from the truth)
  with L/σ = 100 or more it leaves out none, and the noise is that of the plain mean, where
  `min_max` (of one sample at each end) is 16 % noisier with 3 frames, 9 % with 4 and 7 % with
  5; an outlier is left out once it lies more than 0.1 L above the median, so with L/σ = 1000
  one of 100 σ, at that limit, stays in about half the time. With L/σ = 30 it leaves out 0.2 to
  0.3 % of good samples and the noise is about 2 % above the plain mean's. With L/σ = 10 it
  leaves out 13 to 16 %, more above the median than below, and the error is 9 % (3 frames) to
  25 % (5 frames) above `min_max`'s. For frames whose median is near 0 (L/σ = 0.5, a dark with
  the bias subtracted) it leaves out 16 to 74 % of the samples, and with 4 frames, where every
  sample of a pixel would go and none does, three of four outliers stayed in.
  `tests/frame_combination_test.cpp` checks bias and dark frames with a pedestal, a hot pixel and
  a cosmic-ray hit for 3 to 5 frames.

## Weighting frames by their PSF signal

<!-- MOVED FROM docs/architecture.md 2550-2574; 2575-2580 segment 1 -->

**Rejection** judges the samples of each pixel after `rejection_normalisation`. First samples at
or below `range_low_limit` (on, at 0: the empty edges of registered frames) and at or above
`range_high_limit` (off, 0.98) are left out, on the samples as read; they are counted apart in the
report and, with `map_range_rejection` (on), in the maps as well. Then, with clip_low and clip_high
saying on which sides samples may go:

- `none`; `min_max`: the `min_max_low` lowest and `min_max_high` highest samples (1 and
  1), equal samples ordered by frame.
- `percentile_clipping`: samples with m - x > `percentile_low` |m| or x - m > `percentile_high`
  |m|, m the median of the pixel (0.2 and 0.1), once.
- `sigma_clipping`: with the median c and the standard deviation σ (n - 1) of the samples kept,
  samples with (c - x) / σ > `sigma_low` or (x - c) / σ > `sigma_high` (4 and 3) are left out,
  and the test is repeated while it leaves out samples, more than 3 remain and σ is above 0. It
  starts with 3 samples or more.
- `winsorised_sigma_clipping` (default): as `sigma_clipping`, with c and σ from the samples
  winsorised in place: each pass first leaves out the samples more than `winsorisation_cutoff`
  (5; 0 for none, otherwise 1 to 50) standard deviations from the median, then, starting from
  the median and the standard deviation of the rest, the samples are clamped to c ± 1.5 σ, c
  becomes the median of the clamped samples and σ 1.134 times their standard deviation, until σ
  changes by less than 0.05 % (at most 50 times). The median of the clamped samples is not
  searched for anew on each pass: clamping keeps the order of the samples, so the two middle
  values of the kept samples, found once, clamped alike give it, as the GPU's shader takes it.
  The fates are the same bit for bit (tests/integration_test.cpp keeps the search on every pass
  as the reference, over odd and even counts, ties, signed zeros and few samples), and the
  rejection and combination of a winsorised integration on the CPU take a fifth to a quarter
  less time on the engine benchmark's 20 frames of 12 and 60 megapixels.

<!-- MOVED FROM docs/architecture.md 2581-2672 -->

- `averaged_sigma_clipping`: the `avsigclip` of the help text "imcombine" of the National Optical
  Astronomy Observatory (with its median as the centre, `mclip`): a noise proportional to the square
  root of the signal, σ = g sqrt(c) with c the median of the samples kept, and the factor g measured
  once on each row of the frames from all its pixels together: g² = Σ (x - m)² / m / (N - 1), the
  sum over every sample x of every pixel of the row with at least three samples and a median m above
  0 (taken over all its samples), N the number of those samples. Each pixel's sum is added in the
  order of its frames, the pixels' sums in the order of the columns in runs of 512 columns, and the
  runs' sums in their order, so that the threads that share a row measure its runs apart. Then
  clipped as `sigma_clipping`, the median recomputed after every pass and g kept. A row is a whole
  row of the frames, also with a region, whose rectangle stays that of the whole run; strips hold
  whole rows, so neither the budget nor the threads change g. A row whose samples less one per
  contributing pixel number fewer than 16 has no g (all samples equal give g = 0) and is not
  clipped; pixels with a median of 0 or less add nothing and are not clipped. Measured on a pixel's
  own stack instead, g would take in the outlier itself: with n samples no sample can then lie more
  than sqrt(n - 1) spreads from the median, 1.7 for four frames and 3 for ten, so that nothing goes
  at a limit of 3. Kept from the other methods rather than from the help text: the samples judged
  are those after `rejection_normalisation` (the help text takes the noise in each image's own units
  where their scales differ), with their weights for the combination only; the passes go on while
  more than 3 samples remain (the help text: while at least 3 remain); samples left out by the range
  rejection or not finite are missing from their pixel, whose count is that of the samples it has.
  On synthetic rows of 4000 pixels with Poisson noise and 0.2 % of the pixels carrying one outlier
  of 6 to 60 noise widths, 3 to 10 frames at limits 4 and 3: measured per pixel no outlier went;
  measured per row 98 to 100 %, and 0.07 to 0.14 % of the good samples (winsorised sigma clipping:
  10 % of the outliers with 3 frames, 97 to 100 % from 4, and 0.7 to 1.6 % of the good samples).
  Outliers raise g of their row: with 2 % of the pixels carrying one, 93 to 100 % went; a trail
  along a row raises it most. About the median of few samples g reads low, 0.89 of the noise for
  four frames, so that without outliers 0.7 % (3 frames) to 0.3 % (10 frames) of the good samples go
  at limits of 4 and 3 (winsorised sigma clipping: 0.8 to 1.6 %), and outliers, which raise g, lower
  that share.
- `sensor_noise_clipping`: the spread from the sensor's noise model, σ_DN = sqrt((r / g)² + I / g +
  (S I)²) with gain g, read noise r and scale noise S, divided by the full scale: the `ccdclip`
  of the help text "imcombine" of the National Optical Astronomy Observatory, and J. C. Shaw and
  K. Horne, ASP Conference Series 25 (1992), 311. As there, the model is evaluated for each sample
  in its own frame's units: I = max(c_j, 0) x `sensor_full_scale` with c_j the centre c taken back
  through the frame's rejection normalisation (c_j = (c - m_r - B) / k_j + m_j, B the local
  normalisation's offset where it applies), and the spread carried forward by k_j and by the
  frame's excess e_j: the noise of one pixel measured on the frame (1.4826 MAD of its samples
  less the smooth background of Statistics, clipped twice at 3 of it) over the model's noise at
  its median. The excess takes in what registration's interpolation smoothed away and a gain or
  read noise that does not fit; outside 0.5 to 2 a warning says so. Each sample's spread is at
  least the kept samples' own (1.4826 MAD about c), so that where the frames differ by more than
  the model allows, as in star cores of differing seeing, the clipping is that of robust sigma
  clipping. Then clipped as `sigma_clipping`, each sample against its own spread. On synthetic
  registered frames with the exact model and seeing from 2.2 to 5 pixels this rejects 0.11 to
  0.14 % of clean sky samples (0.14 % for limits 4 and 3) and keeps the stars' flux within 1 %
  of no rejection. The method assumes that the normalisation brings the frames' signal to one
  level: frames of differing transparency or exposure under `additive_with_scaling` keep it
  only for the sky, and their star cores are rejected (local normalisation, whose k follows the
  stars, does not).
- `robust_sigma_clipping` and `robust_winsorised_sigma_clipping`: the rejection of
  `combine_frames` (Combining frames) named `robust_sigma_clipping` and
  `winsorised_sigma_clipping` there: the spread 1.4826 x MAD, the winsorised mean with the
  factor 1.1334 and a pass that would leave out every sample leaving out none. With the same
  normalisation on both sides, weights `none`, no range rejection and an average, the result equals
  `combine_frames` bit for bit (tested).
- `linear_fit_clipping`: the kept samples sorted by value (equal ones by frame) are fitted by a
  straight line over their ranks 0 ... n - 1 by least absolute deviation; the spread is twice the
  mean absolute deviation from the line, and samples more than `linear_fit_low` spreads below or
  `linear_fit_high` above it (5 and 4) are left out, repeated while samples go and at least 5
  remain; it starts with 5 samples or more. The line is found by descent from point to point (G.
  O. Wesolowsky, Communications in Statistics B 10, 1981; G. Bassett and R. Koenker, JASA 73,
  1978: a best line passes through two points, and the best line through a point has the
  weighted median of the slopes to the others), trying every point on the line where more than
  two lie on it, as quantised samples do; a spread within 1e-12 of the largest sample ends the
  pixel. A sky that changes from frame to frame (gradients, moonlight) widens the stack without
  outliers; the line follows it where `sigma_clipping` would cut its ends.
- `generalised_esd`: the generalised extreme Studentised deviate test (B. Rosner, Technometrics
  25, 1983): up to floor(`esd_outliers` x n) samples (0.3; at most n - 2) are taken out one after
  another, each the one farthest from the mean of the rest in their standard deviations (n - 1),
  a deviation below the mean divided by `esd_low_relaxation` (1, up to 10); the outliers are the
  first i, i the last step whose deviation exceeds λ_i = (n - i) t / sqrt((n - i - 1 + t²)(n - i
  + 1)), t the quantile 1 - α / (2 (n - i + 1)) of Student's t with n - i - 1 degrees of freedom,
  α = `esd_significance` (0.05). Student's t comes from the regularised incomplete beta function
  by its continued fraction (NIST DLMF 8.17.22 and 8.17.4) and is inverted by bisection; λ is
  computed once per run for every stack size.

**Large-scale rejection.** With `large_scale_low` or `large_scale_high` (both off) the pixel
rejection is followed by a rejection of areas: a satellite or aircraft trail, or a cloud, leaves
a faint halo and edges in which each sample is too close to the others for any pixel rejection,
yet the core next to them is rejected. Per frame, channel and side the samples the pixel
rejection left out (range rejection not counted) form a map of 0 and 1; it is smoothed by the
first `large_scale_*_layers` scales of the starlet transform (B3 spline, scale j with holes of
2^j; 2 by default, 1 to 6), and where the smoothed map is at least 1/2 the area counts as large:
a single rejected pixel or a cluster narrower than about 2^layers pixels falls below and is not
grown. The large area grows by `large_scale_*_growth` x 2^(layers - 1) pixels (2, so 4 pixels
with 2 layers; 0 to 8) in a square, and every sample of the frame inside it is rejected on that
side, low and high each with their own settings. The frames are read twice: the first pass
rejects pixel by pixel and records the maps, the second rejects again with the grown areas
before it combines, so the counts, the maps and the result agree. The masks take frames x
channels x pixels / 8 bytes per side beside the strips (300 MB for 100 frames of 6000 x 4000
pixels with one channel), and the pass stays on the CPU: the GPU device keeps no sample fates
across the image, and `device_note` says so. The result is the same with any threads and budget.

<!-- MOVED FROM docs/architecture.md 2679-2699 -->

`tests/integration_large_scale_test.cpp` integrates
eight frames, one with a trail of a 5-pixel core and a halo of 1.5 noise widths 2 to 6 pixels
beside it, another with an isolated hot pixel: the pixel rejection leaves an eighth of the halo
in the result, large-scale rejection less than a quarter of that; the hot pixel is not grown; the
maps and the counts agree; the same with one thread and the smallest budget; and a GPU device
gives the CPU's result with its note.

[Siril's stacking documentation][siril-stacking]
covers the rejection methods. The [NIST example][nist-gesd] uses a two-sided generalised ESD
test at significance 0.05. Starbench divides deviations below the mean by the low relaxation
factor. Its default of 1 leaves the two tails symmetric. The cap of 30 % limits how many
outliers can be tested. The preliminary cutoff of 5 spreads in winsorised clipping is separate
from the clamp at 1.5 spreads. For linear fit clipping Starbench takes the spread about
the line as twice the mean absolute deviation from it.

The documented and the robust variants differ in three ways: the documented ones take the standard
deviation as the spread (the robust ones the MAD), recentre the winsorised samples on their median
(the robust ones on their mean, and with 1.1334), and may reject every sample of a pixel (the robust
ones then reject none). A pixel whose samples are all rejected gets the median of the samples left
after the range rejection, normalised for the output, or of all finite samples if that leaves none,
and is counted in `all_rejected_pixels`.

## Edge cases

## Accuracy

## Sources

<!-- MOVED FROM docs/architecture.md 2328-2330 -->

Sources: the automatic rejection by the number of frames, percentile clipping below 6 frames:
robyx, "WBPP 2.4.0 released", PixInsight Forum, Pleiades Astrophoto, 2022-03-15,
https://pixinsight.com/forum/index.php?threads/wbpp-2-4-0-released.18182/ (read 2026-12-13).

<!-- MOVED FROM docs/architecture.md 2575-2580 segment 2 -->

This is the
  method as the reference documentation of the tool ImageIntegration of PixInsight describes it
  in pseudo-code (Pleiades Astrophoto, generated 2014-02-18, section "Pixel Rejection",
  https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html, no longer served
  there and read in the copy of 2024-04-19 at https://web.archive.org; winsorising after J. W.
  Tukey and D. H. McLaughlin, Sankhya A 25, 1963, and P. J. Huber, Robust Statistics, 1981).

<!-- MOVED FROM docs/architecture.md 2674-2678 segments 1, 2 -->

A public description of the method was not found: the release notes of version 1.8.5 of
PixInsight (J. Conejero, "PixInsight 1.8.5 Released", PixInsight Forum, 2017-08-03,
https://pixinsight.com/forum/index.php?threads/pixinsight-1-8-5-released.10883/) name a
large-scale rejection of ImageIntegration by layers and growth for low and high values without
saying how. The method above is Starbench's, with those four parameters.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15152, 15158 -->

[siril-stacking]: https://siril.readthedocs.io/en/latest/preprocessing/stacking.html
[nist-gesd]: https://www.itl.nist.gov/div898/handbook/eda/section3/eda35h3.htm
