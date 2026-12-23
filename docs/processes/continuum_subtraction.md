<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Continuum Subtraction

`continuum_subtraction` · Menu: Channels · Linear data: yes · GPU: CPU only

Continuum Subtraction takes the starlight out of a narrowband image and keeps the glowing gas. It
subtracts one or more broadband images of the same field, at a strength it measures from the stars.

## When to use it

- You want to add H-alpha to the red of a colour image without making its stars and galaxies redder.
- You want to see faint gas in a galaxy or in a crowded star field.

A narrowband filter passes more than its line. Stars, galaxies and dust shine at all wavelengths,
which is called the continuum, and a slice of this light gets through as well. A broadband image
shows nearly only the continuum. Subtracted at the right strength, it leaves the line.

All images must be linear, show the same field at the same size, and be registered onto each other
with [Star Alignment](../procedures/star_alignment.md).

### Which images to take

| Narrowband image | Continuum image | Channels of a colour image |
|---|---|---|
| H-alpha, S II | red | red |
| O III | green, or green and blue as two images | green, and blue |

A colour image serves too. Each channel switched on under **Colour Continuum** is then a candidate.
For O III in a nebula that is bright in H-alpha, switch **Blue channel** off: blue passes H-beta,
which has the shape of H-alpha, and this shape would be subtracted as well.

### What to do with the stars

| Star removal | Stars | Result |
|---|---|---|
| None | Keep stars | The images are subtracted as they are. Stars cancel to small residuals where their colour or shape differs. |
| any other | Without stars | The line alone, without stars. Take this to add the line to another image. |
| any other | Keep stars | The line without stars, and the narrowband image's own stars put back as they were. |

**Without stars** needs a star removal and is refused with **None**.

**Starless images given** takes starless images you made before, with any program. **StarNet** and
**StarXTerminator** run [Star Removal (StarNet)](starnet_star_removal.md) or [Star Removal
(StarXTerminator)](rc_astro_star_removal.md) in the same step, on the narrowband image and on each
continuum image with a weight above 0. Each needs its program set up; see [External
tools](../user/external-tools.md). Each run takes as long as the program needs for one image.

## In the program

**Continuum image** and the rows for a second and third one list the open images. The rows for
starless images appear with **Starless images given**. **Colour Continuum** is folded when the
window opens.

There is no preview: **Apply** measures the stars and reads the continuum images. After **Apply**, a
panel below the settings shows:

- the weight of every candidate with its error, and its share of the light of the stars;
- the stars used, rejected and left out, with the reasons;
- the scatter of the stars around the fit;
- how each continuum image lies on the narrowband image, and how wide its stars are;
- a plot of the light of the stars in the narrowband image over the fitted continuum. Good stars lie
  on the line; rejected ones are drawn hollow.

The history keeps what was measured: the step has **Weights** set to **Given**, with the numbers
under **Recorded Weights**. Applied again, on this or another image, it uses these numbers without
measuring. It still reads the continuum images. Undo and redo do not need them, because the history
also keeps the result. The process cannot be an adjustment layer.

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
| Given blur | `given_blur` | Recorded Weights | text of at most 200 bytes | empty | `weights` is `given`, and `match_star_sizes` is `true` | With Match star sizes: the standard deviation in pixels of the Gaussian that blurs the narrowband image, then each continuum image, separated by semicolons; empty for no blur. A value below 0.3 blurs nothing, and the largest is 100.<br>Examples: `0; 0.8` |
| Faintest star (S/N) | `faintest_snr` | Fine tuning | real number from 1 to 1000 | `20` | `weights` is `measure` | A star takes part when its signal to noise ratio reaches this in the narrowband image and in a continuum image. Lower it for a field with few bright stars; 20 by default. |
| Most stars | `most_stars` | Fine tuning | whole number from 10 to 100000 | `500` | `weights` is `measure` | The brightest stars of the narrowband image that are measured, at most. |
| Rejection | `rejection` | Fine tuning | real number from 2 to 10 | `4.685` | `weights` is `measure` | How far from the fit a star is rejected (Tukey's biweight), in units of its own uncertainty: its measurement error and the scatter of the stars together; 4.685 by default. Lower rejects more. |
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

**Match star sizes** makes the sharper images as blurred as the broadest one. Without it, stars of
different width leave dark rings or bright halos. Switch it off to keep the narrowband image sharp
when its stars are the smaller ones, best together with a star removal.

**Line correction** is a matter of scale: without it the line comes out a little too faint, by the
same factor everywhere. It is off by default because the curves of the filters are seldom known, and
a wrong share gives a wrong scale.

## Method

1. The brightest stars of the narrowband image are found and measured. The same stars are measured
   at the same places in every continuum image.
   Code: `engine/src/spectra/continuum_fit.cpp`, function `measure_continuum`.
2. The weights of the continuum images are fitted to the stars. A candidate that does not help gets
   0. Stars that do not fit, such as those with an emission line of their own, are rejected.
   Code: `engine/src/spectra/continuum_fit.cpp`, functions `fit_weights` and `non_negative`.
3. If a star removal is chosen, the starless images are read or made. Measured weights always
   come from the images with their stars.
   Code: `engine/src/processes/continuum_subtraction.cpp`, function `compute`.
4. The sharper images are blurred to the star size of the broadest.
   Code: `engine/src/processes/continuum_subtraction.cpp`, functions `measured_plan` and `blurred`.
5. The sky level of each image is measured and taken off. The weighted continuum is subtracted, and
   the sky level of the narrowband image is put back. With **Keep stars** after a star removal, its
   stars are added.
   Code: `engine/src/processes/continuum_subtraction.cpp`, functions `background` and `compute`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $j$ | a candidate: a continuum image with one channel, or a channel of a colour one; at most nine |
| $w_j$ | weight of the candidate, at least 0; `given_weights` if they are given |
| $i$ | a star |
| $y_i$, $x_{ij}$ | light of the star in the narrowband image and in candidate $j$ |
| $\delta y_i$, $\delta x_{ij}$ | standard deviations of the two |
| $m_i$ | fitted continuum of the star |
| $r_i$ | residual of the star |
| $\sigma_i$, $t_i$ | expected size of the residual, without and with the intrinsic scatter |
| $\beta_i$ | weight of the star against outliers, 0 to 1 |
| $s_j$ | share of candidate $j$ in the light of the stars used |
| $N$, $C_j$ | samples of the narrowband image and of the candidate |
| $N'$, $C'_j$ | the same after the star removal and the blur, where they are used |
| $N_0$ | narrowband sample after the star removal, not blurred |
| $b_N$, $b_j$ | sky level of $N'$ and of $C'_j$ |
| $f$ | share of the line that is subtracted with the continuum; parameter `line_share` if given |
| $L$ | sample of the result |
| $W$ | parameter `narrowband_width`, in nanometres |
| $T_j(\lambda)$, $\lambda_0$ | curve of the filter of candidate $j$, and the wavelength of the line |

### The stars

[Aperture photometry](../methods/aperture-photometry.md) gives $y_i$ and $x_{ij}$ with their errors.
Each image has its own aperture, with a radius of twice the median width of its stars, and a ring
from three to five times that width. So a star loses the same share of its light in every image, and
a difference in sharpness does not change the ratios. At most `most_stars` stars are measured.

A star is left out before the fit for the first of these reasons that holds:

1. no star lies within 3 pixels of its place in a continuum image;
2. it is saturated, which shows as a flat top;
3. it is blended with a neighbour;
4. its circle or ring reaches over the edge, or a pixel has no value;
5. its light is not above 0 in the narrowband image, or in none of the candidates;
6. its signal to noise ratio is below `faintest_snr` in the narrowband image, or in every candidate.

### The weights

A star has no line of its own, so its light in the narrowband image is a mixture of the continuum
images:

$$
m_i = \sum_j w_j x_{ij}, \qquad r_i = \ln \frac{y_i}{m_i}, \qquad w_j \ge 0
$$

Code: `engine/src/spectra/continuum_fit.cpp`, function `fit_weights`.
Source: [S1], section 4.1, and [S2], section 2.2, for the ratio of the stars with one continuum
image; [S6] for the weights of a blend of several, fitted by non-negative least squares; the
logarithm is Starbench's choice: it treats faint and bright stars alike.

The fit starts with one candidate alone, one with light above 0 in more than half of the stars. Of
these it is the one whose ratios $y_i / x_{ij}$ scatter least, by the median distance of their
logarithms from that of their median. This median is its weight. The rest of the fit follows the
[robust line fit](../methods/robust-line-fit.md#the-same-weights-in-other-fits), with these errors:

$$
\sigma_i^2 = \left(\frac{\delta y_i}{y_i}\right)^2 + \frac{\sum_j w_j^2 \thinspace \delta x_{ij}^2}{m_i^2}
$$

Code: `engine/src/spectra/continuum_fit.cpp`, function `fit_weights`.
Starbench's derivation: the error of a logarithm is the relative error, and independent errors add
as squares.

$\sigma_i$ is at least $10^{-9}$. A star whose $m_i$ is not above 0 has no residual and gets
$\beta_i = 0$.

The [intrinsic scatter](../methods/robust-line-fit.md#intrinsic-scatter) turns $\sigma_i$ into
$t_i$, and [Tukey's biweight](../methods/robust-line-fit.md#weights-and-repetition) of $r_i$, $t_i$
and the constant $c$ = `rejection` gives $\beta_i$. A star with $\beta_i = 0$ is rejected. New
weights $w_j$ then follow from the [least squares without negative
weights](../methods/least-squares.md#weights-that-must-not-be-negative):

$$
\min_{w_j \ge 0} \sum_i \frac{\beta_i}{t_i^2 m_i^2} \left(y_i - \sum_j w_j x_{ij}\right)^2
$$

Code: `engine/src/spectra/continuum_fit.cpp`, functions `fit_weights` and `non_negative`.
Source: [S3], chapter 23, for the least squares; [S4] and [S5] for $\beta_i$; $1/m_i^2$ is
Starbench's derivation: near the fit, $r_i$ is $(y_i - m_i)/m_i$.

This repeats until the weights no longer change within $10^{-12}$ of their sum, or 100 times. The
error of a weight above 0 comes from the [inverse of the normal
matrix](../methods/least-squares.md#errors-of-the-result) of the candidates above 0, with
$\beta_i = 1$ for every star used. It is not widened further, because $t_i$ already contains the
scatter. A weight at 0 has no error.

The share of a candidate is $s_j = \sum_i w_j x_{ij} / \sum_i m_i$ over the stars used. The scatter
shown is 1.4826 times the median of $\lvert r_i \rvert$ over the same stars. A value of 0.05 is
about 5 % of the light of a star.

Code: `engine/src/spectra/continuum_fit.cpp`, function `measure_continuum`.
Starbench's choice: the code gives no reason.

### The subtraction

The images are blurred as [PSF matching](../methods/psf-matching.md#the-blur) describes. A width
below 0.3 pixels in `given_blur` blurs nothing, and one above 100 is refused with a message. The sky
levels are [clipped medians](../methods/sky-background.md#the-clipped-median) with $k = 3$ and no
ceiling, measured after the blur. Then:

$$
L = b_N + \frac{N' - b_N - \sum_j w_j \thinspace (C'_j - b_j)}{1 - f}
$$

Code: `engine/src/processes/continuum_subtraction.cpp`, functions `background` and `compute`.
Source: [S1], section 4.1, and [S2], section 2.2, for subtracting the scaled continuum, and [S1] for
the division by $1 - f$; [S7] for the sky levels, through [Sky
background](../methods/sky-background.md); putting $b_N$ back is Starbench's choice: the result
keeps the background of the narrowband image.

With **Keep stars** after a star removal, the stars of the narrowband image are added, not scaled
and not blurred:

$$
L_{\text{stars}} = L + (N - N_0)
$$

Code: `engine/src/processes/continuum_subtraction.cpp`, function `compute`.
Starbench's choice: the stars stay as they were, while a subtraction with stars leaves only their
residuals.

### The share of the line

The broadband filter passes the line too, so a little of it is subtracted with the continuum. With
**From the filter curves** this share is computed:

$$
f = \sum_j s_j \thinspace \frac{W \thinspace T_j(\lambda_0)}{\int T_j(\lambda) \thinspace d\lambda}
$$

Code: `engine/src/processes/continuum_subtraction.cpp`, function `line_share_from_curves`.
Source: [S1], section 4.1, for the correction; the formula is Starbench's derivation: from a
continuum that is the same at all wavelengths and a narrowband filter that passes everything over
the width $W$ and nothing beside it.

Such a continuum fills the narrowband image over the width $W$ and the broadband one over
$\int T_j$. The weights make the two equal, and so multiply the broadband image by $W / \int T_j$.
The line is in it with the transmission $T_j(\lambda_0)$. The unknown scales of the images drop out.
A candidate whose $s_j$ or whose $\int T_j$ is not above 0 is left out of the sum.

$\lambda_0$ follows from `emission_line`: 656.28 nm, 500.68 nm or 671.64 nm. For S II this is one
line of the pair; the middle between its two lines, 672.4 nm, is the centre of the curves for S II
filters in the collection. $T_j$ is `continuum_filter`, `second_continuum_filter` or
`third_continuum_filter` for an image with one channel, and the curve of the channel in
`colour_sensor` for a colour image. A share of 0.9 or more is refused.

### Checks on the images

| What is found | What happens |
|---|---|
| fewer than `fewest_stars` stars, or fewer than a third, are found again in a continuum image | refused: the images are not registered |
| fewer than `fewest_stars` stars can be used, or all measured weights are 0 | refused |
| the median shift of the stars is above 0.5 pixels, or the shifts scatter by more than 0.5 pixels (standard deviation along one axis) | warning |
| the brighter and the fainter half of at least 10 stars give ratios that differ by more than about 10 % and three standard errors | warning: linear images do not do that |
| the sky level of an image lies from 0.2 to 1 | warning: the image looks stretched |

After a warning the result is computed all the same. With given weights no star is measured, so only
the last row applies. Given weights that are all 0 are accepted; nothing is subtracted then.

### Accuracy

The CPU computes in 64-bit arithmetic and rounds each sample once to a 32-bit float; the blur is
rounded on its own. `tests/continuum_subtraction_test.cpp` measures the process in a simulation:
star fields of 150 to 260 stars, with a nebula that only the narrowband image shows.

A known weight is found within three of its standard errors or 0.3 %, whichever is larger, and stars
with an emission line of their own are not used. For stars 3 and 4.5 pixels wide, the matching at
least halves the largest residual at the stars. The recorded weights give the same result as the
measurement, bit for bit on the CPU, with any number of threads.

## Edge cases, NaN and colour

- NaN: a pixel without a value in the narrowband image, or in a continuum image with a weight above
  0, is NaN in the result. After a star removal the starless images count in their place, and with
  **Keep stars** the narrowband image as well. The blur does not fill such pixels and leaves them
  out of their neighbours.
- Values outside 0 to 1: nothing is clipped. Noise below the sky level stays, as a linear image
  needs it.
- Mono images: the narrowband image must have one channel. Take the channel of the line out of a
  colour image with [Split Channels](../procedures/channels.md) first.
- A continuum image has one channel or three, and the size of the narrowband image. The process does
  not resample. For an image with three channels at least one of them must be switched on.
- Starless images must have the size and the channels of the images they were made from. Every
  continuum image that is named needs one, also if its weight turns out to be 0.
- Star removal that is not installed or not set up: the step stops with the message of that process,
  and the image stays as it was. Nothing is installed.
- Given weights: there must be one number for each candidate, in the order of the images. **From the
  filter curves** needs measured weights and is refused with given ones.
- Selection and mask: the stars and the sky are measured on the whole image. A selection mixes the
  result with the old sample by its weight, and a pixel outside it keeps its bits.
- Flux calibration: the process does not count as one that keeps the scale, so the keywords of [Flux
  Calibration](flux_calibration.md) are removed from the result.

## GPU

<!-- BEGIN GENERATED GPU continuum_subtraction -->

The process runs on the CPU only.

<!-- END GENERATED GPU continuum_subtraction -->

[GPU exactness](../methods/gpu-exactness.md) describes the general rule. Finding and measuring the
stars has no path for a GPU device, and the blur inside this process runs on the CPU as well. A star
removal program decides for itself what it runs on.

## From the command line and Python

- `starbench-cli apply continuum_subtraction ha.xisf line.xisf --continuum red.xisf`; the other
  images are given as paths. See [Command line](../cli.md).
- `starbench.subtract_continuum(ha, {"R": red}, continuum="R")` leaves `ha` as it is; see
  [Python](../python.md). The dictionary holds the other images under the names that the settings
  use. The call returns a dictionary with the result as `image`, the settled settings as
  `parameters`, and the weights, stars, alignment and warnings.

## Sources

- [S1] P. A. James et al., "The Hα galaxy survey. I. The galaxy sample, Hα narrow-band observations
  and star formation parameters for 334 galaxies", A&A 414 (2004), 23-43, section 4.1. Used for:
  the scale from the stars with a red image under H-alpha, and the correction for the line in the
  broadband filter.
- [S2] E. Schinnerer et al., "The Gas-Star Formation Cycle in Nearby Star-forming Galaxies. I.
  Assessment of Multi-scale Variations", ApJ 887 (2019), 49, section 2.2. Used for: the scale from
  the stars, and blurring the sharper image before the subtraction.
- [S3] C. L. Lawson and R. J. Hanson, "Solving Least Squares Problems", Prentice-Hall, 1974, chapter
  23. Used for: weights that are not negative.
- [S4] A. E. Beaton and J. W. Tukey (1974). Used for: the biweight.
- [S5] P. W. Holland and R. E. Welsch (1977). Used for: its constant 4.685.
- [S6] Seti Astro Suite Pro (Franklin Marek, GPL-3.0), which describes its blend of references. Used
  for: the weights of a blend of several continuum images, fitted by non-negative least squares,
  which is the same as in that program; no code of it is used.
- [S7] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", A&AS 117 (1996), 393.
  Used for: the sky levels.

The full titles of [S4] and [S5] are on the page [Robust line
fit](../methods/robust-line-fit.md#sources).

## See also

- [Add Narrowband](add_narrowband.md), to put the line into a colour image
- [Dual-Band Separation](dual_band_separation.md), H-alpha and O III from one exposure of a colour
  camera
- [Linear Fit](linear_fit.md), to bring two images to one level
- [Aperture photometry](../methods/aperture-photometry.md), [Robust line
  fit](../methods/robust-line-fit.md) and [PSF matching](../methods/psf-matching.md), the methods
  used here
