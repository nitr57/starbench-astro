<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Calibration

`calibration` · Menu: Preprocessing · Command: `starbench-cli calibrate` · GPU: CPU only

Every raw frame carries signals of the camera besides the light of the sky. Calibration subtracts the
offset of the electronics (bias) and the signal that heat makes in the sensor (dark current), and divides
by the unevenness of the light path (flat field: vignetting, dust, the sensitivity of each pixel). It
works with master frames that you have or make.

## When to use it

- You have light frames and masters, and want calibrated lights. It is the first step, before
  [Cosmetic Correction](cosmetic_correction.md), [Debayer](debayer.md) and
  [Star Alignment](star_alignment.md).
- [Preprocessing](preprocess.md) calibrates on its own as the first step of the whole way to a stack.
- Not for frames that are calibrated already. Calibration warns about those Starbench has calibrated.

**Which masters.** For the lights, best is a dark with their exposure, temperature and gain. Such a dark
contains the bias, so no master bias is needed. If a dark of another exposure or temperature contains the
bias, give a master bias too: without it the dark current cannot be told from the bias and is not fitted. A
dark that is free of the bias always needs the master bias, or the bias stays in the lights.

The flat must be free of its own bias and dark signal. Subtract a bias or a dark when you
[make it](masters.md), or give the master flat-dark, which Calibration subtracts from the flat. The master
bias and the master dark are subtracted from the lights only, never from the flat.

**Which dark optimisation:**

- **Automatic** suits most cases. It fits only a dark that does not match the light by its header.
- **Always** fits every dark.
- **Never** subtracts the dark as it is. With it, **Scale by dark time** trusts the exposure times
  instead of a measurement. That suits lights in which too little dark current shows to measure it.

**Limits and pedestal.** A dark background scatters around 0, and Limit to 0 to 1 cuts what lies below.
That raises the mean of a stack. An output pedestal, or switching the limit off with 32-bit
floating-point results, keeps these values.

## In the program

Process › Preprocessing › Calibration opens a window. On the left is the list of lights: Add Files..., Add
Folder..., Browse..., Add Open Images... and dropping files fill it. Lights are grouped by filter, exposure
and night, and each group shows whether the masters fit. On the right are the fields Master bias, Master dark,
Master flat and Master flat-dark:

- **Choose...** takes a file, a master used lately or an open image.
- **Make...** makes the master from raw frames; see [Masters](masters.md#in-the-program).
- A master dropped on the list goes into its field if the field is empty.

The options stand below in sections. Four fields are not in the table of parameters: Keyword, which names
the header keyword of the input pedestal, Suffix, and Defect list and Defect map under Cosmetic Correction.
The section Defects shows only if settings of an earlier version have `detect_defects` on.

The line above the buttons says what the run will do, or what keeps it from starting. Without a master the
window needs a defect correction. Groups that cannot be calibrated, for example because of another size, are
left out. Results go into the output folder, into new images, or both. Afterwards the list shows for each
light the status, the result, the factor of the dark, the noise, the pedestals and any warnings.

The options are kept for the next time. Keep as Icon stores them with the lights, the masters and the folder
on the workspace.

## Frames and files

**Frames.** Lights and masters must have the same size and number of channels. A light that does not fit
fails with a message, and the others go on unless `stop_on_error` is set.

**Results.** Each is named after its light with the suffix `_calibrated`: `input.xisf` gives
`input_calibrated.xisf`. The run is refused before any light is read if a result would replace a light or
a master, or if two lights would give the same file. A result is written under a temporary name and
renamed when it is complete, so a cancelled run leaves no partial file.

**Header.** The result keeps the keywords, the colour profile and the HISTORY of the light, with these
changes:

- HISTORY names the masters that were applied, the factor of the dark, the means of the flat, the
  pedestals and the defects.
- PEDESTAL is removed, and so is another keyword from which a pedestal was read. PEDESTAL is written anew if
  an output pedestal was added, so that the next program can take it off.
- With `measure_noise` the noise of each channel is written as NOISE00, NOISE01 and so on. All frames but
  raw colour frames also get their PSF signal, as the keywords PSFFLX, PSFMFL, PSFMST, PSFNST and PSFSGN with the
  number of the channel, and PSFSGTYP; see [Frame weights](../methods/frame-weights.md). For raw colour
  frames Debayer writes it. [Integration](integration.md) reads these keywords for its weights.
- BAYERPAT is written anew if the pattern as loaded differs from it, for example after an odd crop. How
  the pattern is read stands under [Debayer](debayer.md#the-bayer-pattern).
- If defects were corrected, DEFHOT and DEFCOLD count the hot and cold pixels, and DEFNAN those without a
  valid neighbour, which became NaN.

## Parameters

<!-- BEGIN GENERATED PARAMETERS calibration -->

`starbench-cli preprocess --set calibration.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Contains the bias | `dark_includes_bias` | Dark | one of `automatic`, `yes`, `no` | `automatic` | | Whether the master dark still contains the bias, as a master made from plain dark frames does: it is then subtracted as it is, and a master bias is not needed. Without it the master dark holds the dark current only, and the master bias is subtracted as well.<br>`automatic` (Automatic): no where the dark's HISTORY says a master was subtracted when it was made; else, with a master bias, yes where the dark's median lies above half the bias's; else yes. The line below says what it gives.<br>`yes` (Yes): a dark made from plain dark frames, subtracted as it is.<br>`no` (No): the dark current only; the master bias is subtracted as well. |
| Dark optimisation | `dark_optimisation` | Dark | one of `automatic`, `always`, `never` | `automatic` | | Whether the dark current of the master dark is fitted to each light by a factor. Set to `never` by giving `scale_dark`, unless given.<br>`automatic` (Automatic): a dark that fits the lights by exposure, temperature and gain is subtracted as it is, one that does not fit is optimised. For a dark that fits, the factor is measured all the same if there is a master bias or the dark is free of the bias, and a warning names it where it lies more than three of its standard errors and more than 0.1 from 1: the dark then fits by its header only.<br>`always` (Always): for each light the factor that leaves the least noise of the dark current, measured on the pixels of strong dark current (warm and hot pixels), each less the median of its neighbours, so that stars, nebulae, gradients and vignetting do not move it; pixels in stars and outliers are left out. A factor whose uncertainty exceeds both 5 % of it and 0.025 is not used: the dark is then subtracted as it is, with a warning. It needs the dark current apart from the bias: a dark that contains the bias needs a master bias, without one it is subtracted as it is.<br>`never` (Never): subtracted as it is, or scaled by the dark time (below). |
| Strong dark current | `dark_optimisation_threshold` | Dark | real number from 0 to 10 σ | `3` σ | `dark_optimisation` is `automatic` or `always` | The pixels the optimisation measures: those whose dark current lies more than this many standard deviations above its median. |
| Optimisation square | `dark_optimisation_window` | Dark | whole number from 0 to 65536 px | `0` px | `dark_optimisation` is `automatic` or `always` | The side of the square in the middle of the frame that the optimisation measures, in pixels; 0 for the whole frame. |
| Scale by dark time | `scale_dark` | Dark | `true` or `false` | `false` | `dark_optimisation` is `never` | Scales the dark current by the ratio of the light's dark time to the dark's (DARKTIME, else the exposure of one frame: DIT, else EXPTIME or EXPOSURE where no TEXPTIME marks a total of several exposures), so that a dark of another exposure can be used. A light without one is left out. A dark that contains the bias needs a master bias for this. |
| Flat normalisation | `flat_normalisation` | Flat | one of `automatic`, `per_channel`, `per_cfa_colour`, `per_cfa_site` | `automatic` | | How the master flat is scaled to a mean of 1: each group of its samples is divided by its own trimmed mean.<br>`automatic` (Automatic): per CFA colour for raw colour data whose pattern the header or the XISF file names, per CFA site for raw data with a pattern of another kind, per channel otherwise.<br>`per_channel` (Per channel): each channel by its own mean.<br>`per_cfa_colour` (Per CFA colour): red, green and blue of raw colour data each by its own mean, the two greens together; needs the flat's Bayer pattern.<br>`per_cfa_site` (Per CFA site): each of the four places of the 2 × 2 cell of raw colour data by its own mean; the pattern need not be known. |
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
| Detect data numbers | `detect_data_numbers` | Checks | `true` or `false` | `true` | | Takes a file whose samples are in data numbers (0 to 65535) rather than in 0 to 1 back to 0 to 1, and says so in the frame's warnings. A master dark on the scale of another bit depth than the lights, such as 12 bits for 16, is taken to theirs. |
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
| Sharpest stars | `cosmetic_star_fwhm` | Cosmetic Correction | 0, or a real number from 0.5 to 5 px | `0` px | `cosmetic_correction` is `true` | The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a defect, and hot pixels of the sources that lie in such a star keep their values. Automatic (0) measures the stars of each light and takes 0.8 × their median FWHM, at most 2 px; 1 px with fewer than 10 stars; for raw colour lights 2 px where defects are found with Look at the other colours, else 1 px. A value set by hand from 0.5 px on gets a warning where it lies above the stars' width. |
| Look at the other colours | `cosmetic_cfa_star_test` | Cosmetic Correction | `true` or `false` | `true` | (`cosmetic_detect` is `true`, or `cosmetic_series` is `true`), and `cosmetic_correction` is `true` | In raw colour lights a pixel is kept as part of a star when the pixels of the other colours next to it carry the star's light on both axes; a hot pixel lights none of them. |
| Neighbours | `cosmetic_neighbours` | Cosmetic Correction | one of `automatic`, `adjacent`, `cfa` | `automatic` | `cosmetic_correction` is `true` | The pixels a defect is compared with and replaced by the median of.<br>`automatic` (Automatic): of the same colour for a raw colour light whose header names its Bayer pattern, adjacent otherwise.<br>`adjacent` (Adjacent): the eight adjacent pixels.<br>`cfa` (Same colour): the eight pixels of the same colour, two pixels away, for raw colour lights. |
| Find defects in each light | `detect_defects` | Defects | `true` or `false` | `false` | `cosmetic_correction` is `false` | Finds pixels in each calibrated light that are far above or below their neighbours and sharper than a star, such as hot pixels and cosmic-ray hits, and replaces them by the median of their neighbours. |
| Hot limit | `hot_sigma` | Defects | real number from 2 to 50 σ | `5` σ | `cosmetic_correction` is `false` | Pixels more than this many noise units above the median of their neighbours, and too sharp for a star, are hot; used when defects are found in the lights. |
| Cold limit | `cold_sigma` | Defects | real number from 2 to 50 σ | `5` σ | `cosmetic_correction` is `false` | Pixels more than this many noise units below the median of their neighbours, and below the darker quarter of the pixels around, are cold; used when defects are found in the lights. |
| Sharpest stars | `star_fwhm` | Defects | 0, or a real number from 0.5 to 5 px | `0` px | `cosmetic_correction` is `false` | The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a defect, and hot pixels of the defect map that lie in such a star keep their values. Automatic (0) chooses it for each light as in the cosmetic correction; otherwise from 0.5 px. |

<!-- END GENERATED PARAMETERS calibration -->

<!-- BEGIN GENERATED PREPROCESSING calibration -->

Preprocessing takes these settings otherwise. Where one has no effect and is not at its default,
the check of the run warns.

| Identifier | In Preprocessing |
|---|---|
| `file_format` | no effect; the file format of the run decides (`--format`) |
| `sample_format` | no effect; calibrated lights are always 32-bit floating point |
| `overwrite` | no effect; the run's choice for existing results decides (`--existing`) |
| `stop_on_error` | no effect; a frame that fails never stops the others |
| `cosmetic_correction` | no effect while Cosmetic Correction is on, whose settings decide |
| `detect_defects` | no effect while Cosmetic Correction is on, whose settings decide |

<!-- END GENERATED PREPROCESSING calibration -->

The ways to run Calibration differ in these points besides:

| | Window | `starbench-cli calibrate` | Preprocessing |
|---|---|---|---|
| `dark_includes_bias` | Automatic | yes; `--dark-without-bias` for no, `--detect-dark-bias` for automatic | Automatic |
| `dark_optimisation`, `scale_dark` | two controls | `--dark-scaling` with `automatic`, `optimise`, `exposure_time` or `none` | two settings |
| `flat_trim`, `automatic_pedestal_limit` | percent | shares of 1: 0.05 and 0.0001 | percent |
| `output_pedestal_mode` | Fixed, 0 | automatic, or 0 with `--no-clip` | automatic |
| `overwrite` | Skip | `--existing`; without it `fail` | see above |
| `file_format`, `sample_format`, `stop_on_error` | as set | options of their own | see above |
| `cosmetic_correction` | off | off; `--cosmetic`, and `--cosmetic-dark` for the master dark | the settings of [Cosmetic Correction](cosmetic_correction.md) |

The command line also has a defect map and defects that recur in the lights without the rest of the
cosmetic correction: `--defect-map`, `--detect-defects` and `--series-defects`. These, and the section
Defects of the window, work without the test of the other colours in raw colour frames.

## Method

The functions are those of `engine/src/frames/calibration.cpp`.

1. The order of the rows is settled for masters that do not record it (`settle_master_rows`). Each master
   is taken to 0 to 1, freed of its pedestal and corrected for the overscan (`apply_overscan`). The flat-dark is subtracted from the flat, whose means are taken (`means_of_flat`).
2. Each light goes through the same step, and the factor of the dark is found (`optimised_dark_scale`).
3. Bias and dark are subtracted, and the flat divides (`calibrate_row_scalar`).
4. Defective pixels are replaced, if asked for; then an automatic output pedestal is chosen and added.
5. Noise and PSF signal are measured (`frame_noise`), and the result is limited to 0 to 1 and written.

## Mathematics

| Symbol | Meaning |
|---|---|
| $X$ | A sample of an input as the file gives it |
| $s$, $a$, $O$ | Of this input: the factor for data numbers, the input pedestal, the level of the overscan |
| $L$, $B$, $D$, $F$ | The samples of light, bias, dark and flat at one pixel, after the step [Inputs](#inputs); $F$ less the flat-dark, if there is one |
| $B'$, $D'$ | The bias and the dark current that are subtracted |
| $k$, $\sigma_k$ | The factor of the dark current and its standard error |
| $f$ | The flat, scaled to a mean of 1 |
| $q$ | The output pedestal |
| $C$ | The calibrated sample |

### The calibrated sample

A raw frame is the bias, plus the dark current, which grows with the exposure time, plus the light, which
the flat field has multiplied. Solved for the light:

$$
C = \frac{L - B' - k D'}{f} + q
$$

Code: `engine/src/frames/calibration.cpp`, functions `calibrate_row_scalar` and `calibrate_frame`.
Source: [S1], chapter 4, and [S2]; the output pedestal $q$ is Starbench's choice: values below 0 keep
their values in files and programs that would cut them.

A missing master leaves its term out. What $B'$, $D'$ and $k$ are follows from the masters and from
`dark_includes_bias`, `dark_optimisation` and `scale_dark`:

| Masters | Choice | $B'$ | $D'$ | $k$ |
|---|---|---|---|---|
| Bias only | | $B$ | | |
| Dark that contains the bias | Never | 0 | $D$ | 1 |
| | Automatic or Always, with a master bias | $B$ | $D - B$ | fitted; 1 with Automatic if the dark fits |
| | Automatic or Always, without a master bias | 0 | $D$ | 1 |
| | Scale by dark time, needs a master bias | $B$ | $D - B$ | ratio of the times |
| Dark without the bias | Never | $B$ | $D$ | 1 |
| | Automatic or Always | $B$ | $D$ | fitted; 1 with Automatic if the dark fits |
| | Scale by dark time | $B$ | $D$ | ratio of the times |

The bias has to leave the dark before scaling, because it does not grow with time. In the last three rows
$B'$ is 0 if there is no master bias.

**Does the dark contain the bias?** With `automatic` the answer is no if the HISTORY of the dark says that
a master was subtracted. Otherwise, with a master bias whose median is above 0, the medians decide:

$$
\mathrm{med}(D) > \tfrac{1}{2} \mathrm{med}(B)
$$

Code: `engine/src/frames/calibration.cpp`, function `CalibrationMasters`.
Starbench's choice: the code gives no reason.

If this holds, the dark contains the bias. Without a master bias it is taken to contain it.

### Inputs

Every light and every master first goes through the same step:

$$
s X - a - O
$$

Code: `engine/src/frames/calibration.cpp`, function `apply_overscan`.
Source: [S3] for the overscan; the rest is Starbench's choice: programs disagree about the sign of a pedestal,
so it is ignored, and a fixed factor for data numbers keeps the zero point and the linearity.

**Data numbers, $s$.** Some programs store counts from 0 to 65535 instead of numbers from 0 to 1. With
`detect_data_numbers` a floating-point file of this kind gets $s = 1/65535$, by the rule under
[Value ranges](../methods/value-ranges.md#images-in-data-numbers). A file of 32-bit integers that all lie
in that range gets $s = (2^{32} - 1)/65535$. Otherwise, and with the switch off, $s = 1$. An input whose median
is still above 1 after that is an error.

The median does not show the unit of a master dark that is free of its bias, because it lies near 0 in either
unit. A floating-point bias, dark or flat-dark therefore also gets $s = 1/65535$ if more than one finite
sample in 10,000 lies above 2. From 0 to 1 no sample can lie there, whatever was subtracted, while in data
numbers the hot pixels and the noise reach it (`dark_level_factor` in
`engine/src/frames/calibration.cpp`).

**The scale of another bit depth.** Cameras of 12 or 14 bits give counts up to 4095 or 16,383. Some programs
store them as they are, others multiply them by 16 or 4, so that they fill 16 bits. If a dark comes from one
kind of program and the lights from the other, the dark is subtracted at a fraction or a multiple of its
strength. The level alone does not show it, but the hot pixels do. With $l_j$ and $d_j$ what hot pixel $j$ stands
out by from its neighbours in the light and in the dark, and $t_L$, $t_D$ the exposures, their strength is

$$
q = \frac{t_D}{t_L} \thinspace \mathrm{median}_j \thinspace \frac{l_j}{d_j}
$$

The dark is multiplied by $k$, one of 4, 16, 64 or their inverses, if all of this holds:

- $\lvert q / k - 1 \rvert \le 0.15$, with a standard error of at most 5 % of $q$ from at least 50 hot pixels.
- The samples of the smaller scale reach no higher than its bit depth does: at most $1/k$ in the dark, or $k$ in
  the light if $k$ is below 1.
- The median of the dark times $k$ is at most 1.1 times that of the light, both less their pedestal: a light
  holds all that its dark holds.
- Both headers give the same exposure (within 1 %), temperature (within 1 °C) and gain. A dark 12 °C warmer or a
  gain 12 dB higher would also give a factor of 4, and the exposure of a master can be the total of its frames.

If a setting is missing or the exposures differ, a warning says what was found and the dark stays as it is. So it
does if only the third condition fails. There is no warning if a setting is not certain and the third condition
fails as well, or if the hot pixels are as strong in the light as in the dark in spite of the exposures.

The lights with the settings of the dark are asked first, then those with uncertain ones, at most five of each,
until one tells. A light of another temperature or gain, or one that shows too few hot pixels, tells nothing.

A master bias mostly comes from the same program. If the dark contains the bias, the levels tell: the bias is
multiplied with the dark if it lies at most 5 % higher than the dark did and less than 2, 4 or 8 times below it,
half a step for a $k$ of 4, 16 or 64 or the inverse. If it fits neither the old nor the new level of the dark, or
if the dark contains no bias, it stays as it is, with a warning. A flat-dark and a flat are not examined. A flat
from which such a bias or dark was subtracted stays wrong: make it again with one on its own scale. With an
overscan correction nothing is examined if the masters are cropped already.

Code: `engine/src/frames/calibration.cpp`, type `BitDepthCheck`;
`engine/src/frames/master_row_order.cpp`, function `hot_pixel_strength`.
Starbench's choice: the hot pixels decide, and the limits are its own. The tolerance allows for the dark
current, which changes by about 12 % with 1 °C.

**Order of the rows.** A light and its masters must lie the same way up. A FITS file says with `ROWORDER`
which row it stores first, and is read as it says. Some programs write masters without it. Such a master is
then turned if the hot pixels of the master dark lie in the light only that way. The light is looked at where
each strong hot pixel of the dark lies, and where it would lie with the rows turned round. At both places the
difference of the sample from its neighbours is compared with that of the sample 8 columns beside it. Without hot
pixels there, each is the larger one as often as the other. With $n_+$ of $n$ pairs one way and $n_-$ the other,
each of the two orders gets

$$
z = \frac{\lvert n_+ - n_- \rvert}{\sqrt{n}}, \qquad n = n_+ + n_- \ge 50
$$

The order with $z \ge 6$ counts if the other one has less than half of it.

Code: `engine/src/frames/master_row_order.cpp`, function `row_order_by_hot_pixels`.
Source: [S4] for the sign test; the places compared and the limits are Starbench's choice: for each question, chance
alone gets to 6 once in 500 million cases. At most 5 hot pixels of a column count, because the samples of a
column have its pattern in common.

If the first light does not tell, the next one is looked at, up to five, each by itself and all so far together.
For that, the differences of each place are added up over the lights, each in units of the typical one of its
light. So a hot pixel counts once however many lights there are, and what they have in common elsewhere, such as
the pattern of the sensor, decides nothing. If the signs do not tell, the same is asked of the differences without
their signs, for a defect map with as many cold pixels as hot ones.

The bias, the flat-dark, the flat and the defect map follow the dark if they do not record their order either.
Without such a dark, or if it does not tell, the hot pixels of a defect map decide. If they do not tell either,
those files are read in the order in which the first light is stored: a program that does not know the keyword
combines the rows as they come. A warning names every file that is read from the bottom up, and so does the HISTORY
of the results for the masters (`settle_row_orders` in `engine/src/frames/master_row_order.cpp`).

Only FITS files are turned. A TIFF file has the order in its orientation, and a master that is open in the program
is taken as it is shown. If a file without `ROWORDER` is turned that should not be, write it once with
`starbench-cli convert`: that reads it from the top and records the order.

The combination of [masters](masters.md) and [Cosmetic Correction](cosmetic_correction.md) go by the same rule.
But the frames of Cosmetic Correction are mostly calibrated already. Hot pixels can then be holes, where too much
was subtracted, have more noise than their neighbours, or less, where they were repaired before. So there only the
differences without their signs are compared, over up to 20 frames. Places further off than those beside them
decide. Closer ones, which were repaired, do only after the last frame and if neither order has $z \ge 3$ of the
others. They show how the master was used before, which can have been the wrong way up, so a warning says so. What differs between the top and the
bottom of the image, as more noise towards a bright horizon, does not count, because each pair lies in one row.

Calibrated frames are mostly written from the top, whatever the order of the raw ones was. So if their hot pixels
do not show, as under a very bright sky, a warning says that the order of the master stays open.

With an overscan correction a raw light and a master that is cropped already differ in size. Then only the
order in which the light is stored is left.

**Input pedestal, $a$.** Pedestals are counted in data numbers of 16 bits (DN); 1 DN is $1/65535$. With
`keyword` the value of the keyword, PEDESTAL by default, counts without its sign, as DN. If its comment
says "units of the samples", as in files of earlier versions of Starbench, the value is subtracted as it
is. With `literal` it is `input_pedestal_value`, with `none` 0.

#### Overscan

Some sensors have covered columns or rows that see no light. Their level is the offset of the electronics
during this exposure. `overscan` gives the image rectangle and one to four regions, each as source >
target. All rectangles are x, y, width and height in raw pixels from 0. For example,
`8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000` keeps 4000 columns after subtracting the level of the first
eight.

$O$ is the median of the finite samples of the source, for each channel, in every pixel of its target.
Targets must not overlap. The frame is then cut to the image rectangle.

A master or light that has the size of the image rectangle already counts as corrected, unless it is a camera
raw file. A master that records another correction in its header is refused.

### The factor of the dark

**Does the dark fit?** With `automatic` a dark fits a light if the exposures differ by at most 1 % of the
longer, the temperatures by at most 1 °C and the gains not at all. A temperature or gain that is not
recorded counts as fitting, a missing exposure does not. Preprocessing decides it for each group.

**Fitted.** The fit looks at pixels of strong dark current and compares each with its neighbours, in the
dark and in the light. Sky, nebulae and gradients drop out, and what remains grows with the dark current.
[Robust line fit](../methods/robust-line-fit.md#start-by-a-weighted-median-slope) has the formulas for $k$
and $\sigma_k$, with $x$ from $D'$ and $y$ from $L - B'$. `dark_optimisation_threshold` says which pixels
are strong, `dark_optimisation_window` where they are looked for. All channels share one factor.

The factor is too uncertain if

$$
\sigma_k > \max(0.05 \thinspace k, 0.025)
$$

Code: `engine/src/frames/calibration.cpp`, function `calibrate_frame`.
Starbench's choice: the second limit keeps a well measured factor near 0.

or if fewer than 20 of the pixels differ in their dark current, or if one pixel alone decides the factor.
Then $k = 1$, and a warning says so.

A strong pixel needs at least three neighbours that are not strong. With fewer than 16 such pixels
all pixels of the square are fitted instead, without the comparison with their neighbours. Three of
them are then enough, if their dark current differs.

**A dark that fits** is measured all the same if a master bias is given or the dark is free of the bias. The
factor is not applied. A warning names it if

$$
\lvert k - 1 \rvert > \max(3 \sigma_k, 0.1)
$$

Code: `engine/src/frames/calibration.cpp`, function `dark_scale_differs_clearly`.
Starbench's choice: three standard errors are passed by chance in about one light of 370, and the dark
current changes by about a tenth within the degree by which darks count as fitting.

The dark then fits by its header only: look at the temperature of the dark, or choose Always.

**Scaled by dark time.** With $t_L$ and $t_D$ the times of light and dark:

$$
k = \frac{t_L}{t_D}
$$

Code: `engine/src/frames/calibration.cpp`, function `calibrate_frame`;
`engine/src/frames/acquisition.cpp`, function `acquisition_settings`.
Source: [S1], chapter 4, and [S2].

A time is DARKTIME, else DIT, else EXPTIME or EXPOSURE where no TEXPTIME marks a total of several
exposures. A light without a time fails, and with a dark without one every light does.

### The flat

$F$ is the master flat less the flat-dark, if there is one. Neither $B$ nor $D$ is taken off it. It is divided
by its own mean, so that the level of the light stays:

$$
f = \frac{F}{\bar{F}_g}, \qquad
\bar{F}_g = \frac{1}{n - 2t} \sum_{j=t}^{n-t-1} F_{(j)}, \qquad t = \lfloor \tau n \rfloor
$$

Code: `engine/src/frames/calibration.cpp`, functions `means_of_flat` and `calibrate_frame`.
Source: [S1], chapter 4, and [S2] for the mean of 1; the trimming is Starbench's choice: dust shadows, dead
columns, hot pixels and dark corners do not move the mean.

$F_{(0)}$ to $F_{(n-1)}$ are the finite samples of a group $g$ in rising order. $\tau$ is `flat_trim`
divided by 100. `flat_normalisation` chooses the groups:

| Value | Groups | Effect |
|---|---|---|
| `per_channel` | each channel | |
| `per_cfa_colour` | red, green and blue of a raw colour flat | every colour keeps its level; a difference between the two greens is divided out |
| `per_cfa_site` | each of the four places of the 2 × 2 cell | the two greens keep a difference of the light between them |

`automatic` takes `per_channel` for several channels. For one channel it takes `per_cfa_colour` if the
Bayer pattern is known, `per_cfa_site` if BAYERPAT names something else, and `per_channel` without it.

A group whose mean is not above 0 is an error. Where $f$ is below `minimum_flat`, $C$ is NaN. With 0.005 no
sample is multiplied by more than 200.

### The automatic output pedestal

It is the smallest whole number of DN that leaves only a small share of the samples below 0. With
$x_0 \le x_1 \le \dots$ the $n$ finite samples of the result in rising order and $\lambda$ =
`automatic_pedestal_limit` divided by 100:

$$
q = \frac{\min \left( \lceil -65535 \thinspace x_m \rceil, 1000 \right)}{65535}, \qquad
m = \lfloor \lambda n \rfloor
$$

Code: `engine/src/frames/calibration.cpp`, function `calibrate_frame`.
Starbench's choice: at most 1000 DN, so that a frame with a wrong master does not get a pedestal that
hides the mistake.

If at most $m$ samples lie below 0, $q$ is 0. With `literal`, $q$ is `output_pedestal` divided by 65535.

### Defective pixels and noise

With `cosmetic_correction` the run does the work of [Cosmetic Correction](cosmetic_correction.md#mathematics)
on each light, before an automatic pedestal is chosen. A dead pixel then does not raise the pedestal. The
parameters are those of that page with `cosmetic_` before their names.

The noise is measured before the limit to 0 to 1; see
[Noise estimation](../methods/noise-estimation.md#from-the-multiresolution-support).

### How close the results come

On made-up frames a sky with vignetting of more than 15 % is flat within 1 % after calibration
(`tests/calibration_test.cpp`), and the fitted $k$ is right within 1 % on each of ten lights with moving stars
and a nebula (`tests/dark_optimisation_test.cpp`).

## Edge cases, NaN and colour

- **NaN** in the light, or in an applied master at that pixel, gives NaN.
- **An infinite value** in the light, or in an applied master at that pixel, gives NaN, with and without
  `clip`. So does a result too large for a 32-bit floating-point number. The means and medians leave NaN
  and infinite values out.
- **Empty lights**, whose finite samples are all 0, are skipped with `skip_empty_frames`.
- **Values below 0 and above 1** are cut by `clip`. Without it a floating-point file keeps them. Integer
  formats always cut them and store NaN as 0.
- **Differing settings** give a warning: exposure, temperature, gain, offset and binning against the dark
  (the exposure only if the dark is not scaled), gain, offset and binning against the bias, binning against
  the flat, and the Bayer pattern.
- **A bias subtracted twice or not at all** gives a warning when the medians of bias and dark contradict
  the choice, or when more than half of a result lies below 0 by more than half the level of the bias. So
  does a dark free of the bias without a master bias.
- **A master bias that is not needed** gives a warning: the dark contains the bias, and Dark optimisation is
  Never without Scale by dark time.
- **A flat with neither a master bias nor a master dark** gives a warning: it then divides the bias of the
  lights too, and part of the vignetting stays.
- **A flat that still holds its own bias** looks more even than the light path is, so it corrects too
  little. A warning comes where the HISTORY of the flat says that Starbench combined it and names nothing
  that was subtracted, you give no flat-dark, and the bias is taken off the lights. A flat that another
  program made is not noticed.
- **A flat-dark for a flat that had a master subtracted**, by its HISTORY, gives a warning.
- **Colour.** Raw colour frames are not interpolated. Channels are calibrated each by itself, with one
  factor of the dark for all.

## GPU

Calibration has no GPU path. The result is the same bit for bit for every number of threads and every
memory budget (`tests/calibration_test.cpp`, `tests/calibration_cosmetic_test.cpp`).

## From the command line and Python

- `starbench-cli calibrate calibrated input.xisf --bias bias.xisf --dark dark.xisf --flat flat.xisf` writes
  `input_calibrated.xisf` into the folder `calibrated`; see [Command line](../cli.md). The exit code is 3
  if some lights were not calibrated. Skipped lights and results that were kept do not count.
- `starbench.calibrate_frames(["input.xisf"], "calibrated", master_dark="dark.xisf", master_flat="flat.xisf")`
  does the same and returns a report; see [Python](../python.md). Its output pedestal too is automatic, and 0
  with `clip=False`, unless you give `pedestal`.

The MCP server has the tool `calibrate_frames`; see [Assistants](../user/assistants.md).

## Sources

- [S1] S. B. Howell, "Handbook of CCD Astronomy", 2nd edition, Cambridge University Press 2006, chapter 4.
  Used for: the model of a raw frame and its correction.
- [S2] R. Berry and J. Burnell, "The Handbook of Astronomical Image Processing", 2nd edition,
  Willmann-Bell 2005. Used for: the same.
- [S3] E. L. Radice, ImageCalibration, cited in full in the next sentence. For overscan see E. L. Radice,
  ImageCalibration (Pleiades Astrophoto, generated 2023-02-21,
  https://pixinsight.com/doc/tools/ImageCalibration/ImageCalibration.html, read 2026-12-11 in the copy of
  2024-07-25 at https://web.archive.org). Used for: the overscan.
- [S4] W. J. Dixon and A. M. Mood, "The statistical sign test", Journal of the American Statistical
  Association 41 (1946), 557-566. Used for: the order of the rows of a master that does not record it.
- T. Henne, "Bildkalibrierung und Datenreduktion" (2019), [slide 11][henne-cal], shows a threshold
  of 3 with a 1024-pixel window. Starbench uses 3 and the whole frame by default.
- The place of the cosmetic correction within the run follows Siril (Team free-astro, GPL-3.0-or-later,
  `src/core/preprocess.c` of https://gitlab.com/free-astro/siril) and Seti Astro Suite Pro (F. Marek,
  GPL-3.0, `stacking_suite.py` of https://github.com/setiastro/setiastrosuitepro), both read 2026-12-11.

[henne-cal]: https://www.skypixels.at/downloads/PixInsight/Tagung_IX/THenne/Bildkalibrierung.pdf#page=11

## See also

- [Masters](masters.md), which makes the masters
- [Cosmetic Correction](cosmetic_correction.md) and [Debayer](debayer.md), the next steps
- [Preprocessing](preprocess.md), which runs all steps
