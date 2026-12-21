<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Registration record files

A registration record keeps what a registration found for each frame: the reference, and for
every frame its status and the transformation from the reference to the frame, with the
distortion model when one was fitted. Star Alignment writes one into its output folder
(`registration.json`) when the output is "Frames and record" (the default) or "Record only"; the
command line writes one with `starbench register --record` (and `--transforms-only`), Python with
`register_frames(..., record=...)`. An integration that resamples the original frames itself,
such as Drizzle Integration (`drizzle_frames`, `starbench/drizzle.h`), reads the transformations
from it; relative paths of frames are also looked for in the record's folder. The code is in
`engine/include/starbench/registration_record.h` (`write_registration_record`,
`read_registration_record`) and `engine/src/frames/registration_record.cpp`.

## Format

A file is a JSON object in UTF-8 with these fields:

- `format`: always `"starbench-registration"`.
- `version`: a whole number: `1`, or `2` when a frame has `channels` (below), so that a reader
  that knows only version 1 refuses the record instead of mapping every colour with the frame's
  transformation. A reader refuses a version newer than it knows; version 1 records read as
  before.
- `coordinates`: a text that says how positions are given: pixels, x to the right, y downwards,
  the centre of the top left pixel at (0.5, 0.5). It is for the human reader; a reader does not
  check it.
- `reference`: `{"path": …, "width": …, "height": …}`, the reference frame and its size in
  pixels. The transformations map points of this grid. Where the reference was an image open in
  Starbench, written to a file for the run only, `path` is `null` and two fields follow:
  `open_image`, the image's name, and `header`, its header keywords as the run took it, with its
  astrometric solution, each as `{"name": …, "kind": …, "value": …, "comment": …}` with the
  kind `"none"` (value `null`), `"logical"`, `"integer"`, `"real"` or `"text"`. The value of an
  integer is the text of its decimal digits (`"9000000000000001"`), so that every whole number of
  64 bits reads back exactly, beyond the range in which a JSON reader's double holds them; a
  reader also takes a JSON number that is whole and below 2^53 in magnitude. A drizzle
  integration takes that header for its result as it would take the reference frame's.
- `frames`: an array with one object per frame, in the order of the run.

Each frame has these fields:

- `input`: the path of the frame as it was given.
- `output`: the path of the registered frame, or `null` when none was written (a record only, or
  a frame that was not registered).
- `status`: `"registered"`, `"failed"`, `"rejected"` (left out by the limits of the frame
  acceptance) or `"not_started"` (the run stopped before it).
- `error`: why the frame failed or was left out, or `null`.
- `reference`: `true` for the reference frame, whose transformation is the identity.
  When several input paths point to the same file, registration prefers the exact path
  chosen as the reference. It checks file identity only if that path is absent from the list.
- `width`, `height`: the size of the frame in pixels.
- `stars`, `median_fwhm`, `median_elongation`: the stars measured in the frame; a number that was
  not measured is `null`.

A registered frame has also:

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
    spline (F. L. Bookstein, "Principal warps: thin-plate splines and the decomposition of
    deformations", IEEE Transactions on Pattern Analysis and Machine Intelligence 11, 1989);
  - `smoothing`: the smoothing the fit chose (for the human reader);
  - `largest`: the largest correction within the bounds, in pixels.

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
    stars found in the channel, the pairs with the reference's green channel the fit rests on and
    their residual in pixels (for the human reader).

  Drizzle Integration maps each colour, of a debayered frame or of the pixels of a colour mosaic,
  with its channel's transformation.

Numbers are written with the shortest text that reads back to the same double, so a record read
and written again gives the same file. A value that is not finite is written as `null`.

The inverse, from a point of the frame to the reference, is the inverse of the matrix refined by
fixed-point iteration where there is a distortion (`FrameTransform::invert`).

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
     "median_fwhm": 3.21, "median_elongation": 1.08, "pairs": 1874, "rms_residual": 0.071,
     "model": "projective",
     "matrix": [0.99998, -0.00213, 14.82, 0.00214, 0.99997, -9.31, 1e-9, -2e-9, 1],
     "distortion": null},
    {"input": "lights/light_002.fits", "output": null, "status": "rejected",
     "error": "lights/light_002.fits: left out, the median elongation of its stars 1.41 is above the largest 1.3",
     "reference": false, "width": 3000, "height": 2000, "stars": 1950,
     "median_fwhm": 3.6, "median_elongation": 1.41}
  ]
}
```

The program writes each frame over several lines; a reader takes any layout JSON allows.

The paths are those the run was given; a record moved to another computer still names the paths
of the first.
