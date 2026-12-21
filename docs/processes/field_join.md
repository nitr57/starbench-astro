<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Join Fields

This page holds text moved from the former documentation and is not rewritten yet.

`field_join` · Menu: Mosaic · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1718-1738 -->

**Join Fields** joins fields on one grid into a new image (Result: Make a new image). Each pixel
is the mean of the fields that have data there, weighted by a smooth step that rises over Feather
width pixels from the edge of each field's data, and, with Weights by noise, by the inverse of
each field's noise squared. Where only one field has data the mosaic has its value; where none
has, no value (NaN). The line under the settings gives the mosaic's size and the memory the join
takes before it starts, and a mosaic that would not fit is refused with the figures. The console
lists every field's box, noise, weight and share of the mosaic, and for every overlap the step
between its two fields in units of their noise: a step of more than about half the noise shows as
a seam after a stretch. The join does not match fields that differ in brightness: Match Fields
does that before. Seam: Seam lines, off by default, takes each pixel of an overlap from one field
instead of the mean: the line between two fields runs where they agree and through the middle of
the overlap, around every star, so each star comes whole from one field even where the fields'
stars differ in size, and the fields are mixed over a band of 8 pixels on the line, weighted by
their noise there. Corners of four or nine fields are cut the same way, every pixel from a field
that has data there. The price is noise: in an overlap of two fields of equal noise the mean has
1/1.41 of one field's noise, a seam line the noise of one field, 1.41 times as much (2 times at a
corner of four fields); the console gives the noise of the result in every overlap and how much
of it comes from one field alone. The fields must
have the same number of channels; for mono data make one mosaic per filter on one grid and combine
the channels afterwards. Coverage and field maps opens two more images: how many fields cover each
pixel, and which field counts most there.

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

## Method

## Mosaics

<!-- MOVED FROM docs/architecture.md 8492-8508 -->

**The join.** `join_fields` takes fields on one grid with the same number of channels (one mosaic
per filter for mono data; Combine Channels joins the channels afterwards) and makes the box of
all of them. Per channel each pixel is sum(w_f v_f) / sum(w_f) over the fields with data there.
The weight is the feather, the smooth step 3t^2 - 2t^3 of t = min(1, d / F), d the Euclidean
distance of the pixel from the nearest pixel of the field's box without data and F the feather
width in pixels of the grid, times, with noise weights, (sigma_min / sigma_f)^2 with the
multiscale noise estimate of each field. A pixel that one field covers has that field's value;
none, NaN. The join is linear and keeps the flux of anything the fields agree on. The distances
come strip by strip (128 rows): a pass along the columns capped at the feather, then the exact
row pass of Felzenszwalb and Huttenlocher; so the join holds the fields, the result, its maps and
one strip, and `join_memory` estimates that before the join starts; a join that needs more than
half of the physical memory is refused with both figures. The coverage map counts the fields per
pixel; the field index map gives, from 1, the field of the largest weight in the first channel.

**Units of the feather.** Pixels of the grid: well defined at every pixel whatever the shape of
the overlap, and the same in every field, which share the grid's scale. A share of the overlap
would change with every pair of fields and be undefined where three fields meet.

<!-- MOVED FROM docs/architecture.md 8548-8562 -->

**The report.** Per field its box, noise and weight per channel and its share of the mosaic; per
overlap of two fields the median of their difference where both have data (on at most about
2^18 samples) in units of the noise of the difference: above 0.5 the console says that the
fields do not match, above 0.1 that a strong stretch may show the step. The result's header is
the common keywords of the fields (`result_metadata`), the grid's solution on the mosaic's box,
the record, and one HISTORY line per field with its box.

**Where it is used.** The program's Join Fields window makes a new image named Mosaic (with
Coverage and field maps two more), its history starting with the fields it came from
(`ChannelCommands::join`); with Change the target image, and on the command line `apply`, the
target is joined with the named fields. `starbench-cli join-fields` joins files (`--seam line`);
Python has `sky_grid`, `refine_placement`, `match_fields` (with the catalogue's anchors) and
`join_fields` (`seam="line"`); the MCP server's `join_fields` (`seam`) opens the mosaic, its
`match_fields` takes `reference: "catalogue"`, and its `apply_process` reprojects, with
`placement: "refined"` as for any parameter.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU field_join -->

The process runs on the CPU only.

<!-- END GENERATED GPU field_join -->

## From the command line and Python

## Sources

## See also
