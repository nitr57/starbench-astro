<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gaussian Blur

`gaussian_blur` · Menu: Noise and Detail · Linear data: either · GPU: bit-equal, fast variant

Gaussian Blur softens the image evenly. Every pixel becomes a weighted mean of the pixels around it,
and structures smaller than about the radius disappear.

## When to use it

- You prepare a mask or another helper image: a blurred copy of an image makes a mask with soft
  edges.
- A copy that holds only the colour of the picture has colour noise. A slight blur lowers it.
- You want to see only the broad shading of an image. A radius of several hundred or thousand pixels
  leaves little else.
- To reduce the noise of the picture itself, use [Wavelet Noise Reduction](wavelet_noise_reduction.md).
  It keeps stars and detail much better.
- For a blur that is not round or falls off in another way, use [Convolution](convolution.md).

## In the program

The window has one setting, **Radius**. Its slider is logarithmic, so small radii can be set as finely
as large ones.

While you look at the image reduced in size, the preview may blur a reduced copy, with the radius
reduced alike. The copy is never so small that the radius on it falls below 0.75 pixels. Apply always
computes the full image.

## Parameters

<!-- BEGIN GENERATED PARAMETERS gaussian_blur -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Radius | `radius` | real number from 0.3 to 5000 px | `2` px | The standard deviation (sigma) of the Gaussian, in pixels. The blur reaches about four times as far. |

<!-- END GENERATED PARAMETERS gaussian_blur -->

The radius is a standard deviation, not the edge of the blur. At a distance of one radius the weight
has fallen to 0.61 of that at the centre, at two radii to 0.14. A star grows less than one might
expect: with a profile like a Gaussian of 1.5 pixels it becomes 2.5 pixels wide after a blur of 2, because
the squares of the widths add up (`tests/gaussian_blur_test.cpp`).

## Method

1. The weights of a Gaussian [S1] are computed from the radius. They fall off with the distance, end at
   four radii and add up to 1, so an even area keeps its brightness.

   Code: `engine/src/multiscale/plane_filters.cpp`, function `gaussian_kernel`.

2. Each channel is smoothed along its rows and then along its columns. Beyond the border the image
   continues as its own mirror image.

   Code: `engine/src/multiscale/plane_filters.cpp`, function `smooth_plane`.

3. Pixels that had no value get their old content back.

   Code: `engine/src/processes/gaussian_blur.cpp`, type `GaussianBlur`.

## Mathematics

The formulas stand on the page [Convolution and boundaries](../methods/convolution-and-boundaries.md):
the [Gaussian and its weights](../methods/convolution-and-boundaries.md#gaussian), the
[mirror rule](../methods/convolution-and-boundaries.md#mirror-rule) and the
[treatment of samples without a value](../methods/convolution-and-boundaries.md#samples-without-a-value).
The standard deviation $\sigma$ there is Radius (`radius`) in pixels, without conversion.

### How exact a result is

Up to radius 100 the sums are formed term by term. Above it the same weights are applied in another
way, partly by Fourier transform, whose time grows far more slowly with the radius. The method stays
the same, and both ways keep a bound.

| Symbol | Meaning |
|---|---|
| $M$ | largest magnitude of a sample within reach of the blur |
| $W$ | share of the weight that falls on samples with a value |
| $E$ | largest difference from the exact blur, before the result is rounded to a 32-bit float |

$$
E = \begin{cases}
6 \cdot 10^{-8} M + 2^{-150} & \text{radius} \le 100 \cr
1.2 \cdot 10^{-7} M + 2^{-150} & \text{radius} > 100
\end{cases}
$$

Code: `engine/src/processes/gaussian_blur.cpp`, type `GaussianBlur`.
Starbench's derivation: from the rounding of the sums along the rows to a float, and above radius 100
the error of the transform on top; the steps stand in the comment at the top of the file.

Next to samples without a value the first term counts twice, and the sum is divided by $W$. $M$ looks only
at samples *within reach*, so a bright star elsewhere in the image does not disturb a faint area.
`tests/gaussian_blur_test.cpp` compares the results with sums in higher precision. For samples from 0 to 1
it allows 1.3e-7, with the rounding to a float included, at radius 100, just above it and up to 5000.

## Edge cases, NaN and colour

- NaN and infinite values: stay as they are, and are left out of the means of their neighbours. A
  channel without any finite value stays as it is.
- Values outside 0 to 1: nothing is clipped. As all weights are above 0 and add up to 1, no result
  leaves the range of the samples around it, apart from rounding.
- Where only 0 lies within reach, the result is exactly 0.
- Images smaller than the blur: are mirrored as often as needed. A radius much larger than the image
  brings every pixel close to one mean value.
- Very narrow, very long images: above radius 100 the work needs about 80 bytes for each pixel of a
  line lengthened by eight radii, for each line computed at the same time. For an ordinary image that
  is a fraction of its size; for an image one pixel wide and millions long it is tens of times its
  size.
- Colour, alpha and further channels: every channel is blurred on its own with the same radius.
- Selection and mask: a selection mixes the blurred sample with the old one by its weight. With Layer ›
  Edit Mask the process blurs the mask of the layer.
- A flux calibration in the header stays, because the blur does not change what a unit of the samples
  stands for.

## GPU

<!-- BEGIN GENERATED GPU gaussian_blur -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 2.5E-05 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU gaussian_blur -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. Previews use the fast variant, also while the CPU is chosen if the computer has a
discrete or integrated graphics card. Apply, the command line, Python and the MCP server use the
bit-equal path when a device is chosen.

A radius above 100 is always computed on the CPU, on both paths: its transform is faster there than
direct sums on the device. If the device cannot hold tiles as wide as the reach of the blur, the step
fails with a message.

The bit-equal path repeats the operations of the CPU in the same order in 64-bit arithmetic;
`tests/exact_gpu_processes_test.cpp` compares the bits. The bound of the fast variant is derived in
`engine/src/processes/gaussian_smoothing_fast.comp`: at radius 100 the rounding errors of a result add
up to at most 370 times $2^{-24}$, which is 2.21e-5.

## From the command line and Python

- `starbench-cli apply gaussian_blur input.xisf output.xisf --radius 5`; see
  [Command line](../cli.md).
- `starbench.gaussian_blur(image, radius=5)`; see [Python](../python.md). The image is changed in
  place.

## Sources

- [S1] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008), section 3.5
  (smoothing spatial filters) and section 4.8.3 (Gaussian lowpass filters). Used for: smoothing with a
  Gaussian.

The sources of the mirror rule and of the treatment of missing samples are on the method page linked
above.

## See also

- [Convolution and boundaries](../methods/convolution-and-boundaries.md), the mathematics of the blur
- [Convolution](convolution.md), for other kernels
- [Unsharp Mask](unsharp_mask.md), which sharpens with the same blur
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), for the noise of the picture
- [Layers and masks](../user/layers-and-masks.md), for masks
