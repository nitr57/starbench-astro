<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Debayer

This page holds text moved from the former documentation and is not rewritten yet.

`debayer` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 947-968 segment 3 -->

Debayer makes the
raw frames of a one-shot colour camera into colour images, with RCD (the default: sharp, round
stars, the fewest colour fringes), VNG, bilinear or superpixel; the Bayer pattern comes from the
frame's header or is chosen. Use them on calibrated frames, Cosmetic Correction first. Apply to
Active Image does the same for the active image and opens the result as a new image.

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS debayer -->

`starbench-cli preprocess --set debayer.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Method | `method` | Debayering | one of `rcd`, `vng`, `bilinear`, `superpixel` | `rcd` | How the two colours each pixel did not see are found from its neighbours.<br>`rcd` (RCD): ratio corrected demosaicing: sharp, with round stars and the fewest colour fringes; for most frames.<br>`vng` (VNG): variable number of gradients: interpolates along the directions of least change.<br>`bilinear` (Bilinear): the mean of the nearest pixels of each colour: soft, with colour fringes at stars; the flux of each colour is kept closest.<br>`superpixel` (Superpixel): each cell of 2 × 2 pixels becomes one pixel: half the width and height, nothing interpolated; the astrometric solution is removed. |
| Bayer pattern | `pattern` | Debayering | one of `auto`, `RGGB`, `BGGR`, `GRBG`, `GBRG` | `auto` | The colours of the top left cell of 2 × 2 pixels.<br>`auto` (From the frame): the colour filter array of an XISF file, else BAYERPAT moved by XBAYROFF and YBAYROFF and by the row order of a FITS file; a frame without them fails.<br>`RGGB` (RGGB): red at the top left.<br>`BGGR` (BGGR): blue at the top left.<br>`GRBG` (GRBG): green, then red, in the top row.<br>`GBRG` (GBRG): green, then blue, in the top row. |
| Write | `output` | Output | one of `colour`, `channels`, `both` | `colour` | What is written for each frame.<br>`colour` (Colour image): one colour image.<br>`channels` (Channels): the red, green and blue channels as three files, with \_R, \_G and \_B after the suffix.<br>`both` (Both): the colour image and its three channels. |
| Measure the noise | `measure_noise` | Output | `true` or `false` | `true` | Measures the noise of each colour on its own samples, before anything is interpolated, and records it as NOISE00 to NOISE02. |
| File format | `file_format` | Output | one of `input`, `fits`, `xisf` | `input` | The format of the results; the name of each is the frame's with the suffix and the format's extension.<br>`input` (As the frame): FITS or XISF as the frame is; frames of other formats give FITS.<br>`fits` (FITS): always FITS.<br>`xisf` (XISF): always XISF. |
| Samples | `sample_format` | Output | one of `float32`, `uint16`, `uint32` | `float32` | How the results store their samples. Floating point keeps values below 0 and above 1; the integer formats limit them to 0 to 1, NaN becoming 0.<br>`float32` (32-bit float): keeps every value; for further processing.<br>`uint16` (16-bit integer): half the size; values below 0 are cut.<br>`uint32` (32-bit unsigned integer): values below 0 are cut. |
| Replace results | `overwrite` | Output | `true` or `false` | `false` | Replaces results that exist in the output folder. Off, a frame whose result exists fails. A frame itself is never replaced. |
| Stop at a failure | `stop_on_error` | Output | `true` or `false` | `false` | Stops at the first frame that fails; the frames after it are not started. Off, the other frames are done. |

<!-- END GENERATED PARAMETERS debayer -->

## Method

## Debayering frames

<!-- MOVED FROM docs/architecture.md 4370-4420 -->

A one-shot colour camera has a colour filter array in front of its sensor: each pixel sees red,
green or blue, in a Bayer pattern of 2 x 2 cells with two greens on one diagonal. Its raw frames
have one channel; debayering (demosaicing) finds the two colours each pixel did not see from its
neighbours and makes a colour image. `debayer_frames` (`starbench/debayer.h`,
`engine/src/frames/debayer.cpp`) does it for a list of files, with the rules of `calibrate_frames`
for the output folder, the suffix (`_debayered`), formats, existing results, `stop_on_error` and
the memory budget; `debayer_image` does it for one image. Debayering comes after calibration and
cosmetic correction (both work on the raw frame, with neighbours of the same colour) and before
registration.

**The pattern** is that of the top left pixel of the image as Starbench holds it (top row first):
given by the user, or read from the frame (`debayer_pattern`): the colour filter array of an XISF
file, else BAYERPAT moved by XBAYROFF and YBAYROFF, and for a FITS file stored bottom up
(ROWORDER) by its height, as `read_cfa_pattern` reads it. A crop, mirror or quarter turn moves the
pattern with the pixels (Crop and the geometric transforms rewrite BAYERPAT).
X-Trans patterns (6 x 6), images with more than one channel and frames without a pattern are
refused with a message; within a batch such a frame fails and the others go on.

**Methods** (`DebayerMethod`):

- `rcd`, the default: ratio corrected demosaicing by Luis Sanz Rodríguez (version 2.3), ported from
  librtprocess (GPL-3.0-or-later; the algorithm GPL-3.0). It estimates the direction of edges
  from the local discrimination of vertical and horizontal gradients, fills green along them with
  ratios of low-pass filtered values, and red and blue from colour differences. It keeps stars round
  and gives the fewest colour fringes. It works in bands of 128 rows with a border of 9, so that the
  result does not depend on the number of threads, and on samples normalised to 0..1 by the
  frame's minimum and maximum, as its constants expect.
- `vng`: variable number of gradients (E. Chang, S. Cheung and D. Pan, Proc. SPIE 3650, 1999),
  ported from librtprocess (after dcraw). For each pixel eight gradients in the directions around it
  are measured, and the colour differences of the directions whose gradient is below a threshold
  are averaged. Unlike the original, the measured greens are kept as they were.
- `bilinear`: the mean of the nearest pixels of each colour (adjacent ones weighted 2, diagonal
  ones 1). It keeps the flux of each colour best and is the softest, with colour fringes at stars.
- `superpixel`: each cell of 2 x 2 pixels becomes one pixel with its red, the mean of its greens
  and its blue; nothing is interpolated. The result has half the width and height (an odd last
  row or column is dropped), the astrometric solution is removed with a warning and XPIXSZ,
  YPIXSZ, PIXSIZE1 and PIXSIZE2 are doubled.

In every method the measured sample of each pixel stays in its channel unchanged. A NaN sample
(such as a pixel calibration had no flat for) is filled for the interpolation from its finite
neighbours of the same colour, and its pixel is NaN in all three channels of the result, so that
stacking leaves it out; the count is reported. The literature of the methods and their comparison
(B. K. Gunturk et al., IEEE Signal Processing Magazine 22, 2005, 44-54) shows the trade-offs; for
astronomical frames, where stars are small and many, the colour fringes at stars weigh most.

**Header.** BAYERPAT, XBAYROFF and YBAYROFF are removed. With `measure_noise` the noise of each
colour is measured on its own samples before anything is interpolated (the starlet noise of the
four places of the cell, the two greens combined) and written as NOISE00 to NOISE02, so that the
weights of an integration see the noise of the raw data and not the smoothed noise of the
interpolation. A HISTORY entry names the method and the pattern. `DebayerOutputKind` writes the
colour image, its three channels as files with `_R`, `_G` and `_B` after the suffix, or both.

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 4422-4429 segment 2 -->

The ports of RCD and VNG were
checked line by line against their originals.

## See also
