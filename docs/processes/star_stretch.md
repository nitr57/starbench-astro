<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Stretch

This page is not written yet.

`star_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS star_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0 to 8 | `5` | How strongly faint stars are lifted. The curve starts from black 3 to the power of the amount times as steep as the image (at 5, 243 times) and flattens towards white. 0 leaves the image as it is; 4 to 6 suits most images of stars from a linear image. |
| Profile hardness | `profile_hardness` | | real number from 0.5 to 2 | `1` | How sharply stars fall off towards the sky. Above 1 the faint wings become darker and the cores brighter, which gives crisp, compact stars; below 1 the wings become brighter and the stars softer. The outline of a star at half brightness stays where it is, so this does not replace Amount. 1 leaves the curve as it is. |
| Colour keeping | `colour_keeping` | Colour | real number from 0 to 1 | `0` | How much of the stars' colour is kept. 0 stretches every channel on its own, which turns bright stars paler; 1 stretches the brightness and keeps the ratios between the channels until one reaches white. Brighter cores gradually lose saturation while keeping their hue. About 0.5 gives coloured stars with bright cores. Has no effect on images with one channel. |
| Shadow falloff | `shadow_falloff` | Colour | real number from 0 to 3 | `0` | Weakens Colour keeping in the dark parts: its share is Colour keeping times the stretched brightness to this power, which calms colour noise around the stars and in their wings. 0 keeps the same share everywhere. Has no effect while Colour keeping is 0. |

<!-- END GENERATED PARAMETERS star_stretch -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU star_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU star_stretch -->

## From the command line and Python

## Sources

## See also
