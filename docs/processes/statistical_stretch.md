<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Statistical Stretch

This page is not written yet.

`statistical_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS statistical_stretch -->

| Parameter | Identifier | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|
| Background target | `background_target` | real number from 0.001 to 0.99 | `0.25` | | Brightness the sky background should have after the stretch, from 0 (black) to 1 (white). Around 0.25 shows faint detail well; lower values give a darker picture with more contrast, higher values bring out the faintest parts together with their noise. |
| Shadow clipping | `shadow_clipping` | real number from 0.5 to 10 sigma | `5` sigma | | How far below the sky the black point lies, in noise widths: standard deviations of the sky's noise, measured on the darker half of the samples above 0. Smaller values clip more of the noise to black and give a darker, harder background; larger values give a softer one. At 5 next to nothing of plain noise is clipped. The black point never goes below the darkest sample above 0. Statistical Stretch of Seti Astro Suite Pro counts in a narrower width: its value times 0.59 gives the value here (its 5 is about 3). |
| Channels | `channels` | one of `each`, `linked`, `luminance` | `each` | | How the channels of a colour image are stretched. Makes no difference for mono images.<br>`each` (Each on its own): Every channel gets its own black point and curve, so the background becomes neutral grey.<br>`linked` (Linked): All channels get the same black point and curve, so the colour balance stays, including a colour cast of the background.<br>`luminance` (Luminance): The brightness of each pixel is stretched and its colour channels are multiplied by one factor, which keeps the colours of the linear image. |
| Colour keeping | `colour_keeping` | real number from 0 to 1 | `0.6` | `channels` is `luminance` | With Channels set to Luminance: how much of the result keeps the colours of the linear image. 1 takes the luminance stretch alone, which gives the strongest colour; 0 takes the linked stretch; values between mix the two. |

<!-- END GENERATED PARAMETERS statistical_stretch -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU statistical_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU statistical_stretch -->

## From the command line and Python

## Sources

## See also
