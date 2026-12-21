<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Aperture photometry

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Spectral colour calibration

<!-- MOVED FROM docs/architecture.md 5944-5975 -->

**Photometry of stars at given positions.** `measure_star_fluxes` reuses the star detection of
`star_selection` and the profile fit of `measure_stars` (`stars/star_detection.h`,
`stars/star_fit.h`): the stars of the image are found and an elliptical Gaussian is fitted to
each on the brightness plane, which gives its centre, FWHM, elongation and whether its top is flat.
A given position takes the nearest fitted star within `search_radius` (3 pixels). The fluxes are
then measured in every channel by aperture photometry around the fitted centre: the sum of the
samples in a circle of radius `aperture` times the median FWHM of the stars found (2 by default;
two FWHMs hold all but 2^-16 of a Gaussian), pixels cut by the circle counted with the share of
their area inside it from 8 x 8 points, less the background. One radius for all stars, rather than
a profile fit per channel, keeps the share of light lost the same for every star in a channel,
whatever the focus or seeing in that channel. The background of a channel is the clipped median of
the annulus from 3 to 5 median FWHMs (at least 2 pixels wide), without pixels within 2 FWHMs
(at least 3 pixels) of other stars found: the median and 1.4826 times the median absolute
deviation, clipped at 3 widths until nothing changes, as `neutral_background` measures backgrounds
(Bertin and Arnouts 1996). The uncertainty of the flux F from N_ap pixels with an annulus of
N_ann pixels of noise sigma is

    var F = N_ap sigma^2 + (pi / 2) N_ap^2 sigma^2 / N_ann + F / g,

the noise of the aperture, of the background level (a median has pi / 2 times the variance of a
mean) and the photon noise of the star for a gain g in electrons per unit (W. J. Merline and
S. B. Howell, Experimental Astronomy 6, 1995), left out when the gain is not given. Flags:
*saturated* (a flat top on the brightness plane as `measure_stars` decides, or in a channel at
least 5 aperture pixels within 2 % of the height of the highest at 50 noise widths or more and, for
a broad star, at least three times as many as an unclipped Gaussian of its FWHM has there
(`detail::flat_top_pixels`, from 8.5 pixels on), or a pixel at the given saturation level);
*blended* (another star of at least 1 % of the flux with its centre within the aperture radius
plus 1.5 FWHM, two positions that take the same star, or an
elongation more than 0.3 above the median, two stars found as one); *edge* (the aperture not
inside the image, a pixel without a value in it, or fewer than 20 annulus pixels). Stars are
measured in blocks on several threads, each on its own, so the result does not depend on the
threads.

## Edge cases

## Accuracy

## Sources
