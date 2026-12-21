<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Rotate

This page holds text moved from the former documentation and is not rewritten yet.

`rotate` · Menu: Geometry · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS rotate -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Rotation | `operation` | | one of `angle`, `anticlockwise`, `clockwise`, `half`, `mirror_horizontal`, `mirror_vertical` | `angle` | | Turn by an angle, by a quarter or a half turn, or mirror the image. Quarter turns, the half turn and the mirror images keep every sample exactly.<br>`angle` (By an angle): Turns the picture anticlockwise by Angle (clockwise if negative).<br>`anticlockwise` (90° anticlockwise): A quarter turn anticlockwise, exact.<br>`clockwise` (90° clockwise): A quarter turn clockwise, exact.<br>`half` (180°): A half turn, exact.<br>`mirror_horizontal` (Mirror left to right): The left edge becomes the right edge, exact.<br>`mirror_vertical` (Mirror top to bottom): The top edge becomes the bottom edge, exact. |
| Angle | `angle` | | real number from -180 to 180 ° | `0` ° | `operation` is `angle` | Degrees to turn the picture anticlockwise (clockwise if negative). Multiples of 90 degrees keep every sample exactly. Used with By an angle. |
| Canvas | `canvas` | | one of `expand`, `keep` | `expand` | | Whether the result grows to hold the whole turned image, or keeps the image's size and cuts away the corners.<br>`expand` (Expand): The result holds the whole turned image; its corners take the fill.<br>`keep` (Keep): The result has the image's size; what the turned image leaves empty takes the fill. |
| Interpolation | `interpolation` | | one of `auto`, `nearest`, `bilinear`, `bicubic`, `bspline`, `mitchell`, `lanczos3`, `lanczos4` | `auto` | `operation` is `angle` | How the new pixels are computed from the pixels of the image at an angle that is not a multiple of 90 degrees (used with By an angle). When the image is reduced, every method averages over the pixels that one new pixel covers, so that fine detail and noise do not alias. Crops by whole pixels, quarter turns and mirror images copy the pixels exactly whatever is chosen.<br>`auto` (Automatic): Lanczos-3, the sharpest, where the image keeps its scale, is enlarged or reduced a little; Mitchell-Netravali where it is reduced to half its size or less, which keeps the noise from turning into coarse grain.<br>`nearest` (Nearest neighbour): Takes the value of the nearest pixel unchanged: no new values, but jagged edges, and stars that shift by up to half a pixel.<br>`bilinear` (Bilinear): Mixes the four nearest pixels: smooth, a little soft, never overshoots.<br>`bicubic` (Bicubic): Keys' cubic convolution (Catmull-Rom): sharper than bilinear; held within the range of its pixels so that no dark rings appear around stars.<br>`bspline` (Cubic B-spline): The cubic B-spline: very smooth and free of rings, but softens stars and noise noticeably; it does not keep the values of existing pixels.<br>`mitchell` (Mitchell-Netravali): The cubic filter of Mitchell and Netravali: a balance of sharpness and smoothness, good for strong reductions.<br>`lanczos3` (Lanczos-3): Three-lobed Lanczos: keeps stars and fine detail sharpest; held within the range of its pixels so that no dark rings appear around stars.<br>`lanczos4` (Lanczos-4): Four-lobed Lanczos: a little sharper still and slower than Lanczos-3, held within the range of its pixels in the same way. |
| Fill with | `fill` | Fill | one of `zero`, `value`, `none` | `zero` | | What the pixels hold where the turned image leaves the canvas empty. In an image with layers, masks and the selection get 0 there, so that layers above the bottom one leave it to the bottom layer and it is not selected.<br>`zero` (Black): 0 in every channel.<br>`value` (Colour): The values of Red, Green and Blue below; an image of one channel takes Red.<br>`none` (No value): Pixels without a value (NaN), which statistics, stretches and integration leave out, as the borders of registered frames. |
| Red | `fill_red` | Fill | real number from 0 to 1 | `0` | `fill` is `value` | The value of the first channel (the only one of a grey image) where the image is filled, from 0 to 1. |
| Green | `fill_green` | Fill | real number from 0 to 1 | `0` | `fill` is `value` | The value of the second channel where the image is filled. |
| Blue | `fill_blue` | Fill | real number from 0 to 1 | `0` | `fill` is `value` | The value of the third channel (and of any further one) where the image is filled. |

<!-- END GENERATED PARAMETERS rotate -->

## Method

<!-- MOVED FROM docs/architecture.md 740-742 -->

  - `rotate`: turns the image by any angle (anticlockwise as positive) on an expanded or kept
    canvas, or by a quarter or half turn, or mirrors it; quarter and half turns and mirror images
    copy the samples, also when the angle is a multiple of 90 degrees.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU rotate -->

The process runs on the CPU only.

<!-- END GENERATED GPU rotate -->

## From the command line and Python

## Sources

## See also
