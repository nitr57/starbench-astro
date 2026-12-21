<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gaussian Blur

This page holds text moved from the former documentation and is not rewritten yet.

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

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 1355-1365 -->

  - `gaussian_blur`: convolves with a truncated, normalised Gaussian, of a radius up to 5000
    pixels; above 100 each line goes through the wide sums of `plane_filters.h`: the kernel folded
    onto the mirrored period for short lines where that costs less, else the Fourier transform
    (`multiscale/fourier.h`) by ranges of magnitudes (2^8 wide with a 64-bit long double, 2^3
    where long double is double), each kept only where a sample of its range lies within reach.
    A result is then within half a unit in the last place of its float plus 1.2e-7 M + 2^-150 of
    the exact blur, M the largest magnitude within its reach (the direct sums: 6e-8 M + 2^-150);
    next to samples without a value (2.4e-7 M + 2^-150) / W, W the weight of the usable samples
    within reach (direct: (1.2e-7 M + 2^-150) / W); 0 exactly with nothing but 0 within reach.
    Working memory: about 80 bytes per sample of the extended line for each line at work, 38
    times the plane for one pixel wide and 2^24 long.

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
