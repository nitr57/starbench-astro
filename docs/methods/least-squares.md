<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Least squares

Used by: [Star Alignment](../procedures/star_alignment.md),
[Channel alignment](../procedures/channel_alignment.md),
[Plate Solve](../procedures/plate_solve.md),
[Star Measurement and Aberration Inspector](../procedures/star_measurement.md),
[Field Illumination](../procedures/field_illumination.md),
[Calibration](../procedures/calibration.md),
[Local Normalisation](../procedures/local_normalisation.md),
[Integration](../procedures/integration.md),
[Match Fields](../processes/field_match.md),
[Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
[Linear Fit](../processes/linear_fit.md),
[Dual-Band Separation](../processes/dual_band_separation.md),
[Continuum Subtraction](../processes/continuum_subtraction.md),
[Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Flux Calibration](../processes/flux_calibration.md),
[Broadband Star Colour](../processes/broadband_star_colour.md),
[Halo Removal](../processes/halo_removal.md),
[Gradient Removal](../processes/gradient_removal.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Robust line fit](robust-line-fit.md),
[Noise estimation](noise-estimation.md),
[Star profiles](star-profiles.md),
[Star matching](star-matching.md),
[Channel alignment](channel-alignment.md),
[Mosaic placement](mosaic-placement.md),
[Normalisation model](normalisation-model.md),
[Background surfaces](background-surfaces.md)

Least squares finds the numbers of a model, such as the shift between two frames or the shape of a
star, for which the model comes closest to the measurements. The sum of the squared distances is
made smallest; the fits of Starbench share the equations for this, the errors that follow from them
and the ways to keep outliers out.

## Symbols

| Symbol | Meaning |
|---|---|
| $y_i$ | the measurements, $i = 1 \ldots n$ |
| $n$ | number of measurements |
| $p_k$ | the unknown numbers of the model, $k = 1 \ldots K$ |
| $K$ | number of unknowns |
| $c_{ik}$ | how much $y_i$ changes with $p_k$ |
| $w_i$ | weight of a measurement, $1/\sigma_i^2$ where its standard deviation $\sigma_i$ is known |
| $r_i$ | residual: the measurement less the model |
| $N$, $h$ | matrix and right-hand side of the normal equations |
| $a$, $b$ | intercept and slope of a straight line over $x_i$ |
| $\bar{x}$, $\bar{y}$ | weighted means of the $x_i$ and the $y_i$ |
| $S_{xx}$, $S_{xy}$, $S_{yy}$ | weighted sums of products of the distances from the means |
| $\tau_k$ | standard deviation of a prior on $p_k$ |
| $z_i$ | residual in units of its expected size |
| $v(z)$ | factor on a weight that keeps outliers out |
| $g$, $q_k$ | shape of a model and the factors of its parts |
| $m_i$ | value of a model that is not a sum, for the measurement $i$ |
| $\delta$ | step from the present unknowns to better ones |
| $\lambda$ | damping of a step |

## Normal equations

The model is a sum: each unknown times a known coefficient. For a straight line the coefficients are
1 and $x_i$. The sum to be made smallest is

$$
\min_p \sum_{i=1}^{n} w_i r_i^2, \qquad
r_i = y_i - \sum_{k=1}^{K} c_{ik} p_k
$$

Code: `engine/src/mosaic/least_squares.h`, type `Normal`, function `add`.
Source: [S1].

At the smallest sum its derivative by each unknown is 0. That gives as many linear equations as
there are unknowns:

$$
N p = h, \qquad
N_{kl} = \sum_i w_i c_{ik} c_{il}, \qquad
h_k = \sum_i w_i c_{ik} y_i
$$

Code: `engine/src/mosaic/least_squares.h`, type `Normal`, functions `add` and `solve`;
`engine/src/stars/linear_solve.h`, function `solve_linear`;
`engine/src/frames/star_matching.cpp`, functions `fit_similarity` and `fit_affine`;
`engine/src/frames/channel_alignment.cpp`, function `fit_pairs`;
`engine/src/astrometry/plate_fit.cpp`, function `fit_polynomials`;
`engine/src/channels/dual_band.cpp`, function `normal_equations`.
Source: [S1]; [S2], section 3.4, for solving the equations.

The equations have no single solution if the measurements do not determine every unknown, for
example two stars at the same place for a rotation. The fit then reports that it failed.

What the main users put in:

| Fit | Unknowns | Weights |
|---|---|---|
| Star Alignment, similarity and affine (`fit_similarity`, `fit_affine`) | 4 or 6 numbers of the transformation | $1/\sigma_i^2$ of the offset of a star pair |
| Channel alignment (`fit_pairs`) | shift, and with enough pairs the scale | the same |
| Plate Solve (`fit_polynomials`) | coefficients of a polynomial, for each of the two axes | 1 |
| Dual-Band Separation (`normal_equations`) | light of the two lines in one pixel | from the noise of each channel |
| Match Fields (`solve_gains`, `solve_backgrounds` in `engine/src/mosaic/match.cpp`) | logarithm of the gain, background terms of every field | $1/\sigma_i^2$ times $v(z_i)$ |
| Reproject to Sky Grid, placement of the fields (`refine_placement` in `engine/src/mosaic/placement.cpp`) | correction terms of every field | $v(z_i)$ |

The surfaces of Gradient Removal have many more unknowns and are described in
[Background surfaces](background-surfaces.md).

## Errors of the result

If the $\sigma_i$ are right, the variances of the unknowns stand on the diagonal of the inverse of
$N$. Often the measurements scatter more than their $\sigma_i$ say. The errors are then widened by
the scatter found. With the reduced chi-square

$$
\chi_r^2 = \frac{\sum_i w_i r_i^2}{n - K}, \qquad
\sigma(p_k) = \sqrt{\chi_r^2 \thinspace (N^{-1})_{kk}}
$$

Code: `engine/src/frames/channel_alignment.cpp`, function `fit_pairs`.
Starbench's derivation: the covariance of the solution is $N^{-1}$ if $w_i = 1/\sigma_i^2$; a common
factor on all $\sigma_i^2$ is estimated by $\chi_r^2$.

In Channel alignment each star pair gives two measurements, one for each axis. The other fits differ
in the factor that stands for $\chi_r^2$:

- For the gains of Match Fields it is the mean of $r_i^2/\sigma_i^2$ over the star pairs, weighted
  by the $v(z_i)$ of the [reweighting](#reweighting), and at least 1.
- For the placement of the fields and for the surfaces of the star size in Star Measurement it is
  the square of 1.4826 times the median of the absolute residuals.
- A [line with an error for each point](robust-line-fit.md#errors-of-the-line) needs none, because
  the scatter is already in its $\sigma_i$.

## Straight line

For a line $y = a + bx$ the equations can be solved by hand. With the distances from the weighted
means,

$$
S_{xx} = \sum_i w_i (x_i - \bar{x})^2, \qquad
S_{xy} = \sum_i w_i (x_i - \bar{x})(y_i - \bar{y})
$$

Code: `engine/src/processes/linear_fit.cpp`, function `least_squares`;
`engine/src/multiscale/noise_level.cpp`, function `measure_noise_level`;
`engine/src/frames/calibration.cpp`, function `line_fit`.
Source: [S1].

the line is

$$
b = \frac{S_{xy}}{S_{xx}}, \qquad
a = \bar{y} - b\bar{x}
$$

Code: `engine/src/processes/linear_fit.cpp`, function `least_squares`;
`engine/src/multiscale/noise_level.cpp`, function `measure_noise_level`;
`engine/src/frames/calibration.cpp`, function `line_fit`.
Starbench's derivation: the normal equations for two unknowns, solved.

[Linear Fit](../processes/linear_fit.md) and the dark scale use $w_i = 1$, the
[noise-level function](noise-estimation.md#noise-that-grows-with-the-brightness) the number of
samples behind each point. With $w_i = 1$ and $S_{yy} = \sum_i (y_i - \bar{y})^2$ the standard error
of the slope is

$$
\sigma_b = \sqrt{\frac{S_{yy} - b S_{xy}}{(n - 2) S_{xx}}}
$$

Code: `engine/src/processes/linear_fit.cpp`, function `least_squares`;
`engine/src/frames/calibration.cpp`, function `line_fit`.
Starbench's derivation: the errors above for $K = 2$; $S_{yy} - b S_{xy}$ is the sum of the squared
residuals.

`line_fit` adds the residuals up directly. For the dark scale it takes the larger of this error and a
second one, which grows where a few pixels decide the line; see
[Robust line fit](robust-line-fit.md#start-by-a-weighted-median-slope).

## Priors

Some unknowns are hardly determined by the measurements, such as the tilt of a field that overlaps
its neighbour only in a narrow strip. A prior holds them near 0 unless the measurements say
otherwise. It acts like one more measurement of $p_k$ with the value 0 and the standard deviation
$\tau_k$:

$$
N_{kk} \leftarrow N_{kk} + \frac{1}{\tau_k^2}
$$

Code: `engine/src/mosaic/match.cpp`, functions `solve_gains` and `solve_backgrounds`;
`engine/src/mosaic/placement.cpp`, function `refine_placement`.
Source: [S3] for a prior on the gains; [S9] for weak priors on what the overlaps leave open, in
Match Fields; the values are Starbench's choice: weak enough that a term the overlaps determine is
not changed noticeably.

For the natural logarithm of a gain $\tau_k$ is 0.3, so gains between about
0.74 and 1.35 are expected. For the background of a field it is a multiple of the noise of the
field, and for the place of a field 1000 pixels; the pages [Match
Fields](../processes/field_match.md) and [Mosaic placement](mosaic-placement.md) describe these
fits. Field Illumination has a prior on the centre of its falloff; see [Field
Illumination](../procedures/field_illumination.md).

## Reweighting

One wrong star pair can pull a least-squares fit far off, because its distance counts squared. The
fit is therefore repeated, and each time a measurement gets less weight the further it was from the
last solution. Two rules are used, one after the other. The first only limits the pull:

$$
v(z) = \begin{cases}
1 & \lvert z \rvert \le 2 \cr
2/\lvert z \rvert & \lvert z \rvert > 2
\end{cases}
$$

Code: `engine/src/mosaic/least_squares.h`, function `robust_weight`.
Source: [S4]; the constant 2 is Starbench's choice: residuals up to twice their expected size keep
their full weight.

The second leaves far outliers out completely:

$$
v(z) = \begin{cases}
\left(1 - (z/4.685)^2\right)^2 & \lvert z \rvert < 4.685 \cr
0 & \lvert z \rvert \ge 4.685
\end{cases}
$$

Code: `engine/src/mosaic/least_squares.h`, function `robust_weight`.
Source: [S5].

The second rule alone could settle on a wrong solution if the first fit was far off. The first rule
brings the solution close before.

A solution without $v$ is followed by two with the first rule and then by four with the second;
for the backgrounds of Match Fields by three. $z_i$ is the residual over its expected size:

- For the gains and backgrounds of Match Fields it is $r_i/\sigma_i$, divided by 1.4826 times the
  median of all $\lvert r_i/\sigma_i \rvert$ where that is above 1.
- For the placement of the fields it is the length of the residual of a star pair over 1.4826 times
  the median of the absolute residuals along both axes, with a least value; by default over
  $\sqrt{2}$ times that ([Mosaic placement](mosaic-placement.md#star-pairs)).

Fits with the second rule alone, from another start, are described in
[Robust line fit](robust-line-fit.md#the-same-weights-in-other-fits).

Other fits leave outliers out by a limit and fit the rest again. Star Alignment, Channel alignment
and Plate Solve take the limit from the
[scatter in the plane](robust-statistics.md#distances-in-the-plane), Field Illumination and the
planes of the [Normalisation model](normalisation-model.md) from 1.4826 times a median deviation.

## Models that are not a sum

The brightness of a star depends on its width in an exponent, so no set of linear equations gives
the width. The fit then goes step by step. Around the present numbers $p$ the model is replaced by
its tangent, with $c_{ik} = \partial m_i/\partial p_k$ the change of the model value $m_i$ with each
unknown. A step $\delta$ solves

$$
\left(N + \lambda \thinspace \mathrm{diag}(N)\right)\delta = h, \qquad
h_k = \sum_i w_i c_{ik} (y_i - m_i)
$$

Code: `engine/src/stars/star_measurement.cpp`, functions `fit_profile` and `fit_moffat`;
`engine/src/frames/star_matching.cpp`, function `fit_projective`;
`engine/src/illumination/illumination_fit.cpp`, function `levenberg_marquardt`;
`engine/src/processes/halo_removal.cpp`, function `fit_power_law`.
Source: [S6]; [S7]; [S8], section 3.2, for Field Illumination.

A large $\lambda$ makes the step short and safe, a small one makes it fast near the solution. It
starts at $10^{-3}$. A step that makes the sum of squares smaller is taken and $\lambda$ divided by
10, down to $10^{-12}$; otherwise $\lambda$ is multiplied by 10 and the step tried again. Halo
Removal divides by 3 and multiplies by 4, or by 10 if the equations have no solution. It also gives
each residual the weight $1/\sqrt{1 + z_i^2}$ and repeats the fit with new weights, so that single
bad values pull less. $z_i$ is the residual in units of its expected size, and for the reflection
disc of a halo in units of twice that size.

The result is the nearest minimum, not surely the lowest one. That is why these fits start from
values measured before, and Halo Removal fits the falloff of a halo from three different ones.

### Unknowns that enter as factors

A halo with a reflection disc has two kinds of unknowns: the shape, such as the radius of the disc,
and the brightness of each part. For a given shape $g$ the brightnesses $q$ follow from linear
equations. So only the shape is searched, and the brightnesses are solved for anew at every step:

$$
\min_g \thinspace \min_q \thinspace \sum_i w_i \left(y_i - \sum_k c_{ik}(g) \thinspace q_k\right)^2
$$

Code: `engine/src/processes/halo_removal.cpp`, functions `project` and `fit`.
Source: [S10]; [S11] for the derivatives.

## Weights that must not be negative

Continuum Subtraction mixes up to nine continuum images into one. A negative share would make no
sense, so the sum of squares is made smallest under the condition that every $p_k \ge 0$:

$$
\min_{p_k \ge 0} \sum_i w_i \left(y_i - \sum_k c_{ik} p_k\right)^2
$$

Code: `engine/src/spectra/continuum_fit.cpp`, function `non_negative`.
Source: [S1], chapter 23; [S9] for mixing several images with such weights.

The code solves the normal equations for every choice of images that may take part and keeps the
best solution without a negative share. The result is therefore exact.

## Edge cases

- **Not determined.** Every solver reports a singular matrix, and no solver returns numbers for it.
  The caller refuses, holds the unknown at 0 or keeps the last solution.
- **As many unknowns as measurements.** The model then passes through every measurement, and no
  error can be found from the scatter. The standard error of a slope needs three points.
- **A step to impossible numbers**, such as a negative width of a star, counts as a step that does
  not help. Halo Removal instead holds each unknown within its limits and judges the step there.

## Accuracy

All fits of this page run on the CPU in double precision. Unknowns of very different size are scaled
first where that matters: star positions relative to their centre, coordinates of a plate relative
to half the diagonal of the image.

How well a fit meets its measurements is a question of the measurements. The tests that check it are
named on the pages of the processes and procedures.

## Sources

- [S1] C. L. Lawson and R. J. Hanson, "Solving Least Squares Problems", Prentice-Hall, 1974. Used
  for: the normal equations (chapter 1) and weights that must not be negative (chapter 23).
- [S2] G. H. Golub and C. F. Van Loan, "Matrix Computations", 4th edition, Johns Hopkins University
  Press, 2013, section 3.4. Used for: solving the equations.
- [S3] M. Brown and D. G. Lowe, "Automatic panoramic image stitching using invariant features",
  International Journal of Computer Vision 74 (2007), 59-73. Used for: the prior on the gains.
- [S4] P. J. Huber, "Robust estimation of a location parameter", Annals of Mathematical Statistics
  35 (1964), 73-101. Used for: the first rule of the reweighting.
- [S5] A. E. Beaton and J. W. Tukey, "The fitting of power series, meaning polynomials, illustrated
  on band-spectroscopic data", Technometrics 16 (1974), 147-185. Used for: the second rule.
- [S6] K. Levenberg, "A method for the solution of certain non-linear problems in least squares",
  Quarterly of Applied Mathematics 2 (1944), 164-168. Used for: the damped steps.
- [S7] D. W. Marquardt, "An Algorithm for Least-Squares Estimation of Nonlinear Parameters",
  Journal of the Society for Industrial and Applied Mathematics 11 (1963), 431-441. Used for: the
  damping by the diagonal of the matrix.
- [S8] K. Madsen, H. B. Nielsen and O. Tingleff, "Methods for non-linear least squares problems",
  2nd edition, Informatics and Mathematical Modelling, Technical University of Denmark, 2004,
  section 3.2. Used for: the damped steps of Field Illumination.
- [S9] Seti Astro Suite Pro, Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro. Used for: weak priors for what the overlaps leave
  open (`mosaic_master.py`), and mixing continuum images with weights that are not negative. No code
  was taken.
- [S10] G. H. Golub and V. Pereyra, "The differentiation of pseudo-inverses and nonlinear least
  squares problems whose variables separate", SIAM Journal on Numerical Analysis 10 (1973), 413.
  Used for: the disc fit of Halo Removal.
- [S11] L. Kaufman, "A variable projection method for solving separable nonlinear least squares
  problems", BIT 15 (1975), 49. Used for: the derivatives in the same fit.
