<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gaussian Blur

This page is not written yet.

`gaussian_blur` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS gaussian_blur -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Radius | `radius` | real number from 0.3 to 5000 px | `2` px | The standard deviation (sigma) of the Gaussian, in pixels. The blur reaches about four times as far. |

<!-- END GENERATED PARAMETERS gaussian_blur -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU gaussian_blur -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 2.5E-05 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU gaussian_blur -->

## From the command line and Python

## Sources

## See also
