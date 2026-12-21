<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Resample

This page holds text moved from the former documentation and is not rewritten yet.

`resample` · Menu: Geometry · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS resample -->

| Parameter | Identifier | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|
| Size by | `size_by` | one of `scale`, `width`, `height`, `width_and_height`, `integer_reduction`, `integer_enlargement` | `scale` | | How the new size is given.<br>`scale` (Scale): Both sides by the same percentage.<br>`width` (Width): A width in pixels; the height follows in proportion.<br>`height` (Height): A height in pixels; the width follows in proportion.<br>`width_and_height` (Width and height): Both in pixels; the proportions may change.<br>`integer_reduction` (Integer reduction): Blocks of Factor x Factor pixels become one, as binning does.<br>`integer_enlargement` (Integer enlargement): Each pixel becomes Factor x Factor pixels of its value. |
| Scale | `scale` | real number from 1 to 10000 % | `50` % | `size_by` is `scale` | The new size in percent of the image's: 50 % halves each side. Used with Scale. |
| Width | `width` | whole number from 1 to 1000000 px | `1000` px | `size_by` is `width` or `width_and_height` | The width of the result in pixels. Used with Width (the height follows in proportion) and with Width and height. |
| Height | `height` | whole number from 1 to 1000000 px | `1000` px | `size_by` is `height` or `width_and_height` | The height of the result in pixels. Used with Height (the width follows in proportion) and with Width and height. |
| Factor | `factor` | whole number from 2 to 64 | `2` | `size_by` is `integer_reduction` or `integer_enlargement` | How many pixels along each side become one (reduction) or how many one becomes (enlargement). Used with Integer reduction and Integer enlargement. |
| Combine by | `statistic` | one of `average`, `median`, `minimum`, `maximum` | `average` | `size_by` is `integer_reduction` | How a block of pixels becomes one: the average lowers the noise most; the median ignores a hot pixel or a cosmic ray; the minimum and maximum keep the darkest or brightest. Pixels without a value are left out. Used with Integer reduction.<br>`average` (Average): The mean of the block.<br>`median` (Median): The middle value of the block.<br>`minimum` (Minimum): The smallest value of the block.<br>`maximum` (Maximum): The largest value of the block. |
| Interpolation | `interpolation` | one of `auto`, `nearest`, `bilinear`, `bicubic`, `bspline`, `mitchell`, `lanczos3`, `lanczos4` | `auto` | `size_by` is `scale`, `width`, `height` or `width_and_height` | How the new pixels are computed from the pixels of the image (used with Scale, Width, Height and Width and height). When the image is reduced, every method averages over the pixels that one new pixel covers, so that fine detail and noise do not alias. Crops by whole pixels, quarter turns and mirror images copy the pixels exactly whatever is chosen.<br>`auto` (Automatic): Lanczos-3, the sharpest, where the image keeps its scale, is enlarged or reduced a little; Mitchell-Netravali where it is reduced to half its size or less, which keeps the noise from turning into coarse grain.<br>`nearest` (Nearest neighbour): Takes the value of the nearest pixel unchanged: no new values, but jagged edges, and stars that shift by up to half a pixel.<br>`bilinear` (Bilinear): Mixes the four nearest pixels: smooth, a little soft, never overshoots.<br>`bicubic` (Bicubic): Keys' cubic convolution (Catmull-Rom): sharper than bilinear; held within the range of its pixels so that no dark rings appear around stars.<br>`bspline` (Cubic B-spline): The cubic B-spline: very smooth and free of rings, but softens stars and noise noticeably; it does not keep the values of existing pixels.<br>`mitchell` (Mitchell-Netravali): The cubic filter of Mitchell and Netravali: a balance of sharpness and smoothness, good for strong reductions.<br>`lanczos3` (Lanczos-3): Three-lobed Lanczos: keeps stars and fine detail sharpest; held within the range of its pixels so that no dark rings appear around stars.<br>`lanczos4` (Lanczos-4): Four-lobed Lanczos: a little sharper still and slower than Lanczos-3, held within the range of its pixels in the same way. |

<!-- END GENERATED PARAMETERS resample -->

## Method

<!-- MOVED FROM docs/architecture.md 743-745 -->

  - `resample`: changes the number of pixels by a scale, to a width or a height (the proportions
    kept) or to both, by integer reduction (blocks of n x n pixels combined by their average,
    median, minimum or maximum) or by integer enlargement (each pixel repeated).

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU resample -->

The process runs on the CPU only.

<!-- END GENERATED GPU resample -->

## From the command line and Python

## Sources

## See also
