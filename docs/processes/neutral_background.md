<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Neutral Background

This page holds text moved from the former documentation and is not rewritten yet.

`neutral_background` · Menu: Background · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS neutral_background -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Correction | `correction` | | one of `shift`, `scale` | `shift` | | How the channels are brought together. Shift adds a constant to each channel, right for light pollution. Scale multiplies each channel, like a white balance on the background.<br>`shift` (Shift): Adds a constant to each channel, so that its background reaches the target. Keeps the colour of stars and objects.<br>`scale` (Scale): Multiplies each channel, so that its background reaches the target. Changes the colour of everything by the same factors. |
| Target | `target` | | one of `average`, `darkest` | `average` | | The background level all channels end up with: the average of their levels (keeps the brightness of the background) or the level of the darkest channel (the background only gets darker).<br>`average` (Average): The mean of the channels' background levels.<br>`darkest` (Darkest channel): The lowest of the channels' background levels. |
| Tolerance | `tolerance` | Fine tuning | real number from 1 to 10 sigma | `3` sigma | | How far from the typical sky a pixel may be and still count as background, in noise widths (standard deviations of the background noise). Smaller values leave out more of the faint outskirts of objects; larger values let more of them in. 3 suits most images. |
| Ceiling | `ceiling` | Fine tuning | real number from 1E-05 to 1 | `1` | | Pixels brighter than this never count as background, in any channel. Leave it at 1 unless an object fills most of the frame; then set it just above the brightness of the sky between the stars. |
| Measured on | `background_area` | Background | one of `whole`, `rectangle` | `whole` | | Which pixels the sky's median is taken from. Choose Rectangle when a large object would raise the median of the whole image.<br>`whole` (Whole image): All pixels.<br>`rectangle` (Rectangle): The pixels inside Left, Top, Width and Height. |
| Left | `area_left` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Column where the rectangle starts, counted from 0 at the left edge of the image. Only for Measured on Rectangle. |
| Top | `area_top` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Row where the rectangle starts, counted from 0 at the top edge of the image. Only for Measured on Rectangle. |
| Width | `area_width` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many columns the rectangle spans; 0 takes every column up to the right edge. Only for Measured on Rectangle. |
| Height | `area_height` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many rows the rectangle spans; 0 takes every row down to the bottom edge. Only for Measured on Rectangle. |

<!-- END GENERATED PARAMETERS neutral_background -->

## Method

<!-- MOVED FROM docs/architecture.md 746-748 -->

  - `neutral_background`: makes the background of a colour image grey by shifting or scaling the
    channels to a common background level, measured as an iteratively clipped median with the
    MAD as the width (Bertin and Arnouts 1996). Mono images are left as they are.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU neutral_background -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 2E-06 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU neutral_background -->

## From the command line and Python

## Sources

## See also
