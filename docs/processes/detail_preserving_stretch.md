<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Detail-Preserving Stretch

This page is not written yet.

`detail_preserving_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS detail_preserving_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Background target | `background_target` | | real number from 0.02 to 0.45 | `0.15` | Brightness the sky should have after the stretch, from 0 (black) to 1 (white). Around 0.15 gives a dark sky with the faint parts visible; higher values bring out the faintest parts together with their noise. |
| Shadow clipping | `shadow_clipping` | | real number from 0.5 to 10 sigma | `3` sigma | How far below the sky the black point lies, in noise widths of the sky. Smaller values make the stretch stronger: the faint parts just above the sky rise further and the background turns darker and harder, with more of its noise clipped to black. Larger values give a softer stretch. |
| Highlight protection | `highlight_protection` | | real number from 0 to 1 | `0.6` | How far the curve follows bright surroundings, so that bright cores and stars stay below white and keep their structure. 0 stretches every pixel with the same curve, as Histogram Stretch would; higher values compress bright areas more and bring out more inside them, at the cost of their brightness against the sky. |
| Contrast recovery | `contrast_recovery` | | real number from 0 to 1 | `0.5` | How much of the contrast of the plain stretch areas of medium brightness keep. 0 adapts them as much as the brightest; 1 leaves them closer to the plain stretch and adapts mainly the brightest parts, which gives more contrast between a galaxy's disc and the sky. Has no effect without Highlight protection. |
| Scale separation | `scale_separation` | | whole number from 3 to 7 layers | `5` layers | The largest scale at which the surroundings of a pixel are measured, in layers: layer n reaches structures of about 2^n pixels (5: 32 pixels). Larger values let wider areas share one curve, which keeps their contrast within them; smaller values adapt smaller areas on their own. |
| Colour saturation | `colour_saturation` | Colour | real number from 0 to 2 | `1` | For colour images: 1 keeps the colours of the linear image, which the stretch carries over unchanged; lower values move every pixel towards grey, higher values away from it. Mono images are not affected. |
| Neutral background | `neutral_background` | Colour | `true` or `false` | `true` | For colour images: lowers each channel by what its sky has more than the darkest channel's, so that the sky turns grey. Off keeps the colour of the sky. Mono images are not affected. |

<!-- END GENERATED PARAMETERS detail_preserving_stretch -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU detail_preserving_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 2E-05 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU detail_preserving_stretch -->

## From the command line and Python

## Sources

## See also
