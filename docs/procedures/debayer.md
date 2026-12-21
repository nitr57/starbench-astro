<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Debayer

This page is not written yet.

`debayer` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
