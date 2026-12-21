<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Calibration

This page holds text moved from the former documentation and is not rewritten yet.

`calibration` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 947-968 segment 4 -->

Calibration can do Cosmetic Correction's work within its run (the section Cosmetic Correction, with
a defect list beside its masters), and its Make Master dialogue can model a master bias as a
superbias: the bias pattern without the master's noise.

<!-- MOVED FROM docs/architecture.md 14175-14237 -->

Calibration (`calibration_window.{h,cpp}`) calibrates light frames with masters the user already
has (`calibrate_frames`, see "Calibrating frames") into an output folder; Preprocessing, in the
File menu, stays the place for the whole way from raw frames to stacks. It is a
`CatalogueCommand` with the identifier `calibration` and a symbol of its own in the group
Preprocessing, the first after Frame Review in the tool panel and the Process menu, so it is
found by the search and kept among the entries used last; `MainWindow::open_entry` opens its
window. As a command it is no engine process: it has no step in the history (its row dragged
onto the workspace becomes an icon of the command with its default settings),
and `apply_process`, `describe_process`, the command line's `apply` and Python do not know it. Its
window floats, minimises and keeps its place and its folded sections as a process window does;
there is only one, and chosen again it comes to the front. It has no target line or Preview; its
Keep as Icon keeps its settings as an icon of the command (Process icons of commands, below).
At the left is the list of lights (Add Files, Add Folder, drag and drop, Remove, Clear); at the
right the master bias, dark, flat and flat-dark, the defect map and the defect list, each a file
field with Choose, Clear and, except for the defect map and list, Make, and below them the options
as a parameter form (`calibration_options.{h,cpp}`: the declaration, the conversion to
`CalibrationOptions` and `CalibrationOutput`, the checks before a run and the texts of the
results) in the sections Dark, Flat, Pedestals and Output, with Overscan, Checks, Cosmetic
Correction and Defects folded. Cosmetic Correction has the options and defaults of the Cosmetic
Correction window (`cosmetic_` before their identifiers) and From the master dark; on, it takes
the defect map, the defect list and the master dark as its sources and the options of Defects are
not used. Settings and icons without these options keep it off, so they calibrate as before. The
credit of the test across the colours stands above the window's parts (`make_credit_line`) with
its help, as in the process windows. The keyword of the input pedestal and
the suffix of the results are single-line fields added to the form's sections
(`ParameterForm::add_row` after a parameter). Calibrate stays disabled while a problem line says
what is missing. The run goes to the thread pool with the window's progress bar and Cancel; the
engine reports each light as it ends (`frame_done`, called from several threads at once), so the
list shows a light as running until then and as cancelled after Cancel, when the results already
written stay and none is left half written. Each light's row then shows its status (calibrated,
failed, skipped), its result, the dark's factor, the pedestals in data numbers, the noise, and
below it its error and warnings; warnings about the
masters stand above the list, and everything goes to the console. The report also has the samples
the cosmetic correction repaired in each light and the defects of its sources. A double-click
opens a result; Copy Report copies the whole report. Make (`master_dialog.{h,cpp}`) is a small
dialogue that combines raw frames with `combine_frames` (rejection, normalisation, and the
master bias subtracted from darks and flats if one is chosen) into a FITS or XISF file of 32-bit
floats and takes it as the master. Make asks about each file that exists then, the master and the
model on their own, and replaces only those it was told to (a file that was not there is written
without replacing); a file that appears while the work runs where none was
stays and is not written, a yes holds for the name whatever lies there when the write comes,
neither the master nor the model may be one of the frames, and nothing carries over to the
next Make. For a master bias its
Superbias choice (columns, rows or both, and the layers) writes the model next to the master
(`write_superbias`) and takes the model as the master bias; where the model is cancelled or fails
after the master was written, the dialogue says so and the master is taken. Closed while it
works, the dialogue cancels the work and stays hidden until it has ended, so that a master written
by then is still taken. The
options, the keyword of the input pedestal and the suffix are kept in the settings as they change
(under `calibration/`, the options in the text form of `ParameterSet::to_text`) and come back
when the window opens, also after a restart; a kept value the declaration refuses is left at its
default. The lights, the masters and the output folder are not kept there; a process icon keeps
them.
`app/tests/calibration_window_test.cpp` drives the window with small synthetic frames: the list,
the masters and the options as the engine gets them, what is kept and what is not, a run with
its results, an empty light skipped, results that exist failing without overwrite, the warnings
of a dark without its bias, a bias subtracted twice and a light in data numbers, Cancel, Make
with and without a superbias, the cosmetic correction within a run with its credit, its sources
and its checks, settings without its options, the entry in the Processes list and the Process menu
(and none in the File menu), minimising, and the sections and options kept; and the MCP tools
`calibrate_frames` (also with `cosmetic_correction`) and `make_superbias` with their reports and
refusals, and `calibration` refused as a process by `apply_process`, `add_adjustment_layer` and
`describe_process`.

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS calibration -->

`starbench-cli preprocess --set calibration.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Contains the bias | `dark_includes_bias` | Dark | one of `automatic`, `yes`, `no` | `automatic` | | Whether the master dark still contains the bias, as a master made from plain dark frames does: it is then subtracted as it is, and a master bias is not needed. Without it the master dark holds the dark current only, and the master bias is subtracted as well.<br>`automatic` (Automatic): no where the dark's HISTORY says a master was subtracted when it was made; else, with a master bias, yes where the dark's median lies above half the bias's; else yes. The line below says what it gives.<br>`yes` (Yes): a dark made from plain dark frames, subtracted as it is.<br>`no` (No): the dark current only; the master bias is subtracted as well. |
| Dark optimisation | `dark_optimisation` | Dark | one of `automatic`, `always`, `never` | `automatic` | | Whether the dark current of the master dark is fitted to each light by a factor. Set to `never` by giving `scale_dark`, unless given.<br>`automatic` (Automatic): a dark that fits the lights by exposure, temperature and gain is subtracted as it is, one that does not fit is optimised. For a dark that fits, the factor is measured all the same, and a warning names it where it lies more than three of its standard errors and more than 0.1 from 1: the dark then fits by its header only.<br>`always` (Always): for each light the factor that leaves the least noise of the dark current, measured on the pixels of strong dark current (warm and hot pixels), each less the median of its neighbours, so that stars, nebulae, gradients and vignetting do not move it; pixels in stars and outliers are left out. A factor whose uncertainty exceeds both 5 % of it and 0.025 is not used: the dark is then subtracted as it is, with a warning. It needs the dark current apart from the bias: a dark that contains the bias needs a master bias, without one it is subtracted as it is.<br>`never` (Never): subtracted as it is, or scaled by the dark time (below). |
| Strong dark current | `dark_optimisation_threshold` | Dark | real number from 0 to 10 σ | `3` σ | `dark_optimisation` is `automatic` or `always` | The pixels the optimisation measures: those whose dark current lies more than this many standard deviations above its median. |
| Optimisation square | `dark_optimisation_window` | Dark | whole number from 0 to 65536 px | `0` px | `dark_optimisation` is `automatic` or `always` | The side of the square in the middle of the frame that the optimisation measures, in pixels; 0 for the whole frame. |
| Scale by dark time | `scale_dark` | Dark | `true` or `false` | `false` | `dark_optimisation` is `never` | Scales the dark current by the ratio of the light's dark time to the dark's (DARKTIME, else the exposure of one frame: DIT, else EXPTIME or EXPOSURE where no TEXPTIME marks a total of several exposures), so that a dark of another exposure can be used. A light without one is left out. A dark that contains the bias needs a master bias for this. |
| Flat normalisation | `flat_normalisation` | Flat | one of `automatic`, `per_channel`, `per_cfa_colour`, `per_cfa_site` | `automatic` | | How the master flat is scaled to a mean of 1: each group of its samples is divided by its own trimmed mean.<br>`automatic` (Automatic): per CFA colour for raw colour data whose pattern the header names, per CFA site for raw data with a pattern of another kind, per channel otherwise.<br>`per_channel` (Per channel): each channel by its own mean.<br>`per_cfa_colour` (Per CFA colour): red, green and blue of raw colour data each by its own mean, the two greens together; needs the flat's Bayer pattern.<br>`per_cfa_site` (Per CFA site): each of the four places of the 2 × 2 cell of raw colour data by its own mean; the pattern need not be known. |
| Trimmed share | `flat_trim` | Flat | real number from 0 to 49 % | `5` % | | The share of the flat's samples left out at each end before its mean is taken, so that dust shadows, dead columns, hot pixels and dark corners do not move it; 0 takes the plain mean. |
| Lowest flat value | `minimum_flat` | Flat | real number from 0.001 to 0.5 | `0.005` | | Samples where the scaled flat is below this value have no usable flat and become NaN, rather than being divided by almost nothing. |
| Input pedestal | `input_pedestal` | Pedestals | one of `none`, `keyword`, `literal` | `keyword` | | The pedestal subtracted from every light and master before anything else, in data numbers of 16 bits.<br>`none` (None): nothing is subtracted.<br>`keyword` (From keyword): each file's own header keyword (below), PEDESTAL by default; a file without it has none.<br>`literal` (Fixed): the value below, from every file. |
| Input value | `input_pedestal_value` | Pedestals | real number from 0 to 65535 DN | `0` DN | `input_pedestal` is `literal` | The pedestal subtracted from every file, in data numbers of 16 bits; used with a fixed input pedestal. |
| Output pedestal | `output_pedestal_mode` | Pedestals | one of `literal`, `automatic` | `literal` | | Added to every result and recorded as PEDESTAL, so that values below 0 (noise around a background near the bias) keep their values in integer files and in programs that cut them.<br>`literal` (Fixed): the value below for every frame.<br>`automatic` (Automatic): for each frame the least whole number of data numbers, at most 1000, that leaves no more than the share below under 0. |
| Output value | `output_pedestal` | Pedestals | real number from 0 to 65535 DN | `0` DN | `output_pedestal_mode` is `literal` | The pedestal added to every result, in data numbers of 16 bits; used with a fixed output pedestal. |
| Share below 0 | `automatic_pedestal_limit` | Pedestals | real number from 0 to 5 % | `0.01` % | `output_pedestal_mode` is `automatic` | The share of a frame's samples that the automatic output pedestal may leave below 0; used with an automatic output pedestal. |
| File format | `file_format` | Output | one of `input`, `fits`, `xisf` | `input` | | The format of the results; the name of each is the light's with the suffix and the format's extension.<br>`input` (As the light): FITS or XISF as the light is; lights of other formats give FITS.<br>`fits` (FITS): always FITS.<br>`xisf` (XISF): always XISF. |
| Sample format | `sample_format` | Output | one of `float32`, `uint16`, `uint32` | `float32` | | How the results store their samples. Floating point keeps values below 0 and above 1; the integer formats limit them to 0 to 1, NaN becoming 0.<br>`float32` (32-bit float): keeps every value; for further processing.<br>`uint16` (16-bit integer): half the size; values below 0 are cut, so an output pedestal is advised.<br>`uint32` (32-bit unsigned integer): values below 0 are cut, so an output pedestal is advised. |
| Limit to 0 to 1 | `clip` | Output | `true` or `false` | `true` | | Cuts the results to 0 to 1 also in floating point. Off, they keep their values, so that noise below 0 does not raise the mean of a dark background. |
| Existing results | `overwrite` | Output | one of `skip`, `replace`, `fail` | `skip` | | What becomes of a light whose result is in the output folder already. A light itself is never replaced.<br>`skip` (Skip): keeps the result and calibrates the others, so that a second run does the lights that failed or were added.<br>`replace` (Replace): writes the result again.<br>`fail` (Fail): reports the light as failed. |
| Overscan | `overscan` | Overscan | text of at most 200 bytes | empty | | For sensors with covered (overscan) areas: the image area as x,y,width,height, then for each of up to four regions source &gt; target, separated by semicolons. The median of each source is subtracted from its target, then the frames are cut to the image area. Masters of the image area's size count as corrected already. Empty for none.<br>Examples: `8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000` |
| Detect data numbers | `detect_data_numbers` | Checks | `true` or `false` | `true` | | Takes a file whose samples are in data numbers (0 to 65535) rather than in 0 to 1 back to 0 to 1, and says so in the frame's warnings. |
| Skip empty frames | `skip_empty_frames` | Checks | `true` or `false` | `true` | | Leaves out a light with no finite sample other than 0 and writes no result for it. |
| Measure the noise | `measure_noise` | Checks | `true` or `false` | `true` | | Measures the noise of each channel of every result and records it as NOISE00, NOISE01, ... |
| Stop at a failure | `stop_on_error` | Checks | `true` or `false` | `false` | | Stops at the first light that fails; the lights after it are not started. Off, the other lights are calibrated. |
| On | `cosmetic_correction` | Cosmetic Correction | `true` or `false` | `false` | | Replaces the defective pixels of each light within the run, as Cosmetic Correction does with the same settings: after the bias, the dark, the flat and a fixed output pedestal, before an automatic pedestal is chosen, the noise measured and the results limited to 0 to 1. Its sources are the master dark, the defect map and the defect list, and what it finds in each light. |
| From the master dark | `cosmetic_from_dark` | Cosmetic Correction | `true` or `false` | `true` | `cosmetic_correction` is `true` | Takes the hot and cold pixels and defective columns of the master dark, as the run loaded it, when a master dark is given. |
| Dark hot limit | `cosmetic_dark_hot_sigma` | Cosmetic Correction | real number from 0 to 200 σ | `20` σ | `cosmetic_from_dark` is `true`, and `cosmetic_correction` is `true` | Pixels of the master dark more than this many noise units above the median of their neighbours are hot; 0 leaves the test out. |
| Dark cold limit | `cosmetic_dark_cold_sigma` | Cosmetic Correction | real number from 0 to 200 σ | `20` σ | `cosmetic_from_dark` is `true`, and `cosmetic_correction` is `true` | Pixels of the master dark more than this many noise units below it are cold; 0 leaves the test out. |
| Hottest share | `cosmetic_dark_hot_share` | Cosmetic Correction | real number from 0 to 5 % | `0` % | `cosmetic_from_dark` is `true`, and `cosmetic_correction` is `true` | The share of the pixels of the master dark that are hot in any case, the hottest first; 0 for none. |
| Coldest share | `cosmetic_dark_cold_share` | Cosmetic Correction | real number from 0 to 5 % | `0` % | `cosmetic_from_dark` is `true`, and `cosmetic_correction` is `true` | The share of the pixels of the master dark that are cold in any case, the coldest first; 0 for none. |
| Column limit | `cosmetic_dark_column_sigma` | Cosmetic Correction | real number from 0 to 50 σ | `5` σ | `cosmetic_from_dark` is `true`, and `cosmetic_correction` is `true` | Columns of the master dark more than this many robust deviations from the others are defective in their whole height; 0 for none. |
| Find defects in each light | `cosmetic_detect` | Cosmetic Correction | `true` or `false` | `true` | `cosmetic_correction` is `true` | Finds pixels in each calibrated light that are far above or below their neighbours and sharper than a star, such as hot pixels and cosmic-ray hits. |
| Find defects that recur in the lights | `cosmetic_series` | Cosmetic Correction | `true` or `false` | `true` | `cosmetic_correction` is `true` | Averages the calibrated lights, each against its own noise, and finds the pixels that stand above or below their neighbours at the same place in nine lights of ten: hot pixels too faint to be told from a star in one light. They are replaced in every light. Calibrates the lights once more before; needs at least 8 lights, with fewer it finds nothing and says so. |
| Hot limit | `cosmetic_hot_sigma` | Cosmetic Correction | real number from 2 to 50 σ | `5` σ | (`cosmetic_detect` is `true`, or `cosmetic_series` is `true`), and `cosmetic_correction` is `true` | Pixels more than this many noise units above the median of their neighbours, and too sharp for a star, are hot. |
| Cold limit | `cosmetic_cold_sigma` | Cosmetic Correction | real number from 2 to 50 σ | `5` σ | (`cosmetic_detect` is `true`, or `cosmetic_series` is `true`), and `cosmetic_correction` is `true` | Pixels more than this many noise units below the median of their neighbours, and below the darker quarter of the pixels around, are cold. |
| Sharpest stars | `cosmetic_star_fwhm` | Cosmetic Correction | real number from 0 to 5 px | `0` px | `cosmetic_correction` is `true` | The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a defect, and hot pixels of the sources that lie in such a star keep their values. Automatic (0) measures the stars of each light and takes 0.8 × their median FWHM, at most 2 px; 1 px with fewer than 10 stars; for raw colour lights 2 px where defects are found with Look at the other colours, else 1 px. A value set by hand from 0.5 px on gets a warning where it lies above the stars' width. |
| Look at the other colours | `cosmetic_cfa_star_test` | Cosmetic Correction | `true` or `false` | `true` | (`cosmetic_detect` is `true`, or `cosmetic_series` is `true`), and `cosmetic_correction` is `true` | In raw colour lights a pixel is kept as part of a star when the pixels of the other colours next to it carry the star's light on both axes; a hot pixel lights none of them. |
| Neighbours | `cosmetic_neighbours` | Cosmetic Correction | one of `automatic`, `adjacent`, `cfa` | `automatic` | `cosmetic_correction` is `true` | The pixels a defect is compared with and replaced by the median of.<br>`automatic` (Automatic): of the same colour for a raw colour light whose header names its Bayer pattern, adjacent otherwise.<br>`adjacent` (Adjacent): the eight adjacent pixels.<br>`cfa` (Same colour): the eight pixels of the same colour, two pixels away, for raw colour lights. |
| Find defects in each light | `detect_defects` | Defects | `true` or `false` | `false` | `cosmetic_correction` is `false` | Finds pixels in each calibrated light that are far above or below their neighbours and sharper than a star, such as hot pixels and cosmic-ray hits, and replaces them by the median of their neighbours. |
| Hot limit | `hot_sigma` | Defects | real number from 2 to 50 σ | `5` σ | `cosmetic_correction` is `false` | Pixels more than this many noise units above the median of their neighbours, and too sharp for a star, are hot; used when defects are found in the lights. |
| Cold limit | `cold_sigma` | Defects | real number from 2 to 50 σ | `5` σ | `cosmetic_correction` is `false` | Pixels more than this many noise units below the median of their neighbours are cold; used when defects are found in the lights. |
| Sharpest stars | `star_fwhm` | Defects | real number from 0 to 5 px | `0` px | `cosmetic_correction` is `false` | The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a defect, and hot pixels of the defect map that lie in such a star keep their values. Automatic (0) chooses it for each light as in the cosmetic correction; otherwise from 0.5 px. |

<!-- END GENERATED PARAMETERS calibration -->

## Method

## Calibrating frames

<!-- MOVED FROM docs/architecture.md 3313-3512 -->

A raw frame is the bias, plus the dark current, which grows with the exposure time, plus the light
multiplied by the flat field (vignetting, dust, the sensitivity of each pixel) (Howell, chapter 4;
R. Berry and J. Burnell, The Handbook of Astronomical Image Processing, 2nd edition, 2005; the
error budget of each step follows R. A. Newberry, "Signal-to-noise considerations for sky-subtracted
CCD data", PASP 103, 1991). `CalibrationMasters` (`starbench/calibration.h`,
`engine/src/frames/calibration.cpp`) loads the masters once and calibrates one frame;
`calibrate_frames` calibrates a list of files with it. Each sample is calibrated in double precision
and rounded once:

    result = (s x raw - p - B - k x D) / (F / mean(F)) + pedestal

with every master already freed of its own input pedestal (below), and

| Masters and options (`dark_scaling`) | B | D | k |
|---|---|---|---|
| bias only | bias | 0 | - |
| dark (contains the bias), `none` | 0 | dark | 1 |
| dark with `dark_includes_bias = false`, `none` | bias | dark | 1 |
| dark and bias, `automatic` (default), dark fits the light | bias | dark - bias | 1 |
| dark and bias, `automatic` (default), dark does not fit | bias | dark - bias | fitted per frame |
| dark and bias, `optimise` | bias | dark - bias | fitted per frame |
| dark with `dark_includes_bias = false`, `optimise` | bias (if given) | dark | fitted per frame |
| dark without bias, `optimise` | 0 | dark | 1 (nothing separates the dark current) |
| dark, `exposure_time` | bias | dark - bias | t_light / t_dark |
| dark with `dark_includes_bias = false`, `exposure_time` | bias | dark | t_light / t_dark |

The dark times t come from DARKTIME, else DIT, else EXPTIME or EXPOSURE where no TEXPTIME marks a
total of several exposures (`dark_scaling_time`), of the light and of the dark (DARKTIME is the
time the sensor collected dark current, longer than the exposure for a shutter that reads out
slowly); the HISTORY entry says whether dark times or exposures were used. Scaling
by them without them, without a master dark, or with a dark that contains the bias but no master
bias, is an error. A bias given with an unscaled dark that contains it is not used (a warning says
so); a dark without the bias and no bias, or a flat without bias or dark, are warnings too.

**Dark optimisation** (`optimise`) fits k to each light: the k that leaves the least noise of
the dark current in it. When the masters are loaded, the dark current D (the dark less its
pedestal, and less the bias where the dark contains it) is read in a window: the whole frame, or
with `dark_optimisation_window` w > 0 the central square of w pixels (the whole frame where it is
smaller). Per channel, the samples of D above median + t x 1.4826 MAD, t =
`dark_optimisation_threshold` (3; 0 to 10), are the samples of strong dark current, the hot and
warm pixels; the limit is applied over the whole frame for the neighbours and within the window
for the samples measured. Each measured sample keeps the median of its 8 neighbours that are not
of strong dark current and finite (at 1 pixel, or at 2 pixels, the same colour, where a master
records a CFA pattern), if it has at least 3 of them, and its residual d = D - that median. Where
masters of one channel record no pattern, the samples are also measured at 2 pixels, for the
lights that record one: a light is always measured against neighbours of its own colour. Where
masters record a pattern, they decide for every light, also one that records another pattern or
none (the light's own warning names a pattern that differs).

A plain slope of the light on D over these samples lets every star, nebula and gradient under
them enter with its full signal, and moves from frame to frame with the field: on a synthetic
night of 10 frames of one factor 0.72 with moving stars, a nebula and a gradient
(`dark_optimisation_test.cpp`) it ranges from 0.68 to 0.86, and a bright star core on each of 40
of the strongest hot pixels takes it to 1.5. k is therefore measured on the small-scale part of
both. For each light, the residual r of (light - B) at each measured sample is the light less the
median of the same neighbours, so that sky, gradient, nebula, the wings of stars and the
vignetting drop out, as the dark current of a hot pixel does not. Samples whose neighbours in the
light spread (largest less smallest) more than 3 times as widely as at the median sample are in a
star and left out (all are kept if fewer than 16 remain). The fit of r = a + k d starts from the
weighted median of the slopes (r - median r) / (d - median d), weighted by |d - median d| but
none by more than 5 % of the sum (the weights above a cap are lowered to it), so that the strong
dark current decides and neither a minority of outliers nor one sample of much stronger dark
current with a star or a cosmic ray on it moves it (20 samples d = 1 ... 19 and 1000 with r = d
but 2000 on the last: 2.01 with the plain weights, 1 with the cap), with a the
median of r - k d. Only the samples whose d differs from median d give a slope, and no cap can
keep each of fewer than 20 slopes at 5 %: with fewer than 20 such samples the factor is too
uncertain (16 samples of which one alone has stronger dark current, or 20 of which 18 share one d
and 2 another, would each give whatever the contaminated few say, without a residual). Then k and
a are fitted by least squares over the samples whose residual
r - a - k d lies within 3 x 1.4826 MAD of the residuals, again until the samples kept no longer
change (at most 50 rounds), which leaves out a star core on a hot pixel. k is at least 0, one
factor for all channels. Its standard error is the larger of sqrt(Σ e² / (n - 2) / Σ (d - d̄)²)
over the n samples kept and sqrt(Σ ((d - d̄) e / (1 - h))²) / Σ (d - d̄)², h = 1 / n + (d - d̄)² /
Σ (d - d̄)² the leverage of a sample (HC3 of J. G. MacKinnon and H. White, Journal of
Econometrics 29, 1985, 305): a slope that a few samples of much stronger dark current decide has
about the error of the slope without them, not the small one their leverage gives. A sample whose
leaving out leaves the others less than 1e-9 of Σ (d - d̄)² (h = 1 within rounding) decides the
slope alone: its error is then undetermined, never 0, and the factor too uncertain. On the
synthetic night k lies within 0.3 % of 0.72 in every frame (standard error 0.0013 to 0.0015, the
leverage adding up to 10 % to the classic error); on frames without stars it agrees with the
plain slope within their errors. The
comparison is made on the light less the bias, before the flat divides it, where the dark is
subtracted: the factor is the one for the dark as it is subtracted, and the vignetting of the sky
drops out with the neighbours.

With fewer than 16 measured samples (a dark without warm pixels, or very few), k is the plain
least-squares slope of (light - B) on D over every sample of the window, with an intercept,
k = Σ (D - D̄)(L - L̄) / Σ (D - D̄)², at least 0 (none where D has no spread there); the
HISTORY says so ("optimised over all n samples, m above the threshold: too few to measure on
their own"). A factor whose standard error exceeds both 5 % of it and 0.025 (which keeps a well measured
factor near 0) is too uncertain, and so is one without the support of its samples, whose error is
then not known (NaN): with the neighbours fewer than 20 usable samples whose d differs from the
median, over every sample of the window fewer than 3 samples finite in the light or no spread of
D, and in both one sample that alone gives D its spread. The dark is then
subtracted as it is (k = 1, `dark_scaling` none), and the frame's warning gives the factor and
its error, or the number of usable samples and which of the two reasons holds: too few usable
samples, or a dark current that varies too little among them (no spread at all, at most one
sample that differs from the median or that alone gives the spread, or, from 20 usable samples
on, fewer than 20 that differ), and, where the exposure times
of light and dark differ or one is missing, that the
dark current subtracted is then wrong by their ratio. The HISTORY entry gives k with its error
and the samples the fit used of those measured ("scaled by 0.721338 +- 0.0013 (optimised over
2990 of 3081 samples)"; "all n samples" only where every sample of the window was finite in the
light), or for a factor without support the reason and the samples usable ("not scaled: the
optimised factor 2 is too uncertain: the dark current varies too little among the usable samples
(16 of 16 samples usable)"); `FrameCalibration::dark_scale_error` holds the error, which the
command line, the window's console and table, Python and the assistants' tool report beside the
factor. The
residuals are computed in blocks on the threads, each sample from its inputs alone, and the
medians and sums run in the order of the samples, so that k does not depend on the threads.
Without a master bias a dark that contains the bias is subtracted as it is (k = 1), and its
HISTORY says why. Per frame the fit holds at most 58 bytes per measured sample at once (the
working copy, d and r, the slopes of the start and the copy of their weights the cap sorts, and
marks; the residuals and ranges of the neighbours are freed before, the slopes after the start;
`optimisation_frame_size`), which the memory budget counts.

**Automatic** (`automatic`, the default; Automatic, Always and Never in the Calibration window,
the command line, Python and the assistants' tool) decides per light: a master dark that fits it
is subtracted as it is, one that does not is optimised as above. Whether it fits is
`CalibrationOptions::dark_fits` where the caller knows it (a run of preprocessing gives the
`DarkMatch` of the assignment of masters for each group of lights), else `dark_fits_light` of the
headers by the same rules: the exposures agree within 1 % of the longer, and neither the
temperatures (more than 1 °C) nor the gains are known to differ. For a dark that fits the factor
is measured all the same and not applied (`FrameCalibration::measured_dark_scale` and its error);
where it differs clearly from 1 (`dark_scale_differs_clearly`: more than three standard errors and
more than 0.1 from 1) a warning names it, since the dark then fits by its header only. Three
standard errors keep the scatter of the measurement from raising it (about one light in 370 of a
dark that truly fits); 0.1 keeps a factor measured so well that a few per cent are significant from
raising it, since the dark current changes by about a tenth within the degree of temperature by
which darks are taken as fitting. A fitting dark goes through the same subtraction as one scaled
by 1 (bias + 1 x (dark - bias)), which differs from Never's subtraction of the dark in the last
bit of a sample at most.

**Overscan.** `overscan` (text form `x,y,w,h; x,y,w,h > x,y,w,h; ...`, empty for none;
`parse_overscan`) names the image rectangle and one to four regions, each a source rectangle of
the sensor's overscan and a target rectangle; targets must not overlap. On every input of the raw
size, the light and each master, the median of each source (per channel, after the data-number
factor and the input pedestal) is subtracted from the samples of its target, and the image
rectangle is cut out; a master of the image rectangle's size is taken as it is. Cutting at an odd
column or row moves the CFA pattern, which BAYERPAT of the result then records. The HISTORY says
"subtracted overscan (region medians), cropped to w x h at x, y". Rectangles outside the frame are
a `ProcessError`.

**Pedestals** are counted in data numbers (DN) of 16 bits: 1 DN is 1/65535 on the scale of 0 to 1
(`pedestal_data_numbers`), as cameras and the FITS convention of a PEDESTAL keyword record them.

- *Input pedestal* (`input_pedestal`): every input, the light and each master, first loses its
  pedestal p. `keyword` (default) reads the absolute value of `input_pedestal_keyword` (PEDESTAL)
  of that file, a number or a text holding one; writers disagree on its sign, so the sign is
  ignored. `literal` subtracts `input_pedestal_value` DN from every input, `none` nothing. The
  keyword is removed from the result.
- *Files of earlier versions.* Earlier versions of Starbench wrote PEDESTAL in units of the samples
  (0 to 1), always with a comment saying "units of the samples". Such a keyword is subtracted as it
  is (a HISTORY entry says so); every other value is |v| DN, also a fraction of a DN such as 0.5,
  which other programs write.
- *Output pedestal* (`output_pedestal_mode`): `literal` adds `output_pedestal` DN (0) to every
  result. `automatic` chooses it per frame: with n finite results and k = floor(limit x n)
  (`automatic_pedestal_limit`, 1e-4, at most 0.05), if more than k results are below 0, the
  pedestal is ceil(-x_k x 65535) DN, x_k being the (k + 1)-th smallest result; else it is 0. It is
  the smallest whole number of DN that leaves at most k results below 0, found with a heap of k + 1
  values, and it is limited to 1000 DN (`maximum_automatic_pedestal`, a warning says so), so that
  a frame with a wrong master does not get a pedestal that hides the mistake. A pedestal above 0 is
  recorded as PEDESTAL in DN (a whole number as an integer), which the next calibration of the file
  takes off again.

**Values below 0.** `clip` (on) limits every result to 0 to 1 in the calibration, after the
output pedestal (an automatic pedestal is chosen before the limits); noise around a dark
background then loses its part below 0, which an output pedestal keeps. With `clip` off a 32-bit
floating-point result keeps values below 0 (its HISTORY says "values below 0 kept"), so that the
means stacking takes stay unbiased; the integer results (`CalibrationOutput::sample_format`
`uint16` or `uint32`) cannot, so their values are limited to 0 to 1 and NaN is stored as 0, which
their HISTORY says. `samples_below_zero` counts the results below 0 before any limit.

**Data numbers.** Some programs and cameras store floating-point data in DN (0 to 65535) instead of
0 to 1, and some 16-bit data in 32-bit integers without scaling. With `detect_data_numbers` (on) an
input is taken back to 0 to 1, with a warning and a HISTORY entry: a floating-point file (or an
image without a file) of which more than half the finite samples are above 1 is multiplied by
1/65535; a file of 32-bit integers whose samples all lie within 0 to 65535 (as loaded: within
±65535 / (2^32 - 1)) with one above 0 is multiplied by (2^32 - 1) / 65535. An input whose median is
still above 1 is an error. Lights and masters follow the same rule.

**The flat.** The master flat is free of bias and dark signal, or `master_flat_dark` (a master dark
of the flats' exposure, with the bias) is subtracted from it first; a flat-dark without a flat is an
error. It is scaled to a mean of 1 by the mean of its finite samples trimmed by `flat_trim` (0.05)
at each end: with n samples and t = floor(trim x n), the mean of the samples ranked t to n - t - 1,
which keeps dust shadows, hot pixels and the edges from moving it; `flat_trim = 0` is the plain
mean. The mean is taken per group (`flat_normalisation`):

| Choice | Groups |
|---|---|
| `per_channel` | each channel |
| `per_cfa_colour` | red, green (both green places of the 2 x 2 cell together) and blue of a single-channel flat of a colour filter array; needs its pattern |
| `per_cfa_site` | each of the four places of the 2 x 2 cell, whatever the pattern |
| `automatic` (default) | `per_channel` for several channels; else `per_cfa_colour` if the pattern is known, `per_cfa_site` if BAYERPAT is present but not a Bayer pattern of 2 x 2, `per_channel` without BAYERPAT |

Per CFA colour every filter keeps its level and the difference of sensitivity of the two greens
that the flat records is divided out, so the greens of a calibrated frame agree; per site the four
places are scaled apart and the greens keep any difference of the flat's illumination between
them. Frames are not demosaiced. Where the scaled flat is below `minimum_flat` (0.005) or not
finite, the result is NaN and counted.

<!-- MOVED FROM docs/architecture.md 3531-3566 -->

**Checks.** Sizes and channel counts of masters and frames must agree (`ProcessError`). Settings
that differ between a frame and a master are warnings in the frame's report: exposure (more than
1 %), temperature (CCD-TEMP or SET-TEMP, more than 1 degree), GAIN, OFFSET, XBINNING and YBINNING
against the dark (the exposure only if the dark is not scaled), gain, offset and binning against
the bias, binning against the flat; a light without exposure time where it is compared with the
dark is a warning. `combine_frames` compares every frame with the first in the same way. Further
warnings:

- *The bias subtracted twice or kept.* With a master bias of median m_B > 0 (after its pedestal)
  and a master dark of median m_D: a dark taken as containing the bias but with m_D - m_B < -m_B / 2
  holds no bias, so the bias (or, scaled, part of it) stays in the results; a dark taken as dark
  current only but with m_D > m_B / 2 contains the bias, which is then subtracted twice; a dark
  that contains the bias and is scaled but whose HISTORY says a master bias was subtracted already.
  In each frame with a bias subtracted, more than half of the finite results below
  pedestal - m_B / 2 asks whether the bias was subtracted twice.
- *Calibrated already*: a light whose HISTORY has an entry of this calibration.
- *A flat-dark given for a flat whose HISTORY says a master was subtracted from it.*
- *Empty frames.* A light whose finite samples are all 0, or which has none, is skipped with
  `skip_empty_frames` (on): its status is `skipped` and no result is written.

**Keywords.** The result keeps the input's keywords, ICC profile and HISTORY and gets HISTORY
entries that name the calibration, every master with its pedestal, the dark's factor and the kind
of times, the flat's choice and means ("flat means: red x, green y, blue z" per CFA colour), the
pedestals, the data-number factor, the defects and the limits. PEDESTAL (and the keyword of the
input pedestal) is removed and written anew for an output pedestal above 0, DEFHOT and its kin as
in "Defective pixels". With `measure_noise` (on) the noise of each channel c is written as NOISE00,
NOISE01, ... (two digits) in units of the samples (0 to 1), the old ones removed: the engine's
noise estimate from the multiresolution support ("Statistics"; `detail::noise_sigma`; J.-L.
Starck and F. Murtagh, "Automatic noise estimation from the multiresolution support", PASP 110,
1998), the standard deviation of the first detail layer of the à trous starlet transform where no
layer holds significant structure. It is
measured on the calibrated frame after defects and before the limits, without interpolation; for
a single-channel frame of a colour filter array on each of the four places of the 2 x 2 cell as
an image of its own, and the root mean square of the four is written, so that the pattern does not
count as noise. Integration (`integrate_frames`) reads these keywords for the weights and the noise
of its frames.

## Dark optimisation and flat limit

<!-- MOVED FROM docs/architecture.md 3514-3521 segments 1, 4 -->

[Siril's calibration guide][siril-cal] describes dark optimisation. [Henne, slide 11][henne-cal]
shows a threshold of 3 with a 1024-pixel window. Starbench uses 3 and the whole frame by
default. A minimum normalised flat of 0.005 bounds the reciprocal at 200. Samples below that
limit are invalid. The robust fit of k to the residuals against the neighbours is Starbench's.

## CFA pattern

<!-- MOVED FROM docs/architecture.md 3523-3529 -->

**The CFA pattern** (`starbench/colour_filter_array.h`, `read_cfa_pattern`) is that of the top left
pixel of the image as loaded, RGGB, BGGR, GRBG or GBRG. An XISF file's ColorFilterArray element of
2 x 2 comes first; else BAYERPAT, shifted by XBAYROFF and YBAYROFF (each taken modulo 2), and, for a
FITS file stored bottom up (ROWORDER = 'BOTTOM-UP', `ImageFileInfo::row_order`), by height - 1
rows, since its first row in the file is the last row of the image. A frame or master whose pattern
differs from the flat's is a warning, as is `per_cfa_colour` for a light without pattern. A result
whose pattern as loaded differs from its BAYERPAT gets BAYERPAT rewritten to it, without offsets.

## Overscan

<!-- MOVED FROM docs/preprocessing.md 90-104 -->

Set `calibration.overscan` to the image rectangle followed by up to four source and target
pairs. For example, `8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000` keeps 4000 columns after
subtracting the median of the first eight. Rectangles use x, y, width and height in raw
pixels starting at zero. The same text works with `combine --overscan` and Make Master.

Each input is corrected and cropped before master subtraction, scaling and rejection.
The cropped frames use temporary storage as 32-bit samples. A crop shifts the Bayer
pattern by its origin. Groups sharing a master must agree on the correction. The master
records it in `SBOVCNT` and successive `SBOV00`, `SBOV01` fields. A different requested
correction is rejected. For older masters, Calibration still uses the size of the image
rectangle to recognise a corrected frame. Keep the overscan setting for raw lights.

A camera raw file opens as the visible area of its sensor, without the masked borders. It never
counts as corrected already. Rectangles that reach into the masked borders lie outside the frame
and are refused.

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 3514-3521 segment 3 -->

For overscan see E. L. Radice, ImageCalibration (Pleiades Astrophoto,
generated 2023-02-21, https://pixinsight.com/doc/tools/ImageCalibration/ImageCalibration.html,
read 2026-12-11 in the copy of 2024-07-25 at https://web.archive.org).

<!-- LINK DEFINITIONS FROM docs/architecture.md 15160, 15161 -->

[siril-cal]: https://siril.readthedocs.io/en/latest/preprocessing/calibration.html
[henne-cal]: https://www.skypixels.at/downloads/PixInsight/Tagung_IX/THenne/Bildkalibrierung.pdf#page=11

## See also
