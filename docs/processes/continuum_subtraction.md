<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Continuum Subtraction

This page is not written yet.

`continuum_subtraction` · Menu: Channels · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU continuum_subtraction -->

The process runs on the CPU only.

<!-- END GENERATED GPU continuum_subtraction -->

## From the command line and Python

## Sources

## See also
