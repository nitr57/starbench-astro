<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Alignment

`star_alignment` · Menu: Preprocessing · Command: `starbench-cli register` · GPU: the frames can be resampled on a device, bit-equal; the rest on the CPU

Between two exposures the sky moves a little on the sensor, and after a meridian flip it stands upside
down. Star Alignment finds the same stars in all frames, chooses one frame as the reference and lays the
others onto it, so that every star has the same pixel in every frame. Only then can the frames be stacked.

## When to use it

- You have calibrated frames of one target and want to stack them with [Integration](integration.md).
  Use Star Alignment after [Calibration](calibration.md) and
  [Cosmetic Correction](cosmetic_correction.md), and after [Debayer](debayer.md) for frames of a colour
  camera.
- You want to combine them with [Drizzle Integration](drizzle_integration.md) instead. It needs only the
  registration record; `record` writes that alone.
- You want new frames on the grid of an earlier stack: take that stack as the reference.
- The panels of a mosaic can be aligned if they share some stars. The result has the size of the
  reference, so what lies outside it is lost. To make one image of the panels use
  [Reproject to Sky Grid](../processes/sky_grid_reprojection.md) and
  [Join Fields](../processes/field_join.md).
- [Preprocessing](preprocess.md) aligns the lights on its own.

No setting is needed for a shift, for a turn by any angle or for a meridian flip. These choices depend on
your frames:

- **Model** (`model`). Projective, the default, falls back to the affine model where the stars show no
  perspective.
  [Which model to take](../methods/star-matching.md#which-model-to-take) compares the three.
- **Distortion** (`distortion`). Switch it on for wide fields whose stars do not meet at the edges of the
  stack. Leave it off where the stars at the edges are lopsided;
  [Distortion spline](../methods/distortion-spline.md#what-it-does-and-when-to-use-it) says why.
- **Channels separately** (`align_channels`). Switch it on for frames of a colour camera whose stars
  become red on one side and blue on the other. The run takes about two to three times as long. See
  [Channel alignment](../methods/channel-alignment.md#when-to-switch-it-on).
- **Interpolation** (`interpolation`). Lanczos-3 keeps stars sharpest. Bilinear leaves no dark rings and is
  a little softer. [Interpolation](../methods/interpolation.md#which-interpolation-to-take) has more.
- **Drizzle instead.** If the stars of the reference are narrower than 1.6 pixels (median FWHM), resampling
  widens them noticeably, and Star Alignment warns. Drizzle Integration works from the frames without
  resampling them.

## In the program

Process › Preprocessing › Star Alignment opens a window for a list of frames. Add Open Images...,
Add Files..., Add Folder..., Browse... or dropping files on the window fill the list. The check box in
front of a frame says whether it is used. An open image is taken with its current layers and header when
the run starts.

Review... opens [Frame Review](frame_review.md) on the frames of the list; those it rejects are unticked here.
It is disabled while open images are in the list.

**Reference.** With Automatic the run chooses the frame itself. With Marked frame it takes the first frame of
the list, or the one you marked with Set as Reference; that frame must be in use. With Open image you choose
the image under Reference image. If it is not one of the frames, no result is made for it.

**Destination** says where the results go. The window offers two choices more than the table below:

| Destination | Result |
|---|---|
| Registered frames | files |
| Frames and record | files and the registration record |
| Record only | the registration record |
| New images | an open, unsaved image for each frame; no files |
| Files and new images | files, and each result opened as well |

With New images all results are held in memory together. A record needs a file for every frame, so the
two choices with a record are refused while open images from the list are in use. Suffix is switched off with
Record only, the output folder with New images. Ringing limit is switched off with Bilinear and Nearest.
If you add open images to an empty list and no output folder is set, Destination changes to New images.

**Align** starts the run. If something is missing, a line in the window says what, and Align stays
disabled. After the run the list shows for each frame (for the reference only stars, FWHM and result):

- **Stars** and **FWHM**: how many stars were found and their median width in pixels.
- **Pairs** and **RMS**: how many of them have a partner in the reference, and how far these miss it.
- **Shift** and **Rotation**: how the frame lies against the reference.
- **Result**: `reference`, `registered`, `registered, distortion` if the distortion model was kept,
  `failed`, `left out` or `not started`. Its tooltip gives the reason, or the shifts of the channels.

A summary, a line for each frame and the warnings go to the console. Cancel, or closing the window, which
asks first, stops the run: finished files stay, and no new images open.

The window keeps its options and the suffix for the next time, except the image chosen under Reference
image and the destinations New images and Files and new images. Keep as Icon stores all of them, with the
frames and the output folder, on the workspace.

## Frames and files

**Frames.** Grey and colour frames can be aligned. Their size may differ from that of the reference. A
frame whose colours are still in a colour filter pattern is aligned as it is, but its colours are mixed.
The result is a grey image without a colour pattern, and the run warns. Debayer such frames first, unless
you want only the record for Drizzle Integration, which takes the colours from the frames themselves.

**Results.** Each result has the size and the grid of the reference and holds 32-bit floating point
samples. It is named after its frame with the suffix `_registered`: `input.xisf` gives
`input_registered.xisf`. An open image gives its whole name with the suffix. With `format` set to `input` a
frame that is neither FITS nor XISF gives a FITS file. The samples of the reference are not changed; only
with `align_channels` are the red and blue of a colour reference moved onto its green.

**Header.** The result keeps the header of the frame, with these changes. Only those of the colour filter
pattern and of HISTORY apply to the reference, and its HISTORY says only that it is the reference and how its
channels were aligned.

- An astrometric solution is replaced by that of the reference, since the pixels are now those of the
  reference. If the reference has none, the result has none.
- The keywords of the area all frames cover are removed.
- BAYERPAT, XBAYROFF and YBAYROFF are removed from frames with a colour filter pattern.
- The pixel size and pixel scale (`XPIXSZ`, `YPIXSZ`, `PIXSIZE1`, `PIXSIZE2`, `PIXSCALE`, `SCALE`) are
  multiplied by the measured [scale $s$](#shift-rotation-and-scale) if $s$ differs from 1 by at least 0.5 %.
  They then hold for the pixels of the reference, as its astrometric solution does. Smaller differences can
  come from the error of the match, from refraction or from the focus. They change nothing, so that frames
  of one telescope keep the same values. The keywords also stay if the frame is stretched by more than 2 %
  along one direction, because one number does not describe it.
- A [flux calibration](../methods/flux-scale.md#when-the-image-is-resampled) follows the scale $s$ whatever
  its size.
- HISTORY names the reference and gives the model, the pairs and their residual, shift, rotation and
  scale, the matrix, the distortion model, the interpolation and the alignment of the channels.

**Record.** `registration.json` in the output folder keeps for each frame its state, its stars and its
transformation, with the distortion model and the alignment of the channels. It is written at the end, also
if frames failed or were left out. If it cannot be written, the run ends with an error, and the registered
frames stay. The format is described in [Registration record files](../formats/registration-record.md).

**Frames that fail.** A frame that cannot be read, has too few stars, finds no match or whose result exists
already fails with a message, and the others go on. A frame below the limits of the section Frame
Acceptance is left out in the same way.

**What stops the whole run**, before a frame is aligned:

- the list is empty, or neither images nor a record are asked for,
- the suffix is empty or holds a folder separator,
- files are to be written, and the output folder is missing or cannot be made,
- a result would replace one of the frames or the reference, or two frames would give the same file,
- the record exists and `overwrite` is off, or it would replace a frame, the reference or a result,
- a record is asked for, and open images are among the frames,
- the reference you chose cannot be read, or no star is found in it,
- an option is out of its range.

A result is written under a temporary name and renamed when it is complete, so a run that is cancelled
leaves no partial file. A frame is never overwritten, also not with `overwrite`.

## Parameters

<!-- BEGIN GENERATED PARAMETERS star_alignment -->

`starbench-cli preprocess --set star_alignment.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Reference | `reference` | Stars | one of `automatic`, `marked`, `open_image` | `automatic` | | The frame the others are aligned onto; its grid is the grid of every result.<br>`automatic` (Automatic): the frame with the sharpest stars among those with at least three quarters of the most stars.<br>`marked` (Marked frame): the frame marked as the reference in the list.<br>`open_image` (Open image): an image open in the program, chosen below, such as a stack of an earlier night: not a frame of the list, and not written. It is taken as it is when the run starts. |
| Reference image | `reference_image` | Stars | text of at most 255 bytes: the name of an image | empty | `reference` is `open_image` | The open image the frames are aligned onto, with Reference at Open image: its grid is the grid of every result. |
| Faintest | `faintest` | Stars | real number from 2 to 100 σ | `5` σ | | How far above the noise a star must stand to be found, in noise widths. |
| Largest | `largest` | Stars | real number from 4 to 128 px | `16` px | | Spots of more than this size count as extended objects, such as galaxies, and are not used, unless they are round as a bright star or thin as its spikes. |
| Model | `model` | Matching | one of `projective`, `affine`, `similarity` | `projective` | | The transformation fitted to the pairs of stars.<br>`projective` (Projective): projective where the stars show perspective, as across a meridian flip with a tilted sensor, else affine.<br>`affine` (Affine): shift, rotation, scale and shear; parallel lines stay parallel.<br>`similarity` (Similarity): shift, rotation and one scale only. |
| Distortion | `distortion` | Matching | `true` or `false` | `false` | | Follows with a smooth surface (a thin-plate spline) what the stars show beyond the transformation, such as the distortion of a lens at the edges of a wide field; it is kept only where it predicts pairs it was not fitted to better than the transformation alone. Off by default: on frames with very little noise it can follow lopsided stars at the edges (coma, a tilted sensor) across a meridian flip as well, and then the stack gets no sharper. |
| Channels separately | `align_channels` | Matching | `true` or `false` | `false` | | Aligns the red, green and blue of colour frames each by itself onto the reference's green, or onto the stars of a mono reference, so that the colours of every star lie on each other in the stack: against the dispersion of the air, which moves the colours apart the more the lower the object stands, and the lateral colour of the optics. The reference's red and blue are aligned too. A channel with too few stars keeps the frame's transformation; mono frames are aligned as a whole. Takes about two to three times as long. |
| Mirrored frames | `allow_mirrored` | Matching | `true` or `false` | `false` | | Also matches frames that are mirror images of the reference, such as from another telescope with a diagonal. |
| Least pairs | `minimum_pairs` | Matching | whole number from 4 to 1000 | `6` | | A frame needs at least this many pairs of stars with the reference. |
| Match radius | `match_radius` | Matching | real number from 0.5 to 20 px | `3` px | | How close a star must come to its partner to pair at first, in pixels. |
| Scale tolerance | `scale_tolerance` | Matching | real number from 0 to 1 | `0.1` | | How much the scale of a frame may differ from the reference's, as a share. |
| Interpolation | `interpolation` | Resampling | one of `lanczos3`, `bicubic`, `bilinear`, `nearest` | `lanczos3` | | How the frames are resampled onto the reference's grid.<br>`lanczos3` (Lanczos-3): the sharpest; limited to the range of the samples it reads.<br>`bicubic` (Bicubic): sharp; limited to the range of the samples it reads.<br>`bilinear` (Bilinear): smooth, without dark rings, a little softer.<br>`nearest` (Nearest): the nearest sample, unchanged; for tests. |
| Ringing limit | `ringing_limit` | Resampling | real number from 0 to 1 | `0.3` | `interpolation` is `lanczos3` or `bicubic` | Keeps dark rings from forming next to bright stars: how far a value may go beyond the four nearest samples (more where the frame is reduced by 2 or more), as a share of the step to the lowest or highest sample the interpolation reads; 0 allows none, 1 the whole step. |
| Least stars | `minimum_stars` | Frame Acceptance | whole number from 0 to 100000 | `0` | | Frames with fewer stars are left out, such as frames taken through cloud; 0 for no limit. |
| Widest stars | `maximum_fwhm_ratio` | Frame Acceptance | 0, or a real number from 1 to 10 × | `0` × | | Frames whose stars are wider (median FWHM) than this many times the reference's are left out, such as frames of poor seeing or focus; 0 for no limit, else 1 or more. |
| Most elongated | `maximum_elongation` | Frame Acceptance | 0, or a real number from 1 to 10 | `0` | | Frames whose stars are longer than wide by more than this (median elongation) are left out, such as frames with trailing; 0 for no limit, else 1 or more. |
| Largest residual | `maximum_rms` | Frame Acceptance | real number from 0 to 10 px | `0` px | | Frames whose pairs of stars miss their partners by more than this (RMS) after the fit are left out; 0 for no limit. |
| Write | `output` | Output | one of `images`, `images_and_record`, `record` | `images_and_record` | | What is written into the output folder.<br>`images` (Registered frames): each frame resampled onto the reference's grid.<br>`images_and_record` (Frames and record): the registered frames and a registration record of their transformations (registration.json).<br>`record` (Record only): only the registration record (registration.json), no image: the transformations, for an integration that resamples the frames itself. |
| Format | `format` | Output | one of `input`, `fits`, `xisf` | `input` | `output` is `images` or `images_and_record` | The file format of the registered frames.<br>`input` (As the frame): FITS or XISF as the frame is, else FITS.<br>`fits` (FITS): FITS files.<br>`xisf` (XISF): XISF files. |
| Replace results | `overwrite` | Output | `true` or `false` | `false` | | Replaces results that exist already; without it a frame whose result exists fails. A frame is never replaced. |

<!-- END GENERATED PARAMETERS star_alignment -->

The window starts with the values of the table and then keeps the options you last used, with the exceptions
named under [In the program](#in-the-program). The commands differ from the table in these points:

| | `starbench-cli register` | `starbench-cli preprocess` |
|---|---|---|
| `reference` | `--reference` names a file, one of the frames or another; without it the choice is automatic | no effect; the automatic choice, or the light you choose for the target in the Preprocessing window |
| `model` | | `affine` in the preset Quick, `projective` in Balanced and Thorough |
| `distortion` | | on in the preset Thorough |
| `output` | images only; `--record <file>` adds the record, `--transforms-only` leaves out the images | the images are always written; the record unless the value is `images` |
| `format` | `--format fits` or `xisf`; without it as the frame | no effect; the option `--format` of the run decides |
| `overwrite` | | no effect; the option `--existing` of the run decides |
| Suffix | `--suffix` | always `_registered` |
| A frame that fails | `--stop-on-error` starts no further frame | the others go on |

Several frames are worked on at once, as many as the memory (`--memory`) and the threads allow. A frame
that is left out never stops the run, also not with `--stop-on-error`.

## Method

1. The stars of every frame are found and measured, and the reference is chosen (`register_frames`,
   `choose_reference`). [Star detection](../methods/star-detection.md) and
   [Star profiles](../methods/star-profiles.md) describe the measurement.
2. Frames below the limits for stars, width and elongation are left out (`register_frames`).
3. The 2000 brightest stars of the frame are matched with those of the reference, and the transformation is
   fitted to the pairs (`match_stars`). [Star matching](../methods/star-matching.md) describes this, and
   [Distortion spline](../methods/distortion-spline.md) what `distortion` adds.
4. Shift, rotation and scale are read off the transformation (`summarise_transform`). Frames above
   `maximum_rms` are left out.
5. With `align_channels` each colour gets a shift and a scale of its own (`fit_channel`), as
   [Channel alignment](../methods/channel-alignment.md) describes.
6. The frame is resampled once onto the grid of the reference (`resample_frame`). See
   [Interpolation](../methods/interpolation.md) and, for the light the ringing limit would take from the
   stars, [Compensated clamp](../methods/compensated-clamp.md).
7. The header is brought up to date and the file is written; the record follows at the end
   (`register_frames`).

Code: `engine/src/frames/registration.cpp`, functions `register_frames`, `choose_reference` and
`resample_frame`; `engine/src/frames/star_matching.cpp`, functions `match_stars` and
`summarise_transform`; `engine/src/frames/channel_alignment.cpp`, function `fit_channel`.

`faintest` is $t$ and `largest` $L$ under Star detection; `scale_tolerance` is $\tau$, `match_radius` $r$ and
`minimum_pairs` $n_{\min}$ under Star matching; `ringing_limit` is $\rho$ under Interpolation.

## Mathematics

What follows is particular to Star Alignment: the choice of the reference, the limits for frames and the
numbers of the report.

| Symbol | Meaning |
|---|---|
| $N_i$ | Number of stars found in frame $i$ |
| $F_i$ | Median FWHM of these stars in pixels, see [the list and its medians](../methods/star-profiles.md#the-list-and-its-medians) |
| $E_i$ | Median elongation of these stars |
| $R$ | Number of the reference |
| $N_{\min}$, $f_{\max}$, $E_{\max}$, $\delta_{\lim}$ | The limits `minimum_stars`, `maximum_fwhm_ratio`, `maximum_elongation` and `maximum_rms` |
| $T$ | The transformation: it takes a point of the reference to the frame |
| $p_j$, $q_j$ | Positions of the stars of pair $j$ in the reference and in the frame; $J$ is the number of pairs |
| $\delta$, $\delta_{\max}$ | RMS and largest residual in pixels of the frame |
| $c$ | The middle of the reference, half its width and half its height |
| $a$, $b$ | Where $T$ takes a step of one pixel to the right and one downwards from $c$; $a_x$ and $a_y$ are the parts of $a$ along the rows and down the columns |
| $\Delta$, $s$, $\varphi$ | Shift, scale and rotation of the frame |

### Which frame becomes the reference

Only frames with at least three quarters of the most stars are candidates, and of these the one with the
sharpest stars wins:

$$
R = \underset{i}{\mathrm{arg \thinspace min}} \thinspace F_i \quad \text{over all } i \text{ with} \quad
N_i \ge 0.75 \max_l N_l
$$

Code: `engine/src/frames/registration.cpp`, function `choose_reference`.
Starbench's choice: the code gives no reason for the share of 0.75.

If two medians are equal, the smaller $E_i$ decides, then the order of the list. A median that could not be
measured counts as the worst. The limits below are not applied to the reference.

### Which frames are left out

Each limit is off at 0. Otherwise a frame is left out if one of these holds:

$$
N_i < N_{\min}, \qquad F_i > f_{\max} F_R, \qquad E_i > E_{\max}, \qquad \delta > \delta_{\lim}
$$

Code: `engine/src/frames/registration.cpp`, function `register_frames`.
Starbench's choice: few stars point to cloud, wide ones to poor seeing or focus, long ones to trailing; for
the last limit the code gives no reason.

The second and the third are not applied where a median could not be measured.

### The residual of the pairs

$$
\delta = \sqrt{\frac{1}{J} \sum_{j=1}^{J} \lvert T(p_j) - q_j \rvert^2}, \qquad
\delta_{\max} = \max_j \thinspace \lvert T(p_j) - q_j \rvert
$$

Code: `engine/src/frames/star_matching.cpp`, function `match_stars`.
Starbench's derivation: root mean square and maximum of the distances between each star and the place
where the transformation expects it.

All pairs count alike here, although the fit gives bright stars more weight. Many faint stars therefore
raise $\delta$ more than they move the fit.

### Shift, rotation and scale

A projective transformation or one with a distortion model has no single shift or rotation. The list gives
those at the middle of the reference:

$$
\Delta = T(c) - c, \qquad a = T(c + (1, 0)) - T(c), \qquad b = T(c + (0, 1)) - T(c)
$$

$a$ and $b$ are the images of the two axes. Their determinant is the factor by which areas grow, and its
root the scale:

$$
s = \sqrt{\lvert a_x b_y - b_x a_y \rvert}
$$

The rotation is the mean of the angles by which the two axes have turned, taken on the circle, so that
angles near 180° do not cancel:

$$
\varphi = \operatorname{atan2}(\sin \alpha + \sin \beta, \thinspace \cos \alpha + \cos \beta), \qquad
\alpha = \operatorname{atan2}(a_y, a_x), \qquad \beta = \operatorname{atan2}(-b_x, b_y)
$$

Code: `engine/src/frames/star_matching.cpp`, function `summarise_transform`.
Starbench's derivation: for a transformation $T$ made of a turn by $\varphi$, a scale $s$ and a shift, $a$
is $s (\cos \varphi, \sin \varphi)$ and $b$ is $s (-\sin \varphi, \cos \varphi)$, so both angles are
$\varphi$.

If $a_x b_y - b_x a_y$ is negative, the frame is mirrored, and $\beta$ is
$\operatorname{atan2}(b_x, b_y)$. $\varphi$ is given in degrees above -180 and up to 180. $y$ counts
downwards, so a positive angle means that the frame is turned clockwise against the reference as you see
them.

## Edge cases, NaN and colour

- **Places without a source.** A pixel whose place lies outside the frame is NaN, and Integration leaves it
  out. A NaN or infinite sample of the frame stays a hole of its own size, see
  [samples without a value](../methods/interpolation.md#samples-without-a-value).
- **No reference.** If no frame shows a star, there is nothing to choose from: every frame that could be read
  fails with a message that says so. In Preprocessing the step that chooses the reference fails instead, and
  no light of the target is registered.
- **A reference you chose with too few stars.** Without any star the run stops. With a few the run goes on,
  but no other frame finds a match.
- **Colour.** All channels of a frame take the same transformation unless `align_channels` is on. A channel
  with too few pairs keeps the transformation of the frame, and the run warns.
- **`align_channels` on grey frames.** It has no effect on frames without a colour filter pattern. For frames
  with one it measures the stars of each colour, but resamples the frame as a whole. The shifts and scales of
  the colours go into HISTORY and the record, for Drizzle Integration, which moves each colour by itself.
- **Values.** The samples are not normalised or limited to 0 to 1.
- **Selection and mask** have no effect; whole frames are aligned.

A frame that is registered can carry a warning. Look at it before you stack it if

- fewer than 10 pairs carry the transformation,
- the residual $\delta$ is above 1 pixel, as with a distorted or trailed frame,
- its scale differs from that of the reference by more than 1 %,
- it is mirrored,
- it has fewer than 20 stars,
- its stars are more than 1.5 times as wide as those of the reference.

**Undersampled stars.** The run warns once if the median FWHM of the reference is below 1.6 pixels and at
least one frame was resampled. Stars of 1.6 pixels become about 7 % wider and their peaks about 6 % lower
with the defaults; [Compensated clamp](../methods/compensated-clamp.md#what-it-means-for-the-image) has the
numbers for other widths. They keep their light.

Code: `engine/src/frames/registration.cpp`, functions `match_warnings`, `register_frames` and
`undersampled_warning`.

### How close the alignment comes

`tests/star_alignment_test.cpp` aligns made-up star fields with a known distortion. The matrix alone misses
by more than 0.4 pixels at the worst place. With `distortion` the error is below 0.08 pixels and below 0.03
as root mean square, both at least 40 pixels inside the edges of a field of 640 × 480 pixels. On its fields
without distortion the result is the same bit for bit as with the option off.
[Star matching](../methods/star-matching.md#accuracy) has the limits for matching without a distortion.

## GPU

A device resamples the frames with Lanczos-3 and bicubic, with the same bits as the CPU
(`tests/resampling_gpu_test.cpp`). Reading, finding and matching the stars, giving back the light that the
clamp changed, and writing stay on the CPU. The window, the MCP tool and Preprocessing take the device of the
Device menu, the command takes `--device`, and Python takes `device`.

The CPU resamples, and the report says why, in these cases:

- nearest neighbour and bilinear
- a frame whose scale reduces it by 2 or more, or one with more than four channels
- a device without fast 64-bit floating point, or with too little memory
- the rest of the run if the device fails; no frame fails for that reason

The report names the device and how many frames it resampled. See
[GPU exactness](../methods/gpu-exactness.md#registering-frames).

Code: `engine/src/frames/registration.cpp`, function `register_frames`;
`engine/src/frames/resampling_device.h`, type `DeviceResampling`.

The result is the same bit for bit for any number of threads and any memory limit
(`tests/registration_test.cpp`, `tests/star_alignment_test.cpp`).

## From the command line and Python

- `starbench-cli register registered input.xisf input_2.xisf --record registration.json` writes the aligned
  frames and the record into the folder `registered`; see [Command line](../cli.md). The exit code is 3 if
  some frames failed or were left out.
- `starbench.register_frames(["input.xisf", "input_2.xisf"], "registered", record="registration.json")` does
  the same and returns a report with the stars, the transformation and the warnings of each frame; see
  [Python](../python.md).
- `starbench.align_image(reference, image)` aligns one image in memory onto another with the same method, for
  example a luminance that was stacked on its own.

## Sources

The choice of the reference, the limits for frames and the numbers of the list are Starbench's own. The
sources of finding, matching and resampling stand on the pages linked under [Method](#method).

## See also

- [Debayer](debayer.md), the step before for frames of a colour camera
- [Local Normalisation](local_normalisation.md) and [Integration](integration.md), the steps after
- [Drizzle Integration](drizzle_integration.md), which reads the registration record
- [Frame Review](frame_review.md), to look through the frames before or after
- [Preprocessing](preprocess.md), which runs all steps
