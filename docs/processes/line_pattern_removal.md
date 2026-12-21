<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Line Pattern Removal

This page holds text moved from the former documentation and is not rewritten yet.

`line_pattern_removal` · Menu: Preprocessing · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 947-968 segment 2 -->

Line Pattern Removal, beside it in the list, does the same for
an open image and can show the pattern it removes.

## Parameters

<!-- BEGIN GENERATED PARAMETERS line_pattern_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Lines | `lines` | | one of `both`, `rows`, `columns` | `both` | | Which lines carry the pattern: rows, columns, or both (the default). Lines of a direction that show no pattern are left as they are, so both is safe.<br>`both` (Rows and columns): Rows first, then columns.<br>`rows` (Rows): Horizontal lines only.<br>`columns` (Columns): Vertical lines only. |
| Partly defective lines | `partial` | | `true` or `false` | `true` | | Also finds lines whose offset changes part way along them, such as a column that sits higher from one row downwards, and corrects each part on its own. |
| Result | `result` | | one of `corrected`, `pattern` | `corrected` | | The corrected image (the default), or the line pattern that is subtracted from it, to see what goes.<br>`corrected` (Corrected image): The image with the line pattern subtracted.<br>`pattern` (Line pattern): The offsets that are subtracted, in place of the image. Laid above the image as a layer with the blend mode Subtract it gives the corrected image exactly. |
| Pieces along a line | `pieces` | Fine tuning | whole number from 1 to 16 | `1` | | How many pieces each line is measured in. 1 (the default) gives each line one offset; more follow an offset that changes gradually along the line, each piece measured with more noise. |
| Step limit | `partial_limit` | Fine tuning | real number from 4 to 50 sigma | `8` sigma | `partial` is `true` | How certain a change of a line's offset part way must be to be corrected: its size over its uncertainty. Lower finds weaker changes and risks taking the noise for one. Only with Partly defective lines. |
| Object limit | `protection` | Fine tuning | real number from 1.5 to 10 sigma | `3` sigma | | Areas that stand out from the smoothed background by more than this many noise widths are left out of the measurement of their lines: stars, nebulae, galaxies and dark clouds. Lower protects fainter objects and measures each line on fewer pixels. |
| Background scale | `background_scale` | Fine tuning | real number from 16 to 1024 px | `64` px | | The size of the cells of the background surface, in pixels; each line is also compared with the lines within a quarter of this on each side. A pattern that changes over fewer lines than about half of this is removed, broader shading stays as background. |
| Each colour on its own | `per_colour` | Fine tuning | `true` or `false` | `true` | | In a raw colour frame whose header names its Bayer pattern, each colour of the pattern is measured and corrected as an image of its own. Off measures the frame as one image. |

<!-- END GENERATED PARAMETERS line_pattern_removal -->

## Method

<!-- MOVED FROM docs/architecture.md 843-845 -->

  - `line_pattern_removal`: subtracts an offset of each row and column (banding) and the parts of
    lines that are offset part way, measured on the sky background beside them, each colour of a
    raw colour frame on its own; Result shows the pattern (section "Line pattern removal").

<!-- MOVED FROM docs/architecture.md 4270-4275; 4276-4279 segment 1 -->

Many sensors add an offset to each row or column that differs from line to line and from frame to
frame (banding); some have lines that sit higher or lower from one pixel on. `remove_line_pattern`
(`starbench/line_pattern.h`, `engine/src/frames/line_pattern.cpp`) measures and subtracts them, as
the process `line_pattern_removal` for an open image and as the section Line Pattern of Cosmetic
Correction for frame files. The frames are the place for it: there the lines of all frames lie on
the rows and columns, and the offsets, which change from frame to frame, are not yet mixed by
registration.

<!-- MOVED FROM docs/architecture.md 4281-4352 -->

**Method**, for each plane (a channel, or one place of the 2 x 2 Bayer cell of a raw colour frame
whose header names its pattern, each measured on its own because a flat scales its offsets):

1. A background B from cells of Background scale pixels (64; half of it in a plane of a Bayer
   place), at least two along the longer side: clipped medians, cells that stand out from those
   within two cells left out and filled from their neighbours, bilinear between the centres and
   continued linearly beyond the outer ones.
2. Each line's offset is the clipped mean (median, then mean, twice at 3 noise widths) of
   D = I - B less the offsets of the other direction less a reference: the mean of E = I - B less
   all offsets over the lines within Background scale / 4 (at least 4) on each side, at the same
   place and outside the objects. Rows first, then columns; each direction's offsets average 0.
   The reference takes out what B left of the sky: a row that runs beside a galaxy for most of
   its length is measured on its other part only, where an error of B does not average out, but it
   shares that error with the rows beside it.
3. Objects: after the first round, E filtered with medians of three across both directions (so
   that one defective line is never an object) and a box mean of 7 x 7; samples more than Object
   limit times its noise width above (twice below) and 3 pixels around them are left out, B is
   measured again outside them (cells more than half covered have no level), and the first
   round's offsets, measured with the objects, are set to 0. Four rounds.
4. A direction keeps its offsets only if the sum of their squares exceeds that of the half
   differences d of each line (which carry the noise of the measurement, not the offset) by
   1 + 10 / sqrt(N): a frame without a pattern stays as it is.
5. Partly defective lines: along each line the difference Q of E to the median of two lines on
   each side; binary segmentation (Scott and Knott 1974) with the statistic of a single change
   in the mean (Hinkley 1970), taken above Step limit (8), parts of at least 16 samples, each
   part's mean of Q subtracted.

Pieces along a line (1 to 16) let the offset change linearly between the middles of pieces. The
result is I less the pattern through the blend mode Subtract, so that Result: Line pattern kept as
a layer gives the corrected image bit for bit; nothing is clipped or scaled (`keeps_linearity`,
`keeps_flux_scale`), and a reduced preview is not offered because a reduced copy averages the
lines away.

**Limits.** The pattern broader than about half the Background scale stays: it cannot be told from
sky of that size. An object that fills nearly a whole line leaves too few samples to measure it;
the line keeps offset 0 (`unmeasured_lines`). Each offset is a mean of n samples and carries noise
of sigma / sqrt(n) common to its line. A gain that differs from line to line is the flat field's
business, dead or saturated lines are defects for Cosmetic Correction.

**Tested** (`tests/line_pattern_removal_test.cpp`, `python/tests/test_preprocessing.py`, the CLI
test `cli.cosmetic_correction_line_pattern`, the app tests "Cosmetic Correction removes the line
pattern when asked" and "cosmetic_correct_frames removes the line pattern"), on a synthetic sky of
480 x 360 pixels with noise sigma, a gradient of 6 sigma, 150 stars, a galaxy of 40 sigma that
fills half the width of 100 rows and a faint nebula, and offsets of 0.9 sigma per row (white and a
wave of 7 rows), 0.4 sigma per column, a column offset by 4 sigma from row 200 and a row by
3 sigma from column 300:

| Measure                                                     | Bound          | Result        |
|-------------------------------------------------------------|----------------|---------------|
| Rows narrower than 16 lines, rms of what is left            | < 0.10 sigma   | 0.06 sigma    |
| Columns narrower than 16 lines                              | < 0.10 sigma   | 0.07 sigma    |
| Rows in all (the broad part of white offsets stays)         | < 0.20 sigma   | 0.15 sigma    |
| Partial column and row, each part against its neighbours    | < 0.25 sigma   | 0.02 to 0.13  |
| Rows beside the galaxy (dark band)                          | < 0.05 sigma   | 0.025 sigma   |
| The same with a plain median per row                        | below -1 sigma | -1.9 sigma    |
| Gradient: worst mean of 60 x 60 blocks of what is left      | < 0.15 sigma   | 0.05 sigma    |
| The same with a plain median per row                        | above 2 sigma  | 3.1 sigma     |
| Frame without a pattern, mono and raw colour                | unchanged      | bit for bit   |
| Noise about the background after / before (of sigma)        | 0.95 to 1.1    | 1.00 / 1.38   |
| Raw colour frame, each colour: rows narrower than 8 lines,  | < 0.2          | 0.06 to 0.11  |
| what is left over what there was                            |                |               |
| Raw colour frame: level of each colour moved                | < 0.02 sigma   | < 0.002 sigma |

Also: the colours measured together mix their levels into a column pattern, each on its own does
not; a colour image with a channel without a pattern leaves that channel bit for bit; Pieces 4 on
an offset that grows along the row leave less than half of what one piece leaves at the row's
end; no partial lines in noise (three seeds, mono and raw colour); the same result with 1 and 7
threads; options out of range refused; Result: Line pattern equal to the pattern within 0.1 sigma
and, kept as a model or layer, the corrected image bit for bit; the frame path with its HISTORY,
NOISE00 measured again and a frame without a pattern unchanged; Cosmetic Correction with the line
pattern equal to the defects then `remove_line_pattern`, without it unchanged. The tests depend
on no time, font or network.

## Cosmetic correction

<!-- MOVED FROM docs/architecture.md 4260-4266 -->

**Line pattern.** `CosmeticCorrectionOptions::line_pattern` removes the line pattern of each frame
(section "Line pattern removal") after its defects are replaced, so that a hot column does not
count as an offset, in the same pass over the files. A frame's HISTORY says what was found, its
noise keywords NOISEnn are measured again (multiresolution support, the root mean square of the
four places of a raw colour frame, as calibration measures them), and the memory budget counts
eight copies of a frame instead of four. Calibration refuses it within its run; without it the
results are the same as before, bit for bit.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU line_pattern_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU line_pattern_removal -->

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 4354-4357 segments 1, 2 reworded, 3; 4358-4366 -->

**Sources.** Siril (Team free-astro, GPL-3.0-or-later, https://gitlab.com/free-astro/siril,
`src/filters/banding.c`) and Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
https://github.com/setiastro/setiastrosuitepro, `src/setiastro/saspro/banding_blaster.py`,
`blemish_blaster.py`), read, nothing taken; L. Shao et al., Research in
Astronomy and Astrophysics 24 (2024), 025021, doi:10.1088/1674-4527/ad1793 (row offsets of CMOS
sensors as an additive read-out offset); B. J. Rauscher, PASP 136 (2024), 015001 (NSClean); the
JWST pipeline's Clean Flicker Noise,
https://jwst-pipeline.readthedocs.io/en/latest/jwst/clean_flicker_noise/main.html; A. J. Scott
and M. Knott, Biometrics 30 (1974), 507-512; D. V. Hinkley, Biometrika 57 (1970), 1-17.

- Read as well, nothing taken: V. Peris, "Correcting Defective Lines in PixInsight", Pleiades
  Astrophoto, 2019-12-23, https://pixinsight.com/tutorials/LDD-LPS/.
- Siril documents [banding reduction][siril-banding] and [defect correction][siril-defects].

<!-- LINK DEFINITIONS FROM docs/architecture.md 15165, 15166 -->

[siril-banding]: https://siril.readthedocs.io/en/latest/processing/banding.html
[siril-defects]: https://siril.readthedocs.io/en/stable/processing/cc.html

## See also
