<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Saturation

This page holds text moved from the former documentation and is not rewritten yet.

`saturation` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS saturation -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0 to 4 | `1.5` | How strong the colours become: 1 leaves them as they are, above 1 makes them stronger (2 doubles every pixel's distance from grey), below 1 weaker, 0 makes the image grey. |
| Hue | `hue_centre` | | real number from 0 to 360 degrees | `0` degrees | The colour in the middle of the hue range, on the colour circle: 0 red, 60 yellow, 120 green, 180 cyan, 240 blue, 300 magenta. Has no effect while the hue range is 360. |
| Hue range | `hue_width` | | real number from 0 to 360 degrees | `360` degrees | How wide the range of hues around Hue is that changes fully. 360 changes every hue, grey included; less leaves the other hues and grey as they are. |
| Hue falloff | `hue_falloff` | Fine tuning | real number from 0 to 180 degrees | `30` degrees | Over how many degrees beyond either end of the hue range the effect fades out smoothly. 0 gives a sharp edge, which can show as a seam where the hue of a nebula passes the end of the range. |
| Protect shadows below | `shadow_limit` | | real number from 0 to 1 | `0.25` | Pixels with a luminance below this stay as they are, so that the colour noise of the background does not grow. Set it to about the brightness of the background; 0 changes everything brighter than black. |
| Shadow fade | `shadow_fade` | Fine tuning | real number from 0 to 1 | `0.25` | Over how wide a range of luminance above the shadow limit the effect grows smoothly to its full strength. 0 gives a sharp step. |
| Protect highlights | `protect_highlights` | | `true` or `false` | `true` | On: the brightest pixels, such as the cores of stars, keep their colour; the effect fades out towards the highlight limit. Off: they change like the rest. |
| Protect highlights above | `highlight_limit` | Fine tuning | real number from 0 to 1 | `1` | With Protect highlights on, pixels with a luminance above this stay as they are. |
| Highlight fade | `highlight_fade` | Fine tuning | real number from 0 to 1 | `0.2` | Over how wide a range of luminance below the highlight limit the effect fades out smoothly. 0 gives a sharp step. |
| Keep within 0 to 1 | `keep_in_range` | Fine tuning | `true` or `false` | `true` | On: a pixel whose stronger colour would take a channel above 1 or below 0 gets only as much more colour as fits, with its brightness and hue kept. Off: such values are kept as they come. |

<!-- END GENERATED PARAMETERS saturation -->

## Method

<!-- MOVED FROM docs/architecture.md 768-773 -->

  - `saturation`: moves each pixel away from or towards the grey of its BT.709 luminance,
    Y + k (c - Y) (Haeberli and Voorhies 1994), so that luminance and hue stay; k follows the
    amount, weighted by a range of hues (the angle of the chroma plane, Gonzalez and Woods, red at
    0 degrees as in Smith 1978, computed without trigonometry in the kernel) and by smooth ramps
    that protect the shadows and highlights, optionally limited per pixel so that no channel
    leaves 0 to 1.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU saturation -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU saturation -->

## From the command line and Python

## Sources

## See also
