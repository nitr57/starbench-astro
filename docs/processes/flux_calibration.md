<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Flux Calibration

`flux_calibration` · Menu: Colour · Linear data: yes · GPU: CPU only

Flux Calibration measures on the stars of the image how much light a sample value stands for, and
writes it into the header. The image itself stays as it is, unless you ask for samples in physical
units.

## When to use it

- You want to know how bright your sky or a nebula is, in magnitudes per square arcsecond.
- You want to compare images of the same field from different telescopes, cameras, exposures or
  nights.
- You want to use an image as the reference of
  [Gradient Removal by Reference](reference_gradient_removal.md). If both images are calibrated, the
  scale between them can follow from the headers.
- The image must be linear and plate-solved. Run it after the colour calibration and before the
  stretch: a later step that changes what a sample stands for removes the result from the header.
- To make the colours right, use
  [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md) (SPCC). Flux
  Calibration does not balance the colours.

## In the program

It takes the same stars as Spectrophotometric Colour Calibration, measures them, computes what
each star's Gaia spectrum gives through the curves of your camera (described as in that
calibration; a one-channel image has its own filter, a curve or a narrowband line), and fits one
factor per channel: the janskys of a star whose samples sum to 1, as the mean flux density over
the channel's passband above the atmosphere. The header keeps it as an AB zero point with its
error (PHOTZP, or PHOTZP_R, PHOTZP_G and PHOTZP_B; a star's AB magnitude is the zero point minus
2.5 log10 of its summed samples), the pivot wavelength and passband of each channel, the
catalogue, and the pixel scale (FLUXPSCL); PHOTSYS = 'AB' and FLUXCAL = 'ABSOLUTE' say what
they are.

Describe the camera first, in the section **Camera**. If the header names the camera or the filters,
the window says what it suggests. The button **Take Suggestions** stays greyed out in this window, so
set the camera yourself. **Import Curve...** reads a curve of your own.

There is no preview and no adjustment layer, because every change would ask the star catalogue
again. After **Apply** the window shows for each channel the zero point with its error, the factor
in microjanskys and the pivot wavelength, then how many stars were used, rejected and left out, how
much they scatter, and the brightness of the sky. [Statistics](../procedures/statistics.md) shows
the brightness of the median later too, in the row **Median, mag/arcsec²**.

## Parameters

<!-- BEGIN GENERATED PARAMETERS flux_calibration -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Samples | `sample_scale` | | one of `keep`, `scale` | `keep` | | Keep: the samples stay as they are; only the header records the factors. Scale to Jy/arcsec^2: each channel is multiplied by its factor over the area of a pixel, so that the samples are surface brightness in janskys per square arcsecond; the header's zero points follow.<br>`keep` (Keep): Record the factors only.<br>`scale` (Scale to Jy/arcsec^2): Multiply the samples into surface brightness. |
| Kind of camera | `camera` | Camera | one of `not_known`, `colour`, `mono` | `not_known` | | What kind of camera took the image: not known (the ideal bands with a flat efficiency, a rough start), a colour camera (one-shot colour, described by its sensor), or a mono camera with red, green and blue filters. Set to `mono` by giving `sensor`, `filters`, `red_filter`, `green_filter`, `blue_filter`, `red_centre`, `red_width`, `green_centre`, `green_width`, `blue_centre` or `blue_width`, unless given.<br>`not_known` (Not known): The camera is not known: each channel takes the ideal band (blue 400 to 500 nm, green 500 to 600 nm, red 600 to 700 nm) with a flat efficiency, a rough start.<br>`colour` (Colour camera): A one-shot colour camera: its sensor stands for the curves of its red, green and blue pixels.<br>`mono` (Mono camera with filters): A mono camera that took red, green and blue through three filters: the sensor's efficiency and the filters' curves, or narrowband lines. |
| Sensor | `colour_sensor` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe flux_calibration` prints it | `ideal` | `camera` is `colour` | The colour camera's sensor, by maker and model: one choice for the curves of its red, green and blue pixels. The curves of a colour sensor are the response of its red, green and blue pixels as the makers of cameras with that sensor publish them: the colour filters of the pixels and the sensor's efficiency together, so no sensor curve is added. The collection does not say which glass was in front when they were measured; where a curve ends (many end at about 700 nm, where the published graph ends) it counts as 0 beyond, as if a UV/IR cut were in front. Your own camera's three curves, imported as NAME_red, NAME_green and NAME_blue, are listed as NAME under Imported. Used with Kind of camera: Colour camera. |
| Sensor | `sensor` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe flux_calibration` prints it | `flat_qe` | `camera` is `mono` | The quantum efficiency of the mono camera's sensor, by maker and model; Not known for a flat efficiency. Used with Kind of camera: Mono camera with filters. |
| Protective glass | `glass` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe flux_calibration` prints it | `none` | `camera` is `colour` or `mono` | The window in front of the sensor: clear (anti-reflection coated only, the usual window of cooled astronomy cameras), a UV/IR cut window (400 to 700 nm), or the built-in filter of a camera such as a DSLR, by maker and model. Used with Kind of camera: Colour camera and Mono camera with filters. |
| Filter in front | `front_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe flux_calibration` prints it | `none` | | A filter in front of the whole camera, such as a light pollution, dual-band or UV/IR cut filter, by maker and model; None for no such filter. It is multiplied into every channel's response. |
| Filters | `filters` | Camera | one of `curves`, `narrowband` | `curves` | `camera` is `mono` | How the mono camera's three filters are described: by their curves, or as narrowband lines by their centre and width. Used with Kind of camera: Mono camera with filters.<br>`curves` (Filter curves): A curve for each filter: those of a filter set, or imported ones.<br>`narrowband` (Narrowband lines): A rectangular band of a centre and width for each channel, such as SII, H-alpha and OIII. |
| Red filter | `red_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe flux_calibration` prints it | `ideal_red` | `filters` is `curves`, and `camera` is `mono` | The transmission of the red filter, by maker and model: the red filters of filter sets and imported curves, any other filter under Others. Used with Filters: Filter curves. |
| Green filter | `green_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe flux_calibration` prints it | `ideal_green` | `filters` is `curves`, and `camera` is `mono` | The transmission of the green filter, by maker and model: the green filters of filter sets and imported curves, any other filter under Other curves. Used with Filters: Filter curves. |
| Blue filter | `blue_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe flux_calibration` prints it | `ideal_blue` | `filters` is `curves`, and `camera` is `mono` | The transmission of the blue filter, by maker and model: the blue filters of filter sets and imported curves, any other filter under Others. Used with Filters: Filter curves. |
| Red centre | `red_centre` | Camera | real number from 300 to 1100 nm | `672.4` nm | `filters` is `narrowband`, and `camera` is `mono` | The centre of the red channel's narrowband filter (SII: 672.4 nm). Used with Filters: Narrowband lines. |
| Red width | `red_width` | Camera | real number from 1 to 50 nm | `7` nm | `filters` is `narrowband`, and `camera` is `mono` | The full width of the red channel's narrowband filter. Used with Filters: Narrowband lines. |
| Green centre | `green_centre` | Camera | real number from 300 to 1100 nm | `656.28` nm | `filters` is `narrowband`, and `camera` is `mono` | The centre of the green channel's narrowband filter (H-alpha: 656.28 nm). Used with Filters: Narrowband lines. |
| Green width | `green_width` | Camera | real number from 1 to 50 nm | `7` nm | `filters` is `narrowband`, and `camera` is `mono` | The full width of the green channel's narrowband filter. Used with Filters: Narrowband lines. |
| Blue centre | `blue_centre` | Camera | real number from 300 to 1100 nm | `500.68` nm | `filters` is `narrowband`, and `camera` is `mono` | The centre of the blue channel's narrowband filter (OIII: 500.68 nm). Used with Filters: Narrowband lines. |
| Blue width | `blue_width` | Camera | real number from 1 to 50 nm | `7` nm | `filters` is `narrowband`, and `camera` is `mono` | The full width of the blue channel's narrowband filter. Used with Filters: Narrowband lines. |
| Filter (one channel) | `filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe flux_calibration` prints it | `ideal_luminance` | `filters` is `curves`, and `camera` is `mono` | The filter of a one-channel image from a mono camera, by maker and model: broadband and narrowband filters of the collections and imported curves. Used with Kind of camera: Mono camera with filters and Filters: Filter curves, for an image of one channel; a colour image takes Red, Green and Blue filter. |
| Line centre (one channel) | `line_centre` | Camera | real number from 300 to 1100 nm | `656.28` nm | `filters` is `narrowband`, and `camera` is `mono` | The centre of the narrowband filter of a one-channel image (H-alpha: 656.28 nm). Used with Filters: Narrowband lines, for an image of one channel. |
| Line width (one channel) | `line_width` | Camera | real number from 1 to 50 nm | `7` nm | `filters` is `narrowband`, and `camera` is `mono` | The full width of the narrowband filter of a one-channel image. Used with Filters: Narrowband lines, for an image of one channel. |
| Catalogue stars | `star_limit` | Stars | one of `automatic`, `magnitude` | `automatic` | | Which stars of the field are asked for: automatically the brightest down to G = 15, where the catalogue's spectra end, or down to a brighter magnitude limit. Automatically, a catalogue that ends sooner, such as a local catalogue offline, gives the stars it holds, and a warning says how deep they go.<br>`automatic` (Automatic): The brightest stars with a spectrum, down to G = 15 or as deep as the catalogue goes, at most Most stars.<br>`magnitude` (Magnitude limit): The stars down to the magnitude limit, at most Most stars. |
| Magnitude limit | `magnitude_limit` | Stars | real number from 6 to 15 mag | `13` mag | `star_limit` is `magnitude` | The faintest stars asked for, in Gaia's G magnitude. A brighter limit asks for fewer stars and spectra. Used with Catalogue stars: Magnitude limit. |
| Use stars without a spectrum | `colour_index_stars` | Stars | `true` or `false` | `true` | | On: catalogue stars without a spectrum take part too, through their G magnitude and colour BP - RP, tied to the light of the field's stars with a spectrum of the same colour (at least 20 of them); they count less. Off: only stars with a spectrum. |
| Solve first if the image has no solution | `solve_first` | Stars | `true` or `false` | `false` | | On: an image without an astrometric solution is plate solved first, from the position and scale in its header, and the solution is written into its header keywords. Off: such an image is refused. |
| Measurement | `measurement` | Fine tuning | one of `fit`, `given` | `fit` | | Fit: the factors are measured on the stars of the catalogue. Given: the factors in Measured scale are recorded as they are, without the catalogue; the history stores a calibration this way.<br>`fit` (Fit to the stars): Ask the catalogue and measure.<br>`given` (Given): Record Measured scale. |
| Measured scale | `measured_scale` | Fine tuning | text of at most 4000 bytes | empty | `measurement` is `given` | What a measurement found, as a step stores it: per channel a line 'channel', its AB zero point, its error (magnitudes), its pivot wavelength (nm) and its passband; then the pixel scale (arcseconds) at which it holds. Used with Measurement: Given. |
| Most stars | `most_stars` | Fine tuning | whole number from 20 to 5000 | `600` | `measurement` is `fit` | The most catalogue stars asked for, the brightest in the image. More stars take longer to fetch the first time. |
| Rejection | `rejection` | Fine tuning | real number from 2 to 10 | `4.685` | `measurement` is `fit` | How far from the fit, in robust standard deviations, a star may lie before it is rejected (variable stars, wrong matches, a neighbour the photometry missed). |
| Fewest stars | `fewest_stars` | Fine tuning | whole number from 5 to 1000 | `10` | `measurement` is `fit` | The measurement refuses with fewer stars used in a channel than this. |
| Largest factor error | `largest_factor_error` | Fine tuning | real number from 0.1 to 100 % | `5` % | `measurement` is `fit` | The measurement refuses when a factor is less certain than this. |
| Largest slope | `largest_slope` | Fine tuning | real number from 1.02 to 10 | `1.2` | `measurement` is `fit` | The measured light must grow with the expected light at a slope between the inverse of this and this (in logarithms); otherwise the image is not linear and the measurement refuses. |
| Lowest signal to noise | `lowest_signal_to_noise` | Fine tuning | real number from 0 to 1000 | `10` | `measurement` is `fit` | Stars measured with a lower signal to noise ratio in any channel are left out. |
| Aperture correction | `aperture_correction` | Fine tuning | `true` or `false` | `true` | `measurement` is `fit` | On: the light outside the aperture is measured on the brightest single stars with twice the aperture radius, up to 5 FWHM, and added. Off: the light in the aperture counts as all of it. |
| Saturation level | `saturation_level` | Fine tuning | real number from 0 to 1 | `0` | | A star with a sample at or above this level in its aperture counts as saturated and is left out. 0 recognises saturated stars by their flat top alone. |
| Search radius | `search_radius` | Fine tuning | real number from 0.5 to 50 px | `3` px | | How far from where the solution puts a catalogue star the star found in the image may lie. |
| Aperture | `aperture` | Fine tuning | real number from 1 to 5 FWHM | `2` FWHM | | The radius of the circle in which a star's light is summed, in FWHMs of the stars. 2 holds nearly all of it. |

<!-- END GENERATED PARAMETERS flux_calibration -->

The factors hold for the curves you choose. With **Not known** in **Kind of camera**, ideal bands
take the place of your filters, and the result is a rough start. With **Mono camera with
filters**, a colour image takes the three filters; an image of one channel takes **Filter (one
channel)** or, with **Narrowband lines**, **Line centre (one channel)** and **Line width (one
channel)**. For a single channel of a colour camera choose **Mono camera
with filters** and the curve of that channel.

**Samples**: with **Keep**, only the header is written, which is enough for most purposes. Take
**Scale to Jy/arcsec^2** to put images of different cameras together. The values become very small,
about 0.00001 for a dark sky, and a flat spectrum in frequency becomes grey. The
stretches that find their settings from the median of the image still work.

## Method

1. The [star catalogue](../procedures/star_catalogue.md) gives the brightest stars in the field, and
   the astrometric solution says where they lie in the image.

   Code: `engine/src/processes/calibration_stars.cpp`, function `gather_calibration_stars`.

2. The light of each star is summed in a circle, without the sky around it, as described in
   [Aperture photometry](../methods/aperture-photometry.md). What the circle misses is measured on
   bright single stars and added.

   Code: `engine/src/spectra/flux_scale.cpp`, functions `measure_flux_scale` and
   `aperture_correction`.

3. For each star, the light it should give in the channel is computed from its spectrum and the
   curves of filter and sensor. For a star without a spectrum it is estimated from its brightness
   and colour.

   Code: `engine/src/spectra/flux_scale.cpp`, function `measure_flux_scale`.

4. The ratio of the two must be the same for all stars. A robust fit finds it; stars that do not
   agree, such as variable stars, are rejected. A second fit tests that the image is linear.

   Code: `engine/src/spectra/flux_scale.cpp`, function `measure_flux_scale`.

5. The result is written into the header, and the samples are scaled if you asked for it.

   Code: `engine/src/processes/flux_calibration.cpp`, functions `compute` and `scale_samples`;
   `engine/src/spectra/flux_scale.cpp`, function `write_flux_scale`.

**The process.** As SPCC, it settles: Measurement Fit asks the catalogue (`asks_catalogue`),
and `settle_with_catalogue` turns it into Measurement Given with the result in the text parameter
Measured scale (`flux_scale_text`: per channel "channel ZP error pivot_nm passband", then
"pixel_scale s"), which `compute` writes into the header without the catalogue; the history keeps
that step, so undo, redo and replay need neither the catalogue nor the curves (a curve removed
since is no longer read). A process icon keeps Fit and measures anew.

## Mathematics

What the zero point, the pivot wavelength and the brightness of the sky mean, how samples become
janskys per square arcsecond, and which keywords hold all this is on the page
[Flux scale](../methods/flux-scale.md) [S1] [S2] [S3] [S4] [S5].

| Symbol | Meaning |
|---|---|
| $i$; $q$ | a star; a channel, left out where all channels are treated alike |
| $M$, $\delta$ | light of the star in the circle, sky subtracted, in sample units; its uncertainty |
| $A$, $\delta_A$ | aperture correction and its standard error |
| $f$, $\sigma_f$ | expected mean flux density of the star in the channel, in janskys; uncertainty of $\ln f$ |
| $G$, $x$ | Gaia's G magnitude and colour index BP − RP of the star |
| $T$ | temperature of a black body of that colour |
| $B(T)$, $B_0(T)$ | signal of the black body in the channel, and in a flat band over the range of the spectra |
| $d(x)$ | relation of the field between the flux and the estimate from the black body |
| $\sigma_i$ | uncertainty of a star in the fit |
| $a$, $\sigma_a$ | intercept of the fitted line and its standard error |
| $E$, $Z$ | factor in janskys per unit of the summed samples, and AB zero point |
| $r$ | radius of the circle in units of the stars' FWHM (`aperture`) |

### The expected light

On the grid of the Gaia spectra (336 to 1020 nm, 2 nm) the integral is the sum of the weights of
`SyntheticPhotometry` (the response times lambda over hc times the interpolation function of each
sample) over the star's fluxes, S; the same sum over the spectrum of AB magnitude 0, F_lambda = 3631
Jy c / lambda^2, gives S_AB, and <f_nu> = 3631 Jy S / S_AB. This is $f$ for a star with a spectrum,
with $\sigma_f = 0$. [Synthetic photometry](../methods/synthetic-photometry.md) derives the weights.
If more than 2 % of a channel lies outside the spectra, a warning says so.

A star without a spectrum has only $G$ and $x$. The stars that have both show how the one leads to
the other:

$$
d_i = \ln f_i + 0.4 \ln 10 \thinspace G_i - \ln \frac{B(T_i)}{B_0(T_i)}
$$

$$
f = 10^{-0.4 \thinspace G} \cdot \frac{B(T)}{B_0(T)} \cdot e^{d(x)}
$$

Code: `engine/src/spectra/flux_scale.cpp`, function `measure_flux_scale`.
Starbench's choice for $d$: $B_0$ stands in for the band of G, and what that leaves out is a smooth
function of the colour and goes into $d$. Starbench's derivation for $f$: the first formula solved
for it.

$T$ and the smooth curve $d(x)$ through the $d_i$, for which at least 20 stars are needed, are
described in [Star colour temperature](../methods/star-colour-temperature.md). $\sigma_f$ is the
scatter of the stars around the curve, at least 0.01. For a star bluer or redder than the stars that
made the curve, it is at least the typical size of the $d_i$ themselves, so that such a star counts
for almost nothing.

Stars whose BP and RP disagree with G (`bp_rp_excess`) are left out; with no relation, so are all
stars without a spectrum. No passband of G is needed, which Starbench does not have.

### The light outside the circle

The circle loses the same share of every star. On bright single stars the light is measured again in
a circle of $\min(5, 2r)$ FWHM, with the ring for the sky outside it:

$$
A = \mathrm{med}_i \frac{\sum_q M_{i,q}^{\text{large}}}{\sum_q M_{i,q}}, \qquad
\delta_A = \sqrt{\frac{\pi}{2}} \cdot \frac{1.4826 \thinspace \mathrm{MAD}}{\sqrt{n}}
$$

Code: `engine/src/spectra/flux_scale.cpp`, function `aperture_correction`.
Starbench's choice: all channels together, since the shape of a star differs little between them and
the noise of the ratio becomes smaller; $\delta_A$ is the standard error of a
[median](../methods/robust-statistics.md#error-of-a-median).

MAD is the median absolute deviation of the $n$ ratios from $A$. A star takes part if it is clean in
both circles, has a signal to noise ratio of at least 30 in the large one, and has no other
catalogue star within the large circle and one FWHM more. The correction is used only if $A - 1$ is
more than $3 \thinspace \delta_A$; otherwise $A = 1$ and $\delta_A = 0$. The same holds with fewer
than 5 such stars, with a warning, and with **Aperture correction** off. Above 1.3 a warning points
to wide wings or an uneven background.

### The factor

If the image is linear, $A M$ is proportional to $f$. In logarithms this is a line of slope 1:

$$
\ln (A M_i) = a + \ln f_i, \qquad
\sigma_i^2 = \left(\frac{\delta_i}{M_i}\right)^2 + \sigma_{f,i}^2
$$

$$
E = e^{-a}, \qquad Z = 8.9001 - 2.5 \log_{10} E, \qquad
\sigma_Z = \frac{2.5}{\ln 10} \sqrt{\sigma_a^2 + (\delta_A / A)^2}
$$

Code: `engine/src/spectra/flux_scale.cpp`, function `measure_flux_scale`.
Source: [S4] for the zero point, [S1] and [S2] for the constant 8.9001, which is magnitude 0 at 3631
Jy; the rest is Starbench's derivation: $E = f / (A M)$, and the error
of a logarithm is the relative error.

The line and its error are found by the [robust line
fit](../methods/robust-line-fit.md#with-an-error-for-each-point), in which `rejection` says from how
many standard deviations on a star no longer counts. The Gaia DR3 catalogue as Starbench stores it
has no variability flag (`phot_variable_flag`), so variables are rejected by the fit, not left out
beforehand.

### Is the image linear?

The same fit with a free slope $b$ must give a slope near 1. A stretch lifts faint stars more than
bright ones, and $b$ falls well below 1. With $b_{\max}$ = `largest_slope` the process demands

$$
\frac{1}{b_{\max}} \le b \le b_{\max}
$$

Code: `engine/src/spectra/flux_scale.cpp`, function `measure_flux_scale`.
Starbench's choice: a stretch gives a slope well below 1; for the value of the bound the
code gives no reason.

Within them, it warns if $\lvert \ln b \rvert > 0.05$. If the stars span too small a range of
brightness for a slope, it warns and does not test. In a linear image with clipped bright stars, the
clipped stars are to be caught earlier, as
[saturated](../methods/aperture-photometry.md#which-stars-are-left-out). If some slip through, they
can bend the line, and the message names clipping too.

## Edge cases, NaN and colour

- NaN stays NaN, and nothing is clipped, also when the samples are scaled. A star with a NaN in its
  circle is left out.
- Images of one or three channels are measured, others refused. **Colour camera** is refused for an
  image of one channel.
- Left out are, besides the stars without a spectrum named above, stars that were not found, lie at
  the edge, are saturated or blended, or have in a channel no light above the sky or a signal to
  noise ratio below `lowest_signal_to_noise`.
- A star without a spectrum that is bluer or redder than the stars that made the relation has almost
  no weight in the factor. It still counts as used, in the window and for `fewest_stars`. If most of
  the stars used are without a spectrum, turn off **Use stars without a spectrum** and see whether
  enough stars remain and the zero points stay.
- The process stops if there is no astrometric solution (with **Solve first**: if solving fails), if
  the catalogue cannot give the stars or a chosen curve is missing, if fewer than `fewest_stars`
  stars are left in a channel, if more than half of the stars disagree, if the image is not linear,
  or if the root in $\sigma_Z$ is above `largest_factor_error`, which is in percent.
- A background that was subtracted before does not change the factor, since the sky is measured
  around each star. But the brightness of the sky can no longer be read. It is given only if the
  median lies more than 3 noise widths above 0; otherwise a warning says so. A constant that was
  added to the image is taken for sky.
- Exposure, aperture, optics, gain and the air of the night are all in the factor. So no keyword has
  to be right for it, and it holds for this image only. Starbench divides by none of them, since a
  keyword can be missing or wrong. It is one number per channel and does not
  correct an extinction that changes across a wide field.
- Narrowband: the factor holds for light spread over the band, such as that of the stars. For a
  filter with a flat top and an emission line on that top, the flux of the line is about $E$ times
  the summed samples times the width of the band in frequency,
  $c \thinspace \Delta\lambda / \lambda_p^2$, with the speed of light $c$, the width $\Delta\lambda$
  and the pivot wavelength $\lambda_p$. This is a relation for the reader; no code computes it. It
  follows from the mean flux density of [Flux scale](../methods/flux-scale.md#the-unit), in which a
  line counts with its flux divided by that width. The help of the process gives it in words, for
  the effective width of any band.
- Colour camera: after debayering, each channel counts as the pixels of its colour do. A debayering
  that mixes the channels makes the factors hold for the mixed response.
- If the solution of the image has another pixel scale than a given **Measured scale**, the zero
  points are moved to it.
- Which later steps keep the keywords, and what a resample does to them, is on the page
  [Flux scale](../methods/flux-scale.md#when-the-scale-is-removed). Undo brings removed keywords
  back.

**Limits.** Gaia's XP spectra hold their absolute flux to about 1 to 2 % above 400 nm, with
systematic errors below 400 nm and for stars brighter than G 12 (Montegriffo et al. 2023); a
band in the near ultraviolet or a field of only bright stars inherits them, and the stated error
(the fit's) does not include them. A non-flat field, a residual gradient or vignetting not
flattened changes the stars' signals across the image and widens the scatter; the factor is the
field's average.

**Accuracy.** `tests/flux_calibration_test.cpp` makes images of a known sky through four
instruments. The zero points come out within 0.01 magnitudes. With saturated, blended and variable
stars, with a tenth of the light in a halo, or with half of the stars without a spectrum, they stay
within 0.015. Without the aperture correction, the halo moves the zero point by more than 0.02. With
the samples scaled, each instrument shows the true brightness of the sky within 2 %. These are
simulations; on a real image the curves of the camera and the limits above count for more.

## GPU

<!-- BEGIN GENERATED GPU flux_calibration -->

The process runs on the CPU only.

<!-- END GENERATED GPU flux_calibration -->

## From the command line and Python

- `starbench-cli apply flux_calibration input.xisf output.xisf --camera mono --filter ideal_green`;
  `starbench-cli curves` lists the names of the curves. See [Command line](../cli.md).
- `starbench.calibrate_flux(image)` measures, writes the header and returns the zero points, the
  stars and the warnings. With `apply=False` it only measures. `starbench.read_flux_scale(image)`
  reads the header. See [Python](../python.md).

## Sources

- [S1] J. B. Oke and J. E. Gunn, "Secondary standard stars for absolute spectrophotometry", ApJ 266
  (1983), 713, doi:10.1086/160817. Used for: the AB system.
- [S2] M. S. Bessell and S. Murphy, "Spectrophotometric libraries, revised photonic passbands, and
  zero points for UBVRI, Hipparcos, and Tycho photometry", PASP 124 (2012), 140,
  doi:10.1086/664083, equation 2. Used for: synthetic AB magnitudes in photon counts.
- [S3] A. T. Tokunaga and W. D. Vacca, "The Mauna Kea Observatories near-infrared filter set. III.
  Isophotal wavelengths and absolute calibration", PASP 117 (2005), 421, doi:10.1086/429382,
  equation A11. Used for: the pivot wavelength.
- [S4] ESO, "Science Data Products Standard", ESO-044286 version 8, 2022-03-15,
  <https://www.eso.org/sci/observing/phase3/p3sdpstd.pdf>. Used for: the zero point and `PHOTZP`,
  `PHOTZPER`, `PHOTSYS`, `FLUXCAL`, `BUNIT`.
- [S5] STScI, ACS "Zeropoints",
  <https://www.stsci.edu/hst/instrumentation/acs/data-analysis/zeropoints>, and the WFC3 Data
  Handbook, section 9.1. Used for: `PHOTPLAM` and `PHOTMODE`.
- P. Montegriffo et al., "Gaia Data Release 3: External calibration of BP/RP low-resolution
  spectroscopic data", A&A 674 (2023), A3, doi:10.1051/0004-6361/202243880, and Gaia
  Collaboration, P. Montegriffo et al., "Gaia Data Release 3: The Galaxy in your preferred
  colours: Synthetic photometry from Gaia low-resolution spectra", A&A 674 (2023), A33,
  doi:10.1051/0004-6361/202243709: the accuracy of the XP spectra's absolute fluxes.
- Read as well, nothing taken: Pleiades Astrophoto,
  PixInsight forum, thread "The New MultiscaleGradientCorrection Tool", posts by V. Peris
  (2024-11-30) and J. Conejero (2024-12-05),
  https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/.
- Read, nothing taken: Siril (free-astro team, GPL-3.0-or-later,
  https://gitlab.com/free-astro/siril), `src/algos/spcc.c`, `src/algos/photometric_cc.c` and
  `src/io/fits_keywords.c`; Seti Astro Suite Pro (Franklin Marek,
  GPL-3.0, https://github.com/setiastro/setiastrosuitepro), `src/setiastro/saspro/sfcc.py`.

## See also

- [Flux scale](../methods/flux-scale.md), what the keywords mean and how long they hold
- [Synthetic photometry](../methods/synthetic-photometry.md), from a spectrum to a signal
- [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md), for the colours
- [Plate Solve](../procedures/plate_solve.md), for the solution that has to be there first
