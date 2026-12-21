<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Faint Stars

This page is not written yet.

`faint_stars` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS faint_stars -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 1 to 4 | `2` | How much to lift the faintest stars that stand clear of the noise. 2 about doubles their light and 1 leaves the image as it is. Very sharp and broad stars gain less. |
| Limit | `limit` | | real number from 0.0001 to 1 | `0.25` | The height above the local sky at which a star gains nothing itself, in image values. For a peak of 0.4 on a sky of 0.1 set 0.3. Lower it to lift only the faintest stars. |
| Detection threshold | `threshold` | Fine tuning | real number from 3 to 12 sigma | `5` sigma | How far the centre of a star must stand above its surroundings, in noise widths of that difference. Raise it to keep more noise out. Lower it to pick up fainter stars at the risk of lifting noise. |
| Result | `result` | | one of `image`, `stars` | `image` | The changed image or just the light added to it.<br>`image` (Image): The image with its faint stars lifted.<br>`stars` (Lifted stars): The light added to the stars on a black sky. |
| Star edits | `star_edits` | Fine tuning | text of at most 32000 bytes | empty | Protect or add individual stars on the preview. The image width and height precede a colon and comma-separated pixel indices, counted from zero in row order. Use - to protect, + to add or ! to protect an added star. Added stars still need a compact profile below the brightness limit.<br>Examples: `128x96:-4128,+8256` |

<!-- END GENERATED PARAMETERS faint_stars -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU faint_stars -->

The process runs on the CPU only.

<!-- END GENERATED GPU faint_stars -->

## From the command line and Python

## Sources

## See also
