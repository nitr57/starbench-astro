<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star colour temperature

Used by: [Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Flux Calibration](../processes/flux_calibration.md),
[Broadband Star Colour](../processes/broadband_star_colour.md)

A calibration needs to know what colour a star should have. For a star without a published spectrum,
Starbench takes the colour index BP−RP that Gaia has measured, turns it into a temperature, and
takes the light of a black body of that temperature in place of the spectrum.

The page describes the way from the colour index to the temperature, the test that sorts out spoiled
colour indices, and the correction that the stars of the field with a spectrum give to those
without. How a black body or a spectrum becomes a signal in the camera is described in [Synthetic
photometry](synthetic-photometry.md).

## Symbols

| Symbol | Meaning |
|---|---|
| $G$, $G_{BP}$, $G_{RP}$ | Gaia's magnitudes: the broad band, the blue and the red half (`g`, `bp`, `rp`) |
| $x$ | colour index, $G_{BP} - G_{RP}$, in magnitudes; small for blue stars, large for red ones |
| $T$ | colour temperature in kelvin |
| $P(x)$ | the published polynomial |
| $L(x)$ | the tangent to $P$ at $x = 0.5$ |
| $I_G$, $I_{BP}$, $I_{RP}$ | fluxes that belong to the three magnitudes |
| $C$, $C^*$ | flux excess, and the same without the part that belongs to the colour |
| $\sigma_C$ | scatter of $C^*$ among well measured stars of the same magnitude |
| $S_R$, $S_G$, $S_B$ | expected signals of a star in red, green and blue |
| $d_R$, $d_B$ | how far the colours of a star lie from those of its black body, as natural logarithms |
| $x_0$ | median colour index of the stars that calibrate the field's relation |
| $\sigma_e$ | standard deviation of an expected colour |

## Temperature from BP - RP

The default BP−RP temperature estimate uses [Montalto et al. (2021), equation 4][bp-rp] with
[extensions at the ends](star-colour-temperature.md#stars-without-a-spectrum). It can give different
factors from earlier versions when a calibration uses colour indices. To reproduce the earlier
relation with your own copy of the Mamajek dwarf sequence (2022.04.16), choose **Edit › Settings ›
Star Catalogue › Stellar Colour Temperature › Import Table…** and select the original TXT file. This
works independently of the Siril SPCC database. There is no network request.

You can also supply two columns (`BP-RP,Teff`, with the heading optional), separated by commas,
semicolons, tabs or spaces. Use decimal points and kelvin. The first pair must be −0.12 and 10700,
the last 4.86 and 2570. Colours must strictly increase and temperatures strictly decrease. Use up to
10,000 rows and 1 MiB. Only use data you are entitled to use. Starbench saves the validated pairs in
the user data folder. Changes apply immediately to new calibrations and persist across launches.
Restart other running clients to refresh their selection. **Use Formula** removes the saved copy and
leaves your original file untouched.

The polynomial of the formula is

$$
P(x) = 9453.14 - 6859.40 \thinspace x + 3542.16 \thinspace x^2 - 1053.09 \thinspace x^3 + 165.635 \thinspace x^4 - 10.5672 \thinspace x^5
$$

Code: `engine/src/spectra/star_colour.cpp`, function `montalto`.
Source: [S1], equation 4.

It is published for $0.5 < x < 5$. Starbench uses it unchanged from 0.5 to 4.

The colour index is taken as observed. Dust between the star and us makes a star redder, and the
temperature found is then too low. It is the temperature of a black body of about the same colour,
not that of the star's surface.

## Stars without a spectrum

### The ends of the temperature scale

Blue stars lie below $x = 0.5$, where the polynomial is not published. There Starbench goes on along
the tangent, bent so that it reaches 10700 K at $x = -0.12$. At the red end the polynomial is bent
so that it reaches 2570 K at $x = 4.86$:

$$
T(x) = \begin{cases}
L(x) + \left(10700 - L(-0.12)\right) \left(\dfrac{x - 0.5}{-0.62}\right)^4 & -0.12 \le x < 0.5 \cr
P(x) & 0.5 \le x \le 4 \cr
P(x) + \left(2570 - P(4.86)\right) \left(\dfrac{x - 4}{0.86}\right)^2 & 4 < x \le 4.86
\end{cases}
$$

Code: `engine/src/spectra/star_colour.cpp`, function `approximate_temperature`.
Source: [S1] for the middle case; the two ends are Starbench's choice: they keep the range of the scale,
from −0.12 to 4.86.

Both ends join the polynomial with the same value and slope, and the temperature falls with the
colour index all the way. Beyond the two ends it is held at 10700 K and 2570 K, and the star is
marked as bluer or redder than the scale.

### An imported table

- A local table overrides the formula. Its temperature is interpolated linearly in log T and
  inverted analytically. The reader also recognises the original `#SpT` heading with Teff and Bp-Rp
  in columns 2 and 12 and selects B9V to M8V. Only validated pairs are written atomically to
  `star-colour/bp-rp.csv` in the user data folder. A failed import preserves the current selection.
  An invalid saved copy at startup gives the formula and a diagnostic in Settings and the status
  commands. Colour calibration, flux calibration and Broadband Star Colour each hold an immutable
  scale for their stellar calculations.

Between two rows of the table, $(x_1, T_1)$ and $(x_2, T_2)$:

$$
\ln T = \ln T_1 + \frac{x - x_1}{x_2 - x_1} \thinspace (\ln T_2 - \ln T_1)
$$

Code: `engine/src/spectra/star_colour.cpp`, type `TemperatureScale`, function `temperature`.
Starbench's choice: the code gives no reason.

The dwarf sequence that the reader knows is [S4]. Take a table to repeat a calibration that was made
with it, otherwise the formula, which needs no file.

### Is the colour index to be trusted?

Gaia measures $G$ on the star's image itself, but BP and RP in a wider window. Light of a neighbour
or of a nebula falls into the window and spoils the colour. It shows: BP and RP together are then
too bright compared with $G$.

$$
I = 10^{-0.4 \thinspace (m - Z)}, \qquad
C = \frac{I_{BP} + I_{RP}}{I_G}, \qquad
C^* = C - f(x)
$$

Code: `engine/src/spectra/star_colour.cpp`, functions `flux_of` and `bp_rp_excess`.
Source: [S2], section 6; zero points from table 3.

$m$ is the magnitude and $Z$ the zero point of its band: 25.6874 for $G$, 25.3385 for BP and 24.7479
for RP. $f(x)$ is what a clean star of the colour has:

$$
f(x) = \begin{cases}
1.154360 + 0.033772 \thinspace x + 0.032277 \thinspace x^2 & x < 0.5 \cr
1.162004 + 0.011464 \thinspace x + 0.049255 \thinspace x^2 - 0.005879 \thinspace x^3 & 0.5 \le x < 4 \cr
1.057572 + 0.140537 \thinspace x & x \ge 4
\end{cases}
$$

Code: `engine/src/spectra/star_colour.cpp`, function `expected_excess`.
Source: [S2], table 2.

$$
\lvert C^* \rvert \le 3 \thinspace \sigma_C, \qquad
\sigma_C = 0.0059898 + 8.817481 \cdot 10^{-12} \thinspace G^{7.618399}
$$

Code: `engine/src/spectra/star_colour.cpp`, function `bp_rp_excess`.
Source: [S2], section 9.4, for $\sigma_C$; that three $\sigma_C$ are the limit is Starbench's choice: it is
the stricter of the two cuts the source shows.

A star that passes is used, one that fails is left out with the reason "unreliable colour index".
Stars of $G = 4$ and brighter are not tested, because the source leaves them out for saturation.

### The field's own relation

Real stars are not black bodies, and dust reddens the whole field. Both can be measured where the
field has stars with a spectrum: they show how far the true colours lie from those of the black
bodies.

$$
d_R = \ln\frac{S_R}{S_G} - \ln\frac{B_R(T)}{B_G(T)}, \qquad
d_B = \ln\frac{S_B}{S_G} - \ln\frac{B_B(T)}{B_G(T)}
$$

Code: `engine/src/spectra/spectral_calibration.cpp`, functions `colour_index_colours` and
`log_colours`.
Starbench's choice: the colour calibration fits its lines in the logarithms of the ratios, where the
errors of a ratio are symmetric and a gain is an offset.

$S$ are the signals from the star's spectrum and $B_R$, $B_G$, $B_B$ those of the black body of the
temperature $T(x)$, both over the wavelengths of the spectra only. Stars whose colour index fails
the test above or lies outside the temperature scale do not take part. A smooth curve is laid
through the differences, for each of the two colours:

$$
d(x) = c_0 + c_1 (x - x_0) + c_2 (x - x_0)^2
$$

Code: `engine/src/spectra/star_colour.cpp`, functions `fit_colour_relation` and `fit_polynomial`.
Source: [S3] for the start of the fit; the form of the curve is Starbench's choice: the code gives no
reason.

The wider the colours of the stars spread, and the more stars there are, the more terms the curve
gets:

| Spread of the colour indices, 10th to 90th percentile | Number of stars | Curve |
|---|---|---|
| below 0.3 magnitudes | 20 or more | constant, $c_1 = c_2 = 0$ |
| from 0.3, below 0.6 | 20 or more | line, $c_2 = 0$ |
| 0.6 or more | 20 to 39 | line, $c_2 = 0$ |
| 0.6 or more | 40 or more | parabola |

The fit gives outliers little or no weight; it is described in [Robust line
fit](robust-line-fit.md#the-same-weights-in-other-fits). Beyond the reddest and the bluest star it
used, the curve is held at its value there. With fewer than 20 stars, or if fewer than 20 are left
after the outliers, there is no relation.

A star without a spectrum then gets the signals of its black body, moved by the relation:

$$
S_R = B_R(T) \thinspace e^{d_R(x)}, \qquad S_G = B_G(T), \qquad S_B = B_B(T) \thinspace e^{d_B(x)}
$$

Code: `engine/src/spectra/spectral_calibration.cpp`, function `colour_index_colours`.
Starbench's derivation: the definition of $d_R$ and $d_B$, solved for the signals with $S_G$ kept.

So the stars with a spectrum pass their knowledge on: the reddening of the field is in the relation,
and with it in the colours of the other stars. Without the relation, nothing shows the reddening of
the field, and the colours of the black bodies are taken as they are.

### How far an expected colour is trusted

An estimated colour is less certain than one from a spectrum, and it must count less in the
calibration. Its standard deviation $\sigma_e$ is added to that of the measured colour (as squares).
Where it can be measured it is measured, on the stars with a spectrum:

$$
\sigma_e = \begin{cases}
1.4826 \thinspace \mathrm{med}_i \lvert d_i - d(x_i) \rvert & \text{with the relation} \cr
\sqrt{\mathrm{med}_i \thinspace d_i^2 / 0.45494} & \text{without it, from 20 stars on} \cr
0.05 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/spectra/star_colour.cpp`, function `fit_colour_relation`;
`engine/src/spectra/spectral_calibration.cpp`, function `colour_index_colours`.
Starbench's derivation: both upper cases are the standard deviation of normally distributed values,
once from the median distance (over the stars that were not rejected), once from the median square;
0.45494 is the median of the square of a value with standard deviation 1. The 0.05 is Starbench's
choice: about twice the 0.03 by which the measured Sun differs from its black body through the ideal
bands.

$\sigma_e$ is never below 0.01. A star outside the temperature scale gets at least 0.05. One that
lies more than 0.05 magnitudes beyond the stars that made the relation gets at least the value of
the second case. Stars with a spectrum get 0.

### In the three processes

The description above is that of Spectrophotometric Colour Calibration. There the parameter
`colour_index_stars` lets stars without a spectrum take part.

- [Flux Calibration](../processes/flux_calibration.md) needs the brightness of a star, not only its
  colour. It fits the same kind of curve to the difference between the flux from the spectrum and
  the one estimated from the black body and $G$. Without the relation it does not use these stars,
  nor one that is bluer or redder than the stars that made the relation.
- [Broadband Star Colour](../processes/broadband_star_colour.md) uses the relation in the same way. It
  can also estimate a temperature from the star's colour in the image itself, which is described
  there.

## Edge cases

- A colour index or a temperature that is not a finite number is refused by the conversions, and so
  is a temperature of 0 or below. A star
  without one of the three magnitudes has no reliable colour index.
- A temperature of 10700 K or more gives the colour index −0.12, one of 2570 K or less gives 4.86.
- The order in which the stars are given does not change the relation.
- A calibration that has started keeps its temperature scale, even if another table is imported
  meanwhile.

## Accuracy

- The formula and its inverse agree within $10^{-9}$ magnitudes (`tests/star_colour_test.cpp`).
- On made-up fields of black bodies, colour indices alone give the factors of the spectra within 0.5
  % and the true ones within 1 %. In a field reddened by 1.5 magnitudes at 550 nm the relation keeps
  the error below 1 %, less than black bodies alone
  (`tests/spectrophotometric_colour_calibration_test.cpp`). These are simulations; real stars
  scatter more.

The computation runs on the CPU only.

## Sources

- [S1] M. Montalto et al., "The all-sky PLATO input catalogue", A&A 653 (2021), A98, equation 4,
  [article at A&A][bp-rp]. Used for: the temperature from BP−RP between 0.5 and 4.
- [S2] M. Riello et al., "Gaia Early Data Release 3: Photometric content and validation", A&A 649
  (2021), A3, section 6, tables 2 and 3, section 9.4. Used for: the test of the colour index.
- [S3] A. F. Siegel, "Robust regression using repeated medians", Biometrika 69 (1982), 242-244. Used
  for: the repeated median that starts the fit of the relation.
- [S4] E. E. Mamajek, "A Modern Mean Dwarf Stellar Color and Effective Temperature Sequence",
  2022.04.16; M. J. Pecaut and E. E. Mamajek, ApJS 208 (2013), 9. Used for: the table that can be
  imported.

[bp-rp]: https://www.aanda.org/articles/aa/pdf/2021/09/aa40717-21.pdf#page=11
