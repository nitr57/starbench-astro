<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Reproject to Sky Grid

This page is not written yet.

`sky_grid_reprojection` · Menu: Mosaic · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS sky_grid_reprojection -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Fields | `fields` | | text of at most 32000 bytes: the names of images, one per line | empty | | The fields of the mosaic, among the open images (one name per line on the command line): the automatic grid is planned over all of them. Empty: the grid is planned over the image alone. |
| Grid | `grid` | | one of `auto`, `given` | `auto` | | Automatic plans the grid over the fields; Given takes the centre, scale and rotation below. Applying a step turns Automatic into Given.<br>`auto` (Automatic): Centred on the fields, at their finest pixel scale; the grid of a field that lies on one already.<br>`given` (Given): The centre, scale and rotation below. |
| Orientation | `orientation` | | one of `north_up`, `smallest_area` | `north_up` | `grid` is `auto` | How the automatic grid is turned: north up, or at the rotation that gives the mosaic the smallest area (fewer empty pixels for a long, slanted mosaic). Used with Automatic.<br>`north_up` (North up): North up, east to the left.<br>`smallest_area` (Smallest area): The rotation at which the box of all fields is smallest. |
| Placement | `placement` | | one of `solved`, `refined`, `recorded` | `solved` | | Where each field lands: as its solution puts it, or refined from the stars the fields share in their overlaps (all fields solved together, each resampled once). Applying a step turns Refined into Recorded.<br>`solved` (As solved): By the field's astrometric solution alone.<br>`refined` (Refined from overlap stars): A small correction per field that brings the stars of the overlaps together; needs the fields named.<br>`recorded` (Recorded): The corrections written by an applied step. |
| Correction | `placement_model` | | one of `shift`, `affine`, `second_degree` | `affine` | `placement` is `refined` | What each field's correction may hold. Affine, the default, corrects scale and rotation as well as the shift; Second degree also a distortion the solutions left. A slope or curvature that a field's overlaps do not pin stays 0.<br>`shift` (Shift): A shift of the whole field.<br>`affine` (Affine): A shift, scale, rotation and shear.<br>`second_degree` (Second degree): Also terms of the second degree, for a distortion. |
| Keep in place | `placement_gauge` | | one of `mean`, `most_connected` | `mean` | `placement` is `refined` | A correction common to all fields moves the whole mosaic, which the overlaps cannot tell: either the corrections average to none, or the field with the most star pairs keeps its solution.<br>`mean` (Mean of the fields): The mean shift, scale and rotation of the corrections is none.<br>`most_connected` (Most connected field): The field with the most star pairs is not moved. |
| Centre RA | `centre_ra` | Given Grid | real number from 0 to 360 ° | `0` ° | `grid` is `given` | The right ascension of the grid's centre, its tangent point, in degrees (0 to 360). Used with Given. |
| Centre Dec | `centre_dec` | Given Grid | real number from -90 to 90 ° | `0` ° | `grid` is `given` | The declination of the grid's centre in degrees (-90 to 90). Used with Given. |
| Scale | `scale` | Given Grid | real number from 0.001 to 36000 arcsec/px | `1` arcsec/px | `grid` is `given` | The pixel scale of the grid in arcseconds per pixel. Used with Given. |
| Rotation | `rotation` | Given Grid | real number from 0 to 360 ° | `0` ° | `grid` is `given` | The direction of the grid's up, in degrees from north towards east (0 to 360): 0 is north up. Used with Given. |
| Recorded corrections | `placement_corrections` | Fine tuning | text of at most 32000 bytes | empty | `placement` is `recorded` | The corrections of all fields, written when a step with the placement refined is applied: the grid, then per field its box on the grid, six terms along x and six along y in pixels of the grid, and its name. |
| Interpolation | `interpolation` | Fine tuning | one of `lanczos3`, `bicubic`, `bilinear`, `nearest` | `lanczos3` | | How the field is sampled at the places of the grid's pixels. Where the grid is coarser than the field, every method averages over the pixels one grid pixel covers.<br>`lanczos3` (Lanczos-3): Keeps stars and fine detail sharpest; held within the range of its pixels so that no dark rings appear around stars.<br>`bicubic` (Bicubic): A little softer than Lanczos-3, held within its range in the same way.<br>`bilinear` (Bilinear): Mixes the four nearest pixels: smooth, a little soft.<br>`nearest` (Nearest neighbour): The value of the nearest pixel unchanged; stars shift by up to half a pixel. |
| Ringing limit | `ringing_limit` | Fine tuning | real number from 0 to 1 | `0.3` | `interpolation` is `lanczos3` or `bicubic` | How far Lanczos-3 and Bicubic may leave the four pixels around a place: 1 only to the range of all the pixels they use; lower values keep the dark rings next to bright stars shallower; 0 holds every value within its four nearest pixels. 0.3 by default, as Star Alignment uses. |
| Without data | `no_data` | Fine tuning | one of `nan`, `zero` | `nan` | | The value of the pixels of the box that the field does not cover: no value (NaN), which Join Fields and the statistics leave out, or 0.<br>`nan` (No value): NaN, the program's mark for a pixel without data.<br>`zero` (0): Zero. |

<!-- END GENERATED PARAMETERS sky_grid_reprojection -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU sky_grid_reprojection -->

The process runs on the CPU only.

<!-- END GENERATED GPU sky_grid_reprojection -->

## From the command line and Python

## Sources

## See also
