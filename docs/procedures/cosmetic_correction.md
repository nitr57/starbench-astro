<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Cosmetic Correction

`cosmetic_correction` · Menu: Preprocessing · Command: `starbench-cli cosmetic-correction` · GPU: CPU only

Some pixels of a sensor are always too bright or too dark, some columns are defective, and cosmic rays
light single pixels of a frame. Cosmetic Correction finds such pixels and replaces each by the median of
its neighbours. Stars are told from defects by their sharpness and stay.

## When to use it

- After [Calibration](calibration.md) and before [Debayer](debayer.md), because Debayer spreads a hot
  pixel over its neighbours. A dark subtracts most hot pixels, but not those whose dark current changes.
- Calibration can do the same within its run, and [Preprocessing](preprocess.md) does it on its own.
- Not before Calibration: the frames would still hold every hot pixel the dark subtracts.
- Not after [Star Alignment](star_alignment.md). A defect is then no longer one pixel, and it no longer
  sits at the same place in every frame.

Where the defects come from:

- **Find defects in each frame** needs nothing but the frames. It finds cosmic rays and clear hot and cold
  pixels.
- **Find defects that recur in the frames** also finds hot pixels too faint for a single frame. It needs
  at least 8 frames, best dithered ones.
- **Master dark** gives the hot and cold pixels and defective columns of the sensor.
- **Defect map** is such a result saved as an image, made once with `starbench-cli defect-map`.
- **Defect list** is a text file with defects you name yourself. They are always replaced, also in a star.

They can be used together. **Remove line pattern** also takes off the banding of rows and columns.

## In the program

Process › Preprocessing › Cosmetic Correction opens a window for a list of frames. Add Files..., Add
Folder..., Browse..., Add Open Images... or dropping files fill it. Beside the list stand the fields Suffix,
Master dark, Defect map and Defect list, and the options in the sections Detection, Master Dark, Line
Pattern and Output. Results go into the output folder, into new images, or both.

- **Correct** corrects the frames of the list. Each row then shows its status and what was found.
- **Apply to Active Image** corrects the active image and opens the result as a new, unsaved image. The
  active image stays as it is. Defects that recur are not looked for, since there is one frame only.

The line above the buttons says what keeps the run from starting. The window keeps its options for the next
time. Keep as Icon stores them on the workspace.

In the window [Calibration](calibration.md) the section Cosmetic Correction has the same options, except the
Hot level of the master dark and the line pattern, and in addition the switch From the master dark.

## Frames and files

**Frames.** The master dark and the defect map must have the size of the first frame, and one channel or as many
as it, otherwise the run is refused. With a dark, a map, a list, or `series` and at least 8 frames, the other
frames must have the size and the channels of the first too, and with `series` its Bayer pattern. A frame that
does not fit fails, and the others go on unless `stop_on_error` is set.

**Order of the rows.** A dark or map that is a FITS file without `ROWORDER` does not say which way up it lies.
Its hot pixels are then looked up in the frames, up to 20 of them, and it is turned if they lie there only that
way, by the rule of [Calibration](calibration.md#mathematics). A warning and the HISTORY name a file that is read
from the bottom up. If the hot pixels do not show, as under a very bright sky, the file is read in the order in
which the first frame is stored, and for an open image from the top. A warning then says that this may be the wrong
way up, and also if only pixels repaired before show the order. Use a dark that records the order, or find the defects in the frames themselves.

**Defect list.** One defect a line, counted from 0 at the top left pixel. Text after `#` is ignored:

```
pixel 120 45
column 812
column 812 0 1500
row 77 100 200   # from column 100 to 200
```

A list that names a pixel outside the frames is refused before any frame is read.

**Results.** Each is named after its frame with the suffix `_cc`: `input.xisf` gives `input_cc.xisf`. The run
is refused before any frame is read if there is nothing to correct with, if a result would replace a
frame, or if two frames would give the same file. A cancelled run leaves no partial file.

**Header.** The result keeps the header of the frame, with these changes:

- HISTORY gives the number of samples replaced, how many of them the sources marked and how many were found
  in the frame, the kind of neighbours, the files of the sources, the limits, the width of the sharpest stars
  kept, and what the series and the line pattern gave.
- DEFHOT and DEFCOLD count the hot and cold pixels, and DEFNAN those without a valid neighbour, which became
  NaN. They take the place of the counts of an earlier correction.
- After Remove line pattern the noise keywords NOISEnn, if the frame has them, are measured again.
- BAYERPAT is written anew if the file of a raw colour frame gives the pattern in another way, for example
  with its rows stored from the bottom up; see
  [the colour pattern of a raw frame](../formats/image-files.md#the-colour-pattern-of-a-raw-frame).

## Parameters

<!-- BEGIN GENERATED PARAMETERS cosmetic_correction -->

`starbench-cli preprocess --set cosmetic_correction.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Find defects in each frame | `detect` | Detection | `true` or `false` | `true` | | Finds pixels in each frame that are far above or below their neighbours and sharper than a star, such as hot pixels and cosmic-ray hits. |
| Find defects that recur in the frames | `series` | Detection | `true` or `false` | `true` | | Averages the frames, each against its own noise, and finds the pixels that stand above or below their neighbours at the same place in nine frames of ten: hot pixels too faint to be told from a star in one frame. They are replaced in every frame. Reads the frames once more; needs at least 8 frames, with fewer it finds nothing and says so. |
| Hot limit | `hot_sigma` | Detection | real number from 2 to 50 σ | `5` σ | | Pixels more than this many noise units above the median of their neighbours, and too sharp for a star, are hot. |
| Cold limit | `cold_sigma` | Detection | real number from 2 to 50 σ | `5` σ | | Pixels more than this many noise units below the median of their neighbours, and below the darker quarter of the pixels around, are cold. |
| Sharpest stars | `star_fwhm` | Detection | 0, or a real number from 0.5 to 5 px | `0` px | | The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a defect. Automatic (0) measures the stars of each frame and takes 0.8 × their median FWHM, at most 2 px; 1 px with fewer than 10 stars; for raw colour frames 2 px where defects are found with Look at the other colours, else 1 px. A value set by hand from 0.5 px on gets a warning where it lies above the stars' width, since their cores are then taken for defects. |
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
| Object limit | `line_protection` | Line Pattern | real number from 1.5 to 10 σ | `3` σ | `line_pattern` is `true` | Areas brighter than the smoothed background by more than this many noise units, or darker by more than twice as many, are left out of the measurement of their lines. |
| Background scale | `line_scale` | Line Pattern | real number from 16 to 1024 px | `64` px | `line_pattern` is `true` | The size of the cells of the background surface, in pixels; a pattern that changes over fewer lines than about half of this is removed. |
| Each colour on its own | `line_per_colour` | Line Pattern | `true` or `false` | `true` | `line_pattern` is `true` | Raw colour frames whose header names the Bayer pattern are measured colour by colour. |
| File format | `file_format` | Output | one of `input`, `fits`, `xisf` | `input` | | The format of the results; the name of each is the frame's with the suffix and the format's extension.<br>`input` (As the frame): FITS or XISF as the frame is; frames of other formats give FITS.<br>`fits` (FITS): always FITS.<br>`xisf` (XISF): always XISF. |
| Samples | `sample_format` | Output | one of `float32`, `uint16`, `uint32` | `float32` | | How the results store their samples. Floating point keeps values below 0 and above 1; the integer formats limit them to 0 to 1, NaN becoming 0.<br>`float32` (32-bit float): keeps every value; for further processing.<br>`uint16` (16-bit integer): half the size; values below 0 are cut.<br>`uint32` (32-bit unsigned integer): values below 0 are cut. |
| Replace results | `overwrite` | Output | `true` or `false` | `false` | | Replaces results that exist in the output folder. Off, a frame whose result exists fails. A frame itself is never replaced. |
| Stop at a failure | `stop_on_error` | Output | `true` or `false` | `false` | | Stops at the first frame that fails; the frames after it are not started. Off, the other frames are done. |

<!-- END GENERATED PARAMETERS cosmetic_correction -->

The ways to run it differ in these points:

| | Window and table | `starbench-cli cosmetic-correction` | Preprocessing |
|---|---|---|---|
| `detect`, `series` | on | on; `--no-detect`, `--no-series` | off in the preset Quick, on in Balanced and Thorough |
| Master dark | a field | `--dark` | the dark of each group of lights |
| Defect map and list | fields | `--defect-map`, `--defect-list` | not offered |
| `dark_hot_share`, `dark_cold_share` | percent | shares of 1 | percent |
| Options of the output | as set | options of their own | those of the run |

Preprocessing corrects the defects within the calibration, and the line pattern in a step of its own after it.

## Method

1. Dark, map and list are made into one map (`cosmetic_defects`, `make_defect_map`).
2. With `series`, all frames are read once and averaged, and the average is judged (`SeriesDefectFinder`).
   What it finds joins the map.
3. In each frame, hot pixels of the map that lie in a star are taken out of it.
4. With `detect`, each remaining pixel is judged (`correct_defects`).
5. All defects are replaced at once.
6. With `line_pattern`, the [line pattern](../processes/line_pattern_removal.md#mathematics) is subtracted. It
   comes after the replacement, so that a hot column does not count as an offset.

Code: `engine/src/frames/cosmetic_correction.cpp`, functions `cosmetic_defects` and
`cosmetic_correct_frames`; `engine/src/frames/defects.cpp`, functions `make_defect_map` and `correct_defects`,
type `SeriesDefectFinder`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $v$ | A sample |
| $N$ | Its eight neighbours, as far as they are valid: finite and not a known defect |
| $d$ | The difference of $v$ from the median of $N$ |
| $\sigma$ | The noise of $d$ at this place |
| $b$, $b_{1/4}$ | The background: median and lower quartile of the ring of 24 pixels at distance 3 |
| $t$ | The third brightest of $N$ |
| $m$ | The mean of the four direct neighbours |
| $w$ | The width of the sharpest stars to keep, `star_fwhm`, as FWHM in pixels |
| $\rho(w)$, $q(w)$, $a(w)$ | Shares of light that such a star gives its neighbours |
| $H$, $C$ | The limits `hot_sigma` and `cold_sigma` |

### Neighbours, difference and noise

`neighbours` chooses $N$: the eight adjacent pixels, or in raw colour frames the eight pixels of the same
colour two pixels away. In the second case each of the four places of the Bayer cell is worked on as an
image of its own, and all distances below count its pixels. `automatic` takes a frame for a raw colour frame
if BAYERPAT names the colours of a cell of 2 × 2 pixels, such as RGGB. Other values do not count, such as
NONE for a monochrome camera, or the 36 letters of a cell of 6 × 6.

$$
d = v - \mathrm{med}(N), \qquad \sigma = 1.4826 \cdot \mathrm{MAD}(d)
$$

Code: `engine/src/frames/defects.cpp`, functions `neighbour_differences` and `tile_spreads`.
Source: [S1] and [S2] for defects against their neighbours, [S3] for $\sigma$; measuring both locally is
Starbench's choice: a limit over the whole frame would mark gradients, amplifier glow and stars.

$\sigma$ is measured in tiles of 64 × 64 pixels and interpolated between their centres. A tile with fewer
than 32 values takes the noise of the whole image, and where the MAD is 0 the standard deviation counts. A
pixel with fewer than three valid neighbours is not judged.

### The master dark

**Columns** come first. The profile $P(x)$ is the median over the column $x$ after the median of each row is
taken off. It is compared with the level $B(x)$ of its neighbours, the median of the three columns on either
side. At an edge or beside a defective column $B(x)$ comes from the
[median of all slopes](../methods/robust-line-fit.md#median-of-all-slopes), whose variance is $V$ in units of
the variance of the noise of a column:

$$
e(x) = \frac{P(x) - B(x)}{\max \left( 1, \sqrt{(1 + V) / 1.2145} \right)}, \qquad
\frac{\lvert e(x) - \mathrm{med}(e) \rvert}{1.4826 \cdot \mathrm{MAD}(e)} > K
$$

Code: `engine/src/frames/defects.cpp`, functions `make_defect_map` and `column_baseline`.
Starbench's choice: a level from a line is less certain than the median of six columns, whose variance is
0.2145, so the difference is scaled down there and noise does not pass more often than elsewhere.

$K$ is `dark_column_sigma`. A column beyond it is defective in its whole height. The columns found
no longer count as neighbours, and the test of all columns is repeated, at most four times in all.
With 0 no column is defective.

**Pixels.** From $d$ the median of each row and then of each column is taken off, because patterns of whole
lines are no defects. A pixel is hot if $d / \sigma$ lies above `dark_hot_sigma` and cold if it lies below minus
`dark_cold_sigma`; 0 switches a test off. `dark_hot_share` and `dark_cold_share` make that share of all
pixels hot or cold in any case, the most extreme first; pixels the limits have found count towards it.
`dark_hot_level` adds every sample above it.

The limits are high because a master has little noise: 20 units in a master of 30 darks are about 3.7 units
of one dark, and what differs less the dark subtracts well enough. Lower limits replace more pixels.

### Hot and cold pixels in a frame

A star has passed through the optics and is spread over several pixels; a defect is not. A pixel is hot if it
stands out and its neighbours are darker than the sharpest star would make them:

$$
d > H \sigma, \qquad t - b < 0.8 \thinspace \rho(w) \thinspace (v - b) - 2 \sigma
$$

Code: `engine/src/frames/defects.cpp`, functions `correct_defects_judging` and `sharp_star_ratio`.
Source: [S4] and [S5] for telling defects from stars by sharpness; the test itself is Starbench's choice: the
factor 0.8 and the margin keep the noise of a star from making it look sharper than it is.

$\rho(w)$ is the smallest ratio of the third brightest neighbour to the pixel in a Gaussian star of the FWHM
$w$, for any position of its centre. A Gaussian is the safe bound, because it gathers more light in the centre
than the profiles of [S6]. Two bright neighbours are allowed, so clusters of up to three pixels are found.

A pixel is cold if it lies below its neighbours and also below its surroundings, unlike the flank of a star:

$$
d < -C \sigma, \qquad v < b_{1/4}
$$

Code: `engine/src/frames/defects.cpp`, function `correct_defects_judging`.
Starbench's choice: the flank of a star, the gap between two stars and the noise of a saturated core lie below
their neighbours but not below the darker quarter of the ring.

#### Weak hot pixels

With adjacent neighbours a pixel with $d > H \sigma$ is also hot if it is too sharp by a finer test. The mean
of the four direct neighbours has less noise than one of them, so it still tells a star from a defect a few
noise units high:

$$
m - b < r (v - b) - 2 s, \qquad r = 0.8 \thinspace q(w)
$$

$$
s^2 = \sigma_1^2 \left( \tfrac{1}{4} + r^2 + 0.062 (1 - r)^2 \right)
+ \frac{\sigma_1}{2} \max(v - b, 0) \left( \frac{q(w)}{4} + r^2 \right), \qquad
\sigma_1 = \frac{\sigma}{\sqrt{1.168}}
$$

Code: `engine/src/frames/defects.cpp`, functions `correct_defects_judging` and `direct_star_ratio`.
Starbench's choice: the first part of $s^2$ is the noise of the sky in $m$, $v$ and $b$, the second the shot
noise of the star, taken for a sky noise of 2 electrons because the gain is not known.

$q(w)$ is the smallest ratio of $m$ to the pixel in such a star, 0.157 for $w = 1$
(`tests/defect_test.cpp`), and $\sigma_1$ the noise of one pixel. The
test is left out if one of the four is missing, invalid or more than $3 \sigma$ below $b$.

#### Raw colour frames

Two pixels away a sharp star has little light left and looks like a defect. With `cfa_star_test` the pixels of
the other colours decide: light through the optics falls on them too, a hot pixel lights none. A hot
candidate stays if on both axes at least one of the two adjacent pixels, with its own $v'$, $b'$ and $\sigma'$,
is lit:

$$
v' - b' > \max \left( 3 \sigma', \thinspace 0.4 \thinspace a(w) (v - b) - 2 \sigma' \right)
$$

Code: `engine/src/frames/defects.cpp`, functions `correct_defects_judging` and `adjacent_star_ratio`.
Source: [S7] for the test on each axis; the measures are Starbench's choice: 0.4 is 0.8 times one half, since
the colours of a star differ.

$a(w)$ is the smallest ratio of the brighter adjacent pixel of an axis to the pixel. A column lights only one
axis and is still found. Without the test, $\rho$ is taken at $w/2$, because one colour has half the
resolution, and fewer hot pixels are found.

### The sharpest stars

`star_fwhm` decides between lost hot pixels and damaged stars. Too small, it lets sharp defects pass; too
large, it takes the cores of sharp stars for defects. Automatic measures each frame:

$$
w = \min \left( 2, \max \left( 0.5, 0.8 \cdot \mathrm{med}(\mathrm{FWHM}) \right) \right)
$$

Code: `engine/src/frames/defects.cpp`, function `choose_star_width`.
Starbench's choice: the cores of stars begin to be cut at about the measured width, so 0.8 leaves a margin for
stars sharper than the median.

The [FWHM](../methods/star-detection.md) is that of the shorter axis, of stars with a signal-to-noise ratio of
10 or more that are not saturated, crowded or at an edge. They are measured in a centred square of 1024 pixels,
and in the whole frame if it holds fewer than 10. With fewer than 10 stars there too, $w$ is 1. Raw colour frames
are not measured: there $w$ is 2 with `detect` and `cfa_star_test`, else 1. A value of your own above the
measured width gives a warning.

### Hot pixels of the map in stars

If a star falls on a hot pixel of the dark or the map, the median would cut its peak. The pixel keeps its
value if it lies in a star and is not too sharp for one:

$$
t - b > 5 \sigma, \qquad t - b \ge 0.8 \thinspace \rho(w) \thinspace (v - b) - 2 \sigma
$$

Code: `engine/src/frames/defects.cpp`, function `correct_defects_judging`.
Starbench's choice: the dark has taken out what it could, and the median of the neighbours would cut the star.

In raw colour frames $\rho(w/2)$ stands here. Cold pixels of the map are always replaced.

### Defects that recur

A faint hot pixel hides in the noise of one frame, but it sits at the same place in all. With $l_i$
the median (from about a million evenly spaced samples if there are more) and $\sigma_i$ the noise
of a channel of frame $i$, the average over the $n$ frames with a value at the pixel is given below.
In raw colour frames $l_i$ is the median of each place of the Bayer cell, and $\sigma_i$ one value.

$$
A = \frac{1}{n} \sum_i \frac{v_i - l_i}{\sigma_i}
$$

Code: `engine/src/frames/defects.cpp`, functions `add` and `finish_judging`.
Starbench's choice: in units of their own level and noise the frames may differ in sky, pedestal and exposure.

Each term is limited to about 1024 noise units either way. A frame without measurable noise in the
channel does not count.

$A$ is judged by the tests of a frame, but for the points below, with $H$ and $C$ in its own, lower noise. A
pixel found counts only if it lies on the same side of its neighbours in at least nine tenths of the $n$
frames:

$$
\left\lceil 0.9 \thinspace n \right\rceil
$$

Code: `engine/src/frames/defects.cpp`, function `series_frames_agreeing`.
Starbench's choice: a defect does so in every frame, a cosmic ray, a trail or a dithered star only in a few.

A pixel is judged if at least 8 frames, and at least half of them, have a value there. The average differs
from a frame in these points:

- The finer test for weak hot pixels is left out.
- A cold pixel lies more than $C \sigma$ below $b_{1/4}$. Defective columns of $A$ are left out.
- In raw colour frames, hot pixels above $H$ noise units of a single frame are left to `detect`, and for a
  lit neighbour of another colour $2 \sigma'$ is enough. With too few stars to measure, the test of the other
  colours is not used, and most hot pixels stay.
- $w$ is measured on $A$, in raw colour frames on the mean of each 2 × 2 cell.

A star that stays on the same pixels in nine frames of ten looks like a defect to this vote, and only its shape
protects it. Dither the frames.

### The replacement

Every defect gets the median of its valid neighbours, taken from the frame before any pixel is replaced:

$$
v_{\text{new}} = \mathrm{med}(N)
$$

Code: `engine/src/frames/defects.cpp`, function `correct_defects_judging`.
Source: [S1] and [S2].

### How much is found

Limits of tests on made-up frames:

| Test | Result |
|---|---|
| Lone hot pixels of 4 to 10 noise units in one frame, stars of FWHM 1.2, 1.5, 2 and 3 (`tests/defect_test.cpp`) | at least 15, 30, 45 and 55 % found; no star loses more than 10 % of its peak |
| Hot pixels of 3 noise units in 35 dithered frames (`tests/series_defects_test.cpp`) | at least 75 % found by the series, at most 10 % by a single frame |
| Dithered and undithered series of 20 frames (`tests/series_defects_test.cpp`) | no false mark in a star |
| Automatic width, stars of FWHM 1.2 to 3 (`tests/cosmetic_star_width_test.cpp`) | the stars lose at most 0.1 % of their light |

## Edge cases, NaN and colour

- **NaN and infinite samples** are no neighbours. They are not judged and stay as they are, unless a source marks
  them.
- **A defect without a valid neighbour**, as inside a large cluster, becomes NaN and is counted, so that a stack
  leaves it out.
- **More than 1 % of the pixels** marked by a dark or found in a frame gives a warning: a limit is too low, or
  the file is no dark.
- **Fewer than 8 frames:** `series` finds nothing, and the report says so, except for a single
  frame. The average would be less than about 2.8 times less noisy than one frame, and with 6 frames
  the vote could no longer keep a cosmic-ray hit and a chance agreement of the noise apart from a
  defect (`engine/include/starbench/defects.h`).
- **Colour images** are corrected channel by channel. A source with one channel serves all.
- **Values outside 0 to 1** are kept in floating-point files.

## GPU

Cosmetic Correction has no GPU path. The result is the same bit for bit for every number of threads and every
memory budget (`tests/cosmetic_correction_test.cpp`).

## From the command line and Python

- `starbench-cli cosmetic-correction corrected input.xisf --dark dark.xisf` writes `input_cc.xisf` into the folder
  `corrected`; see [Command line](../cli.md). The exit code is 3 if some frames failed.
- `starbench-cli defect-map dark.xisf map.xisf` saves the defects of a dark: 1 for hot, 0.5 for cold, 0 elsewhere.
- `starbench.cosmetic_correct_frames(["input.xisf"], "corrected", master_dark="dark.xisf")` does the same as the
  first; see [Python](../python.md). `starbench.cosmetic_correct_image(image)` corrects one image in memory, and
  `starbench.make_defect_map(dark)` makes a map.

The MCP server has the tool `cosmetic_correct_frames`; see [Assistants](../user/assistants.md).

## Sources

- [S1] S. B. Howell, "Handbook of CCD Astronomy", 2nd edition, Cambridge University Press 2006, chapter 4.
  Used for: defects mapped from calibration frames and replaced by their neighbours.
- [S2] R. Berry and J. Burnell, "The Handbook of Astronomical Image Processing", 2nd edition,
  Willmann-Bell 2005. Used for: the same.
- [S3] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283. Used for: the spread from the MAD.
- [S4] J. E. Rhoads, "Cosmic-Ray Rejection by Linear Filtering of Single Images", PASP 112 (2000), 703-710.
  Used for: comparing a feature with the width of a star.
- [S5] P. G. van Dokkum, "Cosmic-Ray Rejection by Laplacian Edge Detection", PASP 113 (2001), 1420-1427.
  Used for: comparing the sharpness of a feature with its surroundings.
- [S6] A. F. J. Moffat, "A theoretical investigation of focal stellar images in the photographic
  emulsion and application to photographic photometry", Astronomy and Astrophysics 3
  (1969), 455-461. Used for: the profile the Gaussian is compared with.
- [S7] Seti Astro Suite Pro, https://github.com/setiastro/setiastrosuitepro, GPL-3.0. Used for: the test of the
  other colours. Judging a candidate by its neighbours of the other colours, on each axis apart,
  follows the idea of the cosmetic correction of Seti Astro Suite Pro (GPL-3.0); the measures,
  limits and margins are Starbench's.
- Siril, https://siril.org, GPL-3.0-or-later, its documentation of cosmetic correction. Used for: joining several
  sources of defects.

## See also

- [Calibration](calibration.md), the step before, and [Debayer](debayer.md), the step after
- [Line Pattern Removal](../processes/line_pattern_removal.md), the same for an open image
- [Preprocessing](preprocess.md), which runs all steps
