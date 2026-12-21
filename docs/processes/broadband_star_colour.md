<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Broadband Star Colour

This page is not written yet.

`broadband_star_colour` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS broadband_star_colour -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Strength | `strength` | | real number from 0 to 1 | `1` | | How far the stars' colours go to the broadband colours: 1 all the way, 0 not at all. |
| Saturation | `saturation` | | real number from 0 to 4 | `1` | | The saturation of the new colours: 1 as the curves give them, 0 grey, above 1 stronger. |
| Reach | `reach` | | real number from 0.5 to 3 | `1.5` | | How far out from its centre a star takes its colour, as a factor of its fitted size: larger takes in more of the halo, smaller keeps to the core. |
| White reference | `white_reference` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `calibration` | | The spectrum that is to look white. As the image's calibration: the white reference its colour calibration made neutral, where the image remembers it, else the average spiral galaxy (Sb). |
| Camera | `target_camera` | Broadband Colours | one of `not_known`, `colour`, `mono` | `not_known` | | The camera the stars are to look as if taken with: not known (the ideal broad bands with a flat efficiency), a colour camera by its sensor, or a mono camera with red, green and blue filters. Set to `mono` by giving `target_sensor`, `red_band`, `green_band` or `blue_band`, unless given.<br>`not_known` (Not known): The camera is not known: each channel takes the ideal band (blue 400 to 500 nm, green 500 to 600 nm, red 600 to 700 nm) with a flat efficiency, a rough start.<br>`colour` (Colour camera): A one-shot colour camera: its sensor stands for the curves of its red, green and blue pixels.<br>`mono` (Mono camera with filters): A mono camera that took red, green and blue through three filters: the sensor's efficiency and the filters' curves, or narrowband lines. |
| Sensor | `target_colour_sensor` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal` | `target_camera` is `colour` | The colour sensor the stars are to look as if taken with, by maker and model. The curves of a colour sensor are the response of its red, green and blue pixels as the makers of cameras with that sensor publish them: the colour filters of the pixels and the sensor's efficiency together, so no sensor curve is added. The collection does not say which glass was in front when they were measured; where a curve ends (many end at about 700 nm, where the published graph ends) it counts as 0 beyond, as if a UV/IR cut were in front. Used with Camera: Colour camera. |
| Sensor | `target_sensor` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `flat_qe` | `target_camera` is `mono` | The quantum efficiency of the mono sensor the stars are to look as if taken with; Not known for a flat efficiency. Used with Camera: Mono camera with filters. |
| Protective glass | `target_glass` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `none` | `target_camera` is `colour` or `mono` | The window in front of that sensor: clear, a UV/IR cut (400 to 700 nm), or a camera's built-in filter. Used with Camera: Colour camera and Mono camera with filters. |
| Red | `red_band` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_red` | `target_camera` is `mono` | The broadband curve of the red channel the stars are to look as if taken through. Used with Camera: Mono camera with filters. |
| Green | `green_band` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_green` | `target_camera` is `mono` | The broadband curve of the green channel the stars are to look as if taken through. Used with Camera: Mono camera with filters. |
| Blue | `blue_band` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_blue` | `target_camera` is `mono` | The broadband curve of the blue channel the stars are to look as if taken through. Used with Camera: Mono camera with filters. |
| Sources | `colour_sources` | Colour Sources | one of `catalogue_and_measured`, `catalogue`, `measured` | `catalogue_and_measured` | | Where the stars' colours come from: the catalogue first and the stars' own light for the others, the catalogue alone, or the stars' own light alone (without the catalogue).<br>`catalogue_and_measured` (Catalogue, then measured): The catalogue's spectra and colours, and the stars' own light for stars the catalogue does not give.<br>`catalogue` (Catalogue): Only the catalogue's spectra and colours.<br>`measured` (Measured): Only the stars' own light in the image's channels; the catalogue is not asked. |
| Other stars | `other_stars` | Colour Sources | one of `unchanged`, `median`, `white` | `unchanged` | | What the stars get whose colour no source gives: they stay as they are, take the median colour of the others, or turn white.<br>`unchanged` (Unchanged): They keep the colour they have.<br>`median` (Median colour): The median colour of the stars that got one.<br>`white` (White): The colour of the white reference. |
| Catalogue stars | `catalogue_depth` | Colour Sources | one of `automatic`, `magnitude` | `automatic` | `colour_sources` is `catalogue_and_measured` or `catalogue` | How deep the catalogue is asked: automatically down to the faintest star found in the image (G 19 at most), or down to a magnitude limit. Automatically, a catalogue that ends sooner, such as a local catalogue offline, gives the stars it holds, and a warning says how deep they go.<br>`automatic` (Automatic): Down to the faintest star found, G 19 at most, or as deep as the catalogue goes where it ends sooner.<br>`magnitude` (Magnitude limit): Down to the magnitude limit. |
| Magnitude limit | `magnitude_limit` | Colour Sources | real number from 6 to 19 mag | `17` mag | `catalogue_depth` is `magnitude`, and `colour_sources` is `catalogue_and_measured` or `catalogue` | The faintest stars asked for, in Gaia's G magnitude. Used with Catalogue stars: Magnitude limit. |
| Solve first if the image has no solution | `solve_first` | Colour Sources | `true` or `false` | `false` | `colour_sources` is `catalogue_and_measured` or `catalogue` | On: an image without an astrometric solution is plate solved first, from the position and scale in its header, and the solution is written into its header keywords. Off: such an image takes its stars' colours from their own light. |
| Typical star | `typical_temperature` | Colour Sources | real number from 2500 to 40000 K | `5000` K | `colour_sources` is `catalogue_and_measured` or `measured` | The temperature of the median star of the image, for measured colours when neither the catalogue nor the image's colour calibration gives the balance of the channels. |
| Channels | `channels` | Image Channels | one of `calibration`, `colour`, `curves`, `narrowband` | `calibration` | `colour_sources` is `catalogue_and_measured` or `measured` | The curves of the image's own channels, for the colours measured in the image: those of the image's colour calibration (else the narrowband lines below), a colour camera by its sensor (behind a dual-band filter, say), a mono camera's filter curves, or narrowband lines by their centre and width.<br>`calibration` (As the image's calibration): The curves of the image's colour calibration, else the narrowband lines below.<br>`colour` (Colour camera): A one-shot colour camera by its sensor, with the glass and filter in front.<br>`curves` (Mono camera, filter curves): The sensor's efficiency and a curve for each channel's filter.<br>`narrowband` (Narrowband lines): A band of a centre and width for each channel. |
| Sensor | `channel_colour_sensor` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal` | `channels` is `colour`, and `colour_sources` is `catalogue_and_measured` or `measured` | The image's colour sensor, by maker and model. The curves of a colour sensor are the response of its red, green and blue pixels as the makers of cameras with that sensor publish them: the colour filters of the pixels and the sensor's efficiency together, so no sensor curve is added. The collection does not say which glass was in front when they were measured; where a curve ends (many end at about 700 nm, where the published graph ends) it counts as 0 beyond, as if a UV/IR cut were in front. Used with Channels: Colour camera. |
| Sensor | `channel_sensor` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `flat_qe` | `channels` is `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The quantum efficiency of the image's mono sensor; Not known for a flat efficiency. Used with Channels: Mono camera, filter curves. |
| Protective glass | `channel_glass` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `none` | `channels` is `colour` or `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The window in front of the image's sensor: clear, a UV/IR cut (400 to 700 nm), or a camera's built-in filter. Used with Channels: Colour camera and Mono camera, filter curves. |
| Filter in front | `channel_front_filter` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `none` | `channels` is `colour` or `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | A filter in front of the whole camera, such as a dual-band filter in front of a colour camera. Used with Channels: Colour camera and Mono camera, filter curves. |
| Red filter | `red_channel` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_red` | `channels` is `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The curve of the image's red filter. Used with Channels: Mono camera, filter curves. |
| Green filter | `green_channel` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_green` | `channels` is `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The curve of the image's green filter. Used with Channels: Mono camera, filter curves. |
| Blue filter | `blue_channel` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_blue` | `channels` is `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The curve of the image's blue filter. Used with Channels: Mono camera, filter curves. |
| Red centre | `red_centre` | Image Channels | real number from 300 to 1100 nm | `656.28` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The centre of the line in the image's red channel (H-alpha: 656.28 nm, SII: 672.4 nm). |
| Red width | `red_width` | Image Channels | real number from 1 to 50 nm | `7` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The full width of the red channel's filter. |
| Green centre | `green_centre` | Image Channels | real number from 300 to 1100 nm | `500.68` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The centre of the line in the image's green channel (OIII: 500.68 nm, H-alpha: 656.28 nm). |
| Green width | `green_width` | Image Channels | real number from 1 to 50 nm | `7` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The full width of the green channel's filter. |
| Blue centre | `blue_centre` | Image Channels | real number from 300 to 1100 nm | `500.68` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The centre of the line in the image's blue channel (OIII: 500.68 nm). |
| Blue width | `blue_width` | Image Channels | real number from 1 to 50 nm | `7` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The full width of the blue channel's filter. |
| Most spectra | `most_spectra` | Fine tuning | whole number from 0 to 20000 | `2000` | | The most catalogue spectra asked for, those of the brightest stars of the image; the others take their colours from BP - RP. More take longer to fetch the first time. |
| Search radius | `search_radius` | Fine tuning | real number from 0.5 to 50 px | `3` px | | How far from where the solution puts a catalogue star the star found in the image may lie. |
| Disagreement | `disagreement` | Fine tuning | real number from 2 to 20 | `4` | | How far, in standard deviations, a star's measured colour may lie from its catalogue colour before it is reported (an emission-line star, a variable, a wrong match); the catalogue's colour is kept. |
| Lowest signal to noise | `lowest_signal_to_noise` | Fine tuning | real number from 0 to 1000 | `10` | | Stars measured with a lower signal to noise ratio in any channel take no colour from their own light. |
| Saturation level | `saturation_level` | Fine tuning | real number from 0 to 1 | `0` | | The sample value at which the sensor clips; samples at or above it are not measured. 0 recognises saturated stars by their flat top alone. |
| Faintest | `faintest` | Fine tuning | real number from 2 to 100 | `5` | | How far above the noise a star's peak must stand to be found, in noise widths. |
| Largest | `largest` | Fine tuning | real number from 4 to 128 px | `16` px | | The size from which bright spots count as extended objects, not stars. |
| Kept curves | `kept_curves` | Fine tuning | text of at most 2000000 bytes that the program fills in; the window has no field for it | empty | | The imported curves these settings use, as they were when a step or an adjustment layer was made with them, so that it gives the same result whatever the folder of imported curves comes to hold. The program fills it in; empty, the curves are read from the folder. |

<!-- END GENERATED PARAMETERS broadband_star_colour -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU broadband_star_colour -->

The process runs on the CPU only.

<!-- END GENERATED GPU broadband_star_colour -->

## From the command line and Python

## Sources

## See also
