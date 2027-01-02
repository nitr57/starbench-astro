<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Masters

`masters` · Menu: File › Preprocessing · Command: `starbench-cli combine` · GPU: bit-equal for the rejection and the mean

Masters combines many bias, dark or flat frames into one image of the same kind. The noise falls with
the number of frames, and what only one frame has, such as a cosmic-ray hit, is left out. A master
bias can also be turned into a superbias, which keeps the pattern of the sensor without the noise.

## When to use it

- You have raw bias, dark or flat frames and need the masters [Calibration](calibration.md) works with.
- [Preprocessing](preprocess.md) makes the masters of its raw frames on its own; there this page
  explains the settings.
- Not for lights. [Integration](integration.md) combines them, with weights and more methods of
  rejection.

What to choose for each kind of frame:

| Frames | Normalisation | Subtract |
|---|---|---|
| Bias | `none` | nothing |
| Dark, flat-dark | `none` | nothing. The master then contains the bias. Calibration recognises that, or takes it for granted on the command line and in Python |
| Flat | `multiplicative`, because their light changes from frame to frame | the master bias or a dark of the flats' exposure; or nothing, if Calibration gets a master flat-dark |

A flat has to lose its bias here or through the flat-dark: Calibration does not subtract the master bias from it.

`additive` and `additive_with_scaling` are for other frames whose level, or level and spread, differ.

Which rejection to take stands under [Pixel rejection](../methods/pixel-rejection.md#which-one-to-take);
`automatic` chooses by the number of frames.

**Superbias or master bias?** A master of few frames still carries noise into every frame it
calibrates; there a superbias helps most. It holds only what repeats along whole columns or rows, and
what changes slowly over the sensor. A pattern of single pixels is lost in it.

## In the program

- **File › Preprocessing...** has the page Masters, before Calibration. Its table lists the groups of
  bias, dark and flat frames with the number of frames, what is subtracted and the number of own
  settings; a double-click on Subtracted chooses another master for a group of flats. The settings
  apply to all masters, to one kind of frame or to one group, and masters can be switched off for a
  group.
- **Make...** beside a master field of the window [Calibration](calibration.md) opens Make Master for
  this kind of frame. It has the list of frames, Rejection, Normalisation, Subtract, Overscan and the
  Master file. The frames can also be open images (Add Open Images...), and the master can become a file, a
  new image or both. Calibration takes it when it is made.

Make Master shows more for some kinds:

- **Flats:** Scale Bayer sites separately and Large-scale rejection. The second can be switched on only
  with the normalisation Multiplicative and a rejection.
- **Bias:** Superbias with None, Columns, Rows, or Columns and rows, and Layers. The superbias is
  written beside the master, and Calibration takes it in place of the master. If the model fails or is
  cancelled, the master is taken.
- **Flats and darks:** Subtract offers the master bias that stands in Calibration. For flats it is
  chosen already.

The dialogue has no fields for the limits of the rejection and for the trimming of the superbias; it
uses their defaults. It asks before it replaces a file.

Preprocessing makes no superbias. You can give it a superbias as the master bias.

## Frames and files

**Frames.** All frames must have the same size and number of channels, otherwise the run ends with a
message that names the frame. A file listed twice and a frame whose exposure, temperature, gain, offset
or binning differs from the first give a warning.

**Master to subtract.** If it is a FITS file that does not say in which order its rows are stored
(`ROWORDER`), its hot pixels are looked up in the frames, and it is turned if they
lie there only that way. A bias has none to tell; it is then read in the order in which the first frame is
stored. A warning and the HISTORY name a master that is read from the bottom up. The rule is that of
[Calibration](calibration.md#mathematics).

**Results.** The master is a file with 32-bit floating-point samples, FITS or XISF.

| Way | Name |
|---|---|
| Preprocessing | in the folder `masters` of the output folder |
| Make Master | yours; the suggestion is `master_` and the kind, then what the header of the first frame gives: the exposure for darks and flat-darks; the filter, exposure and night for flats |
| Superbias of Make Master | the name of the master with `_superbias` |
| Command line | the name you give |

A superbias is never written over its master.

**Header.** The master has the keywords and the colour profile of the first frame. NCOMBINE gives the
number of frames, and HISTORY the rejection with its limits, the normalisation and the master that was
subtracted. An astrometric solution follows the rule for
[images made from images](../methods/world-coordinates.md#images-made-from-images). With an overscan
correction the fields SBOVCNT, SBOV00, SBOV01 and so on record it, and PEDESTAL is removed. BAYERPAT names the
colours of the master's pixels, also if the files of the frames store their rows from the bottom up; see
[the colour pattern of a raw frame](../formats/image-files.md#the-colour-pattern-of-a-raw-frame).

A superbias has the keywords of its master without the noise keywords, and also `BIASMODL` with the
value `superbias`, `BIASSRC` with the name of the master, and HISTORY. In Python `BIASSRC` is there
only if you give `bias_name`.

## Parameters

<!-- BEGIN GENERATED PARAMETERS masters -->

`starbench-cli preprocess --set masters.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Rejection | `rejection` | | one of `automatic`, `none`, `min_max`, `percentile_clipping`, `sigma_clipping`, `robust_sigma_clipping`, `winsorised_sigma_clipping` | `automatic` | How samples that stand apart from the others of their pixel, such as hot pixels and satellite trails, are left out before the mean.<br>`automatic` (Automatic): by the number of frames: none for 1 or 2, for 3 to 5 percentile clipping for flats and min/max for bias and dark frames, robust sigma clipping for 6 to 9, robust winsorised sigma clipping from 10.<br>`none` (None): every sample counts.<br>`min_max` (Min/max): leaves out the lowest and the highest samples of each pixel.<br>`percentile_clipping` (Percentile clipping): leaves out samples further from the median than a share of it; suits few frames far above zero, such as flats.<br>`sigma_clipping` (Sigma clipping): leaves out samples beyond the limits around the median, in standard deviations, while some are left out; finds outliers from about 20 frames.<br>`robust_sigma_clipping` (Robust sigma clipping): sigma clipping with the median absolute deviation as the spread: finds outliers among few frames, but leaves out more good samples.<br>`winsorised_sigma_clipping` (Robust winsorised sigma clipping): as robust sigma clipping, with a centre and spread that outliers move less; best from about 10 frames. It is Integration's method of that name, not its winsorised sigma clipping. |
| Scale Bayer sites separately | `cfa_sites` | Flats | `true` or `false` | `true` | Scale each of the four positions in a Bayer flat to the median of that position in the first flat. Keeps changes in the colour of the illumination out of the rejection. |
| Large-scale rejection | `large_scale_flats` | Flats | `true` or `false` | `false` | In flats, extend groups of rejected bright or dark pixels to cover their edges. Uses a second pass on the CPU. |
| Low limit | `sigma_low` | Fine tuning | real number from 0.5 to 10 σ | `4` σ | Sigma clipping: samples further below the centre than this many standard deviations are left out; the robust methods take robust ones. |
| High limit | `sigma_high` | Fine tuning | real number from 0.5 to 10 σ | `3` σ | Sigma clipping: samples further above the centre than this many standard deviations are left out; the robust methods take robust ones. |
| Lowest left out | `min_max_low` | Fine tuning | whole number from 0 to 20 | `1` | Min/max: how many of the lowest samples of each pixel are left out. |
| Highest left out | `min_max_high` | Fine tuning | whole number from 0 to 20 | `1` | Min/max: how many of the highest samples of each pixel are left out. |
| Low share | `percentile_low` | Fine tuning | real number from 0 to 1 | `0.2` | Percentile clipping: samples further below the median than this share of it are left out. |
| High share | `percentile_high` | Fine tuning | real number from 0 to 1 | `0.1` | Percentile clipping: samples further above the median than this share of it are left out. |

<!-- END GENERATED PARAMETERS masters -->

The normalisation is not in the table. Preprocessing always takes `multiplicative` for flats and `none`
for bias and dark frames. The shares `percentile_low` and `percentile_high` are shares of 1, not percent.
`large_scale_flats` is on in the preset Thorough and off in Quick and Balanced.

The command `combine` has the same settings as options of its own, with hyphens. They differ from the
table here:

| Table | `starbench-cli combine` |
|---|---|
| `cfa_sites` | on; `--no-cfa-sites` switches it off |
| `large_scale_flats` | `--large-scale-flats` |
| not in the table | `--normalisation` (`none` without it), `--subtract`, `--overscan` |

The superbias has settings of its own. Make Master offers the first three:

| Setting | Values | Default | Meaning |
|---|---|---|---|
| `columns`, `rows` | on or off, at least one on | columns on, rows off | The lines whose pattern is modelled |
| `layers` | 1 to 10 | 7 | How many layers of small structure are taken off to find the large scale. Fewer suit small sensors, where they keep a glow out of the means, and masters of many frames |
| `transform` | `median`, `starlet` | `median` | How the large scale is found; `median` is robust to hot pixels and defective columns |
| `exclude_large_scale` | on or off | on | Off, the large scale is not separated, and the model is the pattern of the lines alone |
| `trim` | 0 to 0.4 | 0.2 | The share of each line left out at each end before its mean |

## Method

1. With an overscan, every frame and the master to subtract are corrected and cropped
   (`combine_frames`); see [Calibration](calibration.md#overscan).
2. The master to subtract is taken off every sample.
3. Median and spread of each frame are measured (`measure_frames`), and from them the normalisation
   (`set_normalisation`).
4. For each pixel, samples that stand apart are left out, and the rest are averaged (`PixelCombiner`).
5. With `large_scale_flats`, a second pass enlarges the rejected areas and averages again
   (`combine_frames`).
6. The superbias is a step of its own, made from the finished master bias (`make_superbias`).

Code: `engine/src/frames/frame_combination.cpp`, functions `combine_frames`, `measure_frames` and
`set_normalisation`; `engine/src/frames/pixel_rejection.cpp`, type `PixelCombiner`;
`engine/src/frames/superbias.cpp`, function `make_superbias`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $i$ | The number of a frame; frame 0 is the first of the list |
| $v_i$, $v'_i$ | A sample of frame $i$ after the subtraction, and after the normalisation |
| $K$ | The set of the frames whose sample is kept at a pixel, with $\lvert K \rvert$ members |
| $m_{i,g}$ | The median of frame $i$ at the place $g$ of the Bayer cell |
| $P(x, y)$ | The master bias; $x$ is the column and $y$ the row |
| $L(x, y)$ | Its large-scale structure |
| $c(x)$, $r(y)$ | The pattern of the columns and of the rows |
| $S(x, y)$ | The superbias |
| $\tau$ | The share trimmed at each end, `trim` |

### The mean

Each pixel of the master is the mean of the samples that were kept:

$$
\frac{1}{\lvert K \rvert} \sum_{i \in K} v'_i
$$

Code: `engine/src/frames/pixel_rejection.cpp`, function `combine`.
Source: [S1], chapter 4.

What decides about $K$ stands in [Pixel rejection](../methods/pixel-rejection.md): `rejection` chooses the
method, `sigma_low` and `sigma_high` are its $L$ and $H$, `min_max_low` and `min_max_high` the numbers of
samples left out, `percentile_low` and `percentile_high` the shares. In Masters
`winsorised_sigma_clipping` is the method called
[robust winsorised sigma clipping](../methods/pixel-rejection.md#robust-winsorised-sigma-clipping) there.
`large_scale_flats` is its [large-scale rejection](../methods/pixel-rejection.md#large-scale-rejection)
with fixed settings.

Hot pixels stay in a master dark. They are in every frame, so none of their samples stands apart.

### The normalisation

The four normalisations and the measurement of median and spread stand in
[Normalisation model](../methods/normalisation-model.md#masters). With `multiplicative` and
`cfa_sites` on, each place $g$ of the 2 × 2 cell of a colour camera has a factor of its own:

$$
v'_i = v_i \frac{m_{0,g}}{m_{i,g}}
$$

Code: `engine/src/frames/frame_combination.cpp`, functions `measure_frames` and `set_normalisation`.
Source: [S1], chapter 4, for scaling flats to a common level; a factor for each place is Starbench's
choice: it keeps changes in the colour of the light out of the rejection.

### The superbias

A bias frame is a fixed pattern plus read noise. The pattern is an offset of each column, sometimes of
each row, and a structure that changes slowly over the sensor. The mean of many samples of a column shows
its offset almost without noise. The model is made for each channel by itself.

**The large scale.** $L$ is what remains of $P$ when `layers` layers of structures of 1, 2, 4, … pixels
are taken off. With `median` this is the
[median transform in the form for a superbias](../methods/multiscale-median.md#the-form-for-a-superbias),
with `starlet` the residual of the [starlet transform](../methods/starlet-transform.md). It is taken off
before the means, so that a gradient does not move the trimming.

**The lines.** The pattern of a column is the trimmed mean of what is left in it; that of a row is taken
from what the columns leave:

$$
c(x) = \underset{y}{\mathrm{tmean}} \left( P(x, y) - L(x, y) \right), \qquad
r(y) = \underset{x}{\mathrm{tmean}} \left( P(x, y) - L(x, y) - c(x) \right)
$$

Code: `engine/src/frames/superbias.cpp`, functions `make_superbias` and `line_means`.
Source: [S2] and [S3] for the means of the lines, [S4] for leaving the large scale out of them; both
orientations in one model, the columns first, is Starbench's choice: the code gives no reason.

The trimmed mean leaves hot pixels and other outliers out. Of the $n$ finite samples of a line in rising
order, $z_0$ to $z_{n-1}$, it leaves out $t$ at each end:

$$
\mathrm{tmean} = \frac{1}{n - 2t} \sum_{j=t}^{n-t-1} z_j, \qquad t = \lfloor \tau n \rfloor
$$

Code: `engine/src/frames/superbias.cpp`, function `trimmed_mean`.
Source: [S5] for rounding down to whole samples.

**The model.**

$$
S(x, y) = L(x, y) + c(x) + r(y)
$$

Code: `engine/src/frames/superbias.cpp`, function `make_superbias`.
Source: [S2] and [S3]; both orientations in one model are Starbench's choice: the code gives no reason.

A pattern that is switched off is 0. With `exclude_large_scale` off, $L$ is 0 everywhere.

The report gives the noise the model leaves out, 1.4826 times the
[median absolute deviation](../methods/robust-statistics.md#median-absolute-deviation) of $P - S$, and in
the same way the spread of $c$ and of $r$.

Code: `engine/src/frames/superbias.cpp`, functions `robust_spread` and `make_superbias`.

**What it gains.** Subtracting a master of $N$ frames raises the noise of a light by the factor
$\sqrt{1 + 1/N}$, if both have the same read noise and nothing else. The mean of a column of $h$ rows has
the noise of the master divided by $\sqrt{h}$, which is small enough to leave the light its own noise.
Starbench's derivation: the variances of independent noise add up, and that of a mean of $h$ samples
is $h$ times smaller.

### How close the masters come

These are limits of tests on made-up frames, not measurements of real ones:

- A superbias of a master of 16 frames, with 240 rows and 5 layers, differs from the true pattern by less
  than 0.15 times the noise of the master, with either transform. Four times the frames halve its error
  (`tests/superbias_test.cpp`).
- A light calibrated with a master of 4 frames has √1.25 times its own noise, with the superbias of that
  master its own noise, both within 5 % (`tests/superbias_test.cpp`).
- A master bias of 20 frames is within 1.25 times the noise of a plain mean, with cosmic-ray hits and a
  satellite trail rejected (`tests/frame_combination_test.cpp`).
- For 12 flats whose light changes by about half, the factors are right within 1 %, and the shape of the
  master differs from the true one by less than 0.65 % (`tests/frame_combination_test.cpp`).

## Edge cases, NaN and colour

- **NaN and infinite samples** do not count and are reported. A pixel without any finite sample is NaN
  in the master.
- **Rejection that finds nothing usable**, such as a spread of 0, is described under
  [Pixel rejection](../methods/pixel-rejection.md#edge-cases).
- **Median of 0 or less.** `multiplicative` cannot scale such a frame, and the run ends with a message.
  So does `additive_with_scaling` with a spread of 0.
- **Bayer patterns.** With `multiplicative` and `cfa_sites` on, flats whose patterns differ, or of
  which only some name one, are refused. Flats that all name none get one factor per channel. Switch
  `cfa_sites` off to use one factor for a mosaic.
- **Superbias of a master with NaN.** Samples without a value count nowhere, and the superbias has a value
  there as long as the column, the row and the large scale have one. A column or row in which the superbias
  has no value at all is NaN in every frame it is subtracted from as well. A warning gives the number of
  such columns and rows.
- **Channels** are combined, and modelled, each by itself. A satellite trail can go in one channel and
  stay in another.
- **Values outside 0 to 1** are kept.
- **Selection and mask** have no effect.

## GPU

The rejection and the mean can run on the GPU, with the same bits as on the CPU
(`tests/frame_combination_gpu_test.cpp`); [GPU exactness](../methods/gpu-exactness.md) explains how, and
[Pixel rejection](../methods/pixel-rejection.md#accuracy) lists when the CPU takes over. The CPU computes
a share of the rows at the same time. Reading and the statistics always run on the CPU,
and so do a run with `large_scale_flats` and the superbias.

Make Master uses the device chosen in the menu Device. The command `combine` runs on the CPU unless you
give `--device gpu`; Python has the argument `device`.

The result does not depend on the number of threads or on the memory budget.

## From the command line and Python

- `starbench-cli combine master_flat.xisf flat_1.xisf flat_2.xisf flat_3.xisf --normalisation multiplicative --subtract master_bias.xisf`
  makes a master flat. `--list` takes the names of the frames from a text file; see
  [Command line](../cli.md).
- `starbench-cli superbias master_bias.xisf superbias.xisf --rows` models columns and rows of a master
  bias. `--keep-large-scale-in-means` stands for `exclude_large_scale` off.
- `image, report = starbench.combine_frames(["flat_1.xisf", "flat_2.xisf", "flat_3.xisf"], normalisation="multiplicative", subtract="master_bias.xisf")`
  gives the master as an image; see [Python](../python.md). `starbench.save_image` writes it.
- `superbias, report = starbench.make_superbias(image, rows=True)` models an image in memory.

The [MCP server](../user/assistants.md) has the tools `combine_frames` and `make_superbias`.

## Sources

- [S1] S. B. Howell, "Handbook of CCD Astronomy", 2nd edition, Cambridge University Press 2006,
  chapter 4. Used for: masters as the mean of frames, and flats scaled to a common level.
- [S2] J. Conejero (Pleiades Astrophoto), "New Tool: Superbias", PixInsight Forum, 5 July 2014,
  https://pixinsight.com/forum/index.php?threads/new-tool-superbias.7022/. Used for: the method of the
  superbias.
- [S3] J. Conejero (Pleiades Astrophoto), "Superbias: Some Clarification", PixInsight Forum, 10 July
  2014, https://pixinsight.com/forum/index.php?threads/superbias-some-clarification.7042/. Used for: the
  method of the superbias.
- [S4] T. Henne, "Bildkalibrierung und Datenreduktion" (2019), slide 8. Used for: seven median layers.
  [Henne, slide 8][henne-super] shows seven median layers with large structures excluded,
  applied along rows. Starbench defaults to columns.
- [S5] The fraction trimmed at each end is
  rounded down to a whole sample, as in [SciPy's trimmed mean][trim-mean].
  Used for: the trimmed mean.

The sources of the rejection, the normalisation and the two transforms stand on their method pages. The
idea of the median transform is that of J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and
Data Analysis: The Multiscale Approach", Cambridge University Press 1998, and of J.-L. Starck and
F. Murtagh, "Astronomical Image and Data Analysis", 2nd edition, Springer 2006.

[henne-super]: https://www.skypixels.at/downloads/PixInsight/Tagung_IX/THenne/Bildkalibrierung.pdf#page=8
[trim-mean]: https://docs.scipy.org/doc/scipy/reference/generated/scipy.stats.trim_mean.html

## See also

- [Calibration](calibration.md), which uses the masters
- [Pixel rejection](../methods/pixel-rejection.md) and
  [Normalisation model](../methods/normalisation-model.md)
- [Preprocessing](preprocess.md), which runs all steps
