<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Balanced Stretch

This page is not written yet.

`balanced_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS balanced_stretch -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Target median | `target_median` | real number from 0.01 to 0.5 | `0.2` | Sky brightness at full strength. Start at 0.20 and raise it to reveal fainter structure along with more background noise. |
| Strength | `strength` | real number from 0 to 1 | `1` | How far the black point, white point and sky level move towards their targets. At zero, values in the range from 0 to 1 stay unchanged. |
| Shadow reserve | `shadow_reserve` | real number from 0 to 1 | `0.1` | Extra room below the fitted black point as a fraction of its distance from the sky. Increase it to protect faint shadows or lower it for more contrast. |
| Automatic white point | `auto_white` | `true` or `false` | `true` | Use the brightest finite sample as white, with a minimum of twice the sky level. White stays at 1 if the sky is already the brightest value or the estimate reaches 1. Switch off to keep white at 1. |

<!-- END GENERATED PARAMETERS balanced_stretch -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU balanced_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU balanced_stretch -->

## From the command line and Python

## Sources

## See also
