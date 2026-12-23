<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Local normalisation data files

Local normalisation brings a registered frame to a reference pixel by pixel. What it found for one frame
is kept in a file of its own, named after the frame with the extension `.sbnorm`
(`light_001.fits` → `light_001.sbnorm`), in the output folder of the run or beside the frame.
[Local Normalisation](../procedures/local_normalisation.md) and
[Preprocessing](../procedures/preprocess.md) write these files. [Integration](../procedures/integration.md)
reads them (in its window, `integrate --local-normalisation`, Python
`integrate_frames(local_normalisation=...)`, the MCP tool `integrate_frames`), and so does the integration in
Preprocessing. Python also has `load_local_normalisation` and `apply_local_normalisation`.

The data travel in files of their own rather than in the frames' headers or in a frame list. They are a grid
of offsets and a scale (with its slopes) per channel, made after registration against one reference: too
large for header keywords and tied to that reference. Another normalisation run with `overwrite` replaces them
without rewriting the frames; without it, a frame whose data file exists fails.

## The map

This is what the numbers of a file mean. How they are found, and why the map has this form, is in
[The local map](../methods/normalisation-model.md#the-local-map).

For channel c of the frame, a sample v at the pixel in column x and row y (counted from 0 at the
top left) becomes

    v' = k_c(x, y) (v - C_c) + B_c(x, y)

with the brightness scale k_c, the bias C_c and the offset surface B_c. The brightness scale is a
plane over the frame of W x H pixels,

    k_c(x, y) = (k0_c + ky_c (y + 0.5 - H / 2)) + kx_c (x + 0.5 - W / 2)

evaluated in double precision in that order, with k0_c the scale at the middle of the frame and
kx_c, ky_c its slopes per pixel (both 0 where the scale is the same everywhere, so that k_c(x, y)
is k0_c exactly). B_c is a cubic B-spline surface through the offsets at the nodes of a grid of
`columns` x `rows` nodes:

- The grid divides the frame into `columns` x `rows` cells of equal size; node (i, j) lies at the
  centre of cell (i, j), at pixel coordinates ((i + 0.5) W / columns, (j + 0.5) H / rows) for a
  frame of W x H pixels, where the centre of pixel column x lies at x + 0.5.
- Along each row of nodes and then along each column the offsets g_0 .. g_{n-1} become the
  coefficients of the interpolating cubic B-spline with the natural end condition: c_0 = g_0,
  c_{n-1} = g_{n-1}, and c_{k-1} + 4 c_k + c_{k+1} = 6 g_k between (with fewer than three nodes
  the coefficients are the offsets).
- The coefficients are extended by two on each side, point-symmetrically about the end node:
  c_{-k} = 2 c_0 - c_k and c_{n-1+k} = 2 c_{n-1} - c_{n-1-k}, first along the rows, then along
  the columns. In a direction with a single node, that node is repeated.
- At pixel (x, y), u = (x + 0.5) columns / W - 0.5 and w = (y + 0.5) rows / H - 0.5 in node units;
  B is the tensor product of the uniform cubic B-spline weights of the fractional parts of u and
  w over the coefficients floor(u) - 1 .. floor(u) + 2 and floor(w) - 1 .. floor(w) + 2, the
  first index clamped so that it stays within the extended coefficients.

The surface passes through the offsets at the nodes and continues their slope beyond the outer
nodes to the edges of the frame. Samples that are NaN or infinite are not changed. A sample of 0 stands
for no data: the normalised frames of Local Normalisation and `apply_local_normalisation` in Python keep it
as it is. Integration leaves samples at or below its `range_low` (0 unless you change it) out by the range
rejection; with `range` at `none` or `high` a sample of 0 counts as data and is normalised like any other. A
normalised value may lie outside 0 to 1; whoever applies the map decides whether to limit it.

## Format

A file is a JSON object in UTF-8 with these fields. All are required unless the list says otherwise.

- `format`: always `"starbench-local-normalisation"`.
- `format_version`: `"<major>.<minor>"`, two whole numbers of digits alone with a dot between
  them, now `"2.1"`; `"2."`, `"2.x"`, `"2.0.1"` or `"+2.0"` are not versions. See [Versions](#versions).
- `program_version` (optional): the version of Starbench that wrote the file; kept for the reader and
  never checked.
- `frame`: `{"name": …, "width": …, "height": …, "channels": …}`, the file name of the frame (with its
  extension, no folder) and its size: width and height from 1 to 1048576, channels from 1 to 64. From
  version 2.1 also `"fingerprint": …`, optional: a digest of the samples the data were made from, see
  [The fingerprint of the frame](#the-fingerprint-of-the-frame).
- `reference`: `{"description": …, "identity": …}`. The description says in words what the frame
  was normalised to, such as "an integration of the 20 frames of the highest star signal" or "the file"
  with its name. The identity is the first 32 hexadecimal digits of the SHA-256 of the text
  `"<width>x<height>x<channels>:"` followed by the reference's samples as little-endian 32-bit
  floats, channel after channel and row after row: frames whose data have the same identity were
  normalised to the same reference.
- `scale`: the normalisation scale in pixels. Starbench writes 32, 48, 64, 96, 128, 192, 256, 384, 512,
  768, 1024, 1536, 2048, 3072, 4096, 6144 or 8192 and reads any whole number from 0 to 8192.
- `samples_per_scale`: nodes per scale length, 1 to 32 (0 is read too). The map does not need it: the
  grid says where the nodes lie.
- `grid`: `{"columns": …, "rows": …}`, at least one each and no more than the frame has pixels in that
  direction.
- `valid`: `true`, or `false` for a frame whose brightness scale could not be measured and that
  integration leaves out. The other fields are there all the same: a channel without a measured scale
  holds a `brightness` of 1. Which of the two such a frame gets is set by the option `unmeasured_scale`
  of Local Normalisation: `mark_invalid` writes `false`; `skip`, the default, writes no file;
  `offsets_only` writes `true` with a `brightness` of 1, slopes of 0 and `stars` of 0 in every channel.
- `invalid_reason` (optional): with `valid` false, why, in words.
- `channels`: one object per channel of the frame:
  - `brightness`: k0, the scale at the middle of the frame, above 0;
  - `brightness_slope` (from version 2): `[kx, ky]`, the slopes of the scale per pixel along x and y;
    k must stay above 0 at every corner of the frame;
  - `bias`: C, 0 in the files Starbench writes;
  - `stars`: the number of star pairs k came from (0 without brightness matching);
  - `offsets`: `columns` x `rows` numbers, the offsets at the nodes, row after row from the top.

Every number is finite.

### The fingerprint of the frame

The fingerprint tells whether a frame still holds the samples its data were made from. It is taken of
the rows that Integration reads for its statistics anyway, not of the whole frame. For W x H pixels there
are

    n = min(H, max(1, floor(2097152 / W)))

of them, and the k-th, counted from 0, is the row floor((2 k + 1) H / (2 n)) from the top. Up to 2097152
pixels these are all rows. The fingerprint is the first 32 hexadecimal digits of the SHA-256 of the text
`"<width>x<height>x<channels>:"` followed by the samples of these rows as little-endian 32-bit floats,
channel after channel and row after row. The samples are those Starbench has after reading the file: whole
numbers brought to 0 to 1, the first row the top one. So the format of the frame's file does not matter as
long as it keeps the samples, but a header that changed does not show, nor does a change between those rows.

Code: `engine/src/frames/local_normalisation.cpp`, function `local_frame_fingerprint`;
`engine/src/frames/integration.cpp`, function `statistics_rows`.

## Example

A frame of one channel with a grid of 3 x 2 nodes:

```json
{
  "format": "starbench-local-normalisation",
  "format_version": "2.1",
  "program_version": "0.1.0",
  "frame": {"name": "light_001.fits", "width": 384, "height": 256, "channels": 1,
            "fingerprint": "0f1e2d3c4b5a69788796a5b4c3d2e1f0"},
  "reference": {
    "description": "the file reference.fits",
    "identity": "00112233445566778899aabbccddeeff"
  },
  "scale": 256,
  "samples_per_scale": 2,
  "grid": {"columns": 3, "rows": 2},
  "valid": true,
  "channels": [
    {"brightness": 1.02, "brightness_slope": [1.5E-05, 0], "bias": 0, "stars": 214,
     "offsets": [0.0011, 0.0012, 0.0014, 0.001, 0.0011, 0.0013]}
  ]
}
```

## Writing

Numbers are written in the shortest form that reads back as the same double. The file is written
under a temporary name in the same folder and renamed at the end, so a reader never sees half a
file. Starbench writes only what it reads back: data with a count that does not fit, a number
that is not finite or a scale not above 0 at a corner are refused before a file there is
replaced. Files of other programs are neither read nor written.

## Reading

The whole file is read or refused; there is no half reading. Every message begins with "the local
normalisation file" and the path:

- "is not a JSON object", or "is not of the format starbench-local-normalisation".
- "has the format version "…", which is not <major>.<minor>", or "has the format version 3.0, which this
  version of Starbench does not read (it reads 1.x to 2.x)".
- "has no "…"" for a missing field, and a sentence that names the field for a value of the wrong type, a
  count beyond its range, a wrong number of channels or offsets, or a scale that is not above 0
  everywhere in the frame.

Fields a reader does not know are ignored without a word.

### How Integration finds the data of a frame

Integration looks for a file with the frame's name, without its extension, and `.sbnorm`: for
`light_001.fits` it is `light_001.sbnorm`. It looks beside the frame, or in the folder given for the data.
There is no search by content. If there is no such file for a frame:

- **Without `local_fallback`** the run stops: "there are no local normalisation data for …; normalise the
  frames locally first, or allow the global normalisation where data are missing".
- **With `local_fallback`** every frame of the stack is normalised globally, not only the one without
  data, and the run warns: "no local normalisation data for …: every frame is normalised globally". Of the
  data files only the mark `valid` still counts: a frame marked invalid is left out.

So a frame that was renamed without its data file counts as a frame without data. Preprocessing uses only data
that its own run wrote or took over. It leaves out a light without data, with a warning, unless
`local_fallback` is on.

### What Integration checks

If every frame has a file, these checks follow. `local_fallback` does not help where one fails:

- The size and the channels must be those of the frame.
- `frame.name` must be the name of the frame's file, extension included. This fails when the data file was
  renamed together with the frame, or when the frame was saved in another format under the same name: "the
  local normalisation data given for … are those of …".
- All files must have the same `reference.identity`: "the frames were normalised locally to different
  references …; normalise them together". They must have the same grid too.
- Frames whose data are marked invalid are left out. If that is every frame, the run stops.

**Other samples give a warning, not an error.** Integration compares the
[fingerprint](#the-fingerprint-of-the-frame) of each frame with that of its data. If they differ, as after a
frame was registered or calibrated again under the same name and with the same size, the old data are
applied to it all the same, and one warning in the report names the first such frame and the number of the
others. Normalise the frames locally again then. With `local_fallback` and data missing, only frames marked
invalid are compared, since only their data count. A file without a fingerprint, as Starbench wrote before
version 2.1, is used without this check.

`apply_local_normalisation` in Python checks the size and the channels only. `load_local_normalisation`
returns the fingerprint as `frame_fingerprint`, empty if the file has none.

## Versions

- **2.1** added the fingerprint of the frame (`fingerprint`).
- **2** added the slopes of the brightness scale (`brightness_slope`).
- **1** has none; its scale is the same everywhere (slopes of 0).

Starbench reads versions 1 and 2 and writes 2.1. A reader refuses a major version it does not know and reads
a newer minor one, leaving out fields it does not know.

## See also

- [Local Normalisation](../procedures/local_normalisation.md)
- [Integration](../procedures/integration.md)
- [Normalisation model](../methods/normalisation-model.md)
