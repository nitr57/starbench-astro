<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Join Fields

This page is not written yet.

`field_join` · Menu: Mosaic · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU field_join -->

The process runs on the CPU only.

<!-- END GENERATED GPU field_join -->

## From the command line and Python

## Sources

## See also
