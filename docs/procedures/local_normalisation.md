<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Local Normalisation

This page holds text moved from the former documentation and is not rewritten yet.

`local_normalisation` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 993-1004 -->

Local Normalisation, in Process › Preprocessing between Star Alignment and Integration, brings
registered frames to a reference pixel by pixel before they are stacked: the brightness of their
stars and the gradients of their sky that are larger than the scale (1024 pixels by default),
while smaller structures, the noise, a satellite trail or the target itself, stay as they are.
The reference is by default an integration of the best frames by their star signal (at most 20),
or the best frame, or a file or an open image you choose; Best by ranks the frames by their PSF
signal weight or their number of stars instead. Add the frames, choose the output
folder and Normalise:
each frame gets a small data file there, and the list shows its star signal, brightness scale,
stars and offsets. Integration uses these files when its Local Normalisation section names the
folder (or "beside the frames"), for the rejection and the result, each of which can be switched
off.

<!-- MOVED FROM docs/architecture.md 14481-14521 -->

Process › Preprocessing › Local Normalisation, between Star Alignment and Integration, opens one
floating window (`local_normalisation_window.{h,cpp}`) that normalises registered frames locally
with `compute_local_normalisation` (Normalising frames locally) and writes their data files for
Integration. Like Integration it is a `CatalogueCommand` ("local_normalisation") with a symbol of
its own (a slope that flattens), not an engine process: no target, no preview, no history step,
and `apply_process`, `describe_process`, the command line's `apply` and Python do not know it. Its
Keep as Icon keeps the options, the reference file and the suffix of the normalised frames as an
icon of the command (Process icons of commands, below), with the frames and the output folder.

At the left is the list of frames (Add Files, Add Folder, drop, Remove; a check box per frame for
whether it is used), and Set as Reference, which makes the selected frame the reference file and
chooses a reference from a file; the reference file's Choose... also offers the open images
(Open images as inputs of the frame windows, above). At the right are the options as a
`ParameterForm` of
`local_normalisation_declaration()` (`local_normalisation_run.{h,cpp}`) in the sections Reference
(best frames, best frame or a file, the reference frames), Model (the scale as a choice of the
offered scales, 1024 by default; the samples per scale; whether the brightness is matched),
Outliers, Stars, Samples and Outputs (normalised frames, truncation, the reference saved into the
output folder as `local_normalisation_reference.fits`, replacing files); the reference file and
the suffix are fields the window adds to the form, enabled only when used. Below are Keep as Icon,
the output folder with Choose, and Normalise, with the line of problems (no frames, none used, no
reference file or one that is not there, no output folder or one that is no full path or is a
file, an empty suffix or one with a folder in it, the lowest usable sample not below the
highest).

Normalise runs `run_local_normalisation` on a thread of the pool with the window's progress and
Cancel (closing the window cancels it; the data files written stay, none half written). Then each
frame's row shows its star signal, its brightness scale (at the middle of the frame, with its change
across the frame where it has one: "1.0234 (4.10 % across)"), the stars it came from, the range of
its offsets, its share of outliers and its status (normalised, invalid, failed, with the reason in
the tooltip), the frames of the reference marked with an asterisk; the summary, a line per frame and
the warnings go to the console (`local_normalisation_summary`, `local_normalisation_report_lines`).
Nothing opens: Integration reads the data files from the same folder. The options, the reference
file, the suffix and the output folder are kept in the settings (`local_normalisation/options`,
`/reference_file`, `/suffix`, `/output_folder`); the frames are not. The MCP tool `normalise_frames`
runs the same without the window.

`app/tests/local_normalisation_window_test.cpp` drives the window with small synthetic frames: a
run through the window whose data files Integration then reads from the folder, with the same
result, bit for bit, as the engine gives; Cancel, the options kept for a window opened again, and
the icon with its fields; and the MCP tool with its report and refusals.

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS local_normalisation -->

`starbench-cli preprocess --set local_normalisation.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Reference | `reference` | Reference | one of `best_frames`, `best_frame`, `file` | `best_frames` | | What the frames are brought to. Its gradients are those of the result.<br>`best_frames` (Best frames integrated): an integration of the best frames by the measure below: a third of them, at least 3, at most the number below; little noise.<br>`best_frame` (Best frame): the best frame by the measure below.<br>`file` (File): the image named below, such as a frame set as the reference or an integration with its gradient removed. |
| Most frames | `reference_frames` | Reference | whole number from 3 to 1000 | `20` | `reference` is `best_frames` | At most this many of the best frames make the reference. |
| Best by | `reference_criterion` | Reference | one of `star_signal`, `psf_signal_weight`, `stars` | `star_signal` | `reference` is `best_frames` or `best_frame` | How the frames are ranked for the reference.<br>`star_signal` (Star signal): the light of the stars and how concentrated it is, against the noise and the background.<br>`psf_signal_weight` (PSF signal weight): the light of the stars inside their fitted profiles, as Integration's weights by the PSF signal judge it; slower.<br>`stars` (Stars): the number of stars: the clearest sky. |
| Scale | `scale` | Model | one of `32`, `48`, `64`, `96`, `128`, `192`, `256`, `384`, `512`, `768`, `1024`, `1536`, `2048`, `3072`, `4096`, `6144`, `8192` | `1024` | | Structures of the frames larger than this follow the reference: the gradients of the sky. Smaller ones, such as satellite trails, stay for the rejection of Integration to judge. Smaller scales follow the reference more closely but take more of the frames' own structures with them.<br>`32` (32 px): structures larger than 32 pixels follow the reference.<br>`48` (48 px): structures larger than 48 pixels follow the reference.<br>`64` (64 px): structures larger than 64 pixels follow the reference.<br>`96` (96 px): structures larger than 96 pixels follow the reference.<br>`128` (128 px): structures larger than 128 pixels follow the reference.<br>`192` (192 px): structures larger than 192 pixels follow the reference.<br>`256` (256 px): structures larger than 256 pixels follow the reference.<br>`384` (384 px): structures larger than 384 pixels follow the reference.<br>`512` (512 px): structures larger than 512 pixels follow the reference.<br>`768` (768 px): structures larger than 768 pixels follow the reference.<br>`1024` (1024 px): structures larger than 1024 pixels follow the reference.<br>`1536` (1536 px): structures larger than 1536 pixels follow the reference.<br>`2048` (2048 px): structures larger than 2048 pixels follow the reference.<br>`3072` (3072 px): structures larger than 3072 pixels follow the reference.<br>`4096` (4096 px): structures larger than 4096 pixels follow the reference.<br>`6144` (6144 px): structures larger than 6144 pixels follow the reference.<br>`8192` (8192 px): structures larger than 8192 pixels follow the reference. |
| Nodes per scale | `samples_per_scale` | Model | whole number from 1 to 32 | `8` | | Nodes of the smooth surface of the offsets per scale length. |
| Match brightness | `match_brightness` | Model | `true` or `false` | `true` | | Scales each frame so that its stars are as bright as the reference's, with a scale that changes evenly across the frame where its stars show such a change, as under a gradient of transparency; off keeps the scale at 1, offsets only. |
| Reject outliers | `outlier_rejection` | Outliers | `true` or `false` | `true` | | Leaves structures out of a frame's background that the reference does not show, such as satellite trails, planes and clouds, so that they do not bend the frame's offsets. |
| Frame limit | `frame_threshold` | Outliers | real number from 0.5 to 50 σ | `3.2` σ | | With outlier rejection: a structure counts when it stands this many noise widths above the frame's background. |
| Reference limit | `reference_threshold` | Outliers | real number from 0.5 to 50 σ | `3` σ | | With outlier rejection: and when the reference stands less than this many noise widths above its own background there. |
| Hot pixel radius | `hot_pixel_radius` | Outliers | whole number from 0 to 4 px | `2` px | | With outlier rejection: a structure that a median filter of this radius removes, a hot pixel, is no outlier; 0 for none. |
| Faintest star | `faintest_star_snr` | Stars | real number from 1 to 1000 | `40` | | The signal to noise ratio a star needs in the frame and in the reference to count for the brightness scale. |
| Rejection limit | `rejection_limit` | Stars | real number from 0.01 to 1 | `0.3` | | Limit of the robust Chauvenet rejection of the stars' flux ratios: smaller rejects more. |
| Aperture | `growth` | Stars | real number from 0.55 to 2.7 | `1` | | The radius of the photometry in half widths of the stars at a tenth of their maximum. The brightness scale is corrected for the light outside it, measured on single stars in a wider aperture. |
| Most stars | `most_stars` | Stars | whole number from 1 to 1000000 | `24576` | | At most this many of the brightest stars. |
| Saturation | `saturation` | Stars | real number from 0.01 to 1 | `0.75` | | Stars with a pixel above this share of the brightest sample do not count. |
| Least stars | `least_stars` | Stars | whole number from 3 to 1000 | `10` | | A frame needs this many star ratios for its brightness scale. |
| Without a scale | `unmeasured_scale` | Stars | one of `skip`, `mark_invalid`, `offsets_only` | `skip` | | What happens to a frame whose brightness scale cannot be measured, such as a frame in cloud.<br>`skip` (Skip): no data file; Integration then stops at the frame unless it may fall back to the global normalisation.<br>`mark_invalid` (Mark invalid): a data file marked invalid; Integration leaves the frame out.<br>`offsets_only` (Offsets only): the scale is set to 1, the offsets are fitted. |
| Lowest | `lowest_usable` | Samples | real number from 0 to 1 | `4.5E-05` | | Samples at or below this take no part, such as the black edges of registered frames. |
| Highest | `highest_usable` | Samples | real number from 0 to 1 | `0.85` | | Samples at or above this take no part, such as the cores of bright stars. |
| Sample spacing | `fill_spacing` | Samples | whole number from 8 to 64 px | `32` px | | Pixels between the samples of the background. |
| Normalised frames | `normalised_frames` | Outputs | `true` or `false` | `false` | | Also writes each frame normalised into the output folder, named with the suffix below, to look at; Integration needs only the data files. |
| Limit to 0 to 1 | `truncate` | Outputs | `true` or `false` | `true` | | Limits the normalised frames to 0 to 1. |
| Save the reference | `save_reference` | Outputs | `true` or `false` | `false` | | Saves the reference used into the output folder as local_normalisation_reference.fits. |
| Replace files | `overwrite` | Outputs | `true` or `false` | `false` | | Replaces data files and normalised frames that exist; without it a frame whose file exists fails. A frame is never replaced. |

<!-- END GENERATED PARAMETERS local_normalisation -->

## Method

## Normalising frames locally

<!-- MOVED FROM docs/architecture.md 2940-2964 -->

Frames of one target taken on different nights, or across one night, differ in more than their
level: the moon, the horizon and light pollution add gradients of their own, and haze changes the
brightness. A global normalisation (one offset and one scale per frame) leaves the gradients, and
the rejection then judges a sample against frames whose sky is brighter on one side, so it rejects
too little where the sky differs and too much elsewhere. Local normalisation brings each frame to
a reference with a map that varies smoothly across the frame:

    v' = k(x, y) (v - C) + B(x, y)

per channel, with a brightness scale k per frame and channel, measured from the stars it shares
with the reference (the same everywhere, or a plane over the frame where the stars show that it
changes across it), the bias C (0), and an offset surface B that matches the frame's large-scale
background to the reference's. Structures larger than the normalisation scale s are matched;
smaller ones, the noise, the stars, a satellite trail and the target itself, are left as they
are. The map is a linear function of the sample, so the noise of a frame is scaled by k alone and
its weights stay meaningful. `compute_local_normalisation` (`starbench/local_normalisation.h`,
`engine/src/frames/local_normalisation.cpp` and `normalisation_model.{h,cpp}`) computes the maps of
a list of registered frames of equal size against one reference and writes each into a data file
of its own (docs/formats/local-normalisation.md); `integrate_frames` applies them (Integrating
frames, above). The command line has `normalise` and the options `--local-normalisation`,
`--no-local-rejection`, `--no-local-output` and `--local-fallback` of `integrate`; Python
`normalise_frames_locally`, `measure_star_signal`, `load_local_normalisation`,
`apply_local_normalisation`, `local_normalisation_path` and the keyword arguments of the same
names of `integrate_frames`; the program Process › Preprocessing › Local Normalisation (Local
Normalisation below) and the MCP server the tool `normalise_frames`.

<!-- MOVED FROM docs/architecture.md 2966-2975 segment 2; 2976-3221 -->

[Bramich et al.](https://arxiv.org/abs/1210.2926) discuss spatial variation
in the brightness scale and sky background. [Landmann, sections C6–C7][landmann] describes
forming a reference from selected registered frames and applying the maps at rejection and
combination. For another example of estimating the background on a grid and interpolating
it with a cubic spline see [Photutils Background2D][phot-grid] and its
[spline interpolator][phot-spline]. The individual steps below are functions in
`normalisation_model.h`, each of which can be tested and tuned separately.

**Scale.** `scale` (1024 pixels by default) is taken to the nearest of the offered scales, the
powers of two and three times the powers of two from 32 to 8192 (32, 48, 64, 96, ..., 6144, 8192;
of two equally near the smaller). The frames must be at least twice the scale each way. The nodes
of the offset surface lie s / `samples_per_scale` apart (8 by default, from 1 to 32: 128 pixels
for 1024); the grid has ceil(width / spacing) x ceil(height / spacing) cells of equal size that
cover the frame, a node at the centre of each.

**The background of a plane** is made the same way for the reference and each frame, on two
grids: fine cells of `fill_spacing` pixels (32 by default, from 8 to 64; at most the node
spacing) and the node cells.

1. Usable samples are finite and lie above `lowest_usable` (4.5 x 10^-5: the empty borders of
   registered frames, dead pixels) and below `highest_usable` (0.85: saturated stars).
2. Each fine cell takes the median of its usable samples (without the outliers of step 4). A cell
   with less than half its samples usable is a hole.
3. Holes are filled in rounds: each takes the mean of its valid neighbours among the eight, as
   they were before the round, until none is left. A plane without a usable sample cannot be
   modelled (a `ProcessError` for the reference, a failed frame otherwise).
4. Outliers of a frame (`outlier_rejection`, on): a sample of the frame is an outlier when it
   stands more than `frame_threshold` (3.2) noise widths above the frame's background, the median
   of the frame's usable samples within `hot_pixel_radius` (2: a square of 5 x 5) does too, so
   that a hot pixel or a cosmic ray, which cannot move a median, does not count, and the
   reference stands less than `reference_threshold` (3) of its own noise widths above its own
   background there. So a trail, a cloud lit by the moon or a star of the frame alone is an
   outlier, a star both show is not. The backgrounds are those of the first pass at the centres
   of the fine cells; the noise widths are the starlet noise estimate of Integrating frames on a
   band of rows in the middle of each plane, over its usable samples. When a frame has outliers,
   steps 2 to 6 run again without them; their share is reported.
5. Each node takes the median of the fine cells whose centres lie in its cell.
6. The background at the nodes is the residual of a multiscale median transform (J.-L. Starck, F.
   Murtagh, B. Pirenne and M. Albrecht, "Astronomical image compression based on noise
   suppression", PASP 108, 1996, 446; J.-L. Starck, F. Murtagh and J. Fadili, Sparse Image and
   Signal Processing, 2010): median filters of the windows 3 x 3, 5 x 5, 9 x 9, ... nodes (radius
   1, 2, 4, ...) one after the other, as many as reach no further than `samples_per_scale` + 1
   nodes (three for 8). A median filter removes whatever is smaller than half its window,
   however bright, and keeps edges, so stars and trails do not leak into the background. The
   plane of a robust least-squares fit (refitted without residuals beyond 3 x 1.4826 x MAD, at
   most 5 rounds) is taken off before the filters and added back after them, and the grid is
   extended beyond its edges point-symmetrically about the edge nodes (v(-k) = 2 v(0) - v(k)), so
   that a background that rises towards an edge keeps rising beyond it: a mirror would fold it
   back and pull the medians at the edge down, and without the plane the extension would double
   the noise of the edge nodes into a slope.
7. The offset at each node is bgR - k bgT, the reference's background less the frame's times its
   brightness scale at the node.

B(x, y) is the interpolating cubic B-spline through the offsets at the nodes, a tensor product of
one-dimensional splines with the natural end condition (M. Unser, "Splines: a perfect fit for
signal and image processing", IEEE Signal Processing Magazine 16, 1999, 22); its coefficients
continue point-symmetrically beyond the outer nodes, so that the surface keeps its slope out to
the edges of the frame (docs/formats/local-normalisation.md gives the evaluation exactly). Nodes
s / 8 apart whose values are medians over windows up to one node wider than s follow structures
of about the scale and larger: in synthetic frames at 8 samples per scale, a Gaussian bump of
standard deviation s / 8 is matched to about 2 %, s / 4 to about 12 %, s / 2 to about 50 %, s
to about 87 % and 2 s to about 97 %.

**Brightness scale.** With `match_brightness` (on) k comes from the stars. The reference's stars
are found once (the photometry of stars at given positions of "Spectral colour calibration"),
their fluxes measured in a circular aperture of `growth` (1, from 0.55 to 2.7) times half the
full width at a tenth of the maximum (0.911 FWHM for a Gaussian, the median FWHM of the stars),
less the background of an annulus from max(3, aperture + 1) to max(3, aperture + 1) + 2 FWHM,
and those of at least `faintest_star_snr` (40, from 1 to 1000) kept as the positions to
measure; at most the `most_stars` (24576) brightest are measured. Stars with a pixel at or above
`saturation_level` (0.75 of the highest sample of the frame, or a sample value with
`saturation_relative` off) are left out, as are blended ones and those at the edges. Each frame is
measured at the same positions (its star nearest to each within 4 pixels), with the same aperture
radius in its own FWHMs, so that a frame of poorer seeing loses about the same share of each star's
light; the aperture correction below takes what still differs.
The ratios F_R / F_T of the stars measured in both with the signal to noise ratio above the limit
are averaged after robust Chauvenet rejection (M. P. Maples, D. E. Reichart et al., "Robust
Chauvenet Outlier Rejection", ApJS 238, 2018, 2): first with the median as the centre and the
68.27th percentile of the absolute deviations as the width, then with the mean and the standard
deviation, each until nothing more is rejected, a ratio being rejected when n erfc(|x - centre| /
(width sqrt 2)) < `rejection_limit` (0.3, from 0.01 to 1; Chauvenet's criterion has 0.5); above
20000 ratios every ratio that fails in a round goes at once, below only the one furthest out. A
ratio that is not a finite number above 0 is left out. Fewer
than `least_stars` (10, from 3 to 1000) ratios before the rejection means the scale cannot be
measured; so do fewer after it, or a k outside 0.05 to 20, where the plane below does not apply
(`measure_brightness_scale`). Then `unmeasured_scale` says what follows: `skip` (default;
the frame fails and no file is written), `mark_invalid` (a file marked invalid, so that integration
leaves the frame out and says why) or `offsets_only` (k = 1, with a warning). Without
`match_brightness` k is 1 for every frame. With 200 stars and a scatter of 2 % in their ratios, k is
known to about 0.14 %; a frame whose stars are fainter by haze gets a k above 1. Steep local
gradients widen the scatter of the annulus backgrounds and so lower the signal to noise ratio of the
stars: fewer pass the limit.

**A scale that changes across the frame.** Haze or thin cloud that thickens towards one side, or
a frame taken low over the horizon, dims the stars more on one side than on the other; one k then
leaves the corners wrong by about half the change across the frame (4 % at the corners of a frame
with a change of 10 %), and that error, a share of the signal, stays in the result and in the
rejection. So the ratios are also fitted with a plane over their positions,

    k(x, y) = k0 + kx (x + 0.5 - W / 2) + ky (y + 0.5 - H / 2)

(pixel x, y of a frame of W x H pixels; k0 is k at the middle), by least squares with the same
robust Chauvenet rejection on the residuals of the plane, which is fitted again after every
rejection (`robust_chauvenet_plane`). The plane is fitted on all the ratios, before and apart
from the mean: the mean's rejection takes the stars at the far sides of a change for outliers,
and its failure (too few left, or a k outside its limits) counts only where the plane does not
apply. Ratios or positions that are not finite are left out of the fit, and stars whose
positions lie on one line, in any direction, fit none: the smallest standard deviation of their
positions in any direction (the minor axis of their spread) must be at least 10^-4 of the frame,
below which the normal equations, of a condition number above 10^8, lose half the digits of a
double and the slope across the line is noise. The plane takes the place of the mean only where
the stars carry it (`scale_plane_applies`): at least `least_stars` ratios kept (and at least 10),
their positions spread over the frame (a standard deviation of at least 0.15 of the width and of
the height; 0.29 for stars spread evenly) and fixing k at every corner at least as well as stars
centred on the frame with that spread each way, slopes that stand out from their errors, a change
across the frame of at least 0.1 % (less than k can be measured to; a frame that is the reference
itself has ratios of 1 but for rounding), and k at every corner within 0.05 to 20. How well the
stars fix k at a corner p is its leverage (p - c)^T S^-1 (p - c), with c the mean and S the
covariance of the kept positions in shares of the frame: the variance of the plane's k there is
that of the mean of the ratios times 1 plus the leverage. It is 6 at the corners for stars spread
evenly and 2 (0.5 / 0.15)² = 22.2 for stars centred with a spread of 0.15 each way, the most that
is allowed; stars along a line across the frame, or in groups that leave most of it empty, reach
far more. A non-positive determinant of the slopes' covariance, which only rounding can give once
the positions pass the line test, leaves no plane rather than an infinite significance. The test
of the slopes is
s^T C^-1 s of the slopes s and their covariance C, with the variance of the ratios taken as the
larger of that of the kept residuals and the square of the 68.27th percentile of the absolute
deviations of all residuals, since the rejection trims the tails and would make a slope look more
certain than the stars allow; it must reach m (p^(-2/m) - 1), m the kept ratios less 3 and p = 10^-3
(twice the critical value of Fisher's F with 2 and m degrees of freedom; 13.8 for many stars).
Otherwise k is the mean as before, bit for bit. A gradient of the sky alone does not move the stars'
fluxes, which are measured above the local background of each star, and so gives no slopes; it goes
into B. With a plane the offsets of step 7 take k at each node, so that the scale is measured first
and the offsets with it.

The choice was made on synthetic frames of 1024 x 1024 pixels, with stars of FWHM 3 measured as
above, with and without 5 % of the ratios made outliers by up to a factor of 2.5, and 64 to 128
frames of other seeds per row; the errors are of k against the truth (the root mean square over
the frames of the error at their corners):

| stars measured | change across | one k | plane where it applies | plane always |
|---|---|---|---|---|
| 10 to 16 | none | 0.79 % | 0.80 % (1 frame of 80 has one) | 0.84 % |
| 15 to 37 | none | 0.50 % | 0.50 % (none has one) | 0.77 % |
| 15 to 37 | 10 % | 3.94 % | 1.05 % | 0.73 % |
| 49 to 101 | none | 0.37 % | 0.37 % (none has one) | 0.53 % |
| 49 to 101 | 2 % | 0.81 % | 0.77 % | 0.52 % |
| 49 to 101 | 10 % | 4.03 % | 0.57 % | 0.57 % |
| 230 to 410 | none | 0.22 % | 0.22 % (none has one) | 0.26 % |
| 230 to 410 | 10 % | 3.88 % | 0.28 % | 0.28 % |
| 230 to 410 | 20 % | 7.82 % | 0.57 % | 0.57 % |
| 830 to 1310 | 10 % | 4.05 % | 0.28 % | 0.28 % |

Without a gradient 1 frame of the 464 got a plane and the rest keep the mean unchanged; with
one the plane takes the place of the mean once the change stands out from the scatter of the
stars. A plane fitted always would double the error of sparse frames without a gradient, and a
surface of the second order, tried as well, was worse than the plane wherever the change is linear
and with few stars (up to 60 % at a corner from 10 to 16 stars). A change that is not linear, such
as the edge of a cloud across the frame, the plane follows in part: from 230 to 410 stars, for a
change of 10 % it leaves 2.2 % at the corners instead of 6.6 %, where a surface of the second
order would leave 0.6 %. A change that rises from the middle to every edge, which no plane has,
keeps the mean. Stars in one corner of the frame alone (a third of it each way) never carry a
plane: without the test of their spread a plane from them would be wrong by up to 25 % at the
opposite corner. Their spread each way is about 0.1 of the frame. Stars in four small groups at
the corners of that third (at 0.01 and 0.33 of each side, a standard deviation of 0.01 each) pass
the test each way with 0.16, but their leverage at the far corner is about 54, and the plane from
them is not safe: on star ratios with the scatter of signal-to-noise ratios from 40 to 400 and 5 %
outliers, 40 to 600 stars and 200 frames per case, the worst error of k over the frame went from
the mean's 3 to 14 % to the plane's 15 to 59 % for a change that rises from the middle to every
edge, and from 4 to 18 % to 6 to 32 % for the edge of a cloud on the far side, while it improved
on a linear change (from 9 % to 2 % for 10 % across and 600 stars). The limit of the leverage
keeps them out, as it keeps out stars within 3 pixels of a diagonal, whose planes were off by 60
to 130 % at worst; for stars spread over the whole frame it changes nothing. Stars that cover
only 55 % of the width (leverage about 25) mostly lose the plane too: it improved a linear change
and doubled the error of one that rises to every edge. The fit takes about one and a half times as
long as the rejection for the mean, little beside the rest of a frame's model.

**Aperture correction.** An aperture of a fixed number of each image's own FWHMs does not hold the
same share of a star's light in a frame whose seeing differs from the reference's: the FWHM of the
fitted Gaussian follows the width of a star only in part where the pixels sample it coarsely or the
profile has wings, and the pixels that the edge of the aperture cuts count with the share of their
area, which for a narrow star is not the share of its light. On synthetic frames (400 stars on 768
by 768 pixels, reference FWHM 3 pixels, stars integrated over the pixels, 8 fields, frame FWHM 0.6
to 1.6 times the reference's) k was off by +1.9 to -0.7 % for Gaussian stars, -0.2 to +0.4 % for
Moffat stars of beta 4 and -1.8 to +1.2 % for beta 2.5; a growth of 2 brought the Gaussian error
under 0.1 % but left beta 2.5 at -0.9 to +0.8 %. Measuring both images with the radius of the wider
one is far worse (-11 to +11 % at growth 1), as a narrow star's aperture then holds nearly all its
light and a wide star's not. So the reference's stars and each frame's are measured a second time,
at the same positions and with the same stars found, in a wide aperture of 2.5 FWHMs (at least half
a FWHM beyond the aperture of the ratios; the annulus from 1 to 3 FWHMs beyond it), and k and its
slopes are multiplied by

    Q = (sum of wide_R / sum of small_R) / (sum of wide_T / sum of small_T)

over the single stars: usable in all four measurements, with a signal to noise ratio of at least 40
in the reference's wide aperture (the quiet reference alone chooses, so that the frame's noise does
not choose the stars), and no other star that the reference shows within the outer edge of the wide
annulus of the wider image. A star whose own ratio lies more than 4 robust standard deviations from
the median is left out (one merged neighbour moved Q by 0.7 % in a test). Q is the classic aperture
correction of stellar photometry (P. B. Stetson, "On the growth-curve method for calibrating
stellar photometry with CCDs", PASP 102, 1990, 932), here as the ratio of the two images'
corrections. It is applied only where it differs from 1 by more than 3 of its standard errors
(linearised in each star's share of the four sums), so that a frame of the reference's seeing, or a
noisy one, keeps the k of the small aperture rather than taking on the noise of the wide one, which
is 2 to 3 times larger. With fewer than 10 single stars (those that enter Q: isolated, usable in
all four measurements, above the signal to noise ratio and not left out by their ratio), or single
stars fewer than 20 % of the stars that could enter Q, single or not (usable in all four
measurements and above the signal to noise ratio: a crowded field, where the light of neighbours,
merged ones too, reaches the wide annulus, and an applied Q made k worse, by up to 27 % without
this limit and 0.6 % with 10 %), or a Q outside 1 / 1.1 to 1.1, k is not corrected and the frame
has a warning that says so, with the count of the single stars and their share of those that
could enter (from 3 such frames on that are more than half of the frames that did not fail,
the run says it once instead and the frames no longer do). The share is taken of these and not of all the reference's usable stars, whose
faint ones the signal to noise ratio leaves out of Q, single or not: a field whose bright stars
all have neighbours could pass with its single faint ones. In the test fields the share is 43 to
80 % (of all usable stars the single ones were 24 to 71 %). The star
signal is not corrected: it ranks frames, and the share of the light in its aperture changes it by
1 to 2 % at most.

On the same frames at growth 1, the mean error of k in % before/after over the 8 fields, for
frame FWHMs of 0.6 to 1.6 times the reference's (Gaussian noise of 0.0005 on a sky of 0.1 in the
frame, a quarter of it in the reference):

| Stars | 0.6 | 0.8 | 1 | 1.25 | 1.6 |
|---|---|---|---|---|---|
| Gaussian | +1.87/-0.02 | +0.65/-0.02 | 0.00/0.00 | -0.41/-0.11 | -0.65/-0.25 |
| Gaussian, FWHM 2 | +3.72/+0.23 | +1.20/-0.02 | 0.00/0.00 | -0.84/0.00 | -1.45/+0.02 |
| Moffat 4 | -0.15/-0.12 | -0.22/-0.18 | -0.01/-0.01 | +0.12/+0.12 | +0.37/+0.37 |
| Moffat 3 | -1.00/-0.32 | -0.60/-0.11 | -0.02/-0.02 | +0.33/+0.33 | +0.83/+0.83 |
| Moffat 2.5 | -1.76/-0.59 | -0.94/-0.20 | -0.03/+0.01 | +0.52/+0.52 | +1.24/+1.24 |
| Moffat 4, mean reference | -3.64/-0.38 | -3.69/-0.32 | -3.50/-0.28 | -3.38/-0.20 | -3.13/-0.73 |

The last row has a reference that is the mean of frames of 0.8, 1 and 1.25 times its FWHM, as an
integration is: its profile is not one of the frames', and k was 3.5 % low at every seeing; at
1.6 times its FWHM the crowding limit kept the correction off in 2 of the 8 fields. The scatter
after is 0.04 to 0.16 % except there and for Gaussian stars at ratios 1.25 and 1.6 (0.25 and
0.44 %), where Q fell short of 3 standard errors in some fields and k kept the error of the small
aperture. For a frame of poorer seeing than the reference's, stars with wings keep the error they
had (up to 0.4 % for beta 4, 1.2 % for beta 2.5): there Q stays within its 3 standard errors or the
crowding limit, as the wide annulus reaches more neighbours. At four times the noise the Gaussian
error after is -0.1 to -0.8 % (before +1.9 to -0.8 %; scatter up to 0.4 %), Q mostly being within
its 3 standard errors. In fields of 1500 and 4000 stars on the same area the correction stays off
in nearly every frame (a warning in each), and k is as before: up to +1.4 to +3.4 % for frames of
1.6 times the FWHM, as neighbours lift the annulus background. The correction measures each
frame's stars once more in the wide aperture at positions already known; it adds about a tenth to
the time of a frame's model. The plane of the scale takes Q as it is, which is the same over the
frame.

<!-- MOVED FROM docs/architecture.md 3236-3290 -->

**Reference.** `reference` chooses it:

- `best_frames` (default): an integration (`integrate_frames`) of the best frames by
  `reference_criterion`: a third of the frames (rounded up), at least three, at most
  `reference_frames` (20, from 3 to 1000), all of them with fewer than four. The integration
  normalises additively for the
  rejection and the result, so that the brightness of the stars in the reference is that of the
  frames, not a ratio of their spreads, which follow their noise as much as their brightness; it
  weights by noise and rejects by the number of frames (none up to 2, min/max up to 5, sigma
  clipping up to 9, winsorised sigma clipping above). Several frames
  carry less noise and fewer gradients of their own into the reference than one: whatever the
  reference shows at large scales, every normalised frame shows too.
- `best_frame`: the best frame by `reference_criterion`.
- `file`: the image `reference_file`, of the frames' size.

`reference_criterion` ranks the frames for the first two: `star_signal` (the default, the star
signal above), `psf_signal_weight` (the PSF signal weight of Integration's weights,
`measure_psf_signal` with the noise of the star signal; it fits every star, so it takes longer)
or `stars` (the number of stars the star signal measured). The report's `weight` is that
measure, against the highest as above.

`reference_output` writes the reference used (FITS or XISF by the extension; with a HISTORY entry
that says what it is). The report and every data file name the reference in words and by its
identity, a SHA-256 of its size and samples, so that integration refuses frames normalised to
different references.

**Outputs.** Each frame's data file is `<name>.sbnorm` in `output_directory`, or beside the frame;
with `write_normalised_frames` the normalised frame too, as `<name><normalised_suffix>.<its
extension>` (`_n`; `.fits` for a camera raw file, `normalised_path`), every finite sample other than 0 replaced by k(x, y) (v - C) + B and limited
to 0 to 1 with `truncate` (on); NaN, infinities and 0 (no data) stay. `apply_local_normalisation`
applies data to an image in the same way. Files that exist are replaced only with `overwrite`;
otherwise that frame fails. The report gives per frame the status (normalised, invalid, failed
with the reason), the star-signal weight, per channel k at the middle, its change across the
frame (`brightness_change`: (|kx| W + |ky| H) / k0, corner to corner; 0 for one k), the stars it
came from, the smallest, median and largest offset, the share of outliers, and the files
written; for the run the scale, the grid, the reference and its stars, the frames of the
reference, the counts and the warnings.

**Failures.** A frame that cannot be read, has another size than the first, whose file exists
without `overwrite` or whose scale cannot be measured (by `unmeasured_scale`) fails alone; the
others go on. Options out of range and two frames whose files would be the same are a
`ParameterError`; an empty list, frames smaller than twice the scale, a reference that cannot be
made or read or that has another size, a reference without usable samples, and none of the frames
readable are a `ProcessError`. A reference with fewer usable stars than `least_stars` is a
warning (every frame's scale then fails). Progress runs over the star signal of the frames (only
for `best_frames` and `best_frame`), the reference, its model and the frames; cancellation stops
between and within the frames, and no file is left half written (each is written under a
temporary name and renamed). A frame's data file replaces one from before only once its normalised
frame is written too, so a frame whose normalised frame cannot be written fails and keeps the
data file and the normalised frame of the earlier run as a pair, as the report says (no file
named for it). If the data file cannot be put in place after the normalised frame was written,
that frame is removed again (an earlier one it overwrote is gone too) and the report names no
file and no aperture correction; only if it cannot be removed does the report name it alone,
with the aperture correction its scale holds. The data are checked as the reader
checks a file before anything is written.

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 2966-2975 segment 1 -->

The method follows the published description of the kind of local normalisation that image
integration uses in amateur astronomy: a per-pixel linear map with a constant scale from star
photometry and an offset surface from multiscale median backgrounds, interpolated by a cubic
B-spline, with robust Chauvenet rejection of the star ratios (J. Conejero, E. L. Radice and R.
Sartori, "New Image Weighting Algorithms in PixInsight", PixInsight Reference Documentation,
Pleiades Astrophoto 2022, https://pixinsight.com/doc/docs/ImageWeighting/ImageWeighting.html,
on star-signal weights; the class reference of LocalNormalizationData in the PCL documentation
of PixInsight, Pleiades Astrophoto,
https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1LocalNormalizationData.html, for the
form of the map).

<!-- LINK DEFINITIONS FROM docs/architecture.md 15153, 15154, 15159 -->

[phot-grid]: https://photutils.readthedocs.io/en/stable/api/photutils.background.Background2D.html
[phot-spline]: https://photutils.readthedocs.io/en/stable/api/photutils.background.BkgZoomInterpolator.html
[landmann]: https://sh-cosmiccanvas.s3.us-west-2.amazonaws.com/Resources/20231210_PreprocessingOfRawImageDataWithPixInsight.pdf#page=29

## See also
