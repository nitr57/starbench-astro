<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star profiles

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Registering frames

<!-- MOVED FROM docs/architecture.md 4438-4515 -->

**Stars.** `measure_stars` finds the stars as the process `star_selection` does: its steps 1 to 6
(brightness, starlet scales, noise per level, peaks and regions, the test for extended objects and
spikes) moved into `engine/src/stars/star_detection.cpp` and serve both, so the selection is the
same bit for bit as before (checked on real and stretched frames). `faintest` (5 noise widths, 2 to
100) and `largest` (16 pixels, 4 to 128) have the selection's meaning. Each star is then measured
by a least-squares fit of an elliptical Gaussian on a constant background,

    f(x, y) = B + A exp(-(a u^2 + 2 b u v + c v^2) / 2),   u = x - x0,  v = y - y0,

to the brightness in a window around its peak, with the Levenberg-Marquardt method (K. Levenberg,
Quarterly of Applied Mathematics 2, 1944; D. W. Marquardt, J. SIAM 11, 1963), as stars are fitted
with an analytic profile in crowded-field photometry (P. B. Stetson, PASP 99, 1987). The start
values come from the region: the background is the median of the border of a square of the region's
radius plus 2 pixels, the width from the area above half the height, the centre from the centroid
above it; the height is that of the brightest pixel at or beside the region's peak that belongs
to no other star. The fit window reaches 1.5 x that width + 1 pixel from the peak (3 to `largest`
pixels),
so it holds the core and the wings out to about 2.5 sigma without much of the neighbours; pixels
that belong to the region of another star are left out, so close pairs are fitted one by one. The
fit runs at most 60 iterations and needs 12 pixels; a centre that ends more than 2 pixels (plus a
quarter of the window) from the peak, a profile wider than `largest` or narrower than a twentieth
of a pixel, or one whose FWHM along its longest axis exceeds the side of its window (twice its
reach and a pixel, as chosen, also where the edge of the image cuts it; a FWHM equal to the side
passes), is a failed fit. In the last case the window ends inside the profile's half maximum, so
its pixels do not tell
width, height and background apart, and a wider, higher profile on a lower background fits them as
well: on a faint star beside a slope of the sky or the wings of a neighbour the fit ran out to
the widest profile allowed, on a background up to a sixth below the sky, and came first in the
list as the brightest star of the frame (`tests/star_measurement_test.cpp`). A broad star whose
region the detection found only in part, or whose start border lay inside it or on a neighbour's
wings, gets a start width far too small and a window to match, and a right fit of it is wider
than that window as well. So a fit that fails for its width is fitted once more, in the window
the same rule gives for the FWHM found along the longest axis (1.5 x it + 1 pixel, at most
`largest`), from a round profile of that width on the median of the larger window's border, at
the centre of the start values (the centroid, not the centre of the fit that failed), and its
centre must again end within the reach of the first window. Saturation stays as the start
values of the first window gave it: over the lower background of the larger window a broad star
that is not clipped has many pixels within 2 % of its height (0.023 x its FWHM squared for a
Gaussian) and would pass for flat. If that window is no larger, its border
holds no usable pixel, or the second fit fails too, for its width or otherwise, the star is left
out. One
second fit suffices: its window holds three times the width found, and in 4341 second fits on
6480 synthetic frames a third, larger window was never possible below `largest`. The limit on the
centre keeps out a faint pair on a slope of the sky that the larger window took as one profile of
three times their light. On synthetic broad stars (FWHM 10 to 32 pixels, `largest` 16) whose
region was cut to a radius of 2 to 6 pixels or whose border lay on a bright neighbour, the second
fit measured 82 % of the Gaussian stars that the first lost for its width, with a median error of
0.2 % in FWHM and 0.7 % in flux; of Moffat stars 59 % (exponent fixed) and 36 to 39 % (fitted),
whose Moffat fits are often wider than their own window, which `largest` caps at 33 pixels. With
`largest` 32 and FWHM up to 55 pixels it measured 99 % of them. On ordinary synthetic frames it
adds about one star in 1700 and changes no other, and registration finds the same
transformations within 0.01 pixels. The position is the
fitted centre (x to the right, y downwards, the
centre of the top left pixel at 0.5, 0.5); flux 2 pi A sigma_major sigma_minor; FWHM 2.3548
sqrt(sigma_major sigma_minor); elongation sigma_major / sigma_minor; the angle of the longest axis;
the signal to noise ratio A / sigma_n with the noise sigma_n of one pixel from the detection.

- *Saturation.* A star with at least 5 pixels within 2 % of its highest sample and a signal to
  noise ratio of at least 50 has a flat top; its pixels above 0.8 of its height are left out of the
  fit, so the wings give the position and width, and it is marked `saturated`. Smaller plateaus
  are left to the fit: a real peak has at most a few pixels that close to its top. A broad
  star has many without being clipped (an unclipped Gaussian of FWHM f has 0.023 f^2), so the
  number needed grows with the start width, to three times that figure, which exceeds 5 from
  8.5 pixels on: of synthetic unclipped stars of 15 pixels and more that stand 100 noise
  widths high, the fixed 5 took most for saturated, and they were then left out of the PSF
  signal and the figures of the frame. Narrower stars are judged as before, bit for bit. The
  aperture photometry applies the same number to its own test of a flat top.
- *Hot pixels and cosmic ray hits* survive the detection when they are bright, but are narrower
  than any star: a spot whose shortest axis has sigma below max(0.4 pixels, half the median sigma
  of the stars with a signal to noise ratio of at least 10) is counted in `rejected` and left out.
  0.4 pixels is narrower than a star sampled at 1 pixel per FWHM; the relative limit holds for
  well-sampled frames, where even a short cosmic ray track is far narrower than the stars.
- *NaN and infinite samples* take no part in the detection or the fit.

The report has the stars brightest first, the counts found, rejected and saturated, the medians
of FWHM and elongation over the unsaturated stars with a signal to noise ratio of at least 10 (all
stars if fewer than 5 qualify), the median brightness and the noise of one pixel. Everything is
computed per star in a fixed order, so it does not depend on the number of threads.

## Star measurement and aberrations

<!-- MOVED FROM docs/architecture.md 5475-5499 -->

**Profiles.** `measure_stars` ("Registering frames" above) fits each star with an elliptical
Gaussian. With `profile` Moffat it fits, from the Gaussian's result, the elliptical Moffat profile
(A. F. J. Moffat, Astronomy and Astrophysics 3, 1969)

    f(x, y) = B + A (1 + a u^2 + 2 b u v + c v^2)^-beta,

in a window of 2.5 x the Gaussian FWHM + 1 pixel around the brightest pixel, with beta fitted
per star (1.2 to 20, starting at 3) or fixed (`moffat_beta`, 1.5 to 10; 0 for fitted). Along an
axis with eigenvalue lambda of the quadratic form the FWHM is 2 sqrt((2^(1/beta) - 1) / lambda);
the flux is pi A / ((beta - 1) sqrt(ac - b^2)); the half flux diameter of the round profile of
the same area is 2 sqrt((2^(1/(beta - 1)) - 1) / sqrt(ac - b^2)). A Moffat profile has the wings
of real stars, so its FWHM is a little smaller than a Gaussian's fitted to the same star; figures
are comparable only within one profile. Which spots are stars, hot pixels or cosmic ray hits is
decided by the Gaussian fit in both cases, so both profiles measure the same stars, and a Gaussian
measurement and the registration that uses it are the same bit for bit as without the profile. A
Moffat fit wider than its window fails, and the star is left out of that measurement. Its window
is centred on the brightest pixel and reaches 2.5 times the Gaussian FWHM, rounded up, and a pixel
from it, at least 3 and at most `largest` pixels; the stars that decide what a hot pixel is are
those whose last fit succeeded, so a Moffat measurement can keep a narrow spot that a Gaussian one
leaves out. Unlike the Gaussian fit, a Moffat fit wider than its window is not fitted again in a
larger one: it is more than five times as wide as the Gaussian fit of the same star, which no
star's profile is, or its window is at `largest` already. Tried on 6480 synthetic frames, a
second Moffat fit let such runaway fits back in (17 more frames in which one star gave over 5 % of
the PSF signal with more than twice its light, and the weights of the sloping field of
`tests/psf_signal_test.cpp` no longer agreed), while no broad star's Moffat window could grow.

## FWHM and half flux diameter

<!-- MOVED AND REWORDED FROM docs/architecture.md 5517-5522 segments 1 reworded, 2; 5523-5523 -->

**Widths.** For an elongation of 1.2 the width along the longest axis, the geometric mean of the
axes and their arithmetic mean differ by about 10 %. FWHM here is the geometric mean of the axes;
`fwhm_major` gives the width along the longest axis; the eccentricity is the common definition,
sqrt(1 - (b/a)^2). A half flux diameter is wider than
the FWHM of a Moffat star with small beta and equal to it for a Gaussian.

## Edge cases

## Accuracy

## Sources
