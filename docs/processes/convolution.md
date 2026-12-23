<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Convolution

`convolution` · Menu: Noise and Detail · Linear data: either · GPU: bit-equal, fast variant

Convolution replaces every pixel by a weighted sum of the pixels around it. The weights, called the
kernel, are yours to choose: a smooth spot, a matrix you write, or another image. Depending on them the
image is blurred, sharpened, or reduced to its edges.

## When to use it

- You want a blur that is not round, or one with a sharper peak or a flatter top than a Gaussian.
- An image should get the blur of another one. Cut a star out of the blurred exposure and use it as the
  kernel.
- You want to apply a filter whose weights you know, such as a mean, a Laplacian or a Sobel filter.
- For a round blur with a radius above 250 pixels, use [Gaussian Blur](gaussian_blur.md). At smaller radii
  it gives the same result as this process with its default shape.
- To sharpen a picture, use [Unsharp Mask](unsharp_mask.md) or
  [Wavelet Sharpening](wavelet_sharpening.md). They limit rings and noise, which a sharpening matrix
  does not.

## In the program

The window shows only the settings that belong to the chosen **Kernel**, and **Keep brightness**, which
belongs to all three. Below the choice it draws the kernel as it lies on the image, first row at the top.
The larger a weight, the more it stands out. Negative weights have the accent colour and a bar across.
The line below gives the size. A large kernel is drawn from weights a few pixels apart. For a kernel image
the window shows no picture, only the size and the number of channels.

- **Matrix** opens a grid. Under **Size** you set rows and columns, each an odd number up to 15.
  **Templates** replaces the matrix with one of ten filters: smoothing, sharpening, Laplacian, Sobel and
  emboss. **Text** switches between the grid and the matrix as text. You can paste a table from a
  spreadsheet into the grid. The line below shows the sum of the weights.
- **Image** offers the open images. An image that has been closed is marked as not open.

After a step with a kernel image, the program says which size, centre and background the kernel had. The
document keeps the result of such a step and does not compute it again, and the step cannot be an
adjustment layer. A shape and a matrix can.

While you look at the image reduced in size, the preview may use a reduced copy, but only for **Shape** with
**Keep brightness** on. Otherwise it uses the full image, as Apply always does.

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
| Kernel image | `kernel_image` | text of at most 1024 bytes: the name of an image | empty | `kernel` is `image` | The image that is the kernel: in the program the name of an open image, on the command line the path of a file; in Python, starbench.convolve_with_image takes the image itself. One channel, or as many as the image; at most 2049 x 2049 pixels. Only for Kernel Image.<br>Examples: `PSF` |
| Centre | `kernel_centre` | one of `image_centre`, `centroid` | `centroid` | `kernel` is `image` | Which pixel of the kernel image stands for the pixel being computed. Only for Kernel Image.<br>`image_centre` (Image centre): The middle pixel; half a pixel off the middle along a side of an even number of pixels.<br>`centroid` (Centroid): The middle of the bright part (samples of at least half the largest), of all channels together. |
| Remove background | `remove_background` | `true` or `false` | `true` | `kernel` is `image` | Subtracts from each channel of the kernel image the median of its outermost ring of pixels, the sky around a star, so that it does not widen the kernel. Only for Kernel Image. |
| Keep brightness | `keep_brightness` | `true` or `false` | `true` | | Divides the weights by their sum, so that the image keeps its brightness. A matrix whose weights add up to about 0, such as an edge filter, is used as it is; a kernel image with such a sum is refused. Off, the weights are used as they are: a shape brightens the image by the sum of its weights. |
| Result | `result` | one of `as_computed`, `absolute`, `rescaled` | `as_computed` | `kernel` is `matrix` or `image` | As computed, also below 0; Absolute, its magnitude; Rescaled, the smallest and largest value over all channels mapped to 0 and 1. Only for Kernel Matrix and Image.<br>`as_computed` (As computed): The convolution as it is, also below 0.<br>`absolute` (Absolute): The magnitude of the convolution, such as the strength of an edge.<br>`rescaled` (Rescaled): The range of the convolution mapped to 0 to 1 over all channels. |

<!-- END GENERATED PARAMETERS convolution -->

### Which kernel when

| Kernel | Take it for |
|---|---|
| **Shape** | smoothing, evenly or along one direction |
| **Matrix** | small filters, also with negative weights: sharpening, edges, emboss |
| **Image** | a measured blur, such as that of a star |

### Writing a matrix

- One row stands on each line, or between semicolons: `1 2 1; 2 4 2; 1 2 1`.
- Numbers are separated by spaces, tabs, or a comma followed by a space.
- Decimals have a point. A comma between two digits is refused, so that `0,5` is not read as 0 and 5.
- The weight in the middle belongs to the pixel being computed. A matrix of zeros alone is refused.

### Preparing a kernel image

- Cut out the star with a border of sky around it. Keep **Remove background** on, so that the sky does not
  widen the kernel.
- **Centroid** finds the middle of the star. With **Image centre** an even number of pixels puts the
  centre half a pixel off, and the image shifts by as much.
- Every pixel of the kernel image must have a value.

## Method

1. The weights are made from the shape, the matrix or the kernel image.

   Code: `engine/src/processes/convolution_kernel.cpp`, functions `shape_kernel`, `matrix_kernel` and
   `image_kernels`.

2. With **Keep brightness** they are divided by their sum. A matrix whose sum counts as 0, such as
   an edge filter, stays as it is. A kernel image with such a sum is refused.

   Code: `engine/src/processes/convolution_kernel.cpp`, functions `keep_brightness` and
   `sum_counts_as_zero`.

3. Every channel is convolved with the kernel. A single bright pixel turns into the kernel as it is
   written or shown, not mirrored. Beyond the border the image continues as its own mirror image.

   Code: `engine/src/processes/convolution.cpp`, type `Convolution`.

4. For a matrix or a kernel image, **Result** can turn the values into magnitudes, or spread them from 0
   to 1.

   Code: `engine/src/processes/convolution.cpp`, function `apply_result`.

## Mathematics

The convolution itself stands on the page
[Convolution and boundaries](../methods/convolution-and-boundaries.md#convolution-with-any-kernel) [S1],
together with the [mirror rule](../methods/convolution-and-boundaries.md#mirror-rule) and the
[treatment of samples without a value](../methods/convolution-and-boundaries.md#samples-without-a-value).
This page describes how the parameters become the weights $w(i, j)$ used there.

| Symbol | Meaning |
|---|---|
| $x$, $y$ | distance of a weight from the centre of the kernel, in pixels to the right and downwards |
| $s$ | long axis: Radius (`radius`), in pixels |
| $t$ | short axis, in pixels |
| $A$ | Aspect ratio (`aspect_ratio`) |
| $\alpha$ | Rotation (`rotation`), anticlockwise from the horizontal; the parameter is in degrees |
| $u$, $v$ | $x$ and $y$ in the axes of the ellipse, in units of these axes |
| $d$ | distance from the centre in these units |
| $k$ | Shape (`shape`) |
| $w$ | a weight |
| $D$ | distance $d$ at which the kernel ends |
| $Q(a, T)$ | regularised upper incomplete gamma function |
| $h_x$, $h_y$ | half width and half height of the kernel, in pixels |
| $w'$ | the weight after Keep brightness (`keep_brightness`) |
| $K(i, j)$ | sample of the kernel image in column $i$ and row $j$, all channels added after the background is subtracted |
| $K_{\max}$ | the largest $K(i, j)$ |
| $(i_0, j_0)$ | centre of the kernel image |
| $c$, $c'$ | a sample of the convolution, and the same after Result (`result`) |
| $n$ | number of weights |
| $M$ | largest magnitude of a sample within reach of the kernel |

### The shape

$$
u = \frac{x \cos\alpha - y \sin\alpha}{s}, \qquad v = \frac{x \sin\alpha + y \cos\alpha}{t}, \qquad
t = \max(s A, \thinspace 0.3)
$$

$$
d = \sqrt{u^2 + v^2}, \qquad w = \exp\left(-\frac{d^k}{k}\right)
$$

Code: `engine/src/processes/convolution_kernel.cpp`, function `shape_taps`.
Source: [S2] for the profile; the ellipse and the least short axis of 0.3 pixels are Starbench's choice: a
preview on a reduced copy, which divides the radius, is then not refused where the full image is accepted.

For $k = 2$ this is a Gaussian with the standard deviation $s$ along the long and $t$ along the short
axis. For another $k$, Radius is a size but not the standard deviation. The largest weight is 1, at the
centre.

### Where the shape ends

A Gaussian ends at $D = 4$, as in Gaussian Blur. For another $k$ the kernel leaves out the same share of
the weight, $e^{-8}$, which is what lies beyond 4 standard deviations of a Gaussian in the plane:

$$
Q\left(\frac{2}{k}, T\right) = e^{-8}, \qquad D = (k T)^{1/k}
$$

Code: `engine/src/processes/convolution_kernel.cpp`, functions `shape_reach_radii` and
`upper_gamma_share`.
Starbench's derivation: the weight beyond $d = D$ is the integral of $w$ over the plane from there on; with
$T = D^k / k$ in place of $d$ it becomes the share $Q(2/k, T)$ of the whole. [S3] gives the function $Q$.

| $k$ | 0.5 | 0.75 | 1 | 1.5 | 2 | 3 | 4 | 6 | 10 |
|---|---|---|---|---|---|---|---|---|---|
| $D$ | 52.1 | 18.4 | 10.4 | 5.62 | 4 | 2.76 | 2.25 | 1.80 | 1.48 |

The kernel is the rectangle around the turned ellipse $d \le D$:

$$
h_x = \left\lceil D \sqrt{s^2 \cos^2\alpha + t^2 \sin^2\alpha} \right\rceil, \qquad
h_y = \left\lceil D \sqrt{s^2 \sin^2\alpha + t^2 \cos^2\alpha} \right\rceil
$$

Code: `engine/src/processes/convolution_kernel.cpp`, function `shape_reach`.
Starbench's derivation: the greatest $x$ and $y$ on the ellipse with the half axes $D s$ and $D t$, turned
by $\alpha$.

A kernel that would reach more than 1024 pixels is refused. With Shape 0.5 that happens from a radius of
about 20 pixels on.

### Keep brightness

$$
w' = \begin{cases}
\dfrac{w}{\sum w} & \lvert \sum w \rvert > 10^{-6} \sum \lvert w \rvert \cr
w & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/convolution_kernel.cpp`, functions `keep_brightness` and
`sum_counts_as_zero`.
Starbench's choice: the image keeps its brightness; a sum this small counts as 0, as that of an edge
filter, whose weights stay as they are.

Without Keep brightness the weights are used as they are. A shape then multiplies the brightness of an even
area by the sum of its weights.

### The centre of a kernel image

The background of each channel is the median of the outermost ring of its pixels, if Remove background
(`remove_background`) is on. What falls below 0 by it stays. With Centre (`kernel_centre`) set to Centroid
the centre is

$$
(i_0, j_0) = \operatorname{round}\left( \frac{\sum K(i, j) \thinspace (i, j)}{\sum K(i, j)} \right)
\qquad \text{over all } (i, j) \text{ with } K(i, j) \ge \tfrac{1}{2} K_{\max}
$$

Code: `engine/src/processes/convolution_kernel.cpp`, functions `read_kernel_image` and `ring_median`.
Starbench's choice: one centre for all channels, so that the colours do not shift against each other.

With Image centre it is $(\lfloor W/2 \rfloor, \lfloor H/2 \rfloor)$ for an image of $W \times H$ pixels,
counted from 0. A kernel image of one channel serves every channel of the image; one with as many channels
as the image gives each its own.

### Result

$$
c' = \begin{cases}
c & \text{As computed} \cr
\lvert c \rvert & \text{Absolute} \cr
\dfrac{c - \min c}{\max c - \min c} & \text{Rescaled}
\end{cases}
$$

Code: `engine/src/processes/convolution.cpp`, function `apply_result`.
Starbench's choice: Absolute gives, for example, the strength of an edge.

The minimum and maximum of Rescaled are those of the finite values of all channels together. If all values are
equal, Rescaled gives 0.

### How exact a result is

The settings decide how the sums are formed, and with it how close a result comes to the exact convolution:

| Kernel | How it is computed |
|---|---|
| Shape 2 with Aspect ratio 1, the default | with the code of Gaussian Blur, never by the transform in tiles |
| any other with up to 120 weights other than 0, such as every matrix up to 9 × 9 | term by term |
| any other with more weights | term by term, or by Fourier transform in overlapping tiles where that costs less for the kernel and the image |

**Round Gaussian.** It keeps the bound of [Gaussian Blur](gaussian_blur.md#how-exact-a-result-is), which
depends on the radius. Without Keep brightness the blurred image is multiplied by the sum of the weights, and
its error with it. `tests/convolution_test.cpp` compares the bits with Gaussian Blur on the CPU at five radii
from 0.3 to 101.5. For samples from 0 to 1 `tests/gaussian_blur_test.cpp` allows 1.3e-7, with the rounding to a
float included, at radius 100 and above.

**Every other kernel.** Before it is rounded to a 32-bit float, a result $c$ lies close to the exact
convolution $c_{\mathrm{exact}}$:

$$
\lvert c - c_{\mathrm{exact}} \rvert \le \begin{cases}
(n + 1) \thinspace 2^{-53} \thinspace M \sum \lvert w' \rvert & \text{term by term} \cr
4 \cdot 10^{-8} \thinspace M \sum \lvert w' \rvert & \text{Fourier transform}
\end{cases}
$$

Code: `engine/src/multiscale/convolution_2d.cpp`, functions `convolve_direct` and `convolve_planes`.
Source: [S4] for the error of the transform; the bound for the tiles is derived from it at the top of
`engine/src/multiscale/convolution_2d.h`, where the bound of the direct sums stands too.

$n$ is the number of weights and $M$ the largest magnitude of a sample within reach of the kernel, so a
bright star elsewhere does not disturb a faint result. `tests/convolution_test.cpp` compares both ways with
sums in higher precision. It allows the second bound for the transform and twice the first for the direct
sums, next to the rounding to a float.

**Next to samples without a value** the bound of such a kernel depends on the signs of its weights. That of the
round Gaussian stands on the page of Gaussian Blur.

- A kernel without negative weights divides by the share of its weights that falls on samples with a value.
  Its bound is divided by this share too. Where the share is at most $2^{-10}$, the sum is always formed
  term by term.
- A kernel with a negative weight does not divide, and the bound stays as it is.

## Edge cases, NaN and colour

- NaN and infinite values: stay as they are. Around them a kernel without negative weights takes the
  weighted mean of the samples that have a value, or 0 if all its weights fall on others. Without
  **Keep brightness** this mean is multiplied by the sum of the weights. A kernel with negative
  weights counts a missing sample as the one at the centre, so a level area stays level.
- Values outside 0 to 1: nothing is clipped. Kernels with negative weights give values below 0 and above
  the brightest sample. **Absolute** and **Rescaled** act on finite samples; a NaN stays.
- Where only 0 lies within reach, the result is exactly 0, before **Rescaled** moves it.
- An image smaller than the kernel: is mirrored as often as needed.
- Refused with a message: a kernel image with a pixel without a value, with more than 2049 pixels on a
  side, or with a number of channels that is neither 1 nor that of the image; one that reaches more than
  1024 pixels from its centre; one without a sample above 0, if the centroid is asked for; and, with **Keep
  brightness**, one whose sum is below 0 or counts as 0.
- **Result** has no effect on a shape.
- With **Absolute** or **Rescaled** the result no longer counts as linear data. A flux calibration in the
  header stays only with **Keep brightness**, a sum that does not count as 0, and **As computed**.
- Colour, alpha and further channels: every channel is convolved on its own.
- Selection and mask: a selection mixes the result with the old sample by its weight.

## GPU

<!-- BEGIN GENERATED GPU convolution -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU convolution -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the GPU
device. Previews use the fast variant, also while the CPU is chosen if the computer has a discrete or
integrated graphics card. Apply, the command line, Python and the MCP server use the bit-equal path when a
device is chosen.

**Bit-equal path.** The transform on a device would not give the bits of the CPU. The device therefore
computes only what the CPU sums term by term, and the CPU does the rest, which the step says:

- Shape 2 with Aspect ratio 1 runs on the device up to radius 100, as Gaussian Blur does.
- Any other kernel runs there if it has at most 4096 weights other than 0 and the CPU would sum it directly
  for every channel.
- An image with a side of more than $2^{30}$ pixels is computed on the CPU.

`tests/exact_gpu_processes_test.cpp` compares the bits. Absolute and Rescaled are always applied on the CPU.

**Fast variant.** It sums in 32-bit floating point, also where the CPU would use the transform. Its error
grows with the number and size of the weights. The exact way above takes over in these cases:

- The bound derived for the kernel is above 1e-4, or it has more than 4096 weights other than 0.
- Result is Rescaled, because the division by the range could enlarge the error without limit.
- A channel has samples without a value, the kernel has no negative weight, and either the CPU would use the
  transform for it or a weight other than 0 is smaller than $2^{-64}$.

If the device cannot hold tiles as wide as the reach of the kernel, the step fails with a message. The
derivation of the bound stands in `engine/src/processes/convolution_fast.comp`.

## From the command line and Python

- `starbench-cli apply convolution input.xisf output.xisf --radius 3 --aspect-ratio 0.5 --rotation 30`; see
  [Command line](../cli.md).
- `starbench-cli apply convolution input.xisf output.xisf --kernel image --kernel-image star.xisf` takes the
  kernel from a file.
- `starbench.convolution(image, kernel="matrix", matrix="0 -1 0; -1 5 -1; 0 -1 0")`; see
  [Python](../python.md). The image is changed in place.
- `starbench.convolve_with_image(image, star)` takes the kernel from another image or an array. It has
  the parameters `kernel_centre`, `remove_background`, `keep_brightness` and `result`, and changes the
  image in place. `starbench.convolution` with `kernel="image"` ends with an error that names this function.

## Sources

- [S1] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008), sections 3.4
  (spatial filtering), 3.5 (smoothing filters) and 3.6 (sharpening filters: the Laplacian, the Sobel
  operators). Used for: the convolution and the templates of the matrix.
- [S2] S. Nadarajah, "A generalized normal distribution", Journal of Applied Statistics 32 (2005),
  685-694. Used for: the profile of the shape.
- [S3] NIST Digital Library of Mathematical Functions, <https://dlmf.nist.gov/>, sections 8.7 and 8.9. Used
  for: the incomplete gamma function.
- [S4] N. J. Higham, "Accuracy and Stability of Numerical Algorithms", 2nd ed., SIAM (2002), theorem 24.2.
  Used for: the error of the Fourier transform.

The sources of the treatment of missing samples and of the transform in tiles are on the method page linked
above.

## See also

- [Convolution and boundaries](../methods/convolution-and-boundaries.md), the mathematics of the convolution
- [Gaussian Blur](gaussian_blur.md), the round blur with one setting
- [Unsharp Mask](unsharp_mask.md) and [Wavelet Sharpening](wavelet_sharpening.md), to sharpen a picture
- [Layers and masks](../user/layers-and-masks.md), for adjustment layers
