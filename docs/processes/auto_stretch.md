<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Auto Stretch

This page is not written yet.

`auto_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS auto_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Background target | `background_target` | | real number from 0.01 to 0.5 | `0.25` | Brightness the sky background should have after the stretch, on the scale from 0 (black) to 1 (white). Around 0.25 shows faint detail well; lower values give a darker, higher-contrast picture, higher values bring out more of the faintest parts together with their noise. |
| Link channels | `link_channels` | | `true` or `false` | `true` | On: every colour channel is stretched with the same settings, which keeps the colour balance of the image, including a colour cast of the background. Off: every channel is stretched on its own, which makes the background neutral grey; use it when the background still has a colour cast that should go. Makes no difference for mono images. |
| Shadow clipping | `shadow_clipping` | Fine tuning | real number from 0.5 to 10 sigma | `2.8` sigma | Distance of the black point below the background in noise widths. Smaller values give more contrast but clip more faint detail. |

<!-- END GENERATED PARAMETERS auto_stretch -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU auto_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU auto_stretch -->

## From the command line and Python

## Sources

## See also
