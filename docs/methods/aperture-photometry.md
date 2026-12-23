<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Aperture photometry

Used by: [Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Flux Calibration](../processes/flux_calibration.md),
[Broadband Star Colour](../processes/broadband_star_colour.md) (a form of its own),
[Continuum Subtraction](../processes/continuum_subtraction.md),
[Match Fields](../processes/field_match.md),
[Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
[Local Normalisation](../procedures/local_normalisation.md)

Aperture photometry measures the light of a star by adding up the pixels in a circle around it and
subtracting the light of the sky, which is measured in a ring further out. It assumes nothing about
the form of the star, except that all stars of an image have the same one.

## Symbols

| Symbol | Meaning |
|---|---|
| $W$ | median [FWHM](star-profiles.md) of the stars, in pixels |
| $k$ | radius of the aperture in units of $W$, by default 2 |
| $k_1$, $k_2$ | inner and outer radius of the ring in units of $W$ |
| $r$ | radius of the aperture in pixels |
| $r_1$, $r_2$ | inner and outer radius of the ring in pixels |
| $v_j$ | sample of pixel $j$ in the channel |
| $a_j$ | share of pixel $j$ inside the aperture, 0 to 1 |
| $B$ | background per pixel in the channel |
| $F$ | light of the star in the channel: samples times pixels |
| $N$ | area of the aperture in pixels, $\sum_j a_j$ |
| $M$ | number of pixels in the ring |
| $\sigma$ | noise of one pixel in the ring |
| $g$ | electrons per unit of the samples |
| $h$ | height of the brightest pixel of the aperture above $B$ |

## Which star belongs to a position

Mostly the positions come from a star catalogue, through the [astrometric
solution](world-coordinates.md). The stars of the image are found by [star
detection](star-detection.md) and each gets a [Gaussian
fitted](star-profiles.md#the-gaussian-profile). A position takes the nearest of these stars, if it
lies within the parameter `search_radius` (3 pixels by default), and from then on the fitted centre
counts, not the position.

## The circle and the ring

One radius holds for all stars of the image and all its channels:

$$
r = k W, \qquad r_1 = k_1 W, \qquad r_2 = \max(k_2 W, \thinspace r_1 + 2)
$$

Code: `engine/src/spectra/star_photometry.cpp`, function `measure_detected`.
Starbench's choice: with one radius every star of a channel loses the same share of its light outside the
circle, so the ratios between channels do not depend on the brightness of the star. Fitting a profile
would assume the same one in every channel, which does not hold where focus and seeing depend on the
colour.

$W$ is the median over the stars found at the positions, without the saturated ones; with fewer than
three of them it is that of all unsaturated stars of the image, and if there are none, of all stars.
By default $k = 2$, and the ring goes from $k_1 = 3$ to $k_2 = 5$. Some steps take other values:

| Step | $k$ | $k_1$ | $k_2$ |
|---|---|---|---|
| Spectrophotometric Colour Calibration, Flux Calibration | `aperture`, default 2 | $\max(3, k)$ | $\max(5, k_1 + 2)$ |
| Reproject to Sky Grid, which needs positions only | 1.5 | 2 | 3 |
| Match Fields, the field of an overlap with the narrower stars | as wide as in the other field, at most 5 | $1.5 \thinspace k$ | $2.5 \thinspace k$ |
| Local Normalisation, brightness of the stars | 0.911 times `growth` | $\max(3, k + 1)$ | $k_1 + 2$ |
| Local Normalisation, light outside that circle | 2.5, or 0.5 more than the line above if that is larger | $k + 1$ | $k_1 + 2$ |

The larger circle with which Flux Calibration corrects the light lost is described on its page.

With $k = 2$ the circle holds all but $2^{-16}$ of the light of a Gaussian star. Real stars have
wider wings and lose more. That does no harm to colours; for a flux the loss has to be corrected,
which [Flux Calibration](../processes/flux_calibration.md) does. A larger circle loses less light
but takes in more noise and more neighbours.

## The light of a star

$$
F = \sum_j a_j (v_j - B)
$$

Code: `engine/src/spectra/star_photometry.cpp`, functions `measure_detected` and `area_inside`.
Starbench's derivation: the samples in the circle without the background, each pixel counted with the
area it has inside.

For a pixel that the circle cuts, the share is counted on 8 × 8 points spread evenly over it.

## The background

$B$ and $\sigma$ come from the finite pixels whose centres lie in the ring. Pixels near other stars
found, closer than $2W$ and at least 3 pixels, are left out. From the rest, $B$ is the median and
$\sigma$ is 1.4826 times the median absolute deviation. Values further than $3\sigma$ from $B$ are
dropped and both are computed again, until none is dropped or ten rounds are done. This is a variant
of the [clipped median](robust-statistics.md#clipped-median-and-noise) [S1]. So a faint star or a
cosmic ray hit in the ring does not raise the background.

## The uncertainty

$$
\mathrm{var} \thinspace F = N \sigma^2 + \frac{\pi}{2} \cdot \frac{N^2 \sigma^2}{M} + \frac{\max(F, 0)}{g}
$$

Code: `engine/src/spectra/star_photometry.cpp`, function `measure_detected`.
Source: [S2] for the three parts of the noise; the factor $\pi/2$ is Starbench's derivation: the
background is a median, whose variance is $\pi/2$ times that of a mean.

The first term is the noise of the pixels in the circle. The second is the error of the background,
which counts for every pixel of the circle at once; $M$ is counted before the clipping. See [Error
of a median](robust-statistics.md#error-of-a-median). The third is the photon noise of the star
itself. It is left out when the gain is not known ($g = 0$); the uncertainty of bright stars is then
too small. The signal to noise ratio is $F / \sqrt{\mathrm{var} \thinspace F}$.

## Which stars are left out

A star that is not clean gives a wrong colour, however bright it is. Three marks sort them out:

| Mark | When |
|---|---|
| saturated | the [fit](star-profiles.md#saturated-stars) finds a flat top; or a channel shows one; or a pixel in the circle reaches the parameter `saturation_level` (if above 0) |
| blended | another star with at least 1 % of its light has its centre within $r + 1.5 W$; or two positions take the same star; or the star is more elongated than the median by more than 0.3, as two stars found as one are |
| edge | the circle reaches beyond the image; or a pixel in it has no value; or fewer than 20 pixels are left in the ring |

A star is used if it was found, has none of these marks and has a finite result in every channel.

A channel shows a flat top if enough pixels lie close to the brightest:

$$
K \ge \max(5, \thinspace 0.0687 \thinspace w^2), \qquad h \ge 50 \thinspace \sigma
$$

Code: `engine/src/spectra/star_photometry.cpp`, function `measure_detected`;
`engine/src/stars/star_measurement.cpp`, function `flat_top_pixels`.
Starbench's choice: the number grows with the width of the star, so that a broad star that is not clipped
is not taken for saturated; the derivation of the factor is on the page [Star
profiles](star-profiles.md#saturated-stars).

$K$ is the number of pixels of the aperture with $v_j \ge B + 0.98 \thinspace h$, and $w$ is the
FWHM of the star itself. The second number is above 5 from a FWHM of 8.5 pixels on.

## The form in Broadband Star Colour

[Broadband Star Colour](../processes/broadband_star_colour.md) also measures stars that sit in a nebula,
whose light is not level under the star. There the background is not one number but a curved
surface, fitted to the ring:

$$
B(x, y) = b_0 + b_1 x + b_2 y + b_3 x^2 + b_4 x y + b_5 y^2, \qquad
F = \sum_{j} \left(v_j - B(x_j, y_j)\right)
$$

Code: `engine/src/spectra/broadband_colours.cpp`, functions `measure_channels` and `clipped_surface`.
Starbench's choice: a surface follows the slope and the curvature of a nebula across the ring, which a
median cannot.

$x$ and $y$ count from the centre of the star. The surface is a [least-squares
fit](least-squares.md) in four rounds, each without the pixels further than three times $\sigma$
from the surface before; with fewer than 24 pixels in the ring it is a plane, with fewer than 8 the
star is not measured. Neighbouring stars in the ring are not left out beforehand; only the clipping
removes them. A pixel counts whole if its centre lies in the circle, and $n$ is their number.

The uncertainty follows from the fit itself:

$$
\mathrm{var} \thinspace F = n \sigma^2 + \mathbf s^T \mathbf A^{-1} \mathbf s \thinspace \sigma^2, \qquad
\mathbf s = \sum_{\text{circle}} \mathbf t_j, \qquad
\mathbf A = \sum_{\text{ring}} \mathbf t_j \mathbf t_j^T
$$

Code: `engine/src/spectra/broadband_colours.cpp`, type `FittedSurface`, function `variance_of_sum`;
function `measure_channels`.
Starbench's derivation: the $b_k$ have the covariance $\mathbf A^{-1} \sigma^2$ (see [Errors of the
result](least-squares.md#errors-of-the-result)), and the light taken off the star is their sum with
the factors $\mathbf s$.

$\mathbf t_j = (1, x_j, y_j, x_j^2, x_j y_j, y_j^2)^T$ holds the terms of the surface at pixel $j$,
for a plane only the first three. $\mathbf A$ is the matrix of the [normal
equations](least-squares.md#normal-equations) of the last round, over the pixels of the ring that
were kept. $\sigma$ is 1.4826 times the median distance of all pixels of the ring from the surface.

A curved surface is less certain under the star than a level, because the ring has to tell it what
lies inside. With a whole ring the second term is about 8 times $n^2 \sigma^2 / M$, which a mean of
the ring would give, and about 14.5 times for the wider circle of a saturated star (below). For a
plane around the star it is that of the mean. If no surface can be fitted, the background is the
median of the ring, and the second term is that of a median, as above. The photon noise of the star
is not counted here.

The circle is smaller here, $1.5 W$ with a ring from $2.5 W$ to $5 W$. Saturated stars are not left
out: only their clipped pixels are. Their light is taken from the wings, in a circle of 3 with a
ring from 4 to 6 times $W$, or times the FWHM of the star itself if that is larger. If the parameter
`saturation_level` is above 0, pixels that reach it in any channel are left out for every star, in
the circle and in the ring. If it is 0, a saturated star loses the pixels that reach, in any
channel, 98 % of the largest sample among the 3 by 3 pixels at its centre.

## Edge cases

- If no star lies within the search radius, the position has no result.
- If the image shows no star at all, nothing is measured.
- A pixel without a value in one channel leaves the other channels measured, but the star is marked
  as *edge* and not used.
- An image without noise has $\sigma = 0$; the signal to noise ratio is then infinite unless the
  gain is known and $F$ is above 0, and the test for a flat top in a channel does not apply.
- $F$ can be negative if the star is fainter in a channel than the noise.
- In a crowded field many stars are marked as blended or lose their ring; a smaller aperture leaves
  more of them.

## Accuracy

On made-up stars with noise the positions come out within 0.1 pixels, the background within 1 % and
the light within four times its stated uncertainty, plus one thousandth. The result does not depend
on the number of threads (`tests/spectral_calibration_test.cpp`).

For the form in Broadband Star Colour, a simulation measures the same star 12000 times with new noise
(`tests/broadband_star_colour_test.cpp`). The stated uncertainty agrees with the scatter of the
results within 4 %, for a normal star, for one at the edge of the image and for a saturated one. With
only 20 pixels in the ring it is about 5 % too small, because $\sigma$ is.

The computation runs on the CPU only, in 64-bit numbers.

## Sources

- [S1] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", Astronomy and
  Astrophysics Supplement Series 117 (1996), 393-404.
  Used for: the clipped background.
- [S2] W. J. Merline and S. B. Howell, "A realistic model for point-sources imaged on array
  detectors: the model and initial results", Experimental Astronomy 6 (1995), 163-210. Used for: the
  uncertainty of the light.
