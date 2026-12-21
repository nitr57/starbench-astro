<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Line Pattern Removal

This page is not written yet.

`line_pattern_removal` · Menu: Preprocessing · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS line_pattern_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Lines | `lines` | | one of `both`, `rows`, `columns` | `both` | | Which lines carry the pattern: rows, columns, or both (the default). Lines of a direction that show no pattern are left as they are, so both is safe.<br>`both` (Rows and columns): Rows first, then columns.<br>`rows` (Rows): Horizontal lines only.<br>`columns` (Columns): Vertical lines only. |
| Partly defective lines | `partial` | | `true` or `false` | `true` | | Also finds lines whose offset changes part way along them, such as a column that sits higher from one row downwards, and corrects each part on its own. |
| Result | `result` | | one of `corrected`, `pattern` | `corrected` | | The corrected image (the default), or the line pattern that is subtracted from it, to see what goes.<br>`corrected` (Corrected image): The image with the line pattern subtracted.<br>`pattern` (Line pattern): The offsets that are subtracted, in place of the image. Laid above the image as a layer with the blend mode Subtract it gives the corrected image exactly. |
| Pieces along a line | `pieces` | Fine tuning | whole number from 1 to 16 | `1` | | How many pieces each line is measured in. 1 (the default) gives each line one offset; more follow an offset that changes gradually along the line, each piece measured with more noise. |
| Step limit | `partial_limit` | Fine tuning | real number from 4 to 50 sigma | `8` sigma | `partial` is `true` | How certain a change of a line's offset part way must be to be corrected: its size over its uncertainty. Lower finds weaker changes and risks taking the noise for one. Only with Partly defective lines. |
| Object limit | `protection` | Fine tuning | real number from 1.5 to 10 sigma | `3` sigma | | Areas that stand out from the smoothed background by more than this many noise widths are left out of the measurement of their lines: stars, nebulae, galaxies and dark clouds. Lower protects fainter objects and measures each line on fewer pixels. |
| Background scale | `background_scale` | Fine tuning | real number from 16 to 1024 px | `64` px | | The size of the cells of the background surface, in pixels; each line is also compared with the lines within a quarter of this on each side. A pattern that changes over fewer lines than about half of this is removed, broader shading stays as background. |
| Each colour on its own | `per_colour` | Fine tuning | `true` or `false` | `true` | | In a raw colour frame whose header names its Bayer pattern, each colour of the pattern is measured and corrected as an image of its own. Off measures the frame as one image. |

<!-- END GENERATED PARAMETERS line_pattern_removal -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU line_pattern_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU line_pattern_removal -->

## From the command line and Python

## Sources

## See also
