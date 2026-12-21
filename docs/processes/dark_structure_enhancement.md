<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dark Structure Enhancement

This page is not written yet.

`dark_structure_enhancement` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS dark_structure_enhancement -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0 to 5 | `1` | How much the dark structure is deepened: the part of each layer that lies below its surroundings beyond the noise is taken off again this many times. 1 (the default) is clear, 0.5 gentle, 3 and more strong. |
| Smallest scale | `smallest_scale` | | whole number from 1 to 256 px | `4` px | The smallest structures that are deepened, in pixels: a scale of s pixels holds dark structures up to about s pixels across. Scales double from 1 (2 with Median-wavelet) to 256; a size between two of them takes a share of the larger. |
| Largest scale | `largest_scale` | | whole number from 1 to 256 px | `64` px | The largest structures that are deepened, in pixels, as for Smallest scale; at least Smallest scale. Each doubling about doubles the time. |
| Noise threshold | `noise_threshold` | | real number from 0 to 10 sigma | `3` sigma | How many noise widths of each layer a dark structure must lie below its surroundings before it is deepened; the noise is measured from the image. Lower values deepen fainter structure but also the grain of the sky. |
| Shadow protection | `shadow_protection` | | real number from 0 to 1 | `0.1` | The lightness at which the darkening is halved; it fades to nothing towards black, so that what is already dark does not go black. 0 lets the darkening act fully down to black, which it still never passes. |
| Layers | `layers` | Fine tuning | one of `median_wavelet`, `median` | `median_wavelet` | How the lightness is split into layers. Median-wavelet also finds lanes on a slope, such as a dust lane on the flank of a galaxy, and darkens the dark side of bright edges; Median finds only what is darker than most of its surroundings and leaves edges and slopes alone. Neither darkens the sky around stars.<br>`median_wavelet` (Median-wavelet): Medians keep bright stars and cores out of smooth wavelet layers.<br>`median` (Median): Layers of medians alone. |
| Result | `result` | Fine tuning | one of `enhanced`, `structure_mask` | `enhanced` | The enhanced image (the default), or the structure mask: what would be darkened, as the share of the lightness taken at each pixel.<br>`enhanced` (Enhanced image): The image with its dark structure deepened.<br>`structure_mask` (Structure mask): In every channel the share of the lightness that is taken, from 0 (black: nothing) towards 1. |

<!-- END GENERATED PARAMETERS dark_structure_enhancement -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU dark_structure_enhancement -->

The process runs on the CPU only.

<!-- END GENERATED GPU dark_structure_enhancement -->

## From the command line and Python

## Sources

## See also
