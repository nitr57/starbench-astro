<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Local normalisation data files

Local normalisation (`starbench/local_normalisation.h`; docs/architecture.md, "Normalising frames
locally") brings a registered frame to a reference pixel by pixel. What it found for one frame is
kept in a file of its own, named after the frame with the extension `.sbnorm`
(`light_001.fits` → `light_001.sbnorm`), in the output folder of the run or beside the frame.
Integration reads these files (`integrate --local-normalisation`, Python
`integrate_frames(local_normalisation=...)`, the Integration window, the MCP tool
`integrate_frames`). The code is in `engine/src/frames/local_normalisation.cpp`
(`save_local_normalisation`, `load_local_normalisation`).

## The map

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
  the columns.
- At pixel (x, y), u = (x + 0.5) columns / W - 0.5 and w = (y + 0.5) rows / H - 0.5 in node units;
  B is the tensor product of the uniform cubic B-spline weights of the fractional parts of u and
  w over the coefficients floor(u) - 1 .. floor(u) + 2 and floor(w) - 1 .. floor(w) + 2, the
  first index clamped so that it stays within the extended coefficients.

The surface passes through the offsets at the nodes and continues their slope beyond the outer
nodes to the edges of the frame. Samples that are NaN, infinite or 0 (no data) are not changed. A
normalised value may lie outside 0 to 1; whoever applies the map decides whether to limit it.

## Format

A file is a JSON object in UTF-8 with these fields:

- `format`: always `"starbench-local-normalisation"`.
- `format_version`: `"<major>.<minor>"`, two whole numbers of digits alone with a dot between
  them, now `"2.0"`; `"2."`, `"2.x"`, `"2.0.1"` or `"+2.0"` are not versions. A reader refuses a
  major version it does not know and reads a newer minor one, leaving out fields it does not
  know. Version 2 added the slopes of the brightness scale (`brightness_slope`); a file of version
  1 has none, and its scale is the same everywhere (slopes of 0). Starbench reads versions 1 and 2
  and writes 2.
- `program_version`: the version of Starbench that wrote the file; kept for the reader and never
  checked.
- `frame`: `{"name": …, "width": …, "height": …, "channels": …}`, the file name of the frame (no
  folder) and its size. A reader checks the size against the frame it applies the data to.
- `reference`: `{"description": …, "identity": …}`. The description says in words what the frame
  was normalised to, such as "an integration of the 20 frames of the highest star signal" or a
  file name. The identity is the first 32 hexadecimal digits of the SHA-256 of the text
  `"<width>x<height>x<channels>:"` followed by the reference's samples as little-endian 32-bit
  floats, channel after channel and row after row: frames whose data have the same identity were
  normalised to the same reference.
- `scale`: the normalisation scale in pixels, one of 32, 48, 64, 96, … 6144, 8192.
- `samples_per_scale`: nodes per scale length (1 to 32).
- `grid`: `{"columns": …, "rows": …}`, at least one each.
- `valid`: `true`, or `false` for a frame whose brightness scale could not be measured and that
  integration leaves out.
- `invalid_reason`: with `valid` false, why, in words.
- `channels`: one object per channel of the frame:
  - `brightness`: k0, the scale at the middle of the frame, above 0;
  - `brightness_slope` (version 2): `[kx, ky]`, the slopes of the scale per pixel along x and y;
    k must stay above 0 at every corner of the frame;
  - `bias`: C, 0 in the files Starbench writes;
  - `stars`: the number of star pairs k came from (0 without brightness matching);
  - `offsets`: `columns` x `rows` numbers, the offsets at the nodes, row after row from the top.

Numbers are written in the shortest form that reads back as the same double. The file is written
under a temporary name in the same folder and renamed at the end, so a reader never sees half a
file. Starbench writes only what it reads back: data with a count that does not fit, a number
that is not finite or a scale not above 0 at a corner are refused before a file there is
replaced. Files of other programs are neither read nor written.
