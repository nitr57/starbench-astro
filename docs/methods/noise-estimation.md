<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Noise estimation

Used by: [Statistics](../procedures/statistics.md),
[Calibration](../procedures/calibration.md),
[Cosmetic Correction](../procedures/cosmetic_correction.md),
[Debayer](../procedures/debayer.md),
[Integration](../procedures/integration.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Local Normalisation](../procedures/local_normalisation.md),
[Wavelet Noise Reduction](../processes/wavelet_noise_reduction.md),
[Wavelet Sharpening](../processes/wavelet_sharpening.md),
[LRGB Combination](../processes/lrgb_combination.md),
[Multiscale Detail](../processes/multiscale_detail.md),
[Faint Stars](../processes/faint_stars.md),
[Unsharp Mask](../processes/unsharp_mask.md),
[Match Fields](../processes/field_match.md),
[Join Fields](../processes/field_join.md),
[Star detection](star-detection.md)

The noise of an image is the random part of its samples, given as a standard deviation in the units
of the samples. These methods measure it from the image itself, in spite of the stars, nebulae and
gradients in it, so that weights and thresholds mean the same in every image.

## Symbols

| Symbol | Meaning |
|---|---|
| $\sigma$ | standard deviation of the noise of one sample: what is looked for |
| $w_j$ | layer $j$ of the [starlet transform](starlet-transform.md) of the image, $j = 0$ the finest |
| $c_j$ | the image after $j$ smoothings of the same transform |
| $e_j$ | noise factor: the standard deviation that white noise of standard deviation 1 has in layer $j$ |
| $\sigma_0$ | first estimate, from the finest layer alone |
| $J$ | number of layers looked at: 4, 3 or 2 |
| $m_J$ | significance of a sample: the largest of its details in units of $e_j$ |
| $\mathrm{SD}$ | standard deviation about the mean, over the samples that meet the condition written below it |
| $f_J$ | the noise found when the samples are chosen with a given $\sigma$ |
| $N_J$ | correction for what the choice removes from the noise itself |
| $s_1$, $s_2$ | width of the differences of samples one and two pixels apart |
| $g_k$ | weights of a Gaussian blur, $k$ in pixels from its centre |
| $b$ | width of that blur (its standard deviation) in pixels |
| $\rho_l$ | correlation of the noise of two samples $l$ pixels apart in a row or column |
| $L$ | level: the brightness around a sample, $c_4$ |
| $L_{\mathrm{sky}}$ | median of $L$ over the usable samples |
| $\alpha$, $\beta$ | noise variance at level 0 and its growth with the level |
| $F$ | factor of a threshold where the image is brighter than the sky |

MAD is the median absolute deviation, see [Robust statistics](robust-statistics.md).

## Which method is used where

| Method | Used for |
|---|---|
| [From the multiresolution support](#from-the-multiresolution-support) | the noise shown by Statistics; the noise that Calibration, Cosmetic Correction and Debayer measure and write into the header; weights and report of Integration and Drizzle Integration; the noise of a frame in the normalisation model; the thresholds of Wavelet Noise Reduction, Wavelet Sharpening and the colour noise reduction of LRGB Combination; the overlaps of Match Fields and Join Fields |
| [From the finest layer alone](#from-the-finest-layer-alone) | start and last resort of the method above; [Star detection](star-detection.md) measures the same layer, but separately for darker and brighter surroundings |
| [From neighbouring samples](#from-neighbouring-samples) | Faint Stars and Multiscale Detail; the guard against colour noise of Wavelet Sharpening, Unsharp Mask and Multiscale Detail when they treat only the brightness |
| [Noise that grows with the brightness](#noise-that-grows-with-the-brightness) | Faint Stars and Multiscale Detail, on top of the row above |

The first method takes the noise to be independent from pixel to pixel. It fits images before any
interpolation. The third also measures how strongly neighbouring pixels are correlated, as they are
after registration or drizzle.

The sensor noise clipping of Integration takes yet another measure, the clipped MAD of a frame less
its smooth background, which is described in [Pixel rejection](pixel-rejection.md).

## From the finest layer alone

The finest starlet layer holds the differences from pixel to pixel: mostly noise, and the edges of
stars. The median absolute deviation passes over the few samples that belong to stars.

$$
\sigma_0 = \frac{1.4826 \thinspace \mathrm{MAD}(w_0)}{e_0}
$$

Code: `engine/src/multiscale/starlet.cpp`, function `estimate_noise`;
`engine/src/multiscale/noise_estimate.cpp`, function `first_layer_mad`.
Source: [S1]; [S2], section 2.3.3.

This reads too much where stars or nebulae fill much of the image, and too little where the noise is
smaller than a step of the quantisation. The next section repairs both, as long as the MAD is not 0.

## From the multiresolution support

The noise decides which samples hold a star or a nebula and are left out, and the samples that are
left decide the noise. The method looks for the value at which both agree. A sample is left out if
any of its layers shows structure there. The noise is then the plain standard deviation of the
finest layer over the samples that remain.

What counts as structure depends on the noise: a detail is significant if it is at least 3 times
the noise of its layer. For each sample the largest detail over $J$ layers decides:

$$
m_J = \max_{0 \le j < J} \frac{\lvert w_j \rvert}{e_j}
$$

Code: `engine/src/multiscale/noise_estimate.cpp`, functions `estimate_noise_support` and `gather`.
Source: [S3], section 3; [S4].

With a given $\sigma$ the samples with $m_J < 3\sigma$ remain, and the noise found from them is

$$
f_J(\sigma) = \frac{1}{N_J} \thinspace \mathrm{SD}_{m_J < 3\sigma}\left( \frac{w_0}{e_0} \right)
$$

Code: `engine/src/multiscale/noise_estimate.cpp`, functions `standard_deviation` and `crossing`.
Source: [S3], section 3, for the choice of the samples and the repetition; the measure in the finest
layer and $N_J$ are Starbench's choice: the source measures the image less its last smoothed plane
and divides by 0.974, a factor that belongs to that variant.

The estimate is the $\sigma$ that reproduces itself, $\sigma = f_J(\sigma)$. It is searched from
$\sigma_0$ and only below $16/3 \thinspace \sigma_0$.

### The correction for the cut

Dropping all samples beyond $3\sigma$ also drops the strongest noise, so the rest is a little
narrower than the noise. With $z_j$ the value of pure noise in layer $j$ in units of its standard
deviation, the variance of the rest is known:

$$
N_J^2 = \mathrm{E}\left( z_0^2 \mid \max_{0 \le j < J} \lvert z_j \rvert < 3 \right)
$$

Code: `engine/src/multiscale/noise_estimate.cpp`, function `standard_deviation`.
Starbench's derivation: the variance of a normally distributed $z_0$ under the condition that a
sample passes the cut, with the correlations between the layers that follow from the filter.

$\mathrm{E}$ is the mean over all noise that meets the condition after the bar. The values of $N_J$
are 0.9852885, 0.9852975 and 0.9852979 for $J = 2$, 3 and 4. They were computed numerically, with
the integral of [S8] for the layers beside the finest, and confirmed with $10^9$ simulated samples.

### The number of layers

More layers find wider structure, but in a field crowded with stars they leave too few samples. The
code tries $J = 4$, then 3, then 2, and takes the first for which a $\sigma$ exists and at least
5 % of the usable samples, and at least 64, remain. If none does, the result is $\sigma_0$ over all
usable samples.

In large images $\sigma_0$ comes from a regular lattice of samples, because it only places the start
of the search, and the search counts the samples in narrow bins of $m_J$. In images of any size
$w_0/e_0$ is rounded to steps of $\sigma_0/1024$ before it is summed. The [accuracy](#accuracy)
says what the bins cost.

### Images with a colour filter array

In a raw image of a colour camera, neighbouring pixels see different colours. Calibration, Cosmetic
Correction and Debayer therefore measure each of the four places of the $2 \times 2$ cell as an
image of its own, with the noise $\sigma_p$ of place $p$, and combine them:

$$
\sigma = \sqrt{\frac{1}{P} \sum_{p=1}^{P} \sigma_p^2}
$$

Code: `engine/src/frames/calibration.cpp`, function `frame_noise`;
`engine/src/frames/cosmetic_correction.cpp`, function `channel_noise`;
`engine/src/frames/debayer.cpp`, function `mosaic_noise`.
Starbench's derivation: the mean of the variances is the variance of the noise of a sample taken
from any of the places.

Calibration and Cosmetic Correction give one number for all four places ($P = 4$). Debayer gives one
per colour: red and blue have one place each, green has two. Drizzle Integration of raw frames does
not take this mean: it measures one place for each colour, the first of the two for green, in a band
of rows in the middle of the frame (`measure_mosaic_noise` in `engine/src/frames/drizzle.cpp`).

## From neighbouring samples

The difference of two neighbouring samples holds almost nothing of a nebula. Clipping removes the
stars. Two distances together also tell how strongly the noise is blurred, and from that follows the
noise in every starlet layer without measuring the layer itself, where faint nebulae would read as
noise.

### Differences

$s_1$ and $s_2$ are the [clipped widths](robust-statistics.md#clipped-median-and-noise), with a
tolerance of 3, of the differences of samples one and two pixels apart. Differences along rows and
along columns go into one set.

The noise is taken as white noise that was blurred by a Gaussian of width $b$:

$$
g_k = \frac{\exp\left(-k^2/(2b^2)\right)}{\sum_i \exp\left(-i^2/(2b^2)\right)}, \qquad
\rho_l(b) = \frac{\sum_k g_k g_{k + l}}{\sum_k g_k^2}
$$

Code: `engine/src/multiscale/neighbour_noise.cpp`, function `blurred_noise_correlation`.
Starbench's derivation: the correlation at distance $l$ of independent values after a blur with the
weights $g_k$.

$k$ runs up to $\lfloor 6b + 1/2 \rfloor$ on either side; $b = 0$ is no blur, with $\rho_l = 0$. In
this model a difference at distance $l$ has the variance

$$
s_l^2 = 2\sigma^2\left(1 - \rho_l(b)\right)
$$

Code: `engine/src/multiscale/neighbour_noise.cpp`, function `fitted_noise`.
Source: [S5] and [S6] for noise from differences; the two distances with the blur are Starbench's
choice: registration and stacking correlate the noise of neighbouring pixels, and one distance
cannot tell weaker noise from blurred noise.

$\sigma$ drops out of the ratio $s_1/s_2$. So $b$ is the width on the grid 0, 0.05 … 1.5 pixels
whose $\sqrt{(1 - \rho_1)/(1 - \rho_2)}$ lies nearest to the measured ratio. If $s_1$ or $s_2$ is 0,
$b$ is 0. With it,

$$
\sigma = \frac{s_1}{\sqrt{2\left(1 - \rho_1(b)\right)}}
$$

Code: `engine/src/multiscale/neighbour_noise.cpp`, function `fitted_noise`.
Starbench's derivation: the formula before, for $l = 1$, solved for $\sigma$.

The noise in layer $j$ is $\sigma \thinspace e_j(b)$. Here $e_j(b)$ is the noise factor of layer $j$
for noise that is already blurred, computed from the filters (`blurred_starlet_noise_factor` in the
same file); $e_j(0) = e_j$.

### Areas without noise

A black border after registration or a clipped area holds one exact value. Its differences are all 0
and would pull the noise down. Samples in a block of $5 \times 5$ usable samples of one value are
therefore left out, and with them the samples of the same value that are reached from such a block
in at most two steps to the left, right, up or down (`flat_samples` in
`engine/src/multiscale/neighbour_noise.cpp`).

Narrower strips and smaller areas are not recognised. Where such areas cover much of the image, the
noise reads 0.

### Brightness of a colour image

When a process treats only the brightness of a colour image, it needs the noise of the brightness
$I_1$ of [Opponent colour](opponent-colour.md) for its guard against colour noise. It is measured as
above, but from at most 32768 pairs per distance, spread over the image, which keeps it fast. If
missing samples and areas without noise leave fewer than a quarter of the pairs, the whole image is
measured instead (`brightness_noise` in `engine/src/multiscale/neighbour_noise.cpp`).

## Noise that grows with the brightness

In linear data a bright nebula has more noise than the sky, because the light itself arrives in
random portions. A threshold set for the sky is then too low on the nebula. The variance of the
noise is taken as a straight line over the level:

$$
\sigma^2(L) = \alpha + \beta L, \qquad \beta \ge 0
$$

Code: `engine/src/multiscale/noise_level.cpp`, function `measure_noise_level`.
Source: [S7] for the straight line and its measurement in areas of equal level of a smoothed image;
the finest starlet layer, the bins below and $c_4$ as the level are Starbench's choice: they come
from the transform that the calling processes use.

The line is fitted from the image:

1. The usable samples are sorted into 24 bins by their level. The edges are the
   [quantiles](robust-statistics.md#quantiles) from 0 to 0.995 in equal steps. The brightest half
   percent, the cores of stars, is in none. Areas without noise are left out, as above.
2. Each bin of at least 2000 samples gives a point: the median level of its samples, and as the
   variance the square of the clipped width of its $w_0$, with a tolerance of 3, over $e_0$.
3. A [straight line by least squares](least-squares.md#straight-line) goes through the points, each
   weighted by its number of samples. If its slope is negative, $\beta$ is 0 and $\alpha$ keeps the
   value of the fitted line.

A threshold set for the sky is then multiplied by

$$
F(L) = \sqrt{\frac{\max(\alpha + \beta L, \thinspace \alpha + \beta L_{\mathrm{sky}})}{\alpha + \beta L_{\mathrm{sky}}}}
$$

Code: `engine/src/multiscale/noise_level.cpp`, function `factor`.
Starbench's derivation: the noise at the level $L$ over the noise at the level of the sky, not below
1, so that no threshold falls below that of the sky.

In a stretched image the noise no longer grows with the level. The slope is then small or negative
and $F$ stays near 1.

## Edge cases

- **NaN, infinity and samples left out by a mask or a range.** They are not measured, and the
  smoothing of the starlet layers is normalised over the usable samples. Statistics treats a
  selected region as an image of its own, mirrored at its borders.
- **Nothing to measure.** Without a usable sample, or if more than half of the finest details are
  equal, the first method gives 0. So do the neighbouring samples without a single difference left.
- **Quantised noise.** For noise below about half a step, more than half of the differences of
  neighbours can be 0, and that method then gives 0.
- **Correlated noise.** Demosaicing, registration and resampling spread the noise of a pixel over
  its neighbours. The finest layer then holds less of it, and the first two methods read too low.
  For noise blurred by a Gaussian of width 1 pixel, as registration and stacking blur it, the noise
  of the finest layer over $e_0$ is about half of the noise of a sample, as
  `tests/multiscale_detail_test.cpp` notes.
- **No line for the noise over the level.** With fewer than two points, or if
  $\alpha + \beta L_{\mathrm{sky}}$ is not above 0, $F$ is 1 everywhere, as it is where $L$ is not
  finite.

## Accuracy

`tests/noise_estimate_test.cpp` checks the method of the multiresolution support against images
whose noise is known:

| Image | Allowed error | Finest layer alone |
|---|---|---|
| normally distributed noise, 4 million samples | 0.15 % | |
| normally distributed noise, 512 × 512 | 0.5 % | |
| photon noise at 20 electrons | 1 % | |
| uniformly distributed noise | 3 % | 25 % too high |
| noise of 0.5 of a quantisation step | 2 % | 23 % too low |
| noise of 0.3 of a quantisation step | 3 % | 50 % too low |
| 1 % hot pixels | 1 % | 22 % too high |
| dense star field | 6 % | 80 % too high |
| nebula with stars | 3 % | 30 % too high |

The allowed errors are about twice the errors measured. The same file checks that the search in bins
agrees with the search on every sample to 2 parts in 10 000, and that the result has the same bits
with any number of threads. In a measurement on images of a million samples, one of white noise and
one of a star field, the two searches differed by at most 3 parts in 100 000.

`tests/constant_area_noise_test.cpp` checks the noise from neighbouring samples beside areas without
noise, and records the cases that the rule does not reach.

All methods of this page run on the CPU. A process that computes on a GPU device measures its noise
on the CPU first.

## Sources

- [S1] D. L. Donoho and I. M. Johnstone, "Ideal spatial adaptation by wavelet shrinkage", Biometrika
  81 (1994), 425-455. Used for: the noise from the MAD of the finest layer.
- [S2] J.-L. Starck and F. Murtagh, "Handbook of Astronomical Data Analysis", Springer, 2002,
  section 2.3.3. Used for: the same as the start of the repetition.
- [S3] J.-L. Starck and F. Murtagh, "Automatic noise estimation from the multiresolution support",
  Publications of the Astronomical Society of the Pacific 110 (1998), 193-199, section 3. Used for:
  the noise from the samples without significant structure.
- [S4] J.-L. Starck, F. Murtagh and A. Bijaoui, "Multiresolution support applied to image filtering
  and restoration", Graphical Models and Image Processing 57 (1995), 420-431. Used for: the
  multiresolution support.
- [S5] J. Rice, "Bandwidth choice for nonparametric regression", Annals of Statistics 12 (1984),
  1215-1230. Used for: noise from differences of neighbours.
- [S6] P. Hall, J. W. Kay and D. M. Titterington, "Asymptotically optimal difference-based
  estimation of variance in nonparametric regression", Biometrika 77 (1990), 521-528. Used for: the
  same.
- [S7] A. Foi, M. Trimeche, V. Katkovnik and K. Egiazarian, "Practical Poissonian-Gaussian noise
  modeling and fitting for single-image raw-data", IEEE Transactions on Image Processing 17 (2008),
  1737-1754. Used for: the noise that grows with the level.
- [S8] A. Genz, the multivariate normal integral. Used for: the values of $N_J$.
