<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Match Fields

This page is not written yet.

`field_match` · Menu: Mosaic · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS field_match -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Solution | `solution` | Fine tuning | one of `solve`, `given` | `solve` | | Solve finds the corrections from the fields. Given takes them from Given solution and reads no other image; every step stores its solution in this form.<br>`solve` (Solve): Solves the corrections from the fields.<br>`given` (Given): Uses the corrections in Given solution; the image must be one of its fields. |
| Fields | `fields` | | text of at most 32000 bytes: the names of images, one per line | empty | | The fields of the mosaic, among the open images on one sky grid (one name per line on the command line), the image the process acts on among them. Match every field of one mosaic together: one filter at a time. |
| Gains from stars | `gains` | | `true` or `false` | `true` | `solution` is `solve` | On (the default), each field's gain is measured, channel by channel, from the stars of its overlaps. Off, every gain stays 1 and only the backgrounds are matched: for fields of one night through one sky. |
| Background | `background` | | one of `constant`, `plane`, `curved` | `plane` | `solution` is `solve` | The background each field may differ by: a constant, a plane (the default), or a gently curved surface for fields whose overlaps surround them.<br>`constant` (Constant): An offset per field.<br>`plane` (Plane): An offset and a slope along each axis; a slope the overlaps cannot show stays 0.<br>`curved` (Curved): A plane and a second-degree bend, held gently towards the plane: for fields with overlaps all round. |
| Reference | `reference` | | one of `most_connected`, `field`, `mean`, `catalogue` | `most_connected` | `solution` is `solve` | Which field keeps its values: the one with the most overlaps (the default), the field named below, or none, so that the corrections are 0 on average; or the star catalogue ties the gains.<br>`most_connected` (Most overlaps): The field with the most overlaps keeps its values.<br>`field` (Field): The field named in Reference field.<br>`mean` (None (mean of all)): No field keeps its values; the corrections are 0 on average.<br>`catalogue` (Catalogue stars): The spectra of the catalogue's stars tie every field's gain; the mean gain is 1, the backgrounds 0 on average. Asks the star catalogue. |
| Reference field | `reference_field` | | text of at most 1024 bytes: the name of an image | empty | `reference` is `field`, and `solution` is `solve` | The field that keeps its values, one of the fields. Used with Reference: Field.<br>Examples: `Panel 1` |
| Given solution | `given_solution` | Fine tuning | text of at most 32000 bytes | empty | `solution` is `given` | The corrections of every field of a mosaic, as a step stores them: the grid on the first line, then one line per field with its box on the grid, per channel its gain and six background terms, and its name. |

<!-- END GENERATED PARAMETERS field_match -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU field_match -->

The process runs on the CPU only.

<!-- END GENERATED GPU field_match -->

## From the command line and Python

## Sources

## See also
