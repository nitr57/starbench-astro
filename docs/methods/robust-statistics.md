<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Robust statistics

Used by: [Statistics](../procedures/statistics.md),
[Display Stretch](../procedures/display_stretch.md),
[Calibration](../procedures/calibration.md),
[Masters](../procedures/masters.md),
[Cosmetic Correction](../procedures/cosmetic_correction.md),
[Debayer](../procedures/debayer.md),
[Star Alignment](../procedures/star_alignment.md),
[Channel alignment](../procedures/channel_alignment.md),
[Local Normalisation](../procedures/local_normalisation.md),
[Integration](../procedures/integration.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Frame Review](../procedures/frame_review.md),
[Star Measurement and Aberration Inspector](../procedures/star_measurement.md),
[Plate Solve](../procedures/plate_solve.md),
[Field Illumination](../procedures/field_illumination.md),
[Auto Stretch](../processes/auto_stretch.md),
[Statistical Stretch](../processes/statistical_stretch.md),
[Balanced Stretch](../processes/balanced_stretch.md),
[Detail-Preserving Stretch](../processes/detail_preserving_stretch.md),
[Arcsinh Stretch](../processes/arcsinh_stretch.md),
[Masked Stretch](../processes/masked_stretch.md),
[Dynamic Range Compression](../processes/dynamic_range_compression.md),
[Dark Structure Enhancement](../processes/dark_structure_enhancement.md),
[Neutral Background](../processes/neutral_background.md),
[Add Narrowband](../processes/add_narrowband.md),
[Dual-Band Separation](../processes/dual_band_separation.md),
[Continuum Subtraction](../processes/continuum_subtraction.md),
[Gradient Removal](../processes/gradient_removal.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Line Pattern Removal](../processes/line_pattern_removal.md),
[Halo Removal](../processes/halo_removal.md),
[Star Selection](../processes/star_selection.md),
[Linear Fit](../processes/linear_fit.md),
[Match Fields](../processes/field_match.md),
[Join Fields](../processes/field_join.md),
[Pixel Math](../processes/pixel_math.md),
[LRGB Combination](../processes/lrgb_combination.md),
[Wavelet Noise Reduction](../processes/wavelet_noise_reduction.md),
[Multiscale Detail](../processes/multiscale_detail.md),
[Convolution](../processes/convolution.md),
[Resample](../processes/resample.md),
[Range Selection](../processes/brightness_selection.md),
[Annotation](../processes/annotate.md),
[Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
[Retouching](../procedures/retouching.md),
[Astronomy tools](../procedures/astronomy_tools.md),
[Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Broadband Star Colour](../processes/broadband_star_colour.md),
[Flux Calibration](../processes/flux_calibration.md),
[Noise estimation](noise-estimation.md),
[Robust line fit](robust-line-fit.md),
[Multiscale median](multiscale-median.md),
[Star detection](star-detection.md),
[Star profiles](star-profiles.md),
[Normalisation model](normalisation-model.md),
[Frame weights](frame-weights.md)

Robust statistics describe a set of values by a centre and a width that a few outliers, such as
stars or hot pixels in a sky background, hardly change. Nearly every measurement in Starbench starts
with them, and the code holds more than one form of the median and of the width; this page says
which form is used where.

## Symbols

| Symbol | Meaning |
|---|---|
| $x_i$ | the values, $i = 1 \ldots n$: samples of an image or numbers measured from it |
| $n$ | number of values that count |
| $x_{(k)}$ | the value of rank $k$: the $k$-th smallest, so $x_{(1)}$ is the smallest |
| $M$ | the median of the values, by the first of the conventions below |
| $\mathrm{med}_i$ | the median of what follows, over all $i$ |
| $\mathrm{MAD}$ | median absolute deviation, about $M$ |
| $A$ | average deviation from the median |
| $B$ | biweight midvariance |
| $u_i$ | distance of a value from the median in units of 9 MAD |
| $s$ | a width that estimates the standard deviation of normally distributed values |
| $w_i$ | weight of a value, at least 0 |
| $q$ | share of a quantile, from 0 to 1 |
| $t$ | tolerance of a clipping, in widths $s$ |
| $C$ | ceiling: samples above it are left out from the start |

## Which measure to take

- The **median** is the level of the sky in an image where most pixels show sky. Up to almost half
  of the values can be outliers before it is lost.
- The **MAD** is the width that goes with it, with the same resistance. It is coarse for noise of
  about one step of a quantised image, and 0 if more than half of the values are equal.
- The **average deviation** and the **biweight midvariance** use more of the values and so vary less
  from one set of noise to the next. The average deviation resists outliers least of the three. The
  biweight midvariance gives values more than 9 MAD away no weight.

The [noise estimate](noise-estimation.md) is another measure: it looks only at the finest structure
of the image, so nebulae and gradients hardly widen it. Statistics also leaves out the pixels of
stars and nebulae for it. The widths on this page measure
everything that makes the values differ.

## Median: the mean of the two middle values

The median is the middle value of the sorted values. For an even number of values it is the mean of
the two in the middle.

$$
M = \begin{cases}
x_{((n + 1)/2)} & n \text{ odd} \cr
\dfrac{x_{(n/2)} + x_{(n/2 + 1)}}{2} & n \text{ even}
\end{cases}
$$

Code: `engine/src/statistics.cpp`, functions `image_statistics` and `range_statistics`;
`engine/src/gpu/median.cpp`, function `device_median`;
`engine/src/frames/integration_pixel.cpp`, function `median_in_place`;
`engine/src/frames/integration.comp`, function `median_of`.
Starbench's choice: the mean favours neither of the two middle values.

This is the rule of Starbench. It holds wherever a page says "median" without more, except at the
places listed in the next section. It is exact:
the values are taken from the samples themselves, not from a histogram.

## Median: one of the two middle values

Some places take one of the two middle values instead of their mean. The result is then always one
of the values themselves. For an odd $n$ all three rules agree.

$$
M_{\mathrm{up}} = x_{(\lfloor n/2 \rfloor + 1)}, \qquad
M_{\mathrm{low}} = x_{(\lfloor (n + 1)/2 \rfloor)}
$$

Code: `engine/src/processes/dynamic_range_compression.cpp`, function `upper_median`;
`engine/src/gpu/median.cpp`, function `device_upper_median`;
`engine/src/stars/star_detection.cpp`, functions `robust_sigma` and `locus_of`.
Starbench's choice: among many values the two middle ones hardly differ, and one of them is found
with less work.

| Rule | Where | What for |
|---|---|---|
| upper | `robust_sigma` in `engine/src/stars/star_detection.cpp` | noise of the finest details, for each class of brightness |
| upper | `median_of` in `engine/src/processes/star_selection.cpp` | profile of a star over the rays |
| upper | `upper_median` in `engine/src/processes/dynamic_range_compression.cpp` | centre of the ratios of result to input in the correction of dark rims |
| upper | `prepare_mosaic` in `engine/src/frames/debayer.cpp` | value that fills a missing sample without a usable neighbour of its colour |
| upper | `sky_above_ceiling` and `sky_level` in `engine/src/processes/masked_stretch.cpp` | level of the sky where all or most of it lies above the ceiling of the process |
| upper | `middle_positive` in `engine/src/frames/drizzle.cpp` | the median weight of the report, over the weights above 0 |
| upper | `match_stars` in `engine/src/frames/star_matching.cpp`, `fit_plate` in `engine/src/astrometry/plate_fit.cpp` | scatter of the star pairs, see [Distances in the plane](#distances-in-the-plane) |
| upper | `significant` in `engine/src/frames/line_pattern.cpp` | centre of the differences in the test whether a pattern is significant |
| upper | `engine/src/mosaic/join.cpp`, `median_luminance` in `engine/src/processes/annotate.cpp`, `read_abell` in `engine/src/annotation/catalogue_sets.cpp` | noise of the joined overlap in the report, brightness of the image under the labels, redshift of a class of clusters |
| lower | `locus_of` in `engine/src/stars/star_detection.cpp` | ridge line that separates stars from other spots |

## Weighted median

A weighted median lets some values count for more. It is the smallest value at which the sum of the
weights, taken in rising order of the values, reaches half of the total.

$$
M_w = \min \left\lbrace x_j : \sum_{x_i \le x_j} w_i \ge \frac{1}{2} \sum_i w_i \right\rbrace
$$

Code: `engine/src/frames/calibration.cpp`, function `weighted_median`;
`engine/src/frames/integration_pixel.cpp`, function `linear_fit`;
`engine/src/processes/halo_removal.cpp`, functions `build_model` and `inner_amplitude`.
Starbench's choice: the value is always one of the given ones, also where the running sum meets one
half exactly.

With equal weights and an even $n$ it is the lower of the two middle values, not their mean.
Calibration takes it for the first slope of the
[dark scale](robust-line-fit.md#start-by-a-weighted-median-slope), linear fit clipping in
[Pixel rejection](pixel-rejection.md) for the best line through a point, and Halo Removal for the
amplitude of a halo.

## Quantiles

A quantile is the value below which a share $q$ of the values lies. Between two ranks it is
interpolated linearly. With $p = q(n - 1)$ and $k = \lfloor p \rfloor$:

$$
Q(q) = x_{(k + 1)} + (p - k)\left(x_{(k + 2)} - x_{(k + 1)}\right)
$$

Code: `engine/src/multiscale/noise_level.cpp`, function `quantile`;
`engine/src/spectra/star_colour.cpp`, function `percentile`;
`engine/src/processes/halo_removal.cpp`, function `sorted_quantile`.
Starbench's choice: with $q = 1/2$ it gives the median $M$, so both follow one rule.

For $q = 1$ it is the largest value, $x_{(n)}$.

Some places take the value of one rank instead, without interpolating, for example the black point
of Masked Stretch, the 10 % and 90 % values in Gradient Removal by Reference, and the 68.27 % value
described [below](#the-6827--value).

## Median absolute deviation

The MAD is the median of the distances of the values from their median. Multiplied by 1.4826 it
estimates the standard deviation of normally distributed values.

$$
\mathrm{MAD} = \mathrm{med}_i \lvert x_i - M \rvert, \qquad
s = 1.4826 \thinspace \mathrm{MAD}
$$

Code: `engine/src/statistics.cpp`, functions `image_statistics` and `range_statistics`;
`engine/include/starbench/statistics.h`, type `ChannelStatistics`.
Source: [S1]; [S6].

The factor is $1/q_{3/4}$ with $q_{3/4} = 0.67449$, the upper quartile of the normal distribution of
standard deviation 1: half of its values lie within $\pm q_{3/4}$. Statistics shows the MAD without
the factor; its normalised display multiplies it. In Pixel Math `mad(v)` is without and `noise(v)`
with the factor.

The code writes the factor as 1.4826 or, in the dark scale, Local Normalisation, the star photometry
and the fits of Spectrophotometric Colour Calibration, Flux Calibration, Broadband Star Colour and
Continuum Subtraction, as 1.482602218505602. They differ by 1.5 parts in a million, which matters to
no result.

One use of a MAD has another factor. The measure $N^*$ of the
[frame weights](frame-weights.md#the-two-weights) is 2.48308 times a MAD of distances below the
background.

### About zero

Residuals of a fit already scatter about 0. Their width is then taken from the median of their
absolute values, without subtracting their own median first:

$$
s_0 = 1.4826 \thinspace \mathrm{med}_i \lvert r_i \rvert
$$

Code: `engine/src/mosaic/least_squares.h`, function `robust_scale`;
`engine/src/spectra/star_colour.cpp`, function `fit_polynomial`;
`engine/src/stars/star_field.cpp`, function `robust_fit`;
`engine/src/spectra/colour_fit.cpp`, function `fit_line`.
Starbench's choice: an offset that the fit left over is an error of the fit and is to count.

Here $r_i$ are the residuals. The dark scale of Calibration takes the MAD about the median of its
residuals instead.

### From the darker half

Stars and nebulae are brighter than the sky. A width taken only from the values below the median
does not see them:

$$
s_{\mathrm{dark}} = 1.4826 \left(M - \mathrm{med}\lbrace x_i : x_i \le M \rbrace\right)
$$

Code: `engine/src/processes/sky_measure.cpp`, function `measure_sky`;
`engine/src/processes/arcsinh_stretch.cpp`, function `sky_black_point`.
Starbench's derivation: for normally distributed values the median of the lower half is the lower
quartile, $0.67449$ standard deviations below $M$.

Only samples above 0 count here, because an empty border is 0. Statistical Stretch,
Detail-Preserving Stretch and Arcsinh Stretch set their black point with it.

Gradient Removal, Gradient Removal by Reference and Field Illumination use the same idea for the
levels of their cells: the scatter is 1.4826 times the median distance of those cells that lie below
the median of their neighbourhood.

## Average deviation

The average deviation is the mean distance from the median. For normally distributed values the mean
distance is $\sqrt{2/\pi}$ standard deviations, so the factor is the inverse of that.

$$
A = \frac{1}{n} \sum_i \lvert x_i - M \rvert, \qquad
s = \sqrt{\pi/2} \thinspace A
$$

Code: `engine/src/statistics.cpp`, function `average_deviation`;
`engine/src/frames/integration_pixel.cpp`, function `scale_of`.
Source: [S7] for the factor, the inverse of the mean of $\lvert z \rvert$ for a normally distributed
$z$ of standard deviation 1.

Statistics shows $A$; its normalised display and Integration, as one of its scale estimators,
multiply by $\sqrt{\pi/2} = 1.2533$.

## Biweight midvariance

This width suits an image or a stack in which stars and satellite trails are to have no say, but the
many good values are to be used fully. The biweight midvariance is a variance in which a value
counts less the further it is from the median, and not at all beyond 9 MAD.

$$
u_i = \frac{x_i - M}{9 \thinspace \mathrm{MAD}}, \qquad
B = \frac{n \sum_{\lvert u_i \rvert < 1} (x_i - M)^2 (1 - u_i^2)^4}
{\left(\sum_{\lvert u_i \rvert < 1} (1 - u_i^2)(1 - 5u_i^2)\right)^2}
$$

Code: `engine/src/statistics.cpp`, function `biweight_midvariance`;
`engine/src/frames/integration_pixel.cpp`, function `scale_of`.
Source: [S2]; [S3], equation 9.

$n$ counts all values, also those beyond 9 MAD. The width is the root with a correction, because for
normally distributed values the root lies slightly above the standard deviation:

$$
s = \frac{\sqrt{B}}{1.009179}
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `scale_of`;
`engine/include/starbench/statistics.h`, type `ChannelStatistics`.
Starbench's derivation: 1.009179 is the value that $\sqrt{B}$ takes for very many normally
distributed values of standard deviation 1, found by numerical integration.

Integration takes this width as its scale unless another is chosen (`scale_estimator`). Statistics
shows $B$, and $\sqrt{B}/1.009179$ in its normalised display.

## Clipped median and noise

The level of a sky with stars in it is found by leaving out what lies far from the median and
measuring again. Each round takes the values within

$$
M - t s \le x_i \le \min(C, M + t s), \qquad s = 1.4826 \thinspace \mathrm{MAD}
$$

Code: `engine/src/statistics.cpp`, function `clipped_background`;
`engine/src/processes/neutral_background.cpp`, function `background_level`;
`engine/src/processes/add_narrowband.cpp`, function `background_level`.
Source: [S4] for the repeated clipping about the median; the MAD as the width [S1] in place of a
standard deviation is Starbench's choice: the stars still in the set hardly widen it.

with $M$ and $s$ of the round before; the first round takes all values up to $C$. It ends when the
number of values no longer changes, when the median moves by at most a thousandth of $s$, or after
ten rounds. The result is the median and the width of the last set measured.

The three functions follow this same rule. The pages of the processes say which $t$ and $C$ they
take. Without a ceiling, $C$ is the largest float.

Other places clip by a rule of their own:

| Where | Used for | Differences |
|---|---|---|
| `clipped_cell_measure` in `engine/src/processes/background_cells.cpp` | cells of the background in Gradient Removal, Field Illumination and the line pattern correction | a value once dropped stays out; no ceiling; the width is measured once more after the last dropping; no result if fewer than half of the pixels of the cell remain |
| `clipped_background` in `engine/src/spectra/star_photometry.cpp` | sky ring around a star, $t = 3$ | a value once dropped stays out; no ceiling; ends only when nothing is dropped or after ten rounds |
| `measure_cells` in `engine/src/mosaic/match.cpp` | cells of the overlap of two fields in Match Fields, $t = 3$ | no ceiling; always three rounds of dropping, each over all values of the cell; no result if fewer than a quarter of the pixels of the cell, or fewer than 16, remain |
| `clipped_noise` in `engine/src/frames/integration.cpp` | noise of one pixel of a frame in Integration | $t = 3$, a value once dropped stays out, and exactly two rounds of dropping; see [Pixel rejection](pixel-rejection.md) |

## Other factors

### Error of a median

A level measured from few pixels is itself uncertain. Wherever a process has to tell a real step
from chance, for example between two fields of a mosaic, it needs the size of this uncertainty. The
median of $n$ independent, normally distributed values of standard deviation $\sigma$ scatters more
than their mean. For large $n$ its standard error is

$$
\sigma_M = \sqrt{\frac{\pi}{2}} \thinspace \frac{\sigma}{\sqrt{n}} \approx 1.2533 \thinspace \frac{\sigma}{\sqrt{n}}
$$

Code: `engine/src/mosaic/match.cpp`, function `measure_cells`;
`engine/src/spectra/flux_scale.cpp`, function `aperture_correction`;
`engine/src/processes/star_selection.cpp`, type `StarSelection`, function `compute`.
Starbench's derivation: the variance of a median for large $n$ is $1/(4 n f^2)$, with
$f = 1/(\sigma\sqrt{2\pi})$ the density of the normal distribution at its centre.

It is the same number as the factor of the average deviation, for another reason.

### Distances in the plane

Star pairs miss each other in two directions. If the error along each axis is normally distributed
with standard deviation $\sigma$, the distances $d_i$ follow a Rayleigh distribution, whose median
is $\sigma \sqrt{2 \ln 2}$. So

$$
\sigma = \frac{\mathrm{med}_i \thinspace d_i}{\sqrt{2 \ln 2}} = \frac{\mathrm{med}_i \thinspace d_i}{1.17741}
$$

Code: `engine/src/frames/star_matching.cpp`, function `match_stars`;
`engine/src/astrometry/plate_fit.cpp`, function `fit_plate`;
`engine/src/frames/channel_alignment.cpp`, function `fit_channel`;
`engine/src/spectra/continuum_fit.cpp`, function `measure_continuum`.
Starbench's derivation: from $P(d \le r) = 1 - \exp(-r^2/(2\sigma^2)) = 1/2$.

Star Alignment and Plate Solve take the upper middle value for the median here, Channel alignment and
Continuum Subtraction the mean of the two.

### The 68.27 % value

Normally distributed values lie within one standard deviation of the centre in 68.27 % of cases. The
rejection of stars in the normalisation model uses this directly: the width is the distance from the
median of rank $\lceil 0.6827 n \rceil$.

$$
s_{68} = \lvert x - M \rvert_{(\lceil 0.6827 n \rceil)}
$$

Code: `engine/src/frames/normalisation_model.cpp`, function `robust_chauvenet_mean`.
Source: [S5] for the 68.27 % value. The rank is Starbench's choice: the paper takes $0.683 n + 0.317$ and
a correction factor for few values. The code gives no reason.

The rejection itself is described in [Normalisation model](normalisation-model.md).

### Differences

Where a width comes from differences, the factor also undoes what the difference did to the noise:
the difference of two samples has $\sqrt{2}$ times the noise of one. Halo Removal divides by this
factor for the steps along a profile, and by $\sqrt{8/9}$ for a pixel less the mean of its
$3 \times 3$ neighbourhood (`fit_power_law` and `fine_noise_factor` in
`engine/src/processes/halo_removal.cpp`).

## Where the MAD is 0

A MAD of 0 means that more than half of the values are equal, not that there is no noise. Two places
then take another width:

- The search for defective pixels takes the standard deviation (`robust_spread` in
  `engine/src/frames/defects.cpp`).
- The line pattern correction takes 1.2533 times the average deviation (`spread_of` in
  `engine/src/frames/line_pattern.cpp`).

Robust sigma clipping with winsorising has its own rule, see [Pixel rejection](pixel-rejection.md).

## Edge cases

- **NaN and infinity.** Statistics and the functions that measure an image leave them out.
  Statistics counts them.
- **Range and mask in Statistics.** Only samples strictly between the limits count. A mask chooses
  pixels: those with a weight above 0, or below 1 with the mask inverted. It does not weight them.
- **No values.** Statistics and `range_statistics` give NaN. `clipped_background` gives no result.
  Some smaller functions give 0 because the caller treats 0 as "not measured", among them those of
  Channel alignment and of the test for data numbers.
- **All values equal.** MAD, average deviation and biweight midvariance are 0.
- **MAD of 0 with values that differ.** The biweight midvariance is 0 too, because $u_i$ has no
  unit.

## Accuracy

The median and the MAD of an image are exact order statistics, and all measures of Statistics are
the same with any number of threads. `tests/statistics_test.cpp` and
`tests/statistics_options_test.cpp` compare them with a plain computation that sorts the samples.

Statistics computes the deviations in double precision. The search for defective pixels rounds them
to float before it takes their median; `tests/defect_statistics_test.cpp` compares its widths with a
plain implementation, bit for bit on the CPU.

| Kernel | Used by | Agreement with the CPU |
|---|---|---|
| `engine/src/gpu/median.comp` | Dynamic Range Compression, for the levels of the image and the centre of the ratios above | bit-equal; `tests/dynamic_range_compression_gpu_test.cpp` compares both the mean rule and the upper rule |
| `engine/src/frames/integration.comp` | Integration, for the median, the MAD and the weighted median of a pixel's samples | bit-equal, tested in `tests/integration_gpu_test.cpp` |

The other medians on this page are computed on the CPU only. How kernels reach equal bits is
described in [GPU exactness](gpu-exactness.md).

## Sources

- [S1] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283, section 1. Used for: the MAD and its
  factor.
- [S2] F. Mosteller and J. W. Tukey, "Data Analysis and Regression", Addison-Wesley, 1977. Used for:
  the biweight midvariance.
- [S3] T. C. Beers, K. Flynn and K. Gebhardt, "Measures of location and scale for velocities in
  clusters of galaxies - A robust approach", Astronomical Journal 100 (1990), 32, equation 9.
  Used for: the form of the biweight midvariance.
- [S4] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", Astronomy and
  Astrophysics Supplement Series 117 (1996), 393-404, the section on background estimation. Used
  for: the clipped median.
- [S5] M. P. Maples, D. E. Reichart et al., "Robust Chauvenet Outlier Rejection", Astrophysical
  Journal Supplement Series 238 (2018), 2. Used for: the 68.27 % value.
- [S6] F. R. Hampel, "The Influence Curve and its Role in Robust Estimation", Journal of the
  American Statistical Association 69 (1974), 383-393. Used for: the MAD.
- [S7] R. C. Geary, "The Ratio of the Mean Deviation to the Standard Deviation as a Test of
  Normality", Biometrika 27 (1935), 310-332. Used for: the factor of the average deviation.
