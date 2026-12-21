<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Spectrophotometric Colour Calibration

This page holds text moved from the former documentation and is not rewritten yet.

`spectrophotometric_colour_calibration` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1812-1824 -->

Process › Colour › Spectrophotometric Colour Calibration (search for "SPCC" finds it too) sets
the white balance of a linear colour image from the stars in it. It takes the stars with a Gaia
spectrum (G up to about 15) from the star catalogue, places them with the image's astrometric
solution, measures them, computes the signals their spectra give through the curves of your
filters and sensor, and fits the factors of red, green and blue that make the chosen white
reference neutral. White Balance chooses the white (the average spiral galaxy unless you choose
another, or the typical star of the field for narrowband images) and whether the background is
made neutral afterwards; Camera describes the camera as you know it: not known (ideal bands), a
colour camera by its sensor (maker, then model; one choice for its three channels), or a mono
camera with its sensor and three filters, as curves or narrowband lines by centre and width;
then its protective glass (clear, UV/IR cut, or a built-in filter) and a filter in front of the
whole camera, such as a light pollution filter. Starbench offers 16 collection curves alongside
its built-in curves and your own imports.

<!-- MOVED FROM README.md 1841-1869 -->

Each list holds what belongs in it, and
Others offers the rest. `starbench-cli curves --search <text>` lists the curves
with their maker, type, quality and source. Import Curve in the window reads a curve file and
offers it at once. An image without a solution is refused with a pointer
to Plate Solve, unless "Solve first" is on. Calibrate before any stretch: a stretched image
gives colours that do not follow the spectra, and the window warns when the fit suggests it.

If a nebula fills most of the image, turn on Neutralise background and choose Rectangle for
Measured on in the Background section. Enter the left and top pixel coordinates (counting from
zero), width and height of a patch of empty sky. The rectangle limits only the sky measurement.
For a correction across the field, switch off any active selection. With MCP, use
`background_area: "rectangle"`, `area_left`, `area_top`, `area_width` and `area_height`.

The window reads the image's header and says in a line each what it suggests: a colour camera
from the mosaic pattern (BAYERPAT), the sensor of the camera INSTRUME names (from a table of
about 160 astronomy cameras that comes with Starbench, and your own `cameras.tsv` in the folder of
imported curves), the filter in front from FILTER, and for an RGB image combined from mono
channels the filters of its channels, which Combine Channels records as FILTER_R, FILTER_G and
FILTER_B. Take Suggestions sets them; a name that fits several cameras or filters, or none, is
said and never set. Only the colour camera of a mosaic pattern is set by itself, and only in a
window whose settings nobody has changed, loaded or reset. Dual-Band Separation shows the same
lines. `starbench-cli curves --suggest <image>` prints them with the options that take them.

Stars without a spectrum take part too ("Use stars without a spectrum", on by default): their
Gaia colour BP - RP gives a temperature, and they count as black bodies of it, corrected by what
the field's stars with a spectrum show where at least 20 of them allow it. They weigh less than
stars with a spectrum; stars whose BP and RP disagree with G are left out. The result says how
many stars of each kind were used, and a field without any spectrum is still calibrated, with a
warning that the factors are less exact.

<!-- MOVED FROM README.md 1894-1914 -->

It asks the catalogue for no more than it needs: first the stars of the image down to the
magnitude at which the field is expected to hold twice Most stars where the sky is as dense as in
the Milky Way, then fainter step by step only while too few of them have a spectrum, never
fainter than the limit of the settings; then the spectra of the brightest Most stars in the image.
The window says which request runs (sky tiles or spectra, k of n) and down to which magnitude. A
request that gets no answer in time is sent once more; if it fails again, the message names it,
and what the requests before it fetched stays in the cache, so the next Apply asks only for the
rest.

With Catalogue stars: Automatic, a catalogue that ends sooner (offline, with a local catalogue or
cache downloaded to a brighter magnitude) gives the stars it holds: the calibration uses them, and
a warning says down to which G they went and that the catalogue ends there. Too few stars there
are still refused, with the same sentence. Broadband Star Colour and the plate solver do the same
when their depth is automatic; a magnitude limit you give is kept.

There is no live preview, since every run asks the catalogue and fits. Apply runs with progress
and Cancel; afterwards the window shows the factors, the stars used and rejected, the scatter
around the fit, and a plot of the measured colours of the stars against the expected ones. The
history keeps the step with the fitted factors, so undo, redo and a replay give the same result
without the catalogue. A process icon keeps the settings, not the factors, and fits anew on the
image you apply it to. It cannot be an adjustment layer.

## Parameters

<!-- BEGIN GENERATED PARAMETERS spectrophotometric_colour_calibration -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Neutral | `white_point` | White Balance | one of `reference`, `typical_star` | `reference` | | What comes out neutral: the white reference spectrum, or the typical star of the field.<br>`reference` (White reference): The spectrum chosen as White reference comes out neutral.<br>`typical_star` (Typical star): The median colour of the stars used comes out neutral, so that stars look untinted; for narrowband images. |
| White reference | `white_reference` | White Balance | one of a list that the program puts together when it runs; `starbench-cli describe spectrophotometric_colour_calibration` prints it | `galaxy_sb` | `white_point` is `reference` | The spectrum that is to look white. The average spiral galaxy (Sb) is the usual choice for deep-sky images; the Sun gives daylight white; a flat spectrum suits narrowband images. Imported white references are listed too. Used with Neutral: White reference. |
| Neutralise background | `neutralise_background` | White Balance | `true` or `false` | `true` | | On: after the factors, the background is made grey with Neutral Background by shifting each channel to the average sky level. If a nebula fills the field, choose Measured on Rectangle under Background and put the rectangle on empty sky. The factors still use stars across the field and the offsets apply to the whole image. Off: keep the colour the factors give the sky. |
| Measured on | `background_area` | Background | one of `whole`, `rectangle` | `whole` | `neutralise_background` is `true` | Which pixels the sky's median is taken from. Choose Rectangle when a large object would raise the median of the whole image.<br>`whole` (Whole image): All pixels.<br>`rectangle` (Rectangle): The pixels inside Left, Top, Width and Height. |
| Left | `area_left` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle`, and `neutralise_background` is `true` | Column where the rectangle starts, counted from 0 at the left edge of the image. Only for Measured on Rectangle. |
| Top | `area_top` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle`, and `neutralise_background` is `true` | Row where the rectangle starts, counted from 0 at the top edge of the image. Only for Measured on Rectangle. |
| Width | `area_width` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle`, and `neutralise_background` is `true` | How many columns the rectangle spans; 0 takes every column up to the right edge. Only for Measured on Rectangle. |
| Height | `area_height` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle`, and `neutralise_background` is `true` | How many rows the rectangle spans; 0 takes every row down to the bottom edge. Only for Measured on Rectangle. |
| Kind of camera | `camera` | Camera | one of `not_known`, `colour`, `mono` | `not_known` | | What kind of camera took the image: not known (the ideal bands with a flat efficiency, a rough start), a colour camera (one-shot colour, described by its sensor), or a mono camera with red, green and blue filters. Set to `mono` by giving `sensor`, `filters`, `red_filter`, `green_filter`, `blue_filter`, `red_centre`, `red_width`, `green_centre`, `green_width`, `blue_centre` or `blue_width`, unless given.<br>`not_known` (Not known): The camera is not known: each channel takes the ideal band (blue 400 to 500 nm, green 500 to 600 nm, red 600 to 700 nm) with a flat efficiency, a rough start.<br>`colour` (Colour camera): A one-shot colour camera: its sensor stands for the curves of its red, green and blue pixels.<br>`mono` (Mono camera with filters): A mono camera that took red, green and blue through three filters: the sensor's efficiency and the filters' curves, or narrowband lines. |
| Sensor | `colour_sensor` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe spectrophotometric_colour_calibration` prints it | `ideal` | `camera` is `colour` | The colour camera's sensor, by maker and model: one choice for the curves of its red, green and blue pixels. The curves of a colour sensor are the response of its red, green and blue pixels as the makers of cameras with that sensor publish them: the colour filters of the pixels and the sensor's efficiency together, so no sensor curve is added. The collection does not say which glass was in front when they were measured; where a curve ends (many end at about 700 nm, where the published graph ends) it counts as 0 beyond, as if a UV/IR cut were in front. Your own camera's three curves, imported as NAME_red, NAME_green and NAME_blue, are listed as NAME under Imported. Used with Kind of camera: Colour camera. |
| Sensor | `sensor` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe spectrophotometric_colour_calibration` prints it | `flat_qe` | `camera` is `mono` | The quantum efficiency of the mono camera's sensor, by maker and model; Not known for a flat efficiency. Used with Kind of camera: Mono camera with filters. |
| Protective glass | `glass` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe spectrophotometric_colour_calibration` prints it | `none` | `camera` is `colour` or `mono` | The window in front of the sensor: clear (anti-reflection coated only, the usual window of cooled astronomy cameras), a UV/IR cut window (400 to 700 nm), or the built-in filter of a camera such as a DSLR, by maker and model. Used with Kind of camera: Colour camera and Mono camera with filters. |
| Filter in front | `front_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe spectrophotometric_colour_calibration` prints it | `none` | | A filter in front of the whole camera, such as a light pollution, dual-band or UV/IR cut filter, by maker and model; None for no such filter. It is multiplied into every channel's response. |
| Filters | `filters` | Camera | one of `curves`, `narrowband` | `curves` | `camera` is `mono` | How the mono camera's three filters are described: by their curves, or as narrowband lines by their centre and width. Used with Kind of camera: Mono camera with filters.<br>`curves` (Filter curves): A curve for each filter: those of a filter set, or imported ones.<br>`narrowband` (Narrowband lines): A rectangular band of a centre and width for each channel, such as SII, H-alpha and OIII. |
| Red filter | `red_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe spectrophotometric_colour_calibration` prints it | `ideal_red` | `filters` is `curves`, and `camera` is `mono` | The transmission of the red filter, by maker and model: the red filters of filter sets and imported curves, any other filter under Others. Used with Filters: Filter curves. |
| Green filter | `green_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe spectrophotometric_colour_calibration` prints it | `ideal_green` | `filters` is `curves`, and `camera` is `mono` | The transmission of the green filter, by maker and model: the green filters of filter sets and imported curves, any other filter under Other curves. Used with Filters: Filter curves. |
| Blue filter | `blue_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe spectrophotometric_colour_calibration` prints it | `ideal_blue` | `filters` is `curves`, and `camera` is `mono` | The transmission of the blue filter, by maker and model: the blue filters of filter sets and imported curves, any other filter under Others. Used with Filters: Filter curves. |
| Red centre | `red_centre` | Camera | real number from 300 to 1100 nm | `672.4` nm | `filters` is `narrowband`, and `camera` is `mono` | The centre of the red channel's narrowband filter (SII: 672.4 nm). Used with Filters: Narrowband lines. |
| Red width | `red_width` | Camera | real number from 1 to 50 nm | `7` nm | `filters` is `narrowband`, and `camera` is `mono` | The full width of the red channel's narrowband filter. Used with Filters: Narrowband lines. |
| Green centre | `green_centre` | Camera | real number from 300 to 1100 nm | `656.28` nm | `filters` is `narrowband`, and `camera` is `mono` | The centre of the green channel's narrowband filter (H-alpha: 656.28 nm). Used with Filters: Narrowband lines. |
| Green width | `green_width` | Camera | real number from 1 to 50 nm | `7` nm | `filters` is `narrowband`, and `camera` is `mono` | The full width of the green channel's narrowband filter. Used with Filters: Narrowband lines. |
| Blue centre | `blue_centre` | Camera | real number from 300 to 1100 nm | `500.68` nm | `filters` is `narrowband`, and `camera` is `mono` | The centre of the blue channel's narrowband filter (OIII: 500.68 nm). Used with Filters: Narrowband lines. |
| Blue width | `blue_width` | Camera | real number from 1 to 50 nm | `7` nm | `filters` is `narrowband`, and `camera` is `mono` | The full width of the blue channel's narrowband filter. Used with Filters: Narrowband lines. |
| Catalogue stars | `star_limit` | Stars | one of `automatic`, `magnitude` | `automatic` | | Which stars of the field are asked for: automatically the brightest down to G = 15, where the catalogue's spectra end, or down to a brighter magnitude limit. Automatically, a catalogue that ends sooner, such as a local catalogue offline, gives the stars it holds, and a warning says how deep they go.<br>`automatic` (Automatic): The brightest stars with a spectrum, down to G = 15 or as deep as the catalogue goes, at most Most stars.<br>`magnitude` (Magnitude limit): The stars down to the magnitude limit, at most Most stars. |
| Magnitude limit | `magnitude_limit` | Stars | real number from 6 to 15 mag | `13` mag | `star_limit` is `magnitude` | The faintest stars asked for, in Gaia's G magnitude. A brighter limit asks for fewer stars and spectra. Used with Catalogue stars: Magnitude limit. |
| Use stars without a spectrum | `colour_index_stars` | Stars | `true` or `false` | `true` | | On: catalogue stars without a spectrum take part too, as black bodies of the temperature their Gaia colour (BP - RP) gives, corrected by what the field's stars with a spectrum show where there are enough of them; they count less than stars with a spectrum. Off: only stars with a spectrum. |
| Solve first if the image has no solution | `solve_first` | Stars | `true` or `false` | `false` | | On: an image without an astrometric solution is plate solved first, from the position and scale in its header, and the solution is written into its header keywords. Off: such an image is refused. |
| Factors | `factors` | Fine tuning | one of `fit`, `given` | `fit` | | Fit: the factors are fitted to the stars of the catalogue. Given: the factors below are applied as they are, without the catalogue, such as those of an earlier calibration; the history stores a calibration this way.<br>`fit` (Fit to the stars): Ask the catalogue and fit.<br>`given` (Given): Apply the factors below. |
| Red factor | `red_factor` | Fine tuning | real number from 0.01 to 100 | `1` | `factors` is `given` | The factor of the red channel. Used with Factors: Given. |
| Green factor | `green_factor` | Fine tuning | real number from 0.01 to 100 | `1` | `factors` is `given` | The factor of the green channel. Used with Factors: Given. |
| Blue factor | `blue_factor` | Fine tuning | real number from 0.01 to 100 | `1` | `factors` is `given` | The factor of the blue channel. Used with Factors: Given. |
| Normalisation | `normalisation` | Fine tuning | one of `green`, `largest` | `green` | | Which factor is 1: green, as a camera's white balance keeps it, or the largest, so that no channel becomes brighter.<br>`green` (Green is 1): The green channel keeps its level.<br>`largest` (Largest is 1): No channel becomes brighter. |
| Most stars | `most_stars` | Fine tuning | whole number from 20 to 5000 | `600` | | The most catalogue stars with a spectrum asked for, the brightest in the image. More stars take longer to fetch the first time. |
| Free slope | `free_slope` | Fine tuning | `true` or `false` | `true` | | On: the slope of the line through the stars' colours is fitted, which absorbs curves that describe the camera only roughly. Off: it is fixed at 1, for curves known to be right. |
| Rejection | `rejection` | Fine tuning | real number from 2 to 10 | `4.685` | | How far from the line, in robust standard deviations, a star may lie before it is rejected (saturated, blended or variable stars, wrong matches). |
| Fewest stars | `fewest_stars` | Fine tuning | whole number from 3 to 1000 | `10` | | The fit refuses with fewer stars used than this (at least 5 with a free slope). |
| Largest factor error | `largest_factor_error` | Fine tuning | real number from 0.1 to 100 % | `5` % | | The fit refuses when a factor is less certain than this. |
| Largest slope | `largest_slope` | Fine tuning | real number from 1.1 to 10 | `2` | | The fit refuses when the line through the stars' colours is steeper than this or flatter than its inverse: the curves do not describe the camera, or the image is not linear. |
| Lowest signal to noise | `lowest_signal_to_noise` | Fine tuning | real number from 0 to 1000 | `10` | | Stars measured with a lower signal to noise ratio in any channel are left out. |
| Saturation level | `saturation_level` | Fine tuning | real number from 0 to 1 | `0` | | A star with a sample at or above this level in its aperture counts as saturated and is left out. 0 recognises saturated stars by their flat top alone. |
| Search radius | `search_radius` | Fine tuning | real number from 0.5 to 50 px | `3` px | | How far from where the solution puts a catalogue star the star found in the image may lie. |
| Aperture | `aperture` | Fine tuning | real number from 1 to 5 FWHM | `2` FWHM | | The radius of the circle in which a star's light is summed, in FWHMs of the stars. 2 holds nearly all of it. |

<!-- END GENERATED PARAMETERS spectrophotometric_colour_calibration -->

## Method

## Spectral colour calibration

<!-- MOVED FROM docs/architecture.md 5748-5761 -->

The spectrophotometric colour calibration finds three factors for the red, green and blue
channels of a linear image that make a chosen white reference come out neutral, from stars whose
spectra are known: for each star the signals its spectrum should give in the camera's channels
are compared with the signals measured in the image. The engine part takes positions and spectra
from its caller; it needs neither a catalogue nor the image's coordinates on the sky. It lives in
`engine/src/spectra`, with five headers:

- `starbench/spectral_curves.h`: curves over wavelength, the built-in ones, the collections of
  curves of cameras and filters, curve files and the folder of imported curves;
- `starbench/synthetic_photometry.h`: the expected signal of a spectrum in a channel;
- `starbench/star_colour.h`: the colours of stars without a spectrum (below);
- `starbench/star_photometry.h`: the light of stars at given positions in every channel;
- `starbench/spectral_calibration.h`: the fit of the factors (`fit_colour`), the whole calibration
  of an image (`calibrate_colour_from_spectra`) and its application (`apply_colour_factors`).

<!-- MOVED FROM docs/architecture.md 6019-6041 -->

**The calibration of an image.** `calibrate_colour_from_spectra(image, grid, stars, camera,
white_reference, options, context)` takes an image of three channels, the wavelengths of the
spectra, the stars (a position and F_lambda on the grid each), the camera (three channel
responses, the sensor and the detector) and the white reference. It measures the stars, computes
their expected signals, leaves out stars without a spectrum, not found, at the edge, saturated,
blended, or with a signal to noise ratio below 10 in a channel (each with its reason), fits, and
returns everything for a graph: the photometry, the expected signals, the reasons, the white
reference's signals, the uncovered shares and the fit. `apply_colour_factors` applies the factors
with `colour_balance` (Keep brightness off) and then, if asked, `neutral_background` at its
defaults (an offset per channel to the average background level), on a copy, so that a failure
leaves the image as it was. A calibration ends with the background: the factors make the white
reference neutral above the background, and the background is made grey after them.

**Python and the command line.** `python/src/spectra.cpp` gives Python `spectral_curves`,
`spectral_curve`, `read_spectral_curve`, `import_spectral_curve`, `spectral_curve_folder` and
`set_spectral_curve_folder` (the word `spectral` because `curves` is the name of a process),
`synthetic_signals` and `curve_signals` on numpy arrays, `fit_colour`, `measure_star_fluxes` and
`calibrate_colour_from_spectra`; a curve is given as an identifier, a dict as the listing gives
or a pair of arrays (wavelength, value), and the results are dicts of numpy arrays. The image
functions release the GIL and take `threads` and `progress`. `starbench-cli curves` lists the
curves (identifier, kind, range, built-in or imported, name), `--show` prints one in the stored
form, `--import <file> --kind <kind>` imports a file (with `--identifier`, `--name`, `--column`
and `--replace`) and `--remove` removes an imported one; `--folder` takes another folder.

## The process with the catalogue

<!-- MOVED FROM docs/architecture.md 6141-6223 -->

`spectrophotometric_colour_calibration` (Spectrophotometric Colour Calibration, SPCC;
`engine/src/processes/spectrophotometric_colour_calibration.cpp`,
`starbench/catalogue_colour_calibration.h`) puts the pieces above together on an image. It has
two forms, chosen by its parameter `factors`: "fit" asks the star catalogue
(`ProcessDeclaration::uses_catalogue`), "given" applies the factors of its parameters
`red_factor`, `green_factor` and `blue_factor` with `apply_colour_factors` and needs nothing
else. `fit_colour_to_catalogue` does the fit: it reads the image's solution (or, with
`solve_first`, solves the image with the plate solver from the header's hint), asks the
catalogue for the stars of the field at the epoch of DATE-OBS, places them with `sky_to_pixel`,
keeps those inside the image with a spectrum, and calls `calibrate_colour_from_spectra` with the
camera the parameters describe and the white reference (or the typical star). The camera
(`engine/src/processes/camera_description.h`, shared with Broadband Star Colour and Dual-Band
Separation) is not known (the ideal bands, flat), a colour camera by its sensor (one choice
for the three channel curves of a model: the collection's `OSC_SENSOR` file without its
`.channel`, or `NAME` for imported `NAME_red`, `NAME_green`, `NAME_blue`), or a mono camera
(sensor curve, three filters as curves or narrowband lines); then the protective glass and the
filter in front. Each channel is channel x front x glass, then x sensor: without glass the
order and the numbers are those of earlier versions. The old settings (`sensor`, the three
filters and lines) imply `camera` mono (`ChoiceParameter::implied_by`) where a call or a stored
step does not give it, which is the formula they always had. It refuses, with a sentence that
says what to do, an image without a
solution (Plate Solve or Solve first), a grey image, a curve that is not available, a catalogue
that cannot give the stars, too few stars with a spectrum, and whatever the fit refuses. A slope
of the colour lines beyond 15 % from 1 adds a warning that the image may be stretched: a
stretched image is warned about, not refused, since a slope that far off also comes from curves
that do not describe the camera. The result holds the counts of the cone, the stars, the report
and the factors, and the parameters of the "given" form with them (`with_fitted_factors`), which
`Process::settle` returns: the history keeps them, so a step recomputes, undoes, redoes and
replays bit for bit without the catalogue, and a process icon, which keeps the settings, fits
anew. Applied with "fit" outside a document (the command line), the process fits and applies in
one go and reports the warnings through `ExecutionContext::cautions` and the summary through
`ExecutionContext::messages`.

The query asks for no more than the fit uses, since a wide field in the Milky Way down to G 15 holds
of the order of a hundred thousand sources, which the archive sends slowly. The first query, without
spectra and keeping only stars inside the image (`ConeQuery::accept`), goes down to the magnitude at
which the image's area is expected to hold twice `most_stars` where the sky is three times as dense
as the mean of the rough count by magnitude (`catalogue/sky_density.h`; about the Milky Way's
plane), from G 6 up and at most the limit of the settings: G 15, where the spectra end
("Automatic"), or a magnitude given. When fewer than `most_stars` of its stars have a spectrum, the
next query goes further down by as much as the count by magnitude says the shortfall needs, with a
margin of half again and at least half a magnitude, up to that limit; the tiles of the brighter
query stay in the cache, so a step asks only for what the tiles lack. A field that the archive's row
limit cut short stops the steps. Then a query with spectra asks for the brightest `most_stars` stars
inside the image that have one, in requests of 50. The result's `magnitude_limit` is the last limit.
With "Automatic", a catalogue that does not reach the limit asked for (offline, with a local
catalogue or a cache that holds the field only down to a brighter magnitude; an online query not
allowed or failed) gives the stars it holds: `query_as_deep_as_stored`
(`starbench/star_catalogue.h`) asks the stored tiles alone (`ConeQuery::stored_only`) after the
query fails, the steps stop there, the spectra come from what is stored too, `magnitude_limit` is
the depth reached, and a warning says how deep the stars went, that the catalogue ends there and
why. Too few stars down there still refuse, with the same sentence; no stored star of the field
gives the catalogue's refusal as before. A magnitude given is kept: a catalogue that does not
reach it refuses.
For a field of about 13 square degrees and `most_stars` 600 this is G 11.3 instead of 15: by the
count by magnitude, a few thousand rows in the Milky Way's plane instead of nearly a hundred
thousand, in one request instead of several (a request brings at most 50000 rows), and at most 12
requests for spectra. The messages of the queries
(`ExecutionContext::messages`: the limit, the request k of n, the tiles and stars so far) reach the
process window as the text of the running step, and the bar follows the tiles and the spectra.

With `colour_index_stars` (Use stars without a spectrum, on by default) the process counts a
star of the field when it has a spectrum or a colour index, asks for the spectra as before, and
fills up to `most_stars` with the brightest stars of the field without a spectrum (or whose
spectrum did not come); the stars with a spectrum come first. A catalogue that cannot give the
spectra is then a warning, and every star goes through its colour index; a field without a
single spectrum calibrates the same way and says so in a warning. The summary adds how many of
the stars used had a spectrum and how many were calibrated through their colour index, and
whether as black bodies or with the field's relation; the program's log and the message of the
step say it too, the MCP answer has it in `colour_calibration`, and the panel's plot draws
stars with a spectrum as circles, black bodies as squares and stars through the field's
relation as diamonds. Off, the process is what it was without the option, to the bit.

The graphical program gives a step the catalogue of its catalogue settings
(`ImageSession::set_catalogue_source`, opened on the GUI thread before the step starts); the
step settles and applies on a worker thread with the step's progress and Cancel, and its result
carries the fit (`StepResult::findings`), which the process window's panel shows
(`app/src/colour_calibration_panel.h`: Import Curve, the factors, the stars, the scatter and a
plot of measured against expected colours). The MCP tool `apply_process` runs it through the
same step and returns the settled parameters. `starbench-cli apply` opens the catalogue for it
with `--local`, `--cache` and `--offline`, only when the parameters need it; Python has
`starbench.calibrate_colour`, which fits (and applies, unless `apply=False`) and returns the fit
as a dict, while `starbench.spectrophotometric_colour_calibration` applies given factors.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU spectrophotometric_colour_calibration -->

The process runs on the CPU only.

<!-- END GENERATED GPU spectrophotometric_colour_calibration -->

## From the command line and Python

## Sources

## See also
