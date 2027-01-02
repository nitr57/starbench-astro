<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Integration

`integration` · Menu: Preprocessing · Command: `starbench-cli integrate` · GPU: bit-equal

Integration combines registered frames of one field into a single image, the stack. It brings the
frames to one level, leaves out samples that do not fit the others, such as satellite trails, and
averages the rest, so that the noise falls and faint light shows.

## When to use it

- Use it on calibrated and [registered](star_alignment.md) lights of one target and one filter, or on
  colour frames after debayering and registration.
- [Masters](masters.md) makes the masters of bias, dark and flat frames. It can subtract a master from
  every frame, which Integration cannot.
- [Drizzle Integration](drizzle_integration.md) is the choice for many dithered frames whose stars are
  too small for the pixels.
- [Preprocessing](preprocess.md) runs Integration by itself for every stack.

Which settings to choose:

- **The defaults** suit ten or more lights of one night. For fewer frames choose another rejection:
  [Which one to take](../methods/pixel-rejection.md#which-one-to-take) goes by their number.
- **Clouds or haze in some frames:** the weights `psf_signal`; see
  [Which weight to take](../methods/frame-weights.md#which-weight-to-take).
- **Gradients that differ from frame to frame:** run [Local Normalisation](local_normalisation.md)
  first and choose its data here. Other cases stand under
  [Which normalisation to take](../methods/normalisation-model.md#which-normalisation-to-take).
- **Faint edges of trails or clouds stay in the result:** `large_scale`, mostly `high`.
- **The combination** is `average` for a stack, because it has the least noise. `median` ignores the
  weights and is noisier. `maximum` shows what stands in single frames only, such as all the
  trails of a night, and `minimum` what every frame has.
- **Trying settings:** `region` with a rectangle is quicker than whole frames. The result is the same as
  in the whole run, except with large-scale rejection (see [Edge cases](#edge-cases-nan-and-colour)).

## In the program

Process › Preprocessing › Integration opens the window; chosen again, it brings the open window to the
front. At the left is the list of frames, at the right are the options.

**The list.** **Add Files...**, **Add Folder...** and **Browse...** add frames, or drop them on the
window. A folder is searched with its subfolders. **Add Open Images...** takes images that are open in
the program. The tick in the column Use says whether a frame takes part. The reference is written in
bold; **Set as Reference** marks another one, and at first it is the first frame.
[Frame Review](frame_review.md) opens on the same frames, and those it rejects are unticked here. It
is switched off while the list holds an open image.

**The options.** An option that the other choices do not need is switched off. Three fields stand only
in this window: the **Data folder** of the local normalisation data, the **Keyword** of the weights,
and the **Output folder**. The section Region restricts the run to a rectangle.

**Where the result goes.** The box beside Add Open Images... chooses:

- **New images**, the setting at first: the result and the rejection maps open as new, unsaved images.
- **Files:** they are written into the output folder as `Integration.fits`, `Rejection_low.fits` and
  `Rejection_high.fits`. Existing files are not replaced: if one of the files to be written is there
  already, the run ends with a message before it reads a frame. If one appears during the run, the run
  ends with a message when it writes, and the result is lost.
- **Files and new images** does both.

**Running.** **Integrate** is switched off as long as something is missing, and the line below the
options says what: no frame is in the list or ticked, the marked reference is not ticked, an open
image of the list was closed or is at work, the keyword or a folder is missing, local normalisation
data are chosen but for neither side, the weight formula or another field is not valid, or the low
value of the range rejection is not below the high one. While it runs, the window shows the progress
and **Cancel**; closing the window asks whether to cancel. A cancelled run leaves no file behind.

Afterwards the list shows weight, noise, scale and the share of samples rejected low and high for
every frame. For a frame that was left out it says so in place of the weight, with the reason in the
tooltip. The console has the same with the noise of the result, the area all frames cover, the device
and the warnings.

There is no preview, since the command works on files. The window keeps its options for the next time.
Keep as Icon stores them with the frames, the keyword, the data folder, the choice where the result
goes and the output folder on the workspace.

## Frames and files

**Frames.** All frames must have the same width, height and number of channels. FITS, XISF and the other
image files the program reads are accepted. One frame is enough to run; a rejection needs
[more](../methods/pixel-rejection.md#passes). The frames are read in strips of rows, as many as the
memory budget allows. Files that cannot be read row by row are first decoded into a temporary folder.

**The noise of each frame** is read from its keywords NOISE00, NOISE01 …, which Calibration and
Debayer write and Star Alignment carries over. Without them, and if the weights or the noise of an
average or a median need it, it is measured on the registered frame, where it
[reads too low](../methods/frame-weights.md#noise-and-spread), and the run gives a caution. It is
best to register frames that went through Calibration.

**Results.** The result is a 32-bit floating-point image. `rejection_maps` adds two images of the same
size that show where the rejection worked; see [Rejection maps](#rejection-maps). Look at them for a
trail that was only partly found, or for stars whose cores were rejected.

**Header.** The result starts from the header and the colour profile of the reference frame. What holds
for one frame only is replaced:

- NCOMBINE is the number of frames combined.
- EXPTIME and TEXPTIME are the total exposure, and DIT is the exposure of one frame if all have the
  same. If any frame gives no exposure, the result has none of these. EXPOSURE is removed. DARKTIME
  stays only if all frames have the same.
- DATE-OBS and the other keywords of the start come from the frame that was taken first, and DATE-END is
  the end of the last exposure. This needs a DATE-OBS with a time of day in every frame, and DATE-END
  also an exposure. Without it the start of the reference stays.
- NOISE00, NOISE01 … hold the [noise of the result](#noise-of-the-result), and MNOISE00, MNOISE01 … the
  noise measured on it. Both are left out if `evaluate_noise` is off.
- Weights stored in a frame, its PSF signal and mean times such as DATE-AVG are removed.
- The keywords of [Flux Calibration](../processes/flux_calibration.md) are removed, because their zero
  points hold for the reference frame alone. The report says so; calibrate the result instead.
- The astrometric solution follows the rule for
  [images made from images](../methods/world-coordinates.md#images-made-from-images). A rectangle
  smaller than the frame has none.
- CAREAX and the other keywords that start with CAREA record the area all frames cover.
- BAYERPAT of raw frames with a Bayer pattern names the colours of the result's pixels, also of a rectangle
  of the frames. Another pattern stays as the header has it.
- HISTORY names every method with its limits, the reference and the number of frames left out.

Calibration, Integration and Annotate read DIT before EXPTIME as the exposure of one frame when they
compare or name exposures. Only the weights take the total of a stack: `exposure_time`, and
`exposure` in a weight formula.

Code: `engine/src/frames/integration.cpp`, functions `integrate_frames`, `write_observation_keywords`
and `history`.
Source: [S1] for EXPTIME, TEXPTIME, DIT and the start and end of the observation; [S2] for DATE-END.

**The area all frames cover** is the largest upright rectangle in which at least the share
`common_area_share` of the frames has data at every pixel. It is found in every run and only recorded,
unless `crop_to_common_area` cuts the result and the maps to it. [Common area](common_area.md) describes
it. The idea of the share is from [S3].

## Parameters

<!-- BEGIN GENERATED PARAMETERS integration -->

`starbench-cli preprocess --set integration.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Method | `combination` | Combination | one of `average`, `median`, `minimum`, `maximum` | `average` | | How the samples of a pixel that are kept become one.<br>`average` (Average): the mean weighted by the frames' weights: the least noise.<br>`median` (Median): the middle sample, without weights: robust, but noisier.<br>`minimum` (Minimum): the lowest sample.<br>`maximum` (Maximum): the highest sample. |
| Output | `normalisation` | Normalisation | one of `additive_with_scaling`, `additive`, `multiplicative`, `multiplicative_with_scaling`, `local`, `none` | `additive_with_scaling` | | How the frames are brought to the level of the reference frame for the combination.<br>`additive_with_scaling` (Additive with scaling): the median is moved to the reference frame's and the spread scaled to it: a sky that changes over the night.<br>`additive` (Additive): the median is moved to the reference frame's.<br>`multiplicative` (Multiplicative): each frame is scaled by the ratio of the medians; for flats.<br>`multiplicative_with_scaling` (Multiplicative with scaling): each frame is scaled by the ratio of the medians and by the ratio of the spreads.<br>`local` (Local): each frame's local normalisation data, pixel by pixel; the data are taken from beside the frames unless a folder is chosen.<br>`none` (None): the samples as they are. |
| For rejection | `rejection_normalisation` | Normalisation | one of `additive_with_scaling`, `additive`, `multiplicative`, `multiplicative_with_scaling`, `local`, `none` | `additive_with_scaling` | | How the frames are brought to the level of the reference frame before the rejection judges their samples.<br>`additive_with_scaling` (Additive with scaling): the median is moved to the reference frame's and the spread scaled to it: a sky that changes over the night.<br>`additive` (Additive): the median is moved to the reference frame's.<br>`multiplicative` (Multiplicative): each frame is scaled by the ratio of the medians; for flats.<br>`multiplicative_with_scaling` (Multiplicative with scaling): each frame is scaled by the ratio of the medians and by the ratio of the spreads.<br>`local` (Local): each frame's local normalisation data, pixel by pixel; the data are taken from beside the frames unless a folder is chosen.<br>`none` (None): the samples as they are. |
| Scale | `scale_estimator` | Normalisation | one of `mad`, `average_absolute_deviation`, `biweight_midvariance` | `biweight_midvariance` | | How the spread of each frame is measured for scaling, weights and noise.<br>`mad` (Median absolute deviation): robust; 1.4826 times the median of the deviations.<br>`average_absolute_deviation` (Average absolute deviation): the mean of the deviations from the median; less robust.<br>`biweight_midvariance` (Biweight midvariance): robust and efficient (Beers, Flynn and Gebhardt 1990). |
| Reference | `reference` | Normalisation | one of `marked`, `best` | `marked` | | The frame the others are brought to and weighed against.<br>`marked` (Marked frame): the frame marked as the reference in the list.<br>`best` (Highest weight): the frame of the highest weight. |
| Data | `local_normalisation` | Local Normalisation | one of `none`, `beside`, `folder` | `none` | | Brings each frame to the reference of its local normalisation data pixel by pixel, gradients included, instead of by its median and scale alone. The data come from Local Normalisation.<br>`none` (None): the frames are normalised as chosen above.<br>`beside` (Beside the frames): the data file &lt;frame&gt;.sbnorm in each frame's folder.<br>`folder` (In a folder): the data files in the folder named below. |
| For rejection | `local_rejection` | Local Normalisation | `true` or `false` | `true` | `local_normalisation` is `beside` or `folder` | The rejection judges the samples normalised locally: a gradient of one frame is no outlier. |
| For the result | `local_output` | Local Normalisation | `true` or `false` | `true` | `local_normalisation` is `beside` or `folder` | The samples combined are normalised locally: the result has the gradients of the reference. |
| Global where missing | `local_fallback` | Local Normalisation | `true` or `false` | `false` | `local_normalisation` is `beside` or `folder` | If a frame has no data, every frame is normalised as chosen above instead of stopping. |
| Method | `rejection` | Rejection | one of `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping`, `generalised_esd`, `none` | `winsorised_sigma_clipping` | | How samples that stand apart from the others of their pixel, such as satellite trails, cosmic-ray hits and hot pixels, are left out.<br>`winsorised_sigma_clipping` (Winsorised sigma clipping): as sigma clipping, the outliers first pulled in to the limits; best from about 10 frames.<br>`sigma_clipping` (Sigma clipping): leaves out samples beyond the limits around the median, in standard deviations, until none is left out.<br>`averaged_sigma_clipping` (Averaged sigma clipping): the spread from the noise of a sensor that counts photons, estimated on each image row from all its pixels; for few frames.<br>`sensor_noise_clipping` (Sensor noise model): the spread from the sensor's gain, read noise and scale noise, in each frame's own units and scaled to the noise measured on it; for frames whose normalisation brings their signal to one level, as local normalisation does.<br>`percentile_clipping` (Percentile clipping): leaves out samples further from the median than a share of it; for very few frames.<br>`min_max` (Min/max): leaves out the lowest and the highest samples of each pixel.<br>`robust_sigma_clipping` (Robust sigma clipping): sigma clipping with the median absolute deviation as the spread, as masters are combined; Preprocessing's automatic choice takes it for 6 to 9 lights.<br>`robust_winsorised_sigma_clipping` (Robust winsorised sigma clipping): the winsorised clipping of masters, started from the median absolute deviation, with a centre and spread that outliers move less.<br>`linear_fit_clipping` (Linear fit clipping): a straight line fitted to the sorted samples, samples far from it left out; for many frames whose sky changes.<br>`generalised_esd` (Generalised extreme deviate): a statistical test that finds up to a share of outliers; for many frames.<br>`none` (None): every sample counts. |
| Low limit | `sigma_low` | Rejection | real number from 0.1 to 10 σ | `4` σ | `rejection` is `sigma_clipping`, `winsorised_sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `robust_sigma_clipping` or `robust_winsorised_sigma_clipping` | Samples further below the centre than this many standard deviations are left out. |
| High limit | `sigma_high` | Rejection | real number from 0.1 to 10 σ | `3` σ | `rejection` is `sigma_clipping`, `winsorised_sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `robust_sigma_clipping` or `robust_winsorised_sigma_clipping` | Samples further above the centre than this many standard deviations are left out. |
| Cutoff | `winsorisation_cutoff` | Rejection | 0, or a real number from 1 to 50 σ | `5` σ | `rejection` is `winsorised_sigma_clipping` | Samples further from the median than this many standard deviations are left out before the others are pulled in, so that they do not widen the spread. Use 0 for none or a value from 1 to 50. |
| Low limit | `linear_fit_low` | Rejection | real number from 0.1 to 20 σ | `5` σ | `rejection` is `linear_fit_clipping` | Samples further below the fitted line than this many spreads are left out. |
| High limit | `linear_fit_high` | Rejection | real number from 0.1 to 20 σ | `4` σ | `rejection` is `linear_fit_clipping` | Samples further above the fitted line than this many spreads are left out. |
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
| Large-scale rejection | `large_scale` | Rejection | one of `none`, `high`, `low`, `both` | `none` | | After the pixel rejection, where a frame lost a large area (a trail, a cloud), its samples around that area are left out too: the faint edges and halo the pixel rejection keeps. An isolated rejected pixel is not grown. The frames are read twice.<br>`none` (None): the pixel rejection alone.<br>`high` (High): areas rejected above the centre.<br>`low` (Low): areas rejected below the centre.<br>`both` (Low and high): both sides, each on its own. |
| Low layers | `large_scale_low_layers` | Rejection | whole number from 1 to 6 | `2` | `large_scale` is `low` or `both` | Areas narrower than about 2 to the power of this many pixels are not grown. |
| Low growth | `large_scale_low_growth` | Rejection | whole number from 0 to 8 | `2` | `large_scale` is `low` or `both` | How far a large area grows, in steps of half the size it starts from (2 to the power of the layers less one pixels). |
| High layers | `large_scale_high_layers` | Rejection | whole number from 1 to 6 | `2` | `large_scale` is `high` or `both` | Areas narrower than about 2 to the power of this many pixels are not grown. |
| High growth | `large_scale_high_growth` | Rejection | whole number from 0 to 8 | `2` | `large_scale` is `high` or `both` | How far a large area grows, in steps of half the size it starts from (2 to the power of the layers less one pixels). |
| From | `weights` | Weights | one of `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `stored`, `formula`, `keyword`, `none` | `noise` | | How much each frame counts in the average.<br>`noise` (Noise): the inverse of the frame's noise variance after scaling: the least noise in the result.<br>`snr` (Signal to noise): the square of the frame's scale over its noise.<br>`psf_signal` (PSF signal): the light of the stars inside their fitted profiles times how concentrated it is, over the noise and the spread of the background: frames through cloud or haze, with softer stars or more noise count less. Read from the header where calibration or debayering wrote it, else measured; where the frames name different profiles, those of another profile than the present one are measured anew.<br>`psf_snr` (PSF signal to noise): the light of the stars squared over the noise squared.<br>`exposure_time` (Exposure time): the exposure time of the header (TEXPTIME, else EXPTIME, else EXPOSURE).<br>`stored` (Stored weights): use channel weights or the SSWEIGHT keyword.<br>`formula` (Formula): compute a weight from frame measurements.<br>`keyword` (Keyword): the number in the header keyword named below.<br>`none` (None): every frame counts the same. |
| Weight formula | `weight_formula` | Weights | text of at most 512 bytes | `psf_signal / max(fwhm, 0.1)` | `weights` is `formula` | A non-negative weight per channel. Use fwhm, eccentricity, stars (detected candidates), background (or median), noise, exposure (seconds), psf_signal and snr (or psf_snr; PSF signal to noise). When a resumed stack lacks candidate counts for any light, stars counts fitted stars throughout that stack. Zero excludes the frame. Try the formula in Frame Review.<br>Examples: `psf_signal / max(fwhm, 0.1)`; `stars * (1 - eccentricity)`; `exposure` |
| Least weight | `minimum_weight` | Weights | real number from 0 to 0.99 | `0.005` | `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | Frames whose weight is below this share of the highest are left out. |
| Overshooting weights | `weight_overshoot` | Weights | one of `none`, `median`, `leave_out` | `none` | `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | What becomes of a frame whose weight lies far above the others' (beyond the limit below times the upper quartile of the weights; from four frames on): such a weight comes from a noise keyword that does not fit, other settings or a frame without sky rather than from a good frame, and would make one frame most of the result.<br>`none` (Kept): every weight counts as it is.<br>`median` (Median weight): the frame counts with the median weight of the frames.<br>`leave_out` (Left out): the frame is left out. |
| Overshoot above | `weight_overshoot_limit` | Weights | real number from 2 to 1000 × | `10` × | `weight_overshoot` is `median` or `leave_out`, and `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | The factor of the upper quartile of the weights above which a weight overshoots. |
| Rejection maps | `rejection_maps` | Outputs | `true` or `false` | `true` | | Opens two images more: the share of the frames left out at each pixel below the centre, and above it. |
| Range in maps | `map_range_rejection` | Outputs | `true` or `false` | `true` | `rejection_maps` is `true` | The rejection maps count the samples the range rejection left out as well. |
| Noise of the result | `evaluate_noise` | Outputs | `true` or `false` | `true` | | Estimates the noise of the result from the noise of the frames, the weights and the samples kept, measures it on the result as well, and writes both and the reduction against the reference frame into the header. |
| Crop to the area all frames cover | `crop_to_common_area` | Outputs | `true` or `false` | `false` | | Crops the result, and the rejection maps alike, to the largest upright rectangle where the share of the frames below has data, with the astrometric solution moved along. Off, the whole stack opens and records the area in its header; Crop's To the Area All Frames Cover takes it later, as a step that Undo takes back. |
| Frames for the area | `common_area_share` | Outputs | real number from 0.5 to 1 | `0.9` | | The share of the frames every pixel of the area all frames cover has data from, rounded to whole frames: 1 asks every frame, so that one frame far off shrinks the area; 0.9 lets a tenth of them miss a pixel. The area is found and recorded in the header either way; the samples do not change. |
| Area | `region` | Region | one of `whole`, `rectangle` | `whole` | | Integrates the whole frames, or only a rectangle of them, to try settings quickly; the frames are still measured whole.<br>`whole` (Whole frames): every pixel.<br>`rectangle` (Rectangle): only the rectangle below. |
| Left | `region_x` | Region | whole number from 0 to 100000 px | `0` px | `region` is `rectangle` | The left edge of the rectangle, from the left of the frames. |
| Top | `region_y` | Region | whole number from 0 to 100000 px | `0` px | `region` is `rectangle` | The top edge of the rectangle, from the top of the frames. |
| Width | `region_width` | Region | whole number from 1 to 100000 px | `1024` px | `region` is `rectangle` | The width of the rectangle; it must lie inside the frames. |
| Height | `region_height` | Region | whole number from 1 to 100000 px | `1024` px | `region` is `rectangle` | The height of the rectangle; it must lie inside the frames. |

<!-- END GENERATED PARAMETERS integration -->

The window starts with the values of the table and then keeps every option as you last used it. The
other ways to run it differ from the table in these points:

| | `starbench-cli integrate` | `starbench-cli preprocess` |
|---|---|---|
| `reference` | `--reference` with the number of a frame, from 1, or `best` | `marked` is the reference of the registration if it is among the lights, else the first light |
| `local_normalisation` | `--local-normalisation` with a folder | the data that the step Local Normalisation of the same run made |
| `rejection` | | `automatic` in addition, and the default: [by the number of lights](../methods/pixel-rejection.md#automatic-choice) |
| `large_scale` | | `high` in the preset Thorough |
| `weights` | | `psf_signal` in every preset; `keyword` is refused |
| `rejection_maps` | off; `--maps` switches it on | on only in the preset Thorough |

Most options of the command are the identifier with hyphens, such as `--sigma-low`. These are not:

| Identifier | `starbench-cli integrate` |
|---|---|
| `scale_estimator` | `--scale` |
| `clip` | `--no-clip-low`, `--no-clip-high` |
| `range`, `range_low`, `range_high` | `--range-low` and `--range-high`, each with a value or `off` |
| `winsorisation_cutoff` | `--cutoff` |
| `linear_fit_low`, `linear_fit_high` | `--fit-low`, `--fit-high` |
| `sensor_gain`, `sensor_read_noise`, `sensor_scale_noise`, `sensor_full_scale` | `--gain`, `--read-noise`, `--scale-noise`, `--full-scale` |
| `sensor_gain_from_header` | `--gain header` |
| `large_scale_low_layers`, `large_scale_high_layers` | `--large-scale-layers` with `low,high`, or one number for both |
| `large_scale_low_growth`, `large_scale_high_growth` | `--large-scale-growth`, likewise |
| `weight_overshoot_limit` | `--overshoot-limit` |
| `local_rejection`, `local_output` | `--no-local-rejection`, `--no-local-output` |
| `map_range_rejection` | `--no-range-in-maps` |
| `evaluate_noise` | `--no-noise` |
| `region` and the four rows below it | `--region` with `x,y,width,height` |

Python takes the identifiers, except for `clip_low` and `clip_high`, a `range_low` and `range_high`
that can be `None`, a `region` of four numbers, pairs `large_scale_layers` and `large_scale_growth`,
and `local_normalisation` with `True` for data beside the frames or a folder. The command and Python
name the keyword of the weights by `--weight-keyword` and `weight_keyword`.

Preprocessing has two parameters more, both off at first:

- `weights_csv` writes `stacks/<stack>_weights.csv` with the columns file, included, channel (from 0)
  and weight, for every light that was given to the integration.
- `weighted_copies` writes a copy of every light that took part into `weighted/<stack>/`, with its
  weights in the header. The registered lights stay as they are. Such copies are integrated again with
  the same weights by `weights` set to `stored`.

To weigh by a formula of your own, set `weights` to `formula` and write it into `weight_formula`; see
[Weight formulas](../methods/frame-weights.md#weight-formulas).

## Method

1. The frames are opened and checked for equal size (`integrate_frames`).
2. The median and the scale of every frame are measured (`measure_frames`), then its noise if it is
   needed and the header does not give it (`measure_noise`), and the PSF signal if the weights need
   it.
3. From these follow the weights (`raw_weights`, `weigh_frames`), the reference and the normalisation of
   every frame (`set_normalisation`). Frames that weigh too little are left out.
4. For every pixel and channel, NaN and infinite samples are left out, then those of the range
   rejection. The others are brought to the level for the rejection, and the chosen method judges them
   (`integrate_frames`).
5. With large-scale rejection the frames are read a second time: the first pass finds the rejected areas
   of each frame, the second rejects again with the areas grown.
6. The samples kept are brought to the level for the result and combined (`combine_kept`).
7. The area all frames cover and the noise of the result are found, and the header is written.

Code: `engine/src/frames/integration.cpp`, functions `integrate_frames`, `measure_frames`,
`measure_noise`, `raw_weights`, `weigh_frames` and `set_normalisation`;
`engine/src/frames/integration_pixel.cpp`, function `combine_kept`.

## Mathematics

Most of it is shared with other commands and stands on three pages. These parameters feed it:

| Step | Page | Parameters |
|---|---|---|
| Normalisation | [Normalisation model](../methods/normalisation-model.md) | `normalisation` gives $o_i$, $k_i$ and $r_i$ of the samples combined, `rejection_normalisation` those of the samples judged; `scale_estimator` gives $s_i$; `local_normalisation`, `local_rejection` and `local_output` choose $k(x, y)$ and $B(x, y)$ |
| Weights | [Frame weights](../methods/frame-weights.md) | `weights` gives $w_i$; `weight_formula`, `minimum_weight`, `weight_overshoot`, `weight_overshoot_limit` |
| Rejection | [Pixel rejection](../methods/pixel-rejection.md) | `rejection` chooses the method; its limits, `clip`, `range` and the parameters that start with `large_scale` |

The weights count only in the average, and never in the rejection. This page adds the maps and the
noise.

| Symbol | Meaning |
|---|---|
| $i$ | Number of a frame among those combined; $i = 0$ is the reference |
| $N$ | The number of frames combined |
| $w_i$, $\sigma_i$, $s_i$ | Weight, noise and scale of frame $i$ in one channel |
| $\kappa_i$, $\bar{k}_i$ | The factor by which the normalisation of the result multiplies the noise and the signal of frame $i$ |
| $f_i$ | The share of the samples of frame $i$ that were combined |
| $\sigma$ | The noise of the result |

### Rejection maps

At every pixel and channel the maps show the share of the frames that was left out:

$$
M_{low} = \frac{n_{low} + r_{low}}{N}, \qquad M_{high} = \frac{n_{high} + r_{high}}{N}
$$

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`.
Starbench's choice: the code gives no reason.

$n_{low}$ and $n_{high}$ are the numbers of samples rejected below and above the centre, including
those of the large-scale rejection. $r_{low}$ and $r_{high}$ are those of the range rejection; with
`map_range_rejection` off they are 0. The report always counts them apart. NaN and infinite samples
are in neither map.

### Noise of the result

With `evaluate_noise` the noise of an average is computed from the noise of its frames:

$$
\sigma = \frac{\sqrt{\sum_i (w_i \thinspace \kappa_i \thinspace \sigma_i)^2 f_i}}{\sum_i w_i f_i}
$$

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`;
`engine/include/starbench/integration.h`, type `IntegrationReport`.
Starbench's derivation: the noise of a weighted mean of samples with independent noise, in which a frame
counts with the share of its samples that were combined.

$f_i$ is 1 less the share of the samples of the frame, inside the region, that were rejected, fell to
the range rejection or were not finite. It is one number for a frame and channel, not one for a pixel,
so $\sigma$ describes the whole image. Where fewer frames overlap, near the edges, the noise is
higher.

For `median` all $w_i$ are 1 and the result is multiplied by

$$
\sqrt{\pi / 2}
$$

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`;
`engine/src/frames/integration_pixel.h`, constant `average_deviation_to_standard_deviation`.
Starbench's derivation: from the efficiency of the median of many normally distributed samples.

`minimum` and `maximum` have no such rule. Their noise is measured on the result.

$\kappa_i$ and $\bar{k}_i$ are both the factor $k_i$ of the normalisation of the result, unless a local
normalisation is sloped, as below. If $\sigma$ comes out as 0 or not finite, the noise measured on the
result takes its place.

**Two numbers in the header.** NOISE00 is $\sigma$. MNOISE00 is measured on the result, as on a frame.
Registration mixes neighbouring pixels, so the measured number is too low for registered frames, and
$\sigma$ is the one to go by. It is right only if the noise of the frames was measured before the
registration.

**A sloped local normalisation.** If the factor of the local normalisation has a slope over the frame,
$\kappa_i$ and $\bar{k}_i$ are the root mean square and the mean of $k(x, y)$ over the region:

$$
\bar{k}_i = k_c + g_x X + g_y Y, \qquad
\kappa_i = \sqrt{\bar{k}_i^2 + \frac{g_x^2 (a^2 - 1) + g_y^2 (b^2 - 1)}{12}}
$$

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`.
Starbench's derivation: the mean square of a plane over a grid of pixels, which is exact.

$k_c$, $g_x$ and $g_y$ are those of [The local map](../methods/normalisation-model.md#the-local-map).
$a$ and $b$ are the width and height of the region, and $X$ and $Y$ the position of its middle,
counted from the middle of the frame.

### Noise reduction

The report says how many times lower the noise is than that of the reference frame:

$$
\frac{\sigma_0}{K \sigma}, \qquad K = \frac{s_0 \sum_i w_i}{\sum_i w_i \thinspace s_i \thinspace \bar{k}_i}
$$

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`.
Source: [S4] for the ratio at the level of the reference; the scale of the result as the mean of the
scales of the frames is Starbench's choice: measured on the result, it would shrink with the
noise and hide the reduction where the noise dominates it.

$K$ brings the noise of the result to the scale of the reference, so that both numbers belong to the
same signal. The $w_i$ here are the weights of the frames with `average`. With `median`, `minimum` and
`maximum`, which use no weights, every $w_i$ is 1. Equal frames give about $\sqrt{N}$ for an average
and $\sqrt{2N/\pi}$ for a median, if few samples are rejected.

### How close it comes

`tests/integration_test.cpp` holds the noise to these bounds, for 12 frames of 9216 pixels with known
noise:

- For frames that were not resampled, $\sigma$ is within 4 % of the true noise of the average and
  within 8 % of that of the median.
- For frames shifted by parts of a pixel, $\sigma$ stays the same if the header gives the noise. The
  noise measured on the result is then more than 15 % too low. So is $\sigma$ without those keywords.

With a sloped local normalisation, `tests/local_normalisation_test.cpp` integrates only the right eighth of
four frames of noise alone. The factor is about 1.22 there and 1 at the middle of the frames. $\sigma$ is
within 5 % of the noise measured on the result. Reckoned with the factor at the middle of the frames, it
would be more than 15 % too low for this region.

The pages named above give the accuracy of the rejection, the normalisation and the weights.

## Edge cases, NaN and colour

- **NaN and infinite samples** do not count, and the report gives their number. A pixel without any
  finite sample becomes NaN.
- **Every sample of a pixel rejected:** the pixel gets the median of the samples left after the range
  rejection, in the normalisation of the result. If the range rejection took them all, it is the median
  of those. The report counts such pixels.
- **Black edges** of registered frames are left out by the range rejection, which starts with 0 as its
  low value. Real samples at or below 0 are left out as well. If the sky of your frames is near 0, set
  `range` to `none` or give `--range-low` a value below 0.
- **Colour.** Every channel has its own statistics, weights and rejection. A frame that weighs too
  little in one channel is left out in all.
- **Region.** The statistics and weights come from the whole frames, so the rectangle equals the same
  part of a whole run bit for bit on the CPU (`tests/integration_test.cpp`). Large-scale rejection
  is the exception: a trail outside the rectangle does not grow into it.
- **Large-scale rejection** reads the frames twice and keeps one bit for every sample and side switched
  on. For 100 frames of 6000 × 4000 pixels with one channel that is 300 MB for each side, beside the
  memory budget.
- **Sensor noise clipping** expects the signal of all frames at one level. With
  `additive_with_scaling` and frames of different transparency or exposure this often holds only for
  the sky, and the cores of stars can be rejected. Use local normalisation with it.
- **Local normalisation.** If one of the two normalisations is `local`, these decide which side uses the
  data, and `local_rejection` and `local_output` do not count. Without a folder the data are looked for
  beside the frames.

**What stops the run.** Among the causes are these; the message names the frame where there is one:

- a file that cannot be read, or frames of different size
- a median of 0 or less with a multiplicative normalisation, or a frame without any spread with a
  normalisation that scales
- a missing exposure, keyword or stored weight that the weights need, a noise of 0 with the weights
  `noise` and `snr`, or a spread of 0 with `snr`
- a channel in which no frame has a PSF signal, with weights that need one, or a weight formula that
  gives a negative or no finite number
- missing local normalisation data without `local_fallback` (Preprocessing leaves such a light out
  instead, with a warning, and stops only if no light has data), or data that belong to another frame
- no frame that reaches the least weight, no frame with valid local data, or a marked reference whose
  local data are invalid
- a rectangle that reaches outside the frames

**Warnings** name a frame that was left out or whose weight
[overshoots](../methods/frame-weights.md#weights-that-overshoot) or
[dominates](../methods/frame-weights.md#a-frame-that-dominates), a reference that was replaced, a file
that is in the list twice, a gain, offset, binning or temperature that differs from the reference,
with the weights `none` and `keyword` also an exposure that does, a sensor model that is off by more
than a factor of 2, missing local data that made the run fall back to the normalisation of whole
frames, local data [made from other samples](../formats/local-normalisation.md#what-integration-checks)
than the frame holds now, a flux calibration of the reference that was not kept, and frames without a
common area.

## GPU

A device rejects and combines the pixels; reading, statistics, noise and weights stay on the CPU. The
processor's threads work on the same strips from the other end, and the report says how many rows the
device took. The result, the maps and the report are the same, bit for bit, as on the CPU
(`tests/integration_gpu_test.cpp`); [GPU exactness](../methods/gpu-exactness.md) explains the word.

The window and the MCP server take the device of the Device menu. The command and Python use the CPU
unless you name a device, and Preprocessing hands its device on.

The CPU does all the work, and the report says why, in these cases:

- averaged sigma clipping with a region narrower than the frames
- a device without 64-bit floating point or without the memory for one row of all frames
- more than 512 frames, or settings too large or small for exact results
- a device that would not make the run faster

With large-scale rejection the device takes part in both passes over the frames. The areas are grown on
the CPU between them.

If the device fails, the CPU takes over the remaining rows.

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`;
`engine/src/frames/integration_device.h`, type `DeviceIntegration`.

## From the command line and Python

- `starbench-cli integrate output.xisf input_1.xisf input_2.xisf input_3.xisf --maps` writes the result
  with the maps beside it, `output_rejection_low.xisf` and
  `output_rejection_high.xisf`. The frames can also stand in a file, one on each line, named by
  `--list`.
- `starbench-cli integrate stack.fits weighted/L/*.fits --weights stored` integrates the weighted copies
  of a run of Preprocessing with the weights of that run.
- The output is FITS or XISF. An existing one is replaced only with `--overwrite`, and never if it is
  one of the frames. See [Command line](../cli.md).
- `image, report = starbench.integrate_frames(["input_1.xisf", "input_2.xisf", "input_3.xisf"],
  rejection="percentile_clipping")` returns the image and a report with the weights, the noise, the
  rejected samples and the maps. Here `reference` counts the frames from 0; see [Python](../python.md).
- The MCP tool `integrate_frames` opens the result as a new image in the program and writes no file.

## Sources

The sources of the normalisation, the weights and the rejection stand on their pages.

- [S1] ESO, "Science Data Products Standard", ESO-044286 version 8, 2022-03-15,
  <https://www.eso.org/sci/observing/phase3/p3sdpstd.pdf>. Used for: EXPTIME, TEXPTIME and DIT and
  the start and end of the observation in the header of a stack.
- [S2] FITS Standard 4.0, section 9.4. Used for: the keyword DATE-END.
- [S3] Stacking Suite of Seti Astro Suite Pro, Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro. Used for: the idea of the share of the frames for the
  area they cover.
- [S4] Pleiades Astrophoto, reference documentation of the tool ImageIntegration of PixInsight,
  section "Quality Assessment", generated 2014-02-18,
  https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html, no longer served there.
  Used for: the effective noise reduction, the ratio of the noise of the reference frame to that of
  the result scaled to the level of the reference.

## See also

- [Star Alignment](star_alignment.md) and [Local Normalisation](local_normalisation.md), the steps
  before
- [Drizzle Integration](drizzle_integration.md), for undersampled stars
- [Masters](masters.md), for bias, dark and flat frames
- [Common area](common_area.md) and [Crop](../processes/crop.md), to cut the edges afterwards
- [Preprocessing](preprocess.md), which runs all steps
