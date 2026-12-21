<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Synthetic photometry

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Spectral colour calibration

<!-- MOVED FROM docs/architecture.md 5907-5942 -->

**Synthetic photometry.** The signal of a source of spectral flux density F(lambda) per unit
wavelength in a channel whose filters multiply to T(lambda), on a sensor of quantum efficiency
Q(lambda), counted by a photon-counting detector (CCD, CMOS) is

    S = 1 / (h c) * integral of F(lambda) T(lambda) Q(lambda) lambda d lambda,

photoelectrons per second and square metre of aperture: with F in W m^-2 nm^-1 and lambda in nm,
S is in e- s^-1 m^-2 with the factor 1 / (h c / 1 nm) = 1 / 1.98645e-16 J
(`photon_energy_nm`, from the exact SI values of h and c). An energy-integrating detector has no
factor lambda / (h c) (M. S. Bessell and S. Murphy, PASP 124, 2012, section 2, on the difference).
Only ratios of signals are used, so the constant, the aperture and the exposure drop out, and so
does the scale of each spectrum.

The integral is taken exactly for the curves and the sampled spectrum as defined (straight lines
between their points): between consecutive points of all of them the product is a polynomial of
degree 1 + filters + sensor + 1, which the three-point Gauss-Legendre rule integrates exactly
up to degree 5, that is for a spectrum, two filters, the sensor and lambda (Abramowitz and
Stegun 25.4.29).
`SyntheticPhotometry` turns this into one weight per sample of a grid (the integral of the
response times the triangle of straight-line interpolation around that sample), so that the
signals of thousands of spectra are dot products. What remains is the error of taking a spectrum
sampled every h = 2 nm as straight lines between its samples: over a band from a to b it is
h^2 / 12 (F'(b) - F'(a)) to leading order (the error of the trapezoidal rule), a relative error
of about h^2 / (12 L^2) for a spectrum that changes on a scale of L nm: 3.7e-6 for L = 300 nm,
and 4.5e-6 for a black body of 5772 K through 400 to 700 nm (tested against Simpson's rule every
0.01 nm). Light of a channel outside the grid of the spectra (336 to 1020 nm for those of Gaia
DR3) is not counted; `uncovered_share` says how much of the channel's response (for a spectrum
flat in photons) lies there, and the calibration warns above 2 %.

*Narrowband channels.* With channels of 3 to 7 nm around emission lines the factors make the white
reference neutral through those bands: with a flat white reference (`flat_photons` or
`flat_energy`) a flat continuum comes out grey, so that the colours of the image show the line
emission; with `WhitePoint::median_star` the typical star used comes out grey instead ("optimised
for stars"), which keeps stars from looking strongly tinted. The stars' signals through narrow
bands come from their continua: the sampled Gaia spectra have a resolution of tens of nm and do not
show the lines.

## Edge cases

## Accuracy

## Sources
