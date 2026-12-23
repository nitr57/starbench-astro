<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Flux scale

Used by: [Flux Calibration](../processes/flux_calibration.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Statistics](../procedures/statistics.md),
[Astronomy tools](../procedures/astronomy_tools.md); for what becomes of the scale and its keywords
also [Crop](../processes/crop.md), [Resample](../processes/resample.md),
[Image Header](../processes/image_header.md),
[Green Noise Removal (Siril)](../processes/siril_green_noise_removal.md),
[Unclip Stars (Siril)](../processes/siril_unclip_stars.md)

The numbers in an image have no unit: how much light a value of 0.01 stands for depends on the
telescope, the exposure, the sensor and the air. The flux scale is a set of header keywords that
says it, so that brightnesses on the sky can be read from the image and images of different cameras
can be compared.

This page describes what the keywords mean and how long they hold. How the scale is found from the
stars of the field is described in [Flux Calibration](../processes/flux_calibration.md).

## Symbols

| Symbol | Meaning |
|---|---|
| $R(\lambda)$, $R(\nu)$ | response of the channel, filters times sensor, over the wavelength $\lambda$ or the frequency $\nu$ |
| $F_\lambda$, $f_\nu$ | flux density of the source per unit wavelength and per unit frequency |
| $\langle f_\nu \rangle$ | mean of $f_\nu$ over the channel, in janskys; 1 Jy is $10^{-26}$ W m⁻² Hz⁻¹ |
| $c$ | speed of light |
| $m$ | AB magnitude |
| $M$ | sum of the samples of a star above the background |
| $Z$ | zero point of the channel (`PHOTZP`) |
| $E$ | factor of the channel, janskys per unit of the summed samples |
| $S$, $S_{AB}$ | computed signal of a star and of a source of AB magnitude 0 |
| $w_k$, $\lambda_k$ | weights and wavelengths of the [synthetic photometry](synthetic-photometry.md#sampled-spectra) |
| $\lambda_p$ | pivot wavelength of the channel |
| $v$ | sample |
| $s$ | pixel scale in arcseconds per pixel |
| $s_0$ | pixel scale at which the zero points in the header hold (`FLUXPSCL`) |
| $\mu$ | surface brightness in magnitudes per square arcsecond |

## The unit

A filter lets a range of wavelengths through, and one number has to stand for the light in it. The
AB system takes the mean of the flux density per frequency, weighted as the sensor weights it, by
photons:

$$
\langle f_\nu \rangle = \frac{\int f_\nu \thinspace R \thinspace d\nu / \nu}{\int R \thinspace d\nu / \nu}
= \frac{1}{c} \cdot \frac{\int F_\lambda \thinspace R \thinspace \lambda \thinspace d\lambda}{\int R \thinspace d\lambda / \lambda}
$$

Code: `engine/src/spectra/flux_scale.cpp`, function `measure_flux_scale`.
Source: [S2], equation 2.

The response stands above and below the line, so only its form counts, not its height. The code
computes the mean with the [weights of the synthetic
photometry](synthetic-photometry.md#sampled-spectra), as a ratio to a source of AB magnitude 0:

$$
\langle f_\nu \rangle = 3631 \thinspace \mathrm{Jy} \cdot \frac{S}{S_{AB}}, \qquad
F_{\lambda, AB} = \frac{3631 \thinspace \mathrm{Jy} \cdot c}{\lambda^2}
$$

Code: `engine/src/spectra/flux_scale.cpp`, function `measure_flux_scale`.
Starbench's derivation: from the formula before; for a source with the same $f_\nu$ everywhere the mean is
that $f_\nu$, and $F_\lambda = f_\nu c / \lambda^2$.

Light outside the range of the spectra is missing in both signals alike.

### Magnitudes and the zero point

$$
m = -2.5 \log_{10} \frac{\langle f_\nu \rangle}{3631 \thinspace \mathrm{Jy}}
= 8.9001 - 2.5 \log_{10} \frac{\langle f_\nu \rangle}{1 \thinspace \mathrm{Jy}}
$$

Code: `engine/include/starbench/flux_scale.h`, constants `ab_zero_flux_jansky` and
`ab_magnitude_of_jansky`.
Source: [S1]; [S2].

The zero point $Z$ is the magnitude of a star whose samples add up to 1. For any other star:

$$
m = Z - 2.5 \log_{10} M
$$

Code: `engine/src/spectra/flux_scale.cpp`, functions `measure_flux_scale` and `write_flux_scale`.
Source: [S4], section 5.5.

The same as a factor that turns summed samples into janskys:

$$
E = 3631 \cdot 10^{-0.4 \thinspace Z}, \qquad \langle f_\nu \rangle = E M
$$

Code: `engine/src/spectra/flux_scale.cpp`, type `FluxChannelScale`, function `factor`.
Starbench's derivation: from the two formulas for $m$.

Exposure time, aperture, transmission, gain and the extinction of the air are all in $Z$. Nothing is
divided out, so no keyword of the header has to be right for it, and $Z$ holds for this image only.

### The pivot wavelength

One wavelength says where a channel lies. The pivot wavelength is the one at which the mean of
$f_\nu$ and the mean of $F_\lambda$ belong together:

$$
\lambda_p = \sqrt{\frac{\int R \thinspace \lambda \thinspace d\lambda}{\int R \thinspace d\lambda / \lambda}}
= \sqrt{\frac{\sum_k w_k}{\sum_k w_k / \lambda_k^2}}
$$

Code: `engine/src/spectra/flux_scale.cpp`, function `measure_flux_scale`.
Source: [S3], equation A11, through the weights of the synthetic photometry.

## The brightness of the sky

A nebula or the sky has no sum over a star. What can be said is how much light comes from each
square arcsecond:

$$
\mu = Z - 2.5 \log_{10} \frac{v}{s^2}
$$

Code: `engine/src/spectra/flux_scale.cpp`, function `surface_brightness`.
Starbench's derivation: a pixel covers $s^2$ square arcseconds, so $v / s^2$ is the sum of the samples over
one square arcsecond, put into the formula for $m$.

Statistics shows it for the median of an image with a flux scale. It includes everything that is in
the sample: a pedestal that was added, or a background that was subtracted before, makes the number
wrong.

### Samples in janskys

Flux Calibration can also scale the samples themselves, to janskys per square arcsecond:

$$
v' = v \cdot \frac{E}{s^2}, \qquad Z' = 8.9001 - 2.5 \log_{10} s^2
$$

Code: `engine/src/processes/flux_calibration.cpp`, function `scale_samples`.
Starbench's derivation: from the formulas for $E$ and $\mu$; the new zero point follows because the sum of
the new samples times $s^2$ is in janskys.

Take this if images of different cameras are to be put together. For everything else the keywords
are enough, and the samples stay as they are.

## The keywords

| Mono image | Colour image | Content | From |
|---|---|---|---|
| `PHOTZP` | `PHOTZP_R`, `PHOTZP_G`, `PHOTZP_B` | $Z$ in magnitudes | [S4]; the names with a letter are Starbench's |
| `PHOTZPER` | `PHZPER_R`, `PHZPER_G`, `PHZPER_B` | standard error of $Z$ | as above |
| `PHOTPLAM` | `PHPLAM_R`, `PHPLAM_G`, `PHPLAM_B` | $\lambda_p$ in ångströms, rounded to 0.01 | [S5]; as above |
| `PHOTMODE` | `PHMODE_R`, `PHMODE_G`, `PHMODE_B` | the curves of the channel | [S5]; as above |
| `PHOTSYS` | the same | `AB` | [S4] |
| `FLUXCAL` | the same | `ABSOLUTE` | [S4] |
| `FLUXCAT` | the same | catalogue of the stars | Starbench |
| `FLUXPSCL` | the same | $s_0$ in arcseconds | Starbench |
| `BUNIT` | the same | `Jy/arcsec**2`, only if the samples were scaled | [S4] |

Writing a new scale first removes the keywords of an earlier one.

## When the image is resampled

A resampled image has more or fewer pixels for the same sky. Its samples keep their height, so the
sum over a star changes with the number of pixels. The zero point has to follow:

$$
Z_s = Z + 5 \log_{10} \frac{s_0}{s}
$$

Code: `engine/src/spectra/flux_scale.cpp`, functions `rescale_flux_scale` and `read_flux_scale`.
Starbench's derivation: $\mu$ stays the same when $s_0$ becomes $s$, so
$Z + 2.5 \log_{10} s_0^2 = Z_s + 2.5 \log_{10} s^2$.

Crop, Rotate, Resample, Reproject to Sky Grid and Star Alignment write $Z_s$ and $s$ into the header in place of $Z$
and $s_0$ whenever the size of the pixels changes, for every channel, with or without an astrometric
solution. The formula for $m$ then holds for the file by itself. Where the pixels of the result are
not square, $s$ is the side of a square of the same area. The errors of the zero points stay.

Whoever reads the keywords still compares `FLUXPSCL` with the scale of the
[astrometric solution](world-coordinates.md#scale-rotation-and-field) and corrects by the same
formula if the two differ by more than a millionth. So files are read rightly in which the keywords
did not follow: those that earlier versions of Starbench resampled, images whose only pixel layer was
scaled by a layer transform, and files resampled by a program that moves the solution alone. An image
without a solution is read with the scale written in the header.

## When the scale is removed

The keywords hold as long as one unit of the samples stands for the same light. Each process says
whether that is so after it (`keeps_flux_scale`), and if not, the keywords are removed from its
result. A process that says nothing counts as one that does not keep the scale, scripts included.

| Keeps the scale | |
|---|---|
| moves pixels | Crop, Rotate, Resample, Reproject to Sky Grid |
| removes a gradient or a disturbance | Gradient Removal, Gradient Removal by Reference, Halo Removal, Line Pattern Removal |
| blurs, sharpens or denoises | Gaussian Blur, Unsharp Mask, Wavelet Sharpening, Wavelet Noise Reduction, Multiscale Detail |
| writes it | Flux Calibration |
| keeps it with some settings only | Convolution: with *Keep brightness*, for a matrix or a kernel image also with the result *As computed*, and for a matrix only if its weights do not add up to about 0; Faint Stars: with the amount 1 and the result *Image*, which leaves the image as it is |

The same holds for the bridges to other programs for these tasks: background extraction, noise
reduction, deconvolution and star removal.

Every other process that changes samples removes it: stretches, curves, colour calibrations, LRGB
Combination, Add Narrowband. Image Header, which changes no sample, and the processes that make a
selection leave it alone; a step of Image Header that
[changes a part of the keywords](../processes/image_header.md#edge-cases-nan-and-colour) gives a
warning. Of the [astronomy tools](../procedures/astronomy_tools.md), HDR Composition,
Narrowband Studio, Split Stack and Comet Stacking remove it from their results too. So do
[Integration](../procedures/integration.md) and [Drizzle Integration](../procedures/drizzle_integration.md),
whose result starts from the header of one frame: its zero points hold for that frame, not for the
stack. The report says so. Calibrate the stack instead.

A document and the command line say so when a step has removed the scale, and Python's
`starbench.apply` gives a `UserWarning`. Undo brings the keywords back with the step. In a document the scale
also goes when an adjustment layer of a process that does not keep it is added or changed, because
what is shown then runs through that process.

The opacity and the blend mode of layers, and further pixel layers, are not followed. After mixing
layers, do not rely on the scale.

## Edge cases

- A colour image needs all three zero points; if one is missing, the image counts as not calibrated.
  Images with another number of channels than one or three have no flux scale.
- A sample at or below 0 has no surface brightness; the logarithm does not exist.
- A `BUNIT` with another unit is left as it is when the scale is removed.
- In a FITS file of 16-bit integers the samples are stored times 65535. A program that takes the
  stored numbers has to add 12.04 to the zero points. Starbench reads its own files back correctly
  and does not write this number.

## Accuracy

On made-up images of a known sky, seen by four different instruments, the zero points come out
within 0.01 magnitudes and the brightness of the sky within 0.02. A resampled image gives the same
surface brightness within 0.01, and its zero point follows the formula within $10^{-6}$. Through
FITS and XISF the zero points survive within $10^{-9}$ (`tests/flux_calibration_test.cpp`). These
are simulations. On a real image the curves of filter and sensor limit the result.

The computation runs on the CPU only.

## Sources

- [S1] J. B. Oke and J. E. Gunn, "Secondary standard stars for absolute spectrophotometry", ApJ 266
  (1983), 713. Used for: the AB system.
- [S2] M. S. Bessell and S. Murphy, "Spectrophotometric libraries, revised photonic passbands, and
  zero points for UBVRI, Hipparcos, and Tycho photometry", PASP 124 (2012), 140. Used for: the mean
  flux density of a channel in photon counts.
- [S3] A. T. Tokunaga and W. D. Vacca, "The Mauna Kea Observatories near-infrared filter set. III.
  Isophotal wavelengths and absolute calibration", PASP 117 (2005), 421. Used for: the pivot
  wavelength.
- [S4] ESO, "Science Data Products Standard", ESO-044286 version 8, 2022-03-15,
  <https://www.eso.org/sci/observing/phase3/p3sdpstd.pdf>. Used for: the zero point and the keywords
  `PHOTZP`, `PHOTZPER`, `PHOTSYS`, `FLUXCAL` and `BUNIT`.
- [S5] STScI, ACS "Zeropoints",
  <https://www.stsci.edu/hst/instrumentation/acs/data-analysis/zeropoints>, and the WFC3 Data
  Handbook, section 9.1. Used for: the keywords `PHOTPLAM` and `PHOTMODE`.
