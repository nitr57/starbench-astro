<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Registration record files

A registration record keeps what a registration found for each frame: the reference, and for
every frame its status and the transformation from the reference to the frame, with the
distortion model when one was fitted. [Star Alignment](../procedures/star_alignment.md) writes one into its
output folder (`registration.json`) when the output is "Frames and record" (the default) or "Record only";
the command line writes one with `starbench-cli register --record` (and `--transforms-only`), Python with
`register_frames(..., record=...)`, the MCP server with its tool `register_frames`.
[Preprocessing](../procedures/preprocess.md) writes one for each target it aligns when Star Alignment's
`output` is one of these two.

[Drizzle Integration](../procedures/drizzle_integration.md) resamples the original frames itself and reads the
transformations from the record.

## Format

A file is a JSON object in UTF-8 with these fields. The list says which can be missing.

- `format`: always `"starbench-registration"`.
- `version`: a whole number: `1`, or `2` when a frame has `channels` (below), so that a reader
  that knows only version 1 refuses the record instead of mapping every colour with the frame's
  transformation.
- `coordinates` (optional): a text that says how positions are given: pixels, x to the right, y downwards,
  the centre of the top left pixel at (0.5, 0.5). It is for the human reader; a reader does not
  check it.
- `reference`: `{"path": …, "width": …, "height": …}`, the reference frame and its size in
  pixels. The transformations map points of this grid. Where the reference was an image open in
  Starbench, the run takes it from memory and writes no file of it. `path` is then `null` and two fields
  follow: `open_image`, the name the image had in the program when the run started, and `header`, its header
  keywords as the run took it, with its astrometric solution, each as
  `{"name": …, "kind": …, "value": …, "comment": …}` with the
  kind `"none"` (value `null`), `"logical"`, `"integer"`, `"real"` or `"text"`. The value of an
  integer is the text of its decimal digits (`"9000000000000001"`), so that every whole number of
  64 bits reads back exactly, beyond the range in which a JSON reader's double holds them; a
  reader also takes a JSON number that is whole and below 2^53 in magnitude. A drizzle
  integration takes that header for its result as it would take the reference frame's.
- `frames`: an array with one object per frame, in the order of the run.

Each frame has these fields. Only `input` and `status` are required; the program writes all of them, but
`candidates` only for a frame whose stars were measured.

- `input`: the path of the frame as it was given.
- `output`: the path of the registered frame, or `null` when none was written (a record only, or
  a frame that was not registered).
- `status`: `"registered"`, `"failed"`, `"rejected"` (left out by the limits of the frame
  acceptance) or `"not_started"` (the run stopped before it).
- `error`: why the frame failed or was left out, or `null`.
- `reference`: `true` for the reference frame, whose transformation is the identity; missing means
  `false`.
  When several input paths point to the same file, registration prefers the exact path
  chosen as the reference. It checks file identity only if that path is absent from the list.
- `width`, `height`: the size of the frame in pixels, 0 if the frame could not be measured.
- `stars`: the number of stars measured in the frame.
- `candidates`: the number of candidates the star detection found in the frame, before their profiles were
  fitted. Weights that count them need it. Older records do not have it.
- `median_fwhm`, `median_elongation`: the medians over the stars measured, the FWHM in pixels; `null` where
  they were not measured.

A registered frame has also the following. `pairs`, `rms_residual`, `model` and `matrix` are required.

- `pairs`, `rms_residual`: the pairs of stars the transformation was fitted to and the root mean
  square of their residuals in pixels of the frame.
- `model`: `"similarity"`, `"affine"` or `"projective"`, the model fitted.
- `matrix`: 9 numbers, a 3 x 3 matrix row by row. A point (x, y) of the reference lies in the
  frame at (x' / w, y' / w) with (x', y', w) = matrix (x, y, 1), plus the distortion below.
- `distortion`: `null`, or the correction of the distortion that the matrix leaves, in pixels of
  the frame:
  - `centre` [cx, cy] and `scale` s: the point (x, y) of the reference is first held to the
    rectangle `bounds` [left, top, right, bottom] of the nodes (in reference pixels), then taken
    to u = (x - cx) / s, v = (y - cy) / s;
  - `affine_x` [a0, a1, a2] and `affine_y` [b0, b1, b2], and `nodes`, each [ui, vi, wxi, wyi]: the
    correction is

        dx = a0 + a1 u + a2 v + sum_i wxi phi(ri),   dy = b0 + b1 u + b2 v + sum_i wyi phi(ri),

    with ri the distance from (u, v) to (ui, vi) and phi(r) = r^2 ln r (0 at r = 0), a thin-plate
    spline [S1]; [Distortion spline](../methods/distortion-spline.md) says how it is fitted;
  - `smoothing` (optional): the smoothing the fit chose (for the human reader);
  - `largest` (optional): the largest correction found at the nodes and on a grid of 17 x 17 points
    over the bounds, in pixels.

  The point in the frame is then (x' / w + dx, y' / w + dy).
- `channels` (version 2, only when the colour channels were aligned each by itself: Star
  Alignment's Channels separately, `register --align-channels`, `align_channels=True`): an array
  of three objects, red, green and blue, each how its channel lies against the frame's
  transformation:
  - `fit`: `"shift_and_scale"`, `"shift"` (too few pairs for the scale) or `"none"` (too few
    stars: the channel keeps the frame's transformation, with shift 0 and scale 1);
  - `shift` [sx, sy] in pixels of the frame and `scale` k: the point of the frame (px, py) found
    above becomes, for this channel, (cx + k (px - cx) + sx, cy + k (py - cy) + sy) with (cx, cy)
    = (width / 2, height / 2), the centre of the frame;
  - `shift_error`, `scale_error`: their standard errors; `stars`, `pairs`, `rms_residual`: the
    stars found in the channel, the pairs with the reference's green channel the fit rests on (with
    `"none"`, those that were found) and their residual in pixels. These are for the human reader and optional.

  Drizzle Integration maps each colour, of a debayered frame or of the pixels of a colour mosaic,
  with its channel's transformation. [Channel alignment](../methods/channel-alignment.md) says how the
  channels are measured.

Numbers are written with the shortest text that reads back to the same double, so a record written
by this version, read and written again, gives the same file. A value that is not finite is written
as `null`.

The inverse, from a point of the frame to the reference, is the inverse of the matrix refined by
fixed-point iteration where there is a distortion
([The way back](../methods/distortion-spline.md#the-way-back)).

## Example

```json
{
  "format": "starbench-registration",
  "version": 1,
  "coordinates": "pixels; x to the right, y downwards, the centre of the top left pixel at (0.5, 0.5)",
  "reference": {"path": "lights/light_004.fits", "width": 3000, "height": 2000},
  "frames": [
    {"input": "lights/light_001.fits", "output": null, "status": "registered",
     "error": null, "reference": false, "width": 3000, "height": 2000, "stars": 2412,
     "candidates": 3120, "median_fwhm": 3.21, "median_elongation": 1.08, "pairs": 1874, "rms_residual": 0.071,
     "model": "projective",
     "matrix": [0.99998, -0.00213, 14.82, 0.00214, 0.99997, -9.31, 1e-9, -2e-9, 1],
     "distortion": null},
    {"input": "lights/light_002.fits", "output": null, "status": "rejected",
     "error": "lights/light_002.fits: left out, the median elongation of its stars 1.41 is above the largest 1.3",
     "reference": false, "width": 3000, "height": 2000, "stars": 1950,
     "candidates": 2604, "median_fwhm": 3.6, "median_elongation": 1.41}
  ]
}
```

The program writes each frame over several lines; a reader takes any layout JSON allows.

## Writing

The record is written under a temporary name in the same folder and renamed at the end. An existing record is
replaced only where overwriting is switched on. A record needs a file for every frame; only its reference
may be an open image.

The paths are those the run was given; a record moved to another computer still names the paths
of the first.

## Reading

- **Refused** are a file that is not such a JSON object, one without a required field, one with a field
  of the wrong type (passed over only in `error`, in a frame's `reference` and in a keyword's `comment`),
  and one with a status, a model, a `fit` or a `kind` that is none of the words above. So are a number
  that is not finite in `matrix`, in `shift` or in the `centre`, `bounds`, `affine_x`, `affine_y` or
  `nodes` of a distortion, and a `scale` that is not above 0. The message begins with "not a valid
  registration record: ". A newer version is refused too: "the registration record is of version 3, newer
  than this program reads (2)".
- **Fields a reader does not know** are ignored without a word. A missing `distortion` counts as `null`, and
  `channels` is read in a file of version 1 too.
- **Drizzle Integration** leaves out every frame whose status is not `registered`. It looks for each frame at
  its path. A relative path is looked for in the record's folder too. A frame whose size is no longer the
  recorded one is not used, since the transformation belongs to that size.

## Versions

- **2** adds `channels`. The program writes 2 only when a frame has them, else 1.
- **1** is read as before.

## Sources

- [S1] F. L. Bookstein, "Principal warps: thin-plate splines and the decomposition of
  deformations", IEEE Transactions on Pattern Analysis and Machine Intelligence 11 (1989), 567-585.
  Used for: the thin-plate spline.

## See also

- [Star Alignment](../procedures/star_alignment.md)
- [Drizzle Integration](../procedures/drizzle_integration.md)
- [Distortion spline](../methods/distortion-spline.md)
- [Channel alignment](../methods/channel-alignment.md)
