<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Masked Stretch

This page is not written yet.

`masked_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS masked_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Background target | `background_target` | | real number from 0.001 to 0.99 | `0.125` | | Value of the sky's median after the last step, from 0 (black) to 1 (white); 0.125 by default. A higher target shows fainter outer structure, at the price of a brighter and noisier sky. |
| Steps | `steps` | | whole number from 1 to 1000 | `100` | | Into how many weighted parts the stretch is split, 1 to 1000; 100 by default. More parts hold the stars back more evenly and take proportionally longer. With one part, or two on a very dark sky, the curve can turn downwards so that a brighter part of a star ends darker than a fainter one; from three on it cannot. |
| Clipped to black | `clipped_to_black` | Fine tuning | real number from 0 to 1 % | `0.05` % | | At 0 the black point is the darkest sample, so that one dead pixel can decide it. Above 0, that percentage of all samples, the darkest ones, is set to 0 instead (up to 1 %; 0.05 % by default), which puts the black point a little under the sky. |
| Protect by | `protect_by` | Fine tuning | one of `mean`, `brightest` | `mean` | | Which value of a pixel decides how much of each step it takes. It makes no difference for mono images.<br>`mean` (Mean of the channels): The average of the channels. Stars end a little brighter than with Brightest channel.<br>`brightest` (Brightest channel): Use the maximum of R, G and B. A single bright channel then protects all three, preserving the colour of vivid stars. |
| Measured on | `background_area` | Background | one of `whole`, `rectangle` | `whole` | | Which pixels the sky's median is taken from. Choose Rectangle when a large object would raise the median of the whole image.<br>`whole` (Whole image): All pixels.<br>`rectangle` (Rectangle): The pixels inside Left, Top, Width and Height. |
| Left | `area_left` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Column where the rectangle starts, counted from 0 at the left edge of the image. Only for Measured on Rectangle. |
| Top | `area_top` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Row where the rectangle starts, counted from 0 at the top edge of the image. Only for Measured on Rectangle. |
| Width | `area_width` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many columns the rectangle spans; 0 takes every column up to the right edge. Only for Measured on Rectangle. |
| Height | `area_height` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many rows the rectangle spans; 0 takes every row down to the bottom edge. Only for Measured on Rectangle. |
| Floor | `background_floor` | Background | real number from 0 to 0.5 | `0` | | Samples of the measured area at or under this value do not count as sky, for instance the zero borders that registration leaves. From 0 to 0.5; 0 by default. |
| Ceiling | `background_ceiling` | Background | real number from 0.0001 to 1 | `0.05` | | Samples of the measured area above this value do not count as sky, up to 1. The default 0.05 leaves out the stars and bright nebulosity of a linear image; under a bright sky raise it (the process asks for that when it finds the sky above it). |

<!-- END GENERATED PARAMETERS masked_stretch -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU masked_stretch -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU masked_stretch -->

## From the command line and Python

## Sources

## See also
