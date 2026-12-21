<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Robust line fit

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Spectral colour calibration

<!-- MOVED FROM docs/architecture.md 5977-6017 -->

**The fit.** For each star and colour (red over green, blue over green) the fit takes the natural
logarithms x = ln(expected ratio) and y = ln(measured ratio). If the curves describe the camera up
to a gain per channel, y = x + ln(gain ratio): a line of slope 1. Logarithms make the scatter of a
ratio symmetric and a gain an offset; a measured ratio's standard deviation is
sigma_y^2 = (s_1 / f_1)^2 + (s_2 / f_2)^2. The line y = a + b x is fitted with the slope free (or
fixed at 1 with `free_slope` off, and also when the stars span less than 0.05 in x, 1.4826 MAD),
each colour on its own:

1. the start: the repeated median line (A. F. Siegel, Biometrika 69, 1982), which stands up to
   almost half the stars being outliers, from at most 1000 stars spread over the list;
2. the intrinsic scatter s, for which the median of r^2 / (sigma^2 + s^2) over all stars equals
   0.45494, the median of the chi-square distribution with one degree of freedom (0 if the
   measurement errors explain the residuals r already): the scatter of the catalogue's colours and
   of everything else the measurement errors do not hold. Each star's standard deviation is
   t = sqrt(sigma^2 + s^2);
3. iteratively reweighted least squares with Tukey's biweight, w = (1 - u^2)^2 for
   u = r / (c t) inside (-1, 1) and 0 outside, c = 4.685 (A. E. Beaton and J. W. Tukey,
   Technometrics 16, 1974; P. W. Holland and R. E. Welsch, Communications in Statistics A6,
   1977), weights w / t^2, s estimated anew each round, until the line moves by less than 1e-12.
   Stars with w = 0 are rejected: saturated, blended or variable stars, wrong matches;
4. the standard errors of a and b from the stars used with weights 1 / t^2, and from them that
   of the line at the white point.

A redescending estimator rejects outliers completely and keeps the efficiency of least squares
for the rest; the repeated median start keeps it from settling on a wrong line. The white point
is the white reference's expected ratio x_w (or, with `median_star`, the median x of the stars
used); the measured ratio there is y_w = a + b x_w, and the factor of red relative to green is
exp(-y_w) (blue likewise). The factors are normalised so that green is 1, as a camera's white
balance is (with `FactorNormalisation::largest` the largest is 1 and no channel becomes
brighter); their relative errors are the standard errors of y_w.

`fit_colour` returns the factors, both lines (intercept, slope, their errors, the intrinsic
scatter, the robust scatter of the residuals 1.4826 median |r|, the range of x used, the counts),
per star x, y, residual, standard deviation, weight and whether it is used, the counts of stars
used in both colours, rejected and unusable, warnings (the white point outside the colours of the
stars, so the factor is extrapolated; a slope fixed for lack of colours) and a refusal with its
reason when the factors must not be applied: fewer usable or agreeing stars than `fewest_stars`
(10), more than half the usable stars rejected, a slope outside 1/2 to 2 (`largest_slope`: the
curves do not describe the camera, or the image is not linear), a factor uncertain by more than
5 % (`largest_factor_error`), or factors outside 0.01 to 100, the range of `colour_balance`. It
runs on one thread in a fixed order.

## Edge cases

## Accuracy

## Sources
