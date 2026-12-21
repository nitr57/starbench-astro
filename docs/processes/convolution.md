<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Convolution

This page holds text moved from the former documentation and is not rewritten yet.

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

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 1366-1416 -->

  - `convolution`: convolves with a general kernel (`processes/convolution_kernel.h` builds it,
    `multiscale/convolution_2d.h` convolves): a shape, a typed matrix or another open image.
    True convolution, not correlation: a bright pixel turns into the kernel as written, row 0 at
    the top. Mirrored borders, also where the kernel is larger than the image. The shape is the
    generalised normal distribution w = exp(-(d^k) / k) with d the distance in radii on an
    ellipse (aspect ratio, rotation anticlockwise from the x axis in degrees), cut where the
    weight beyond holds exp(-8) of the total (the reach D from Q(2 / k, D^k / k) = exp(-8), the
    regularised incomplete gamma function by its series and continued fraction; 4 radii for
    k = 2, 10.4 for k = 1, 52 for k = 0.5), at most 1024 pixels; k = 2 with aspect ratio 1 is the
    kernel of `gaussian_blur` and goes through its code, bit for bit. A matrix is up to 15 x 15
    numbers of odd counts, rows by line breaks or semicolons, numbers by spaces, tabs or ", "; a
    comma between digits is refused where it stands. A kernel image of one channel serves every
    channel, one of the image's channels gives each its own, at most 2049 x 2049; its background
    (median of the outermost ring of pixels) is subtracted by default and its centre is the
    centroid of the pixels of at least half the peak by default. Keep brightness divides by the
    sum of the weights where it is not 0 (within 1e-6 of the sum of their magnitudes counts as
    0). Results of a matrix or image: as computed, absolute or rescaled to 0..1 over all channels.
    Samples without a value keep it; around them a kernel of weights of at least 0 renormalises
    to the usable samples (normalised convolution), and one with negative weights counts them as
    the centre sample. Direct sums in double for small kernels, else overlap-save Fourier
    transforms in tiles of up to 4096 x 4096 by ranges of magnitudes 2^6 wide, the way chosen
    by the cost of each (`convolution_way`: the tiled cost grows with the ranges that hold at
    least 1/32 of the samples, each transformed on its own); tiles of up to 512 x 512 are
    computed several at once, larger ones line by line on the threads, and the results of both
    ways do not depend on the number of threads. The tiled results lie within half a unit in the
    last place of their float plus 4e-8 S M of the exact sums, S the sum of the magnitudes of
    the weights and M the largest
    magnitude within the kernel's reach (the derivation from Higham's bound of the transform is
    at the top of `convolution_2d.h`); a normalised result within 4e-8 S M divided by the share
    of the weights on usable samples, and summed directly, as the direct way does, where that
    share as the transforms give it is at most 2^-10. Each kernel of a kernel image with the
    image's channels takes its own way, measured on its own channel; one kernel for every
    channel takes one way for all. Working memory: up to about 750 MiB besides the image and
    the result.
    The flux calibration in the header stays with Keep brightness and a sum of the weights that
    does not count as 0 (negative weights included, as in a sharpening kernel) and a result as
    computed, and goes with a sum that counts as 0, an absolute or rescaled result or Keep
    brightness off (`ProcessDeclaration::changes_flux_scale_with`); a run of edits of an
    adjustment layer that continues one step decides it from the header before the step and
    the last parameters. On a GPU device it computes where the CPU takes the direct sums for
    every channel's kernel, with the CPU's bits (see the GPU section below), and leaves the
    Fourier transform in tiles, and any run in which a kernel takes it, to the CPU.
    The window edits the matrix in a grid and shows the kernel (see "Matrix editor and kernel
    view" below), both through `starbench/convolution_kernel.h`, which gives the kernel of a
    parameter set as the computation uses it and reads a matrix as the check does.
    Sources: R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed. (2008),
    sections 3.4 to 3.6; H. Knutsson and C.-F. Westin, CVPR 1993, 515-523; A. V. Oppenheim and
    R. W. Schafer, "Discrete-Time Signal Processing", 3rd ed. (2010), section 8.7.3; N. J.
    Higham, "Accuracy and Stability of Numerical Algorithms", 2nd ed. (2002), theorem 24.2;
    S. Nadarajah, Journal of Applied Statistics 32 (2005), 685-694; NIST Digital Library of
    Mathematical Functions, sections 8.7 and 8.9.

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
