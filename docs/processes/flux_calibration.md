<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Flux Calibration

This page holds text moved from the former documentation and is not rewritten yet.

`flux_calibration` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1938-1973 -->

Process › Colour › Flux Calibration measures how much light one unit of a linear, plate-solved
image stands for, in each channel, and writes it into the header; the samples stay as they are.
It takes the same stars as Spectrophotometric Colour Calibration, measures them, computes what
each star's Gaia spectrum gives through the curves of your camera (described as in that
calibration; a one-channel image has its own filter, a curve or a narrowband line), and fits one
factor per channel: the janskys of a star whose samples sum to 1, as the mean flux density over
the channel's passband above the atmosphere. The header keeps it as an AB zero point with its
error (PHOTZP, or PHOTZP_R, PHOTZP_G and PHOTZP_B; a star's AB magnitude is the zero point minus
2.5 log10 of its summed samples), the pivot wavelength and passband of each channel, the
catalogue, and the pixel scale (FLUXPSCL); PHOTSYS = 'AB' and FLUXCAL = 'ABSOLUTE' say what
they are. Everything between the sky and the samples is in the factor: exposure time, aperture,
optics, the camera's efficiency and gain, the air's extinction that night. No keyword has to be
right, and images of one field from other telescopes, cameras and nights can be compared
through it. Through a narrowband filter the factor holds for light spread over the band (the
stars' continuum); the flux of an emission line needs the band's width as well.

Saturated and blended stars are left out, stars far from the fit (variable stars, wrong matches)
rejected; stars without a spectrum take part through their G magnitude and colour, tied to the
stars with a spectrum. The light outside each star's aperture is measured on the brightest
single stars and added where it is more than the noise. A stretched image is refused (its bright
stars fall behind the faint ones), and a background taken off is said: the factors stay right,
but the sky's brightness cannot be read then. Afterwards the window shows each channel's zero
point and factor, the stars, and the sky's brightness in mag/arcsec²; Statistics shows the
surface brightness of the median of a calibrated image in its row "Median, mag/arcsec²". Samples:
Scale to Jy/arcsec² multiplies each channel by its factor over the area of a pixel, so that the
samples are surface brightness in janskys per square arcsecond (BUNIT); the values become small
and the colour balance becomes that of a flat spectrum in frequency. Calibrate the flux after the
colour, while the image is linear: a later step that changes what a sample unit stands for (a
colour balance or calibration, a stretch, Curves, also as an adjustment layer) would make the
recorded factors wrong, so it removes the keywords from the header, with a warning in the
console; undo brings them back. Steps that move, crop, blur, sharpen or denoise the image, take
out stars or remove a gradient keep them. A resample moves the zero points with the pixel scale
of the solution. The history keeps the measured zero points, so a replay needs no catalogue; a
process icon measures anew. `starbench-cli apply flux_calibration` and
`starbench.calibrate_flux(image)` in Python do the same; `starbench.read_flux_scale(image)` reads
the header.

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

## Method

<!-- MOVED FROM docs/architecture.md 6438-6539 -->

`flux_calibration` (Flux Calibration, Process > Colour; `starbench/flux_scale.h`,
`engine/src/spectra/flux_scale.cpp` for the measurement and the keywords,
`engine/src/processes/flux_calibration.cpp` for the process) finds, for a plate-solved linear
image, how much light one unit of its samples stands for in each channel, and records it in the
header. The stars, the camera's parameters and the curves are those of SPCC: both take them from
`engine/src/processes/calibration_stars.*` (`gather_calibration_stars`, the shared parameter
declarations and `chosen_camera`), so the limits, the solve first, the curves kept with a step
and the header's suggestions are the same. An image of one channel has a filter of its own
(`filter`, or `line_centre` and `line_width` with Filters: Narrowband lines); a colour camera on
an image of one channel is refused.

**The unit.** With R(lambda) the response of a channel (its filters, the filter in front, the
glass and the sensor multiplied, photon counting), the light of a star in it is the
photon-weighted mean of its flux density per unit frequency above the atmosphere,

    <f_nu> = integral f_nu R dnu/nu / integral R dnu/nu
           = integral F_lambda R lambda dlambda / (c integral R / lambda dlambda),

in janskys (1 Jy = 1e-26 W m^-2 Hz^-1). This is the AB system: m_AB = -2.5 log10(<f_nu> / 3631
Jy) (Oke and Gunn; Bessell and Murphy, eq. 2). On the grid of the Gaia spectra (336 to 1020 nm,
2 nm) the integral is the sum of the weights of `SyntheticPhotometry` (the response times lambda
over hc times the interpolation function of each sample) over the star's fluxes, S; the same sum
over the spectrum of AB magnitude 0, F_lambda = 3631 Jy c / lambda^2, gives S_AB, and <f_nu> =
3631 Jy S / S_AB. The scale of R and the constants drop out, so a relative efficiency curve
gives the same unit as an absolute one, and light of a band beyond the grid is left out of both
sums alike (a warning names the share where it is above 2 %). The pivot wavelength of a channel
is sqrt(sum w / sum w / lambda^2) over the same weights (Tokunaga and Vacca, eq. A11): the
wavelength at which f_nu and F_lambda convert as for a monochromatic source.

A star's signal is the sum of its samples above the local background, M (`measure_star_fluxes`,
times the aperture correction below). The factor of a channel is F = <f_nu> / M, in janskys per
unit of the summed samples, and the header keeps it as an AB zero point per data unit,
ZP = 2.5 log10(3631) - 2.5 log10(F) = 8.9001 - 2.5 log10(F), so that a star's AB magnitude is
ZP - 2.5 log10(M): the definition of PHOTZP in the ESO Science Data Products Standard. **Nothing
is divided out**: exposure time, aperture, the transmission of the optics, the quantum
efficiency and gain of the sensor and the extinction and transparency of the night's air are
all in F. Dividing by EXPTIME or a gain would only move the dependence onto keywords that may be
missing or wrong; two images of one field compare through their factors whatever their headers
say, and a frame of a hazy night simply has a larger F. The extinction is that of the image as
taken: F holds for its airmass, and does not correct a gradient of extinction across a wide
field. Per pixel, a sample value v of a pixel of s arcseconds is a surface brightness of
F v / s^2 Jy/arcsec^2, or mu = ZP - 2.5 log10(v / s^2) mag/arcsec^2 (`surface_brightness`).

**Channels.** A mono image has one factor, through its filter. A colour image has three, one
per channel through that channel's response: for a one-shot-colour camera after debayering, each
channel of the image counts as its colour's pixels do, so the factors hold for the image as it
is (a debayering that mixes channels makes them hold for the mixed response, within the
scatter). Through a narrowband filter the stars give their continuum in the band, so F holds for
light spread over the band: the mean flux density of a continuum. An emission line of flux
F_line (W m^-2) at frequency nu_l inside the band adds F_line R(nu_l) / (nu_l integral R dnu/nu)
to the band's <f_nu>, so a line's flux is the measured excess F v times the band's effective
width in frequency, nu_l integral R dnu/nu / R(nu_l), about c Delta lambda / lambda_p^2 for a
flat-topped band of width Delta lambda with the line on its top. The factor cannot know where
in the band the line lies, so the process gives the continuum's unit and the help says how a
line's flux follows from it; it converts nothing itself.

**The stars.** Those with a spectrum expect <f_nu> from it. Those without (Use stars without a
spectrum) are tied to them: for each star with a spectrum, per channel, d = ln <f_nu> + 0.4 ln 10 G
- ln(B_c(T) / B_ref(T)), with T the temperature `temperature_from_bp_rp` gives its BP - RP, B_c
the black body's signal through the channel and B_ref its signal through a flat band over the
grid, which stands for G up to what d absorbs. d is a smooth function of BP - RP;
`fit_colour_relation` fits it robustly (at least 20 stars), as SPCC fits its field's relation,
and a star without a spectrum expects 10^(-0.4 G) B_c / B_ref exp(d(BP - RP)), with the
relation's scatter (at least 1 %) as the uncertainty of its logarithm, more outside the colours
the relation covers. Stars whose BP and RP disagree with G (`bp_rp_excess`) are left out; with
no relation, so are all stars without a spectrum. No passband of G is needed, which Starbench
does not have.

**The fit.** Stars not found, at the edge, saturated, blended (`measure_star_fluxes`'s flags) or
below Lowest signal to noise in a channel are left out with that reason. For each channel the
robust line of SPCC (`detail::fit_robust_line` in `colour_fit.cpp`, Tukey's biweight with
iterated rejection beyond Rejection robust standard deviations) is fitted through x = ln
<f_nu>, y = ln M with the slope held at 1: the intercept a is ln(1/F), so F = exp(-a), its error
the intercept's, the scatter the stars' around the line. A star rejected in any channel counts
as "off the relation": variable stars, wrong matches and neighbours the photometry did not see
end there. The Gaia DR3 catalogue as Starbench stores it has no variability flag
(`phot_variable_flag`), so variables are rejected by the fit, not left out beforehand. The same
fit with a free slope says whether the image is linear: a stretch bends bright stars down and
gives a slope well below 1. A slope beyond 1/Largest slope to Largest slope (1.2) refuses, one
more than 5 % from 1 warns.

**The aperture correction.** The aperture (Aperture FWHMs) misses the light of a star's wings,
the same share for every star of the image. The stars measured again in an aperture twice as
large (at most 5 FWHMs, the annulus beyond) give it: over the stars with no catalogue neighbour
within the large aperture and a FWHM, whose light in it, all channels summed, has a signal to
noise ratio of 30 or more, the median of large over small; one number for all channels, whose
profiles differ little and whose noise adds. It is applied where it lies more than three of its
standard errors (sqrt(pi/2) 1.4826 MAD / sqrt(n)) above 1, and its error adds to the factors';
with fewer than 5 such stars it is 1, with a warning; above 1.3 a warning says the stars have
wide wings or a background that is not flat.

**Refusals and warnings.** Refused: no solution (unless Solve first), fewer than Fewest stars
measured or agreeing in a channel, most stars disagreeing (curves that do not describe the
camera, a non-linear image, wrong matches), a slope outside the bounds, a factor less certain
than Largest factor error (5 %), an image of other than one or three channels. Warned: a slope
off by more than 5 %, light of a channel beyond the grid, a background within 3 noise widths
(1.4826 MAD) of 0, and the aperture correction as above. A background taken off, with or
without an offset added afterwards, does not change F, since each star's background is measured
around it; but the median then no longer is the sky, so the sky's brightness is given only where
the median lies above 3 noise widths, and an offset left in the image would be read as sky. A
stretched image fails the slope; a linear image whose bright stars clip is caught by the
saturation flags.

<!-- MOVED FROM docs/architecture.md 6575-6587 -->

**The process.** As SPCC, it settles: Measurement Fit asks the catalogue (`asks_catalogue`),
and `settle_with_catalogue` turns it into Measurement Given with the result in the text parameter
Measured scale (`flux_scale_text`: per channel "channel ZP error pivot_nm passband", then
"pixel_scale s"), which `compute` writes into the header without the catalogue; the history keeps
that step, so undo, redo and replay need neither the catalogue nor the curves (a curve removed
since is no longer read). A process icon keeps Fit and measures anew. The step copies the image
and changes no sample unless Samples is Scale to Jy/arcsec^2: then each channel is multiplied by
F / s^2, BUNIT = 'Jy/arcsec**2' is written, and every channel's zero point becomes 8.9001 - 5
log10(s), the zero point of a sample in Jy/arcsec^2. The values become small (a dark sky is about
1e-5) but keep their order, so the stretches, which start from the median, still find them; the
channels then hold the colour of the light itself, a flat spectrum in frequency being grey. The
findings (`FluxCalibration`) go to the panel shared with SPCC (summary and warnings, no plot), the
message, and the MCP answer (`flux_calibration`).

<!-- MOVED FROM docs/architecture.md 6600-6624 -->

**Limits.** Gaia's XP spectra hold their absolute flux to about 1 to 2 % above 400 nm, with
systematic errors below 400 nm and for stars brighter than G 12 (Montegriffo et al. 2023); a
band in the near ultraviolet or a field of only bright stars inherits them, and the stated error
(the fit's) does not include them. A non-flat field, a residual gradient or vignetting not
flattened changes the stars' signals across the image and widens the scatter; the factor is the
field's average.

**Tests** (`tests/flux_calibration_test.cpp`) render invented black-body stars (the colour
field's catalogue) and an invented sky of 9e-5 Jy/arcsec^2 flat in frequency through invented
instruments: red, green and blue ideal bands at 3 arcsec per pixel with 6, 8 and 4 samples per
jansky; the same at 1.5 arcsec, other seeing in pixels, other throughputs; ideal luminance at 2
arcsec; an H-alpha filter of 7 nm. The light each star should give is integrated in the test on
a grid of 0.25 nm, independently of `SyntheticPhotometry`. Each instrument's zero points come
back within 0.01 mag (the stated errors are 0.0003 to 0.003), the sky's brightness within 0.02
mag, and the samples scaled to Jy/arcsec^2 show every instrument the same sky within three
stated errors and the noise of the median. Saturated, blended and variable stars (1.5 times
brighter) leave the zero points within 0.015 mag and are counted; a halo of a tenth of the light
is measured and corrected (uncorrected, the zero point is more than 0.02 mag off); stars without
a spectrum (half the field) give the zero points within 0.015 mag. Refusals: no solution, a
stretched image, too few stars, an uncertain factor, channels the camera cannot give, a given
scale that does not fit; a background taken off warns and keeps the factor. The history replays
the step offline and after the imported filter it measured through was removed; the keywords
survive FITS and XISF; the zero points follow a resample. Statistics shows the surface
brightness (`app/tests/statistics_window_test.cpp`); the CLI (`cli.flux_calibration*`) and
Python (`python/tests/test_flux_calibration.py`) run it on the colour field's catalogue.

## Uses

<!-- MOVED FROM docs/architecture.md 6589-6598 -->

**Uses.** Statistics shows, for a calibrated image, the surface brightness of each channel's
median in mag/arcsec^2 (row "Median, mag/arcsec²"): the brightness of the sky while the
background is still there. Other uses read the same keywords through `read_flux_scale`: Match
Fields could start each field's gain from the ratio of two images' factors (a `FieldAnchor` of
log ratio ln(F_a / F_b) with the zero points' errors), so that fields no overlap ties share one
scale without asking the catalogue again; Linear Fit and integration could normalise frames by
the ratio of their factors, which also takes out transparency, instead of fitting levels; a
gradient correction from a reference image of another instrument scales the reference by the
ratio of the two images' factors per channel (PHOTZP*, PHZPER* and FLUXPSCL, with BUNIT saying
whether the samples are scaled already) before it compares backgrounds.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU flux_calibration -->

The process runs on the CPU only.

<!-- END GENERATED GPU flux_calibration -->

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 6626-6648; 6649-6653 segments 1, 3, 5 -->

**Sources.**
- J. B. Oke and J. E. Gunn, "Secondary standard stars for absolute spectrophotometry", ApJ 266
  (1983), 713, doi:10.1086/160817: the AB system.
- M. S. Bessell and S. Murphy, "Spectrophotometric libraries, revised photonic passbands, and
  zero points for UBVRI, Hipparcos, and Tycho photometry", PASP 124 (2012), 140,
  doi:10.1086/664083: synthetic AB magnitudes in photon counts (eq. 2).
- A. T. Tokunaga and W. D. Vacca, "The Mauna Kea Observatories near-infrared filter set. III.
  Isophotal wavelengths and absolute calibration", PASP 117 (2005), 421, doi:10.1086/429382:
  the pivot wavelength.
- P. Montegriffo et al., "Gaia Data Release 3: External calibration of BP/RP low-resolution
  spectroscopic data", A&A 674 (2023), A3, doi:10.1051/0004-6361/202243880, and Gaia
  Collaboration, P. Montegriffo et al., "Gaia Data Release 3: The Galaxy in your preferred
  colours: Synthetic photometry from Gaia low-resolution spectra", A&A 674 (2023), A33,
  doi:10.1051/0004-6361/202243709: the accuracy of the XP spectra's absolute fluxes.
- ESO, "Science Data Products Standard", ESO-044286 version 8, 2022-03-15,
  https://www.eso.org/sci/observing/phase3/p3sdpstd.pdf: PHOTZP, PHOTZPER, PHOTSYS, FLUXCAL,
  BUNIT.
- STScI, ACS "Zeropoints", https://www.stsci.edu/hst/instrumentation/acs/data-analysis/zeropoints,
  and the WFC3 Data Handbook, section 9.1: PHOTPLAM, PHOTMODE, PHOTFLAM.
- Read as well, nothing taken: Pleiades Astrophoto,
  PixInsight forum, thread "The New MultiscaleGradientCorrection Tool", posts by V. Peris
  (2024-11-30) and J. Conejero (2024-12-05),
  https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/.
- Read, nothing taken: Siril (free-astro team, GPL-3.0-or-later,
  https://gitlab.com/free-astro/siril), `src/algos/spcc.c`, `src/algos/photometric_cc.c` and
  `src/io/fits_keywords.c`; Seti Astro Suite Pro (Franklin Marek,
  GPL-3.0, https://github.com/setiastro/setiastrosuitepro), `src/setiastro/saspro/sfcc.py`.

## See also
