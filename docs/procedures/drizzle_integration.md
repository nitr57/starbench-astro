<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Drizzle Integration

`drizzle_integration` · Menu: Preprocessing · Command: `starbench-cli drizzle` · GPU: the first result can be combined on a device, bit-equal; the rest on the CPU

Drizzle Integration combines the frames of a registration onto a finer grid, without interpolating
them. Every pixel of a frame is shrunk to a drop and falls onto the output pixels it covers. Stars that
were too small for the pixels of the camera come out smaller than in a normal stack.

## When to use it

- Use it when the stars are undersampled, that is, too small for the pixels.
  [Star Alignment](star_alignment.md) warns of it when the median FWHM of the stars of the reference
  is below 1.6 pixels.
- The frames must be dithered: the telescope moved by a few pixels between them, so that the pixels fall
  on different places of the sky. Without dithers drizzle has nothing to gain.
- You need many frames. At `scale` 2 four output pixels share the light of one frame pixel, so each of
  them gets fewer drops than a pixel of a normal stack gets samples.
- For well-sampled stars or few frames [Integration](integration.md) is the better choice. It also has
  local normalisation, large-scale rejection, the median and rejection maps, which drizzle has not.
- [Preprocessing](preprocess.md) can run it after Integration. It is switched off in every preset.

Which settings to choose:

- **Scale and drop shrink.** Start with the defaults and look at the weight map and the warnings. If
  output pixels stay empty or the weight map is very uneven, take a lower `scale` or a larger
  `drop_shrink`. With many frames try a smaller `drop_shrink`, which keeps more of the resolution.
- **The drop.** `square` is right for most frames. `gaussian` is smoother and helps with few frames.
  `circular` is round like the Gaussian and has a sharp edge like the square. `point` spreads nothing,
  so it keeps the most resolution, but it needs many dithered frames and a scale near 1.
- **Rejection.** If the cores of stars are rejected, raise `rejection_tolerance`. If trails or
  cosmic-ray hits remain, lower it.
- **Weights and normalisation** as for Integration; see
  [Which weight to take](../methods/frame-weights.md#which-weight-to-take) and
  [Which normalisation to take](../methods/normalisation-model.md#which-normalisation-to-take).

## In the program

Process › Preprocessing › Drizzle Integration opens the window.

**The frames** come from a registration record, the file `registration.json` that Star Alignment
writes when its **Destination** is set to Frames and record or Record only. Choose it with
**Choose...** or drop it on the window. **Use last Star Alignment** takes the last run of the Star
Alignment window instead, as long as that window is open. If no output file is named, it also sets
the box to New images. Frames cannot be added one by one.

The list shows for every frame its stars, their FWHM, the residual of its registration and what the
record says of it. The tick in the column Use says whether it takes part. Frames that were not
registered start without a tick. [Frame Review](frame_review.md) opens on the same frames; it is
switched off after Use last Star Alignment.

**The options.** An option that the other choices do not need is switched off. Two fields stand only in
this window: the **Keyword** of the weights and the **Weight-map file**. If the latter is empty, the map
is written beside the output, with `_weights` added to its name.

**Where the result goes.** A box chooses:

- **Files**, the setting at first: the result is written to the **Output file**, FITS or XISF, and
  with `open_result` it is opened as well. An existing file is replaced only with `overwrite`, and the
  record and its frames never.
- **New images:** the result and the weight map open as new, unsaved images.
- **Files and new images** does both.

**Running.** **Drizzle** is switched off as long as something is missing, and the line below the
options says what: no record or one that cannot be read, no frame ticked, the keyword is missing, the
weight formula or another field is not valid, the output or weight-map file cannot be used as it is
named, or both are the same file. While it runs, the window shows the progress and **Cancel**; closing
the window asks whether to cancel. A cancelled run writes nothing.

Afterwards the list shows the weight and the rejected share of every frame, or why it was left out. The
console has the same with the empty pixels and the warnings.

There is no preview, since the command works on files. The window keeps its options for the next time.
Keep as Icon stores them with the record, the ticks, the keyword, the file names and the choice where
the result goes on the workspace.

## Frames and files

**Frames.** Drizzle reads the frames as they were before the registration, not the registered
copies. It looks for each at the path in the
[registration record](../formats/registration-record.md), and for a relative path also from the
folder of the record. All must have the kind and the size of the reference, or of the first usable
frame if the reference cannot be used. These frames are left out, with the reason in the report:

- frames that were not registered or that the registration left out
- a file that is missing, cannot be read or has another size than the record says
- a file of another size or number of channels than the reference, or a mosaic among debayered frames
- a distortion that cannot be inverted
- frames that weigh [too little](../methods/frame-weights.md#the-least-weight) or, with
  `weight_overshoot` at `leave_out`, too much

**Raw frames of a colour camera** need no debayering. A frame of one channel with a Bayer pattern in
its header is drizzled straight from the mosaic: every sample goes into the channel of its filter, and
the result has red, green and blue. Each frame's own pattern is used. Other colour filter arrays are
refused.

**Channels aligned by themselves.** If Star Alignment found a transformation for each colour, each
colour is drizzled with its own.

**Results.** The result is a 32-bit floating-point image, `scale` times as wide and high as the
reference. The weight map has the same size and says how much reached each output pixel; see
[The drops and the result](#the-drops-and-the-result).

**Header.** The result starts from the header of the reference frame:

- The astrometric solution and the pixel size are carried over to the finer grid.
- BAYERPAT, XBAYROFF and YBAYROFF are removed.
- The keywords of [Flux Calibration](../processes/flux_calibration.md) are removed, as by Integration, and
  the report says so.
- NCOMBINE, the exposure, the times of the observation and the keywords that start with CAREA are
  written as by [Integration](integration.md#frames-and-files).
- There are no keywords NOISE00 and so on. The noise of neighbouring output pixels is not independent,
  since a drop falls onto several of them.
- HISTORY names the grid, the drop, the methods and their limits.
- If the reference could not be used, because it is missing, not registered, not ticked or does not
  fit, the header is that of the frame the others were normalised to, without an astrometric solution.
  Its pixel size and pixel scale are first brought to the pixels of the reference, as
  [Star Alignment](star_alignment.md#frames-and-files) does it. A reference left out only
  for its weight still gives its header and solution. If the reference was an open image, it is the
  header the record keeps of it. A warning says so.

Code: `engine/src/frames/drizzle.cpp`, functions `find_recorded_frame`, `drizzle_frames` and `history`.

**The area all frames cover** is found and used as in Integration, and the weight map is cropped with
the result. The idea of the share is from [S5]; see [Common area](common_area.md).

## Parameters

<!-- BEGIN GENERATED PARAMETERS drizzle_integration -->

`starbench-cli preprocess --set drizzle_integration.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Scale | `scale` | Drizzle | real number from 1 to 4 × | `2` × | | Output pixels per reference pixel along each side: 2 doubles the width and the height. Finer grids need more frames, dithered between them. |
| Drop shrink | `drop_shrink` | Drizzle | real number from 0.1 to 1 | `0.8` | | The side of a drop as a share of a frame pixel's side. Smaller drops keep more of the resolution and leave holes when there are too few frames. |
| Drop | `kernel` | Drizzle | one of `square`, `gaussian`, `circular`, `point` | `square` | | The shape of the drops.<br>`square` (Square): the pixel's square, shrunk; the area it shares with each output pixel, exactly.<br>`gaussian` (Gaussian): a round drop of the square's spread: smoother, for few frames.<br>`circular` (Circular): a disc of the square's area; the area it shares with each output pixel, exactly: round, without the square's corners.<br>`point` (Point): each sample into the output pixel of its centre: for many frames at a scale close to 1. |
| Output | `normalisation` | Normalisation | one of `additive_with_scaling`, `additive`, `multiplicative`, `multiplicative_with_scaling`, `none` | `additive_with_scaling` | | How the frames are brought to the level of the reference frame for the combination.<br>`additive_with_scaling` (Additive with scaling): the median is moved to the reference frame's and the spread scaled to it: a sky that changes over the night.<br>`additive` (Additive): the median is moved to the reference frame's.<br>`multiplicative` (Multiplicative): each frame is scaled by the ratio of the medians; for flats.<br>`multiplicative_with_scaling` (Multiplicative with scaling): each frame is scaled by the ratio of the medians and by the ratio of the spreads.<br>`none` (None): the samples as they are. |
| For rejection | `rejection_normalisation` | Normalisation | one of `additive_with_scaling`, `additive`, `multiplicative`, `multiplicative_with_scaling`, `none` | `additive_with_scaling` | | How the frames are brought to the level of the reference frame before the rejection judges their samples.<br>`additive_with_scaling` (Additive with scaling): the median is moved to the reference frame's and the spread scaled to it: a sky that changes over the night.<br>`additive` (Additive): the median is moved to the reference frame's.<br>`multiplicative` (Multiplicative): each frame is scaled by the ratio of the medians; for flats.<br>`multiplicative_with_scaling` (Multiplicative with scaling): each frame is scaled by the ratio of the medians and by the ratio of the spreads.<br>`none` (None): the samples as they are. |
| Scale | `scale_estimator` | Normalisation | one of `mad`, `average_absolute_deviation`, `biweight_midvariance` | `mad` | | How the spread of each frame is measured for scaling, weights and noise.<br>`mad` (Median absolute deviation): robust; 1.4826 times the median of the deviations.<br>`average_absolute_deviation` (Average absolute deviation): the mean of the deviations from the median; less robust.<br>`biweight_midvariance` (Biweight midvariance): robust and efficient (Beers, Flynn and Gebhardt 1990). |
| Reference | `reference` | Normalisation | one of `record`, `best` | `record` | | The frame the others are brought to and weighed against.<br>`record` (Record's reference): the reference frame of the registration record.<br>`best` (Highest weight): the frame of the highest weight. |
| Method | `rejection` | Rejection | one of `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping`, `generalised_esd`, `none` | `winsorised_sigma_clipping` | | How samples that stand apart from the others of their pixel, such as satellite trails, cosmic-ray hits and hot pixels, are left out.<br>`winsorised_sigma_clipping` (Winsorised sigma clipping): as sigma clipping, the outliers first pulled in to the limits; best from about 10 frames.<br>`sigma_clipping` (Sigma clipping): leaves out samples beyond the limits around the median, in standard deviations, until none is left out.<br>`averaged_sigma_clipping` (Averaged sigma clipping): the spread from the noise of a sensor that counts photons, estimated on each image row from all its pixels; for few frames.<br>`sensor_noise_clipping` (Sensor noise model): the spread from the sensor's gain, read noise and scale noise, in each frame's own units and scaled to the noise measured on it; for frames whose normalisation brings their signal to one level, as local normalisation does.<br>`percentile_clipping` (Percentile clipping): leaves out samples further from the median than a share of it; for very few frames.<br>`min_max` (Min/max): leaves out the lowest and the highest samples of each pixel.<br>`robust_sigma_clipping` (Robust sigma clipping): sigma clipping with the median absolute deviation as the spread, as masters are combined; Preprocessing's automatic choice takes it for 6 to 9 lights.<br>`robust_winsorised_sigma_clipping` (Robust winsorised sigma clipping): the winsorised clipping of masters, started from the median absolute deviation, with a centre and spread that outliers move less.<br>`linear_fit_clipping` (Linear fit clipping): a straight line fitted to the sorted samples, samples far from it left out; for many frames whose sky changes.<br>`generalised_esd` (Generalised extreme deviate): a statistical test that finds up to a share of outliers; for many frames.<br>`none` (None): every sample counts. |
| Low limit | `sigma_low` | Rejection | real number from 0.1 to 10 σ | `4` σ | `rejection` is `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` or `generalised_esd` | Samples further below the centre than this many standard deviations are left out. |
| High limit | `sigma_high` | Rejection | real number from 0.1 to 10 σ | `3` σ | `rejection` is `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` or `generalised_esd` | Samples further above the centre than this many standard deviations are left out. |
| Cutoff | `winsorisation_cutoff` | Rejection | 0, or a real number from 1 to 50 σ | `5` σ | `rejection` is `winsorised_sigma_clipping` | Samples further from the median than this many standard deviations are left out before the others are pulled in, so that they do not widen the spread. Use 0 for none or a value from 1 to 50. |
| Low fit limit | `linear_fit_low` | Rejection | real number from 0.1 to 20 σ | `5` σ | `rejection` is `linear_fit_clipping` | In the first result, samples further below the fitted line than this many spreads are left out. |
| High fit limit | `linear_fit_high` | Rejection | real number from 0.1 to 20 σ | `4` σ | `rejection` is `linear_fit_clipping` | In the first result, samples further above the fitted line than this many spreads are left out. |
| Outliers | `esd_outliers` | Rejection | real number from 0.01 to 1 | `0.3` | `rejection` is `generalised_esd` | The largest share of the samples of a pixel that may be outliers. |
| Significance | `esd_significance` | Rejection | real number from 0.001 to 0.5 | `0.05` | `rejection` is `generalised_esd` | The chance of taking a sample for an outlier that is none; lower leaves out fewer. |
| Low relaxation | `esd_low_relaxation` | Rejection | real number from 1 to 10 | `1` | `rejection` is `generalised_esd` | Samples below the mean are left out less readily by this factor; 1 treats both sides alike. |
| Lowest left out | `min_max_low` | Rejection | whole number from 0 to 100 | `1` | `rejection` is `min_max` | How many of the lowest samples of each pixel are left out. |
| Highest left out | `min_max_high` | Rejection | whole number from 0 to 100 | `1` | `rejection` is `min_max` | How many of the highest samples of each pixel are left out. |
| Low share | `percentile_low` | Rejection | real number from 0 to 1 | `0.2` | `rejection` is `percentile_clipping` | Samples below the median by more than this share of it are left out. |
| High share | `percentile_high` | Rejection | real number from 0 to 1 | `0.1` | `rejection` is `percentile_clipping` | Samples above the median by more than this share of it are left out. |
| Gain | `sensor_gain` | Rejection | real number from 0.01 to 100 e⁻/DN | `1` e⁻/DN | `rejection` is `sensor_noise_clipping` | Electrons per data number of the sensor, as the frames were taken. |
| Gain from the header | `sensor_gain_from_header` | Rejection | `true` or `false` | `false` | `rejection` is `sensor_noise_clipping` | Takes the gain from the headers of the frames (EGAIN); the gain above counts only if none has it. The read noise then counts at most as high as the noise measured on the frames allows. |
| Read noise | `sensor_read_noise` | Rejection | real number from 0 to 100 e⁻ | `10` e⁻ | `rejection` is `sensor_noise_clipping` | The read noise of the sensor in electrons. |
| Scale noise | `sensor_scale_noise` | Rejection | real number from 0 to 0.2 | `0` | `rejection` is `sensor_noise_clipping` | Noise in proportion to the signal, such as from flats, as a share of it; 0 for none. |
| Full scale | `sensor_full_scale` | Rejection | real number from 1 to 4294967295 DN | `65535` DN | `rejection` is `sensor_noise_clipping` | The data numbers of a sample of 1: 65535 for frames of 16 bits. |
| Reject | `clip` | Rejection | one of `both`, `low`, `high` | `both` | `rejection` is `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` or `generalised_esd` | On which side of the centre samples may be left out.<br>`both` (Low and high): samples below and above the centre.<br>`low` (Low only): only samples below the centre.<br>`high` (High only): only samples above the centre. |
| Range rejection | `range` | Rejection | one of `low`, `both`, `high`, `none` | `low` | | Leaves out samples at or beyond fixed values before anything else, such as the black of a frame's edge after registration or saturated stars.<br>`low` (Low): samples at or below the low value.<br>`both` (Low and high): samples at or below the low value and at or above the high value.<br>`high` (High): samples at or above the high value.<br>`none` (None): no samples. |
| Low value | `range_low` | Rejection | real number from 0 to 1 | `0` | `range` is `low` or `both` | Samples at or below this value are left out. |
| High value | `range_high` | Rejection | real number from 0 to 1 | `0.98` | `range` is `high` or `both` | Samples at or above this value are left out. |
| Tolerance | `rejection_tolerance` | Rejection | real number from 0 to 5 | `0.8` | `rejection` is `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` or `generalised_esd` | How far a sample may differ from the first result beyond its noise, as a share of what the first result's shape allows there: its change across the pixel plus its curvature times the stars' size. The cores of small stars and of stars that are sharper or softer in one frame than in the others stay; 0.8 allows for a FWHM that varies by 30 % from frame to frame. Groups of frames that the integration keeps, as on the two sides of a meridian flip, stay too. |
| Grow | `grow_rejection` | Rejection | `true` or `false` | `true` | `rejection` is `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` or `generalised_esd` | Also leaves out the neighbours of a rejected sample that differ by more than half the limits: the edges of trails and cosmic-ray hits. |
| From | `weights` | Weights | one of `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `stored`, `formula`, `keyword`, `none` | `noise` | | How much each frame counts in the average.<br>`noise` (Noise): the inverse of the frame's noise variance after scaling: the least noise in the result.<br>`snr` (Signal to noise): the square of the frame's scale over its noise.<br>`psf_signal` (PSF signal): the light of the stars inside their fitted profiles times how concentrated it is, over the noise and the spread of the background: frames through cloud or haze, with softer stars or more noise count less. Read from the header where calibration or debayering wrote it, else measured; where the frames name different profiles, those of another profile than the present one are measured anew.<br>`psf_snr` (PSF signal to noise): the light of the stars squared over the noise squared.<br>`exposure_time` (Exposure time): the exposure time of the header (TEXPTIME, else EXPTIME, else EXPOSURE).<br>`stored` (Stored weights): use channel weights or the SSWEIGHT keyword.<br>`formula` (Formula): compute a weight from frame measurements.<br>`keyword` (Keyword): the number in the header keyword named below.<br>`none` (None): every frame counts the same. |
| Weight formula | `weight_formula` | Weights | text of at most 512 bytes | `psf_signal / max(fwhm, 0.1)` | `weights` is `formula` | A non-negative weight per channel. Use fwhm, eccentricity, stars (detected candidates), background (or median), noise, exposure (seconds), psf_signal and snr (or psf_snr; PSF signal to noise). When a resumed stack lacks candidate counts for any light, stars counts fitted stars throughout that stack. Zero excludes the frame. Try the formula in Frame Review.<br>Examples: `psf_signal / max(fwhm, 0.1)`; `stars * (1 - eccentricity)`; `exposure` |
| Least weight | `minimum_weight` | Weights | real number from 0 to 0.99 | `0.005` | `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | Frames whose weight is below this share of the highest are left out. |
| Overshooting weights | `weight_overshoot` | Weights | one of `none`, `median`, `leave_out` | `none` | `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | What becomes of a frame whose weight lies far above the others' (beyond the limit below times the upper quartile of the weights; from four frames on): such a weight comes from a noise keyword that does not fit, other settings or a frame without sky rather than from a good frame, and would make one frame most of the result.<br>`none` (Kept): every weight counts as it is.<br>`median` (Median weight): the frame counts with the median weight of the frames.<br>`leave_out` (Left out): the frame is left out. |
| Overshoot above | `weight_overshoot_limit` | Weights | real number from 2 to 1000 × | `10` × | `weight_overshoot` is `median` or `leave_out`, and `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | The factor of the upper quartile of the weights above which a weight overshoots. |
| Weight map | `weight_map` | Output | `true` or `false` | `true` | | Writes the weight map beside the result: how much of the frames reached each output pixel, by their weights. |
| Crop to the area all frames cover | `crop_to_common_area` | Output | `true` or `false` | `false` | | Crops the result, and the weight map alike, to the largest upright rectangle where the share of the frames below has drops, with the astrometric solution moved along. Off, the whole result is written and records the area in its header; Crop's To the Area All Frames Cover takes it later, as a step that Undo takes back. |
| Frames for the area | `common_area_share` | Output | real number from 0.5 to 1 | `0.9` | | The share of the frames every pixel of the area all frames cover has data from, rounded to whole frames: 1 asks every frame, so that one frame far off shrinks the area; 0.9 lets a tenth of them miss a pixel. The area is found and recorded in the header either way; the samples do not change. |
| Open the result | `open_result` | Output | `true` or `false` | `true` | | Opens the drizzled image once it is written. |
| Replace files | `overwrite` | Output | `true` or `false` | `false` | | Replaces the output file and the weight map if they exist; without it the run does not start. |

<!-- END GENERATED PARAMETERS drizzle_integration -->

The window starts with the values of the table and then keeps every option as you last used it. The
other ways to run it differ from the table in these points:

| | `starbench-cli drizzle` | `starbench-cli preprocess` |
|---|---|---|
| `drop_shrink` | any value above 0 up to 1; also in Python | |
| `weights` | | `noise` in every preset, while Integration has `psf_signal`; the check of the plan notes that the two stacks are weighted differently. `keyword` is refused |
| `open_result` | not offered | no effect |
| `overwrite` | | no effect; the option `--existing` of the run decides |

Most options of the command are the identifier with hyphens, such as `--drop-shrink`. These are not:

| Identifier | `starbench-cli drizzle` |
|---|---|
| `clip` | `--no-clip-low`, `--no-clip-high` |
| `range`, `range_low`, `range_high` | `--range-low` and `--range-high`, each with a value or `off` |
| `winsorisation_cutoff` | `--cutoff` |
| `linear_fit_low`, `linear_fit_high` | `--fit-low`, `--fit-high` |
| `sensor_gain`, `sensor_read_noise`, `sensor_scale_noise`, `sensor_full_scale` | `--gain`, `--read-noise`, `--scale-noise`, `--full-scale` |
| `sensor_gain_from_header` | `--gain header` |
| `rejection_tolerance` | `--tolerance` |
| `grow_rejection` | `--no-grow` |
| `weight_overshoot_limit` | `--overshoot-limit` |
| `weight_map` | `--no-weight-map` |

Python takes the identifiers, except for `clip_low` and `clip_high` and a `range_low` and `range_high`
that can be `None`; it returns the images and has neither `open_result` nor `overwrite`. The command and
Python name the keyword of the weights by `--weight-keyword` and `weight_keyword`.

`rejection` offers the methods of Integration with the values each of them has there, at the same
defaults. The large-scale rejection is not offered.

The normalisation `local` is not offered, and the command and Python refuse it. Its data are made for
the registered frames on the grid of the reference, while drizzle works on the frames as they were
taken.

## Method

1. The frames of the record are found and checked (`find_recorded_frame`, `drizzle_frames`).
2. Median and scale of every frame are measured on sky that all frames see (`measure_common_sky`).
   If that sky gives any frame fewer than 1000 samples in a channel, all frames are measured without
   this limit. The noise comes from the header or is measured on the frame, in a mosaic always
   measured, for each colour (`measure_mosaic_noise`). Weights and normalisation follow as in
   Integration.
3. With a rejection and at least three frames, the frames are resampled onto the grid of the reference
   and integrated. This is the first result (`first_pass_samples`, `first_pass_options`).
4. Every frame is read again. Each sample is compared with the first result at its place, and outliers
   are left out (`reject_outliers`).
5. The drops of the remaining samples are added to the output grid with their weights (`drop_frame`).
6. The sums are divided by the weights, and the header is written (`drizzle_frames`).

Code: `engine/src/frames/drizzle.cpp`, functions `find_recorded_frame`, `measure_common_sky`,
`measure_mosaic_noise`, `first_pass_samples`, `first_pass_options`, `reject_outliers`, `drop_frame` and
`drizzle_frames`.

## Mathematics

The normalisation and the weights are described on the pages
[Normalisation model](../methods/normalisation-model.md) and
[Frame weights](../methods/frame-weights.md), with the same parameters as in
[Integration](integration.md#mathematics). The drops and the rejection of drizzle are described here.

| Symbol | Meaning |
|---|---|
| $z$ | Output pixels for one pixel of the reference along each side, `scale` |
| $p$ | Side of a drop in pixels of the frame, `drop_shrink` |
| $c$ | Centre of a pixel of a frame; that of the first pixel is at 0.5, 0.5 |
| $T$ | The map from a point of the frame to the output grid |
| $J$ | The matrix of the steps on the output grid for a step of one frame pixel to the right and one down, at $c$ |
| $j$ | Number of a sample, over all samples of all frames |
| $d_j$, $w_j$ | The sample after the normalisation for the result, and the weight of its frame |
| $a_j$ | How much the drop of the sample gives to an output pixel; for the square and the disc the share of the pixel it covers |
| $I$, $W$ | The value of an output pixel in the result and in the weight map |

### The output grid

The output has $z$ times the width and the height of the reference, rounded to whole pixels. The
record holds the map from the reference to the frame. Drizzle needs the opposite one, $M^{-1}$, and
stretches it:

$$
T(q) = z \thinspace M^{-1}(q)
$$

Code: `engine/src/frames/drizzle_geometry.h`, type `FrameToReference`;
`engine/src/frames/drizzle.cpp`, functions `output_point` and `output_side`.
Starbench's derivation: from the transformation of the record, solved for the point of the reference.

If the registration fitted a distortion, $M^{-1}$ includes
[the way back](../methods/distortion-spline.md#the-way-back).

### The drops and the result

Every output pixel is the weighted mean of the samples whose drops fall on it:

$$
I = \frac{\sum_j a_j w_j d_j}{W}, \qquad W = \sum_j a_j w_j
$$

Code: `engine/src/frames/drizzle.cpp`, functions `drop_frame` and `drizzle_frames`.
Source: [S1]; [S6], [S7] for a mosaic drizzled sample by sample, and [S7] for each frame's own
pattern and offsets; leaving out the factor of [S1] for the area of an output pixel, here $1 / z^2$,
is Starbench's choice: the result keeps the level of the samples, so a sky of 0.1 stays 0.1 at every
scale.

$W$ is the weight map. A frame whose weight equals that of the reference adds 1 where its drops cover
the whole output pixel. The noise of a pixel falls as $W$ grows, so an uneven map means uneven noise.
In a mosaic green has twice the samples and about twice the weight of red and blue. An output pixel
with $W = 0$ is empty: it is NaN in the result.

A drop covers about $(z p)^2$ output pixels if the frame has the scale of the reference. $N$ frames
of weight 1 therefore give an output pixel the weight $N p^2$ on average, and at a small $p$ chance
decides which pixels get little or nothing.

### The kernels

`kernel` chooses how a drop is spread. With the three spreading kernels the shares $a_j$ of a drop add
up to its area on the output grid, which is $\lvert \det J \rvert \thinspace p^2$ for an even map.

**`square`.** The four corners $c \pm p/2$ are mapped with $T$. $a_j$ is the area that the resulting
quadrilateral shares with the output pixel, computed exactly.

Code: `engine/src/frames/drizzle_geometry.h`, functions `for_each_overlap` and `quad_cell_overlap`.
Source: [S1] for the kernel; [S4] for the clipping of the quadrilateral to the pixel.

**`point`.** $a_j = 1$ for the output pixel that contains $T(c)$, and 0 for all others.

Code: `engine/src/frames/drizzle.cpp`, function `drop_frame`.
Starbench's choice: no spreading at all, for many well-dithered frames at a scale near 1.

`drop_shrink` has no effect on the point. Its weight map adds up the weights of the drops,
whatever their area.

**`gaussian`.** The drop is a round Gaussian in the pixels of the frame. For the centre of each output
pixel the offset $(u, v)$ from $c$ is found with $J^{-1}$, and

$$
a_j = \lvert \det J \rvert \thinspace p^2 \frac{g(u, v)}{\sum g}, \qquad
g(u, v) = e^{-(u^2 + v^2) / (2 \beta^2)}, \qquad \beta = \frac{p}{\sqrt{12}}
$$

Code: `engine/src/frames/drizzle.cpp`, functions `drop_frame` and `gaussian_map`.
Source: [S3] for a Gaussian as an option; its width is Starbench's choice: it has the second
moment of the square drop.

The sum runs over the output pixels whose centres lie within $3\beta$, also those beyond the edge of
the result. If there is none, the whole drop goes to the pixel that contains $T(c)$.

**`circular`.** The drop is a disc with the area of the square one, so its radius is

$$
r = \frac{p}{\sqrt{\pi}}
$$

Code: `engine/src/frames/drizzle.cpp`, function `drop_frame`;
`engine/src/frames/drizzle_geometry.h`, function `disc_polygon_overlap`.
Source: [S3] documents a round drop with a sharp edge, its top-hat kernel; the radius is Starbench's
choice: with it the disc covers as much as the square, so the weight map stays comparable.

$J$ makes an ellipse of the disc. $a_j$ is the area it shares with the output pixel, computed exactly.

### The first result

Drizzle has no stack of samples at an output pixel, so it cannot reject as Integration does. It compares
each sample with a first result, a normal stack at the size of the reference.

For it the frames are [resampled](../methods/interpolation.md) with Lanczos-3 and a ringing limit of
0.3. In a mosaic each missing colour is first filled with the mean of its samples among the eight
neighbours. The frames are integrated without weights, with the method and limits of `rejection`, in
the normalisation `rejection_normalisation`.

Code: `engine/src/frames/drizzle.cpp`, functions `first_pass_samples` and `first_pass_options`.
Source: [S2], [S3] for comparing with a robust first result; [S7] for an ordinary integration run
first; making it without weights is Starbench's
choice: resampling smooths the noise of a frame by an amount that depends on its shift, and a weight
measured on it would follow the shift.

### Which samples are rejected

| Symbol | Meaning |
|---|---|
| $x$ | The sample after the normalisation for the rejection |
| $F$ | The first result, read at the point of the reference that the centre of the sample shows |
| $\delta$ | The deviation $x - F$ |
| $\sigma$ | The noise of the frame times the factor of its normalisation for the rejection |
| $L$, $H$ | `sigma_low` and `sigma_high` |
| $t$ | `rejection_tolerance` |
| $R$, $C$ | How much the first result changes across the sample, and its curvature there |
| $S$ | The spread of the other samples that the first result kept there |
| $n$ | The fewest samples that any pixel of the first result read for $F$ kept |

A sample is rejected if $\delta > E_H$ or $-\delta > E_L$; a limit of 0 rejects nothing. The limits
are

$$
E_H = \max \left( H \sigma + q \thinspace t (R + C), \thinspace H S \right), \qquad
E_L = \max \left( L \sigma + q \thinspace t (R + C), \thinspace L S \right)
$$

Code: `engine/src/frames/drizzle.cpp`, function `reject_outliers`.
Source: [S2], [S3] for a limit of the noise plus a share of the change of the first result; $C$ and
$S$ are Starbench's choice: $C$ keeps stars that are sharper or softer in one frame than in the
others, $S$ keeps groups of frames that differ by more than their noise if the first result kept them,
such as those from the two sides of a meridian flip.

`sigma_low` and `sigma_high` limit this test whatever the method. With a method that has limits of its
own, such as percentile clipping, linear fit clipping or generalised ESD, those apply to the first
result only. With `clip` at `low` or `high`
only $E_L$ or only $E_H$ is tested.

$F$ is read with the [bicubic kernel](../methods/interpolation.md#the-kernels) from 4 × 4 pixels, as a
mean over those that have a value. If their weights add up to less than ¼, the sample is not judged
and stays. $R$ is the largest less the smallest of the pixels around the point. Some numbers differ
for mosaics, because their colours are sampled only at every other pixel:

| | Frames of one colour or debayered | Mosaics |
|---|---|---|
| Factor $q$ | 1 | 2 |
| Pixels for $R$ | the central 2 × 2 | all 4 × 4 |
| Least area $A_0$ | 1 | 4 |
| $b_1$ | $\sqrt{20}$ | $\sqrt{20} / 2$ |
| $b_2$ | 4 | 3 for green, 2 for red and blue |

**The curvature.** Where the seeing changes, a frame shows some stars sharper or softer than the first
result does. Their cores then differ from it without being outliers. The first result is strongly
curved there, so its curvature widens the limits.

A star whose variance differs by $\Delta$ from that in the first result differs
from it by $\Delta / 2$ times the Laplacian $\nabla^2 F$. The Laplacian is therefore multiplied by an
area $A$, after taking off what noise and the sample itself add to it:

$$
C = A \max \left( 0, \thinspace \lvert \nabla^2 F \rvert - \frac{b_1 \sigma}{\sqrt{n}}
- \frac{b_2 \lvert \delta \rvert}{\max(n, 2) - 1} \right), \qquad
A = \max \left( A_0, \left( \frac{\mathrm{FWHM}}{2 \sqrt{2 \ln 2}} \right)^2 \right)
$$

Code: `engine/src/frames/drizzle.cpp`, function `reject_outliers`;
`engine/src/frames/drizzle_rejection.h`, types `CurvatureScale` and `FrameLayout`, constants
`laplacian_noise`, `mono_own_curvature` and `mosaic_own_curvature`.
Starbench's derivation: the change of a Gaussian with its variance. $b_1$ is the noise of the five-point
Laplacian of independent values, halved for the filled colours of a mosaic. $b_2$ is the Laplacian that
one outlier makes in the first result: 4 times its height for a lone pixel. In a mosaic the four neighbours
are filled with a share of it, a quarter for green and a half for red and blue, which leaves 3 and 2 times.

FWHM is the median of the FWHM that the record gives for the frames drizzled; without any, $A = A_0$.
With this area the tolerance allows the variance of the stars to change by
$2 \thinspace q \thinspace t$ times itself, and by more where $A_0$ is the larger area. The default
therefore keeps the cores of stars whose FWHM varies by 30 % between frames.

$\nabla^2 F$ is the sum of the second differences of the first result along both axes, each interpolated
linearly to the point (`reject_outliers`). If one of the 4 × 4 pixels has no value, $C$ is 0.

**The spread.** $s$ is the standard deviation of the samples that the first result kept, read at the
point as $F$ is. $\delta'$ is the deviation of the sample from their mean. The share of the sample
itself is taken out:

$$
S^2 = \frac{(n - 1) s^2 - \delta'^2 \thinspace n / (n - 1)}{n - 2}
$$

Code: `engine/src/frames/drizzle_rejection.h`, function `spread_without`.
Starbench's derivation: the sum of the squares about the mean without one of its samples, so that a lone
outlier does not widen its own limit.

$S$ is 0 for $n < 3$ and where nothing is left but rounding.

An example from `tests/drizzle_test.cpp`: three frames hold 0.1, 0.1 and 0.19 at a point, the fourth has no
sample there, and the limits are 3. Taken out of the three samples, 0.19 leaves two without any spread and
is rejected. Taken out as one of four, it would leave a spread of 0.041 and so a high limit of 0.12, beyond
its own deviation of 0.06, and it would stay.

**Neighbours.** With `grow_rejection` the eight neighbours of a rejected sample go too if they lie
beyond half of their own limit on the same side.

Code: `engine/src/frames/drizzle.cpp`, function `reject_outliers`;
`engine/src/frames/drizzle_rejection.h`, constant `grow_share`.
Starbench's choice: these are the edges of trails and of cosmic-ray hits.

### How close it comes

`tests/drizzle_test.cpp` makes frames of known scenes and holds the result to these bounds:

- **Sharpness.** 16 dithered frames of stars with a FWHM of 0.94 pixels, at scale 2, are compared with
  a stack of the same frames resampled with Lanczos-3 onto the same grid. The FWHM is at least 3 %
  smaller and the peaks, for the same light, at least 4 % higher, as the median over the stars. The
  stars lie within 0.06 pixels of their true places. The light of the field, without a border of
  16 pixels of the result, is within 0.2 % of the true one.
- **Star cores.** In 24 frames with drops of 0.9 whose seeing varies by 20 % to both sides, at most
  0.2 % of the stars lose more than 5 % of the peak they have without rejection. The stars have a FWHM
  from 1.2 to 3 pixels, in mosaics of 1.5 and 2.5.
- **Outliers.** Of the hot pixels, cosmic-ray hits and pieces of trails that show without rejection, at
  more than 3 times the noise, at most 3 % still show with it in 32 frames, in mosaics 6 %. This holds
  away from stars, by more than two FWHM. On stars it is up to 30 % of the hot pixels and hits, in
  mosaics 60 %, since the limits are wide there.

## Edge cases, NaN and colour

- **Empty output pixels** are NaN with weight 0. A warning gives their share for every channel. They are
  not filled, because no frame measured them.
- **Samples that do not count:** NaN and infinite ones, those of the range rejection, and values so
  large that the sums could overflow. They leave no trace in the result, and the report counts them.
- **A sample at infinity** on the reference, as on the horizon of a projective transformation, is not
  judged and makes no drop.
- **Fewer than three frames:** the rejection is not applied, and a warning says so. The range
  rejection still is.
- **Two groups of frames** that differ, as before and after a meridian flip: what the first result
  keeps of both stays in the drizzled one.
- **Weights from the PSF signal** (`psf_signal`, `psf_snr`, and a formula that uses either) are errors
  for mosaics. Preprocessing then drizzles the debayered lights. After debayering with superpixel it
  does so as well.
- **Colour.** Every channel has its own statistics, weights and rejection.
- **Memory and disk.** The output and its weights are held in memory: at scale 2 with three channels
  that is 96 bytes for every pixel of the reference. For the rejection the resampled frames go to a
  temporary folder and are removed in every case. If the run takes open images or writes no files,
  they stay in memory as long as they fit into half of the memory budget.

**What stops the run.** Among the causes are:

- a record that cannot be read, or no frame that can be used
- a median of 0 or less with a multiplicative normalisation, or a frame without any spread with a
  normalisation that scales
- a missing keyword, exposure or stored weight that the weights need, a noise of 0 with the weights
  `noise` and `snr`, or weights from the PSF signal with a mosaic
- no frame that reaches the least weight

**The output file.** The window, the command and the MCP tool refuse an output or a weight map that is
the record or one of its frames, used or not. They compare the files on the disk, so another name of the
same file, such as one through a link, is refused too.
Preprocessing names the file itself, and Python writes none.

## GPU

A device combines the first result, with the kernel of [Integration](integration.md). The window, the MCP
tool and Preprocessing take the device of the Device menu, the command takes `--device`, and Python takes
`device`. The drops, the statistics and the comparison of the samples stay on the CPU, and with
`rejection` at `none` nothing is left for the device. The report says how many rows the device combined,
or why the CPU did. The image, the weight map and the counts are the same bit for bit
(`tests/drizzle_test.cpp`); see [GPU exactness](../methods/gpu-exactness.md#combining-frames).

On the CPU the result is the same bit for bit for every number of threads and every memory budget
(`tests/drizzle_test.cpp`).

Code: `engine/src/frames/drizzle.cpp`, function `drizzle_frames`; `app/src/drizzle_run.cpp`, function
`run_drizzle`; `engine/src/preprocessing/preprocessing_run.cpp`, function `drizzle`.

## From the command line and Python

- `starbench-cli register registered input_1.fits input_2.fits input_3.fits --record
  registration.json --transforms-only` writes the record into the folder `registered`, without
  registered frames.
- `starbench-cli drizzle output.xisf registered/registration.json --scale 2 --drop-shrink 0.8` drizzles
  them and writes the weight map as `output_weights.xisf`. An existing output is replaced only with
  `--overwrite`; see [Command line](../cli.md).
- `image, weights, report = starbench.drizzle_frames("registered/registration.json", scale=2)` returns
  the image, the weight map and a report with the state, weight and rejected samples of every frame,
  the empty pixels and the median weight; see [Python](../python.md).
- The MCP tool `drizzle_frames` takes a record and an output file and writes the same files.

## Sources

- [S1] A. S. Fruchter and R. N. Hook, "Drizzle: A Method for the Linear Reconstruction of Undersampled
  Images", PASP 114 (2002), 144. Used for: the method, the square drop, the weighted mean and the weight
  map.
- [S2] A. M. Koekemoer et al., "MultiDrizzle: An Integrated Pyraf Script for Registering, Cleaning and
  Combining Images", The 2002 HST Calibration Workshop, 337. Used for: finding outliers by a first
  result that is mapped back into every frame.
- [S3] The documentation of AstroDrizzle, Space Telescope Science Institute, its kernels and the step
  "driz_cr". Used for: a Gaussian and a round drop as options, and the form of the limit.
- [S4] I. E. Sutherland and G. W. Hodgman, "Reentrant polygon clipping", Communications of the ACM 17
  (1974), 32. Used for: the area a drop shares with an output pixel.
- [S5] Stacking Suite of Seti Astro Suite Pro, Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro. Used for: the idea of the share of the frames for the
  area they cover.
- [S6] Siril, named below. Used for: raw colour frames drizzled straight from their mosaic.
- [S7] Seti Astro Suite Pro, named below. Used for: the same, an ordinary integration run first for
  the rejection, and each frame's own pattern and offsets.

**Published method.** [Fruchter and Hook](https://arxiv.org/abs/astro-ph/9808087)
describe weighted reconstruction from dithered frames. [STScI's AstroDrizzle][astrodrizzle]
documents square, Gaussian and circular top-hat kernels and masks for cosmic rays.
Siril (team free-astro, GPL-3.0-or-later,
https://siril.org; its drizzle files are the BSD-3-Clause code of the Association of Universities
for Research in Astronomy) and Seti
Astro Suite Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro) were read. No code of either is used here.
As in both, raw colour frames are drizzled straight from their mosaic. As in Seti Astro Suite Pro,
an ordinary integration is run first for the rejection, and each frame is drizzled with its own
pattern and offsets. The exact square as the default, a Gaussian as an option and the weight map
beside the result are those of the published method.

[astrodrizzle]: https://drizzlepac.readthedocs.io/en/deployment/astrodrizzle.html

## See also

- [Star Alignment](star_alignment.md), which writes the registration record
- [Integration](integration.md), the normal stack
- [Frame Review](frame_review.md), to choose the frames
- [Common area](common_area.md) and [Crop](../processes/crop.md), to cut the edges afterwards
- [Preprocessing](preprocess.md), which runs all steps
