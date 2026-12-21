<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Reproject to Sky Grid

This page holds text moved from the former documentation and is not rewritten yet.

`sky_grid_reprojection` · Menu: Mosaic · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1649-1683 -->

**Reproject to Sky Grid** puts a field onto a sky grid that all fields share: one tangent
projection with one centre, pixel scale and rotation. Tick the fields in its list (the open
images) and leave Grid at Automatic: the grid is centred on them, has the finest pixel scale among
them and north up, or the rotation at which the mosaic takes the smallest area. A line under the
settings names the grid and how many pixels of it the target takes. Each pixel of the grid takes
the value of the field at the same place of the sky, through both solutions with the field's
distortion, interpolated with Lanczos-3. The field keeps only its own box of the grid, so it stays
about as large as it was, and its new solution says where the box lies. Values stay surface
brightness: a field of coarser pixels keeps its sky level and about its noise per pixel, its
pixels become correlated, and a sum over its pixels grows by the ratio of the pixel areas. Apply to
All Fields applies the step to every ticked field at once, each in its own history; the history
and a process icon keep the grid itself, so an icon dropped on the fields one by one does the
same, and a field added afterwards comes onto the grid of those reprojected before. A field
without a solution is refused with what to do; the console warns of a mirrored field, of fields
of different scales, of a field that overlaps none of the others, and of a mosaic wider than
about ten degrees, where the projection stretches the edges. Crop keeps a field on its grid; Rotate
and Resample take it off. The same process aligns images of one target by their solutions alone,
without matching stars.

Where the solutions leave a field a fraction of a pixel off, the stars of an overlap show twice.
Placement: Refined from overlap stars finds the stars every overlap shows in both fields and
gives each field a small correction of where its solution puts it, all fields in one solution, so
that the error does not pile up along a row; each field is then resampled once, with the
correction in it. Correction says what a field's correction may hold: a shift, Affine (also
scale, rotation and shear, the default) or Second degree (also a distortion its solution left).
A slope or bend that the overlaps of a field cannot pin, because they lie on one side of it only,
stays 0, and a field whose overlaps give fewer than 3 star pairs keeps its solution; the console
names both. Keep in place decides what a correction common to all fields does, which no overlap
can tell: the mean correction is none, or the field with the most star pairs is not moved. The
console gives each field's correction with its error, and for every overlap how far apart its
star pairs lie before and after, in pixels of the grid and arcseconds (the figure Match Fields
gives as well), and names an overlap whose stars still disagree. Applying turns the placement
into Recorded, with every field's correction in the step, so that undo, a process icon and a
replay need none of the other fields. A field already on the grid is not resampled again: it
keeps its place, and the other fields are placed against it.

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

## Mosaics

<!-- MOVED FROM docs/architecture.md 8380-8444 -->

`starbench/sky_mosaic.h` (`engine/src/mosaic/`) puts plate-solved images of neighbouring parts of
the sky, the *fields* of a mosaic, onto one sky grid and joins them; `starbench/field_placement.h`
(`engine/src/mosaic/placement.cpp`) refines where each field lands from the stars of the
overlaps, and `starbench/field_matching.h` (`engine/src/mosaic/match.cpp`, `anchor.cpp`) matches
their brightness and background in between. Three
processes use them: `sky_grid_reprojection` (Reproject to Sky Grid,
`processes/sky_grid_reprojection.cpp`), `field_match` (Match Fields, `processes/field_match.cpp`)
and `field_join` (Join Fields, `processes/field_join.cpp`); all read their fields as open images
by name and need a solution (`ProcessDeclaration::needs_solution`).

**The grid.** A `SkyGrid` is a centre (RA, Dec in ICRS degrees), a pixel scale in arcseconds and a
rotation in degrees (the position angle of the grid's up direction, east of north), never
mirrored; its solution is the gnomonic projection TAN (see World coordinates) with the tangent
point at the top-left *corner* of grid pixel (0, 0), so that the grid is infinite in every
direction and every pixel has whole-number coordinates. Two grids are the same when their
centres, scales and rotations agree within 1e-9 (relative for the scale, degrees for the
angles).

**Boxes and the record.** A field on the grid keeps only its box: the smallest rectangle of
grid pixels that holds its outline (its edges sampled every 8 pixels through its solution,
distortion included). The box's solution is the grid's with the reference pixel at (-left,
-top); left and top may be negative. The header records the grid in SKYGRIDA, SKYGRIDD, SKYGRIDS
and SKYGRIDR besides the solution, and `sky_grid_placement` finds the box again from the two:
the image lies on the recorded grid while its solution is the grid's moved by whole pixels
(within 1e-6 pixel and 1e-9 of the matrix). Crop moves the solution by whole pixels and keeps the
placement; Rotate, Resample and a new plate solve change the solution, and the image is then no
longer on the grid, which Join Fields says. A record without a matching solution is ignored.

**The automatic grid.** `plan_sky_grid` takes the outlines of the fields: centre at the mean
direction of the fields' centres (the normalised sum of their unit vectors), scale the finest of
the fields, rotation 0 (north up) or the rotation at which the box of all fields is smallest
(the area tabulated in 360 steps over a quarter turn, the best refined by a golden-section
search, wrapped into 0 to 360). A field already on a grid lends its grid to the others; fields on
two different grids are refused. Its cautions: a field mirrored against the sky, fields of
different scales (the coarser are resampled finer), a field that overlaps none of the others,
and a mosaic that reaches more than 5 degrees from its centre, where the projection stretches
the edges (more than about ten degrees across).

**Settling.** With Grid "auto" the process plans the grid from the fields its parameter names,
and `settle_with_images` writes the plan into the parameters as Grid "given" with its centre,
scale and rotation. The history and a process icon therefore keep the grid itself: replayed, a
step needs none of the fields, and an icon dropped on the fields one by one, or a field added
afterwards, comes onto the same grid. The program's Apply to All Fields
(`ProcessDeclaration::applies_to_named_images`) starts the step on every named open image at
once, each reading the others as they were before any of them changed, each a step of its own
history.

**Reprojection.** `reproject_to_sky_grid` takes each pixel centre of the box to the sky by the
grid's solution and to the field's pixel by the field's solution, its SIP distortion included.
The map is computed exactly on a lattice of 16 pixels and bilinearly in between, as registered
frames are resampled; a cell with a corner off the field is computed exactly per pixel. The
field is interpolated with Lanczos-3 (or bicubic, bilinear, nearest) with the compensated clamp
against ringing and the ringing limit 0.3 (as registration), its kernel widened by the local
derivative of the map where the grid is coarser than the field. A field already on the grid is
copied into its box. Pixels without a source are NaN (0
for a mask). A mask and the selection keep the plain clamp, so they stay within 0 to 1.
Values are surface brightness: a field resampled to finer pixels keeps its sky
level, and a sum over its pixels grows by the ratio of the pixel areas, which a HISTORY line
states; resampling to coarser pixels lowers the noise per pixel and correlates neighbouring
pixels. The pixel-size keywords (XPIXSZ, YPIXSZ, PIXSIZE1, PIXSIZE2) and the scale keywords
(PIXSCALE, SCALE) follow the grid's scale; a raw colour frame (BAYERPAT) is refused. Memory: the
field and its box. The accuracy on the made-up skies of `tests/sky_mosaic_test.cpp`: largest
error below 4e-4 of the peak and star positions within 0.002 pixel for fields of the grid's
scale, 0.007 for a scale 1.3 times coarser, and 0.014 (0.022 pixel) with a third-order
distortion.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU sky_grid_reprojection -->

The process runs on the CPU only.

<!-- END GENERATED GPU sky_grid_reprojection -->

## From the command line and Python

## Sources

## See also
