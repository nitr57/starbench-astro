<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# The area all frames cover

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

<!-- MOVED FROM README.md 1033-1038 -->

Integration and Drizzle Integration find the area all frames cover: the largest upright rectangle
in which at least the share of the frames set in Frames for the area (0.9 by default, 1 for every
frame) has data at every pixel, so the dither's ragged edges and one frame far off do not decide
the result. The console gives its size and the frames that limit it most, and the result's header
records it; with Crop to the area all frames cover the result (and its maps) comes out cropped,
otherwise Crop's To the Area All Frames Cover takes it later as a step that Undo takes back.

## Method

<!-- MOVED FROM docs/architecture.md 5347-5357; 5358-5358 segments 1, 3; 5359-5405 -->

`engine/src/frames/common_area.cpp`, `engine/include/starbench/common_area.h`. A stack of
dithered or rotated frames has a ragged edge where fewer frames, with more noise, or none
contribute. Integration and Drizzle Integration find the largest upright rectangle inside which
enough frames have data at every pixel, record it in the stack's header and, if asked, crop the
result to it; Crop takes the record later as an ordinary step.

- **Rule.** A pixel belongs to the area where at least `required = round(share x N)` of the N
  frames combined have data (halves up, at least 1, at most N). The share defaults to 0.9: one
  frame far off, a frame of another night that lies a little elsewhere, or a frame whose edge
  holds a dead column does not shrink the area, and a pixel inside it has at least 90 % of the
  frames, so its noise lies at most `sqrt(1 / 0.9) - 1` = 5.4 % above the full stack's (for equal
  weights). 1 asks every frame. Frames left out
  (below the least weight, invalid local normalisation, all weights 0) are not counted.
- **Footprints.** Each frame's footprint is one run of columns per row of the grid, from the first
  to the last pixel with data, which is exact for the convex outline of a registered frame (a
  shift, a turn, a scale, a projective map, a meridian flip) and close for a distorted one.
  Integration takes it from the samples as it reads them: in each strip row, the first and the
  last column where every channel holds a finite sample above the low range limit (`range_low`,
  on at 0 by default, so the zero borders of other programs count as no data). A frame's NaN or
  zero inside its run does not split the run. The scan starts at both ends of the row and stops at
  the first data, so it costs nothing measurable (0.16 ms for 12 frames of 2000 x 1500, against
  175 ms for their integration). Drizzle Integration takes it from the record's transformations:
  the frame's outline, shrunk by half the drop's margin (`(1 - drop_shrink) / 2` frame pixels, 0.5
  for the point kernel), is mapped into the output grid with the exact inverse and intersected
  with the centre line of every row; where the inverse fails, every pixel is tested through the
  forward map. The weight map is not used: its weight is the frames' weights, not their number,
  and the point kernel leaves holes inside.
- **Search.** The footprints are counted per pixel with a difference array per row (O(N H + W
  H)), the pixels with at least `required` frames form a mask, and the largest rectangle of the
  mask is found row by row from the heights of the columns above each pixel with a stack of
  rising heights (the largest rectangle under a histogram), O(W H) in all: 75 ms for 6000 x 4000
  pixels with 50 or 200 frames. Ties go to the topmost, then the leftmost rectangle.
- **Limiting frames.** The frames that lack data on the one-pixel ring around the rectangle
  (where the ring lies inside the grid) limit it; the report names the five that lack most, with
  the sides, so that a frame far off is found.
- **Record.** `write_common_area` writes nine keywords: CAREAX, CAREAY, CAREAW, CAREAH (the
  rectangle, from 0), CAREANX, CAREANY (the grid it belongs to), CAREAFRM, CAREAREQ, CAREASHR (the
  frames, the frames asked, the share). Nothing is written where no pixel has `required` frames;
  a warning says so. The rejection maps get it too. A geometric step (Crop, Rotate, Resample,
  moving the layer) moves it with the map where the map keeps rows and columns upright (a shift
  and clip, a scale, a quarter turn, a flip) and removes it otherwise; registration and alignment
  remove it. `read_common_area` takes it only where its grid is the image's size and the
  rectangle lies inside, so a record that no longer fits is ignored.
- **Crop.** Crop's To the Area All Frames Cover fills in the rectangle (mode Rectangle, in
  pixels), so the history keeps a plain crop: undo, a replay, masks and the selection work as for
  any other, without the header. `crop_to_common_area` crops the result and its maps (or the
  weight map) with the same crop, the astrometric solution moved along, and leaves a record of the
  whole image.
- **Without a record.** For an image that records none (a stack of another program, a mosaic of
  Join Fields) `find_area_with_values` looks at the samples: a pixel is empty where a sample of any
  channel is NaN or infinite; if no pixel is, where all its samples are exactly 0. The empty pixels
  joined to the edge (8-connected) are outside, and so are holes inside larger than 64 pixels;
  smaller holes are kept and counted. The rectangle is the largest of the pixels left. A border of
  zeros is taken only where the picture holds hardly any zeros of its own (no hole above 64
  pixels, at most 1e-5 of the picture); otherwise the search refuses, because black sky could not
  be told from the border. Of a stack this removes only the border no frame covers, not the ragged
  edge, which the samples alone cannot count.
- **Defaults.** Off by default: the stack's samples are those of before, bit for bit; only the
  header gains the nine keywords.

## Choices

<!-- MOVED AND REWORDED FROM docs/architecture.md 5407-5426 segments 9 reworded, 10, 11 -->

Starbench's choices: the footprints from the
samples or the exact outline, so any turn is exact; the area recorded in the header and cropped by
an ordinary step, so the whole stack stays; the limiting frames named; the search from the samples
for images without a record, with its refusal. On 30 synthetic frames of 3000 x 2000 pixels the
intersection of inner boxes keeps 97.5 % for dithers of 15 pixels (the exact area 97.6 %), 96.2 %
with turns of up to 0.5 degrees (96.4 %), 93.1 % across a meridian flip (93.2 %) and 78.3 % with
one frame 600 pixels off (the exact area with a share of 0.9: 98.0 %). Quantiles of the outer
boxes keep more with turns (98.2 % at a share of 1) but leave about 1 % of the rectangle's pixels
with fewer frames than the share asks; the exact area leaves none.

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 5407-5426 segments 1 reworded, 2, 3 reworded, 4, 5 reworded, 6, 7 reworded, 8 -->

Read, at their versions of 2026-12-12: Siril (team free-astro, GPL-3.0-or-later), Seti Astro Suite Pro (Franklin Marek, GPL-3.0) and DeepSkyStacker (BSD-3-Clause). Taken from
them: a share of the frames rather than all (Seti Astro Suite Pro), the largest rectangle of a
coverage count, and the drizzled result cropped alike.

<!-- MOVED FROM docs/architecture.md 5446-5462 -->

**Sources.** Read for comparison, no code taken: Siril (team free-astro, GPL-3.0-or-later,
https://gitlab.com/free-astro/siril, commit 6eda4f8d of 2026-12-11), `src/registration/applyreg.c`
(`compute_framing`), and its documentation,
https://siril.readthedocs.io/en/latest/preprocessing/registration.html,
https://siril.readthedocs.io/en/latest/Commands.html,
https://siril.readthedocs.io/en/latest/preprocessing/stacking.html and
https://siril.readthedocs.io/en/latest/preprocessing/drizzle.html; Seti Astro Suite Pro (Franklin
Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro, commit f7ae9f47),
`src/setiastro/saspro/stacking_suite.py` and `src/setiastro/saspro/docs/stacking_suite.html`;
DeepSkyStacker (BSD-3-Clause, https://github.com/deepskystacker/DSS, commit 51b86ddb),
`DeepSkyStackerKernel/StackingEngine.cpp` (`computeSmallestRectangle`). Read as well, nothing
taken: Pleiades Astrophoto, "ImageIntegration", generated 2014-02-18, copy of 2024-04-19,
https://web.archive.org/web/20240419123811/https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html;
Pleiades Astrophoto, PixInsight forum, thread "WBPP 2.5.4 released", 2022-11-21,
https://pixinsight.com/forum/index.php?threads/wbpp-2-5-4-released.19604/.
[Siril's registration guide][siril-register] describes cropping to the common area with
`-framing=min`. No code was taken. The largest rectangle under a histogram is the textbook method.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15168 -->

[siril-register]: https://siril.readthedocs.io/en/latest/preprocessing/registration.html

## See also
