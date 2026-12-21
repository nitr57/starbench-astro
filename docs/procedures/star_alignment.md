<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Alignment

This page holds text moved from the former documentation and is not rewritten yet.

`star_alignment` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 970-991 -->

Star Alignment, in the Processes list and Process › Preprocessing after Debayer, aligns
frames onto a reference frame by their stars, whatever their shift, rotation and scale (a meridian
flip too), and writes the aligned frames into a folder: add the frames, tick the ones to use, let
it choose the sharpest frame as the reference, mark one, or align them onto an open image (such
as the stack of an earlier night, which is not written itself), and choose the model; a distortion
model (off by default) follows what the optics distort beyond it, and the ringing limit keeps dark
rings away from bright stars while the stars keep their light (0.3 by default, as in the
Preprocessing plan, the sky mosaic and Sky Grid Reprojection; layer transforms, Crop, Rotate and
Resample have no such limit and hold each value within the range of all the pixels it is made
of); where the reference's stars are
undersampled (median FWHM below 1.6 pixels) it warns and points to Drizzle Integration. Frames
that overlap the reference only partly, such as the panels of a mosaic, are aligned too. For
colour frames, Channels separately aligns red, green and blue
each by itself onto the reference's green, so that the colours the air spreads apart at a low
altitude, and the lateral colour of a lens, leave no coloured fringes on the stars of the stack;
the console gives each channel's shift and scale per frame, and a channel without enough stars
keeps the frame's alignment. Frames can be left out by their number of stars, the width or
elongation of their stars, or the residual of their fit, and the window keeps the transformations
in a registration record ([format](../formats/registration-record.md)) beside the aligned frames,
or writes the record alone. The list then shows each frame's stars, shift, rotation and result,
with the reason for a frame left out; the window keeps its options for the next time and can keep
them as an icon.

<!-- MOVED FROM docs/architecture.md 14336-14383 -->

Process › Preprocessing › Star Alignment, and its row in the tool panel between Debayer and Local
Normalisation, open one floating window (`star_alignment_window.{h,cpp}`) that aligns frame files
onto a reference with `register_frames` (Registering frames) into an output folder. As Calibration
and Integration it is a `CatalogueCommand` ("star_alignment") rather than an engine process: it
works on files and changes no open image, has no target line, preview or history step, and
`apply_process` and Python know no process of that name (the MCP tool `register_frames`, the
command `register` and the function `register_frames` do the work). Its Keep as Icon keeps its
options and the suffix, with the frames and the output folder, as an icon of the command.
Preprocessing, in the File menu, registers its
lights with the engine's defaults as before.

At the left is the list of frames (Add Files, Add Folder, drag and drop, Set as Reference,
Remove), each with a check box that says whether it is used, and after a run its stars, FWHM,
pairs, RMS residual, shift, rotation and result (reference, registered, "registered, distortion",
failed or left out, with the reason as the tooltip). At the right the options are a
`ParameterForm` of `star_alignment_declaration()` (`star_alignment_run.{h,cpp}`, which also turns
them into `RegistrationOptions` and `RegistrationOutput` and writes the texts of the results) in
the sections Stars (the reference automatic, marked or an open image (Open images as inputs of
the frame windows, above), the detection limit and the largest star),
Matching (model, distortion, mirror images, and folded the pairs, radius and scale tolerance),
Resampling (interpolation, and the ringing limit, enabled only for bicubic and Lanczos-3), Frame
Acceptance (the four limits) and Output (registered frames, frames and record, or the record
only; format and Replace results). The window's defaults are those of the command line: the
distortion model off (see Distortion: across a meridian flip it follows lopsided stars as well),
the ringing limit 0.3, and the registered frames written with their record, which a drizzle
integration needs. Options a user kept stay as they were. The suffix is a field
the window adds to the Output section; the output folder and Choose... stand in the command row
before Align. With an automatic reference no frame is marked; with a marked one the frame set as
the reference is given to the engine and must be used. A line of fixed height (a `SteadyText`)
says what keeps Align from starting (no frames, none used, the reference not used, no output
folder, a bad suffix, a ratio limit between 0 and 1), and after a run what it did.

Align runs `run_star_alignment` on a thread of the pool with progress and Cancel; closing the
window cancels it, and results finished before stay while none is left half written. When it has
finished the list shows the results, and the summary and a line per frame go to the console
(`star_alignment_summary`, `star_alignment_report_lines`). The window keeps its place and folded
sections as the others do, and its options and suffix in the settings (`star_alignment/options`,
`star_alignment/suffix`) as Integration does; the frames and the output folder are not kept
there (a process icon keeps them). The
MCP tool `register_frames` runs the same with the window's options as its arguments.

`app/tests/star_alignment_window_test.cpp` drives the window with synthetic star fields: the list,
the reference marked and kept when frames before it are removed, the defaults as the engine gets
them, the options the choices enable, the problems that disable Align; the window opened from the
Process menu and listed between Debayer and Local Normalisation; a run with a frame left out
that writes the same frames as the engine and a record that reads back, a second run refused without
Replace results; Cancel before the work starts, which writes nothing; the options and the suffix
kept for the next start and as an icon; and the MCP tool with its report and refusals.

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS star_alignment -->

`starbench-cli preprocess --set star_alignment.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Reference | `reference` | Stars | one of `automatic`, `marked`, `open_image` | `automatic` | | The frame the others are aligned onto; its grid is the grid of every result.<br>`automatic` (Automatic): the frame with the sharpest stars among those with at least three quarters of the most stars.<br>`marked` (Marked frame): the frame marked as the reference in the list.<br>`open_image` (Open image): an image open in the program, chosen below, such as a stack of an earlier night: not a frame of the list, and not written. It is taken as it is when the run starts. |
| Reference image | `reference_image` | Stars | text of at most 255 bytes: the name of an image | empty | `reference` is `open_image` | The open image the frames are aligned onto, with Reference at Open image: its grid is the grid of every result. |
| Faintest | `faintest` | Stars | real number from 2 to 100 σ | `5` σ | | How far above the noise a star must stand to be found, in noise widths. |
| Largest | `largest` | Stars | real number from 4 to 128 px | `16` px | | The size from which spots count as extended objects, such as galaxies, and are not used. |
| Model | `model` | Matching | one of `projective`, `affine`, `similarity` | `projective` | | The transformation fitted to the pairs of stars.<br>`projective` (Projective): projective where the stars show perspective, as across a meridian flip with a tilted sensor, else affine.<br>`affine` (Affine): shift, rotation, scale and shear; straight lines stay parallel.<br>`similarity` (Similarity): shift, rotation and one scale only. |
| Distortion | `distortion` | Matching | `true` or `false` | `false` | | Follows with a smooth surface (a thin-plate spline) what the stars show beyond the transformation, such as the distortion of a lens at the edges of a wide field; it is kept only where it predicts pairs it was not fitted to better than the transformation alone. Off by default: where the stars at the edges are lopsided (coma, a tilted sensor), it follows that across a meridian flip as well and leaves the stack a little less sharp. |
| Channels separately | `align_channels` | Matching | `true` or `false` | `false` | | Aligns the red, green and blue of colour frames each by itself onto the reference's green, so that the colours of every star lie on each other in the stack: against the dispersion of the air, which moves the colours apart the more the lower the object stands, and the lateral colour of the optics. The reference's red and blue are aligned too. A channel with too few stars keeps the frame's transformation; mono frames are aligned as a whole. Takes about two to three times as long. |
| Mirrored frames | `allow_mirrored` | Matching | `true` or `false` | `false` | | Also matches frames that are mirror images of the reference, such as from another telescope with a diagonal. |
| Least pairs | `minimum_pairs` | Matching | whole number from 4 to 1000 | `6` | | A frame needs at least this many pairs of stars with the reference. |
| Match radius | `match_radius` | Matching | real number from 0.5 to 20 px | `3` px | | How close a star must come to its partner to pair at first, in pixels. |
| Scale tolerance | `scale_tolerance` | Matching | real number from 0 to 1 | `0.1` | | How much the scale of a frame may differ from the reference's, as a share. |
| Interpolation | `interpolation` | Resampling | one of `lanczos3`, `bicubic`, `bilinear`, `nearest` | `lanczos3` | | How the frames are resampled onto the reference's grid.<br>`lanczos3` (Lanczos-3): the sharpest; limited to the range of the samples it reads.<br>`bicubic` (Bicubic): sharp; limited to the range of the samples it reads.<br>`bilinear` (Bilinear): smooth, without dark rings, a little softer.<br>`nearest` (Nearest): the nearest sample, unchanged; for tests. |
| Ringing limit | `ringing_limit` | Resampling | real number from 0 to 1 | `0.3` | `interpolation` is `lanczos3` or `bicubic` | Keeps dark rings from forming next to bright stars: how far a value may go beyond the four nearest samples, as a share of the step to the lowest or highest sample the interpolation reads; 0 allows none, 1 the whole step. |
| Least stars | `minimum_stars` | Frame Acceptance | whole number from 0 to 100000 | `0` | | Frames with fewer stars are left out, such as frames taken through cloud; 0 for no limit. |
| Widest stars | `maximum_fwhm_ratio` | Frame Acceptance | 0, or a real number from 1 to 10 × | `0` × | | Frames whose stars are wider (median FWHM) than this many times the reference's are left out, such as frames of poor seeing or focus; 0 for no limit, else 1 or more. |
| Most elongated | `maximum_elongation` | Frame Acceptance | 0, or a real number from 1 to 10 | `0` | | Frames whose stars are longer than wide by more than this (median elongation) are left out, such as frames with trailing; 0 for no limit, else 1 or more. |
| Largest residual | `maximum_rms` | Frame Acceptance | real number from 0 to 10 px | `0` px | | Frames whose pairs of stars miss their partners by more than this (RMS) after the fit are left out; 0 for no limit. |
| Write | `output` | Output | one of `images`, `images_and_record`, `record` | `images_and_record` | | What is written into the output folder.<br>`images` (Registered frames): each frame resampled onto the reference's grid.<br>`images_and_record` (Frames and record): the registered frames and a registration record of their transformations (registration.json).<br>`record` (Record only): only the registration record (registration.json), no image: the transformations, for an integration that resamples the frames itself. |
| Format | `format` | Output | one of `input`, `fits`, `xisf` | `input` | `output` is `images` or `images_and_record` | The file format of the registered frames.<br>`input` (As the frame): FITS or XISF as the frame is, else FITS.<br>`fits` (FITS): FITS files.<br>`xisf` (XISF): XISF files. |
| Replace results | `overwrite` | Output | `true` or `false` | `false` | | Replaces results that exist already; without it a frame whose result exists fails. A frame is never replaced. |

<!-- END GENERATED PARAMETERS star_alignment -->

## Method

## Registering frames

<!-- MOVED FROM docs/architecture.md 4433-4436 -->

Registration brings calibrated light frames onto the pixel grid of one reference frame, so that
they can be combined pixel by pixel. It has four parts: the stars of every frame are found and
measured, the stars of a frame are matched with the reference's without knowing the
transformation, the transformation is fitted to the pairs, and the frame is resampled.

<!-- MOVED FROM docs/architecture.md 4559-4601 -->

**Fit.** With the winner every reference star is paired with the nearest frame star within the
radius (each frame star once, the nearest pair first), the model is fitted to all pairs, and the
pairs are made again with the fit within 5 x the scatter of the residuals (median / 1.1774, the
median of a two-dimensional normal error over its sigma), at least 0.5 pixels and at most
`match_radius`, until the pairs no longer change (at most 20 rounds). The fit is a weighted least
squares fit: a position is uncertain by sqrt(2 / pi) / (signal to noise ratio) pixels along each
axis (the Cramer-Rao bound for a Gaussian profile on uniform noise, K. A. Winick, JOSA A 3, 1986;
it does not depend on the width), plus 0.02 pixels for what the model and the pixels leave and 0.1
pixels for a saturated star, and each pair is weighted by the inverse of the sum of both
variances. So the faint stars, many but each uncertain by 0.1 to 0.2 pixels, do not outweigh the
bright ones: in the test with a third of the stars missing and half the exposure the unweighted
fit was up to 0.14 pixels off the true map, the weighted one stays below 0.1. The models
(`model`) map reference coordinates to frame coordinates with a 3 x 3 matrix:

| Model | Parameters | Fit | For |
|---|---|---|---|
| `similarity` | shift, rotation, one scale (and mirror) | linear | the same optics, no refraction |
| `affine` | 6 | linear | also differential refraction and field rotation over a night |
| `projective` (default) | 8 | Levenberg-Marquardt from the affine fit | a tilted sensor, flips |

Differential atmospheric refraction compresses the field along the vertical by an amount that
changes with the altitude, which a similarity cannot follow and an affine map does to well below a
pixel over the frames of amateur instruments. A sensor tilted a little against the focal plane
maps the sky onto the pixels through a perspective; frames taken on one side of the meridian share
it, so an affine map between them suffices, but after a meridian flip the camera is turned by 180
degrees against the sky and the perspective of the two frames differs. On real frames of a small
refractor (3840 x 2160 pixels, about 1900 pairs each) the affine map left an RMS residual of 0.14 to
0.15 pixels across the flip against 0.04 to 0.06 on the same side; the projective map brought the
flipped frames to 0.06 to 0.08 and left the others as they were. So `projective` is the default,
and it means: projective where the stars show perspective, affine otherwise. The projective fit is
used only with at least 20 pairs and if it lowers the weighted sum of squares S of the affine fit
by an F ratio ((S_affine - S_projective) / 2) / (S_projective / (2n - 8)) of at least 10 for n
pairs (the extra-sum-of-squares test, N. R. Draper and H. Smith, Applied Regression Analysis, 3rd
edition, 1998; 10 is far beyond the 0.1 % point of the F distribution and leaves room for
residuals with heavier tails than normal ones). Perspective terms the stars do not measure would
only add noise towards the corners: in the test with a third of the stars missing and half the
exposure (about 27 pairs) an unconditional projective fit was 0.15 pixels off the true map at the
corners, the affine one below 0.1. The model fitted is reported per frame. The fits work in
coordinates centred on the stars and scaled to a root mean square distance of 1, and solve the
normal equations by Gaussian elimination with partial pivoting (G. H. Golub and C. F. Van Loan,
Matrix Computations). The report gives the pairs, the root mean square and the largest residual
(unweighted, in pixels of the frame), and a summary at the centre of the reference: shift, rotation
(degrees, clockwise as shown, -180 to 180), scale and whether the map mirrors.

<!-- MOVED FROM docs/architecture.md 4750-4795 -->

- *Undersampled stars.* Where the reference's median FWHM is below 1.6 pixels (`undersampled_fwhm`)
  and at least one frame is resampled (not a single reference written as it is, nor a run whose
  other frames all failed before), `register_frames` and `align_image` warn once
  (`undersampled_warning`; Star Alignment's console, the Preprocessing report, the command line,
  Python and MCP): resampling
  widens such stars and lowers their peaks (Lanczos-3 with t = 0.3, over sub-pixel shifts: FWHM
  +36 % and peak 0.81 of the pixel-integrated truth's at 1 pixel, +21 % and 0.86 at 1.2, +7 % and
  0.94 at 1.6, +2 % and 0.97 at 2), while it keeps their light, and Drizzle Integration works from
  the frames without resampling them. 1.6 pixels is where the widening falls to about 7 % and the
  plain clamp's error in star light to 0.5 % on average.
- *Distortion.* With a distortion model the correction is computed on a grid of 16 reference
  pixels, each point alone, and interpolated bilinearly between them (the spline varies over
  hundreds of pixels), so resampling costs little more than without it. The kernel is widened by
  the matrix alone; the reach of the clamp's light takes the derivative of the correction into
  account, the widest over the cells of the grid, so that a map gets the same reach whether the
  matrix or the distortion expresses it (an enlargement by 2 along x expressed by the distortion
  reached 3 pixels instead of 6 before).

**Batches.** `register_frames` takes the frames, the options (reference, detection, matching,
interpolation) and the output (folder, suffix `_registered`, format, `overwrite`, `stop_on_error`,
memory budget) with the rules of `calibrate_frames`: results named after the input with the suffix,
as 32-bit floating point with the input's keywords and ICC profile, written to a temporary file and
renamed; a result that would replace an input, the reference or another result is refused before
anything is read; an existing result fails that frame unless `overwrite`; a frame that fails is
reported with its message and the others go on, unless `stop_on_error`.

- *Frame acceptance* (`RegistrationOptions::acceptance`, every limit 0 for none): a frame is left
  out (`Status::rejected`, with the reason in its error) when it has fewer stars than
  `minimum_stars`, its median FWHM is more than `maximum_fwhm_ratio` times the reference's, the
  median elongation of its stars is above `maximum_elongation` (trailing, wind), or the RMS
  residual of its pairs is above `maximum_rms_residual` pixels. The star limits are checked
  before the matching, the residual after it. The reference is never left out. A frame left out
  never stops the run, also with `stop_on_error`; the report counts them (`rejected`). The ratio
  limits must be 0 or at least 1.
- *Output* (`RegistrationOutput`): `write_images` (on) writes the registered frames; `record`
  names a registration record (a relative path is taken in the output folder) that keeps the
  reference and every frame's status, stars, transformation and distortion model, written
  through a temporary file at the end of the run, also after failures and rejections
  (docs/formats/registration-record.md; `registration_record`, `write_registration_record`,
  `read_registration_record`). Without images ("transforms only") a record is required. An
  existing record is replaced only with `overwrite`, and refused before anything is read
  otherwise.
- *One image onto another.* `align_image(reference, image, options)` aligns an image in memory
  onto another with the same measurement, matching, fit and resampling, and returns the result
  on the reference's grid with its transformation and statistics; Python has it as
  `align_image`.

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
