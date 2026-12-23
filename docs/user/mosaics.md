<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Mosaics

A mosaic joins several images of neighbouring parts of the sky, its **fields**, into one image. The
three steps are in the menu **Process › Mosaic**. This page gives their order and what to look at
between them.

## Before you start

- Stack each field first; see [Preprocessing](preprocessing.md).
- Keep the fields linear: join them before any stretch.
- Solve every field with [Plate Solve](../procedures/plate_solve.md). Try distortion order 3 for the
  fields and compare the RMS and how the stars fit in the overlaps with the results for order 2.
- With mono data, make one mosaic for each filter, all on one grid, and combine the channels
  afterwards with [Combine Channels](../procedures/channels.md).

## The steps

1. [Reproject to Sky Grid](../processes/sky_grid_reprojection.md) puts all fields onto one grid of
   the sky. In its window, tick the fields and press **Apply to All Fields**.
2. [Match Fields](../processes/field_match.md) evens out differences in brightness and background,
   for example between nights. Tick all fields of one filter and press **Apply to All Fields**.
3. [Join Fields](../processes/field_join.md) makes the mosaic. Tick the fields, choose **Make a new
   image** and press **Apply**.

## What to check between the steps

- After step 1, read the console: it names the corrections of the placement and warns of what may be
  wrong with the fields. Where the stars of an overlap show twice or look widened, go back and refine
  the placement.
- After step 2, read the table below the settings and the report in the console: the gain of each
  field, the stars that gave it, and the misfit.
- After step 3, look at the overlaps in the mosaic. The console lists the step between the fields of
  each overlap. A large step is a reason to run step 2 again with other settings.
- A gradient that all fields share stays. Take it off the joined mosaic with
  [Gradient Removal](../processes/gradient_removal.md).

## See also

- [Mosaic placement](../methods/mosaic-placement.md)
- [Seams](../methods/seams.md)
