<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Integration

This page holds text moved from the former documentation and is not rewritten yet.

`integration` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1006-1017 -->

Integration, after Local Normalisation in the Processes list and Process › Preprocessing,
integrates registered frames into one image in a window of its own: add the frames (files,
folders, or dropped on the window), tick the ones to use, mark the reference, and choose the
combination, the normalisation, the rejection and the weights; options that the choices do not
use are disabled.
Integrate runs it in the background with its progress and Cancel, fills the list with each
frame's weight, noise, scale and rejected share, writes the report to the console and opens the
result, and its two rejection maps if chosen, as new unsaved images. The window keeps its
options for the next time and can keep them as an icon; it works on files, so it has no Preview.
With a GPU chosen in the Device menu (one with 64-bit floating point), the rejection and the
combination run there and on the CPU at once, with the same result, bit for bit, as on the CPU
alone; the console says how many rows the device took.

<!-- MOVED FROM docs/architecture.md 14387-14459 -->

Process › Preprocessing › Integration, and its row in the tool panel, open one floating window
(`integration_window.{h,cpp}`) that integrates registered frames with `integrate_frames`
(Integrating frames); chosen again, it brings the open window to the front, floating again if it was
minimised. It is a command of the process catalogue (`CatalogueCommand` "integration", in the group
Preprocessing, after Local Normalisation) rather than an engine process, because it works on files
and changes no open image: it has no target line and no preview, cannot be dragged onto an image,
makes no step that the history could apply again, and the MCP tools, the command line and Python
know no process of that name (the MCP tool `integrate_frames`, the command `integrate` and the
function `integrate_frames` do the work). Its Keep as Icon keeps its options and the weight keyword,
with the frames and the data folder, as an icon of the command (Process icons of commands, below),
which opens this window again and is
never applied to an image. At the left is the list of frames, added
with Add Files and Add Folder (image files in the folder and its subfolders, sorted as Preprocessing
sorts them) or dropped on the window, each with a check box that says whether it is used; one is
marked as the reference (Set as Reference, the first frame by default), and its name is bold with
"(reference)" after it. At the right are the options as a `ParameterForm` of the declaration
`integration_declaration()` (`integration_run.{h,cpp}`), in the sections Combination, Normalisation,
Rejection, Weights, Outputs and Region; Normalisation, Outputs and Region start folded. Options that
the choices do not use are disabled through `used_when` (the limits of the other rejection methods,
the range values, the least weight without weights, the rectangle); the switches that are no choices
in the engine (which sides may be rejected, range rejection on each side, whole frames or a
rectangle) are choices in the form so that they can govern other rows. The weight keyword is a field
the window adds to the Weights section, enabled only with weights from a keyword. Below the options
a line of fixed height (a `SteadyText`) says what keeps the run from starting (no frames, none
used, the reference
not used, no keyword name, a low range value not below the high one), which is also the tooltip of
the disabled Integrate button, and after a run what it did.

The section Local Normalisation chooses where the data of local normalisation come from: none
(the default; the run is the same as without the section), beside the frames, or a folder, the
Data folder row with its Choose button (kept in the settings as
`integration/local_normalisation_folder`); and whether they apply to the rejection and to the
result (both on) and whether frames without data fall back to the global normalisation (off),
enabled only with data. A folder that is not chosen or not there, or neither the rejection nor the
result, is a problem that keeps Integrate disabled. The data are read on the pool's thread before
the integration (`find_local_normalisation`), so a missing or unreadable file ends the run with
the engine's message; a frame left out for invalid data says why in its tooltip and in the
console. The normalisation Local, for the rejection or the result, takes the data of the section,
or those beside the frames where the section says none; Drizzle Integration's window does not
offer it. Large-scale rejection is a choice of the Rejection section (none, low, high or both)
whose layers and growth are advanced rows enabled for their side.

The Outputs section holds Crop to the area all frames cover (off) and, advanced, Frames for the
area (the share, 0.9), which go to `IntegrationOptions::crop_to_common_area` and
`common_area_share` (The area all frames cover, above); Drizzle Integration's window takes both
rows from this declaration into its Output section, with its own help for the weight map. After a
run the console gives the area, the share of the stack it keeps and the frames that limit it most
(`common_area_report_lines`), and the MCP tools return it as `common_area`.

Integrate runs `run_integration` on a thread of the pool: the integration and the documents of
its images, made there so that opening them costs the GUI thread nothing. Its progress and Cancel
take the place of Integrate while it runs, and the list and the options are disabled; closing the
window cancels it. When it has finished, the window fills the list with each frame's weight,
noise, scale and the share of its samples rejected low and high (a frame left out for its weight
says "left out"), writes the summary, a line per frame, the noise of the result and the warnings to
the console (`integration_summary`, `integration_report_lines`), and asks the main window to open
the images (`MainWindow::open_integration`): the result as "Integration" and the rejection maps as
"Integration low rejection" and "Integration high rejection", unsaved, the result active. The MCP
tool `integrate_frames` runs the same through `McpWorkspace::integrate`. Both take the device of
the Device menu as it is when the run starts (`IntegrationWindow::set_device_source`,
`IntegrationDevice`) for the rejection and combination (On a GPU device, above); a device that
cannot be opened leaves the run to the CPU, and a console line says where the rows were combined
or why the CPU combined them all. Preprocessing makes its masters with `combine_frames` and
stacks with it, so it stays on the CPU.

The window keeps its place and size as process windows do (`ProcessWindowPlaces`, key
"integration") and its folded sections in the `SectionMemory` of the process windows. A process
window opens with the defaults and keeps its settings only in a process icon; this window, which
is opened as one window again and again, also keeps its options itself: whenever an option or
the keyword changes it writes them to the settings (`integration/options`, every parameter as
`ParameterSet::to_text` gives it, as the icon file and the preprocessing arrangement do, and
`integration/weight_keyword`), and reads them back when it opens; a value the declaration refuses
stays at its default. The list of frames is not kept there; a process icon keeps it.

## Frames and files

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
| Read noise | `sensor_read_noise` | Rejection | real number from 0 to 100 e⁻ | `10` e⁻ | `rejection` is `sensor_noise_clipping` | The read noise of the sensor in electrons. |
| Scale noise | `sensor_scale_noise` | Rejection | real number from 0 to 0.2 | `0` | `rejection` is `sensor_noise_clipping` | Noise in proportion to the signal, such as from flats, as a share of it; 0 for none. |
| Full scale | `sensor_full_scale` | Rejection | real number from 1 to 4294967295 DN | `65535` DN | `rejection` is `sensor_noise_clipping` | The data numbers of a sample of 1: 65535 for frames of 16 bits. |
| Reject | `clip` | Rejection | one of `both`, `low`, `high` | `both` | `rejection` is `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` or `generalised_esd` | On which side of the centre samples may be left out.<br>`both` (Low and high): samples below and above the centre.<br>`low` (Low only): only samples below the centre.<br>`high` (High only): only samples above the centre. |
| Range rejection | `range` | Rejection | one of `low`, `both`, `high`, `none` | `low` | | Leaves out samples at or beyond fixed values before anything else, such as the black of a frame's edge after registration or saturated stars.<br>`low` (Low): samples at or below the low value.<br>`both` (Low and high): samples at or below the low value and at or above the high value.<br>`high` (High): samples at or above the high value.<br>`none` (None): no samples. |
| Low value | `range_low` | Rejection | real number from 0 to 1 | `0` | `range` is `low` or `both` | Samples at or below this value are left out. |
| High value | `range_high` | Rejection | real number from 0 to 1 | `0.98` | `range` is `high` or `both` | Samples at or above this value are left out. |
| Large-scale rejection | `large_scale` | Rejection | one of `none`, `high`, `low`, `both` | `none` | | After the pixel rejection, where a frame lost a large area (a trail, a cloud), its samples around that area are left out too: the faint edges and halo the pixel rejection keeps. An isolated rejected pixel is not grown. The frames are read twice, and the run stays on the CPU.<br>`none` (None): the pixel rejection alone.<br>`high` (High): areas rejected above the centre.<br>`low` (Low): areas rejected below the centre.<br>`both` (Low and high): both sides, each on its own. |
| Low layers | `large_scale_low_layers` | Rejection | whole number from 1 to 6 | `2` | `large_scale` is `low` or `both` | Areas narrower than about 2 to the power of this many pixels are not grown. |
| Low growth | `large_scale_low_growth` | Rejection | whole number from 0 to 8 | `2` | `large_scale` is `low` or `both` | How far a large area grows, in steps of half the size it starts from (2 to the power of the layers less one pixels). |
| High layers | `large_scale_high_layers` | Rejection | whole number from 1 to 6 | `2` | `large_scale` is `high` or `both` | Areas narrower than about 2 to the power of this many pixels are not grown. |
| High growth | `large_scale_high_growth` | Rejection | whole number from 0 to 8 | `2` | `large_scale` is `high` or `both` | How far a large area grows, in steps of half the size it starts from (2 to the power of the layers less one pixels). |
| From | `weights` | Weights | one of `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `stored`, `formula`, `keyword`, `none` | `noise` | | How much each frame counts in the average.<br>`noise` (Noise): the inverse of the frame's noise variance after scaling: the least noise in the result.<br>`snr` (Signal to noise): the square of the frame's scale over its noise.<br>`psf_signal` (PSF signal): the light of the stars inside their fitted profiles times how concentrated it is, over the noise and the spread of the background: frames through cloud or haze, with softer stars or more noise count less. Read from the header where calibration or debayering wrote it, else measured; where the frames name different profiles, those of another profile than the present one are measured anew.<br>`psf_snr` (PSF signal to noise): the light of the stars squared over the noise squared.<br>`exposure_time` (Exposure time): the exposure time of the header (EXPTIME or EXPOSURE).<br>`stored` (Stored weights): use channel weights or the SSWEIGHT keyword.<br>`formula` (Formula): compute a weight from frame measurements.<br>`keyword` (Keyword): the number in the header keyword named below.<br>`none` (None): every frame counts the same. |
| Weight formula | `weight_formula` | Weights | text of at most 512 bytes | `psf_signal / max(fwhm, 0.1)` | `weights` is `formula` | A non-negative weight per channel. Use fwhm, eccentricity, stars (detected candidates), background, noise, exposure (seconds), psf_signal and snr (PSF signal to noise). When a resumed stack lacks candidate counts for any light, stars counts fitted stars throughout that stack. Zero excludes the frame. Try the formula in Frame Review.<br>Examples: `psf_signal / max(fwhm, 0.1)`; `stars * (1 - eccentricity)`; `exposure` |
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

## Method

## Integrating frames

<!-- MOVED AND REWORDED FROM docs/architecture.md 2349-2426; 2427-2428 segments 1, 2 reworded -->

`integrate_frames` (`starbench/integration.h`, `engine/src/frames/integration.cpp` and
`integration_pixel.{h,cpp}`) integrates registered light frames into one image with the
normalisation, weights and rejection chosen. It stands beside `combine_frames`, whose arithmetic it
leaves alone, and reads the frames the same way (Reading rows; decoded frames as above). The
command line has `integrate`, Python `integrate_frames`, the program Process › Preprocessing ›
Integration (Integration below) and the MCP server the tool `integrate_frames`.

For monochrome frames the statistics, noise and PSF signal measurements read rows straight
into their destination spans. Each worker owns disjoint rows. For RGB the temporary row or
slice is still needed to separate the channels into the planes of the destination. Neither
the choice of sample rows nor the order of the measurements changes.

**Statistics.** For each frame and channel the median m_i and a scale s_i are measured on the
finite samples of the evenly spaced rows of Combining frames (at most 2^21 samples per channel),
by one of three estimators, each made consistent for the standard deviation of normally
distributed samples (with the MAD both on several threads, as in Combining frames; the other two
sum over the samples in the order a selection by `std::nth_element` leaves them, so they keep it):

| `scale_estimator` | s | Source |
|---|---|---|
| `mad` | 1.4826 x median \|x - m\| | P. J. Rousseeuw and C. Croux, JASA 88 (1993) |
| `average_absolute_deviation` | 1.2533141 x mean \|x - m\| (sqrt(π / 2)) | the same family of estimators |
| `biweight_midvariance` (default) | sqrt(BWMV) / 1.009179 | T. C. Beers, K. Flynn and K. Gebhardt, AJ 100, 32 (1990), eq. 9 |

The biweight midvariance takes u = (x - m) / (9 MAD) and BWMV = n Σ (x - m)² (1 - u²)⁴ /
[Σ (1 - u²)(1 - 5u²)]², both sums over |u| < 1 and n all samples; 1.009179 is its value for the
standard normal distribution, found by numerical integration.

The scale s_i is measured on the samples less the frame's smooth background, so that a gradient
of the sky does not count as spread (a frame with a gradient would otherwise get a smaller k_i, a
larger noise weight and a fainter signal after normalisation). The background is the median of
cells, 8 along the longer side and in proportion along the other, each at least 64 pixels (a
frame of one cell keeps the scale of its samples as they are); cells with fewer than 32 samples
are filled from their neighbours as in Local normalisation, the medians are interpolated by
cubic convolution (R. G. Keys, IEEE Trans. ASSP 29 (1981), 1153, a = -1/2) with two cells more on
each side that continue the nearest three as a quadratic, so that a background quadratic over the
frame is followed exactly, and three rounds each add the cell medians of what is left. The
background takes with it any structure larger than a cell, a nebula filling the frame among it,
so the scale follows the noise and the small structures; a frame with less transparency still
gets the smaller scale and weight, by less where large nebulae carry its signal. The median m_i
stays that of the samples as they are.

**Noise.** The noise σ_i of a channel comes from the keywords `NOISE00`, `NOISE01`, ... (one per
channel, all present and positive; the result of an earlier integration writes them), and is
measured otherwise: the first scale of the starlet transform (B3 spline, as Wavelet Noise
Reduction uses it) of a band of rows in the middle of the frame (at most 2^22 samples per channel,
at least 32 rows), with the engine's noise estimate from the multiresolution support ("Statistics";
J.-L. Starck and F. Murtagh, PASP 110, 1998; J.-L. Starck and F. Murtagh, Astronomical Image and
Data Analysis, 2006, for the starlet transform). It is measured for
every frame when the weights or the noise of the result (an average or a median) need it, and for
the reference alone otherwise when the result's noise is evaluated. Frames are measured at once as
far as the budget and the threads allow, and the threads left over work within each frame; neither
changes the estimate. Registered frames were resampled, which correlates their noise from pixel to
pixel, so that a measurement on them reads low (by 10 to 30 % for a Lanczos-3 shift of half a
pixel). Calibration writes the keywords before registration, which carries them over; where frames
without them are measured for the weights or the result's noise, one caution of the run
(`ExecutionContext::report_caution`) names how many and what it affects.

**Normalisation.** Two normalisations of the same form, one for the samples the rejection judges
(`rejection_normalisation`) and one for the samples combined (`normalisation`), bring every frame
to the reference frame r: a sample v of frame i becomes (v - offset) x k + reference, per channel.

| Method | offset | k | reference |
|---|---|---|---|
| `none` | 0 | 1 | 0 |
| `additive` | m_i | 1 | m_r |
| `multiplicative` | 0 | m_r / m_i | 0 |
| `additive_with_scaling` (default) | m_i | s_r / s_i | m_r |
| `multiplicative_with_scaling` | 0 | (s_r / s_i)(m_r / m_i) | 0 |
| `local` | the frame's local normalisation data, pixel by pixel (Local normalisation below) | | |

The reference is the frame `reference_frame` (the first by default) or, with
`reference_highest_weight`, the frame of the highest weight. Multiplicative with scaling is the
form k v m_r / m_i with k = s_r / s_i of the reference documentation of ImageIntegration (cited
under Rejection below; section "Image Normalization", equation 39, read in the copy of 2024-02-28
at https://web.archive.org): the frame is scaled to the reference's level and its spread to the
reference's spread at once, so that flats or frames of a changing gain whose noise is not
proportional to their level still meet the reference. Both factors need m_i, m_r, s_i and s_r
above 0, otherwise the run is a `ProcessError` that names the frame. Adaptive normalisation is not offered.

## Weighting frames by their PSF signal

<!-- MOVED FROM docs/architecture.md 2701-2750 -->

**Combination.** `average` (default) is the mean of the kept samples after `normalisation`,
weighted by the frames' weights and summed in double precision in frame order; `median`,
`minimum` and `maximum` take no weights. NaN and infinite samples do not count and are reported as
`non_finite_samples`; a pixel without any is NaN.

**Region.** `region` (x, y, width, height) integrates only that rectangle; the statistics, the
noise, the weights and the normalisation still come from the whole frames, as does the factor of
each row of averaged sigma clipping, so the result is the same rectangle of a whole integration
bit for bit. One exception: the masks of large-scale rejection are made of the rectangle alone,
so a structure outside it does not grow into it, and pixels near its edge can differ. A partial
region drops the astrometric solution.

**Noise of the result.** Unless `evaluate_noise` is off, the noise of each channel of an average
is propagated from the frames' noise: σ = sqrt(Σ (w_i k_i σ_i)² f_i) / Σ w_i f_i over the frames
used, with w_i the weight, k_i the output normalisation's factor and f_i the share of the frame's
samples of the region that were combined (1 less those rejected, range-rejected and not finite,
at 0 to 1), so that a frame with more samples rejected or without data counts less; the rejected share is taken per frame and
channel, not per pixel. For the median the same with w_i = 1, times sqrt(π / 2), the large-sample
efficiency of the median of normal samples. Minimum and maximum have no such propagation and
take the measured value. The value is that of the frames before resampling where their keywords
come from calibration; measured on the resampled result (as above, on the middle band) it reads
low, and is kept beside it.

**Outputs.** The result is a 32-bit image with the reference frame's keywords and ICC profile,
`NCOMBINE` (the frames used), `NOISE00`.. (the propagated noise, its comment saying so),
`MNOISE00`.. (the noise measured on the resampled result) and HISTORY entries that name every
method. What held for the reference alone is replaced, as the ESO Science Data Products Standard
(issue 8, 2022, ESO-044286) defines it for a stack of exposures: `EXPTIME` and `TEXPTIME` are the
total exposure of the frames used and `DIT` their exposure where they all have the same
(`EXPOSURE` is removed; `TEXPTIME` marks `EXPTIME` as a total where no `DIT` does, and Drizzle
Integration writes the same);
`DATE-OBS` and the other keywords of the start (`DATE-BEG`, `DATE-LOC`, `MJD-OBS`, `MJD-BEG`,
`TIME-OBS`) are those of the frame of the earliest `DATE-OBS`, and `DATE-END` (FITS Standard 4.0,
section 9.4) is the end of the last exposure, where every frame gives `DATE-OBS` with a time of
day and an exposure; the PSF signal keywords (`PSFFLX00`.. and the others), `DATE-AVG`, `MJD-AVG`,
`MJD-END` and `TELAPSE` are removed. Calibration, the Calibration and Integration windows and the
caption of Annotation read `DIT` before `EXPTIME` as the exposure of one frame, so that a master
made by Integration is compared, scaled and grouped by the exposure of its frames, and take a
header with `TEXPTIME` and no `DIT` to give no exposure of one frame; the solution
follows the rule of "Images made from images", as for `combine_frames`. With
`rejection_maps`, two images more of the same size: per pixel and channel the share of the frames
used that the rejection left out below and above the centre, with `map_range_rejection` those the
range rejection left out included. The report gives, per frame, the statistics, the noise and
where it came from, the weight, both normalisations and the samples rejected (and range-rejected)
on each side, and for the result per channel the totals, the location, scale, the noise
(`noise`, propagated, and `measured_noise`) and the noise reduction σ_r / (K σ_result) from the
propagated noise, with K = s_r / (Σ w_i s_i k_i / Σ w_i) over the frames used: the scale the
output normalisation gives the frames, so that the reduction compares the noise at one scale.
Settings that differ from the reference frame's (exposure only for the weights `none` and
`keyword`, temperature, gain, offset, binning) and files listed twice are warnings.

<!-- MOVED FROM docs/architecture.md 2771-2817 -->

**Local normalisation.** `local_normalisation` holds the data of each frame (Normalising frames
locally; `find_local_normalisation` reads their files from a folder or from beside the frames).
With `local_rejection` the rejection, with `local_output` the combination, takes each sample of a
frame as k(x, y) (v - C) + B(x, y) from the frame's data instead of the global normalisation of
that side; both are on by default. The weights then take k at the middle of the frame as its
output scale (the noise weight 1 / (k σ)²). The propagated noise of the result (`NOISE00`..)
takes, for a frame whose k changes across it, the root mean square of k over the region
integrated in place of its output scale, and the signal scale of the noise reduction k at the
middle of the region: for a plane both are exact, the mean square being k at the middle squared
plus kx² (w² - 1) / 12 + ky² (h² - 1) / 12 for a region of w x h pixels. Taken at the frames'
middle instead, the noise of the right tenth of four frames of 1000 pixels whose k rises by 0.1 %
per pixel would read 0.005 where it is 0.00725, and a test on frames of noise alone gives the
propagated noise within 5 % of the noise measured on the result where the middle's would be more
than 15 % below it. The offsets are evaluated per row: the spline
coefficients of the row are made once per frame and channel, and each pixel takes four of them
with the taps of its column, which all frames share; k likewise, from the row's k0 + ky (y + 0.5 -
H / 2) and kx times the position of the column. Sensor noise clipping takes k at the pixel for the
frame's scale. Data for another frame name, size, reference or grid are a `ProcessError`, as are
data handed over directly that a file could not hold (a value, slope or offset count that does
not fit the channels and nodes, a number that is not finite, k not above 0 at a corner); a
frame whose data are marked invalid is left out and reported (`invalid_local_normalisation`), and
the reference frame of the global statistics moves to the next frame of the highest weight when
`reference_highest_weight` chooses it. A frame without data is a `ProcessError` that names it,
unless `local_fallback` is set: then the whole run is normalised globally and the report says why.
Without data, or with both switches off, nothing of this runs and the result is the same, bit for
bit, as before (the benchmark's hashes are unchanged).

The normalisation `local`, for the rejection, the result or both, chooses the same per side:
where either normalisation is `local`, the sides whose normalisation is `local` are normalised
locally and the switches do not count; the command line, Python, the MCP tool and the window take
the data from beside the frames unless a folder is given. A normalisation `local` without any
data is a `ProcessError`, or with `local_fallback` the global `additive_with_scaling` with a
warning. The data travel in files of their own (`docs/formats/local-normalisation.md`) rather than
in the frames' headers or in a frame list: they are a grid of offsets and a scale (with its
slopes) per channel,
made after registration against one reference, too large for header keywords and tied to that
reference, which another normalisation run replaces without rewriting the frames.
`tests/local_normalisation_test.cpp` checks that the choice gives the switches' result bit for
bit, that gradients integrate to the reference's flat sky (cell medians within 10^-3) where the
global normalisation leaves five times that, that a trail is rejected, the error and the
fallback without data, and that nothing changes without data and without the choice. For an
off-centre region and scales that change both ways it checks the result against frames
normalised by the plain formula: with samples and slopes in steps of powers of two, k(x, y) v is
exact in single precision, so that the average, sigma clipping, averaged sigma clipping and
large-scale rejection on the frames as read with their data give the same bits as on the
normalised frames without, and sensor noise clipping the same bits as each pixel judged in the
test with k(x, y) as its frame's scale.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- MOVED FROM docs/architecture.md 2819-2857; 2858-2859 segment 1 -->

**On a GPU device.** With `ExecutionContext::gpu.device` (the command line's `--device`, Python's
`device`, the Device menu for the Integration window and the MCP tool) the rejection and the
combination of each strip are shared: the device takes rows from the top of the strip on a thread
of its own while the CPU's threads combine from the bottom, until they meet (see "Sharing a strip"
below). Reading, the statistics, the noise, the weights and the local
normalisation data stay as they are; the device gets the samples of the strip as read, the
settings and the per-frame normalisations and weights as doubles, and for local normalisation the
row's spline coefficients and k with its slope along the row, and the column taps with the
columns' positions. The kernel (`integration.comp`,
`integration_device.{h,cpp}`) is one pixel per invocation, with the method fixed when it is built:
it ranks the samples, rejects as `integration_pixel.cpp` does, in the same order of operations,
and combines; the counts per frame are summed per work group in shared memory. Linear fit
clipping and generalised ESD keep the fate of each sample (kept, low, high) in an array of their
own rather than as the edges of the ranked run: the line's descent is the CPU's, step for step
(at most n² lines through a sample, each from the weighted median of the slopes to the others;
the slopes are ranked by a heapsort under the CPU's order, slope then rank, so equal slopes give
the CPU's choice), and ESD takes the first of equal deviations in frame order as the CPU does. The
critical values λ of ESD are computed on the CPU once per run, for every number of samples, and
handed to the kernel with the settings; the device computes no quantile. The CPU reference is
unchanged by the port. The arithmetic of these two methods is rounded operation by operation by
small functions whose results are `precise` (glslang follows a `precise` variable back through
every assignment that feeds it, which for the line's descent costs more memory than a run may
take).

Averaged sigma clipping runs the kernel three times on each chunk, which holds whole rows: once per
pixel for the pixel's terms (its sum and its number of samples, written into the buffer of the
results), once per row to add them as the CPU does into the row's factor, and once per pixel to
reject and combine with it. A row with a pixel whose terms the device cannot compute exactly is
computed on the CPU, every pixel of it, with the factor the CPU measures; the CPU's threads that
combine parts of a row measure its runs together, each taking the runs nobody has taken. With a
region narrower than the frames the device would hold only part of each row, and the run stays on
the CPU (`device_note`).

The result is the CPU's, bit for bit, for every method, normalisation and weighting (tested), as
the CPU's arithmetic is reproduced rather than approximated: the CPU code is compiled without
contraction, the kernel computes in 64-bit floating point with `precise` (no fused multiply-add,
no reassociation) and rounding to nearest in its execution mode, so an addition, subtraction or
multiplication is the CPU's; it is declared an exact kernel without division and so takes the
native way's float controls and conversions where the device passes that way's self-test (see
"Exact kernels in two ways"), else the emulation's conversions.

<!-- MOVED FROM docs/architecture.md 2916-2936 -->

The report names the device and the rows it combined (`device`, `device_rows`,
`device_cpu_pixels`). `combine_frames` runs on the same device code (see "Combining frames").
`tests/integration_gpu_test.cpp` compares every rejection with every
combination in grey and colour, linear fit clipping and generalised ESD also over 24 random
stacks of 3 to 40 frames with quantised samples, random limits and sides and 150 frames in strips
within a small memory budget, sensor noise clipping over frames of differing brightness, sky and
noise with every normalisation, every normalisation and weighting, local normalisation, one, two
and 70 frames with frames of zeros and NaN and infinite samples, the spread, number kept and
mean's offset of pixels with no, one and two finite samples, chunks smaller than a strip on 1,
3 and all threads and with the rows shared or all on the device, pixels outside the range, a
device without 64-bit floating point, a device too small for a row, the sum of all of a
chunk's buffers against what the planner allows a row, a device failing in the
middle (also at each step of a chunk: its upload while the kernel before runs, its kernel, the
wait for it with the next chunk uploaded, its download, with two sets of chunk buffers and with
one, the rows all on the device and shared) and cancelling, each with the CPU's result bit for
bit, and any share of the rows (forced
from a tenth to all, and measured over two runs) with one strip and with many, grey and colour; a
device slowed for the test by a tenth of a second per row combines only the row it is measured on,
and in the next run none, which the report says (a bound on rows, not on time);
`cli.integrate_gpu_result*` compare the files of the command line. `engine_benchmark integration
devices=cpu,gpu` measures both and prints the same hashes.

## From the command line and Python

## Sources

## See also
