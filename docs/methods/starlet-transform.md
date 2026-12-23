<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Starlet transform

Used by: [Wavelet Noise Reduction](../processes/wavelet_noise_reduction.md),
[Wavelet Sharpening](../processes/wavelet_sharpening.md),
[Multiscale Detail](../processes/multiscale_detail.md),
[Dark Structure Enhancement](../processes/dark_structure_enhancement.md),
[Faint Stars](../processes/faint_stars.md),
[LRGB Combination](../processes/lrgb_combination.md),
[Detail-Preserving Stretch](../processes/detail_preserving_stretch.md),
[Dynamic Range Compression](../processes/dynamic_range_compression.md),
[Unsharp Mask](../processes/unsharp_mask.md),
[Star Selection](../processes/star_selection.md),
[Masters](../procedures/masters.md),
[Integration](../procedures/integration.md); also by every page that measures noise or finds stars
through [Noise estimation](noise-estimation.md) and [Star detection](star-detection.md)

The starlet transform splits an image into layers of details of different sizes, from single pixels
to large shapes, and a smooth remainder. A process can then treat fine noise, stars and large
nebulae differently, each in the layer where it is strongest.

## Symbols

| Symbol | Meaning |
|---|---|
| $x$, $y$ | column and row of a sample |
| $j$ | number of a layer, counted from 0 for the finest |
| $J$ | number of layers |
| $c_0$ | the plane that is split: one channel, or a brightness or colour plane made from three |
| $c_j$ | the plane after $j$ smoothings |
| $w_j$ | detail layer $j$; its samples are called coefficients |
| $h(k)$ | weights of the smoothing, for $k$ from $-2$ to 2 |
| $k$, $l$ | position in the smoothing, across and down |
| $r_J$ | reach: how far away a sample can lie and still take part in $c_J$, in pixels |
| $a_j(i)$ | what $j$ smoothings along one line make of a single sample of 1; $i$ is the distance from it |
| $e_j$ | noise factor: the noise of layer $j$ for noise of 1 in the plane |
| $p$, $q$ | first and last smoothed plane of a difference, $p < q$ |
| $e_{p,q}$ | noise factor of $c_p - c_q$ |
| $\sigma$ | noise of one sample of the plane, as a standard deviation |
| $\sigma_j$ | noise of layer $j$ |
| $b$ | width of the blur of correlated noise, as a standard deviation in pixels |
| $g_b(i)$ | weights of that blur along one line: a Gaussian of standard deviation $b$ whose weights add up to 1, see [Noise estimation](noise-estimation.md#differences) |
| $u_j(i)$ | the weights $a_j$ blurred with $g_b$ |
| $e_j(b)$ | noise factor for noise blurred by $b$ |

## Smoothing step by step

Each step smooths the plane before it with the same five weights along the rows and along the
columns. From step to step the samples taken lie twice as far apart, so the smoothing takes in
larger and larger surroundings without more work.

$$
c_{j+1}(x, y) = \sum_{k=-2}^{2} \sum_{l=-2}^{2} h(k) h(l) \thinspace c_j(x + 2^j k, y + 2^j l),
\qquad h = \frac{(1, 4, 6, 4, 1)}{16}
$$

Code: `engine/src/multiscale/starlet.cpp`, function `starlet_kernel`, function
`for_each_starlet_layer`; `engine/src/multiscale/plane_filters.cpp`, function `smooth_plane`.
Source: [S1], [S2] and [S3].

The weights are those of a cubic B-spline, a smooth bell-shaped curve. After $j$ steps the plane is
smoothed with such a bell of width $2^j$ pixels. Beyond the border the image continues as its mirror
image; samples without a value are left out. Both rules stand in
[Convolution and boundaries](convolution-and-boundaries.md).

The spacings $1, 2, 4, \dots, 2^{J-1}$ add up, and each step reaches two of its spacings:

$$
r_J = 2 (2^J - 1)
$$

Code: `engine/src/multiscale/starlet.cpp`, function `starlet_reach`.
Starbench's derivation: from the smoothing above, by adding the reach $2 \cdot 2^j$ of each step.

## The layers

A layer is what one smoothing takes away:

$$
w_j = c_j - c_{j+1}, \qquad c_0 = w_0 + w_1 + \dots + w_{J-1} + c_J
$$

Code: `engine/src/multiscale/starlet.cpp`, function `starlet_decompose`, function
`starlet_reconstruct`.
Source: [S1], [S2] and [S3].

The second formula follows from the first: in the sum of the layers every plane between $c_0$ and
$c_J$ appears once with plus and once with minus. Nothing is lost in the split, and every layer has
the size of the image. There are at most 10 layers.

| Layer $j$ | Spacing in pixels | Size of the structures in pixels | $e_j$ |
|---|---|---|---|
| 0 | 1 | 1 to 2 | 0.8908 |
| 1 | 2 | 2 to 4 | 0.2007 |
| 2 | 4 | 4 to 8 | 0.0855 |
| 3 | 8 | 8 to 16 | 0.0412 |
| 4 | 16 | 16 to 32 | 0.0204 |
| 5 | 32 | 32 to 64 | 0.0102 |
| 6 | 64 | 64 to 128 | 0.0051 |

A coefficient is above 0 where the image is brighter than its surroundings at that size and below 0
where it is darker. A star is bright in the finest layers. Because the smoothing spreads its light,
the pixels around it lie below the smoothed plane and get negative coefficients. Strengthening the
layer therefore draws a dark ring around the star. [Multiscale median](multiscale-median.md)
describes layers that avoid most of this.

Wavelet Noise Reduction, Wavelet Sharpening, Multiscale Detail and the colour noise reduction of
LRGB Combination do not build the image anew from changed layers. They add up what they change in
each layer and add the sum to the plane, or subtract it.

## The noise of a layer

The finest layer holds most of the noise, the coarser ones less and less. How much is known in
advance if the noise of each sample is independent of its neighbours: it follows from the weights
alone. A single sample of 1 becomes $a_j(x) a_j(y)$ after $j$ steps, with

$$
a_0(0) = 1, \quad a_0(i) = 0 \text{ for } i \ne 0, \qquad
a_{j+1}(i) = \sum_{k=-2}^{2} h(k) \thinspace a_j(i + 2^j k)
$$

Code: `engine/src/multiscale/starlet.cpp`, function `impulse_responses`.
Starbench's derivation: the smoothing above along one line, applied to a single sample of 1.

$$
e_j = \sqrt{\left(\sum_i a_j(i)^2\right)^2 - 2\left(\sum_i a_j(i) a_{j+1}(i)\right)^2
+ \left(\sum_i a_{j+1}(i)^2\right)^2}, \qquad \sigma_j = \sigma e_j
$$

Code: `engine/src/multiscale/starlet.cpp`, function `noise_of_difference`, function
`starlet_noise_factor`.
Starbench's derivation: layer $j$ makes $a_j(x) a_j(y) - a_{j+1}(x) a_{j+1}(y)$ of a single sample of
1; independent noise adds up as the root of the sum of the squares of these weights, and the square
of the difference splits into the three products.

The factors hold away from the borders of the image; near them the mirrored samples repeat the same
noise. [S2] tabulates the factors to three decimals. How $\sigma$ is measured from an image is
described in [Noise estimation](noise-estimation.md#from-the-multiresolution-support), and what the
processes do with $\sigma_j$ in [Detail layer thresholds](detail-layer-thresholds.md).

### The noise of several layers together

The difference $c_p - c_q$ of two smoothed planes is the sum of the layers $p$ to $q - 1$. These
layers share a part of the noise, so their factors cannot be added up as those of independent
values. The factor follows from the weights in the same way:

$$
e_{p,q} = \sqrt{\left(\sum_i a_p(i)^2\right)^2 - 2\left(\sum_i a_p(i) a_q(i)\right)^2
+ \left(\sum_i a_q(i)^2\right)^2}
$$

Code: `engine/src/multiscale/starlet.cpp`, functions `noise_of_difference` and
`starlet_band_noise_factor`.
Starbench's derivation: as for $e_j$, with $a_q$ in place of $a_{j+1}$; for $q = p + 1$ it is $e_p$.

For the layers 1 to 3 the factor is 0.2687, where the root of the sum of the squares of the three
factors is 0.2220. [Star Selection](../processes/star_selection.md) uses it for the end of a halo.

### Noise shared by neighbouring pixels

Registration and stacking blur the noise a little, so that neighbouring pixels share it. The finest
layer then holds less of the noise and the coarser ones more than the table says. Multiscale Detail
and Faint Stars therefore describe the noise as independent noise blurred by a Gaussian of width
$b$, and use a factor of its own for each layer:

$$
u_j(i) = \sum_n a_j(n) \thinspace g_b(i - n)
$$

Code: `engine/src/multiscale/neighbour_noise.cpp`, function `blurred_responses`.
Starbench's derivation: from $a_j$ above; a sample of 1 is first blurred and then smoothed.

$$
e_j(b) = \frac{1}{\sum_i g_b(i)^2} \sqrt{\left(\sum_i u_j(i)^2\right)^2
- 2\left(\sum_i u_j(i) u_{j+1}(i)\right)^2 + \left(\sum_i u_{j+1}(i)^2\right)^2}
$$

Code: `engine/src/multiscale/neighbour_noise.cpp`, function `blurred_starlet_noise_factor`.
Starbench's derivation: from $e_j$ above, with $u_j$ in place of $a_j$, divided by the noise that the
blur leaves in one sample, which is $\sum_i g_b(i)^2$ for noise of 1 before the blur.

For $b = 0$ this is $e_j$. The noise of one sample $\sigma$ and the width $b$ are measured together
from the image; see [Noise estimation](noise-estimation.md#from-neighbouring-samples).

## Other forms in the program

- **Only the smoothed planes.** Star detection, the large-scale structure of a superbias, the
  large-scale rejection of Integration and of master flats, and the local brightness behind the
  thresholds of Multiscale Detail and Faint Stars use planes $c_j$ and not every layer. Unsharp Mask
  takes the first smoothing, $c_1$, for its deringing and its star protection.
- **Detail-Preserving Stretch** computes the same smoothing with the same border rule piece by piece
  (`smooth_tile` in `engine/src/processes/detail_preserving_stretch.cpp`). Its parameter Scale
  separation (`scale_separation`) is $J$.
- **Dynamic Range Compression** has a smoothing of its own (`smooth` in
  `engine/src/processes/dynamic_range_compression.cpp`). It uses the same weights and spacings, but
  repeats the sample at the border and keeps the planes in double precision. Where the weights
  would span more pixels than the shorter side of the image has, it sets $c_{j+1}$ to 0. Its
  parameter `layers` is $J$.
- **Dark Structure Enhancement and Multiscale Detail** can keep bright stars out of the smoothing;
  this is the median-wavelet transform of [Multiscale median](multiscale-median.md).

## Edge cases

- Samples that are NaN or infinite take no part. The smoothed planes are weighted means of the other
  samples in reach, so a gap does not spread into its surroundings.
- Most processes leave such a sample as it is. LRGB Combination sets the whole pixel to NaN;
  Detail-Preserving Stretch keeps NaN and turns infinite samples into 1 or 0. In the large-scale
  structure of a superbias the sample is filled from its neighbours.
- An image may be smaller than the reach. It is then mirrored as often as needed. Dynamic Range
  Compression is the exception described above.
- In a level area every layer is 0, apart from rounding.
- A change whose result is too large for a 32-bit float becomes infinite.

## Accuracy

The sums are computed in double precision; the smoothed planes are stored as 32-bit floats. The
layers and $c_J$ add up to $c_0$ except for the rounding to floats.

| Kernel | Used by | Agreement with the CPU |
|---|---|---|
| `engine/src/processes/wavelet_fast.comp` | Wavelet Noise Reduction, fast variant | within 3e-4, except a few samples where a coefficient lies almost at its threshold |
| `engine/src/processes/wavelet_fast.comp` | Wavelet Sharpening, fast variant | within 1e-3, except, when it sharpens the brightness, a few samples whose sharpened brightness is almost 0 |
| `engine/src/processes/detail_preserving_stretch.comp` | Detail-Preserving Stretch | within 2e-5 for the whole process |
| `engine/src/processes/dynamic_range_compression.comp` | Dynamic Range Compression with wavelet smoothing | within 2e-7 for the whole process |

The two wavelet processes have only the fast variant; without it they run on the CPU.
[GPU exactness](gpu-exactness.md) explains the difference. Multiscale Detail, Faint Stars, Dark
Structure Enhancement and LRGB Combination compute their layers on the CPU only.

## Sources

- [S1] J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The Multiscale
  Approach", Cambridge University Press (1998), chapter 1. Used for: the smoothing and the layers.
- [S2] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
  (2006), chapter 2. Used for: the smoothing and the layers; the noise factors are compared with its
  table.
- [S3] M. Holschneider, R. Kronland-Martinet, J. Morlet and Ph. Tchamitchian, "A real-time algorithm
  for signal analysis with the help of the wavelet transform", in "Wavelets: Time-Frequency Methods
  and Phase Space", Springer (1989), 286-297. Used for: the smoothing with spacings that double.
