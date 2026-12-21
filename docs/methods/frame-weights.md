<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Frame weights

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Integrating frames

<!-- MOVED FROM docs/architecture.md 2430-2461 -->

**Weights** count only in the average and never in the rejection. They are relative to the
reference (its weight is 1):

| `weighting` | w_i | Source |
|---|---|---|
| `noise` (default) | 1 / (k_i σ_i)², k_i the output normalisation's factor | the inverse-variance weight of the optimal mean (P. R. Bevington and D. K. Robinson, Data Reduction and Error Analysis, 3rd edition, 2003, chapter 4) |
| `snr` | s_i² / σ_i² | |
| `psf_signal` | c1 Σf Σf̄ / (c2 σ_i M*), from the frame's stars (below) | Conejero, Radice and Sartori (below) |
| `psf_snr` | c3 (Σf)² / (c4 σ_i²) | the same |
| `exposure_time` | EXPTIME or EXPOSURE | |
| `keyword` | the number in `weight_keyword` | |
| `none` | 1 | |

A frame whose weight in any channel is below `minimum_weight` (0.005) of the highest weight of
that channel is left out, and said so in the report. A reference given by index that falls below
it is left out too: the frame of the highest weight relative to it (the mean over the channels)
takes its place, the weights are taken relative to the new reference, and a warning says so; no
frame reaching the minimum in every channel is a `ProcessError`. A frame without the keyword the
weights need is a `ProcessError` that names it. With `noise`, `snr`, `psf_signal` and
`psf_snr` and three frames or more, a frame whose weight is more than 3 times the median weight
of the frames used is named in a warning: it makes up much of the result, which points to
clouds, a gradient or a noise keyword that does not fit.

`weight_overshoot` protects against such a weight; off (`none`) by default, so that a weight
counts as measured. A frame's weight overshoots in a channel where it is more than
`weight_overshoot_limit` (10, from 2 to 1000) times the upper quartile of the positive weights of
that channel; the quartiles are those of linear interpolation between the sorted weights
(Hyndman and Fan's type 7), and from four frames with a weight on. `median` gives the frame the
median weight of that channel there, `leave_out` leaves the frame out like one below the minimum
(a reference among them gives its place to the frame of the highest weight). The report marks such
frames (`weight_overshoot`), a warning names each, and the HISTORY entry of the weights says it.
Drizzle Integration takes both settings.

## Weighting frames by their PSF signal

<!-- MOVED FROM docs/architecture.md 2465-2529 -->

`measure_psf_signal` (`starbench/psf_signal.h`, `engine/src/frames/psf_signal.cpp`) measures per
channel what the weights `psf_signal` and `psf_snr` need. The stars are found and fitted by
`measure_stars` (Star selection) with an elliptical Moffat profile of fixed exponent β = 4, its
power g^-4 formed by products rather than `std::pow` (`detail::MoffatPower`, taken by the PSF
signal only, so that every other star measurement keeps its results to the bit). The flux f of a
star is the sum of v - B over the pixels whose centres lie inside the ellipse at a tenth of the
fitted maximum and whose samples v exceed the fitted local background B; the semi-axes are
(FWHM / 2) sqrt((10^(1/β) - 1) / (2^(1/β) - 1)) along the fitted axes (`growth` times that; 1 by
default). The mean flux f̄ is f over the area π r_x r_y. Stars with a sample above the saturation
level (a share of the channel's highest sample, 1 by default, so nothing), stars the fit marks
saturated and stars at the edge are left out; of the rest the 24576 brightest count. The
background is judged by its pixels below the large-scale background (the multiscale median of
Local normalisation at 256 pixels): of the distances b - v of the samples with 0 < v < b, M* is
the median and N* = 2.48308 MAD. With σ_i the frame's noise (Noise
above, or `NOISE00`..):

    w_PSF = c1 Σf Σf̄ / (c2 σ_i M*),   c1 = 8.0832e-6, c2 = 9.0e6
    SNR_PSF = c3 (Σf)² / (c4 σ_i²),     c3 = 1.350e-7, c4 = 4.987e6

and the weight is relative to the reference's. Σf grows with transparency, Σf̄ with sharper stars
and both drop under cloud, so a frame through haze at a transmission t counts about t² as much,
where the noise weight barely moves; a frame without stars gets 0 and is left out by the minimum
weight, and a channel where no frame has stars is a `ProcessError`.

The measurement is written where the frames are still unresampled: `calibrate_frames` with
`measure_noise` (mono frames, in `engine/src/frames/calibration.cpp`, beside `NOISE00`..) and
`debayer` with `measure_noise` (colour frames, `engine/src/frames/debayer.cpp`), as `PSFFLXnn`
(Σf), `PSFMFLnn` (Σf̄), `PSFMSTnn` (M*), `PSFNSTnn` (N*), `PSFSGNnn` (the stars) and `PSFSGTYP`
(the profile, `Moffat4`; frames measured with β fitted per star carry `Moffat`), with a HISTORY
entry; registration carries them over. Calibration leaves colour filter array frames to Debayer,
as their channels are only known there. `integrate_frames` reads the keywords and measures the
frames without them when the weights need them. Estimates of different profiles do not mix:
where the frames name different profiles in `PSFSGTYP` (none named counts as a profile of its
own, a frame without the keywords as `Moffat4`), the PSF signals of a profile other than
`Moffat4` are set aside and those frames are measured like the ones without keywords, with a
caution that counts them; frames that all name one older profile keep it, with a caution that
calibrating (or debayering) them again writes the present one, whose weights vary less from
frame to frame. The measuring comes with one caution:
on frames resampled by registration the stars are softened and the noise reads low, and on
synthetic frames (six frames with small shifts and rotations, Lanczos-3) the weight of a frame
identical to the reference moved by a third (1.075 to 0.718) where the noise weight moved by 8 %.
That is why the noise weight stays the default. Drizzle Integration takes `psf_signal` and
`psf_snr` for mono and debayered frames, from the keywords or measured on the unregistered frames;
for colour filter array mosaics they are a `ProcessError`.

The fixed β = 4 is the documented default PSF type. With β fitted per star, a faint star whose
fit ran wide at a low β took in the light of its bright neighbours: of six noise patterns of one
synthetic scene, one gave its frame 2.4 times the PSF signal weight of the others and 5.5 times
their PSF SNR; with β = 4 the six agree within 5 and 8 %. That fit had already run wide at the
Gaussian stage (FWHM 21 pixels in a window of 11), and so did fits with β = 4 on other scenes: a
star fitted with its background below the sky sums the sky over its wide ellipse, and one such
star doubled Σf of its frame, beside the wings of a bright pair, and gave up to 8 times Σf on a
sky that rises by half across the frame. Fits wider than their windows now fail in
`measure_stars` ("Registering frames"), and the weights of those scenes agree
(`tests/psf_signal_test.cpp`). Starbench differs from the description:
the background is the multiscale median of cell medians rather than a multiscale median
transform of the pixels; there is no automatic choice among β = 2.5, 4, 6 and 10 and a
Gaussian; the noise is that of the noise keywords; and the fluxes are not cleaned by robust
Chauvenet rejection (M. P. Maples, D. E. Reichart et al., ApJS 238, 2018). Stellar fluxes follow
a power law over decades, so a rejection on them cuts the brightest stars, which carry most of
the light, and where it cuts changes with the noise: on synthetic fields of one scene the weight
moved by up to 30 % from one noise pattern to the next, with the rejection on the ratio of
measured to fitted flux it switched between no star and a seventh of the stars (a fifth of the
light), and without it the weights of one scene agree within 2 %. `measure_stars` has already
left out hot pixels, cosmic ray hits and failed fits.

<!-- MOVED FROM docs/architecture.md 2540-2548 -->

`tests/psf_signal_test.cpp` checks the measurement on synthetic fields (the flux within 0.75 to
1.05 of the stars' light, M* and N* within 10 % of 0.6745 σ and σ), the order and ratio of the
weights for known transparency (t = 0.5: 0.25), seeing (FWHM 1.5 times: 1 / 2.25) and noise
(twice: 0.25) within 15 %, the weights of six noise patterns of one scene within 15 % of the
highest (the scene above, where β fitted per star fails), the same weights with any threads, the
keywords and `PSFSGTYP`, a cloudy frame (t = 1/3) weighted down to 1/9 within 20 % where its
noise weight stays near 1, frames of different profiles measured anew and frames of one older
profile kept, and Calibration writing the keywords. `tests/star_measurement_test.cpp` checks that
g^-4 by products fits the stars as `std::pow` does, within 1e-9.

## Normalising frames locally

<!-- MOVED FROM docs/architecture.md 3223-3234 -->

**Star signal.** `measure_star_signal` gives a frame a weight that ranks frames of one target by
quality, per channel

    W = (Σ F) (Σ F / A) / (σ max(M, σ))

with F the flux of each star measured as above (the stars the frame shows, at most `most_stars`),
A = π r² the area of the aperture, σ the starlet noise estimate and M the mean of the samples at
or below the frame's large-scale background (the model above at 256 pixels without outlier
rejection). The first factor grows with the light the stars bring, the second with how
concentrated it is (sharp seeing, good focus), and the two in the denominator fall with noise and
sky brightness; transparency enters squared. The ranking takes each frame's W against the highest
of the frames in each channel, averaged over the channels (the `weight` of the report).

## Frame weight from stars

<!-- MOVED FROM docs/architecture.md 5525-5531 -->

**Frame weight** (`frame_star_weight`): (S / (noise x FWHM))^2 with S the median flux of the
brightest used stars (up to 20), the noise of one pixel and the median FWHM: the signal to noise
ratio of a faint star limited by the sky's noise grows as its light over the noise and the width
it is spread over, and a weight as its square. Clouds lower it through S, haze and a bright sky
through the noise, poor seeing and focus through the FWHM. Only ratios between frames of one
target and instrument mean something; the command line and the Frames page give it relative to
the best frame.

## Formulas and saved weights

<!-- MOVED FROM docs/preprocessing.md 108-142 -->

Choose `formula` for `integration.weights` or `drizzle_integration.weights` and set
`weight_formula`. Try `stars / max(fwhm, 0.1)^2` in Frame Review to see the plot change.
The window remembers the last valid formula. Clearing it restores the usual weight.
A stack opened from a paused run shows the weights that the run used.
The arrangement stores the review formula separately as `frame_review.weight_formula`.

The scalar operations of Pixel Math take the following measurements.

| Name | Value |
| --- | --- |
| `stars`, `fwhm`, `eccentricity` | Star count, median FWHM in pixels and median eccentricity |
| `background`, `noise` | Background and noise from star measurement |
| `exposure` | Exposure in seconds |
| `psf_signal`, `snr` | PSF signal weight and PSF signal-to-noise ratio |

Review uses the PSF measurements in the headers and plots weights relative to the
largest value. Missing values leave gaps. Use `if(finite(snr), snr, 1)` to specify a
fallback. Integration can measure missing PSF data, evaluates the expression for each
channel and reports weights relative to its reference. A zero in any channel excludes
the frame. A negative or non-finite result stops integration and identifies the frame.

Two optional Integration outputs are off by default.

* `weights_csv` writes `stacks/<stack>_weights.csv` with the file, inclusion flag,
  zero-based channel and weight for each light presented to integration.
* `weighted_copies` saves the included registered lights in `weighted/<stack>/`. The
  originals stay untouched. FITS keywords `SBWGT00`, `SBWGT01` and so on hold individual
  weights and `SSWEIGHT` holds their mean. XISF copies also carry a double precision
  `PCL:ImageWeight` vector.

Choose `stored` as the weighting method to use these weights again. A single or double
precision XISF vector takes precedence over channel keywords. A lone `SSWEIGHT` applies
to every channel. For example, use `integrate stack.fits weighted/L/*.fits --weights stored`
with the appropriate folder. The exports follow the same replacement and reuse checks
as the stack.

## Edge cases

## Accuracy

## Sources

<!-- MOVED FROM docs/architecture.md 2531-2539 -->

Sources: J. Conejero, E. L. Radice and R. Sartori, "New Image Weighting Algorithms in
PixInsight", PixInsight Reference Documentation, Pleiades Astrophoto 2022,
https://pixinsight.com/doc/docs/ImageWeighting/ImageWeighting.html (read 2026-12-11), for the
estimators, their constants, the region at a tenth of the maximum, the background at 256 pixels,
the most stars, the saturation threshold and the keywords. J. Conejero, "ImageAnalysis",
PixInsight Reference Documentation, Pleiades Astrophoto 2026,
https://pixinsight.com/doc/tools/ImageAnalysis/ImageAnalysis.html (read 2026-12-13 in the copy
installed with the program), for the elliptical Moffat profile of fixed β = 4 as the default PSF
type and its other types (fixed β and a Gaussian, none fitted per star).
