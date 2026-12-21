<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Flux Calibration

This page is not written yet.

`flux_calibration` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU flux_calibration -->

The process runs on the CPU only.

<!-- END GENERATED GPU flux_calibration -->

## From the command line and Python

## Sources

## See also
