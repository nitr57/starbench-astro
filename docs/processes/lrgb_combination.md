<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# LRGB Combination

This page is not written yet.

`lrgb_combination` · Menu: Channels · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS lrgb_combination -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Luminance image | `luminance` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the lightness: a one-channel image such as the clear-filter stack, chosen by name among the open images in the program, or as a file path on the command line. Empty: the colour image keeps its own lightness.<br>Examples: `M42_L` |
| Red image | `red` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the red of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own red is used.<br>Examples: `M42_R` |
| Green image | `green` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the green of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own green is used.<br>Examples: `M42_G` |
| Blue image | `blue` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the blue of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own blue is used.<br>Examples: `M42_B` |
| Method | `method` | | one of `lab`, `luminance_ratio` | `lab` | | CIE L\*a\*b\* (the default) exchanges the lightness of stretched images; Luminance ratio scales the pixels of linear images.<br>`lab` (CIE L\*a\*b\* (stretched)): For stretched images: L\* is exchanged, a\* and b\* are kept. Only this method has the curves and the noise reduction.<br>`luminance_ratio` (Luminance ratio (linear)): For linear images: every pixel is scaled by its new luminance over its old one, which keeps the proportions of its channels; stretch afterwards. No curves, no noise reduction. |
| Lightness | `lightness` | | real number from 0.001 to 0.999 | `0.5` | `method` is `lab` | Midtones balance of the new lightness, from 0.001 to 0.999. At 0.5, the default, it changes nothing; under 0.5 the image gets brighter, over it darker, with black and white fixed. CIE L\*a\*b\* method only. |
| Saturation | `saturation` | | real number from 0.001 to 0.999 | `0.5` | `method` is `lab` | Midtones balance of the chroma, the strength of the colour, from 0.001 to 0.999. At 0.5, the default, it changes nothing; under 0.5 colours get stronger, over it weaker. Hues are kept and greys stay grey. A value a little under 0.5 gives back the colour that a brighter luminance has paled. CIE L\*a\*b\* method only. |
| Luminance | `luminance_weight` | Channels | real number from 0 to 1 | `1` | | How far the lightness moves from the colour's own towards that of the luminance image, from 0 to 1: at 1, the default, all the way; at 0.5 halfway; at 0 not at all. No effect without a luminance image. |
| Match the luminance | `match_luminance` | Channels | `true` or `false` | `false` | | Before the combination, multiplies the luminance image by the median of the colour's own lightness (of its luminance with Luminance ratio) over the luminance image's median, so that the two agree in the middle tones and the colour is neither paled nor darkened. Off by default; stretching both images to a similar level does the same. |
| Red | `red_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the red image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own red. |
| Green | `green_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the green image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own green. |
| Blue | `blue_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the blue image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own blue. |
| Uniform RGB ranges | `uniform_rgb` | Channels | `true` or `false` | `true` | | On (the default), the three weights are divided by the largest one, so that the strongest channel is used at full scale and the ratios between them stay. With all weights at 1 it changes nothing. |
| Noise reduction | `chrominance_noise_reduction` | Colour Noise Reduction | one of `off`, `on` | `off` | `method` is `lab` | Smooths a\* and b\* of CIE L\*a\*b\* in their finest scales, where colour noise is; the lightness is not touched. Off by default; CIE L\*a\*b\* method only.<br>`off` (Off): The colour is used unchanged.<br>`on` (On): The finest scales of a\* and b\* are removed. |
| Smoothed layers | `smoothed_layers` | Colour Noise Reduction | whole number from 1 to 6 | `4` | `chrominance_noise_reduction` is `on`, and `method` is `lab` | Number of fine scales removed from a\* and b\*, from 1 to 6. Each scale is twice the size of the one before (1 to 2 pixels, 2 to 4, and so on), so the default 4 acts up to about 16 pixels. Only with Noise reduction on. |
| Protected layers | `protected_layers` | Colour Noise Reduction | whole number from 0 to 5 | `2` | `chrominance_noise_reduction` is `on`, and `method` is `lab` | In this many of the finest removed scales, from 0 to 5 and at most Smoothed layers (2 by default), coefficients more than 3 noise widths strong are kept, so that small stars and sharp edges keep their colour. Only with Noise reduction on. |
| Keep within 0 to 1 | `keep_in_range` | Fine tuning | `true` or `false` | `true` | | On (the default), a colour that the new lightness or saturation pushes outside 0 to 1 moves towards the grey of the same lightness until it fits: lightness and hue stay, saturation drops. Off, nothing is limited. |

<!-- END GENERATED PARAMETERS lrgb_combination -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU lrgb_combination -->

The process runs on the CPU only.

<!-- END GENERATED GPU lrgb_combination -->

## From the command line and Python

## Sources

## See also
