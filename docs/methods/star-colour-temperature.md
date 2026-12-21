<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star colour temperature

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Temperature from BP - RP

<!-- MOVED FROM README.md 1871-1890 -->

The default BP−RP temperature estimate uses [Montalto et al. (2021), equation 4][bp-rp]
with [extensions at the ends](star-colour-temperature.md#stars-without-a-spectrum). It can give different factors from
earlier versions when a calibration uses colour indices. To reproduce the earlier relation
with your own copy of the Mamajek dwarf sequence (2022.04.16), choose **Edit › Settings ›
Star Catalogue › Stellar Colour Temperature › Import Table…** and select the original TXT
file. This works independently of the Siril SPCC database. There is no network request.

You can also supply two columns (`BP-RP,Teff`, with the heading optional), separated by commas,
semicolons, tabs or spaces. Use decimal points and kelvin. The first pair must be −0.12 and
10700, the last 4.86 and 2570. Colours must strictly increase and temperatures strictly
decrease. Use up to 10,000 rows and 1 MiB. Only use data you are entitled to use.
Starbench saves the validated pairs in the user data folder. Changes apply immediately to
new calibrations and persist across launches. Restart other running clients to refresh their
selection. **Use Formula** removes the saved copy and leaves your original file untouched.

`starbench-cli curves --import-temperature <file>`, `--temperature-status` and
`--reset-temperature` manage the same selection. In Python use
`starbench.import_temperature_table(path)`, `starbench.temperature_table_status()` and
`starbench.reset_temperature_table()`. The conversion functions are
`starbench.temperature_from_bp_rp(colour)` and `starbench.bp_rp_from_temperature(kelvin)`.

## Stars without a spectrum

<!-- MOVED FROM docs/architecture.md 6069-6137 -->

`starbench/star_colour.h` (`engine/src/spectra/star_colour.cpp`) gives the colours of stars
that have Gaia's magnitudes G, BP and RP but no spectrum; it knows nothing of a process, so that
other processes can use it as it is.

- `BlackBodyPhotometry` integrates Planck's law (`planck_radiance`, from the exact SI values of
  h, c and k) through a camera's curves as `synthetic_signal` integrates a spectrum: between
  consecutive points of all curves, in parts of at most 5 nm, with the five-point
  Gauss-Legendre rule, nodes and weights computed once, so a signal is a sum over them. Its
  signals agree with Simpson's rule every 0.01 nm within 1e-9 from 1000 to 100000 K; it also
  gives the derivatives with respect to the temperature and signals relative to a white
  reference.
- `temperature_from_bp_rp` uses [Montalto et al. (2021), equation 4][montalto-scale] for
  BP−RP from 0.5 to 4. The published polynomial P is valid between 0.5 and 5. Starbench
  preserves the previous limits of −0.12 at 10700 K and 4.86 at 2570 K. For a bluer index x,
  let L be the tangent at 0.5. We use `L(x) + (10700 − L(−0.12)) ((x − 0.5) / −0.62)^4`
  from −0.12 to 0.5. From 4 to 4.86 we use `P(x) + (2570 − P(4.86)) ((x − 4) / 0.86)^2`.
  These two extensions belong to Starbench. Both preserve the value and slope at the join.
  The relation is strictly decreasing. Outside the limits it is held constant, with zero
  slope and a range flag. The inverse `bp_rp_from_temperature` uses bisection.
- A local table overrides the formula. Its temperature is interpolated linearly in log T
  and inverted analytically. The reader also recognises the original `#SpT` heading with
  Teff and Bp-Rp in columns 2 and 12 and selects B9V to M8V. Only validated pairs are
  written atomically to `star-colour/bp-rp.csv` in the user data folder. A failed import
  preserves the current selection. An invalid saved copy at startup gives the formula and
  a diagnostic in Settings and the status commands. Colour calibration, flux calibration
  and Broadband Star Colour each hold an immutable scale for their stellar calculations.
- `RatioTemperature` finds the temperature whose black body gives a ratio of two channels, by
  bisection in ln T bracketed by a table from 1000 to 100000 K, with the variance of the
  temperature from that of the ratio (var T = T^2 var(ln r) / (d ln r / d ln T)^2); a ratio
  beyond the range is held at its end.
- `bp_rp_excess` checks BP and RP against G with the corrected flux excess C* of M. Riello et al.
  (A&A 649, 2021, A3, section 6 and table 2) and its scatter sigma(G) (section 9.4), from the
  zero points of table 3: |C*| above 3 sigma marks a colour that a neighbour or nebula in the
  window of BP and RP has spoiled; stars of G 4 and brighter are not checked.
- `fit_colour_relation` fits, per colour, the difference between the colours of the field's
  stars with a spectrum and those of their black bodies as a function of BP - RP: an offset, a
  line or a parabola as the colours spread (below 0.3, below 0.6 magnitudes or fewer than 40
  stars, else), from at least 20 stars, robustly (the repeated median start and Tukey's
  biweight, as `fit_colour`), held at the colours of the stars that calibrated it.

`calibrate_colour_from_spectra` uses them with `SpectralColourOptions::colour_index_stars` (on
by default) for every star without a spectrum but with G, BP and RP. A star whose BP and RP fail
the check is left out ("unreliable colour index"). The others take the black body of the
temperature of their BP - RP, integrated over the grid of the spectra only, as a spectrum would
be. Where at least 20 stars with a spectrum have a trusted colour index inside the relation's
range, the field's relation corrects those colours; that takes in what makes stars differ from
black bodies, reddening included. The expected colour of such a star gets a standard deviation
of its own, added in quadrature to that of its measured colour in the fit:

- with the relation, the robust scatter of the stars with a spectrum around it;
- without the relation, the robust root mean square of their differences from their own black
  bodies;
- with fewer than 20 such stars, 0.05 (about twice the 0.03 by which the measured Sun differs
  from its black body through the ideal bands);
- at least 0.01 in every case; outside the colours that calibrated the relation, at least what
  the black bodies alone would get; bluer or redder than the colour-temperature table, at least
  0.05.

Stars with a spectrum keep their expected colours and a standard deviation of 0 added, which
leaves their numbers as they were: with only such stars the fit is that of the spectra to the
bit. The report says where each star's colours come from (`expected_from`), the relation and
why there is none, the standard deviations and how many stars of each kind the fit used.

On synthetic fields of black-body stars whose catalogue BP - RP follows the table, the colour
indices alone give factors within 0.05 % (red) and 0.21 % (blue) of those of the spectra. With
40 % of the stars having a spectrum, the stars without it make the field's 26 usable stars 67,
and the factors come within 0.08 % instead of 0.36 % of the truth. With every star reddened by
1.5 magnitudes, the relation keeps the error at 0.10 % where plain black bodies give 0.26 %
(and 7 to 11 % without any star with a spectrum, which cannot see the reddening).

## Edge cases

## Accuracy

## Sources

<!-- LINK DEFINITIONS FROM README.md 1892 -->

[bp-rp]: https://www.aanda.org/articles/aa/pdf/2021/09/aa40717-21.pdf#page=11

<!-- LINK DEFINITIONS FROM docs/architecture.md 15150 -->

[montalto-scale]: https://www.aanda.org/articles/aa/pdf/2021/09/aa40717-21.pdf#page=11
