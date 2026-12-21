<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Convolution

This page is not written yet.

`convolution` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS convolution -->

| Parameter | Identifier | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|
| Kernel | `kernel` | one of `shape`, `matrix`, `image` | `shape` | | Where the weights come from: a shape, a matrix you write, or an image.<br>`shape` (Shape): A smooth spot given by its radius, shape, aspect ratio and rotation.<br>`matrix` (Matrix): Weights written as rows of numbers, up to 15 x 15.<br>`image` (Image): Another image, such as a star cut out of an exposure. |
| Radius | `radius` | real number from 0.3 to 250 px | `2` px | `kernel` is `shape` | The size of the spot along its long axis, in pixels: for Shape 2 the standard deviation of the Gaussian. Only for Kernel Shape. |
| Shape | `shape` | real number from 0.5 to 10 | `2` | `kernel` is `shape` | How the weights fall off: 2 is a Gaussian, below 2 a sharper peak with wider wings, above 2 a flatter top with a steeper edge. Only for Kernel Shape. |
| Aspect ratio | `aspect_ratio` | real number from 0.1 to 1 | `1` | `kernel` is `shape` | The short axis of the spot as a share of the long one; 1 is round. The short axis is at least 0.3 pixels. Only for Kernel Shape. |
| Rotation | `rotation` | real number from 0 to 180 ° | `0` ° | `kernel` is `shape` | The angle of the long axis, anticlockwise from the horizontal as the image is shown. No effect at Aspect ratio 1. Only for Kernel Shape. |
| Matrix | `matrix` | text of at most 8192 bytes: a matrix, one row per line, its numbers separated by spaces | `1 2 1`<br>`2 4 2`<br>`1 2 1` | `kernel` is `matrix` | The weights, one row per line or with a semicolon between rows, the numbers separated by spaces, such as 1 2 1; 2 4 2; 1 2 1. An odd number of rows and of columns, each up to 15; decimals with a point. Only for Kernel Matrix. |
| Kernel image | `kernel_image` | text of at most 1024 bytes: the name of an image | empty | `kernel` is `image` | The image that is the kernel: in the program the name of an open image, on the command line the path of a file. One channel, or as many as the image; at most 2049 x 2049 pixels. Only for Kernel Image.<br>Examples: `PSF` |
| Centre | `kernel_centre` | one of `image_centre`, `centroid` | `centroid` | `kernel` is `image` | Which pixel of the kernel image stands for the pixel being computed. Only for Kernel Image.<br>`image_centre` (Image centre): The middle pixel; half a pixel off the middle along a side of an even number of pixels.<br>`centroid` (Centroid): The middle of the bright part (samples of at least half the largest), of all channels together. |
| Remove background | `remove_background` | `true` or `false` | `true` | `kernel` is `image` | Subtracts from each channel of the kernel image the median of its outermost ring of pixels, the sky around a star, so that it does not widen the kernel. Only for Kernel Image. |
| Keep brightness | `keep_brightness` | `true` or `false` | `true` | | Divides the weights by their sum, so that the image keeps its brightness. A kernel whose weights add up to about 0, such as an edge filter, is used as it is. Off, the weights are used as they are: a shape brightens the image by the sum of its weights. |
| Result | `result` | one of `as_computed`, `absolute`, `rescaled` | `as_computed` | `kernel` is `matrix` or `image` | As computed, also below 0; Absolute, its magnitude; Rescaled, the smallest and largest value over all channels mapped to 0 and 1. Only for Kernel Matrix and Image.<br>`as_computed` (As computed): The convolution as it is, also below 0.<br>`absolute` (Absolute): The magnitude of the convolution, such as the strength of an edge.<br>`rescaled` (Rescaled): The range of the convolution mapped to 0 to 1 over all channels. |

<!-- END GENERATED PARAMETERS convolution -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU convolution -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU convolution -->

## From the command line and Python

## Sources

## See also
