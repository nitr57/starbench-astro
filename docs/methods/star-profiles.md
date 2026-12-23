<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star profiles

Used by: [Star Measurement and Aberration Inspector](../procedures/star_measurement.md),
[Frame Review](../procedures/frame_review.md),
[Calibration](../procedures/calibration.md) and [Debayer](../procedures/debayer.md),
[Star Alignment](../procedures/star_alignment.md),
[Channel alignment](../procedures/channel_alignment.md),
[Local Normalisation](../procedures/local_normalisation.md),
[Integration](../procedures/integration.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Preprocessing](../procedures/preprocess.md),
[Plate Solve](../procedures/plate_solve.md),
[Cosmetic Correction](../procedures/cosmetic_correction.md),
[Astronomy tools](../procedures/astronomy_tools.md),
[Match Fields](../processes/field_match.md),
[Join Fields](../processes/field_join.md),
[Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
[Broadband Star Colour](../processes/broadband_star_colour.md),
[Halo Removal](../processes/halo_removal.md) (only the number of pixels of a flat top),
[Aperture photometry](aperture-photometry.md),
[Frame weights](frame-weights.md),
[PSF matching](psf-matching.md),
[Star matching](star-matching.md),
[Channel alignment](channel-alignment.md)

A star in an image is a small hill of light. Fitting a smooth hill of known form to its pixels gives
its position to a small fraction of a pixel, its width, its shape and its light. Focus, seeing,
tracking and the registration of frames are all judged by these numbers, so they are measured in one
place.

## Symbols

| Symbol | Meaning |
|---|---|
| $x$, $y$ | position in pixels: $x$ to the right, $y$ down, the centre of the top left pixel at $(0.5, 0.5)$ |
| $x_0$, $y_0$ | centre of the star (`x`, `y`) |
| $u$, $v$ | $x - x_0$ and $y - y_0$ |
| $f$ | the fitted profile |
| $B$ | background under the star (`background`) |
| $A$ | height of the star above the background (`amplitude`) |
| $a$, $b$, $c$ | width and direction of the profile |
| $\beta$ | exponent of the Moffat profile (`beta`): small for wide wings; parameter `moffat_beta` fixes it |
| $\sigma_1$, $\sigma_2$ | standard deviations of the Gaussian along the longest and the shortest axis |
| $s_{xx}$, $s_{xy}$, $s_{yy}$ | covariance of the Gaussian profile |
| $\lambda_1$, $\lambda_2$ | smaller and larger eigenvalue of the matrix of $a$, $b$, $c$ |
| $d$ | $\sqrt{a c - b^2}$ |
| $W_1$, $W_2$ | FWHM along the longest and the shortest axis (`fwhm_major`, `fwhm_minor`) |
| $W$ | FWHM (`fwhm`) |
| $H$ | half flux diameter (`hfd`) |
| $\Phi$ | light of the star (`flux`) |
| $\epsilon$ | eccentricity (`eccentricity`) |
| $q$ | elongation (`elongation`) |
| $\theta$ | direction of the longest axis (`angle`) |
| $\sigma_p$ | noise of one pixel (`noise`) |
| $S$ | signal to noise ratio (`signal_to_noise`) |
| $\rho$ | residual (`residual`) |
| $m_i$, $n$ | samples taken for a fit, and their number |
| $L$ | parameter `largest`: largest star in pixels, default 16 |
| $g$ | half-width of the window of a fit, in pixels |
| $W_s$ | FWHM estimated before the fit |
| $M$, $M_{\min}$ | number of pixels near the top, and the number from which a star counts as saturated |

## Which profile to take

**FWHM** is the full width at half maximum: the diameter at which the star has fallen to half its
height. **The half flux diameter** is the diameter of the circle that holds half its light. For an
elongated star both are those of the round profile that covers the same area.

- **Gaussian**: the default of the measurement. The registration of frames and the plate solver use
  it.
- **Moffat** has the stronger wings that the seeing and scattered light give real stars. Take it to
  judge the shape of stars. The Star Measurement window starts with it.
- **Moffat with a fixed exponent**: with a free exponent the fit of a faint star can run wide and
  take in its bright neighbours. The [PSF signal](frame-weights.md#psf-signal) therefore uses the
  fixed exponent 4.

The same star has another FWHM in each of them. Compare widths only if they were measured with the
same profile.

## The Gaussian profile

An ellipse needs three numbers for its two widths and its direction; here they are $a$, $b$ and $c$:

$$
f(x, y) = B + A \exp\left(-\frac{a u^2 + 2 b u v + c v^2}{2}\right)
$$

Code: `engine/src/stars/star_measurement.cpp`, functions `sum_of_squares` and `fit_profile`.
Source: [S1] for fitting an analytic profile to stars; the form with $a$, $b$, $c$ is Starbench's
choice: the code gives no reason.

The seven numbers $B$, $A$, $x_0$, $y_0$, $a$, $b$, $c$ are those for which the sum of the squares
$\sum_i (m_i - f(x_i, y_i))^2$ over the pixels of a window becomes smallest. All pixels count alike.
The steps to this minimum are those of
[models that are not a sum](least-squares.md#models-that-are-not-a-sum), 60 at most.

The covariance of the profile is the inverse of the matrix of $a$, $b$ and $c$. Its eigenvalues are
the squares of the standard deviations along the two axes:

$$
s_{xx} = \frac{c}{a c - b^2}, \qquad s_{yy} = \frac{a}{a c - b^2}, \qquad s_{xy} = \frac{-b}{a c - b^2}
$$

$$
\sigma_{1,2}^2 = \frac{s_{xx} + s_{yy}}{2} \pm \sqrt{\frac{(s_{xx} - s_{yy})^2}{4} + s_{xy}^2}
$$

Code: `engine/src/stars/star_measurement.cpp`, function `fit_star_candidate`.
Starbench's derivation: from the Gaussian profile above, by inverting the matrix with the rows
$(a, b)$ and $(b, c)$ and taking its eigenvalues.

From them follow the widths, the shape, the direction and the light:

$$
W_{1,2} = 2 \sqrt{2 \ln 2} \thinspace \sigma_{1,2} = 2.3548 \thinspace \sigma_{1,2}, \qquad
W = \sqrt{W_1 W_2}, \qquad H = W
$$

$$
q = \frac{\sigma_1}{\sigma_2}, \qquad
\epsilon = \sqrt{1 - \frac{\sigma_2^2}{\sigma_1^2}}, \qquad
\theta = \frac{1}{2} \thinspace \mathrm{atan2}(2 s_{xy}, s_{xx} - s_{yy}), \qquad
\Phi = 2 \pi A \sigma_1 \sigma_2
$$

Code: `engine/src/stars/star_measurement.cpp`, function `fit_star_candidate`.
Starbench's derivation: from the Gaussian profile above; the widths by setting the exponential to
one half, the light by integrating over the plane, $H$ because a round Gaussian holds half its light
within the radius of half its height. $W$ as the geometric mean is Starbench's choice: a round star
with this width covers the same area.

The angle $\theta$ is given in degrees from $-90$ to 90. It is 0 along the rows and grows clockwise
as the image is shown.

For a star 1.2 times as long as wide, $W_1$ is about 10 % larger than $W$. An eccentricity of 0.55
belongs to the same star.

## The Moffat profile

$$
f(x, y) = B + A \left(1 + a u^2 + 2 b u v + c v^2\right)^{-\beta}
$$

Code: `engine/src/stars/star_measurement.cpp`, functions `moffat_sum_of_squares` and `fit_moffat`.
Source: [S2]; the elliptical form is Starbench's choice, as for the Gaussian.

The fit starts from the result of the Gaussian one. With `moffat_beta` = 0 the exponent is fitted
for each star, starting at 3 and kept within 1.2 and 20. A value from 1.5 to 10 fixes it for all
stars. At 1 and below the light of the profile would be infinite; towards 20 it approaches a
Gaussian.

With the eigenvalues $\lambda_{1,2} = \frac{a + c}{2} \mp \sqrt{\frac{(a - c)^2}{4} + b^2}$ and
$d = \sqrt{a c - b^2} = \sqrt{\lambda_1 \lambda_2}$ the results are

$$
W_{1,2} = 2 \sqrt{\frac{2^{1/\beta} - 1}{\lambda_{1,2}}}, \qquad
W = 2 \sqrt{\frac{2^{1/\beta} - 1}{d}}, \qquad
H = 2 \sqrt{\frac{2^{1/(\beta - 1)} - 1}{d}}
$$

$$
q = \sqrt{\frac{\lambda_2}{\lambda_1}}, \qquad
\epsilon = \sqrt{1 - \frac{\lambda_1}{\lambda_2}}, \qquad
\Phi = \frac{\pi A}{(\beta - 1) d}
$$

Code: `engine/src/stars/star_measurement.cpp`, functions `moffat_width` and `fit_star_candidate`.
Starbench's derivation: from the Moffat profile above; the widths by setting the power to one half,
the light by integrating over the plane, $H$ by solving for the radius within which the round
profile with the same $d$ holds half of it.

$W$ is again the geometric mean of $W_1$ and $W_2$. The angle is that of the Gaussian formula with
the covariance made from the new $a$, $b$, $c$.

The half flux diameter of a Moffat profile is always larger than its FWHM, because part of the light
lies in the wings: by 55 % for $\beta = 2$, 26 % for 3, 17 % for 4 and 6 % for 10.

## Signal to noise ratio and residual

$$
S = \frac{A}{\sigma_p}, \qquad
\rho = \frac{1}{A} \sqrt{\frac{1}{n} \sum_{i=1}^{n} (m_i - f(x_i, y_i))^2}
$$

Code: `engine/src/stars/star_measurement.cpp`, function `fit_star_candidate`.
Starbench's choice: both are relative to the height, so that $1/S$ is the part of $\rho$ that noise
explains.

$S$ compares the peak with the noise of one pixel, not the light of the star with the noise of all
its pixels. $\sigma_p$ comes from the [star detection](star-detection.md#noise-by-brightness). A
residual well above $1/S$ means that the star does not have the form of the profile: a blend of
stars, an extended object, or a hot pixel beside the star.

## Where the fit starts

The [detection](star-detection.md) gives the peak of each star and its region. The fit starts from
the brightest pixel among the peak and its 8 neighbours. Pixels of other stars are left out of
everything below, so close pairs are fitted one by one.

1. A square around this brightest pixel takes the radius of the region plus 2 pixels, at least 3 and
   at most $L$ pixels.
2. The [median](robust-statistics.md#median-the-mean-of-the-two-middle-values) of its border is the
   first background, the height of the peak above it the first $A$.
3. The pixels above half that height give the first centre, as their mean position weighted with
   their heights, and the first width: with $k$ such pixels, $W_s = \max(1, 2 \sqrt{k/\pi})$, the
   diameter of a circle of the same area.

A start without a height above 0 is a failed fit.

Code: `engine/src/stars/star_measurement.cpp`, function `fit_star_candidate`.
Starbench's choice: the code gives no reason.

## The window and its limits

The window is a square around the brightest pixel. It must hold the star with some sky, but little
of its neighbours:

$$
g = \min\left(\max(\lceil \kappa W' \rceil + 1, 3), \lceil L \rceil\right)
$$

Code: `engine/src/stars/star_measurement.cpp`, function `fit_star_candidate`.
Starbench's choice: $\kappa = 1.5$ with $W' = W_s$ for the Gaussian, which holds the core and the
inner wings without much of the neighbours; $\kappa = 2.5$ with $W'$ the Gaussian $W$ for the Moffat
profile, so that the wings tell the exponent.

A fit counts only if

- the window holds at least 12 usable pixels,
- the centre along each axis ends no more than $2 + g/2$ pixels from the centre of the brightest
  pixel, and for the Gaussian inside the image,
- $\sigma_1 \le L$ and $\sigma_2 \ge 0.05$ pixels (for a Moffat profile $W_1$ and $W_2$ must lie
  within 2.3548 times these limits),
- the profile is no wider than the window:

$$
W_1 \le 2 g + 1
$$

Code: `engine/src/stars/star_measurement.cpp`, functions `wider_than_window` and
`fit_star_candidate`.
Starbench's choice: if the half maximum lies outside the window, its pixels cannot tell a high, wide
star on a low background from a small one on a high background.

Without this limit, in two made-up fields of `tests/star_measurement_test.cpp`, the fit of a faint star
beside the wings of a bright pair or on a sloping sky ran out to the widest profile allowed. Its
background lay 17 and 15 % below the sky, and it came first in the list as the brightest star of the
frame.

**A second try.** A broad star may be found only in part, so its first window is too small. If a
Gaussian fit fails because it is wider than its window, it is made once more. The new window follows
from the width found, $W' = W_1$; the start is a round profile of that width on the border of the
larger window, at the first centre. The centre must stay within the limit of the first window, which
keeps the fit from moving off to a neighbour. If the new window is no larger, or the second fit
fails as well, the star is left out.

A Moffat fit that is wider than its window is not repeated: its window already reaches 2.5 times the
Gaussian FWHM, or the largest size allowed, $L$. The star is then left out of the measurement.

## Saturated stars

A star brighter than the sensor can record has a flat top, which no profile fits. Its flanks are
still good, so the fit uses only them.

A star counts as saturated if its first estimate is at least 50 noise widths high and at least
$M_{\min}$ pixels of its region lie within 2 % of the first height from the top:

$$
M \ge M_{\min} = \max\left(5, \thinspace 3 \cdot \frac{\pi W_s^2}{4 \ln 2} \ln \frac{1}{0.98}\right)
= \max(5, 0.0687 \thinspace W_s^2)
$$

Code: `engine/src/stars/star_measurement.cpp`, functions `flat_top_pixels` and `fit_star_candidate`.
Starbench's derivation: from the Gaussian profile, by counting the pixels at which it stays above
98 % of its height, which is $0.0229 \thinspace W^2$. Three times that number is Starbench's choice,
so that a broad star that is not clipped is not taken for saturated; the least number of 5 holds for
narrow stars.

The number grows with the width from 8.5 pixels on. Pixels at 80 % of the first height or above are
then left out of the fits, and the star is marked `saturated`. The decision is made once, before the
first fit. The [photometry of stars](aperture-photometry.md) and
[Halo Removal](../processes/halo_removal.md) use the same number for their own tests.

## Hot pixels and cosmic ray hits

A single bright pixel is narrower than any star. After all fits a spot is left out and counted in
`rejected` if

$$
\sigma_2 < \max\left(0.4, \frac{1}{2} \thinspace \mathrm{median}_j \thinspace \frac{W_j}{2.3548}\right)
$$

Code: `engine/src/stars/star_measurement.cpp`, function `measure`; `engine/src/stars/star_fit.h`,
constant `narrowest_star_sigma`.
Starbench's choice: 0.4 pixels is narrower than a star of one pixel FWHM; the second limit catches
the short tracks of cosmic rays in images whose stars are wide.

The median runs over the unsaturated stars $j$ with $S \ge 10$ and a shortest axis of at least 0.4
pixels. $\sigma_2$ and $W_j$ are those of the Gaussian fits, also when a Moffat profile is asked
for, so the same test serves both. `rejected` also counts the spots whose fit failed.
[Aperture photometry](aperture-photometry.md) uses only the limit of 0.4 pixels.

## The list and its medians

The stars are sorted by their light, brightest first. Each star carries three marks:

- `saturated`, as above.
- `crowded`: another star is closer than twice the larger $W$ of the two.
- `edge`: the centre is closer than $1.5 W + 2$ pixels to the edge of the image.

The median FWHM, elongation and eccentricity of the image are taken over the unsaturated stars with
$S \ge 10$, or over all measured stars if fewer than 5 are left. `background` is the median
brightness of the whole image.

**A sample instead of all stars.** With `sample_stars` above 0 only part of the stars is fitted if
more are found. The sample is spread over a grid with 8 cells along the longer side of the image and
over all brightnesses. The brightest stars are fitted besides, until 40 usable ones are found, with
their neighbours; they are marked `extra` and take no part in the medians, unless no star of the
sample could be measured. Values below 16 count as
16.

Code: `engine/src/stars/star_measurement.cpp`, functions `mark_neighbours`, `spread_sample` and
`measure`.
Starbench's choice: the medians of a sample stand for those of all stars. In a simulation with
fields of 3000 to 9000 stars, a sample of 500 gave the median FWHM within 2 % of that of all stars.

## Edge cases

- NaN and infinite samples take no part in the detection or the fits.
- Without noise in the image, $S$ is infinite.
- An image without stars gives an empty list, and NaN for the median widths and shapes.
- A star near the edge of the image is fitted with the part of the window inside the image, and
  marked `edge`.
- Images of three or more channels are measured in their [luminance](colour-spaces.md#luminance),
  images of one or two channels in their first channel.
- A Moffat measurement can keep fewer stars than a Gaussian one, because its fits can fail where the
  Gaussian ones hold. As the median of the test for hot pixels runs over the stars whose fits held,
  it can then also differ a little.
- The fit stops after 60 steps at the latest and keeps the result it has reached.

## Accuracy

The measurement runs on the CPU. `tests/star_measurement_test.cpp` checks on synthetic images with
noise:

- Isolated stars at least 20 noise widths high: positions within 0.12 pixels each and 0.04 pixels
  root mean square, light within 8 %, FWHM within 10 %, the median FWHM within 3 %.
- Saturated stars: positions within 0.15 pixels.
- Broad stars (FWHM 29 and 32 pixels) of which the detection found only a small piece: the second
  fit gives the FWHM within 2 % and the light within 3 %.
- The stars, their positions and light, the median FWHM and the noise are the same for any number of
  threads.

## Sources

- [S1] P. B. Stetson, "DAOPHOT: A Computer Program for Crowded-Field Stellar Photometry",
  Publications of the Astronomical Society of the Pacific 99 (1987), 191-222. Used for: fitting an
  analytic profile to stars.
- [S2] A. F. J. Moffat, "A theoretical investigation of focal stellar images in the photographic
  emulsion and application to photographic photometry", Astronomy and Astrophysics 3 (1969),
  455-461. Used for: the Moffat profile.
