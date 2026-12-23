<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Synthetic photometry

Used by: [Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Flux Calibration](../processes/flux_calibration.md),
[Broadband Star Colour](../processes/broadband_star_colour.md),
[Dual-Band Separation](../processes/dual_band_separation.md),
[Match Fields](../processes/field_match.md),
[Star colour temperature](star-colour-temperature.md),
[Flux scale](flux-scale.md)

If the spectrum of a star is known, and the curves of the filter and the sensor too, the brightness
the star must have in the image can be computed. The comparison of these computed signals with the
measured ones is what calibrates the colours and the flux of an image.

Where the curves come from is described in [Spectral curves](../procedures/spectral_curves.md),
where the spectra come from in [Star catalogue](../procedures/star_catalogue.md).

## Symbols

| Symbol | Meaning |
|---|---|
| $\lambda$ | wavelength in nanometres |
| $F(\lambda)$ | spectral flux density of the source per unit wavelength, in W m⁻² nm⁻¹ |
| $T(\lambda)$ | product of the transmissions of all filters of a channel, 0 to 1 |
| $Q(\lambda)$ | quantum efficiency of the sensor: share of the photons that become electrons |
| $R(\lambda)$ | response of the channel, $T(\lambda) \thinspace Q(\lambda)$ |
| $S$ | signal of the source in the channel |
| $H$ | $hc$ over 1 nm, the energy of a photon of 1 nm: $1.98645 \cdot 10^{-16}$ J (`photon_energy_nm`) |
| $\lambda_k$, $F_k$ | wavelengths of a sampled spectrum and its values there |
| $w_k$ | weight of sample $k$ in a channel |
| $T_K$ | temperature of a black body in kelvin |

## The signal of a channel

A CCD or CMOS sensor counts photons, not energy. A photon of red light carries less energy than one
of blue light, so the same energy brings more red photons. This is where the factor $\lambda$ comes
from:

$$
S = \frac{1}{H} \int F(\lambda) \thinspace T(\lambda) \thinspace Q(\lambda) \thinspace \lambda \thinspace d\lambda
$$

Code: `engine/src/spectra/synthetic_photometry.cpp`, function `synthetic_signal`.
Source: [S1], section 2.

$S$ is the number of electrons per second and square metre of aperture. The calibrations of colour
use only ratios of signals. There the constant, the aperture, the exposure and the brightness scale
of the spectrum drop out.

The engine can also compute the signal of a detector that measures energy, without $\lambda / H$.
The camera sensors of the processes above all count photons.

A curve is a list of points joined by straight lines, and 0 outside them. The integral runs over the
range where all curves are defined. Without a curve for the sensor, $Q$ is 1.

### How the integral is taken

Between two neighbouring points of all the curves every factor is a straight line, so the product is
a polynomial. Three well-chosen points per piece give the integral of a polynomial up to degree 5
exactly:

$$
\int_a^b g(\lambda) \thinspace d\lambda = (b - a) \sum_{j=1}^{3} c_j \thinspace g(a + (b - a) \thinspace t_j), \qquad
t = (0.11270, \thinspace 0.5, \thinspace 0.88730), \quad
c = \left(\frac{5}{18}, \frac{8}{18}, \frac{5}{18}\right)
$$

Code: `engine/src/spectra/synthetic_photometry.cpp`, function `integrate`;
`engine/src/spectra/curve_pieces.h`, constants `gauss_nodes` and `gauss_weights`.
Source: [S2], 25.4.29 and table 25.4.

Degree 5 is a spectrum, two filters, the sensor and $\lambda$. So no error is made with the curves
as they are given. With more than two filters in a row a small error remains.

## Sampled spectra

The spectra of Gaia DR3 have 343 values, from 336 to 1020 nm every 2 nm. Between them the spectrum
is taken as a straight line. The signal is then a weighted sum of the samples, with weights that
depend only on the camera:

$$
S = \sum_k w_k F_k, \qquad
w_k = \frac{1}{H} \int R(\lambda) \thinspace \lambda \thinspace \Lambda_k(\lambda) \thinspace d\lambda
$$

Code: `engine/src/spectra/synthetic_photometry.cpp`, type `SyntheticPhotometry`, its constructor for
the weights and function `signals` for the sum.
Starbench's derivation: from the formula for $S$ with $F(\lambda) = \sum_k F_k \Lambda_k(\lambda)$, the
straight lines between the samples.

$\Lambda_k$ is a triangle: 1 at $\lambda_k$, falling to 0 at the two neighbouring wavelengths. The
weights are computed once per camera, and each star costs only one sum per channel.

### What the sampling costs

A curved spectrum differs from the straight lines between its samples. The error grows with the
square of the step and with the change of the spectrum's slope across the band. For the integral of $F$
over a band from $a$ to $b$, sampled at the step $h$, it is $h^2 (F'(b) - F'(a)) / 12$ to leading order;
`tests/spectral_curves_test.cpp` checks this on a smooth spectrum. At 2 nm it is small:
for a black body of 5772 K, close to the Sun, from 400 to 700 nm the relative error is within
$5 \cdot 10^{-6}$ (`tests/spectral_curves_test.cpp`).

### Light outside the spectrum

A channel may let light through where the spectrum has no values, for instance beyond 1020 nm
without an infrared cut filter. That light is missing in the computed signal. How large the share
is, is measured on the response alone:

$$
q = 1 - \frac{\int_{\lambda_1}^{\lambda_n} R(\lambda) \thinspace d\lambda}{\int R(\lambda) \thinspace d\lambda}
$$

Code: `engine/src/spectra/synthetic_photometry.cpp`, type `SyntheticPhotometry`, its constructor;
function `uncovered_share` gives the result.
Starbench's derivation: from the formula for $S$ with a spectrum of equally many photons at every
wavelength, $F \propto 1/\lambda$, so that $\lambda$ cancels.

$\lambda_1$ and $\lambda_n$ are the first and the last wavelength of the spectrum.
Spectrophotometric Colour Calibration and Flux Calibration warn if $q$ is above 2 %. A filter that
lets nothing through outside 336 to 1020 nm cures it.

Where signals of stars are compared with those of a white reference, the white reference is cut to
the range of the spectra too, so that both miss the same light.

## Black bodies

A body that glows because it is hot has a spectrum that depends only on its temperature. Stars come
close to it, which is why a temperature is a useful stand-in where a star has no spectrum.

$$
B(\lambda, T_K) = \frac{c_1}{\lambda^5} \cdot \frac{1}{e^{c_2 / (\lambda T_K)} - 1}, \qquad
c_1 = 2 h c^2, \quad c_2 = \frac{h c}{k_B}
$$

Code: `engine/src/spectra/star_colour.cpp`, function `planck_radiance`;
`engine/src/spectra/curve.cpp`, function `black_body`.
Source: [S3].

$h$ is Planck's constant, $c$ the speed of light, $k_B$ Boltzmann's constant; $c_2$ is about
$1.4388 \cdot 10^7$ nm K. As a white reference the curve is scaled to 1 at 550 nm and given from 200 to 2500
nm every 2 nm, for temperatures from 1000 to 100000 K.

For the signals of stars that are taken as black bodies, Planck's law itself goes into the integral,
not samples of it. For this the pieces between the points of the curves are cut into parts of at
most 5 nm, each integrated with five points of the same family of rules ([S2], table 25.4; type
`BlackBodyPhotometry` in `engine/src/spectra/star_colour.cpp`). How fast a signal changes with the temperature follows
from

$$
\frac{\partial B}{\partial T_K} = \frac{B}{T_K} \cdot \frac{x}{1 - e^{-x}}, \qquad
x = \frac{c_2}{\lambda T_K}
$$

Code: `engine/src/spectra/star_colour.cpp`, function `planck_radiance_slope`.
Starbench's derivation: Planck's law differentiated with respect to the temperature.

## Flat spectra

Besides black bodies, three flat spectra can serve as white reference. What "flat" means depends on
what is counted:

| Curve | Constant | $F(\lambda)$ |
|---|---|---|
| `flat_energy` | energy per wavelength | constant |
| `flat_photons` | photons per wavelength | $\propto 1/\lambda$ |
| `flat_frequency` | energy per frequency, colour 0 in the AB system [S4] | $\propto 1/\lambda^2$ |

Code: `engine/src/spectra/curve.cpp`, function `flat_spectrum`.
Starbench's derivation: a photon has the energy $hc/\lambda$, so equally many photons carry an energy
proportional to $1/\lambda$; a step in frequency is $c/\lambda^2$ times a step in wavelength.

Which white reference to take for a broadband or a narrowband image is described in
[Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md).

## Edge cases

- A channel without any response where the spectra have values is refused, as is an empty filter
  curve or a channel with neither filter nor sensor.
- A spectrum with the wrong number of values, or with one that is not finite, is refused. Zero and
  negative values, which noise can bring into the spectrum of a faint star, are taken as they are.
- Where a curve jumps, the integral treats both sides separately; the jump itself has no width and
  adds nothing.
- A black body is computed from 500 to 1000000 K; other temperatures are refused.

## Accuracy

- For straight-line spectra the integral agrees with the exact value within a relative error of
  $10^{-13}$ (`tests/spectral_curves_test.cpp`).
- The signals of black bodies agree with an independent integration in steps of 0.01 nm within
  $10^{-9}$, from 1000 to 100000 K (`tests/star_colour_test.cpp`).

These are errors of the arithmetic. How well the curves describe the camera at hand is a much larger
question, which no test here answers.

The computation runs on the CPU only.

## Sources

- [S1] M. S. Bessell and S. Murphy, "Spectrophotometric libraries, revised photonic passbands, and
  zero points for UBVRI, Hipparcos, and Tycho photometry", Publications of the Astronomical Society
  of the Pacific 124 (2012), 140-157. Used for: the signal of a detector that counts photons.
- [S2] M. Abramowitz and I. A. Stegun, "Handbook of Mathematical Functions", National Bureau of
  Standards Applied Mathematics Series, U.S. Government Printing Office, 1964. Used for: the
  integration over the pieces.
- [S3] Planck's law, with the exact SI values of $h$, $c$ and $k_B$. Used for: black bodies.
- [S4] J. B. Oke and J. E. Gunn, "Secondary standard stars for absolute spectrophotometry",
  Astrophysical Journal 266 (1983), 713-717. Used for: the flat spectrum of the AB system.
