<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Pixel Math

This page is not written yet.

`pixel_math` · Menu: Mathematics · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS pixel_math -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Expression | `expression` | text of at most 4000 bytes | `v` | The formula for every sample, such as max(0, v - 0.01) \* 1.2. v is the sample being computed and image("name") the sample of another image; the description lists the other names and the functions. The default, v, leaves the image as it is.<br>Examples: `max(0, v - 0.01) * 1.2`; `v / highest(v)`; `clamp(v, 0, 1)`; `asinh(50 * v) / asinh(50)`; `by_channel(image("Ha"), (image("Ha") + image("OIII")) / 2, image("OIII"))`; `by_channel(mix(image("Ha"), image("SII"), image("Ha")), mix(image("OIII"), image("Ha"), image("Ha")), image("OIII"))`; `1 - (1 - v) * (1 - image("Stars"))`; `max(0, v - 0.5 * (image("Red") - median(image("Red"))))`; `max(v, image("Other"))` |

<!-- END GENERATED PARAMETERS pixel_math -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU pixel_math -->

The process runs on the CPU only.

<!-- END GENERATED GPU pixel_math -->

## From the command line and Python

## Sources

## See also
