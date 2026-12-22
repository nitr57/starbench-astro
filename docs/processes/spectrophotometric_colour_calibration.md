<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Spectrophotometric Colour Calibration

`spectrophotometric_colour_calibration` · Menu: Colour · Linear data: yes · GPU: CPU only

Spectrophotometric Colour Calibration gives a colour image its true colours. It multiplies red,
green and blue by one factor each, so that the stars of the image have the colours their measured
spectra say they should have, and then makes the background grey.

## When to use it

- You have a linear colour image from a colour camera, or combined from red, green and blue frames,
  and want colours that rest on a measurement and not on your eye.
- You have a narrowband colour image and want its colours to show the lines, or its stars to lose
  their strong tint; see [below](#which-white-to-take).
- Apply it after [Gradient Removal](gradient_removal.md) and before any stretch. The fit compares
  amounts of light, and a stretch changes their ratios.
- The image needs an astrometric solution, because the stars are found by their places on the sky.
  [Plate Solve](../procedures/plate_solve.md) makes one.
- Not for a grey image: the fit needs three channels. To set the factors by hand, use [Colour
  Balance](colour_balance.md). If only the background has a cast, use [Neutral
  Background](neutral_background.md).

### Which white to take

A calibration needs to know what is to look white. **Neutral** and **White reference** decide it:

| You want | Neutral | White reference |
|---|---|---|
| a galaxy, a cluster or a nebula in usual deep-sky colours | White reference | the average spiral galaxy, `galaxy_sb` (preset) |
| the white of daylight | White reference | the measured Sun, `sun_measured` |
| a narrowband image whose colours show the lines | White reference | a flat spectrum, `flat_photons` or `flat_energy`: light spread evenly over the wavelengths becomes grey, so that the colours show the light of the lines |
| a narrowband image whose stars are not tinted | Typical star | not used; the median star of the field becomes grey |

## In the program

Process › Colour › Spectrophotometric Colour Calibration (search for "SPCC" finds it too) sets the
white balance of a linear colour image from the stars in it. It takes the stars with a Gaia spectrum
(G up to about 15) from the star catalogue, places them with the image's astrometric solution,
measures them, computes the signals their spectra give through the curves of your filters and
sensor, and fits the factors of red, green and blue that make the chosen white reference neutral.

It asks the catalogue for no more than it needs: first the stars of the image down to the magnitude
at which the field is expected to hold twice Most stars where the sky is as dense as in the Milky
Way, then fainter step by step only while too few of them have a spectrum (or a colour index, with
Use stars without a spectrum on), never fainter than the limit of the settings; then the spectra of
the brightest Most stars in the image. The window says which request runs (sky tiles or spectra, k
of n) and down to which magnitude. A request that gets no answer in time goes to the next service;
when no service answers, the message names the request, and what the requests before it fetched
stays in the cache, so the next Apply asks only for the rest.

With Catalogue stars: Automatic, a catalogue that ends sooner (offline, with a local catalogue or
cache downloaded to a brighter magnitude) gives the stars it holds: the calibration uses them, and a
warning says down to which G they went and that the catalogue ends there. Too few stars there are
still refused, with the same sentence. Broadband Star Colour and the plate solver do the same when
their depth is automatic; a magnitude limit you give is kept.

There is no live preview, since every run asks the catalogue and fits. Apply runs with progress and
Cancel; afterwards the window shows the factors, the stars used and rejected, the scatter around the
fit, and a plot of the measured colours of the stars against the expected ones. The history keeps
the step with the fitted factors, so undo, redo and a replay give the same result without the
catalogue. A process icon keeps the settings, not the factors, and fits anew on the image you apply
it to. It cannot be an adjustment layer.

### The camera

Starbench offers 14 collection profiles alongside its built-in curves and your own imports.

The IMX455 mono profile uses a [QHY600M Pro measurement](../../data/curves/starbench/README.md).
The IMX411, IMX461, IMX533 and IMX571 mono profiles use that same curve as an approximation.
Saved settings keep their profile names, so recalibrating an image can change its colours.
For the removed IMX174 and IMX462 mono profiles, choose another response or import your own.

The factors are as good as the curves. **Kind of camera** chooses between ideal bands (**Not
known**, a rough start), the sensor of a colour camera, and the sensor and three filters of a mono
camera.

The last two also have a **Protective glass**; **Filter in front** holds for every kind. The window
shows only the rows of the camera that belong to your choice. In the lists you choose the maker
first and then the model. Curves that do not belong to the role of a list stand under **Others**.

The window reads the image's header and says in a line each what it suggests: a colour camera from
the mosaic pattern (BAYERPAT), the sensor of the camera INSTRUME names (from a table of about 150
astronomy cameras that comes with Starbench, and your own `cameras.tsv` in the folder of imported
curves), the filter in front from FILTER, and for an RGB image combined from mono channels the
filters of its channels, which Combine Channels records as FILTER_R, FILTER_G and FILTER_B. Take
Suggestions sets them; a name that fits several cameras or filters, or none, is said and never set.
Only the colour camera of a mosaic pattern is set by itself, and only in a window whose settings
nobody has changed, loaded or reset. Dual-Band Separation shows the same lines.
`starbench-cli curves --suggest <image>` prints them with the options that take them.

Below the settings, **Import Curve...** reads the curve of a filter or channel, of a sensor or of a
white reference from a text file; see [Spectral curves](../procedures/spectral_curves.md). The curve
is then among the choices.

If the curves of a colour sensor end before 750 nm and the glass is clear, a note says so. The
calibration then counts no light beyond the end, and red stars can look redder than it expects.

### The stars

Stars without a spectrum take part too ("Use stars without a spectrum", on by default): their Gaia
colour BP - RP gives a temperature, and they count as black bodies of it, corrected by what the
field's stars with a spectrum show where at least 20 of them allow it. They weigh less than stars
with a spectrum; stars whose BP and RP disagree with G are left out. The result says how many stars
of each kind were used, and a field without any spectrum is still calibrated, with a warning that
the factors are less exact.

### The background

If a nebula fills most of the image, the sky is not what the whole image shows as its median. Leave
**Neutralise background** on, and set **Measured on**, in the section **Background**, to
**Rectangle**. **Left**, **Top**, **Width** and **Height** give a patch of empty sky in pixels,
counted from zero. The rectangle limits only the measurement of the sky: the stars are taken from
the whole field, and the correction acts on the whole image. Switch off an active selection, since
it would limit the correction.

### What the result says

The window shows how many stars were used, rejected and left out, how many of those used had a
spectrum, and the scatter around the fit in per cent. In the plot, each star has its expected colour
to the right and its measured colour upwards, once for red over green and once for blue over green.
Circles are stars with a spectrum, squares black bodies, diamonds black bodies corrected by the
relation of the field. Hollow marks are rejected stars. If the camera is described well, the marks
lie on two straight lines of slope 1.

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

The curves of a mono camera must differ. If two channels have the same filter or the same line, the
fit is refused, because it could not tell the colours of the stars apart. A filter in front of the
whole camera belongs under **Filter in front** and not into the three filters. The curves of a
colour sensor already contain its efficiency; together with a curve under **Sensor** they are
refused as well.

**Free slope** needs **Fewest stars** of at least 5. **Factors: Given** applies the three factors
below it. It reads neither the catalogue nor a curve, and of the other settings only those of the
background count.

## Method

1. The astrometric solution is read from the header. With `solve_first`, an image without one is
   solved first.

   Code: `engine/src/processes/calibration_stars.cpp`, function `gather_calibration_stars`.

2. The catalogue gives the stars of the field at the date of the image, and the spectra of the
   brightest [S2]. The solution says where each star lies in the image [S3]. Places left over are
   filled with the brightest stars without a spectrum.

   Code: `engine/src/processes/calibration_stars.cpp`, function `gather_calibration_stars`.

3. The light of each star is measured in each channel, in a circle around it and less the sky; see
   [Aperture photometry](../methods/aperture-photometry.md).

   Code: `engine/src/spectra/spectral_calibration.cpp`, function `calibrate_colour_from_spectra`.

4. The light that each star should give in each channel is computed from its spectrum and the curves
   of the camera [S1]; see [Synthetic photometry](../methods/synthetic-photometry.md). A star
   without a spectrum counts as a black body; see [Star colour
   temperature](../methods/star-colour-temperature.md#stars-without-a-spectrum).

   Code: `engine/src/spectra/spectral_calibration.cpp`, functions `calibrate_colour_from_spectra`
   and `colour_index_colours`.

5. Two straight lines are fitted through the colours of the stars, and the factors are read off them
   at the colour of the white.

   Code: `engine/src/spectra/colour_fit.cpp`, function `fit_colour`.

6. The factors are applied, and then the background is made neutral.

   Code: `engine/src/spectra/spectral_calibration.cpp`, function `apply_colour_factors`.

### Fit, step and catalogue

In the code, the process is `spectrophotometric_colour_calibration`. It has two forms, chosen by its
parameter `factors`: "fit" asks the star catalogue (`ProcessDeclaration::uses_catalogue`), "given"
applies the factors of its parameters `red_factor`, `green_factor` and `blue_factor` with
`apply_colour_factors` and needs nothing else. `fit_colour_to_catalogue` does the fit: it reads the
image's solution (or, with `solve_first`, solves the image with the plate solver from the header's
hint), asks the catalogue for the stars of the field at the epoch of DATE-OBS, places them with
`sky_to_pixel`, keeps those inside the image with a spectrum (and, with `colour_index_stars`, those
with only a colour index), and calls `calibrate_colour_from_spectra` with the camera the parameters
describe and the white reference (or the typical star).

The result holds the counts of the cone, the stars, the report and the factors, and the parameters
of the "given" form with them (`with_fitted_factors`), which `Process::settle` returns: the history
keeps them, so a step recomputes, undoes, redoes and replays bit for bit without the catalogue, and
a process icon, which keeps the settings, fits anew. Applied with "fit" outside a document (the
command line), the process fits and applies in one go and reports the warnings through
`ExecutionContext::cautions` and the summary through `ExecutionContext::messages`.

The query asks for no more than the fit uses, since a wide field in the Milky Way down to G 15 holds
of the order of a hundred thousand sources, which the archive sends slowly. The first query, without
spectra and keeping only stars inside the image (`ConeQuery::accept`), goes down to the magnitude at
which the image's area is expected to hold twice `most_stars` where the sky is three times as dense
as the mean of the rough count by magnitude (`catalogue/sky_density.h`; about the Milky Way's
plane), from G 6 up and at most the limit of the settings: G 15, where the spectra end
("Automatic"), or a magnitude given. When fewer than `most_stars` of its stars have a spectrum (or,
with `colour_index_stars`, a colour index), the next query goes further down by as much as the count
by magnitude says the shortfall needs, with a margin of half again and at least half a magnitude, up
to that limit; the tiles of the brighter query stay in the cache, so a step asks only for what the
tiles lack. A field that the archive's row limit cut short stops the steps. Then a query with
spectra asks for the brightest `most_stars` stars inside the image that have one, in requests of 50.
The result's `magnitude_limit` is the last limit. With "Automatic", a catalogue that does not reach
the limit asked for (offline, with a local catalogue or a cache that holds the field only down to a
brighter magnitude; an online query not allowed or failed) gives the stars it holds:
`query_as_deep_as_stored` (`starbench/star_catalogue.h`) asks the stored tiles alone
(`ConeQuery::stored_only`) after the query fails, the steps stop there, the spectra come from what
is stored too, `magnitude_limit` is the depth reached, and a warning says how deep the stars went,
that the catalogue ends there and why. Too few stars down there still refuse, with the same
sentence; no stored star of the field gives the catalogue's refusal as before. A magnitude given is
kept: a catalogue that does not reach it refuses. For a field of about 13 square degrees and
`most_stars` 600 this is G 11.3 instead of 15: by the count by magnitude, a few thousand rows in the
Milky Way's plane instead of nearly a hundred thousand, in one request instead of several (a request
brings at most 50000 rows), and at most 12 requests for spectra. The messages of the queries
(`ExecutionContext::messages`: the limit, the request k of n, the tiles and stars so far) reach the
process window as the text of the running step, and the bar follows the tiles and the spectra.

With `colour_index_stars` (Use stars without a spectrum, on by default) the process counts a star of
the field when it has a spectrum or a colour index, asks for the spectra as before, and fills up to
`most_stars` with the brightest stars of the field without a spectrum (or whose spectrum did not
come); the stars with a spectrum come first. A catalogue that cannot give the spectra is then a
warning, and every star goes through its colour index; a field without a single spectrum calibrates
the same way and says so in a warning.

The graphical program gives a step the catalogue of its catalogue settings
(`ImageSession::set_catalogue_source`, opened on the GUI thread before the step starts); the step
settles and applies on a worker thread with the step's progress and Cancel, and its result carries
the fit (`StepResult::findings`), which the process window's panel shows
(`app/src/colour_calibration_panel.h`: Import Curve, the factors, the stars, the scatter and a plot
of measured against expected colours). The MCP tool `apply_process` runs it through the same step
and returns the settled parameters. `starbench-cli apply` opens the catalogue for it with `--local`,
`--cache` and `--offline`, only when the parameters need it; Python has
`starbench.calibrate_colour`, which fits (and applies, unless `apply=False`) and returns the fit as
a dict, while `starbench.spectrophotometric_colour_calibration` applies given factors.

## Mathematics

| Symbol | Meaning |
|---|---|
| $j$ | channel: $R$, $G$ or $B$ |
| $\lambda$ | wavelength in nanometres |
| $\eta_j(\lambda)$ | response of the camera in channel $j$; $R$ on the page [Synthetic photometry](../methods/synthetic-photometry.md) |
| $T_j$, $T_f$, $T_g$ | transmission of the channel's filter, of the filter in front and of the protective glass |
| $Q$ | efficiency of the sensor |
| $S_j$ | light that a star should give in channel $j$, from its spectrum or its black body |
| $S_{w,j}$ | light that the white reference should give in channel $j$ |
| $F_j$, $\delta_j$ | light of the star measured in the image, and its standard deviation |
| $\gamma_j$ | gain: how much more channel $j$ of the image shows than the curves say |
| $x_j$, $y_j$ | expected and measured colour of a star against green, as natural logarithms; $j$ is $R$ or $B$ |
| $\sigma_e$ | standard deviation of an expected colour, as a natural logarithm |
| $a_j$, $b_j$ | intercept and slope of the line through the stars |
| $x_{w,j}$, $y_{w,j}$ | expected colour of the white, and the measured colour the line gives for it |
| $f_j$ | factor of channel $j$ |
| $\varepsilon_j$ | relative error of the factor |
| $k$ | radius of the measuring circle in widths of a star; parameter `aperture` |
| $c$ | limit for outliers; parameter `rejection` |
| $v_j$, $v_j'$ | sample of channel $j$ before and after |
| $o_j$ | constant that makes the background grey |

### The response of the camera

Light passes the filter in front, the glass and the filter of the channel, and the sensor counts
what is left:

$$
\eta_j(\lambda) = T_j(\lambda) \thinspace T_f(\lambda) \thinspace T_g(\lambda) \thinspace Q(\lambda)
$$

Code: `engine/src/processes/camera_description.cpp`, function `camera_of`;
`engine/src/processes/calibration_stars.cpp`, function `chosen_camera`.
Starbench's derivation: from the [signal of a
channel](../methods/synthetic-photometry.md#the-signal-of-a-channel), whose transmission is the
product of the transmissions of all filters.

| `camera` | $T_j$ | $Q$ | $T_g$ |
|---|---|---|---|
| `not_known` | ideal bands | 1 | 1 |
| `colour` | the three curves of `colour_sensor` | 1, since the curves contain it | `glass` |
| `mono` | `red_filter`, `green_filter`, `blue_filter`, or bands of the given centre and width | `sensor` | `glass` |

$T_f$ is `front_filter`, for all three. "None" stands for 1.

$S_j$ and $S_{w,j}$ follow from $\eta_j$ as on the page [Synthetic
photometry](../methods/synthetic-photometry.md#sampled-spectra). The spectra have a low resolution
[S2], so narrow lines of a star are smoothed in them. The signal through a narrow filter is then
that of the smoothed spectrum.

### The two lines

A camera that differs from its curves only by a gain in each channel measures $F_j = \gamma_j S_j$,
up to a scale that is the same in all channels of a star. In logarithms of ratios the scale drops
out, and the gains become a constant offset:

$$
x_j = \ln\frac{S_j}{S_G}, \qquad
y_j = \ln\frac{F_j}{F_G} = \ln\frac{\gamma_j}{\gamma_G} + x_j, \qquad j = R, B
$$

Code: `engine/src/spectra/colour_fit.cpp`, function `fit_colour`.
Starbench's derivation: from $F_j = \gamma_j S_j$ by dividing by green and taking the logarithm.

All stars then lie on a line of slope 1. The line that is fitted is $y_j = a_j + b_j x_j$. Its slope
is free unless `free_slope` is off, so that curves that describe the camera only roughly can be
fitted as well.

$F_j$ is measured in a circle whose radius is $k$ times the width of a star. The [robust line
fit](../methods/robust-line-fit.md#what-the-callers-put-in) weighs each star by $\delta_j$,
$\delta_G$ and $\sigma_e$ and rejects it beyond $c$ standard deviations. $\sigma_e$ is 0 for a star
with a spectrum and [larger for the
others](../methods/star-colour-temperature.md#how-far-an-expected-colour-is-trusted), so they weigh
less. If the stars span too few colours to show a slope, it is taken as 1, with a warning.

### The factors

The line says how the white would come out in the image, although no star needs to have its colour:

$$
x_{w,j} = \begin{cases}
\ln (S_{w,j} / S_{w,G}) & \text{White reference} \cr
\mathrm{med} \thinspace x_j & \text{Typical star}
\end{cases}
\qquad
y_{w,j} = a_j + b_j x_{w,j}
$$

$$
f_R = e^{-y_{w,R}}, \qquad f_G = 1, \qquad f_B = e^{-y_{w,B}}
$$

Code: `engine/src/spectra/colour_fit.cpp`, function `fit_colour`.
Starbench's derivation: the white has the measured ratio $e^{y_{w,j}}$ against green, and the factor
that turns it into 1 is its inverse.

`white_point` chooses the case. The median goes over the stars used in both colours. With
`normalisation` set to `largest`, all three factors are divided by the largest one. The colours are
the same, and the factors make no channel brighter.

The relative error $\varepsilon_j$ of a factor is the [error of the
line](../methods/robust-line-fit.md#errors-of-the-line) at $x_{w,j}$, relative to green. It is large
if the white lies far from the colours of the stars; a warning then says that the factor is
extrapolated.

### What happens to a pixel

$$
v_j' = f_j \thinspace v_j + o_j
$$

Code: `engine/src/spectra/spectral_calibration.cpp`, function `apply_colour_factors`;
`engine/src/processes/spectrophotometric_colour_calibration.cpp`, function `compute`.
Source: [S4], through [Colour Balance](colour_balance.md), for the factors; that the background
comes last is Starbench's choice: a calibration usually ends so.

The factors make the white neutral above the background, and the shift then makes the background
grey.

$o_j$ is the constant of [Neutral Background](neutral_background.md#mathematics) with **Shift** and
**Average**, measured on the image after the factors. It is 0 with `neutralise_background` off. With
`background_area` set to `rectangle`, `area_left`, `area_top`, `area_width` and `area_height` say
where the sky is measured.

### Which stars count

The search in the catalogue looks for `most_stars` stars. A star counts there if it has a spectrum.
With `colour_index_stars` on, one with the magnitudes G, BP and RP counts as well. As long as fewer
are found, the [magnitude
limit](../methods/catalogue-geometry.md#the-magnitude-limit-for-a-number-of-stars) is raised, until
that of the settings or the end of the catalogue is reached. Stars of both kinds also count towards
`fewest_stars`.

These stars do not enter the fit. The first reason that holds is reported:

1. without a spectrum: the colour index is not trusted, because BP and RP disagree with G;
2. neither a spectrum nor a colour index that may be used;
3. no star of the image within `search_radius`;
4. at the edge, saturated or blended; `saturation_level` counts here. The page [Aperture
   photometry](../methods/aperture-photometry.md#which-stars-are-left-out) defines the three;
5. fainter than `lowest_signal_to_noise` in any channel.

A star that the fit gives no weight in one of the two colours counts as rejected.

### When it refuses

Factors that cannot be trusted are not applied. The image stays as it is, and the message says what
to do. The fit refuses if

| Condition | Parameter |
|---|---|
| fewer stars can be used, or agree with the line, than | `fewest_stars` |
| more than half of the stars that can be used are rejected | |
| the stars give no line, because their colours differ too little or too few agree | |
| $b_j$ is above this value or below its inverse | `largest_slope` |
| $\varepsilon_j$ is above this value, given in per cent | `largest_factor_error` |
| a factor lies outside 0.01 to 100, the range of [Colour Balance](colour_balance.md) | |

Code: `engine/src/spectra/colour_fit.cpp`, function `fit_colour`.
Starbench's choice: a slope far from 1 means that the curves do not describe the camera or the image
is not linear. If most stars are rejected, they may also be matched with the wrong spectra. Colour
Balance takes no other factors than 0.01 to 100. For the fewest stars and the error of a factor the
code gives no reason.

Between "good" and "refused" are warnings. One appears if a slope is above 1.15 or below 1/1.15: the
image may be stretched, or the curves may not describe the camera. Another appears if more than 2 %
of the response of a channel lies [outside the
spectra](../methods/synthetic-photometry.md#light-outside-the-spectrum).

### Accuracy

These are results on made-up fields of black-body stars, seen through known curves with known gains
(`tests/spectrophotometric_colour_calibration_test.cpp`):

- The factors come back within 1 %, for several white references, for imported curves and for
  narrowband filters.
- With **Use stars without a spectrum** alone, that is with no spectrum at all, the factors come
  back within 1 % too.
- An image stretched with the power 0.4 gives slopes of about 0.75. That is inside **Largest
  slope**, so the calibration runs, with the warning for both colours.

Errors of the curves, of the solution and of the stars themselves come on top in a real image. On
the CPU, the number of threads does not change the result.

## Edge cases, NaN and colour

- NaN stays NaN, and infinite samples stay infinite. A star with a pixel without a value in its
  circle is not used.
- Values are not clipped. A factor above 1 can raise bright samples above 1, and the shift of the
  background can move dark ones below 0.
- Channels: the fit needs exactly three. Given factors act on other images as [Colour
  Balance](colour_balance.md) does: a grey image keeps its level, an image of two channels takes the
  factors of red and green, and channels after the third keep theirs. **Neutralise background**
  shifts every channel, but leaves a grey image as it is.
- A curve that is no longer there is refused by the fit, with what to do. Given factors read no
  curve.
- A rectangle has to lie inside the image; otherwise the process refuses. A width or height of 0
  reaches to the edge.
- If the header has no date, the stars are taken at their places of 2016.0.
- If the catalogue gives the stars but not their spectra, all stars count through their colour
  index, with a warning. With **Use stars without a spectrum** off, the process refuses.
- Header: a fit writes the white reference and the curves it used as `CALWHITE`, `CALSENS`,
  `CALFRONT`, `CALGLASS`, `CALRED`, `CALGREEN` and `CALBLUE`. [Broadband Star
  Colour](broadband_star_colour.md) reads them, and so does the window of [Dual-Band
  Separation](dual_band_separation.md), with **Use Curves of Its Calibration**. If the image was
  solved first, the solution is written too. The keywords of [Flux Calibration](flux_calibration.md)
  are removed, because the samples no longer have that scale.
- Selection and mask: the fit always uses the whole image. A selection mixes the result with the old
  samples by its weight.

## GPU

<!-- BEGIN GENERATED GPU spectrophotometric_colour_calibration -->

The process runs on the CPU only.

<!-- END GENERATED GPU spectrophotometric_colour_calibration -->

The measurement of the stars and the fit have no GPU path. The multiplication and the shift at the
end stay on the CPU as well, so that the result is the same with a device. [GPU
exactness](../methods/gpu-exactness.md) gives the general rule.

## From the command line and Python

- `starbench-cli apply spectrophotometric_colour_calibration input.xisf output.xisf --white-reference galaxy_sb`
  fits and applies; see [Command line](../cli.md). The factors and the warnings go to the error
  stream. `starbench-cli curves --search <text>` lists the curves.
- `starbench.calibrate_colour(image, white_reference="galaxy_sb")` does the same in Python; see
  [Python](../python.md). It changes the image in place and returns the factors, the stars and the
  warnings. It does not write the `CAL…` keywords, so [Broadband Star
  Colour](broadband_star_colour.md) finds neither the curves nor the white in such an image.
- `starbench.spectrophotometric_colour_calibration(other, **result["parameters"])` applies the
  factors of such a result to another image, without the catalogue.
- On the MCP server, `apply_process` gives the fit in `colour_calibration`. For the rectangle, use
  `background_area: "rectangle"`, `area_left`, `area_top`, `area_width` and `area_height`.

## Sources

- [S1] M. S. Bessell and S. Murphy, "Spectrophotometric Libraries, Revised Photonic Passbands, and
  Zero Points for UBVRI, Hipparcos, and Tycho Photometry", PASP 124, 2012. Used for: the expected
  light of a star; see [Synthetic photometry](../methods/synthetic-photometry.md).
- [S2] De Angeli et al., A&A 674, A2, 2023, and P. Montegriffo et al., "Gaia Data Release 3:
  External calibration of BP/RP low-resolution spectroscopic data", A&A 674, A3, 2023. Used for: the
  sampled spectra of Gaia DR3.
- [S3] M. R. Calabretta and E. W. Greisen, "Representations of celestial coordinates in FITS", A&A
  395, 1077, 2002. Used for: the places of the stars in the image; see [World
  coordinates](../methods/world-coordinates.md).
- [S4] G. Wyszecki and W. S. Stiles, "Color Science", 2nd ed., Wiley 1982. Used for: a factor for
  each channel; see [Colour Balance](colour_balance.md).

The sources of the line fit, of the measurement of the stars and of the black bodies stand on the
method pages.

## See also

- [Broadband Star Colour](broadband_star_colour.md), which gives the stars of a narrowband image
  natural colours
- [Flux Calibration](flux_calibration.md), which measures the brightness with the same stars
- [Neutral Background](neutral_background.md) and [Colour Balance](colour_balance.md), the two parts
  of the last step
- [Spectral curves](../procedures/spectral_curves.md), for the curves of cameras, filters and white
  references
- [Plate Solve](../procedures/plate_solve.md), for the solution
- [Robust line fit](../methods/robust-line-fit.md), [Star colour
  temperature](../methods/star-colour-temperature.md) and [Catalogue
  geometry](../methods/catalogue-geometry.md#the-magnitude-limit-for-a-number-of-stars), for the
  mathematics of the fit, of the stars without a spectrum and of the magnitude limits
