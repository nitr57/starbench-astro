<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dual-Band Separation

This page holds text moved from the former documentation and is not rewritten yet.

`dual_band_separation` · Menu: Channels · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1776-1793 -->

Process › Channels › Dual-Band Separation separates H-alpha and O III in a linear colour image
taken through a dual-band filter. Every channel of a colour camera sees some of both lines; choose
your camera (its sensor by maker and model, and its protective glass) and the filter's two bands
(or its curve) and the process takes that
crosstalk off, solving each pixel from all three channels weighted by their measured noise, after
each channel's background. Use Curves of Its Calibration takes the camera and factors of the
image's Spectrophotometric Colour Calibration; for an image saved and opened again, the curves its
header remembers, and you give the factors. With Result "Change the target image", Apply puts
H-alpha into red and O III into green and blue; with "Open the lines as new images" it opens them
as new images, `NAME_Ha` and `NAME_OIII`, with the header and plate solution, for Combine
Channels, Pixel Math or Linear Fit. The console says how much noise the separation costs and
warns about curves that hardly tell the lines apart. Without curves the defaults take H-alpha
from red and O III from green and blue, weighted by their noise. Debayer the image with the
bilinear or superpixel method: RCD and VNG mix the noise of the channels, and the console warns
when it finds that. `starbench-cli separate-dual-band` and `starbench.separate_dual_band` do the
same. A step or an adjustment layer keeps the imported curves it uses as they were when it was
made, so importing a curve again or removing it changes nothing of it; the layer's window says
when an imported curve differs now or is gone, and Take Imported Curves takes the imported one.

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

<!-- MOVED FROM docs/architecture.md 7975-8066 -->

A colour camera behind a dual-band filter records H-alpha mostly in red and O III mostly in green
and blue, but each channel sees some of both lines: the colour filters of a Bayer sensor overlap.
`starbench/dual_band.h` (`engine/src/channels/dual_band.cpp`) separates the two lines with the
response of each channel to each line, and the process `dual_band_separation`
(`engine/src/processes/dual_band_separation.cpp`) offers it with its parameters.

**The lines.** H-alpha (656.28 nm) is one unknown, with H-beta (486.13 nm), where the filter passes
it, at 1 / the Balmer decrement of its light (2.86 for Case B recombination at 10^4 K, Osterbrock
and Ferland, *Astrophysics of Gaseous Nebulae and Active Galactic Nuclei*, 2006; more behind dust,
a parameter). O III is the other, [O III] 500.68 nm with 495.89 nm at 1 / 2.98 of it where the
band reaches it (the ratio of their transition probabilities, Storey and Zeippen 2000, MNRAS 312,
813). The [N II] lines at 654.80 and 658.34 nm lie in every H-alpha band and count as H-alpha:
they cannot be told from it with three channels whose response is the same there. The other
lines of the table (He I 587.6, [O I] 630.0, [S II] 671.6 and 673.1 nm) are not separated; one that
a filter passes (above 1 % of its largest transmission) gets a warning that says how much of a
unit of it ends up in each result.

**The matrix.** With r_c(l) = l x channel_c(l) x filter(l) x sensor(l) x k_c (the factor l
counts photons of the same energy; k_c is a factor the channel was multiplied by since, such as
that of a colour calibration), A_cH = r_c(656.28) + r_c(486.13) / decrement and A_cO = r_c(500.68)
+ r_c(495.89) / 2.98, scaled so that the largest entry is 1. Both results are then on one scale:
their ratio is that of the lines' energy in front of the filter. The curves are those of the
colour calibration (`starbench/spectral_curves.h`), described the same way (`camera`: not
known, a colour camera by its sensor with its glass, or curves of each channel, which the old
settings imply; `engine/src/processes/camera_description.h`), with the glass as a last factor.
The window takes the camera and factors of the image's latest colour calibration step, or
without one the curves its header keywords remember (CALSENS, CALFRONT, CALRED, CALGREEN,
CALBLUE, CALGLASS), which keep no factors; a colour sensor's three curves with a flat sensor
become that colour camera. A step or an adjustment layer keeps the imported curves it reads with
its settings ("Settled curves" above), so that a curve imported again or removed afterwards changes
nothing of it; the window of such a layer names the kept curves, says in one line which differ
from the imported ones of the same identifier now or are gone, and Take Imported Curves puts the
imported ones in place of those that differ, one step that computes the layer again. The filter
is a curve, or
two bands of a centre and width (`dual_band_filter`). The six numbers can also be given directly;
their defaults, each line in its own channels only (red for H-alpha, green and blue for O III),
make the plain assignment with noise weights, which is the default of the process: the curves
take the crosstalk off and are chosen on purpose. No table of the responses of particular
sensors is part of Starbench; such tables were not taken from other programs.

**The solution.** Each channel's background is its clipped median (the median and 1.4826 x MAD
of the samples within 3 sigma, repeated until it settles, as `neutral_background` measures it)
and is taken off first. Every pixel is then solved for (H, O) by weighted least squares:
x = (A^T W A)^-1 A^T W (y - b). The weights are 1 / variance of each channel's noise at the scale
of blocks of s x s pixels, s = min(width, height) / 32 between 1 and 8, from the MAD of the
differences of horizontally neighbouring background blocks (blocks whose means lie within 3
times the spread of all block means of the clipped median in every channel); the noise of single
pixels would weight a debayered image wrongly, since interpolation smooths red and blue, whose
photosites are a quarter of the sensor's, more than green, whose photosites are half. The same
differences give the correlation of each pair of channels (from the spreads of the sums and
differences of the normalised differences, Gnanadesikan and Kettenring 1972); above 0.5 a warning
says that the debayering mixed the channels' noise. The result's noise is that of the pixel noise
through the solution, and the amplification sqrt((N^-1)_kk N_kk) says how much the separation
multiplies it against a line alone; 2 or more gives a warning, 10 or more, or a singular matrix,
a refusal (also before the image is measured, with equal weights). A channel that sees neither
line (both entries below 0.01) takes no part, with a warning.

**Background and the sign.** Nothing is clipped: a pixel is the solution, negative or not, plus a
pedestal, the same in both results, of 5 x the larger result noise (a parameter, 0 to 100), so
that the background of each result lies at the pedestal and its noise stays above 0. A sample
that is not finite in any channel gives NaN in both results.

**The continuum.** Light of stars and reflection nebulae passes the same two bands and counts in
the band it passes, as two mono filters of those bands would record it. A flat continuum as a third
unknown is solvable in principle with three channels, but its column is nearly a combination of
the other two: the report states the factor by which its noise would grow (about 50 for the
made-up camera of the tests), so the continuum is not solved for. The plain assignment, H-alpha =
red, leaves the O III band's starlight that red sees in H-alpha; the separation moves it to O III.

**Outputs.** The process keeps the size and the linearity and puts H-alpha into red and O III into
green and blue (HOO), with the report as the step's messages and the solution as its findings
(`DualBandSolution`; MCP's `apply_process` returns it as `dual_band`). `separate_dual_band` gives
the two lines as one-channel images with the colour image's header and astrometric solution,
FILTER `Ha` and `OIII` and a HISTORY entry: `starbench-cli separate-dual-band <input> <folder>`
writes `NAME_Ha` and `NAME_OIII`, `starbench.separate_dual_band(image, **parameters)` returns them
with the solution's numbers, and the process window's Result "Open the lines as new images" opens
them as new images, by the path LRGB Combination's "Make a new image" takes
(`ChannelCommands::make_new_images`). Their FILTER keywords let Combine Channels' presets find
them; Linear Fit brings one line to the level of the other. There is no GPU kernel: the
measurement dominates, and the solution is a 3 x 3 affine map.

**Raw mosaic or debayered.** A photosite sees one channel, so no pixel of a raw mosaic can be
solved by itself; neighbours are needed either way. The separation is linear, so with a linear
debayering (Debayer's `superpixel` and `bilinear`) it gives the same expectation as a separation
of the mosaic's 2 x 2 cells; the difference is the noise. Superpixels keep the channels' noise
independent at half the resolution, bilinear interpolation smooths it per channel (which the block
weights take into account), and the methods that interpolate red and blue by colour differences
(`rcd`, `vng`) correlate it and add their own patterns, which the correlation warning catches and
names. So separating a debayered image costs nothing
over the mosaic when the debayering is linear, and Starbench separates debayered images
(Buades and Duran 2018, arXiv:1812.11207, on demosaicking noisy images; Guo et al. 2024,
arXiv:2408.06684, on joint demosaicking and denoising).

<!-- MOVED FROM docs/architecture.md 8079-8096 -->

**Tests** (`tests/dual_band_test.cpp`, `python/tests/test_dual_band.py`,
`app/tests/dual_band_window_test.cpp`, the CLI tests in `tests/CMakeLists.txt`) build a field of a
made-up camera (overlapping Gaussian channels with floors) behind a filter of two bands: H-alpha
in a disc, O III in a ring, both in a second disc, a sky per channel, 40 stars of black bodies
from 3000 to 12000 K through the same curves, and Gaussian noise of different levels per channel.
They check the matrix against a hand computation (with and without 495.9 nm, with H-beta at two
decrements) and the lines passed; each line back to the noise the channels' noise gives through
the solution (within 4 %) and the stated noise (within 8 %) in every region; no trace of one line
in the other's region beyond 4 standard errors; the background at the pedestal but for the error
of the measured backgrounds (within 0.15 of the noise in the field with nebulae over a fifth of
it); the plain assignment's leaks (11.5 % of O III in H-alpha and 8.3 % of H-alpha in O III for
that camera) and its noise (H-alpha 1 % lower, O III 14 % higher than the separation's); no ring
around stars, also with wider star profiles in green and blue, deeper than the plain
assignment's beyond 1 % of a star's peak; weights of about 2 : 1 for green on a bilinearly
debayered mosaic of uniform noise; the correlation warning; singular and nearly singular
matrices refused and a poor one warned about; a blind channel; a mono image refused; given
coefficients; threads, cancellation, special values; and the header, filters and solution of the
two images.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU dual_band_separation -->

The process runs on the CPU only.

<!-- END GENERATED GPU dual_band_separation -->

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 8068-8077 segments 1, 2 reworded, 3, 4, 5 reworded -->

**Sources.** Other dual-band extractions were studied in their published documentation and, for
open-source ones, their code: Siril's `extract_HaOIII` (`src/algos/extraction.c`, GPL-3.0-or-later,
https://gitlab.com/free-astro/siril); VeraLux Alchemy (R. Paterniti,
GPL-3.0-or-later, https://gitlab.com/free-astro/siril-scripts, folder VeraLux) solves a 2 x 2
system from a table of sensor responses, which gave the idea of removing the crosstalk but whose
table and code were not taken; Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
https://github.com/setiastro).

## See also
