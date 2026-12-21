<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gradient Removal

This page is not written yet.

`gradient_removal` · Menu: Background · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS gradient_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Model | `model` | | one of `polynomial`, `flexible` | `polynomial` | | The kind of surface fitted to the background. Polynomial (the default) for simple gradients and for images filled with nebulae; Flexible surface for gradients that a polynomial cannot follow, such as a light dome to one side together with darker corners.<br>`polynomial` (Polynomial): A polynomial surface of the chosen Degree: stiff all over the image.<br>`flexible` (Flexible surface): A smooth surface that bends wherever the background does, as far as Stiffness allows, and passes under stars, galaxies and nebulae. |
| Background sampling | `sampling` | | one of `automatic`, `inside`, `outside` | `automatic` | | Automatic measures the whole image and applies the result through any enabled selection. Inside or Outside uses the selection only to measure the sky and corrects the whole image. At least half the pixels of a cell must belong to the sampling area. Automatic rejection remains active.<br>`automatic` (Automatic): Measure the whole image.<br>`inside` (Inside the selection): Select patches of clear sky to measure.<br>`outside` (Outside the selection): Select nebulae or galaxies to protect them from the fit. |
| Excluded sampling cells | `excluded_cells` | Fine tuning | text of at most 10016 bytes | empty | | Cells excluded on the sampling grid. Empty for none, otherwise columns x rows, a colon and one digit per cell in row order (1 excludes, 0 leaves automatic rejection in charge). Other grid sizes use relative positions.<br>Examples: `2x2:0100` |
| Degree | `degree` | | whole number from 1 to 6 | `2` | `model` is `polynomial` | How complex the removed gradient may be. 1 removes a plain slope from one side to the other; 2 (the default) also a gentle curve, such as light pollution near the horizon or a brighter middle; 3 to 4 more complex shapes. Higher degrees follow the background more closely, but can also eat into large faint nebulae. Only for the Polynomial model. |
| Stiffness | `stiffness` | | real number from 2 to 100 % | `20` % | `model` is `flexible` | How stiff the flexible surface is: the size, in per cent of the longer side of the image, of the smallest bumps and dips of the background that it follows (with half their height; larger ones closely). 20 % (the default) follows a light dome and the corners of vignetting. Raise it when nebulae lose their faint parts; lower it when a gradient is left. At 100 % it follows only shapes about as large as the image, such as vignetting. Only for the Flexible surface model. |
| Correction | `correction` | | one of `subtract`, `divide` | `subtract` | | Subtract for gradients that add light (light pollution, moonlight); Divide for gradients that dim the light (vignetting).<br>`subtract` (Subtract): Subtracts the fitted background: for light pollution, moonlight and sky glow.<br>`divide` (Divide): Divides by the fitted background: for vignetting and other dimming that the flat frames did not correct. |
| Result | `result` | | one of `corrected`, `background`, `correction` | `corrected` | | Corrected image (the default); the fitted background model itself, to see what is removed; or the correction layer, which the blend mode Subtract (or Divide) of a layer above the image turns into the correction.<br>`corrected` (Corrected image): The image with the background gradient removed.<br>`background` (Background model): The fitted background surface of every channel, in place of the image: what Subtract or Divide takes away.<br>`correction` (Correction layer): What is subtracted from the image (the background less the kept level) or what it is divided by (the background over the level), in place of the image. Laid above the image as a layer with the blend mode Subtract or Divide it gives the corrected image exactly. |
| Samples across | `samples_across` | Fine tuning | whole number from 4 to 100 | `24` | `model` is `polynomial` | Number of grid cells, each giving one background measurement, along the longer side of the image. More cells avoid objects better and follow the background more closely; fewer cells measure each point with less noise. Must be at least twice the degree plus 2. Only for the Polynomial model (the flexible surface always uses 64). |
| Tolerance | `tolerance` | Fine tuning | real number from 2 to 10 sigma | `2.5` sigma | | How far, in noise widths, a pixel may stand out from the sky in its cell, and a cell from the fitted surface, and still count as background. Smaller values leave out more stars, nebulae and galaxies; larger values keep more cells, which helps when the gradient is strong and the field is empty. |
| Keep background level | `keep_level` | Fine tuning | `true` or `false` | `true` | | On: the average background brightness is kept, only its unevenness goes. Off: the background ends up around 0 (only with Subtract; Divide always keeps the level). |

<!-- END GENERATED PARAMETERS gradient_removal -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU gradient_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU gradient_removal -->

## From the command line and Python

## Sources

## See also
