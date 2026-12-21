<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Cosmetic Correction

This page is not written yet.

`cosmetic_correction` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS cosmetic_correction -->

`starbench-cli preprocess --set cosmetic_correction.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Find defects in each frame | `detect` | Detection | `true` or `false` | `true` | | Finds pixels in each frame that are far above or below their neighbours and sharper than a star, such as hot pixels and cosmic-ray hits. |
| Find defects that recur in the frames | `series` | Detection | `true` or `false` | `true` | | Averages the frames, each against its own noise, and finds the pixels that stand above or below their neighbours at the same place in nine frames of ten: hot pixels too faint to be told from a star in one frame. They are replaced in every frame. Reads the frames once more; needs at least 8 frames, with fewer it finds nothing and says so. |
| Hot limit | `hot_sigma` | Detection | real number from 2 to 50 σ | `5` σ | | Pixels more than this many noise units above the median of their neighbours, and too sharp for a star, are hot. |
| Cold limit | `cold_sigma` | Detection | real number from 2 to 50 σ | `5` σ | | Pixels more than this many noise units below the median of their neighbours, and below the darker quarter of the pixels around, are cold. |
| Sharpest stars | `star_fwhm` | Detection | real number from 0 to 5 px | `0` px | | The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a defect. Automatic (0) measures the stars of each frame and takes 0.8 × their median FWHM, at most 2 px; 1 px with fewer than 10 stars; for raw colour frames 2 px where defects are found with Look at the other colours, else 1 px. A value set by hand from 0.5 px on gets a warning where it lies above the stars' width, since their cores are then taken for defects. |
| Look at the other colours | `cfa_star_test` | Detection | `true` or `false` | `true` | | In raw colour frames a pixel is kept as part of a star when the pixels of the other colours next to it carry the star's light on both axes; a hot pixel lights none of them. |
| Neighbours | `neighbours` | Detection | one of `automatic`, `adjacent`, `cfa` | `automatic` | | The pixels a defect is compared with and replaced by the median of.<br>`automatic` (Automatic): of the same colour for a raw colour frame whose header names its Bayer pattern, adjacent otherwise.<br>`adjacent` (Adjacent): the eight adjacent pixels.<br>`cfa` (Same colour): the eight pixels of the same colour, two pixels away, for raw colour frames. |
| Hot limit | `dark_hot_sigma` | Master Dark | real number from 0 to 200 σ | `20` σ | | Pixels of the master dark more than this many noise units above the median of their neighbours are hot; 0 leaves the test out. |
| Cold limit | `dark_cold_sigma` | Master Dark | real number from 0 to 200 σ | `20` σ | | Pixels of the master dark more than this many noise units below it are cold; 0 leaves the test out. |
| Hottest share | `dark_hot_share` | Master Dark | real number from 0 to 5 % | `0` % | | The share of the pixels of the master dark that are hot in any case, the hottest first; 0 for none. |
| Coldest share | `dark_cold_share` | Master Dark | real number from 0 to 5 % | `0` % | | The share of the pixels of the master dark that are cold in any case, the coldest first; 0 for none. |
| Hot level | `dark_hot_level` | Master Dark | real number from 0 to 1 | `0` | | Every pixel of the master dark above this level (0 to 1) is hot as well; 0 for none. |
| Column limit | `dark_column_sigma` | Master Dark | real number from 0 to 50 σ | `5` σ | | Columns of the master dark more than this many robust deviations from the others are defective in their whole height; 0 for none. |
| Remove line pattern | `line_pattern` | Line Pattern | `true` or `false` | `false` | | Measures an offset of each row and column of each frame against the sky beside it and subtracts it: the banding of many cameras, which differs from frame to frame. Stars, nebulae, galaxies and the gradient stay. The noise keywords of calibration are measured again. |
| Lines | `line_lines` | Line Pattern | one of `both`, `rows`, `columns` | `both` | `line_pattern` is `true` | Which lines carry the pattern; a direction without one is left as it is.<br>`both` (Rows and columns): both directions.<br>`rows` (Rows): the rows only.<br>`columns` (Columns): the columns only. |
| Partly defective lines | `line_partial` | Line Pattern | `true` or `false` | `true` | `line_pattern` is `true` | Also finds lines whose offset changes part way, such as a column that sits higher from one row on, and corrects each part on its own. |
| Step limit | `line_partial_limit` | Line Pattern | real number from 4 to 50 σ | `8` σ | `line_partial` is `true`, and `line_pattern` is `true` | How certain a change of offset along a line must be, in units of its uncertainty; higher finds fewer. |
| Pieces along a line | `line_pieces` | Line Pattern | whole number from 1 to 16 | `1` | `line_pattern` is `true` | Measures each line in this many pieces, joined smoothly, for an offset that changes gradually along it; 1 gives each line one offset. |
| Object limit | `line_protection` | Line Pattern | real number from 1.5 to 10 σ | `3` σ | `line_pattern` is `true` | Areas that stand out from the smoothed background by more than this many noise units are left out of the measurement of their lines. |
| Background scale | `line_scale` | Line Pattern | real number from 16 to 1024 px | `64` px | `line_pattern` is `true` | The size of the cells of the background surface, in pixels; a pattern that changes over fewer lines than about half of this is removed. |
| Each colour on its own | `line_per_colour` | Line Pattern | `true` or `false` | `true` | `line_pattern` is `true` | Raw colour frames whose header names the Bayer pattern are measured colour by colour. |
| File format | `file_format` | Output | one of `input`, `fits`, `xisf` | `input` | | The format of the results; the name of each is the frame's with the suffix and the format's extension.<br>`input` (As the frame): FITS or XISF as the frame is; frames of other formats give FITS.<br>`fits` (FITS): always FITS.<br>`xisf` (XISF): always XISF. |
| Samples | `sample_format` | Output | one of `float32`, `uint16`, `uint32` | `float32` | | How the results store their samples. Floating point keeps values below 0 and above 1; the integer formats limit them to 0 to 1, NaN becoming 0.<br>`float32` (32-bit float): keeps every value; for further processing.<br>`uint16` (16-bit integer): half the size; values below 0 are cut.<br>`uint32` (32-bit unsigned integer): values below 0 are cut. |
| Replace results | `overwrite` | Output | `true` or `false` | `false` | | Replaces results that exist in the output folder. Off, a frame whose result exists fails. A frame itself is never replaced. |
| Stop at a failure | `stop_on_error` | Output | `true` or `false` | `false` | | Stops at the first frame that fails; the frames after it are not started. Off, the other frames are done. |

<!-- END GENERATED PARAMETERS cosmetic_correction -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
