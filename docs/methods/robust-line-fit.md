<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Robust line fit

Used by: [Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Flux Calibration](../processes/flux_calibration.md),
[Continuum Subtraction](../processes/continuum_subtraction.md),
[Broadband Star Colour](../processes/broadband_star_colour.md),
[Linear Fit](../processes/linear_fit.md),
[Calibration](../procedures/calibration.md),
[Cosmetic Correction](../procedures/cosmetic_correction.md),
[Star Measurement and Aberration Inspector](../procedures/star_measurement.md),
[Halo Removal](../processes/halo_removal.md),
[Astronomy tools](../procedures/astronomy_tools.md)

A robust line fit finds the straight line that most of the points follow and lets the others hardly
pull it. The points are stars or pixels, and those that do not fit are variable or saturated stars,
wrong matches, hot pixels or objects that only one of two images shows.

## Symbols

| Symbol | Meaning |
|---|---|
| $x_i$, $y_i$ | the points, $i = 1 \ldots n$ |
| $n$ | number of points |
| $a$, $b$ | intercept and slope of the line $y = a + bx$ |
| $r_i$ | residual: $y_i - a - bx_i$ |
| $\sigma_i$ | standard deviation of $y_i$ from the measurement |
| $s$ | intrinsic scatter: what the points scatter beyond their $\sigma_i$ |
| $t_i$ | standard deviation of $y_i$ with the intrinsic scatter |
| $c$ | how many $t_i$ from the line a point no longer counts; the parameter Rejection (`rejection`) |
| $u_i$ | residual in units of $c \thinspace t_i$ |
| $w_i$ | weight of a point |
| $\mathrm{med}_i$ | [median](robust-statistics.md#median-the-mean-of-the-two-middle-values) over all $i$ |
| $S_0$, $S_1$, $S_2$ | sums over the points used, of $1/t_i^2$ times 1, $x_i$ and $x_i^2$ |
| $D$ | $S_0 S_2 - S_1^2$ |
| $f(b)$ | direction in which the slope has to change |

## Which line is used where

| Line | Used for | Why this one |
|---|---|---|
| [With an error for each point](#with-an-error-for-each-point) | the colours of Spectrophotometric Colour Calibration, the factors of Flux Calibration, the gains of the channels in Broadband Star Colour | up to a few thousand stars, each with a known error; gives the error of the line |
| [Of least absolute deviations](#of-least-absolute-deviations) | Linear Fit | all pixels of two images; needs no error and no limit for outliers |
| [Start by a weighted median slope](#start-by-a-weighted-median-slope) | the dark scale of Calibration | the pixels of the strongest dark current decide |
| [Median of all slopes](#median-of-all-slopes) | the level of a column in the search for defective columns | a handful of points |

[Pixel rejection](pixel-rejection.md) has a line of least absolute deviations of its own, through
the sorted samples of one pixel. Without outliers a [least-squares
line](least-squares.md#straight-line) is better: it varies least.

## With an error for each point

The fit has four steps: a start that outliers cannot move, the scatter that the measurement errors
do not explain, a repeated weighted fit, and the errors of the result.

The slope can be held at 1. This happens where the caller asks for it, and also where the points
span too little in $x$ to tell a slope: if $1.4826\ldots$ times the MAD of the $x_i$ is below 0.05.
The callers give natural logarithms of light or of ratios, so 0.05 is about 5 %.

### Start: the repeated median

For each point the slopes to all other points are taken and their median found. The slope of the
line is the median of these medians. Almost half of the points can be outliers before it is lost.

$$
b = \mathrm{med}_i \thinspace \mathrm{med}_{j \ne i} \frac{y_j - y_i}{x_j - x_i}, \qquad
a = \mathrm{med}_i (y_i - b x_i)
$$

Code: `engine/src/spectra/colour_fit.cpp`, function `repeated_median`;
`engine/src/spectra/star_colour.cpp`, function `fit_polynomial`.
Source: [S1].

Pairs with equal $x$ give no slope. `repeated_median` takes at most 1000 points for the slope,
spread evenly over the list, and all of them for the intercept. With the slope held at 1, $a$ is the
median of $y_i - x_i$.

### Intrinsic scatter

Stars differ from their catalogue values by more than the measurement errors. This additional
scatter $s$ is chosen so that the residuals, in units of the total error, are as wide as a normal
distribution. The measure is the median of their squares, which for a normal distribution is the
median of the chi-square distribution with one degree of freedom:

$$
\mathrm{med}_i \frac{r_i^2}{\sigma_i^2 + s^2} = 0.45494, \qquad
t_i = \sqrt{\sigma_i^2 + s^2}
$$

Code: `engine/src/spectra/colour_fit.cpp`, functions `intrinsic_scatter` and `fit_line`.
Starbench's derivation: 0.45494 is $0.67449^2$, the square of the upper quartile of the normal
distribution, because half of its values lie within the quartiles.

$s$ is 0 if the median is not above 0.45494 already without it. $t_i$ is held at $10^{-12}$ or more.

### Weights and repetition

A point counts less the further it is from the line, and not at all beyond $c \thinspace t_i$:

$$
u_i = \frac{r_i}{c \thinspace t_i}, \qquad
w_i = \begin{cases}
(1 - u_i^2)^2 & \lvert u_i \rvert < 1 \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/spectra/colour_fit.cpp`, function `fit_line`.
Source: [S2].

A [least-squares line](least-squares.md#straight-line) with the weights $w_i/t_i^2$ gives new
residuals. From these follow a new $s$ and new weights [S3]. This repeats until $b$ changes by at
most $10^{-12}$ and $a$ by at most $10^{-12}(1 + \lvert a \rvert)$, or 100 times. Points whose last
weight is 0 are the rejected ones.

$c$ is 4.685 by default. With it the fit is 95 % as efficient as least squares if the errors are
normally distributed [S3]. A smaller $c$ rejects more.

### Errors of the line

The errors say how far the factors of a calibration can be trusted: Spectrophotometric Colour
Calibration refuses to apply factors that are too uncertain. They follow from the points used, each
with its full weight $1/t_i^2$:

$$
\sigma_a^2 = \frac{S_2}{D}, \qquad
\sigma_b^2 = \frac{S_0}{D}, \qquad
\mathrm{cov}(a, b) = -\frac{S_1}{D}
$$

Code: `engine/src/spectra/colour_fit.cpp`, function `fit_line`.
Starbench's derivation: the inverse of the matrix of the [normal equations](least-squares.md) of a
line with known errors.

With the slope held at 1, $\sigma_a^2 = 1/S_0$. The error of the line at a place $x$ is

$$
\sigma_y(x) = \sqrt{\sigma_a^2 + 2x \thinspace \mathrm{cov}(a, b) + x^2 \sigma_b^2}
$$

Code: `engine/src/spectra/colour_fit.cpp`, function `fit_colour`.
Starbench's derivation: the variance of $a + bx$ for correlated $a$ and $b$.

The fit also reports how much the points used scatter about the line: 1.4826… times the median of
their $\lvert r_i \rvert$.

### What the callers put in

- Spectrophotometric Colour Calibration fits each colour, red over green and blue over green. $x$ is
  the logarithm of the expected ratio and $y$ that of the measured one. A gain of a channel is then
  an offset, and the slope is 1 if the curves describe the camera. With the measured fluxes $F_1$
  and $F_2$, their errors $\delta_1$ and $\delta_2$ and the uncertainty $\sigma_x$ of the expected
  value, which is 0 for a star with a spectrum:

$$
\sigma_i^2 = \left(\frac{\delta_1}{F_1}\right)^2 + \left(\frac{\delta_2}{F_2}\right)^2 + \sigma_x^2
$$

Code: `engine/src/spectra/colour_fit.cpp`, function `fit_colour`.
Starbench's derivation: the error of a logarithm is the relative error, and with a slope near 1 an
error of $x$ moves the residual as much as one of $y$.

- Flux Calibration fits each channel on its own, $x$ from the expected and $y$ from the measured
  light. It takes the factor from a line of slope 1 and fits a second line with a free slope to
  check that the image is linear.
- Broadband Star Colour fits each colour over the catalogue stars of the image, saturated ones left
  out, with the slope held at 1. The intercept is the gain of the channel against green.

## Of least absolute deviations

This line makes the mean absolute deviation of the points smallest. A point far away pulls with its
distance, not with the square of it.

$$
\min_{a, b} \thinspace \frac{1}{n} \sum_i \lvert y_i - a - bx_i \rvert
$$

Code: `engine/src/processes/linear_fit.cpp`, function `fit_channel`.
Source: [S4].

For a given slope the best intercept is the median of what is left. The slope of the line is where
the sum below changes its sign:

$$
a(b) = \mathrm{med}_i (y_i - bx_i), \qquad
f(b) = \sum_i x_i \thinspace \mathrm{sgn}\left(y_i - a(b) - bx_i\right)
$$

Code: `engine/src/processes/linear_fit.cpp`, functions `median_residual` and `fit_channel`.
Source: [S5].

$\mathrm{sgn}$ is $1$, $0$ or $-1$ with the sign of its argument. The search starts from the
least-squares line and ends when the slope is known to a thousandth of the standard error that this
line has. The source stops at a hundredth.

## Start by a weighted median slope

The dark scale of Calibration is the factor by which the master dark is multiplied before it is
subtracted from a light frame. It is found as the slope of a line through pixels of strong dark
current. For each such pixel

- $x$ is its dark current less the median of its neighbours of weak dark current,
- $y$ is the same difference, with the same neighbours, in the light frame less the bias.

The sky, nebulae and vignetting are nearly equal in a pixel and its neighbours, so they drop out of
$y$. What is left grows with the dark current. A pixel counts as strong if its dark current lies
more than Strong dark current (`dark_optimisation_threshold`) times $1.4826\ldots$ MAD above the
median of the measured square (Optimisation square, `dark_optimisation_window`), and it needs at
least 3 neighbours of weak dark current. If more than half of the values are equal, as in a master
made by a median of whole numbers, the MAD is 0: every pixel above the median then counts as strong,
whatever the threshold, and the scale is less exact. In a raw image
with a known colour filter pattern the neighbours are those of the same colour. Pixels whose
neighbours in the light frame spread more than 3 times as widely as at the typical pixel are left
out, because a star lies there; if fewer than 16 remain, all are kept.

The start is a slope that outliers do not move. The slopes from the point of the two medians to each
pixel are weighted by the distance in $x$:

$$
b_i = \frac{y_i - \mathrm{med}_j \thinspace y_j}{x_i - \mathrm{med}_j \thinspace x_j}, \qquad
w_i = \lvert x_i - \mathrm{med}_j \thinspace x_j \rvert
$$

Code: `engine/src/frames/calibration.cpp`, functions `optimised_dark_scale`, `prepare_optimisation`,
`weighted_median` and `cap_weights`.
Source: [S9] for fitting the scale of the dark to each light frame; the differences from the
neighbours and this start are Starbench's choice: strong dark current decides, and a minority of
pixels with a star on them does not.

The first slope is the [weighted median](robust-statistics.md#weighted-median) of the $b_i$. No
weight may exceed 5 % of their sum; larger ones are lowered to that share. With fewer than 20 slopes
this is impossible: the weights are then equal, and Calibration does not use the scale. The
intercept is the median of $y_i - bx_i$.

The limit keeps a single pixel from deciding. `tests/dark_optimisation_test.cpp` has 19 pixels of dark
current 1 to 19 and one of 1000, on which a star adds another 1000; the true factor is 1. Without the
limit the result would be 2.01, with it the factor is within 0.001 of 1.

Then follow least-squares lines through the pixels within $3 \cdot 1.4826\ldots$ MAD of the last
line, until the same pixels stay, or 50 times. The slope of the last one is the dark scale; a
negative slope counts as 0.

With fewer than 16 pixels of strong dark current the scale is a plain least-squares slope over all
pixels of the measured square, without neighbours, start or rejection. $x$ is then the dark current
itself and $y$ the light frame less the bias, so stars and nebulae do count.

The error tells Calibration whether the light frame shows enough dark current to measure the scale
at all. If it does not, the dark is subtracted unchanged;
[Calibration](../procedures/calibration.md#the-factor-of-the-dark) gives the limits. The error is
the larger of two. With $d_i = x_i - \bar{x}$, the mean $\bar{x}$ and the sums taken
over the $n$ pixels kept:

$$
\sigma_b = \max\left( \sqrt{\frac{\sum_i r_i^2}{(n - 2)\sum_i d_i^2}}, \thinspace
\frac{1}{\sum_i d_i^2}\sqrt{\sum_i \left(\frac{d_i r_i}{1 - h_i}\right)^2} \right), \qquad
h_i = \frac{1}{n} + \frac{d_i^2}{\sum_j d_j^2}
$$

Code: `engine/src/frames/calibration.cpp`, function `line_fit`.
Source: [S6] for the second one; taking the larger is Starbench's choice: a slope that a few pixels
of strong dark current decide is not to look more certain than it is.

$h_i$ is the leverage of a pixel: how strongly the line follows it alone.

## Median of all slopes

For a handful of points the median of the slopes of all pairs gives the line directly:

$$
b = \mathrm{med}_{i < j} \frac{y_j - y_i}{x_j - x_i}, \qquad
a = \mathrm{med}_i (y_i - bx_i)
$$

Code: `engine/src/frames/defects.cpp`, function `column_baseline`.
Source: [S7]; [S8].

The search for defective columns uses it at the edge of the image and next to other defects, where a
median of the neighbouring columns would follow a gradient. $x$ is counted from the column in
question, so $a$ is the level expected there. Its variance, in units of the variance of one column,
is taken as that of a least-squares line, $1/n + \bar{x}^2/\sum_i (x_i - \bar{x})^2$.

## The same weights in other fits

The weights $w_i$ above, with the constant 4.685, serve fits of other shapes too. They differ in the
start and in the width that stands for $t_i$:

| Fit | Start | Width |
|---|---|---|
| relation between colour index and colour, up to degree 2, in Spectrophotometric Colour Calibration, Flux Calibration and Broadband Star Colour (`fit_polynomial` in `engine/src/spectra/star_colour.cpp`) | repeated median over all points; for a constant the median of $y_i$ | one for all points: 1.4826… times the median of $\lvert r_i \rvert$, at least $10^{-9}$; $c$ is the caller's |
| weights of the continuum images in Continuum Subtraction (`fit_weights` in `engine/src/spectra/continuum_fit.cpp`) | the one image with the most constant ratio to the narrowband image | $t_i$ with the intrinsic scatter as above; $c$ is the parameter Rejection |
| star size and star elongation over the field in Star Measurement (`robust_fit` in `engine/src/stars/star_field.cpp`) | least squares without weights | one for all stars, for size and for elongation: 1.4826 times the median of $\lvert r_i \rvert$ |
| background plane of Halo Removal (`fit_background` in `engine/src/processes/halo_removal.cpp`) | least squares without weights | one for all points: 1.4826 times the median absolute deviation |

The combined reweighting of the mosaic is described in [Least
squares](least-squares.md#reweighting).

## Edge cases

- **Too few points.** The line of least absolute deviations needs three pairs
  whose $x$ are not all equal; Linear Fit refuses otherwise. The other callers have their own least
  number of stars or pixels.
- **All points rejected, or, with a free slope, all $x$ equal among those that are left.** The line
  with errors reports that it could not be fitted, and the process refuses with its reason. If the
  $x$ hardly differ from the start, the slope is held at 1 instead.
- **Exact points.** If all residuals are 0, $s$ is 0 and the floor of $t_i$ keeps the weights
  finite.
- **One pixel decides the dark scale alone.** Then its error is not determined, and Calibration
  treats the scale as too uncertain.

## Accuracy

`tests/spectral_calibration_test.cpp` checks the line with errors through the factors of
Spectrophotometric Colour Calibration. Without noise the factors come back to 1 part in $10^9$. With
200 stars of 2 % noise and every eighth an outlier they come back to 0.5 %, with a free slope and
with the slope held at 1.

`tests/linear_fit_test.cpp` compares the line of least absolute deviations with the least-squares
line on an image in which 3 % of the pixels and a satellite trail differ. The error of the slope
must stay below 0.1 %; the least-squares line of the same pixels is off by more than 1 %.

The line fits of this page run on the CPU. The same two test files check that Spectrophotometric
Colour Calibration and Linear Fit give the same result with any number of threads.

## Sources

- [S1] A. F. Siegel, "Robust regression using repeated medians", Biometrika 69 (1982), 242-244. Used
  for: the start.
- [S2] A. E. Beaton and J. W. Tukey, "The fitting of power series, meaning polynomials, illustrated
  on band-spectroscopic data", Technometrics 16 (1974), 147-185. Used for: the weights.
- [S3] P. W. Holland and R. E. Welsch, "Robust regression using iteratively reweighted
  least-squares", Communications in Statistics - Theory and Methods 6 (1977), 813-827. Used for: the
  repetition and $c = 4.685$.
- [S4] P. Bloomfield and W. L. Steiger, "Least Absolute Deviations: Theory, Applications, and
  Algorithms", Birkhauser, 1983. Used for: the line of least absolute deviations.
- [S5] W. H. Press, S. A. Teukolsky, W. T. Vetterling and B. P. Flannery, "Numerical Recipes", 3rd
  edition, Cambridge University Press, 2007, section 15.7. Used for: finding that line. No code was
  taken.
- [S6] J. G. MacKinnon and H. White, "Some heteroskedasticity-consistent covariance matrix
  estimators with improved finite sample properties", Journal of Econometrics 29 (1985), 305. Used
  for: the error of the dark scale.
- [S7] H. Theil, "A rank-invariant method of linear and polynomial regression analysis",
  Indagationes Mathematicae 12 (1950), 85-91. Used for: the median of all slopes.
- [S8] P. K. Sen, "Estimates of the Regression Coefficient Based on Kendall's Tau", Journal of the
  American Statistical Association 63 (1968), 1379-1389. Used for: the same.
- [S9] Siril documentation, "Calibration",
  https://siril.readthedocs.io/en/latest/preprocessing/calibration.html. Used for: fitting the scale
  of the dark to the light frame.
