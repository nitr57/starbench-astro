<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Drizzle Integration

This page holds text moved from the former documentation and is not rewritten yet.

`drizzle_integration` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1019-1031 -->

Drizzle Integration, after Integration in the Processes list and Process › Preprocessing, combines
the frames of a registration record (Star Alignment with Write: Frames and record or Record only)
onto a finer grid without interpolating them: each pixel of a frame is shrunk to a drop and added
to the output pixels it covers, so undersampled stars come out smaller and the noise is not
smeared. Choose the record, tick the frames to use, and choose the scale (1 to 4 times the
reference's pixels), the drop shrink and the drop's shape (square, point, Gaussian or circular),
and the normalisation, rejection and weights as in Integration. Raw frames of a colour camera
are drizzled straight from their colour mosaic into a colour image, without debayering. A record
whose colour channels were aligned each
by itself drizzles each colour with its own alignment. Drizzle writes the result and its weight
map (how much of the frames reached each pixel) as FITS or XISF and opens the result; pixels no
drop reached are empty, and the console says how many. It needs well-dithered frames: the more
frames and the smaller the drops, the finer the detail.

<!-- MOVED FROM docs/architecture.md 14525-14577 -->

Process › Preprocessing › Drizzle Integration, and its row in the tool panel after Integration,
open one floating window (`drizzle_window.{h,cpp}`) that drizzles the frames of a registration
record with `drizzle_frames` (Drizzle integration) into an output file. It is its own command
rather than a mode of Integration: it takes a record, not a list of registered frames, works on the
frames before registration, writes a file and a weight map instead of opening images, and half of
Integration's options (the combination, the maps, the region, the marked reference) mean nothing
for it; a mode would disable most of one window for the other. As Star Alignment and Integration it
is a `CatalogueCommand` ("drizzle_integration") rather than an engine process: no target line, no
preview, no step of an image's history, and the MCP tools, the command line and Python know no
process of that name (the MCP tool `drizzle_frames`, the command `drizzle` and the function
`drizzle_frames` do the work). Its Keep as Icon keeps its options and the weight keyword as an
icon of the command, with the record, which of its frames are used, the weight-map file and the
output file.

At the top left is the registration record, a read-only field with Choose... (or a `.json` file
dropped on the window), and below it the list of the record's frames: each with a check box that
says whether it is used (frames the record does not list as registered start unticked), its stars,
their FWHM and the residual of its registration from the record, and what the record says of it
(reference, registered, failed, left out with the reason in its tip, or "file missing" when it is
neither where the record says nor in its folder). The frames used are passed to the engine as a
record of those frames only. At the right are the options as a `ParameterForm` of
`drizzle_declaration()` (`drizzle_run.{h,cpp}`): Drizzle (scale, drop shrink, the kernel folded
away), then Normalisation, Rejection and Weights, whose parameters are taken from
`integration_declaration()` with their labels, texts and conditions so that both windows say the
same, plus the reference (the record's or the highest weight), the tolerance and growing of the
rejection (enabled with a rejection), and Output (weight map, open the result, replace files). The
weight keyword and the weight-map file are fields the window adds to Weights and Output; the
weight-map file is empty by default, which puts the map beside the output with `_weights` added to
its name (shown as the placeholder). The line of fixed height below says what keeps the run from
starting (no record or one that cannot be read, no frame used, no keyword name, an output that is
not an absolute FITS or XISF path, whose folder is missing or that exists without Replace files, the
weight map the same file as the output) and after a run what it did until something changes; the
disabled Drizzle button's tooltip always says why. The command row holds Keep as Icon, the output
file with Choose... and Drizzle.

Drizzle runs `run_drizzle` on a thread of the pool: `drizzle_frames`, then the weight map and the
result, each written under a temporary name and renamed when complete (the map is removed again if
the result cannot be written); a cancelled run writes nothing. When it has finished, the list shows
each frame's weight, the share of its samples rejected and "drizzled" or "left out" with the
reason, the console gets the summary and a line per frame, the empty pixels and the warnings
(`drizzle_summary`, `drizzle_report_lines`), and with Open the result the main window opens the
written file. The window keeps its place, folded sections, options and keyword as Star Alignment
does (`drizzle_integration/options`, `drizzle_integration/weight_keyword`). The MCP tool
`drizzle_frames` runs the same with the window's options as its arguments.

`app/tests/drizzle_window_test.cpp` drives the window with five synthetic dithered frames
registered into a record, one of them moved away: a file that is no record, the frames and their
states, the output's problems, the weight-map file and its placeholder, the defaults against the
engine's, the options the choices enable, the keyword; the window opened from the Processes list
and the Process menu after Integration, a run whose files have the same samples as the engine
gives for the window's options and whose result opens, the existing output refused until Replace
files, a run with a frame unticked; Cancel, which writes nothing; the options kept and kept as an
icon; and the tool with its report, its files and its refusals.

## Frames and files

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
| Low limit | `sigma_low` | Rejection | real number from 0.1 to 10 σ | `4` σ | `rejection` is `sigma_clipping`, `winsorised_sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `robust_sigma_clipping` or `robust_winsorised_sigma_clipping` | Samples further below the centre than this many standard deviations are left out. |
| High limit | `sigma_high` | Rejection | real number from 0.1 to 10 σ | `3` σ | `rejection` is `sigma_clipping`, `winsorised_sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `robust_sigma_clipping` or `robust_winsorised_sigma_clipping` | Samples further above the centre than this many standard deviations are left out. |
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
| Tolerance | `rejection_tolerance` | Rejection | real number from 0 to 5 | `0.8` | `rejection` is `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` or `generalised_esd` | How far a sample may differ from the first result beyond its noise, as a share of what the first result's shape allows there: its change across the pixel plus its curvature times the stars' size. The cores of small stars and of stars that are sharper or softer in one frame than in the others stay; 0.8 allows for a FWHM that varies by 30 % from frame to frame. Groups of frames that the integration keeps, as on the two sides of a meridian flip, stay too. |
| Grow | `grow_rejection` | Rejection | `true` or `false` | `true` | `rejection` is `winsorised_sigma_clipping`, `sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`, `percentile_clipping`, `min_max`, `robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` or `generalised_esd` | Also leaves out the neighbours of a rejected sample that differ by more than half the limits: the edges of trails and cosmic-ray hits. |
| From | `weights` | Weights | one of `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `stored`, `formula`, `keyword`, `none` | `noise` | | How much each frame counts in the average.<br>`noise` (Noise): the inverse of the frame's noise variance after scaling: the least noise in the result.<br>`snr` (Signal to noise): the square of the frame's scale over its noise.<br>`psf_signal` (PSF signal): the light of the stars inside their fitted profiles times how concentrated it is, over the noise and the spread of the background: frames through cloud or haze, with softer stars or more noise count less. Read from the header where calibration or debayering wrote it, else measured; where the frames name different profiles, those of another profile than the present one are measured anew.<br>`psf_snr` (PSF signal to noise): the light of the stars squared over the noise squared.<br>`exposure_time` (Exposure time): the exposure time of the header (EXPTIME or EXPOSURE).<br>`stored` (Stored weights): use channel weights or the SSWEIGHT keyword.<br>`formula` (Formula): compute a weight from frame measurements.<br>`keyword` (Keyword): the number in the header keyword named below.<br>`none` (None): every frame counts the same. |
| Weight formula | `weight_formula` | Weights | text of at most 512 bytes | `psf_signal / max(fwhm, 0.1)` | `weights` is `formula` | A non-negative weight per channel. Use fwhm, eccentricity, stars (detected candidates), background, noise, exposure (seconds), psf_signal and snr (PSF signal to noise). When a resumed stack lacks candidate counts for any light, stars counts fitted stars throughout that stack. Zero excludes the frame. Try the formula in Frame Review.<br>Examples: `psf_signal / max(fwhm, 0.1)`; `stars * (1 - eccentricity)`; `exposure` |
| Least weight | `minimum_weight` | Weights | real number from 0 to 0.99 | `0.005` | `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | Frames whose weight is below this share of the highest are left out. |
| Overshooting weights | `weight_overshoot` | Weights | one of `none`, `median`, `leave_out` | `none` | `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | What becomes of a frame whose weight lies far above the others' (beyond the limit below times the upper quartile of the weights; from four frames on): such a weight comes from a noise keyword that does not fit, other settings or a frame without sky rather than from a good frame, and would make one frame most of the result.<br>`none` (Kept): every weight counts as it is.<br>`median` (Median weight): the frame counts with the median weight of the frames.<br>`leave_out` (Left out): the frame is left out. |
| Overshoot above | `weight_overshoot_limit` | Weights | real number from 2 to 1000 × | `10` × | `weight_overshoot` is `median` or `leave_out`, and `weights` is `noise`, `snr`, `psf_signal`, `psf_snr`, `exposure_time`, `keyword`, `formula` or `stored` | The factor of the upper quartile of the weights above which a weight overshoots. |
| Weight map | `weight_map` | Output | `true` or `false` | `true` | | Writes the weight map beside the result: how much of the frames reached each output pixel, by their weights. |
| Crop to the area all frames cover | `crop_to_common_area` | Output | `true` or `false` | `false` | | Crops the result, and the weight map alike, to the largest upright rectangle where the share of the frames below has drops, with the astrometric solution moved along. Off, the whole result is written and records the area in its header; Crop's To the Area All Frames Cover takes it later, as a step that Undo takes back. |
| Frames for the area | `common_area_share` | Output | real number from 0.5 to 1 | `0.9` | | The share of the frames every pixel of the area all frames cover has data from, rounded to whole frames: 1 asks every frame, so that one frame far off shrinks the area; 0.9 lets a tenth of them miss a pixel. The area is found and recorded in the header either way; the samples do not change. |
| Open the result | `open_result` | Output | `true` or `false` | `true` | | Opens the drizzled image once it is written. |
| Replace files | `overwrite` | Output | `true` or `false` | `false` | | Replaces the output file and the weight map if they exist; without it the run does not start. |

<!-- END GENERATED PARAMETERS drizzle_integration -->

## Method

<!-- MOVED FROM docs/architecture.md 5025-5064; 5065-5065 segments 1, 3; 5066-5231 -->

`drizzle_frames` (`starbench/drizzle.h`, `engine/src/frames/drizzle.cpp`,
`drizzle_geometry.{h,cpp}`) integrates the frames of a registration record
(`starbench/registration_record.h`, `docs/formats/registration-record.md`) as they were before
registration, onto a grid finer than the reference's, without interpolating them. The command
line has `drizzle`, Python `drizzle_frames`, the program Process › Preprocessing › Drizzle
Integration (Drizzle Integration below) and the MCP server the tool `drizzle_frames`.

**Method.** A. S. Fruchter and R. N. Hook, "Drizzle: A Method for the Linear Reconstruction of
Undersampled Images", PASP 114 (2002) 144. Every pixel of a frame is shrunk about its centre to a
drop of side `drop_shrink` (0 < p <= 1, 0.8 by default), the drop is mapped onto the output grid
of `scale` output pixels per reference pixel (1 to 4, fractions allowed, 2 by default; the output
is round(scale x reference size)), and each output pixel it covers receives

    I = sum a w d / W,   W = sum a w,

where a is the share of the output pixel the drop covers, w the frame's weight and d the
normalised sample. The paper's factor s^2 is left out, so the result keeps the level of the
samples (a sky of 0.1 stays 0.1 at every scale) and the total light, the integral of I over the
grid, is that of the frames (tested to 2e-3, 2e-4 in practice). W, in units of the reference
frame's weight times output pixels covered, is the weight map. Output pixels no drop reached are
NaN with weight 0; the report gives their number and share per channel, and a warning names the
share and what fills them (a lower scale, larger drops). Integrating registered frames instead
interpolates each frame once and correlates its noise; drizzle adds each sample once, where it
fell.

**Kernels** (`kernel`). `square`, the paper's method and the default: the four corners of the
shrunk pixel are mapped, and the area the quadrilateral shares with each output pixel is computed
exactly (Sutherland-Hodgman clipping to the pixel's row and column bands, then the shoelace
formula), so the shares of a drop add up to its area. `point`: the whole drop into the output
pixel of its centre, for many dithered frames at a scale near 1, where it is fastest and keeps
the most resolution. `gaussian`: a round Gaussian with the square drop's second moment (sigma = p
/ sqrt(12) frame pixels, through the local Jacobian), sampled at the output pixels' centres
within 3 sigma and scaled to the drop's area: smoother, for few frames. `circular`: a disc of
the square drop's area (radius p / sqrt(pi) frame pixels) about the mapped centre, carried through
the local linear map of the transformation (an ellipse on the output grid); each output pixel
within its bounds is mapped back into the frame and the area the disc shares with it there is
computed exactly (`detail::disc_polygon_overlap`: the polygon cut into triangles from the disc's
centre, each the part inside the circle, a triangle, a sector or both), times the map's
determinant. Its shares add up to its area as the square's do, so the weight map keeps its
units; it is round, where the square drop has sharp edges along the frame's rows. An
axis-aligned square is left out: it is only right for frames that are hardly
turned, and a turned frame is the case drizzle is for after a meridian flip. Lanczos kernels are
left out too: they ring and only make sense at scale and drop shrink 1.

**Geometry.** The record holds per frame the matrix from the reference to the frame and, if one
was fitted, the distortion spline (Registering frames); a drop needs the opposite direction.
`FrameToReference` takes the exact inverse of the matrix (its adjugate) and corrects it by the
spline's inverse (`FrameTransform::invert`) interpolated bilinearly from a grid of exact
inversions every 16 frame pixels; cells of that grid that the edge of the spline's bounds crosses,
where its displacement has a kink, are inverted exactly at every point. Without a spline the
mapping is exact. With one, the error against the exact inverse is 7.6e-5 pixels for a distortion
of 3 pixels on a 6000 x 4000 frame turned by 33 degrees, and 0.06 pixels on a 96 x 80 frame with
1.5 pixels of distortion, where the spline bends hard within a few cells (both tested). The output
grid's pixel (i, j) covers scale-th parts of the reference pixels; the reference's astrometric
solution and pixel size follow it (`detail::move_header`, as Resample does).

**Colour mosaics.** A frame whose header names a 2 x 2 colour filter array (BAYERPAT with
XBAYROFF and YBAYROFF, `colour_filter_array.h`) and has one channel is drizzled straight from the
mosaic: each sample is a drop in the channel of its filter only, so the result has red, green and
blue and nothing is interpolated or debayered. Its normalisation, noise and weight are per colour
(green has twice the samples and so about twice the weight map of red and blue). The pattern and
its offsets are those of each frame, so frames of differently cropped sensors fit. Other arrays
(X-Trans) are not known to the program and are refused with the reason. The result has no
BAYERPAT, XBAYROFF or YBAYROFF.

**Normalisation and weights.** These are the integration's (Integrating frames), from the same
code (`frames/integration_frames.h`): the location and scale of every channel (or colour) with the
scale estimator chosen, the scale measured without the frame's smooth background
(`integration_frame_statistics`, so that a sky gradient neither widens it nor raises the frame's
weight), the output and rejection normalisations, the weights from the noise
(NOISE00.. or measured), the signal-to-noise ratio, the exposure time or a keyword, the least
weight, and the reference the record names or that of the highest weight. One difference: the
statistics come only from samples whose centre maps into blocks of 8 x 8 reference pixels that
every frame sees, with a margin of the largest distortion and a pixel, so that dithers and turns
do not change a frame's sky against another's (the other samples count as missing, also in the
fit of the background); with fewer than 1000 such samples in any frame and channel every sample
counts, for every frame alike, and the numbers are those of `integrate_frames` on the same frames.
For frames that see the same sky the difference is the outer blocks: four frames shifted by whole
pixels, two with a gradient of 25 times the noise across them, get scales within 0.3 % and
weights within 0.6 % of `integrate_frames`' on the same frames, and the gradient moves them by
less than 0.2 % (mosaics 1 %). Where the common sky is a strip narrower than a cell of the
background, the fit cannot tell a gradient across the strip from the sky, and that part of the
gradient stays in the scale. The rows of a mosaic's statistics are taken in pairs, so that each
colour has samples whatever the frames' height. Whether the common sky has enough samples is
counted from the frames' places alone, before a sample is read. Samples that are not finite or
that the range rejection leaves out count as missing: weight 0, never NaN in the result. Local
normalisation (Normalising frames locally) is not offered, neither as the switches nor as the
normalisation `local` (a `ParameterError`): its maps are made for the registered frames on the
reference grid, while drizzle works on the frames as they were taken. Multiplicative with scaling
and the weights `psf_signal` and `psf_snr` are offered (the PSF weights from the frames' keywords
or measured on the unregistered frames, not for colour filter array mosaics); large-scale
rejection is not, as drizzle has no stack of samples per pixel (a `ParameterError`). The defaults
stay those of Drizzle Integration.

**Rejection.** Drizzle has no stack of samples per output pixel to reject from. Outliers are found
as the drizzle programs of the Space Telescope Science Institute find cosmic rays (A. M. Koekemoer
et al., "MultiDrizzle: An Integrated Pyraf Script for Registering, Cleaning and Combining Images",
The 2002 HST Calibration Workshop, 337; the step driz_cr of the DrizzlePac Handbook): a robust
first result, mapped back into every frame, is compared with each sample. Here the first result
is the integration (`integrate_frames`, with the rejection, its limits, the scale estimator and
the sensor chosen) of the frames as read, resampled onto the reference grid with Lanczos-3 and a
ringing limit of 0.3, written to temporary files in `temporary_directory` that are removed in
every case. It judges the samples in the rejection normalisation of the drizzle's statistics, as
an integration of the same frames with the same options judges them: each frame's normalisation,
k (v - offset) + reference, goes to `integrate_frames` as local normalisation data with the same
offset B everywhere, the form in which it takes a normalisation per frame, so that sensor noise
clipping maps the centre back into each frame's own units; without rejection normalisation the
frames go as they are. The first result is in the rejection normalisation too, since every sample
is judged against it, and unweighted, since the noise of a frame resampled by a fraction of a
pixel is smoothed and a weight measured on it would follow its shift; the drizzle itself combines
the samples in the output normalisation. On three exposures of a flat sky at 0.1, 0.2 and 0.3
with additive rejection normalisation and none for the output, a hot pixel is the only sample
rejected (judged as they are, two thirds of the samples would be). The resampling is
`resample_frame`'s with the plain clamp, its light not given back (Resampling: giving it back
lowers the cores of undersampled stars, whose samples are then rejected; on the drizzle tests'
undersampled stars the worst star lost 5.3 % of its light with it, 2.0 % without), and except
for the kernel's sines (`detail::resample_first_pass`): they are
evaluated at the first tap of an axis and follow for the other taps by the addition theorem,
which saves most of the sines and leaves the weights within a few units in the last place of a
double of `resample_frame`'s: of 4.3 billion samples of synthetic mono, colour and mosaic frames
of 8 and 26 megapixels, 8 differ, each by one unit in the last place of its float. A mosaic is
first made
three channels by filling each missing colour with the mean of its nearest samples of that colour,
for the first result only. It is "blotted" back to each sample with a Keys cubic (a = -0.5) over
the 4 x 4 nearest pixels, renormalised over those that are finite (a sample with less than a
quarter of the weights is not judged). A sample, normalised for the rejection, is rejected beyond
sigma_low or sigma_high times its noise (the frame's, times the scale of its rejection
normalisation), plus `rejection_tolerance` (0.8) times what the first result's shape allows
there: its change across the sample's pixel (the largest minus the smallest of the central 2 x 2,
or of all 16 for a mosaic) plus its curvature, the Laplacian from the second differences of the
Keys rows and columns, times the larger of a sample's area (1 pixel², 4 for a mosaic) and the
stars' variance (sigma² of the median FWHM the record's frames were measured with, reported as
`rejection_fwhm`); both terms are doubled for a mosaic. The first term covers a shift by a share
of a pixel; the second a star that is sharper or softer in one frame than in the first result: a
Gaussian whose variance grows by dv changes by dv / 2 times its Laplacian, so the term lets the
variance change by 2 x the tolerance times itself (0.8: a FWHM that varies by 30 %), and a
pixel's area stands for the blur of undersampling. The Laplacian is first lessened by its noise
(sqrt(20) times the sample's noise over the square root of n, halved for a mosaic) and by the
curvature the sample makes in the first result itself (4 / (n - 1) times its deviation, 3 in a
mosaic, whose filled colours spread it), n the samples the first result there was made of (the
fewest kept, as below, not all the frames: of 0.1, 0.1, 0.19 and a fourth frame without a sample
the outlier makes a third of the first result, not a quarter), so that a hot pixel or cosmic-ray
hit does not raise its own limit; at an edge or a
hole, where a tap is missing, it is not taken. A sample whose point on the reference is not finite
or lies 2^52 pixels or more away, as on the horizon of a projective transformation, is not judged,
and none of its drops is made. A sample counts as unusable beyond 2^100 as read
or normalised (normalised samples are held as floats), and where its drop on one output pixel
goes beyond 2^100: the normalised sample (at least 1, for the weight the drop adds) times the
frame's weight times the most of the drop one pixel can take. That is 1 for a point or a square,
which covers at most the pixel; a Gaussian drop can lay its whole area on one pixel, so each of
its samples is bounded by the larger of 1 and its drop's area on the output, |det| x drop^2 of
the local map the drop itself uses (a frame whose pixels are 1.125 reference pixels wide gives
1.27 at scale 1). The bound is safe rather than exact: a drop that spreads over several pixels,
or a Gaussian drop smaller than a pixel, is bounded as if one pixel took a share of 1 of it, so a
sample whose drop would just have fitted can be rejected. So the float sums (largest about
2^128) keep a factor of 2^28 for the number of frames. The frames' statistics (location, scale
and noise) leave out the samples beyond 2^100 as read, but not those that only normalisation,
the frame's weight or the drop's area take beyond it, which the statistics themselves decide;
the PSF signal is measured on stars and does not leave them out. On synthetic series of 32
dithered frames (drop 0.9,
FWHM 1.2 to 5 pixels) undersampling alone harmed the cores of up to 5 % of the stars at FWHM 1.2
with the earlier rule (the change across the pixel alone, tolerance 1.2) and none from 3 up, a
FWHM varying by ±20 % alone none up to 2 and up to 37 % at 5, both together 10 to 44 %; the
curvature term keeps all of them up to FWHM 5 at ±20 % (at ±30 %, 9 % at FWHM 4), and of RGGB
mosaics all from FWHM 1.5 up, at 1.2 all but 1.8 % (22 % before). With `grow_rejection`
the 8 neighbours of a rejected sample go too where they deviate by more than half their limits on
the same side, the edges of trails and cosmic-ray hits. The limits are never narrower than
sigma_low or sigma_high times the spread the first result's integration let stand at the sample's
point: per pixel the standard deviation of the samples its rejection kept
(`detail::integrate_frames_with_spread`, the CPU's bits on a GPU device too), read with the same
Keys weights as the first result, less the share the sample itself would make of it (of the sum of
the squares about the mean, (n - 1) s², a sample d from it takes d² n / (n - 1)). d is taken from
the mean the spread is about: the first result plus the offset of that mean from it, which the
integration returns with the spread (the first result is that mean rounded to a float, or
weighted, or a median), read as the spread is; what is left within the rounding of the spread and
the offset to floats is no spread, so that of 0.5, 0.5 and 0.5 + 2u (u the spacing of floats
there), whose mean the first result holds as 0.5 + u, the outlier leaves none and is rejected while
the two others, 2u / 3 from the mean, keep theirs. n is the number
of samples the spread was made from, which the integration returns with it (a 16-bit count per
pixel, the CPU's bits on a GPU device too): the fewest that any pixel the point reads with a weight
other than 0 kept, since a count read between pixels counts no samples and the fewest never makes
the share smaller than at a pixel the point reads; with fewer than three nothing is left to widen
the limits. Taken out as one of all the frames, a lone outlier where a frame has no sample (an
edge of the registration, a hole) or where the integration rejected one made a spread for itself:
of 0.1, 0.1, 0.19 and a fourth frame without a sample, 0.19 kept a high limit of 0.12 for its
deviation of 0.06, where the two others leave no spread at all. A sample whose own frame's sample
there the integration rejected has its share taken out too, though it is not in the spread: which
frame a pixel's rejection took is not kept (a bit per frame and pixel), and the share only narrows
the limits of a sample the integration rejected.
`integrate_frames` measures the spread of a pixel from its own samples, so where the frames fall
into groups that differ by more than their noise and the integration keeps both, as a glow by a
bright star that differs between the two sides of a meridian flip, the drizzle keeps them too;
judged against the noise alone the smaller group was rejected, and with groups of equal size both,
leaving holes. Samples the integration rejected, trails and hot pixels, are not in the spread, and
a lone outlier among few frames that the integration kept (it keeps a hot pixel among three
exposures) makes the spread by itself and is still judged against the noise, also where other
frames have no sample (tests/drizzle_test.cpp). On 66 and 67
dithered frames in two groups, the second turned by 180 degrees with a smooth patch of 10 to 60 %
of the sky: groups of 39 and 28 at 10 % and of 33 and 33 at 30 and 60 %, which the integration
keeps, kept 17 %, 0 and 0 % of the patch's light before and all of it now; 60 and 7 at 60 % and a
cloud's edge darkening a third of the frames by 30 %, which the integration rejects, are rejected
as before (1 % and 0.5 % of the patch left before, 1 % and 1.2 % now); where the integration
rejects a group only in part, the first result, made from resampled frames whose noise is
smoothed, may keep more of it (44 and 22 at 10 %: the integration 81 %, the drizzle 99 %). The
outlier tests below leave exactly the outliers they left before. Rejection needs 3 frames; with
fewer it is not applied and a warning says so. Satellite trails, cosmic-ray hits and hot pixels
are gone in the tests, a faint blob keeps 99 % of its light and the stars lose less than 0.5 %.

<!-- MOVED FROM docs/architecture.md 5281-5292 -->

**Header and report.** The result is 32-bit floating point with the record's reference frame's
header: its astrometric solution and pixel size (XPIXSZ, YPIXSZ) scaled to the grid, NCOMBINE the
frames drizzled, no NOISE00.. (the noise of a drizzled image is correlated differently), no
pattern of a colour filter array, and HISTORY entries with the scale, drop shrink, kernel,
normalisation, weights and rejection (with the stars' FWHM its curvature was scaled to). If the
reference frame was left out, the header is that of
the frame the others were normalised to, without a solution, and a warning says so. The report
gives per frame of the record whether it was drizzled or why not (the record's status, a missing
file, another size than the record says, another kind than the reference's), its statistics,
weight, normalisation, rejected samples low and high, unusable and dropped samples; and per
channel the empty pixels, their share and the median weight. `find_recorded_frame` finds a frame
as the record gives it or else in the record's folder.

## Choices

<!-- MOVED AND REWORDED FROM docs/architecture.md 5294-5312 segments 8 reworded, 9 -->

Starbench's choices: the corners through the exact inverse of the
whole transformation including the spline, flux kept by the area rather than by renormalising,
the rejection judged per sample against the blotted first result with the noise model of the
integration, uncovered pixels NaN rather than filled, and every frame drizzled once into one
result rather than into a file of its own.

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 5294-5312 segments 1 reworded, 2, 3, 4 reworded, 5, 6 reworded, 7 -->

**Published method.** [Fruchter and Hook](https://arxiv.org/abs/astro-ph/9808087)
describe weighted reconstruction from dithered frames. [STScI's AstroDrizzle][astrodrizzle]
documents square, Gaussian and circular top-hat kernels and masks for cosmic rays.
Siril (team free-astro, GPL-3.0-or-later,
https://siril.org; its drizzle files are the BSD-3-Clause code of the Association of Universities
for Research in Astronomy) and Seti
Astro Suite Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro) were read. No code of either is used here.
Taken from them: the exact square as the default and a Gaussian as an option, a first result from
an ordinary integration for the rejection, the frame's own pattern and offsets for mosaics, and
the weight map beside the result.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15167 -->

[astrodrizzle]: https://drizzlepac.readthedocs.io/en/deployment/astrodrizzle.html

## See also
