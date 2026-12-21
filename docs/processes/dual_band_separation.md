<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dual-Band Separation

This page is not written yet.

`dual_band_separation` · Menu: Channels · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS dual_band_separation -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Mixing | `matrix` | | one of `filter_bands`, `filter_curve`, `coefficients` | `coefficients` | | Where the response of each channel to each line comes from: the curves of the camera with the filter by its two bands or by its curve, or six coefficients given directly.<br>`filter_bands` (Curves, filter by its bands): The camera's curves and a filter of two bands of a centre and width.<br>`filter_curve` (Curves, filter as a curve): The camera's curves and the filter's own transmission curve.<br>`coefficients` (Coefficients): The response of red, green and blue to each line, given as numbers; by default each line in its own channels only. |
| Kind of camera | `camera` | Camera | one of `not_known`, `colour`, `curves` | `not_known` | `matrix` is `filter_bands` or `filter_curve` | How the colour camera is described: not known (the ideal bands), by its sensor, or by a curve for each channel and the sensor's efficiency. Used with Mixing: Curves. Set to `curves` by giving `sensor`, `red_filter`, `green_filter` or `blue_filter`, unless given.<br>`not_known` (Not known): The camera is not known: each channel takes the ideal band (blue 400 to 500 nm, green 500 to 600 nm, red 600 to 700 nm) with a flat efficiency, a rough start.<br>`colour` (Colour camera): A one-shot colour camera: its sensor stands for the curves of its red, green and blue pixels.<br>`curves` (Curves of each channel): The sensor's efficiency and a curve for each channel, such as imported ones. |
| Sensor | `colour_sensor` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe dual_band_separation` prints it | `ideal` | `camera` is `colour`, and `matrix` is `filter_bands` or `filter_curve` | The colour camera's sensor, by maker and model: one choice for the curves of its red, green and blue pixels. The curves of a colour sensor are the response of its red, green and blue pixels as the makers of cameras with that sensor publish them: the colour filters of the pixels and the sensor's efficiency together, so no sensor curve is added. The collection does not say which glass was in front when they were measured; where a curve ends (many end at about 700 nm, where the published graph ends) it counts as 0 beyond, as if a UV/IR cut were in front. Used with Kind of camera: Colour camera. |
| Protective glass | `glass` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe dual_band_separation` prints it | `none` | `camera` is `colour` or `curves`, and `matrix` is `filter_bands` or `filter_curve` | The window in front of the sensor: clear (anti-reflection coated only), a UV/IR cut window (400 to 700 nm), or a camera's built-in filter. Used with Kind of camera: Colour camera and Curves of each channel. |
| Sensor efficiency | `sensor` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe dual_band_separation` prints it | `flat_qe` | `camera` is `curves`, and `matrix` is `filter_bands` or `filter_curve` | The quantum efficiency of the sensor: Not known (flat) for channel curves that include it. Used with Kind of camera: Curves of each channel. |
| Red channel | `red_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe dual_band_separation` prints it | `ideal_red` | `camera` is `curves`, and `matrix` is `filter_bands` or `filter_curve` | The response of the camera's red pixels. Used with Kind of camera: Curves of each channel. |
| Green channel | `green_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe dual_band_separation` prints it | `ideal_green` | `camera` is `curves`, and `matrix` is `filter_bands` or `filter_curve` | The response of the camera's green pixels. Used with Kind of camera: Curves of each channel. |
| Blue channel | `blue_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe dual_band_separation` prints it | `ideal_blue` | `camera` is `curves`, and `matrix` is `filter_bands` or `filter_curve` | The response of the camera's blue pixels. Used with Kind of camera: Curves of each channel. |
| H-alpha centre | `ha_centre` | Dual-Band Filter | real number from 300 to 1100 nm | `656.28` nm | `matrix` is `filter_bands` | The centre of the filter's H-alpha band (H-alpha: 656.28 nm). |
| H-alpha width | `ha_width` | Dual-Band Filter | real number from 1 to 50 nm | `7` nm | `matrix` is `filter_bands` | The full width of the filter's H-alpha band. |
| O III centre | `oiii_centre` | Dual-Band Filter | real number from 300 to 1100 nm | `500.68` nm | `matrix` is `filter_bands` | The centre of the filter's O III band (\[O III\]: 500.68 nm; a band that reaches 495.89 nm passes the weaker line too). |
| O III width | `oiii_width` | Dual-Band Filter | real number from 1 to 50 nm | `7` nm | `matrix` is `filter_bands` | The full width of the filter's O III band. |
| Filter curve | `filter_curve` | Dual-Band Filter | one of a list that the program puts together when it runs; `starbench-cli describe dual_band_separation` prints it | `ideal_luminance` | `matrix` is `filter_curve` | The transmission curve of the dual-band filter, by maker and model, or one imported from its maker's data sheet. |
| Red, H-alpha | `red_ha` | Coefficients | real number from 0 to 10 | `1` | `matrix` is `coefficients` | The response of the red channel to H-alpha. |
| Green, H-alpha | `green_ha` | Coefficients | real number from 0 to 10 | `0` | `matrix` is `coefficients` | The response of the green channel to H-alpha. |
| Blue, H-alpha | `blue_ha` | Coefficients | real number from 0 to 10 | `0` | `matrix` is `coefficients` | The response of the blue channel to H-alpha. |
| Red, O III | `red_oiii` | Coefficients | real number from 0 to 10 | `0` | `matrix` is `coefficients` | The response of the red channel to O III. |
| Green, O III | `green_oiii` | Coefficients | real number from 0 to 10 | `1` | `matrix` is `coefficients` | The response of the green channel to O III. |
| Blue, O III | `blue_oiii` | Coefficients | real number from 0 to 10 | `1` | `matrix` is `coefficients` | The response of the blue channel to O III. |
| Red factor | `red_factor` | Channel Factors | real number from 0.01 to 100 | `1` | `matrix` is `filter_bands` or `filter_curve` | The factor the red channel was multiplied by after the exposure, such as by a colour calibration; 1 for an image as it was taken. |
| Green factor | `green_factor` | Channel Factors | real number from 0.01 to 100 | `1` | `matrix` is `filter_bands` or `filter_curve` | The factor the green channel was multiplied by after the exposure. |
| Blue factor | `blue_factor` | Channel Factors | real number from 0.01 to 100 | `1` | `matrix` is `filter_bands` or `filter_curve` | The factor the blue channel was multiplied by after the exposure. |
| Balmer decrement | `balmer_decrement` | Fine tuning | real number from 1.5 to 20 | `2.86` | `matrix` is `filter_bands` or `filter_curve` | H-alpha over H-beta, for a filter that passes H-beta (486.1 nm), whose light then counts as H-alpha's: 2.86 for a nebula without dust in front of it, more with dust. |
| Background level | `pedestal` | Fine tuning | real number from 0 to 100 sigma | `5` sigma | | Where the background of both results ends up, in units of the larger of their noises: 5 keeps hardly a background sample below 0, 0 leaves it at 0. Nothing is clipped either way. |
| Ceiling | `ceiling` | Fine tuning | real number from 1E-05 to 1 | `1` | | Samples brighter than this never count as background. Leave it at 1 unless the nebula fills most of the frame; then set it just above the brightness of the sky between the stars. |
| Kept curves | `kept_curves` | Fine tuning | text of at most 2000000 bytes that the program fills in; the window has no field for it | empty | | The imported curves these settings use, as they were when a step or an adjustment layer was made with them, so that it gives the same result whatever the folder of imported curves comes to hold. The program fills it in; empty, the curves are read from the folder. |

<!-- END GENERATED PARAMETERS dual_band_separation -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU dual_band_separation -->

The process runs on the CPU only.

<!-- END GENERATED GPU dual_band_separation -->

## From the command line and Python

## Sources

## See also
