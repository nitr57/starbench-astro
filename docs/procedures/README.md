<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Procedures

This page holds text moved from the former documentation and is not rewritten yet.

## Preprocessing

- [Frame Review](frame_review.md)
- [Calibration](calibration.md)
- [Cosmetic Correction](cosmetic_correction.md)
- [Debayer](debayer.md)
- [Star Alignment](star_alignment.md)
- [Local Normalisation](local_normalisation.md)
- [Integration](integration.md)
- [Drizzle Integration](drizzle_integration.md)

## Channels

- [Combine Channels, Split Channels, Extract Luminance](channels.md)

## Astrometry

- [Plate Solve](plate_solve.md)

## Stretch

- [Display Stretch](display_stretch.md)

## Information

- [Statistics](statistics.md)
- [Star Measurement and Aberration Inspector](star_measurement.md)
- [Field Illumination](field_illumination.md)

## Other

- [Masters](masters.md)
- [Preprocessing](preprocess.md)
- [The area all frames cover](common_area.md)
- [Star catalogue](star_catalogue.md)
- [Spectral curves](spectral_curves.md)
- [Astronomy tools](astronomy_tools.md)
- [Retouching](retouching.md)
- [Line profile](line_profile.md)
- [Channel alignment](channel_alignment.md)

## Frame lists and calibration

<!-- MOVED FROM docs/architecture.md 1937-1961 -->

Raw frames are worked on as lists of files rather than as images in memory, so that a list of any
length fits into a memory budget: `combine_frames` (`starbench/frame_combination.h`) makes a master
bias, dark or flat, `make_superbias` (`starbench/superbias.h`) models a master bias without its
noise, `calibrate_frames` and `CalibrationMasters` (`starbench/calibration.h`)
calibrate frames with masters, `make_defect_map` (`starbench/defects.h`) marks the defective pixels
of a master dark, `measure_stars` (`starbench/star_measurement.h`) finds and measures the stars of
an image, and `register_frames` (`starbench/registration.h`) registers frames onto a reference by
their stars and `align_image` one image onto another. `cosmetic_correct_frames`
(`starbench/cosmetic_correction.h`) replaces the defective pixels of frames and `debayer_frames`
(`starbench/debayer.h`) makes raw colour frames into colour images (Cosmetic correction,
Debayering frames). The code is in `engine/src/frames/` and `engine/src/stars/`; the command line
has `combine`, `superbias`, `calibrate`, `defect-map`, `cosmetic-correction`, `debayer`, `stars`
and `register`, Python `combine_frames`, `make_superbias`, `calibrate_frames`, `make_defect_map`,
`cosmetic_correct_frames`, `debayer_frames`, `measure_stars`, `register_frames` and
`align_image`. A registration can keep its transformations in a registration record
(`starbench/registration_record.h`, docs/formats/registration-record.md). Stacking of light
frames builds on the same frame list and combination.
`integrate_frames` (`starbench/integration.h`) integrates registered frames with a choice of
normalisation, weights and rejection (Integrating frames); the command line has `integrate`.
`compute_local_normalisation` (`starbench/local_normalisation.h`) brings registered frames to a
reference pixel by pixel and writes what it found per frame into a data file that integration
reads (Normalising frames locally); the command line has `normalise`, Python
`normalise_frames_locally`.
`drizzle_frames` (`starbench/drizzle.h`) drizzles the frames of a registration record onto a finer
grid (Drizzle integration); the command line has `drizzle`.
