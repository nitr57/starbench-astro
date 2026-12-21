<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Colour Balance

This page holds text moved from the former documentation and is not rewritten yet.

`colour_balance` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS colour_balance -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Red | `red` | real number from 0.01 to 100 | `1` | Factor for the red channel. Above 1 makes the image redder, below 1 less red. 1 leaves the channel as it is. |
| Green | `green` | real number from 0.01 to 100 | `1` | Factor for the green channel. Below 1 removes a green tint, which many colour cameras give. 1 leaves the channel as it is. |
| Blue | `blue` | real number from 0.01 to 100 | `1` | Factor for the blue channel. Above 1 makes the image bluer, below 1 warmer. 1 leaves the channel as it is. |
| Keep brightness | `keep_brightness` | `true` or `false` | `false` | On: the factors are scaled together so that their mean is 1, which changes only the colour and keeps the brightness of grey pixels. Off: the factors are used as given, so raising one also brightens the image. |

<!-- END GENERATED PARAMETERS colour_balance -->

## Method

<!-- MOVED FROM docs/architecture.md 749-749 -->

  - `colour_balance`: multiplies red, green and blue by factors, optionally scaled to a mean of 1.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU colour_balance -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 2E-06 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU colour_balance -->

## From the command line and Python

## Sources

## See also
