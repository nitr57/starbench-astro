<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Join Fields

`field_join` · Menu: Mosaic · Linear data: yes · GPU: CPU only

Join Fields puts the fields of a mosaic together into one image. Where fields overlap they are
averaged and faded into each other, so that no edge shows, or cut along lines that run around the
stars. Where only one field has data the mosaic has its values, and where none has it stays without
a value.

## When to use it

- Your fields lie on one sky grid, put there by [Reproject to Sky Grid](sky_grid_reprojection.md),
  and are to become one image. This is the last step of a mosaic.
- The process does not match the fields. If they differ in brightness or background, use
  [Match Fields](field_match.md) first.
- Join linear data, before any stretch.
- Mono data: make one mosaic per filter, all on one grid, and combine the channels afterwards with
  [Combine Channels](../procedures/channels.md).
- To add up images of the same field, use [Integration](../procedures/integration.md).

## In the program

The window is in the menu Process › Mosaic. **Fields** lists the open images; tick those to join.
**Result** says what Apply does:

- **Make a new image**, the choice at the start, opens the mosaic as a new image named "Mosaic". It
  needs no target, and the fields stay as they are. With Coverage and field maps on, two more images
  open, "Mosaic_coverage" and "Mosaic_fields". The line under the settings names the size of the
  mosaic and the memory the join takes besides the fields. The preview is switched off.
- **Change the target image** joins the target with the ticked fields, and the target becomes the
  mosaic. The preview can be switched on. No maps are made.

The console lists for each field its box, noise, weight and share of the mosaic, and for each
overlap the [step](#the-step-between-two-fields) between its fields and the noise of the result. The
process cannot be an adjustment layer.

### Which seam

- **Feathered mean**: the usual choice when the stars of the fields are equally sharp and lie at the
  same places. The noise is lowest.
- **Seam lines**: the fields differ in star size or placement, and the stars are to stay sharp. As a
  rule each star then comes whole from one field. The price is noise: with equally noisy
  fields, 1.41 times that of the mean where two fields overlap, and 2 times where four meet.

The page [Seams](../methods/seams.md) describes the lines.

## Parameters

<!-- BEGIN GENERATED PARAMETERS field_join -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Fields | `fields` | | text of at most 32000 bytes: the names of images, one per line | empty | | The fields to join, among the open images on one sky grid (one name per line on the command line). |
| Seam | `seam` | | one of `mean`, `seam_line` | `mean` | | Feathered mean (the default) averages the fields wherever they overlap, faded in from the edges of their data. Seam lines takes each pixel from one field, with lines through the overlaps where the fields agree and round every star, mixed only over a band of 8 pixels across each line: sharper stars where the fields differ, at a cost in signal to noise ratio of up to 1.41 times where two fields overlap and 2 times where four meet.<br>`mean` (Feathered mean): The weighted mean of the fields, faded in from their edges.<br>`seam_line` (Seam lines): Each pixel and each star from one field; a band of 8 pixels across each line. |
| Feather width | `feather` | | real number from 0 to 5000 px | `200` px | `seam` is `mean` | Over how many pixels of the grid a field's weight rises from the edge of its data to full, by a smooth step (200 by default). Wider hides a difference between the fields better and needs a wider overlap; 0 gives every pixel with data the full weight, so that the edges of the fields can show. |
| Weights by noise | `noise_weights` | | `true` or `false` | `true` | | On (the default), each field also counts by the inverse of its noise squared, measured in every channel, so that where fields overlap the deeper one counts more and the noise of the result is lowest. Off, the fields count alike. |
| Coverage and field maps | `maps` | Fine tuning | `true` or `false` | `false` | | Also makes an image of how many fields have data at each pixel and one of the field that counts most there, or with seam lines the field each pixel comes from (1 for the first field, 0 for none). Only when a new image is made. |

<!-- END GENERATED PARAMETERS field_join -->

- A wider `feather` hides a difference between two fields better, but needs a wider overlap. Seam
  lines do not use it; their band is always 8 pixels wide.
- `maps` acts only when a new image is made.

## Method

1. The fields are checked: all must lie on one grid and have the same number of channels. The mosaic
   is the smallest box of the grid that holds all of them.

   Code: `engine/src/mosaic/join.cpp`, functions `check_fields` and `join_fields`.

2. The noise of each field is measured in each channel, and the step of each overlap.

   Code: `engine/src/mosaic/join.cpp`, functions `measure_field` and `measure_overlap`.

3. With Seam lines, each pixel of the mosaic is given to one field.

   Code: `engine/src/mosaic/seam.cpp`, function `seam_labels`.

4. Each pixel becomes the weighted mean of the fields that have data there.

   Code: `engine/src/mosaic/join.cpp`, function `join_fields`.

5. The mosaic gets a header with what the headers of the fields have in common, its astrometric
   solution, the record of the grid, and a line in the history for each field.

   Code: `engine/src/mosaic/join.cpp`, function `join_fields`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $f$, $k$ | fields of the mosaic |
| $c$ | channel |
| $v_{f,c}$ | sample of field $f$ |
| $R_c$ | sample of the mosaic |
| $w_{f,c}$ | weight of field $f$ at a pixel |
| $d_f$ | distance from the pixel to the nearest pixel at which field $f$ has no data, in pixels of the grid, from centre to centre; everything outside the box of the field counts as without data |
| $F$ | width of the feather: `feather` |
| $S(t)$ | smooth step from 0 to 1 |
| $g_{f,c}$ | weight of field $f$ by its noise |
| $\sigma_{f,c}$ | noise of field $f$, its [multiscale estimate](../methods/noise-estimation.md) |
| $z_c$ | step between the fields $a$ and $b$ of an overlap, in units of the noise |

A field has data at a pixel if all its channels hold a finite number there.

### The feathered mean

$$
R_c = \frac{\sum_f w_{f,c} \thinspace v_{f,c}}{\sum_f w_{f,c}}, \qquad
w_{f,c} = S\left(\min\left(1, \frac{d_f}{F}\right)\right) g_{f,c}, \qquad
S(t) = t^2 (3 - 2t)
$$

Code: `engine/src/mosaic/join.cpp`, functions `join_fields` and `smooth_step`;
`engine/src/mosaic/seam.cpp`, function `squared_distance_line`.
Source: [S1] for the mean with a feather and the noise weights; [S2] for the distances; [S3]
for the smooth step.

The sums go over the fields that have data at the pixel. The weight of a field rises from its edge
inwards and reaches its full value $F$ pixels inside. A pixel at the very edge has $d_f = 1$, so
every pixel with data has a weight above 0, and a pixel that only one field covers has exactly the
value of that field. With $F = 0$ every field has its full weight up to its edge, and the edges can
show.

$F$ counts in pixels of the grid. The feather is therefore equally wide in all fields, whatever the
shape of their overlaps, and stays defined where three or more fields meet.

### Weights by noise

$$
g_{f,c} = \left(\frac{\min_k \sigma_{k,c}}{\sigma_{f,c}}\right)^2
$$

Code: `engine/src/mosaic/join.cpp`, function `join_fields`.
Source: [S1].

The deeper field counts more, and the noise of the result is lowest. With `noise_weights` off,
$g_{f,c} = 1$.

With Seam lines, the share of a field near a line takes the place of $S$; see [The
band](../methods/seams.md#the-band). The noise of the result that the console gives for each overlap
is described under [Noise](../methods/seams.md#noise). That page uses $d_f$ and $F$ for other
quantities.

### The step between two fields

$$
z_c = \frac{\operatorname{med}\left(v_{a,c} - v_{b,c}\right)}{\sqrt{\sigma_{a,c}^2 + \sigma_{b,c}^2}}
$$

Code: `engine/src/mosaic/overlap_step.cpp`, function `overlap_difference`;
`engine/src/mosaic/join.cpp`, function `measure_overlap`.
Starbench's derivation: the noise of a difference of two independent fields is the root of the sum
of their squared noises.

The median goes over the pixels where both fields have data, in a large overlap over a regular
sample of them. A channel in which both fields have the noise 0 has no $z_c$ and does not count. The
largest $\lvert z_c \rvert$ of the other channels decides what the console says:

| Step | Message |
|---|---|
| above 0.5 | the fields do not match, and the step shows as a seam |
| above 0.1 | a strong stretch may show the step |

### The maps

The **coverage map** holds the number of fields with data at each pixel. The **field map** holds the
number of a field, 1 for the first in the list and 0 for none: with Feathered mean the field with the
largest weight in the first channel, with Seam lines the field the pixel was given to.

### Accuracy

`tests/sky_mosaic_test.cpp` checks the join on the CPU. Two flat fields that differ by 0.1 leave a
step of 0.05 without a feather and less than 0.004 from pixel to pixel with a feather of 50 pixels.
Two fields with the noise 0.01 and 0.02 join to the noise that the weights promise, within 5 %. For
seam lines see [Accuracy](../methods/seams.md#accuracy) on the page Seams.

## Edge cases, NaN and colour

- NaN: a pixel without data in any field is NaN in the mosaic. A field with a value that is not
  finite in one channel counts as without data there, in all its channels.
- Values outside 0 to 1: are kept; nothing is clipped.
- Colour, alpha and further channels: all channels are joined in the same way, each with its own
  noise weights.
- If the noise of a field cannot be measured in a channel, or is 0, all fields count alike in that
  channel, and a warning says so.
- With Change the target image, a ticked field that is the target itself counts only once.
- Selection and mask: Change the target image acts on the whole image; a selection does not limit it.
  The process also runs on every layer mask and on the selection, switched on or off, and joins each
  with the fields as if it were a field itself. They have one channel. With fields of three channels
  the step is therefore refused. With fields of one channel, the values of the fields go into the
  mask and the selection; the step is refused if one of the results has a pixel without a value or a
  value outside 0 to 1.
- Refused, with a message that says what to do: no field, a field on no sky grid, a field whose
  solution has changed since it was put onto the grid, fields on different grids, and fields with
  different numbers of channels.
- Memory: the mosaic takes 4 bytes per pixel and channel, each map as much as one channel, and seam
  lines about 4 bytes per pixel more. A join that needs more than half of the memory of the computer
  is refused before it starts, with both figures. So is a mosaic of more than a million pixels on a
  side.

## GPU

<!-- BEGIN GENERATED GPU field_join -->

The process runs on the CPU only.

<!-- END GENERATED GPU field_join -->

A chosen GPU device changes nothing for this process. The page
[GPU exactness](../methods/gpu-exactness.md) describes the processes that use one.

## From the command line and Python

- `starbench-cli join-fields output.xisf grid1.xisf grid2.xisf --feather 150 --maps`; see
  [Command line](../cli.md). `--seam line` takes seam lines. `--maps` saves the maps beside the
  output as `output_coverage.xisf` and `output_fields.xisf`.
- `starbench.join_fields({"Field 1": field1, "Field 2": field2}, feather=150)` returns the mosaic
  under `"mosaic"` and the report under `"messages"`; see [Python](../python.md). `seam="line"` takes
  seam lines.

## Sources

- [S1] Siril 1.4 (free-astro team, GPL-3.0-or-later, <https://gitlab.com/free-astro/siril>),
  `src/stacking/blending.c` and `median_and_mean.c`. Used for: the weighted mean with a feather that
  rises with the distance from the edge of the data and the inverse of the noise variance as a
  second weight; the shape of the ramp, its width and the exact distances are Starbench's own, and
  no code of it is used.
- [S2] P. F. Felzenszwalb and D. P. Huttenlocher, "Distance transforms of sampled functions", Theory
  of Computing 8 (2012), 415-428. Used for: the distance to the nearest pixel without data.
- [S3] D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2. Used for: the
  smooth step.

## See also

- [Mosaics](../user/mosaics.md), the three steps together
- [Seams](../methods/seams.md), how the lines find their way around the stars
- [Reproject to Sky Grid](sky_grid_reprojection.md) and [Match Fields](field_match.md), the steps
  before
- [Gradient Removal](gradient_removal.md), for a gradient that the whole mosaic has
