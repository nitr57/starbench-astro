<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Alignment

This page is not written yet.

`star_alignment` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
