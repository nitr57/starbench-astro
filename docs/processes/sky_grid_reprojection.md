<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Reproject to Sky Grid

`sky_grid_reprojection` · Menu: Mosaic · Linear data: either · GPU: CPU only

Reproject to Sky Grid puts a plate-solved image onto a sky grid: a flat map of the sky with one
centre, one pixel scale and one rotation, which all fields of a mosaic share. The image shows the
same sky as before, but its pixels now lie on the same rows and columns as those of the other
fields, so that the fields can be compared and joined pixel by pixel.

## When to use it

- You want to join plate-solved images of neighbouring parts of the sky, the **fields** of a mosaic.
  This is the first step; [Match Fields](field_match.md) and [Join Fields](field_join.md) follow.
- The stars in the overlaps of a mosaic show twice or look widened. Go back to this step and refine
  the placement of the fields; see the next section.
- You have images of one target and want to align them by their solutions, without matching stars.
  Put them onto one grid and crop them alike.
- To align images by the stars they share, use [Star Alignment](../procedures/star_alignment.md).

Every field needs an astrometric solution. [Plate Solve](../procedures/plate_solve.md) finds it.

## In the program

The window is in the menu Process › Mosaic. **Fields** lists the open images; tick the fields of the
mosaic. The line under the settings names the grid with its centre, scale and rotation, the number
of pixels the target takes of it, and the size of the mosaic. If no grid can be planned, the line
says why.

- **Apply to All Fields** applies the step to every ticked image at once, each in its own history.
  The button is switched off while no field is ticked, a setting has a problem or a step runs.
- **Apply** puts only the target onto the grid.
- There is no preview, because the process reads other images. It cannot be an adjustment layer.

The console names the corrections of the placement and warns of what may be wrong with the fields;
see [Edge cases](#edge-cases-nan-and-colour).

### Which grid and which placement

| Setting | When |
|---|---|
| Orientation: North up | the usual case; north is up and east is left |
| Orientation: Smallest area | a long mosaic lies slanted on the sky; fewer pixels of the result stay empty |
| Placement: As solved | the solutions agree in the overlaps |
| Placement: Refined from overlap stars | the solutions leave the fields a fraction of a pixel apart |

[Mosaic placement](../methods/mosaic-placement.md) says which Correction and which Keep in place to
take with Refined from overlap stars.

### Fields added later

A field that lies on a sky grid already lends its grid to the others. To add a field to a mosaic,
tick it together with a field reprojected before. A process icon made of the step, dropped on the
new field, also puts it onto the same grid, but only with the placement As solved: recorded
corrections hold for the fields they were found for.

[Crop](crop.md) keeps a field on its grid, except with a Turned rectangle that turns, scales or
mirrors the image or moves it by parts of a pixel. That, [Rotate](rotate.md),
[Resample](resample.md) and a new plate solution take it off, and Join Fields then asks you to
reproject it again.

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
| Weigh star pairs by | `placement_scatter` | Fine tuning | one of `both_axes`, `one_axis` | `both_axes` | `placement` is `refined` | The further a star pair lies from the fit, the less it counts. Its distance is measured in units of the scatter of all pairs: in both directions together, or along one direction, which is a stricter limit.<br>`both_axes` (Scatter in both directions): The square root of 2 times the scatter along one direction: pairs that scatter as the others do keep nearly their full weight.<br>`one_axis` (Scatter along one direction): Pairs far off lose their weight sooner: safer where many pairs join two different stars. |
| Centre RA | `centre_ra` | Given Grid | real number from 0 to 360 ° | `0` ° | `grid` is `given` | The right ascension of the grid's centre, its tangent point, in degrees (0 to 360). Used with Given. |
| Centre Dec | `centre_dec` | Given Grid | real number from -90 to 90 ° | `0` ° | `grid` is `given` | The declination of the grid's centre in degrees (-90 to 90). Used with Given. |
| Scale | `scale` | Given Grid | real number from 0.001 to 36000 arcsec/px | `1` arcsec/px | `grid` is `given` | The pixel scale of the grid in arcseconds per pixel. Used with Given. |
| Rotation | `rotation` | Given Grid | real number from 0 to 360 ° | `0` ° | `grid` is `given` | The direction of the grid's up, in degrees from north towards east (0 to 360): 0 is north up. Used with Given. |
| Recorded corrections | `placement_corrections` | Fine tuning | text of at most 32000 bytes | empty | `placement` is `recorded` | The corrections of all fields, written when a step with the placement refined is applied: the grid, then per field its box on the grid, six terms along x and six along y in pixels of the grid, and its name. |
| Interpolation | `interpolation` | Fine tuning | one of `lanczos3`, `bicubic`, `bilinear`, `nearest` | `lanczos3` | | How the field is sampled at the places of the grid's pixels. Where the grid is coarser than the field, every method but Nearest neighbour averages over the pixels one grid pixel covers.<br>`lanczos3` (Lanczos-3): Keeps stars and fine detail sharpest; held within the range of its pixels so that no dark rings appear around stars.<br>`bicubic` (Bicubic): A little softer than Lanczos-3, held within its range in the same way.<br>`bilinear` (Bilinear): Mixes the four nearest pixels: smooth, a little soft.<br>`nearest` (Nearest neighbour): The value of the nearest pixel unchanged; stars shift by up to half a pixel. |
| Ringing limit | `ringing_limit` | Fine tuning | real number from 0 to 1 | `0.3` | `interpolation` is `lanczos3` or `bicubic` | How far Lanczos-3 and Bicubic may leave the four pixels around a place (more where the image is reduced by 2 or more): 1 only to the range of all the pixels they use; lower values keep the dark rings next to bright stars shallower; 0 holds every value within its four nearest pixels. 0.3 by default, as Star Alignment uses. |
| Without data | `no_data` | Fine tuning | one of `nan`, `zero` | `nan` | | The value of the pixels of the box that the field does not cover: no value (NaN), which Join Fields and the statistics leave out, or 0.<br>`nan` (No value): NaN, the program's mark for a pixel without data.<br>`zero` (0): Zero. |

<!-- END GENERATED PARAMETERS sky_grid_reprojection -->

When a step is applied, it stores what it found. **Grid** turns into Given, with the centre, scale
and rotation of the grid. **Placement** turns from Refined into Recorded, with the corrections of all
fields in `placement_corrections`. Undo, redo and a process icon therefore need none of the other
fields.

Refined needs two or more fields, and the image must be one of them. Recorded finds the correction
of an image by the box it takes on the grid. An image with another box is refused, and so are
corrections that belong to another grid.

## Method

1. The grid is planned over the fields, or taken from the parameters. With no field named it is
   planned over the image alone.

   Code: `engine/src/mosaic/sky_grid.cpp`, function `plan_sky_grid`;
   `engine/src/processes/sky_grid_reprojection.cpp`, function `grid_of`.

2. With Refined, the stars of the overlaps give each field a small correction of its place, as
   [Mosaic placement](../methods/mosaic-placement.md) describes.

   Code: `engine/src/mosaic/placement.cpp`, function `refine_placement`.

3. The field gets its **box**: the smallest rectangle of whole grid pixels that holds its outline.
   Only the box is computed and kept, so the image stays about as large as it was.

   Code: `engine/src/mosaic/sky_grid.cpp`, function `field_box`.

4. For every pixel of the box, the place of the sky it shows is looked up in the field, and the
   field is interpolated there. The correction is part of this map, so the field is resampled only
   once. A field that lies on the grid already is copied and not resampled again.

   Code: `engine/src/mosaic/reprojection.cpp`, functions `resample_into_box` and `copy_into_box`.

5. The header gets the solution of the box, a record of the grid, and lines in the history that say
   what was done. Pixel sizes and pixel scales in the header follow the grid, and so do the zero
   points of a flux calibration.

   Code: `engine/src/mosaic/reprojection.cpp`, function `reproject_to_sky_grid`;
   `engine/src/mosaic/sky_grid.cpp`, function `write_sky_grid`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $\mathbf a_f$ | unit vector from the observer to the centre of field $f$ on the sky |
| $\mathbf m$ | sum of these vectors, with the components $m_x$, $m_y$, $m_z$ |
| $\alpha_0$, $\delta_0$ | right ascension and declination of the centre of the grid: `centre_ra`, `centre_dec` |
| $s$ | pixel scale of the grid in arcseconds per pixel: `scale` |
| $\theta$ | direction of the grid's up, in degrees from north towards east: `rotation` |
| $s_f$ | [pixel scale](../methods/world-coordinates.md) of field $f$ |
| $x_i$, $y_i$ | places on the grid of the points $i$ on the edges of the fields |
| $A(\theta)$ | area of the box around all fields, in pixels |
| $X$, $Y$, $W$, $H$ | left edge, top edge, width and height of the box of one field, in pixels of the grid |
| $p$ | centre of a pixel of the box, as a place on the grid |
| $p'$ | the same place without the correction of the placement |
| $G$ | map from a place on the grid to the sky |
| $T_f$ | map from a place in field $f$ to the sky, by its astrometric solution with its distortion |
| $q$ | the place in the field that $p$ shows |
| $\Sigma_\mathrm{field}$, $\Sigma_\mathrm{grid}$ | sum of the samples over the same area of the sky, before and after |
| $\zeta$ | angle from the centre of the grid to a corner of the mosaic |
| $\Delta$ | how much less sky a pixel covers there than at the centre, in percent |

### The grid

The grid is the [gnomonic projection](../methods/world-coordinates.md) without distortion and never
mirrored. It touches the sky at the top left corner of the pixel (0, 0) and reaches out in all
directions, so the pixels of a field can have negative numbers. The automatic grid has

$$
\mathbf m = \sum_f \mathbf a_f, \qquad
\alpha_0 = \operatorname{atan2}(m_y, m_x), \qquad
\delta_0 = \arcsin \frac{m_z}{\lvert \mathbf m \rvert}, \qquad
s = \min_f s_f
$$

Code: `engine/src/mosaic/sky_grid.cpp`, function `plan_sky_grid`.
Source: [S1] for the centre; the finest scale is Starbench's own.

North up means $\theta = 0$. Smallest area looks for the $\theta$ with the least

$$
A(\theta) = \left(\max_i x_i(\theta) - \min_i x_i(\theta)\right)
\left(\max_i y_i(\theta) - \min_i y_i(\theta)\right)
$$

Code: `engine/src/mosaic/sky_grid.cpp`, functions `smallest_area_rotation` and `box_area`.
Source: [S1] for the smallest box; the search is Starbench's choice: the result then depends on the
fields alone.

The points $i$ lie on the edges of all fields, at most 8 pixels apart. The search tries every quarter
of a degree from -45 to 45 degrees, which is enough because a box turned by 90 degrees has the same
area. It then refines the best value between its neighbours.

### The box of a field

$$
X = \lfloor \min_i x_i \rfloor, \quad Y = \lfloor \min_i y_i \rfloor, \quad
W = \lceil \max_i x_i \rceil - X, \quad H = \lceil \max_i y_i \rceil - Y
$$

Code: `engine/src/mosaic/sky_grid.cpp`, function `field_box`.
Starbench's choice: the box holds all pixels of the grid that the data of the field touch.

Here the points $i$ are those of this field, moved by its correction if it has one. The solution
written into the header is that of the grid, moved by $X$ and $Y$ whole pixels. This is how the
program later recognises that the image lies on the grid.

### From the grid to the field

$$
q = T_f^{-1}\left(G(p')\right)
$$

Code: `engine/src/mosaic/reprojection.cpp`, function `resample_into_box`.
Source: [S2] and [S3] for going from the pixel of the result to the image; without a correction
$p' = p$, else $p'$ is the place that the [correction](../methods/mosaic-placement.md) moves to $p$.

[World coordinates](../methods/world-coordinates.md) gives $G$ and $T_f$. The map is computed
exactly at the corner of every sixteenth pixel along both axes and linearly in between; next to a
point that the solution of the field cannot place it is computed exactly for every pixel. The sample
at $q$ comes from the [interpolation](../methods/interpolation.md) chosen with `interpolation`, with
`ringing_limit` as its $\rho$. Where the grid is coarser than the field, the kernel is widened, so
that a pixel of the grid averages over the area it covers. Nearest neighbour is the exception: it
always takes one pixel. With Lanczos-3 and Bicubic the light that the ringing limit takes from a
star is given back to the pixels near by; see [Compensated clamp](../methods/compensated-clamp.md).

### What a value means afterwards

The samples are interpolated, not added up. A value stays a surface brightness: a flat sky keeps its
level whatever the scales. A sum over an area changes, because the area now has another number of
pixels:

$$
\Sigma_\mathrm{grid} \approx \frac{s_f^2}{s^2} \Sigma_\mathrm{field}
$$

Code: `engine/src/mosaic/reprojection.cpp`, function `reproject_to_sky_grid`.
Starbench's derivation: a pixel of the grid covers $s^2/s_f^2$ times the area of a pixel of the
field, so the same area of the sky has $s_f^2/s^2$ times as many pixels, at the same values.

The history in the header states this factor where the scales differ. On a grid finer than the field
the noise per pixel drops and neighbouring pixels become correlated. On a coarser grid the widened
kernel averages over several pixels, which lowers the noise per pixel too. With Nearest neighbour
the noise per pixel stays as it is on either grid.

### Wide mosaics

A flat map stretches the sky towards its edges. A pixel at the angle $\zeta$ from the centre covers
less sky than one at the centre, by

$$
\Delta = 100 \left(1 - \cos^3 \zeta\right)
$$

Code: `engine/src/mosaic/sky_grid.cpp`, function `plan_on_grid`.
Starbench's derivation: the [projection](../methods/world-coordinates.md) stretches by
$1/\cos^2 \zeta$ away from the centre and by $1/\cos \zeta$ across it.

At 5 degrees this is 1.1 %. From there on a warning gives the figure; the grid suits mosaics up to
about ten degrees across.

### Accuracy

`tests/sky_mosaic_test.cpp` cuts fields from a made-up sky without noise, puts them onto a grid,
joins them on the CPU and compares the result with the sky itself. The peaks of the stars reach 0.8.
Pixels within 2 pixels of the edge of the mosaic are left out.
A comment of the test gives the largest differences measured:

| Fields | Largest difference |
|---|---|
| all of one scale | 0.0004 |
| one field of 1.3 times the scale of the grid | 0.006 |
| fields with a strong distortion of the third order | 0.014, stars within 0.022 pixel of their places |

In the nine arrangements tested, the stars lie within 0.05 pixel of their places, and their widths
and sums agree within 0.5 %.

## Edge cases, NaN and colour

Refused, with a message that says what to do:

- a field without an astrometric solution;
- fields that lie on different grids already, with Grid at Automatic;
- fields around the whole sky, or a field that reaches 90 degrees or more from the centre of the
  grid;
- a box of more than a million pixels on a side;
- raw data of a colour camera (one channel, with `BAYERPAT` in the header):
  [debayer](../procedures/debayer.md) it first.

With Grid at Automatic the console warns of:

- a field whose box on the grid overlaps none of the others; boxes can overlap where the fields
  themselves do not;
- fields whose scales differ by more than 1 %;
- a mirrored field, which comes onto the grid the right way round;
- a mosaic that reaches more than 5 degrees from the centre of the grid.

What happens to the pixels:

- NaN: a pixel of the box outside the field has no value, or 0 with Without data (`no_data`) at 0.
  The same holds where the field itself has no finite value. A hole of one pixel stays a hole and
  does not spread.
- Values outside 0 to 1: stay as they are; nothing is clipped to that range.
- Colour, alpha and further channels: every channel is resampled in the same way.
- Layers, mask and selection: the process acts on the whole image, with every layer, every mask and
  the selection. A selection does not limit it. Masks and the selection get 0 outside the field, and
  their values stay within 0 to 1.
- A [flux calibration](flux_calibration.md) in the header stays valid: its zero points and
  `FLUXPSCL` are [brought to the pixels of the grid](../methods/flux-scale.md#when-the-image-is-resampled).

## GPU

<!-- BEGIN GENERATED GPU sky_grid_reprojection -->

The process runs on the CPU only.

<!-- END GENERATED GPU sky_grid_reprojection -->

A chosen GPU device changes nothing for this process. The page
[GPU exactness](../methods/gpu-exactness.md) describes the processes that use one.

## From the command line and Python

- `starbench-cli apply sky_grid_reprojection field1.xisf grid1.xisf --fields field1.xisf --fields field2.xisf`;
  see [Command line](../cli.md). Give `--fields` once per file, and name the same files for every
  field of the mosaic, so that every run plans the same grid.
- In [Python](../python.md), `starbench.sky_grid` plans the grid, and the process puts an image onto
  it, in place:

  ```python
  grid = starbench.sky_grid({"Field 1": field1, "Field 2": field2})
  starbench.apply(field1, "sky_grid_reprojection", grid="given",
                  centre_ra=grid["centre_ra"], centre_dec=grid["centre_dec"],
                  scale=grid["scale"], rotation=grid["rotation"])
  ```

  `starbench.refine_placement` finds the corrections that the process takes with
  `placement="recorded"`.

## Sources

- [S1] Siril 1.4 (free-astro team, GPL-3.0-or-later, <https://gitlab.com/free-astro/siril>),
  `src/registration/astrometric.c`; no code of it is used. Used for: the rotation of the smallest
  box, as an idea, and the centre of the automatic grid, the mean direction of the fields' centres,
  which is the same as there; the finest scale is Starbench's own.
- [S2] Siril 1.4 (free-astro team, GPL-3.0-or-later, <https://gitlab.com/free-astro/siril>),
  `src/registration/applyreg.c`; no code of it is used. Used for: the map from the pixel of the
  result to the image.
- [S3] SWarp (E. Bertin, Institut d'Astrophysique de Paris,
  <https://www.astromatic.net/software/swarp>), its user guide; no code of it is used. Used for: the
  same map.

## See also

- [Mosaics](../user/mosaics.md), the three steps together
- [Match Fields](field_match.md) and [Join Fields](field_join.md), the next steps
- [Mosaic placement](../methods/mosaic-placement.md), how the stars of the overlaps refine the places
- [World coordinates](../methods/world-coordinates.md) and
  [Interpolation](../methods/interpolation.md)
