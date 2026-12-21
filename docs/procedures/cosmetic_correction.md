<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Cosmetic Correction

This page holds text moved from the former documentation and is not rewritten yet.

`cosmetic_correction` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 947-968 segment 1 -->

Cosmetic Correction and Debayer, in Process › Preprocessing between Calibration and Star
Alignment, work on lists of frame files in windows like Calibration's and write each result into
an output folder. Cosmetic Correction replaces hot, cold and dead pixels and defective columns by
the median of their neighbours of the same colour: from a master dark, a defect map, a list of
defects (a text file of lines such as `pixel 120 45` or `column 812`) and what it finds in each
frame, keeping stars by looking at the pixels of the other colours around them. Its section Line
Pattern also removes the banding of each frame: an offset of each row and column, measured
against the sky beside it so that stars, bright objects and the gradient stay, and lines that sit
higher or lower from some point on.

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

<!-- MOVED FROM docs/architecture.md 3984-4043 -->

`cosmetic_correct_frames` (`starbench/cosmetic_correction.h`, `engine/src/frames/
cosmetic_correction.cpp`) replaces the defective pixels of a list of calibrated frames and writes
each result into an output folder, named after its frame with a suffix (`_cc`), with the rules of
`calibrate_frames` for formats, sample formats, existing results, `stop_on_error` and the memory
budget. It is the step between calibration and debayering for frames that were calibrated
elsewhere, or with other masters, and gathers in one place what Calibration can do with its
Defects section. It builds on `starbench/defects.h` (Defective pixels): the comparison with the
neighbour median, the local noise, the neighbours of the same colour, the replacement and the
handling of stars are the same code.

**Sources.** The defects come from any of four sources, made into one map once per run
(`cosmetic_defects`) for the size of the first frame; a frame of another size fails with a message.

- A master dark: `make_defect_map` with the limits of `CosmeticCorrectionOptions::dark` (hot and
  cold limits, shares, columns), and in addition every sample above `dark_hot_level` when it is
  given. The counts are those of the map: hot and cold pixels and defective columns, a column
  counted once per CFA place it covers.
- A defect map of the frames' size, as `make_defect_map` writes it (codes 1 and 0.5, read with
  the thresholds of Defective pixels).
- A defect list, a text file with one defect per line: `pixel X Y`, `column X`, `column X FIRST
  LAST`, `row Y`, `row Y FIRST LAST`, counted from 0 at the top left pixel; empty lines and text
  after `#` are ignored. `parse_defect_list` reports the line and what is wrong with it; a list
  that names a pixel outside the frames is refused before any frame is read. Listed pixels are
  marked with the code of cold pixels, so that they are always replaced, also in a star: the user
  has said they are defective.
- Detection in each frame (`detect`, on by default), with the limits of `DefectDetectionOptions`.

A run with none of them is refused ("nothing to correct"). Hot pixels of the dark or the map that
lie in a star keep their values unless they are too sharp for it, as in calibration.

**Stars in raw colour frames.** In a frame of a colour sensor the test of sharpness among the
pixels of one colour (Defective pixels) is weak: the nearest pixel of the same colour is two pixels
away, and a star of a FWHM of two pixels already looks as sharp there as a hot pixel. Set
`star_fwhm` low enough to keep such stars and real hot pixels pass as stars; set it higher and the
cores of the sharpest stars are taken for defects. Cosmetic correction therefore adds a test that
looks at the other colours (`DefectDetectionOptions::cfa_star_test`, on by default here and in the
cosmetic correction within Calibration, off in its Defects options and in Preprocessing, whose
results stay as they were): light that came through the optics falls on the
pixels of every colour around the star's centre, while a hot pixel or a cosmic-ray hit lights one
pixel. A candidate is kept as part of a star when, on each axis, one of its two adjacent pixels of
another colour lies more than 3 noise units of its own plane above its own surroundings and carries
at least the share of the candidate's excess that a star of `star_fwhm` would give it, less two
noise units. A column lights only the pixels above and below, never both axes, so it is still found.
With this test the sharpness among the pixels of one colour can use the full limit of
`star_fwhm`. Judging a candidate by its neighbours of the other colours, on each axis apart,
follows the cosmetic correction of Seti Astro Suite Pro (GPL-3.0); the measures, limits and
margins are Starbench's.

**Results.** The replaced samples are counted per frame (hot, cold, from the sources, found, kept
in stars, without valid neighbours) and recorded in a HISTORY entry; the report also has the
counts of the sources and their warnings. `cosmetic_correct_image` does the same for one image,
and can give a map of the samples it changed. The command line has `cosmetic-correction`, Python
`cosmetic_correct_frames` and `cosmetic_correct_image`, the MCP server `cosmetic_correct_frames`.

**Within the calibration.** `CalibrationOptions::cosmetic_correction` runs the same correction,
with the same options and defaults, inside `calibrate_frames`: the sources are made into one map
when the masters are loaded (a master dark that is the calibration's own file is taken as the
calibration loaded it, after its pedestal, data numbers and overscan), and each frame is corrected
after the bias, the dark, the flat and a fixed output pedestal, and before the automatic pedestal
is chosen, the noise is measured and the result is limited to 0 to 1 (and so before debayering).

<!-- MOVED FROM docs/architecture.md 4057-4214 -->

**Defects that recur in the series.** Without a dark that matches the lights, the test of a
single frame leaves most faint hot pixels: a pixel of 3 or 5 noise units is no sharper, against
the noise, than the core of a star, and the test must keep stars. They sit at the same place of
the sensor in every frame, though, while the sky moves with dithering. `SeriesDefectFinder`
(`starbench/defects.h`) uses that: before the frames are corrected, each frame of the run is
read once more (`find_series_defects`; in Calibration calibrated once more without its defects)
and added to an average in units of its own noise. Each plane (each place of the CFA cell) loses
its level, the median of up to a million of its samples on a grid, and the channel is divided by
its noise, the robust spread of the differences of its pixels from the median of their neighbours
(for raw colour data the root of the mean square of the four places, so that the colours keep
their ratios); pedestals, sky levels, gradients and exposures that differ from frame to frame do
not matter. The finite values are summed as whole multiples of 1/32 of the noise into 32 bits
(each frame limited to 1024 noise units), so that the sum does not depend on the order of the
frames or the threads; per pixel three counters of 16 bits count the frames that gave it a finite
sample and those in which it lies above and below the median of its neighbours. That is 10 bytes
per sample held through the pass (`series_bytes_per_sample`), from the first frame on, besides
the frames read at once: as many as the memory budget holds besides the series, each with twice
its samples (the frame and what loading it takes) and what measuring it holds
(`series_measuring_bytes`: the side of its neighbours of each sample, 1 byte, and 9 bytes a sample
of the plane being measured, a channel or a place of the CFA cell). The series takes at most
65535 frames. A frame is measured first (levels, noise, sides), which may be cancelled and is
what the progress reports; its samples are then added at once, without a point of cancellation
and with nothing called back, on the frame's own thread where the threads cannot take them, so
that a frame that throws (a cancellation, a progress callback that throws, a lack of memory) leaves
the series as it was, also the first, which sets the size, channels and pattern only once it is
added, and one that returns is added whole. A finish that is cancelled or fails releases the sums
as one that ends does; a finder is finished once. Frames read at once add their samples band of
rows by band, each
of about 64 bands under its own lock, beginning at band 7 times the frame's turn, so that they
rarely wait for each other (the number of bands of a frame of 6380 rows is 64, to which 7 is
prime: no two of 64 frames begin at the same band). On a synthetic run of 35 frames of 61
megapixels the pass made the whole correction about 1.6 times as long.

The average A, a plain mean of each pixel over the frames that gave it a finite sample, is judged as
one frame is (`correct_defects` with detection; it stops once the marks are found, as nothing of A
is replaced): the hot and cold limits of detection, in the noise of A itself, which is that of one
frame over the root of the number of frames; the sharpest stars kept measured on A (for raw colour
data on the mean of each 2 x 2 cell of A, which has no pattern, the cell's widening of 8 ln 2 / 3
square pixels taken out of the FWHM, then 0.8 times it, at most 2 pixels as for raw colour frames)
or the value set by hand; the test across the colours as the run has it; defective columns of A (the
column test of `make_defect_map`, 5 robust deviations) left out, as the dark's map finds columns;
and a cold pixel also more than the cold limit below the darker quarter of the ring around it, as
the low noise of A would otherwise take the convex wings of stars for cold pixels. A pixel with a
finite sample in fewer than 8 frames or fewer than half of the frames is not judged and is no
neighbour (NaN in A): a pixel without a value in one frame of ten, in a part of the frame 300 noise
units below its level, would otherwise lie 30 noise units of a frame above its neighbours. A pixel
found counts only where it lies above (hot) or below (cold) the median of its neighbours in at least
nine of ten, rounded up, of the frames that gave it a finite sample (`series_frames_agreeing`): a
defect does so in every frame, while a cosmic-ray hit, a satellite trail or a star that dithering
moves over the pixel does so in a few. The marks join those of the sources (`add_series_defects`,
shared by Cosmetic Correction and Calibration: per sample the larger kind of the two, the sources'
map read as `correct_defects` reads it, so that NaN marks nothing) and are replaced in every frame
as the pixels of a defect map are, hot pixels in stars kept; detection in each frame stays as it is.
The mean is linear, so that the stars of A remain sums of the stars of the frames and the test of
sharpness sees them as stars: undithered stars keep their shape in A and are kept as in a frame,
dithered stars are blurred in A. With fewer than 8 frames (`fewest_series_frames`) nothing is judged
and the report says so: the average would be less than 2.8 times less noisy than a frame, and with 6
frames the vote no longer kept a chance agreement of the noise apart from a defect (false marks 10
and a star cut in the study below).

The vote shows that a pixel lies on the same side of its neighbours in the frames, not that its
light comes from the sensor: a star that stays on the same pixels in nine frames of ten agrees as a
hot pixel does, and the series knows nothing of the registration of the frames. Where A cannot tell
a defect from a star, the pixel is kept. In raw colour data, whose pixels of a colour lie two apart,
too far to tell the shape of an undersampled star: (1) a hot candidate more than the hot limit in
noise units of a frame above its neighbours in A, which the detection in each frame finds where it
is a defect (a run with the series but without detection leaves such pixels to the sources); (2)
with the test across the colours, a hot candidate whose pixels of the other colours next to it on
both axes lie more than 2 noise units of A above their background (the test of a frame takes 3) and
carry at least the share of the candidate's excess that a star of the width gives them, less two
noise units, as in the test of a frame, so that a star that sits on the pixel in some frames only
is kept; (3) where the stars of A are too few
to measure their width, no hot candidate of the test across the colours: each colour is judged by
its own pixels two away, which keeps the cores of stars and with them most hot pixels. Monochrome
data have no ceiling (1): their neighbours are adjacent, and the test of a frame, which falls back
to a width of 1 pixel with fewer than 10 stars, leaves hot pixels of 15 noise units there that the
series finds. Not protected: a star that stays on the same pixels in nine frames of ten and is
sharper in A than the width measured on the stars of A (or, without enough stars, than 1 pixel), in
monochrome data, or in raw colour data fainter than the hot limit of a frame and without light of
the other colours, as a faint undersampled star of undithered frames whose other stars are wider;
and any star that the series would cut where frames were registered, since the series compares the
frames on the pixels of the sensor. The study of few positions (192 x 192 pixels, 20 frames, 4 runs
each, seeing 0.95 to 1.05 times FWHM 1.2, 1.5, 2 and 3 pixels; a star counts as cut where it loses
more than 1 % of its peak in the stack, the mean over the frames of the most the marks take from one
of its pixels): two positions 0.3, 1 and 3 pixels apart, in half the frames each or nine of ten in
one; a meridian flip (the second half, or the last two, of the frames turned by 180 degrees about
the centre, with an offset of 0 or 0.6 pixels, stars near the centre); undithered narrowband raw
colour (bright undersampled stars on red photosites, a hundredth of their light in green and blue, 6
or 40 stars); undithered monochrome with 6 stars. Without the protections, raw colour lost a star in
four cases: the flip with an offset at 1.2 and 1.5 pixels (one faint star each, 53 and 54 % of its
peak; kept by (2)), two positions 1 pixel apart in half the frames each at 3 pixels (one star more
than its peak; kept by (1)), narrowband with 40 stars at 3 pixels (13 stars of four runs, up to 80
%; kept by (1)) and narrowband with 6 stars at 1.2 and 1.5 pixels without cosmic-ray hits (22 and 23
stars, their whole peak; kept by (1) and by (3)). With them no star lost more than 1 % in any case,
and the hot pixels of 3 noise units found stayed the same in every case (none, before as after, in
the runs of 6 stars and at 1.2 pixels).

Memory of `finish`: the series (10 bytes a sample) and A (4) while A is made; then the sums and
counts are released, and A and the agreement of each sample (5 bytes) are held with the map of the
columns and the marks found (4 each) and what the judging of one channel holds (9 bytes a pixel,
4 more for raw colour data): `series_finishing_bytes`, 22 bytes a sample of a monochrome series,
26 of a raw colour one, the bound that the run plans with. A finder is finished once and holds
nothing afterwards. Measured on 35 synthetic monochrome frames of 61 megapixels: the series held
10.6 bytes a sample (8.3 before the count of finite samples), measuring a frame held 5.7 more
(5.0), raw colour 2.8 (4.9), and the
peak of `finish` was 19.3 bytes a sample in all, raw colour 19.5 (26 and 26.5 before, when the
average was judged with its replacements). Where the budget holds less than the series with one
frame or than `finish` (with the masters, in Calibration), the frames are read one at a time and
a warning says so; the results do not depend on it.

The study behind these choices (synthetic, 512 x 512 pixels, sky levels 0.8 to 1.5 times one
another with gradients, pedestals in two frames, seeing 0.85 to 1.15 times the FWHM per frame, 260
stars of 4 to 3000 noise units, a few saturated, 60 hot pixels each of 2, 3, 5, 8, 12 and 25 noise
units at fixed places (5 of each in the flanks of stars), cold pixels of -5 and -10, 40 cosmic-ray
events per frame, dithering of up to 4 pixels or none): with 35 dithered monochrome frames the
series finds 77 to 88 % of the hot pixels of 3 noise units (FWHM 3 to 1.2 pixels; the test of a
single frame finds none of them and at most 6 % of those of 5), with 20 frames 77 to 90 %; raw
colour frames 75 to 83 %. Undithered, the stars hold the width of A down: 2 % at 1.2 pixels, 35 %
at 1.5, 85 to 87 % at 2 and 3, and 63 to 92 % of the hot pixels of 5 noise units. No star lost
more than 1 % of its peak to the series' marks, dithered or not, monochrome or raw colour (one
faint star in one raw colour run of 20 frames excepted, beside a mark of the noise; frames in few
positions, above, are the cases where the vote alone did not keep stars); marks of no
defect were 0 to 12 in a quarter of a million pixels. The noise of a clipped mean stack of
undithered frames of 1.2 pixels fell from 1.59 to 0.96 (in thousandths, clean 0.92). A trimmed
mean or a median for A broke the shapes of dithered stars in A and gave hundreds of false marks;
limits of 4, 5 or 6 noise units gave the same marks, since the stars and the vote bind; without
the vote 1100 to 2200 false marks, with eight frames of ten 1 to 3, with nine 0 to 3.

Cosmetic Correction (`CosmeticCorrectionOptions::series`, on by default; `cosmetic_correct_frames`
and Calibration's cosmetic correction) and Preprocessing (Find defects that recur in the lights,
on, through `CalibrationOptions::series_defects`, which Calibration without its cosmetic
correction, the command line `calibrate --series-defects`, Python and MCP offer off by default)
run it; `cosmetic_correct_image` has no series. The series' limits, star width and test across
the colours are those of detection, refused (`check_series_defects`) before any frame is read and
offered in the windows whenever either the series or detection is on. A frame of another size,
channels or CFA pattern than the first that joins fails with its message, the others go on; the
pattern compared is the one on the pixel grid of the frame as loaded (`read_cfa_pattern`, the one
the calibration uses: BAYERPAT moved by XBAYROFF and YBAYROFF, the XISF element, rows stored
bottom up), so that RGGB with XBAYROFF 1 differs from RGGB and equals GRBG. Automatic neighbours
are decided by that pattern too, as the calibration decides them: a frame whose pattern only the
XISF element names is raw colour data as one with BAYERPAT, in the series and in its correction.
With stop on error a frame that fails in the series' pass, which comes before every result, ends
that pass: the frames before it in the list are corrected (calibrated), those after are left out
(not started), also those read at once with it, since a frame joins, or fails, only once the
frames before it are decided (`detail::FirstFailure`, process/first_failure.h); the frames read
at once wait for that only with stop on error. The same holds in the pass that writes the
results: no result after the first frame that fails there, whatever the threads. In
Calibration whether a light's result is kept is decided before the pass: kept lights take no part
and stay kept, and a light that took part fails if its result appears during the run, since the
series counted it. The report
(`SeriesDefectReport`: frames, judged, the sharpest stars of A, hot and cold samples), the console,
the command line (`--no-series`, `--cosmetic-no-series`), Python (`series`, `series_defects` and
the report's `series`), the MCP tools and each result's HISTORY name what the series found; the
map's own HISTORY names its limits and its rule per pixel (nine of ten, rounded up, of the frames
that gave the pixel a finite sample, and the least number of such frames judged), as the number of
frames that agree differs from pixel to pixel. A
cold pixel struck by a cosmic-ray hit that saturates it in one frame can be missed, as the mean
takes the hit in.

## Defective pixels

<!-- MOVED FROM docs/architecture.md 3662-3888 -->

Hot pixels (a dark current far above the others'), cold and dead pixels (too little or no
response) and defective columns are properties of the sensor, and cosmic-ray hits and the hot
pixels a dark does not remove are properties of the frame (Howell, chapter 4; Berry and Burnell).
`starbench/defects.h` finds both kinds and replaces them in `engine/src/frames/defects.cpp`:
`make_defect_map` makes a map of a master dark once, for every frame taken with that sensor at
that temperature, and `calibrate_frames` replaces the pixels the map marks
(`CalibrationOptions::defect_map`) and finds and replaces defects in each frame
(`detect_defects`). Either can be used alone; both are off by default, which leaves the results of
calibration as they were bit for bit (tested). The command line has `defect-map <master-dark>
<output>` and `calibrate --defect-map <map> --detect-defects`; Python `make_defect_map(image)` and
the keyword arguments of the same names to `calibrate_frames`.

**Neighbours.** Every test and every replacement compares a pixel with its eight neighbours N:
the adjacent pixels of the same channel, or, for raw data of a sensor with a colour filter array,
the pixels of the same colour two pixels away (the same place of the neighbouring 2 x 2 cells), so
that a red pixel is never judged against or replaced by green ones. `automatic` (default) chooses
the latter for a single-channel image whose header has BAYERPAT; the pattern itself does not
matter, because each of the four places of the cell is worked on as a plane of its own. Only valid
neighbours count: finite and not themselves a known defect. With fewer than three a pixel is not
judged.

**Local comparison.** Each pixel is compared with the median of its neighbours, not with the
median of the frame: d = v - median(N). A global comparison would mark everything that is not
flat, such as amplifier glow, a gradient of the sky, an offset that alternates from row to row
and every star, and a limit high enough to spare those misses the defects that lie in them. The
neighbour median removes every structure wider than a pixel and is hardly moved by a defect among
the neighbours. The noise σ is measured locally too, as 1.4826 x MAD of the differences d
(Rousseeuw and Croux) in tiles of 64 x 64 pixels of the plane, interpolated bilinearly between the
tile centres; a tile with fewer than 32 finite differences takes the value of the whole plane, and
where the MAD is 0 the standard deviation is used. The noise of a dark grows in the glow and that of
a light frame with the sky's level and towards the vignetted corners, so one σ for the whole frame
would find false defects where it is noisy and miss real ones where it is quiet. What is global:
the test of columns, the ranking of `hot_share` and `cold_share`, and the warnings below.

**Map of a dark.** In this order, per plane:

1. Columns. The profile P(x) is the median over y of v(x, y) minus the median of row y; its excess
   e(x) = P(x) - B(x). The baseline B(x) is the median of P at x ± 1, 2, 3 where all six columns
   are there and usable; elsewhere, at the three columns next to each edge and beside a column
   found defective, it is the value at x of the Theil-Sen line (median of the pairwise slopes, then
   median of the intercepts) through the usable columns up to 4 away on both sides (8 if fewer
   than 3 are there), so that a smooth column pattern, whose slope a one-sided median would follow,
   is extrapolated rather than mistaken for a defect. Such a line is less certain than the median
   of six, extrapolated one column beyond four above all, so e is divided there by
   sqrt((1 + V) / (1 + 0.2145)), where V is the variance of a least-squares line's level at x in
   units of one column's noise (1.5 at an edge) and 0.2145 that of the median of six; without it
   the noise of the edge columns passed the limit. A column with (e - median e) / (1.4826 x MAD
   of e) above `column_sigma` (5) is a hot column, below -5 a cold one; the test is repeated with
   the columns found left out of the baselines until it finds the same columns (at most 4 times),
   and all of their pixels are marked and taken out of every neighbourhood. Comparing profiles
   rather than pixels, and leaving defective columns out of the baselines, keeps a strong column
   from making its neighbours look defective. `column_sigma = 0` counts every column as pattern.
   Rows are not tested: a row pattern is subtracted in step 2.
2. The differences d of the other pixels, then minus the median of their row, then of their
   column: patterns of whole rows and columns are not defects.
3. z = d / σ. Hot where z > `hot_sigma` (20), cold where z < -`cold_sigma` (20); 0 leaves a test
   out. `hot_share` and `cold_share` (0) add the given share of the pixels with the largest z (the
   most negative), ties broken by position.

The defaults are high because a master dark has the noise of a single dark divided by the square
root of the number of darks: 20 units of a master of 30 darks are about 3.7 units of one exposure,
and a pixel that differs less is subtracted by the dark itself to within the noise of the lights.
The pixels that do need replacing are those whose dark current does not scale with the dark:
the strongest hot pixels, which a dark often subtracts too much or too little. A lower limit, or a
share, marks more of the weaker ones at the price of more replaced samples.

The map has one channel per channel of the dark, 1 for hot pixels, 0.5 for cold ones and 0
elsewhere, so it can be looked at; on reading, 0.75 and more is hot and 0.25 to 0.75 cold, and a
map of one channel serves every channel of a frame. It has the keywords IMAGETYP (`Defect map`),
DEFHOT and DEFCOLD, BAYERPAT and the binning of the dark, and HISTORY entries with the dark's
name, the neighbours and limits and the counts. A map that marks more than 1 % of the pixels of a
channel (a sensor has some in ten thousand) is a warning, both when it is made and when
`calibrate_frames` loads it: the limits were too low, or the image is not a dark or not a map.

**Detection in a frame.** A frame has stars, which a dark has not, so a pixel far above its
neighbours is not enough. A star has passed through the optics and is spread by the point spread
function over several pixels; a defect or cosmic-ray hit is not. Comparing the sharpness of a
feature with what the point spread function allows is the idea of J. E. Rhoads (PASP 112, 2000,
703-710) and of P. G. van Dokkum (PASP 113, 2001, 1420-1427); the test here is a simpler one of
that kind. With b the median of the ring of pixels at distance 3 (the 24 pixels of the 7 x 7
square's border, same colour for CFA data) and t3 the third brightest neighbour, a pixel is hot
when

    d > hot_sigma x σ   and   t3 - b < 0.8 x ρ(f) x (v - b) - 2 σ

ρ(f) is the smallest ratio of the third brightest neighbour to the pixel itself in a star whose
profile is a Gaussian of FWHM f (`star_fwhm`, automatic), integrated over the pixels, for every
position of its centre within a pixel in steps of 1/40 pixel and every pixel within two of the
centre that holds at least 2 % of the brightest: no pixel of such a star or of a wider one fails
the second test. Allowing two bright neighbours finds clusters of up to three pixels, such as a
cosmic ray that hits two pixels. For a given FWHM a Gaussian puts more light into its centre than
the profiles of A. F. J. Moffat (Astronomy and Astrophysics 3, 1969, 455-461), so it is the safe
bound: at f = 1, ρ is 0.086 for a Gaussian and 0.164 for a Moffat profile with β = 2.5. ρ is 0.019
at f = 0.7, 0.154 at 1.2, 0.27 at 1.5 and 0.59 at 2.5. With 0.8 ρ and the margin 2σ, a lone hot
pixel on a flat background is found only above 2 / (0.8 ρ) noise units: 29 at f = 1, 9 at 1.5,
4.3 at 2.5. So `hot_sigma` (5) decides for broad stars and the star test for sharp ones. f is the
width of the core at half its height, which in well sampled frames can be much less than a FWHM
measured from second moments, which the wings widen; the cores of the brightest stars of a frame
should be measured or a small value used. CFA planes have half the resolution, so f is halved
there, which makes detection in raw colour data much weaker.

**The finer test of the direct neighbours.** In undersampled frames the test above finds almost
none of the weak hot pixels: at the automatic f of 1.1 to 1.2 that such frames get, a lone pixel
needs about 20 noise units, and the third brightest of eight neighbours lies about half a noise
unit above the background by noise alone, which raises the bound further. Pixels of 5 to 9 noise
units, which a sensor's warm pixels give in some frames and not in others (so that the series
detection rightly leaves them out), stay in each frame and add to the noise of the stack. A
second test, for a frame with adjacent neighbours (not CFA planes, not the average of a series,
not the hot pixels of a map), compares the mean m of the four direct neighbours, which carry the
most light of a star and whose noise averages, with the light a star gives them:

    m - b < 0.8 x q(f) x (v - b) - 2 s

q(f) is the smallest ratio of the mean of the four direct neighbours to the pixel in a star of
FWHM f, found as ρ is (0.157 at f = 1, 0.240 at 1.2, 0.365 at 1.5, 0.539 at 2, 0.746 at 3); a
pixel is too sharp for a star when either test says so. s is the standard deviation of the left
side minus the right side for a star: with σp = σ / √1.168 the noise of one pixel (σ is that of
the difference from the median of eight neighbours, whose variance is 0.168 of a pixel's) and r =
0.8 q, s² = σp² (0.25 + r² + 0.062 (1 - r)²) + σp (v - b) (q / 4 + r²) / 2, the first part the
noise of the sky in m, v and b (the median of 24 pixels has 0.062 of a pixel's variance), the
second the shot noise of the star's light. That needs the gain, which a frame does not carry
reliably; it is taken as for a sky noise of 2 electrons, so that a noise unit holds at least 2
electrons of light (a dark narrowband frame with a read noise of 1.5 and a sky of 4 electrons
has 2.5), and every brighter frame is judged more cautiously than it needs. Without that part a
star whose peak is many noise units above a dark sky fails the test by its own shot noise. The
test is left out where one of the four is missing or not valid or lies more than 3 noise units
below the background: a dead or cold pixel beside a star's peak pulls m down, and the third
brightest neighbour alone keeps the star as before. A median of the four instead of the mean
finds more pairs of hot pixels but fails in that case too; weighting the diagonal neighbours in
raised the share of weak pixels found by at most 3 points.

On synthetic frames of Gaussian stars of FWHM 1.2, 1.5, 2 and 3 pixels (each star 0.9 to 1.1
times it, ellipticity up to 1.3, centres anywhere within a pixel, 5000 stars with peaks of 3 to
3000 noise units, two of three below 40) with the shot noise of a sky of 4 and of 400 electrons,
and 3000 isolated hot pixels of 4 to 10 noise units between them, the automatic f is 1.07, 1.28,
1.65 and 2. The share of the hot pixels found rises from 0, 0.1, 12 and 40 % to 17, 31, 53 and
63 % with the dark sky (22, 37, 55 and 63 % with the bright one); of those of 6 to 8 units from
0, 0, 8 and 36 % to 17, 29, 59 and 72 %. No star's peak lost more than 5 % except one of FWHM 3
with the dark sky; the light taken from stars stays below 2 parts in a million. In a stack of 12
frames shifted by whole pixels, with the dark sky and warm pixels of 5 to 8.5 units that show in
one to three frames, the noise the warm pixels add to the stack falls by a fifth at f = 1.2 and
by four fifths at f = 3; between 2 and 8 of about 4500 stars (0.04 to 0.18 %) lose more than 10 %
of their peak, faint stars of 3 to 8 noise units per frame whose peak noise lifted it past the
test in a frame, against none before. On calibrated narrowband frames of 61 megapixels with a
dark sky, undersampled (automatic f of 1.14 to 1.2), the isolated pixels more than 5 noise units
above the median of the 7 x 7 square around them and away from stars fall by 20 to 24 % (by less
than 1 % before); of about 21 400 measured stars per frame, 2 to 9 lost more than 10 % of their
peak, and those looked at were elongated groups of separate single pixels or a lone pixel beside
a faint star, not a star's own core.

**The sharpest stars, chosen automatically.** `star_fwhm` 0 (`automatic_star_fwhm`, the default of
the engine, the windows, Preprocessing, the command line, Python and MCP) chooses f for each frame
before anything is replaced (`choose_star_width`): `measure_stars` (Star measurement) runs on the
uncorrected frame in a centred window of 1024 x 1024 pixels, or on the whole frame when the window
holds fewer than 10 stars, and f is 0.8 x the median of `fwhm_minor` of the stars that are not
saturated, crowded, at an edge or extra and have a signal-to-noise ratio of at least 10, rounded
to 0.01 pixel and at most 2 (the 2 pixels the cosmetic correction used before). The measure is the
minor axis of the elliptical Gaussian fitted at the pixel centres, the width of the sharpest
direction of the core. Hot pixels do not enter it: the measurement rejects spots narrower than
half the median width of its stars, and a thousand planted hot pixels beside 64 stars move it by
less than 0.02 pixel. For pixel-integrated stars that fit is wider than the profile's own FWHM
(Gaussian 1.2 → 1.37, 1.5 → 1.64, 2 → 2.10; Moffat β = 4: 1.2 → 1.51, 1.5 → 1.78), and the share of
light the test takes begins between 1.0 and 1.1 times it; 0.8 x keeps all the light of every star
of FWHM 1.2 to 3 pixels, Gaussian and Moffat (β 2.5 and 4), in synthetic fields and finds the
strong hot pixels and all cold ones, while 2 pixels took 22 to 30 % of the light of Gaussian stars
of FWHM 1.2. With fewer than 10 stars f is 1 pixel and the report says so. Raw colour data (CFA
neighbours) is not measured: the planes of one colour are too sparse for the fit, and an
interpolated green plane turns hot pixels into stars; there f stays 2 pixels with the test across
the colours (`cfa_star_test`, below) and 1 pixel without, the values used before. The test runs
with detection only, so for the hot pixels of a map alone f is 1 pixel, whether `cfa_star_test` is
set or not: 2 pixels, without the test that keeps the stars at that width, would leave hot pixels
of the map as stars. A value set by
hand is used as given; the frame is still measured for a warning where the value lies above the
measured width. The measurement costs some 40 ms per frame on many threads, and does not depend on
them. Each report, the console and a HISTORY entry name f and how it was chosen
(`StarWidth`, `star_width_text`).

A pixel is cold when d < -`cold_sigma` x σ (5) and v is below the lower quartile of the ring at
distance 3. The flank of a star, the gap between two close stars and the noise in a saturated core
lie below their neighbours but not below their surroundings.

**Map pixels in stars.** Stars drift and are dithered over the sensor, so some fall on a hot pixel
of the map. Its median of neighbours then cuts the star's peak: in a test on real frames, pixels
of the map in the cores of faint stars took up to a third of the star's flux. A hot pixel of the
map is therefore kept, with its calibrated value, when it lies in a star and is not too sharp for
one:

    t3 - b > 5 σ   and   t3 - b >= 0.8 x ρ(f) x (v - b) - 2 σ

with t3, b, σ and ρ(f) as above (`star_fwhm` applies to the map too, with or without detection).
There the dark has taken out the dark current it could, and what it left is small against the
star; the rest of the map's pixels in a star, those whose value the dark left too high to belong
to a star of that width, are replaced. Cold pixels of the map are always replaced, as their value
is wrong whatever lies on them. The kept pixels are counted (`kept_in_stars`) and named in the
HISTORY.

**Replacement and order.** Every defect, from the map or found, gets the median of its valid
neighbours that are not defects themselves (the mean of the two middle values for an even
count), computed from the frame before any sample is replaced, so the order of pixels and threads
does not matter. A pixel without such a neighbour (inside a cluster of defects, or of NaN, at an
edge) becomes NaN and is counted, so that stacking leaves it out instead of using a guess. In `calibrate_frames` the order is:

1. bias, dark, flat and pedestal, as above;
2. the map's pixels are marked, and those in stars kept;
3. detection runs on the calibrated frame, with the map's pixels left out of neighbourhoods and
   noise;
4. all defects are replaced;
5. `clip`.

After the dark: what the dark subtracts well is not a defect any more, and what detection finds
in the frame is what remains, cosmic rays and pixels the dark did not match; detection on raw data
would find every hot pixel again and compare it with noise that the bias and dark change. After
the flat: the neighbours then have the pixel's sensitivity, and a replaced value is not divided by
a flat value of the defect (a dead pixel is dark in the flat too). The map is applied although the
dark subtracts its pixels, because the strongest of them are those whose dark current is not
reproduced from frame to frame. Before `clip`: the replacements use values that are not cut, and
the result is cut like every other sample.

Each frame's report and the command line give the hot and cold samples, those from the map and
those found, the replaced ones, those without neighbours and the map's pixels kept in stars; the
result has DEFHOT, DEFCOLD and DEFNAN (old values are removed) and HISTORY entries with the
limits, the map's name and the counts. A frame where detection found more than 1 % of the samples
gets a warning (limits too low, or `star_fwhm` too high for its stars), and so does a `star_fwhm`
set by hand above the measured width of the frame's stars. The map is checked against
the size of the masters and of each frame (`ProcessError`); invalid limits are a `ParameterError`;
a cancellation leaves the image as it was. The results do not depend on the threads or the
memory budget.

## Within the calibration

<!-- MOVED FROM docs/architecture.md 4044-4045 segment 2; 4046-4055 -->

It takes the place of `defect_map` and
`detect_defects`, which a run refuses together with it. The counts go into the frame's report
(`FrameCalibration::defects`), DEFHOT, DEFCOLD and DEFNAN and HISTORY entries short enough for
one FITS record each; the report holds the counts of the sources. Where no sample lies outside 0
to 1 and the pedestal is fixed, a calibration with it gives the samples of a calibration followed
by `cosmetic_correct_frames` with the same settings bit for bit; the noise keywords differ, as
they are measured after the repair. With an automatic pedestal the pedestal is chosen after the
repair, so a dead pixel no longer raises it, and with `clip` on, samples the limit would have cut
are compared before it (tested, `tests/calibration_cosmetic_test.cpp`: equality with the batch,
the pedestal after the repair, counts and HISTORY, threads and budgets, the own dark after the
overscan, the checks and the defaults).

## Cosmetic Correction and Debayer

<!-- MOVED FROM docs/architecture.md 14305-14332 -->

Process › Preprocessing › Cosmetic Correction and Debayer, and their rows in the tool panel
between Calibration and Star Alignment, open one floating window each, made of one class,
`FrameBatchWindow` (`frame_batch_window.{h,cpp}`), with the options, texts and work of
`CosmeticCorrectionWindow` (`cosmetic_correction_window.{h,cpp}`) and `DebayerWindow`
(`debayer_window.{h,cpp}`). Like Calibration they are `CatalogueCommand`s with symbols of their
own, no engine processes: they work on files, have no target line and no Preview, and their Keep
as Icon keeps their options and fields (the suffix, and for Cosmetic Correction the master dark,
the defect map and the defect list, kept as the masters of Calibration are) as an icon of the
command. At the left is the list of frames (Add Files, Add Folder, drag and drop, Remove, Clear),
whose rows after a run show each frame's status, results and what the work found, and a failed
frame's error; a double-click opens the results. At the right the file fields of the sources, each
with Choose and Clear, and the options as a `ParameterForm` of `cosmetic_correction_declaration()`
(Detection, Master Dark folded, Output) or `debayer_declaration()` (Debayering, Output), with the
suffix as a row of its own. The command row has Keep as Icon, Copy Report, the output folder with
Choose, Apply to Active Image and the primary button (Correct, Debayer), whose place the progress
and Cancel take during a run. The line above it says what keeps the run from starting (no frames,
no folder, an empty suffix, a source file that is not there, nothing to correct) and then what a
run did. A run goes to the thread pool with the engine's progress; Cancel stops it, and the
results written by then stay, none half written. Apply to Active Image works on the composite of
the active image with its header (`MainWindow` gives the window a `FrameBatchSource`) and opens
the result as a new unsaved image named after it (`raw_0_debayered`, `raw_0_cc`); the active image
is not changed. The options and fields are kept in the settings under the command's identifier as
they change and come back when the window opens. `app/tests/frame_batch_window_test.cpp` drives
both windows with small synthetic raw frames: what keeps a run from starting, runs whose results
are the engine's bit for bit, existing results failing, a frame that is no raw colour frame,
Cancel, the source files, Apply to Active Image directly and in the main window, the windows
opened from the Processes list, Keep as Icon with a missing source file, the options kept; and the
MCP tools `cosmetic_correct_frames` and `debayer_frames` with their reports and refusals.

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 4044-4045 segment 1 reworded -->

Read: Siril and Seti Astro Suite Pro (sources in `engine/src/frames/calibration.cpp`).

## See also
