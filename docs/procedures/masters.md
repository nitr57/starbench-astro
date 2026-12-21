<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Masters

This page holds text moved from the former documentation and is not rewritten yet.

`masters` · Menu: not written yet · Command: not written yet · GPU: not written yet

## When to use it

## In the program

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS masters -->

`starbench-cli preprocess --set masters.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Rejection | `rejection` | | one of `automatic`, `none`, `min_max`, `percentile_clipping`, `sigma_clipping`, `robust_sigma_clipping`, `winsorised_sigma_clipping` | `automatic` | How samples that stand apart from the others of their pixel, such as hot pixels and satellite trails, are left out before the mean.<br>`automatic` (Automatic): by the number of frames: none for 1 or 2, for 3 to 5 percentile clipping for flats and min/max for bias and dark frames, robust sigma clipping for 6 to 9, winsorised sigma clipping from 10.<br>`none` (None): every sample counts.<br>`min_max` (Min/max): leaves out the lowest and the highest samples of each pixel.<br>`percentile_clipping` (Percentile clipping): leaves out samples further from the median than a share of it; suits few frames far above zero, such as flats.<br>`sigma_clipping` (Sigma clipping): leaves out samples beyond the limits around the median, in standard deviations, while some are left out; finds outliers from about 20 frames.<br>`robust_sigma_clipping` (Robust sigma clipping): sigma clipping with the median absolute deviation as the spread: finds outliers among few frames, but leaves out more good samples.<br>`winsorised_sigma_clipping` (Winsorised sigma clipping): as robust sigma clipping, with a centre and spread that outliers move less; best from about 10 frames. |
| Scale Bayer sites separately | `cfa_sites` | Flats | `true` or `false` | `true` | Scale each of the four positions in a Bayer flat to the median of that position in the first flat. Keeps changes in the colour of the illumination out of the rejection. |
| Large-scale rejection | `large_scale_flats` | Flats | `true` or `false` | `false` | In flats, extend groups of rejected bright or dark pixels to cover their edges. Uses a second pass on the CPU. |
| Low limit | `sigma_low` | Fine tuning | real number from 0.5 to 10 σ | `4` σ | Sigma clipping: samples further below the centre than this many robust standard deviations are left out. |
| High limit | `sigma_high` | Fine tuning | real number from 0.5 to 10 σ | `3` σ | Sigma clipping: samples further above the centre than this many robust standard deviations are left out. |
| Lowest left out | `min_max_low` | Fine tuning | whole number from 0 to 20 | `1` | Min/max: how many of the lowest samples of each pixel are left out. |
| Highest left out | `min_max_high` | Fine tuning | whole number from 0 to 20 | `1` | Min/max: how many of the highest samples of each pixel are left out. |
| Low share | `percentile_low` | Fine tuning | real number from 0 to 1 | `0.2` | Percentile clipping: samples further below the median than this share of it are left out. |
| High share | `percentile_high` | Fine tuning | real number from 0 to 1 | `0.1` | Percentile clipping: samples further above the median than this share of it are left out. |

<!-- END GENERATED PARAMETERS masters -->

## Method

## Combining frames

<!-- MOVED FROM docs/architecture.md 2194-2196 -->

The frames must have the same size and channel count (otherwise `ProcessError`, naming the frame).
A master given as `subtract` (a master bias, or a dark of the flats' exposure, for flat frames) is
loaded whole and subtracted from every sample first.

<!-- MOVED FROM docs/architecture.md 2241-2263 -->

**Statistics.** For each frame and channel the median m and the robust standard deviation
σ = 1.4826 x MAD (P. J. Rousseeuw and C. Croux, JASA 88, 1993) are measured on the finite samples
(after the subtraction) of evenly spaced rows, row k of n at (2k + 1) x height / (2n), with n chosen
for at most 2^21 samples per channel (all rows of smaller frames). The rows depend only on the image
size, so neither the budget nor the threads change them. Both are exact order statistics; without a
master to subtract they are selected on several threads by the radix selection of the image
statistics (`statistics_range.h`), which gives the values of a selection by `std::nth_element` bit
for bit, except where a sample is -0, which compares equal to +0 and makes either the median: such
channels, and those after a subtraction, are measured with `std::nth_element` as before.

**Normalisation** brings every frame to the first frame's level: a sample v of frame i becomes
(v - offset) x scale + reference, per channel:

| Method | offset | scale | reference | For |
|---|---|---|---|---|
| `none` (default) | 0 | 1 | 0 | bias and dark frames |
| `multiplicative` | 0 | m_1 / m_i | 0 | flat frames under changing light |
| `additive` | m_i | 1 | m_1 | frames whose level differs by an offset |
| `additive_with_scaling` | m_i | σ_1 / σ_i | m_1 | light frames under a changing sky |

A median of 0 or less (multiplicative) or a spread of 0 (scaling) is a `ProcessError`. Scaling flat
frames to a common level before they are combined follows S. B. Howell, Handbook of CCD Astronomy,
2nd edition (2006), chapter 4.

<!-- MOVED FROM docs/architecture.md 2332-2341 -->

Samples that are NaN or infinite (after the subtraction) do not count and are reported as
`non_finite_samples`; a pixel without any finite sample is NaN. The report gives the methods used,
per frame the medians, noise, normalisation and the samples rejected low and high, per channel the
totals, the strips, the frames decoded, and warnings for files listed twice and for frames whose
exposure, temperature, gain, offset or binning differ from the first frame's (see below). The result
has the first frame's keywords and ICC profile, NCOMBINE and HISTORY entries that name the methods
and the master subtracted. Its astrometric solution follows the rule of "Images made from images"
(World coordinates): registered frames carry the reference frame's solution, which the stack
keeps; frames whose solutions differ, such as dithered frames solved one by one and not
registered, give a stack without one and a warning.

## Superbias

<!-- MOVED FROM docs/architecture.md 3927-3951 -->

A master bias holds the fixed pattern of the sensor and the read noise of its frames divided by
the root of their number, and subtracts both from every frame it calibrates. `make_superbias`
(`starbench/superbias.h`, `engine/src/frames/superbias.cpp`) keeps the pattern without the noise.
Per channel, with P the plane of the master:

1. L, the large-scale structure: the residual of a multiscale transform after `layers` layers
   (7; 1 to 10; scales of 1, 2, 4, ... pixels) are removed. The median transform (the default)
   takes for layer j the median of the square of 2^(j + 1) + 1 pixels around each pixel, over 3 x 3
   samples for the first layer and 5 x 5 samples spaced 2^(j - 1) apart for the others, the
   borders mirrored and non-finite samples left out; it is robust to hot pixels and defective
   columns. The starlet transform (`multiscale/starlet.h`) is the other choice.
2. c(x), the pattern of the columns (`columns`, on): the mean of each column of P - L, trimmed by
   `trim` (0.2; 0 to 0.4) at each end.
3. r(y), the pattern of the rows (`rows`, off): the same of each row of P - L - c.
4. The superbias L + c + r. Without `exclude_large_scale` (on) L is left out of all three: the
   means are those of P and the model is the line pattern alone.

At least one orientation is needed. Both at once make one model, the rows taken from what the
columns leave. The image keeps the master's keywords but its noise keywords (NOISEnn), gets
`BIASMODL = 'superbias'`, `BIASSRC` (the master's file name) and HISTORY entries that say from
what and how it was modelled and the noise left out; the report gives per channel that noise
(1.4826 x MAD of P less the model) and the spread of each pattern. `write_superbias` reads the
master from a file and writes the model as 32-bit floating point, by default next to it as
`<name>_superbias` (`superbias_path`), never over the master and over an existing file only when
asked. Every line runs in parallel on its own, so the result does not depend on the threads.

<!-- MOVED FROM docs/architecture.md 3958-3971 -->

[Henne, slide 8][henne-super] shows seven median layers with large structures excluded,
applied along rows. Starbench defaults to columns. The fraction trimmed at each end is
rounded down to a whole sample, as in [SciPy's trimmed mean][trim-mean]. Trimming 20 %
at each end is also used in robust statistics, for example in [WRS2][trim-example].
The median transform is that of J.-L. Starck, F. Murtagh and A. Bijaoui, "Image
Processing and Data Analysis: The Multiscale Approach", Cambridge University Press 1998. The
sampled squares of the transform, the one model of both orientations and the report are
Starbench's. A transform of 7 layers sees structures of a few hundred pixels: on a small frame
fewer layers keep a glow out of the line means.

The command line has `superbias <master-bias> <output>` (`--rows`, `--no-columns`, `--transform`,
`--layers`, `--trim`, `--keep-large-scale-in-means`), Python `make_superbias(image)`, the MCP
server `make_superbias`, and the Make Master dialogue of Calibration a Superbias choice for a
master bias, which writes the model next to the master and takes it as the master bias.

## Master flats

<!-- MOVED FROM docs/preprocessing.md 76-88 -->

### Master flats and overscan

With `masters.cfa_sites` on (the default), a Bayer flat is scaled separately at the four
positions of its repeating cell, including the two green positions. The median at each
position after subtraction is brought to that of the first flat. A mixture of known and
missing or different Bayer patterns fails this check. Frames without a pattern use one
factor per channel. Switch this option off to use a single factor for a mosaic.

`masters.large_scale_flats` is on in Thorough and off in Quick and Balanced. For flats
with rejection, a second CPU pass extends coherent low and high rejection areas, using
two smoothing layers and growth of two. It keeps the original estimate if the enlarged
areas would remove every remaining sample. Allow an extra two bits per sample for masks
with each row rounded up to whole bytes.

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 3953-3957 -->

The method follows J. Conejero (Pleiades Astrophoto), "New Tool: Superbias",
PixInsight Forum, 5 July 2014,
https://pixinsight.com/forum/index.php?threads/new-tool-superbias.7022/, and "Superbias: Some
Clarification", 10 July 2014,
https://pixinsight.com/forum/index.php?threads/superbias-some-clarification.7042/.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15155, 15162, 15164 -->

[trim-example]: https://search.r-project.org/CRAN/refmans/WRS2/help/yuend.html
[henne-super]: https://www.skypixels.at/downloads/PixInsight/Tagung_IX/THenne/Bildkalibrierung.pdf#page=8
[trim-mean]: https://docs.scipy.org/doc/scipy/reference/generated/scipy.stats.trim_mean.html

## See also
