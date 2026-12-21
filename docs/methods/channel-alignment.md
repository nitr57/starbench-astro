<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Channel alignment

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Registering frames

<!-- MOVED FROM docs/architecture.md 4857-4955 -->

**Colour channels each by itself** (`RegistrationOptions::align_channels`, off by default; Star
Alignment's Channels separately, `register --align-channels`, `align_channels=True`;
`engine/src/frames/channel_alignment.cpp` with `fit_channel`, `channel_transform`,
`resample_channels`). One transformation per frame moves the three colours of a colour frame
together, but they do not lie on each other in the sky's image, and by an amount that changes
from frame to frame, so the stack shows coloured fringes on the stars.

- *The effect.* The air refracts blue more than red. The differential refraction between two
  wavelengths at zenith distance Z is ΔR ≈ 206265 [n(λ1) − n(λ2)] tan Z arcseconds, with the
  refractive index of dry air at 15 °C and 760 mm Hg (n − 1) 10^6 = 64.328 + 29498.1 / (146 −
  σ²) + 255.4 / (41 − σ²), σ = 1 / λ in µm, and corrections for temperature, pressure and water
  vapour (Filippenko 1982, in the form of Wehbe et al. 2021, section 2). For the centres of the
  blue, green and red filters of a colour camera (460, 530 and 610 nm):

  | Altitude | blue–red | blue–green | green–red |
  |---|---|---|---|
  | 20° | 1.90″ | 1.09″ | 0.80″ |
  | 30° | 1.19″ | 0.69″ | 0.51″ |
  | 45° | 0.69″ | 0.40″ | 0.29″ |
  | 60° | 0.40″ | 0.23″ | 0.17″ |

  At 1000 m the air is about 9 % thinner and the shifts that much smaller, at 2000 m about 17 %.
  At 1″ per pixel blue and red lie 1.2 pixels apart at 30° altitude, at 2″ per pixel 0.6. The
  shift lies along the vertical circle, blue towards the zenith, so its direction turns with the
  parallactic angle during the night and its size with the altitude: frames of one night do not
  share it, and the stack smears each colour along a different arc. Within a channel the filter's
  width spreads a star as well, which no alignment undoes. The *lateral colour* of a refractor or
  a lens with a flattener or reducer makes the image scale depend on the colour: red and blue are
  larger or smaller than green about the optical axis. Measured camera lenses (Lensfun's tutorial
  on transversal chromatic aberration) differ by 4 to 8e-4 between blue and green and up to 1e-4
  between red and green; 1e-4 moves a star 3000 pixels from the centre by 0.3 pixels. It is the
  same in every frame of an optical train, but a frame turned or dithered against the reference
  carries it to other places of the reference's grid.
- *The model.* Each channel c gets, on top of the frame's transformation T (fitted on the
  luminance as without the option, with its distortion model), a shift s_c and a scale k_c about
  the frame's centre m: a point p of the reference lies in channel c at m + k_c (T(p) − m) + s_c.
  The shift takes the dispersion (a frame is small against the sky, so it is the same over the
  frame), the scale the lateral colour (its centre is not the optical axis, but a scale about
  another point differs from it only by a shift, which s_c takes). A full transformation per
  channel was measured against it on synthetic frames whose channels have their own shifts and
  scales (`tests/channel_alignment_test.cpp`): with 600 stars the largest error of the map over
  the frame is 0.0105 pixels for the shift and scale against 0.0122 for a full transformation
  per channel, and the colours lie 0.0064 against 0.0139 pixels apart; with 30 stars 0.062
  against 0.077 and 0.039 against 0.054. The fewer parameters are steadier, the channels share
  the frame's perspective and distortion, and a channel with few stars can still be fitted.
  `channel_transform` composes the result exactly: the matrix multiplied by the scale and shift,
  the distortion model's weights and affine part scaled by k_c.
- *Onto what.* Every channel of every frame, the reference's red and blue too, is aligned onto
  the stars of the reference's green channel (for a colour mosaic, its greens). Green holds the
  most signal of a colour camera, and its positions do not depend on a star's colour, as those of
  the luminance do through the dispersion; and when all channels are mapped onto one channel of
  one frame the fringes of the stack cancel whatever the reference's own dispersion was. The
  reference's green is the target itself and keeps shift 0 and scale 1 exactly.
- *Measurement and fit.* Each channel is measured with the detection options of the run (the
  brightest 2000 stars kept). Its stars are paired with the target's through T: a first shift
  from the median offset of the nearest stars within max(3 r, 10) pixels (r the match radius),
  then pairs within r of the prediction, the radius narrowed to 5 times their scatter (between
  0.5 pixels and r) for up to 20 rounds, each star used once, nearest first. The shift and scale
  are fitted by weighted least squares, each pair weighted by 1 / (σ_ref² + σ_frame²) with the
  position error of a star from its signal to noise ratio, as for the frame's fit
  (`star_matching.cpp`); their standard errors come from the covariance scaled by χ² per degree
  of freedom.
- *Fallback.* A channel with fewer pairs than the minimum pairs of the matching (at least 3)
  keeps the frame's transformation (fit `none`), with a warning that names the channel and its
  stars: blue through a narrowband filter, a channel without signal. From 3 pairs up to 7 only
  the shift is fitted (`shift`), from 8 pairs the shift and scale (`shift_and_scale`). The limit
  of 8 was measured on 8 random fields of 3 frames with three channels each (map error over the
  frame, mean and worst):

  | Stars (pairs) | shift and scale | shift only |
  |---|---|---|
  | 16 (10) | 0.105 / 0.176 px | 0.197 / 0.334 px |
  | 20 (13) | 0.084 / 0.156 px | 0.176 / 0.293 px |
  | 30 (21) | 0.039 / 0.073 px | 0.147 / 0.258 px |

  With fewer stars the luminance match itself fails, so the scale pays from the first fields
  that register at all.
- *Resampling.* Each channel is resampled once with its own composed transformation
  (`resample_channels`, the plane through `resample_frame`), so a channel is interpolated once as
  without the option. A frame that is a colour mosaic (one channel with a Bayer pattern) is
  measured per colour on its cells at half the resolution (the mean of a cell's two greens), the
  positions taken back to the mosaic's pixels; its registered image is resampled as a whole, and
  the channels' shifts and scales go into the record for drizzle.
- *Report, record and drizzle.* `RegisteredFrame::channels` holds per red, green and blue the fit,
  shift, scale, their errors, the stars and the pairs; HISTORY entries, the console of the
  window, the table of the command line and the reports of Python and the tool give them. The
  registration record keeps them as `channels` and is then written as version 2; without them it
  stays version 1, the same text as before (docs/formats/registration-record.md).
  `channel_transforms(RecordedFrame)` gives the three transformations back. Drizzle Integration
  maps each colour with its channel's transformation: a debayered frame's channels, and the pixels
  of a colour mosaic by their colour, in the first result, in the rejection against it and in
  the drops; the sky offsets are still measured through the frame's transformation.
- *Cost.* Three more star measurements per frame and a resampled reference: 4 frames of 640 x 480
  pixels take 0.62 to 0.69 s instead of 0.28 to 0.36 s, 4 frames of 4000 x 3000 pixels on 64
  threads 11.0 s instead of 3.7 s. A frame holds 2 x width x height floats more at once (the
  plane of a channel and its result).
- *Off.* With the option off nothing changes: no channel is measured and the results and records
  are the same bit for bit as before the option existed, tested against hashes taken with the
  program before it, for registration and for drizzle.

## Not done

<!-- MOVED FROM docs/architecture.md 4956-4959 -->

- *Not done.* The dispersion's own direction and size could be computed from the time, the place
  and the object instead of measured, but would then miss the lateral colour and need the
  observing site; the per-channel shifts are measured where the stars are. Mono frames are not
  concerned; the Preprocessing window does not offer the option.

## Choices

<!-- MOVED AND REWORDED FROM docs/architecture.md 4961-4978 segments 7 reworded, 8 -->

Starbench's choices: the channels aligned in every frame before the stack, since the
dispersion changes from frame to frame and a stack's channels are already smeared, rather than
once on the stack; a shift and scale on top of the frame's transformation rather than a model of
its own per channel; and no split into channel files, which would triple the files, register each
channel on its own stars and lose the colour mosaic for drizzle.

## Edge cases

## Accuracy

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 4961-4978 segments 1 reworded, 2, 3 reworded, 4, 5 reworded, 6 -->

Read for the colours of a colour frame, from their documentation and
source: Siril (team free-astro, GPL-3.0-or-later, https://gitlab.com/free-astro/siril) and Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
https://github.com/setiastro/setiastrosuitepro). No code of either is used here. Taken from them: green as the target, as Seti Astro Suite
Pro does.

<!-- MOVED FROM docs/architecture.md 4980-5002 -->

**Sources.**
- A. V. Filippenko, "The importance of atmospheric differential refraction in
  spectrophotometry", PASP 94 (1982), 715, doi:10.1086/131052 (the abstract read; the formulas
  as given by the next).
- B. Wehbe, A. Cabral, L. Sbordone and G. Ávila, "On-sky measurements of atmospheric dispersion:
  II. Atmospheric models characterization", MNRAS, 2021, arXiv:2103.02273, section 2: the
  differential refraction and the refractive index of air with its corrections.
- Lensfun, "Calculating lens transversal chromatic aberration",
  https://lensfun.github.io/calibration-tutorial/lens-tca.html: measured scale differences of the
  colours of camera lenses.
- Read as well, nothing taken: Pleiades Astrophoto (J. Conejero), "Arbitrary Distortion
  Correction with StarAlignment", undated,
  https://pixinsight.com/tutorials/sa-distortion/index.html;
  Pleiades Astrophoto, PixInsight forum, thread "WBPP - Is this a bug in the new option to
  debayer separate RGB channels for CFA images?", 2022-07-05 and 2022-07-06,
  https://pixinsight.com/forum/index.php?threads/wbpp-is-this-a-bug-in-the-new-option-to-debayer-separate-rgb-channels-for-cfa-images.18778/;
  Pleiades Astrophoto, PixInsight forum, thread "Artifacts at bright stars", 2023-11-13 and
  2023-11-14, https://pixinsight.com/forum/index.php?threads/artifacts-at-bright-stars.22082/.
- Read, nothing taken: Siril source (commit 6eda4f8d, 2026-12-11),
  `src/compositing/align_rgb.c`, `src/registration/applyreg.c`, and its documentation pages
  on the RGB composition, the registration and the commands (https://siril.readthedocs.io);
  Seti Astro Suite Pro source (commit f7ae9f47, 2026-12-09), `src/setiastro/saspro/rgbalign.py`,
  `planetary_stacker.py`, `ser_stacker.py`.
