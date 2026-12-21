<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Morphological Filter

This page is not written yet.

`morphological_filter` · Menu: Selection · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS morphological_filter -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Operation | `operation` | one of `dilate`, `erode`, `open`, `close` | `dilate` | What is taken within the disk.<br>`dilate` (Dilate): The brightest pixel: bright areas grow.<br>`erode` (Erode): The darkest pixel: bright areas shrink.<br>`open` (Open): Erode, then dilate: removes bright details smaller than the disk.<br>`close` (Close): Dilate, then erode: fills dark gaps smaller than the disk. |
| Radius | `radius` | real number from 0.5 to 100 px | `2` px | Radius of the disk in pixels: how far bright areas grow or shrink. Below 1 the disk is the pixel itself and nothing changes. |

<!-- END GENERATED PARAMETERS morphological_filter -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU morphological_filter -->

The process runs on the CPU only.

<!-- END GENERATED GPU morphological_filter -->

## From the command line and Python

## Sources

## See also
