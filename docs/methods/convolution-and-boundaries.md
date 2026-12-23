<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Convolution and boundaries

Used by: [Gaussian Blur](../processes/gaussian_blur.md),
[Convolution](../processes/convolution.md),
[Unsharp Mask](../processes/unsharp_mask.md),
[Range Selection](../processes/brightness_selection.md),
[Curves](../processes/curves.md),
[Dynamic Range Compression](../processes/dynamic_range_compression.md),
[Selections and tools](../user/selections-and-tools.md) (feathering a selection, Smoothing of the
Magic Wand), [Continuum Subtraction](../processes/continuum_subtraction.md),
[Astronomy tools](../procedures/astronomy_tools.md) (PSF Matching and Astro Detective),
[Masters](../procedures/masters.md) and [Integration](../procedures/integration.md)
(large-scale rejection); also by every process that smooths with the
[starlet transform](starlet-transform.md)

A convolution replaces every pixel by a weighted sum of its surroundings; blurring, sharpening and
finding edges are all of this kind. This page also says what happens where the surroundings reach
beyond the border of the image or hold pixels without a value.

## Symbols

| Symbol | Meaning |
|---|---|
| $v(x, y)$ | sample of the image in column $x$ and row $y$ |
| $v'(x, y)$ | result |
| $n$ | number of samples in a row or column |
| $p$ | position in a row or column; below 0 or from $n$ on it lies outside the image |
| $P$ | period after which the continued line repeats |
| $\rho$ | $p$ brought into one period: the remainder of $p / P$, from 0 to $P - 1$ |
| $\mu(p)$ | position inside the image whose sample stands for position $p$ |
| $w_k$ | weight of the samples $k$ steps away, before and after the centre |
| $K$ | number of steps on each side |
| $d$ | distance between two steps, in pixels; 1 for a Gaussian |
| $\sigma$ | standard deviation of a Gaussian, in pixels |
| $w(i, j)$ | weight in column $i$ and row $j$ of a kernel, row 0 at the top |
| $(i_0, j_0)$ | centre of the kernel |
| $U$ | the weights that fall on samples with a value |
| $N$ | the weights that fall on samples without a value |
| $T$ | sum of all weights |

## Beyond the border

Near the border a kernel asks for samples that do not exist. The image is continued there as its own
mirror image, so that the border does not become darker and gets no edge of its own.

### Mirror rule

The mirror stands on the first and the last sample; these are not repeated. A row `a b c d`
continues as `… c b | a b c d | c b …`:

$$
P = 2(n - 1), \qquad \mu(p) = \begin{cases}
\rho & \rho \le n - 1 \cr
P - \rho & \rho > n - 1
\end{cases}
$$

Code: `engine/src/multiscale/plane_filters.cpp`, function `mirror_index`.
Source: [S1], which gives mirroring as one of the rules for borders.

All convolutions on this page follow this rule, and so do the starlet transform and the
median-wavelet smoothing. A line shorter than the kernel is mirrored again and again. A line of a
single sample continues with that sample.

### Mirror with the border sample repeated

Here the mirror stands behind the last sample. The row `a b c d` continues as
`… b a | a b c d | d c …`:

$$
P = 2n, \qquad \mu(p) = \begin{cases}
\rho & \rho \le n - 1 \cr
P - 1 - \rho & \rho > n - 1
\end{cases}
$$

Code: `engine/src/multiscale/median_transform.cpp`, function `reflected`;
`engine/src/processes/dynamic_range_compression.cpp`, function `reflected`.
Starbench's choice: with this rule every radius is defined on every image, down to a single sample.

The disc medians of [Multiscale median](multiscale-median.md) and the smoothing of
[Dynamic Range Compression](../processes/dynamic_range_compression.md) use it.

The largest and smallest values of [Morphology](morphology.md) need no continuation: their area is
cut off at the border.

## Smoothing along rows and columns

A symmetric smoothing, such as a Gaussian, can be done first along the rows and then along the
columns. Both passes use the same formula, here for the row with $y$ fixed:

$$
v'(x) = w_0 v(x) + \sum_{k=1}^{K} w_k \left(v(\mu(x - kd)) + v(\mu(x + kd))\right)
$$

Code: `engine/src/multiscale/plane_filters.cpp`, function `convolve_line`, function `smooth_plane`.
Source: [S2].

The weights are chosen so that $w_0 + 2 \sum_{k=1}^{K} w_k = 1$. A level area therefore keeps its
brightness. The starlet transform smooths with $K = 2$ and growing distances $d$; its weights stand
on [its own page](starlet-transform.md).

## Gaussian

The Gaussian falls off smoothly with the distance and has no preferred direction:

$$
K = \lceil 4 \sigma \rceil, \qquad
w_k = \frac{\exp(-k^2 / (2 \sigma^2))}{1 + 2 \sum_{l=1}^{K} \exp(-l^2 / (2 \sigma^2))}
$$

Code: `engine/src/multiscale/plane_filters.cpp`, function `gaussian_kernel`.
Source: [S2] for smoothing with a Gaussian; ending it at $4 \sigma$ is Starbench's choice: beyond lie
only 6.3e-5 of the weight along each axis, and dividing by the sum gives them to the samples within
reach.

$\sigma$ is the parameter itself, without conversion: Radius (`radius`) of Gaussian Blur and Unsharp
Mask, Blur (`blur`) of Range Selection, the blur of the range in Curves (`range_blur`), the radius
when a selection is feathered, and Smoothing of the Magic Wand. Convolution uses the same Gaussian
where its Shape (`shape`) is 2 and its Aspect ratio (`aspect_ratio`) is 1, with $\sigma$ its Radius.
A value of 0 leaves out the smoothing where the parameter allows it. Continuum Subtraction, PSF
Matching and Astro Detective compute $\sigma$ from the widths of the stars, see
[PSF matching](psf-matching.md#the-blur).

Up to $\sigma = 100$ the sums are formed term by term. Above that they are computed in another way,
partly by Fourier transform, whose time grows far more slowly with the radius. The method stays the
same.

## Convolution with any kernel

The process Convolution takes kernels of any form that reach up to 1024 pixels from their centre in
each direction (2049 x 2049 weights with the centre in the middle), also with weights below 0 and
with a centre away from the middle:

$$
v'(x, y) = \sum_{i, j} w(i, j) \thinspace v(\mu(x - (i - i_0)), \mu(y - (j - j_0)))
$$

Code: `engine/src/multiscale/convolution_2d.cpp`, function `convolve_direct`, function
`convolve_planes`.
Source: [S3].

Because of the minus signs a single bright pixel turns into the kernel exactly as it is written or
shown, not mirrored. The continuation $\mu$ is the mirror rule, for columns and for rows. With Keep
brightness the weights have been divided by their sum; how a kernel is made from the parameters is
described on the page of [Convolution](../processes/convolution.md).

Small kernels are summed term by term, large ones by Fourier transform in overlapping tiles [S4]
[S5] where that is faster.

## Samples without a value

A NaN or infinite sample must not spread over its surroundings. It is left out, and the result is
corrected for the missing weight. How, depends on the kernel.

**Weights of at least 0** (all smoothing): the result is the weighted mean of the samples that have
a value.

$$
v'(x, y) = \frac{1}{U} \sum_{\text{with value}} w \thinspace v, \qquad
U = \sum_{\text{with value}} w
$$

Code: `engine/src/multiscale/plane_filters.cpp`, function `smooth_plane`;
`engine/src/multiscale/convolution_2d.cpp`, function `convolve_direct`.
Source: [S6], with a certainty of 1 for samples with a value and 0 for the others.

Where every sample within reach has a value, $U$ is the same number everywhere (`full_weights` in
`engine/src/multiscale/plane_filters.cpp`). `smooth_plane` and the bit-equal kernel of the Gaussian add it
up only near samples without a value, and the result keeps its bits.

In Convolution without Keep brightness the mean is multiplied by $T$, so that the brightness is the
same as elsewhere in the image. Where $U$ is 0 the result is 0.

**Kernels with a weight below 0** (sharpening, finding edges): $U$ can be close to 0 there, and the
division would blow up. Instead a missing sample counts as much as the sample at the centre:

$$
v'(x, y) = \sum_{\text{with value}} w \thinspace v + v(x, y) N, \qquad
N = \sum_{\text{without value}} w
$$

Code: `engine/src/multiscale/convolution_2d.cpp`, function `convolve_direct`.
Starbench's choice: a level area stays level, and a kernel whose weights add up to 0 gives 0 there,
also beside a gap.

The samples without a value themselves keep what they hold in Gaussian Blur, Convolution and Unsharp
Mask. In a colour plane made from three channels a pixel counts as missing if one of its channels
has no value.

## Edge cases

- An image smaller than the kernel is mirrored as often as needed.
- Where only 0 lies within reach, the result is exactly 0.
- Results are not clipped. A kernel with weights below 0 can give values below 0 or above the
  brightest sample. With weights of at least 0 whose sum is 1, the result stays within the range of
  the samples.
- A result too large for a 32-bit float becomes infinite.

## Accuracy

The sums are computed in double precision; the pass along the rows stores its result as a 32-bit
float. For weights of at least 0 whose sum is 1, the error before the result is rounded to a float is
about $10^{-7}$ of the brightest sample *within reach* at most, so a bright star elsewhere does not
disturb a faint area. It is larger where most of the weight falls on samples without a value.

| Kernel | Used by | Agreement with the CPU |
|---|---|---|
| `engine/src/processes/gaussian_smoothing.comp` | Gaussian Blur, Convolution with a Gaussian, Unsharp Mask without its rules | bit-equal (every NaN counts as equal to every other NaN) |
| `engine/src/processes/unsharp_mask.comp` | Unsharp Mask with deringing, star protection or Brightness only | bit-equal |
| `engine/src/processes/convolution.comp` | Convolution with other kernels | bit-equal |
| `engine/src/processes/gaussian_smoothing_fast.comp` | Gaussian Blur, fast variant | within 2.5e-5 |
| `engine/src/processes/gaussian_smoothing_fast.comp` | Convolution with a Gaussian, Unsharp Mask without its rules, fast variant | within 1e-4 |
| `engine/src/processes/unsharp_mask_fast.comp` | Unsharp Mask with a rule, fast variant | within 1e-4, except, with Brightness only, a few samples whose sharpened brightness is almost 0 |
| `engine/src/processes/convolution_fast.comp` | Convolution with other kernels, fast variant | within 1e-4 |

The bounds of the fast variants hold for samples from 0 to 1.

The bit-equal kernels take a Gaussian with $\sigma$ up to 100, and other kernels with up to 4096
weights other than 0 where the CPU would sum directly as well. What lies beyond is computed on the
CPU, also when a GPU device is chosen. The blur of Range Selection, Curves and Continuum Subtraction
and the smoothing of the Magic Wand always run on the CPU. [GPU exactness](gpu-exactness.md)
explains the variants.

## Sources

- [S1] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
  (2006). Used for: the mirror rule.
- [S2] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008), section
  3.5. Used for: smoothing with a weighted mean and with a Gaussian.
- [S3] The same book, section 3.4.2. Used for: convolution with any kernel.
- [S4] A. V. Oppenheim and R. W. Schafer, "Discrete-Time Signal Processing", 3rd ed., Pearson
  (2010), section 8.7.3. Used for: the overlapping tiles.
- [S5] J. W. Cooley and J. W. Tukey, "An algorithm for the machine calculation of complex Fourier
  series", Mathematics of Computation 19 (1965), 297-301. Used for: the Fourier transform.
- [S6] H. Knutsson and C.-F. Westin, "Normalized and differential convolution: methods for
  interpolation and filtering of incomplete and uncertain data", Proceedings of the IEEE Conference
  on Computer Vision and Pattern Recognition (1993), 515-523. Used for: samples without a value.
- N. J. Higham, "Accuracy and Stability of Numerical Algorithms", 2nd ed., SIAM (2002), theorem
  24.2. Used for: the error bound of the Fourier transform.
