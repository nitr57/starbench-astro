<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Continuum Subtraction

This page holds text moved from the former documentation and is not rewritten yet.

`continuum_subtraction` · Menu: Channels · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1797-1808 -->

Process › Channels › Continuum Subtraction takes the stars and the rest of the continuum out of a
linear narrowband image (H-alpha, O III, S II), so that only the emission line stays, for example
to add H-alpha to the red of an RGB image. Choose one or more registered broadband images of the
same field among the open images, or a colour image whose channels serve (green and blue for
O III). The weights come from the brightest stars, measured in every image and fitted with stars
of their own line left out; a continuum image that does not help gets 0. Star removal chooses
what is subtracted: the images as they are, starless images you made, or a run of StarNet or
StarXTerminator, if set up, on each image in the same step. Keep stars puts the narrowband
image's own stars back; Without stars gives the starless line. The panel shows the weights, the
stars used and the plot of the fit; the history keeps the weights, so the step applies again
without measuring. `starbench-cli apply continuum_subtraction` and `starbench.subtract_continuum`
do the same.

## Parameters

<!-- BEGIN GENERATED PARAMETERS continuum_subtraction -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Continuum image | `continuum` | | text of at most 1024 bytes: the name of an image | empty | | The broadband image of the same field whose continuum is subtracted: in the program the name of an open image, on the command line the path of a file. A grey image (a red filter for H-alpha and S II, green for O III) or a colour image whose channels are used. Its width and height must be those of the narrowband image.<br>Examples: `R` |
| Second continuum image | `second_continuum` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | A further broadband image, if the continuum lies in two filters (green and blue for O III). Its weight is measured from the stars with the others; none by default.<br>Examples: `G` |
| Third continuum image | `third_continuum` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | A third broadband image, as the second; none by default.<br>Examples: `B` |
| Star removal | `star_removal` | | one of `none`, `given`, `starnet`, `starxterminator` | `none` | | What the subtraction runs on: the images as they are, or starless images, given or made in this step by a star removal program. The weights are always measured on the images with their stars.<br>`none` (None): Subtracts the images as they are; the stars cancel to small residuals.<br>`given` (Starless images given): Subtracts the starless images named below, made by any program from the same images.<br>`starnet` (StarNet): Runs Star Removal (StarNet) on the narrowband image and on each continuum image with a weight above 0. StarNet2 is a separate program that you install.<br>`starxterminator` (StarXTerminator): Runs Star Removal (StarXTerminator) on the narrowband image and on each continuum image with a weight above 0. StarXTerminator is a separate, commercial program that you install and license. |
| Starless narrowband image | `starless_narrowband` | | text of at most 1024 bytes: the name of an image | empty | `star_removal` is `given` | The narrowband image without its stars, made from the image this process acts on.<br>Examples: `Ha starless` |
| Starless continuum image | `starless_continuum` | | text of at most 1024 bytes: the name of an image | empty | `star_removal` is `given` | The continuum image without its stars, with the same channels.<br>Examples: `R starless` |
| Starless second continuum | `starless_second_continuum` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | `star_removal` is `given` | The second continuum image without its stars; needed when a second continuum image is named.<br>Examples: `G starless` |
| Starless third continuum | `starless_third_continuum` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | `star_removal` is `given` | The third continuum image without its stars; needed when a third continuum image is named.<br>Examples: `B starless` |
| Stars | `stars` | | one of `keep`, `without` | `keep` | | Keep stars: the line image with the narrowband image's own stars, or, without a star removal, the subtraction of the images as they are. Without stars: the starless line image, which needs a star removal.<br>`keep` (Keep stars): The narrowband image's stars stay as they were.<br>`without` (Without stars): The starless line image. |
| Match star sizes | `match_star_sizes` | | `true` or `false` | `true` | | On: the images whose stars are sharper are blurred to the size of the broadest before subtracting, which avoids rings around the stars. Off keeps every image as sharp as it is. |
| Red channel | `red_channel` | Colour Continuum | `true` or `false` | `true` | | On: the red channel of a colour continuum image is a candidate for the continuum. It passes H-alpha and S II. |
| Green channel | `green_channel` | Colour Continuum | `true` or `false` | `true` | | On: the green channel of a colour continuum image is a candidate for the continuum. It passes O III. |
| Blue channel | `blue_channel` | Colour Continuum | `true` or `false` | `true` | | On: the blue channel of a colour continuum image is a candidate. It passes H-beta, whose shape follows H-alpha: switch it off for an O III image of a nebula bright in H-alpha. |
| Weights | `weights` | Recorded Weights | one of `measure`, `given` | `measure` | | Measure takes the weights from the stars. Given takes them from Given weights; the history stores every measurement in this form.<br>`measure` (Measure): Measures the weights from the stars.<br>`given` (Given): Uses Given weights and Given blur; nothing is measured. |
| Given weights | `given_weights` | Recorded Weights | text of at most 400 bytes | `0` | `weights` is `given` | One weight per candidate, at least 0, separated by semicolons: per continuum image in order, one for a grey image and one per channel switched on for a colour image. A single grey continuum image takes one number, the scale.<br>Examples: `0.085`; `0.05; 0.02` |
| Given blur | `given_blur` | Recorded Weights | text of at most 200 bytes | empty | `weights` is `given`, and `match_star_sizes` is `true` | With Match star sizes: the standard deviation in pixels of the Gaussian that blurs the narrowband image, then each continuum image, separated by semicolons (0 for none); empty for no blur.<br>Examples: `0; 0.8` |
| Faintest star (S/N) | `faintest_snr` | Fine tuning | real number from 1 to 1000 | `20` | `weights` is `measure` | A star takes part when its signal to noise ratio reaches this in the narrowband image and in a continuum image. Lower it for a field with few bright stars; 20 by default. |
| Most stars | `most_stars` | Fine tuning | whole number from 10 to 100000 | `500` | `weights` is `measure` | The brightest stars of the narrowband image that are measured, at most. |
| Rejection | `rejection` | Fine tuning | real number from 2 to 10 | `4.685` | `weights` is `measure` | How far from the fit, in robust standard deviations, a star is rejected (Tukey's biweight); 4.685 by default. Lower rejects more. |
| Fewest stars | `fewest_stars` | Fine tuning | whole number from 3 to 10000 | `10` | `weights` is `measure` | The process refuses when fewer stars can be used, or when fewer stars of the narrowband image are found in a continuum image. |
| Line correction | `line_correction` | Line in the Continuum | one of `none`, `from_curves`, `given` | `none` | | Whether the line image is divided by 1 - f for the share f of the line that the broadband filters pass and the subtraction takes away.<br>`none` (None): No correction (f = 0).<br>`from_curves` (From the filter curves): f from the narrowband width and the curves of the continuum filters, with the weights measured from the stars.<br>`given` (Given): f as given in Line share. |
| Emission line | `emission_line` | Line in the Continuum | one of `h_alpha`, `oiii`, `sii` | `h_alpha` | `line_correction` is `from_curves` | The line of the narrowband image.<br>`h_alpha` (H-alpha 656.3 nm): Hydrogen-alpha.<br>`oiii` (O III 500.7 nm): Doubly ionised oxygen.<br>`sii` (S II 671.6 nm): Singly ionised sulphur. |
| Narrowband width | `narrowband_width` | Line in the Continuum | real number from 1 to 50 nm | `7` nm | `line_correction` is `from_curves` | The full width of the narrowband filter, in nanometres. |
| Continuum filter | `continuum_filter` | Line in the Continuum | one of a list that the program puts together when it runs; `starbench-cli describe continuum_subtraction` prints it | `ideal_red` | `line_correction` is `from_curves` | The filter of a grey continuum image. |
| Second continuum filter | `second_continuum_filter` | Line in the Continuum | one of a list that the program puts together when it runs; `starbench-cli describe continuum_subtraction` prints it | `ideal_red` | `line_correction` is `from_curves` | The filter of a grey second continuum image. |
| Third continuum filter | `third_continuum_filter` | Line in the Continuum | one of a list that the program puts together when it runs; `starbench-cli describe continuum_subtraction` prints it | `ideal_red` | `line_correction` is `from_curves` | The filter of a grey third continuum image. |
| Colour sensor | `colour_sensor` | Line in the Continuum | one of a list that the program puts together when it runs; `starbench-cli describe continuum_subtraction` prints it | `ideal` | `line_correction` is `from_curves` | The sensor of a colour continuum image, whose curves give its channels' response to the line. |
| Line share | `line_share` | Line in the Continuum | real number from 0 to 0.9 | `0` | `line_correction` is `given` | The share f of the line in the subtracted continuum, from 0 to 0.9; the line image is divided by 1 - f. |

<!-- END GENERATED PARAMETERS continuum_subtraction -->

## Method

<!-- MOVED FROM docs/architecture.md 8100-8159 -->

A narrowband filter passes the continuum of stars, galaxies and dust as well as its line. The
process `continuum_subtraction` (`engine/src/processes/continuum_subtraction.cpp`) subtracts it
with registered broadband images of the field; `starbench/continuum.h`
(`engine/src/spectra/continuum_fit.cpp`) measures the weights.

**The weights.** The brightest stars of the narrowband image (at most Most stars, 500) are
measured by aperture photometry, and at the same places in every continuum image, each image with
its own aperture (2 FWHM) and ring (3 to 5 FWHM), as the colour calibration measures them. One
candidate per grey continuum image, one per channel switched on of a colour one. A star has no
line of its own, so y = sum_j w_j x_j, w_j >= 0. The fit runs in r = ln(y / sum_j w_j x_j): a
start from the single candidate whose median ratio leaves the least robust spread, then Tukey's
biweight (c = 4.685) with the scatter beyond the errors (`detail::intrinsic_scatter`, shared with
the colour fit), and non-negative least squares (Lawson and Hanson 1974, chapter 23) solved
exactly over every set of free candidates (at most nine), until the weights settle. Errors come
from the inverse normal matrix of the free candidates. Stars are left out before the fit as
saturated, blended, at the edge, not found within 3 pixels in a continuum image, not positive,
or fainter than S/N 20 in the narrowband image or in every candidate; the fit's outliers are
rejected. A candidate at 0 is said to not help. Single reference: N. A. James et al., A&A 414
(2004) 23, section 4.1 (the R continuum under H-alpha); E. Schinnerer et al., ApJ 887 (2019) 49,
section 2.2.

**Checks.** The median shift of the matched centres above 0.5 pixel, or a spread of them above
0.5, is a caution; fewer than Fewest stars (10) matched, or fewer than a third of the narrowband
image's stars, is a refusal (the images are not registered), and so are fewer than Fewest stars
used. A ratio of the brighter to the fainter half of the stars that differs by more than 10 %
and three standard errors is a caution: linear images keep the ratio, stretched ones do not. A
background (clipped median, `detail::clipped_background`, shared with Dual-Band Separation) of
0.2 or more in an image with stars is a caution that it looks stretched. The result is computed
all the same.

**The subtraction.** L = b_N + (N' - b_N - sum_j w_j (C'_j - b_j)) / (1 - f), with b the clipped
background of each plane subtracted, so that the result keeps the narrowband background and
nothing is clipped. N' and C'_j are the images as they are, or starless ones. Star sizes are
matched by default: every image whose stars are sharper than the broadest is blurred by
`gaussian_blur` with sigma = sqrt(FWHM_max^2 - FWHM^2) / 2.3548 (Schinnerer et al. 2019 convolve
the sharper image to the broader), not below 0.3 pixel. f, the share of the line that the
broadband filters pass and the subtraction takes away, is 0 by default; from the curves
f = sum_j s_j W T_j(line) / integral T_j (a flat continuum, a rectangular narrowband filter of
width W, s_j the candidate's share of the stars' fitted continuum), as James et al. correct for
the H-alpha their R filter passes; or given.

**Stars.** The weights are always measured on the images with their stars. Star removal "none"
subtracts the images as they are; "given" reads starless images named by the user; StarNet and
StarXTerminator run their bridges' processes (`starnet_star_removal` with the starless result
and `--linear`, `rc_astro_star_removal` with its defaults) on the narrowband image and on each
continuum image with a weight above 0, inside the one step: one entry in the history, one undo,
and the command line and Python run the same. A bridge that is not set up refuses the step in its
own words; nothing is installed. Keep stars is the line image plus the narrowband image's own
stars, N - N_starless, unscaled and unblurred, rather than the subtraction of the images as they
are, whose stars are only residual rings; without a star removal Keep stars is that subtraction
and Without stars is refused.

**History.** A document settles a measuring step into given weights, blur and share
(`Process::settle`); the settled step still reads the continuum images, so the document keeps
its result and does not compute it again (`Document` keeps the images of a step whose settled
parameters still need them). The findings (`ContinuumSubtraction`) go to the window's panel
(`app/src/continuum_panel.h`: weights, stars, scatter, alignment, and a plot of the narrowband
flux against the fitted continuum) and to MCP's `apply_process` as `continuum`.
`starbench.subtract_continuum(image, images, **parameters)` measures, settles and applies as a
document does.

<!-- MOVED FROM docs/architecture.md 8169-8177 -->

**Tests** (`tests/continuum_subtraction_test.cpp`, `python/tests/test_continuum_subtraction.py`,
`app/tests/continuum_window_test.cpp`) render star fields whose narrowband stars are a known
share of the broadband ones (or a known blend of two) on a nebula only the narrowband image shows.
They check the scale within its error, two weights and a colour image with a useless channel,
stars with their own line rejected, star sizes matched, an image not registered refused and a
shift of a pixel said, refusals of sizes and settings, the settled step bit for bit and in a
document with undo and replay, the formula with and without stars on given starless images,
StarNet and StarXTerminator through the fake tool (two runs for two images, the same result as
their starless images given), and threads.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU continuum_subtraction -->

The process runs on the CPU only.

<!-- END GENERATED GPU continuum_subtraction -->

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 8161-8167 segments 1, 3, 5 -->

**Sources.** Besides the papers above, the documentation and continuum calibration of Seti Astro
Suite Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro,
`src/setiastro/saspro/docs/continuum_subtract.html`) and the Siril
script `processing/ContinuumSubtraction.py` (GPL-3.0, Adrian Knagg-Baugh and Dave Lindner,
https://gitlab.com/free-astro/siril-scripts) were read
for comparison. No code was taken from them.

## See also
