<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Statistics

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

<!-- MOVED FROM README.md 1434-1447 -->

Process › Information › Statistics shows exact statistics of the active image's data, a column for
each channel and one for the luminance of a colour image: the samples measured and those left out
(non-finite, or out of range), mean, median, minimum and maximum with the first pixel that has
them and how many pixels have them (1.0 in thousands of pixels is a clipped image), standard
deviation, average deviation, MAD, biweight midvariance, variance and the noise
estimate. They are of the image every process sees, its layers flattened, and of the stored
samples, never of the display stretch. The image box pins another open image; Region measures the
whole image or the selection, and Range leaves out the samples at or below a low limit and at or
above a high one (off by default; 0 and 1 leave out black edges and saturated stars). The Options
menu switches rows on and off, writes the numbers from 0 to 1, on an 8- to 16-bit scale or in
scientific notation, and normalises the MAD, the average deviation and the biweight midvariance to
estimates of the standard deviation (on by default; the labels say by which factor). The values
follow every step and undo, are computed in the background without sampling, and can be copied
as text separated by tabs or saved as CSV. The window changes nothing in the image.

<!-- MOVED FROM docs/architecture.md 14711-14761 -->

Process › Information › Statistics (`statistics_window.{h,cpp}`) shows the engine's statistics
("Image statistics" above) of an image in a floating tool window: a column per channel (Red,
Green, Blue; Grey; Channel n otherwise) and one for the luminance of a colour image, a row per
statistic. It is a command in the group Information of the tool panel, opened like Plate Solve by
`MainWindow::open_statistics_window`; one window at a time. It changes nothing in the image and
makes no step, and it is no process: it cannot be applied or kept as an icon, since it
keeps no settings that could act on an image. Its row dropped on an image opens it for that image
(`MainWindow::open_command_for`), also when it was pinned to another.

- **The image.** What is measured is what every process works on: the document's render
  (`ImageSession::image`, the visible layers flattened with the adjustment layers applied), not
  a process window's preview and never the display stretch. The window follows the active image;
  its image box pins another open image, and when that one closes the window follows the active
  image again and says so.
- **Rows and options.** Samples, Non-finite, Out of range, Mean, Median, Median, mag/arcsec² (the
  surface brightness of each channel's median from the zero points of Flux Calibration, a dash
  where the header has none, for Luminance and where the median is not above 0), Minimum, Minimum
  at x, y, Maximum, Maximum at x, y, Standard deviation, Average deviation, MAD, Biweight
  midvariance, Variance and Noise (multiscale, 1 layer); each is switched on and off in the
  Options menu, which also chooses the numbers (real from 0 to 1 with six decimals, the default;
  the value times 2^n - 1 for 8, 10, 12, 14 and 16 bits with three decimals, a variance times the
  square; scientific notation) and Normalise Scale Estimators (on by default), which shows MAD ×
  1.4826, Average deviation × 1.2533 and √ Biweight midvariance ÷ 1.009179 and labels the rows so.
  Region is the whole image or the selection (its weights choose the pixels; the whole image,
  said so, while it has none switched on). Range is off by default; on, it leaves out the samples
  at or below its low limit and at or above its high one (0 and 1 by default). The options are
  kept in the settings (`statistics_window/...`). Numbers are written by `number_locale` whatever
  the system's locale; a value that is not there is a dash.
- **Computing.** A request (the image, the selection's weights, the statistics of the rows shown,
  the range) is computed on the global thread pool with `image_statistics` and
  `luminance_statistics`: first all but the noise, then the noise as a second computation that
  fills its row. A change of the image (`shown_changed`, `history_changed`: a step, undo, redo, a
  layer, the selection), of the options or of the image followed makes a new request after a
  short pause; a request equal to the one shown computes nothing. A new request cancels the one
  running through its flag, and a result is shown only if it belongs to the newest request
  (`StatisticsWindow::set_computation` lets tests end computations in the order they choose).
  While it computes, the values stay, dimmed, and a small indicator turns beside the status line;
  every cell has the width of the widest text a format can write ("-0.000000e-000"), in a font of
  digits of one width, so nothing changes size or place. Nothing is computed while the window is
  hidden.
- **Copy and CSV.** Copy puts the table as shown on the clipboard, separated by tabs, a missing
  value empty. Save as CSV writes it after lines that start with "#" and give the image's name and
  file name (no folder), the region with its pixels, the range, the number format and the
  scaling, in UTF-8 with fields that hold a comma in quotes.

`statistics_window_test.cpp` checks the numbers of every format, following the active image and a
pinned one, a step and its undo, the engine's values in every format with and without
normalisation, a range, the selection and its inversion, the options kept, the tab-separated and
CSV texts and the file, and with a computation the test ends: cells that keep their size and place
for the widest values, the cancellation of an outdated request, a late result never shown, and a
failure that says why.

## Method

## Image statistics

<!-- MOVED FROM docs/architecture.md 1728-1763 -->

`image_statistics(image, options, context)` and `luminance_statistics(image, options, context)`
(`starbench/statistics.h`) measure the samples of each channel, or of the luminance of a colour
image, with options (`StatisticsOptions`): which statistics beyond the default ones are computed
(`StatisticsSet`), a rectangle of pixels (`region`), the weights of a selection that choose pixels
(`mask`, a pixel counts where its weight is above 0, or below 1 with `mask_inverted`; the weights
do not weigh the samples) and a `range` that leaves out the finite samples at or below `low` and at
or above `high`. Non-finite samples never count. With n the samples that remain, the values are:

| Value | Definition | Source |
|---|---|---|
| `finite_count`, `non_finite_count` | the finite samples of the region and the mask, and the NaN and infinite ones | |
| `out_of_range_count`, `count` | the finite samples the range leaves out, and n, those that remain | |
| `mean` | (1/n) Σ x | |
| `variance`, `standard_deviation` | the population variance (1/n) Σ (x - mean)², and its square root | sums per block, combined pairwise: T. F. Chan, G. H. Golub and R. J. LeVeque, The American Statistician 37 (1983) |
| `median` | the middle order statistic; for even n the mean of the two middle ones | exact selection, no sample skipped |
| `minimum`, `maximum` | the extremes; with `extreme_positions` the first pixel (x, y) in row-major order, top row first, that has each | |
| `minimum_count`, `maximum_count` | how many of the n samples equal each extreme (-0 equals +0); 0 for n = 0 | |
| `average_deviation` | (1/n) Σ \|x - median\|; × sqrt(π / 2) = 1.2533 estimates σ of normally distributed data, whose mean absolute deviation is σ sqrt(2 / π) | R. C. Geary, Biometrika 27 (1935) |
| `mad` | median \|x - median\| (same rule for even n); × 1.4826 estimates σ of normally distributed data | F. R. Hampel, JASA 69 (1974); P. J. Rousseeuw and C. Croux, JASA 88 (1993) |
| `biweight_midvariance` | n Σ (x - M)² (1 - u²)⁴ / [Σ (1 - u²)(1 - 5u²)]², u = (x - M) / (9 MAD), M the median, both sums over \|u\| < 1; 0 where the MAD is 0; a variance, whose square root ÷ 1.009179 estimates σ | F. Mosteller and J. W. Tukey, Data Analysis and Regression (1977); T. C. Beers, K. Flynn and K. Gebhardt, AJ 100, 32 (1990), eq. 9 |
| `noise` | the standard deviation of the first detail layer of the starlet transform ÷ that layer's value for unit white noise, over the samples where none of the first four layers is significant (the multiresolution support, below); 0 if no coefficient is usable or the samples show no noise | J.-L. Starck and F. Murtagh, "Automatic noise estimation from the multiresolution support", PASP 110 (1998) 193-199 |
| luminance | Y = 0.2126 R + 0.7152 G + 0.0722 B per pixel in double precision, rounded to float, as `extract_luminance` with `LuminanceKind::luminance` | Recommendation ITU-R BT.709-6, item 3.2 |

The counts, minimum, maximum, mean, variance and standard deviation come from one pass and are
always computed. The samples at the extremes are counted in that pass: a count that starts anew at
each new extreme, behind one comparison per extreme that almost every sample fails, so that it
costs a few per cent of that pass on one thread and nothing measurable when the pass is limited by
memory; per block, and the blocks combined in order, so that it does not depend on the threads.
The median and the MAD are computed by default; the average deviation, the
biweight midvariance, the positions and the noise only on request, and each only with what it
needs (the median for the deviations from it, the MAD for the biweight midvariance); a value
neither asked for nor needed is NaN, a position none. With the default options the values are bit
for bit those of `image_statistics(image, context)`, which the existing callers keep using.
There is no signal-to-noise ratio: from the samples of an image alone the signal is not defined
(the mean of a region holds the background, the sky glow and the target alike), so no figure
would mean what its name says.

<!-- MOVED FROM docs/architecture.md 1795-1811 -->

Cost and determinism. The whole image without a mask is measured in place, as without options; a
region of whole rows too. A narrower region or a mask is first gathered into a compact copy, by
blocks of rows whose offsets come from counts per block, in row order. Every sum is taken per
block of 2^16 samples in double precision and the blocks are combined in their order, the order
statistics are exact (radix selection, `select_ranks`), and the first extreme of the first block
of rows that has it wins: so every value is the same, bit for bit, with any number of threads.
`tests/statistics_options_test.cpp` compares every value with plain implementations on synthetic
planes (NaN, infinities, constant planes, ties, ranges, regions, masks, one pixel), checks the
positions with ties, a region against the same crop, independence of the threads, the noise of
white noise and the luminance against `extract_luminance`; `statistics_test.cpp` keeps the
values without options as they were.

`starbench-cli stats` takes the same options (`--with`, `--range`, `--region`, `--luminance`), the
Python functions `image_statistics` and `luminance_statistics` take them as keyword arguments
(`median`, `mad`, `average_deviation`, `biweight_midvariance`, `extreme_positions`, `noise`,
`region`, `range`, `mask`, `mask_inverted`), and the MCP tool `image_statistics` as arguments; the
fields have the same names everywhere.

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

## See also
