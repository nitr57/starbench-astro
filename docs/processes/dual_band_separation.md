<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dual-Band Separation

`dual_band_separation` · Menu: Channels · Linear data: yes · GPU: CPU only

A dual-band filter lets the light of H-alpha and of O III onto a colour camera at the same time.
Dual-Band Separation takes the two lines apart again. The result is a colour image with H-alpha in
red and O III in green and blue, or one image for each line.

## When to use it

- You photographed a nebula with a colour camera and a dual-band filter, and want to process its two
  lines separately.
- The H-alpha of such an image shows shapes that belong to O III, or the other way round.

The colour filters on the pixels of a camera overlap. Red sees a little O III, green and blue see a
little H-alpha. Splitting the channels leaves this crosstalk in. The process works out how much of
each line each channel sees and takes it off.

Use it on the linear image, after [Gradient Removal](gradient_removal.md) and before any stretch.

### Where the responses come from

**Mixing** says how the process learns what the channels see:

| Mixing | Take it when | Crosstalk |
|---|---|---|
| Coefficients | you know nothing about the camera, or have measured the six numbers yourself | With the defaults it stays: H-alpha is red, O III is the mean of green and blue, weighted by their noise. |
| Curves, filter by its bands | you know the sensor and the widths printed on the filter | taken off |
| Curves, filter as a curve | you also have the transmission curve of the filter | taken off |

With curves, **Kind of camera** is best set to **Colour camera** with your sensor. **Not known**
takes ideal channels that do not overlap, which is only a rough start. The list **Sensor** offers
the colour sensors whose curves the program has; see [Spectral
curves](../procedures/spectral_curves.md).

### Which debayering to take

[Debayer](../procedures/debayer.md) with **Bilinear** or **Superpixel**. Both keep the noise of the
three channels apart. **RCD** and **VNG** interpolate across the channels and mix their noise. The
weights below are then no longer the best and the noise stated is too low; a warning says so.

The separation starts from the debayered image, not from the raw mosaic. A photosite sees one
channel only, so its neighbours are needed in any case.

## In the program

**Result**, above the settings, chooses between **Change the target image** and **Open the lines as
new images**. The second leaves the target as it is and opens two images, named after it with `_Ha`
and `_OIII`. They have its header and plate solution. Their `FILTER` keywords tell [Combine
Channels](../procedures/channels.md) which line is which.

The rows of the camera appear only when they are needed. The rows of the filter, the coefficients
and the factors that the chosen **Mixing** does not use are greyed out. Below the settings are:

- a suggestion for the camera, if the header of the image names one;
- **Import Curve...**, for the curve of a filter, a channel or a sensor from a text file; see
  [Spectral curves](../procedures/spectral_curves.md);
- **Use Curves of Its Calibration**, which takes the camera and the factors from the image's latest
  [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md). For an image
  that was saved and opened again it takes the curves its header remembers. The header holds no
  factors, so give those yourself. The button also takes the filter in front of the camera, if the
  calibration had one, and then sets **Mixing** to **Curves, filter as a curve**. Without such a
  filter it changes **Coefficients** to **Curves, filter by its bands**.

The preview computes the whole image at full size. The process can also be an adjustment layer. The
console shows the report: the responses, the backgrounds, the noise, what the separation costs in
noise, and warnings.

A step or a layer keeps the imported curves it uses. If you import a curve again or remove it, the
result does not change. The window of such a layer then says which curves differ or are gone, and
**Take Imported Curves** takes the present ones.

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

The factors matter only if the channels were multiplied after the exposure, for example by a colour
calibration. The camera's curves describe the image as it was taken.

**Balmer decrement** acts only if the filter passes H-beta. Dust dims H-beta more than H-alpha, so
the value is higher for a nebula behind dust.

## Method

1. The response of each channel to each line is read off the curves, or taken from the coefficients.
   Code: `engine/src/channels/dual_band.cpp`, function `dual_band_matrix`.
2. The sky level of each channel is measured.
   Code: `engine/src/channels/dual_band.cpp`, function `solve_dual_band`.
3. The noise of each channel is measured on blocks of pixels in the sky. It gives the weights: a
   channel with less noise counts more.
   Code: `engine/src/channels/dual_band.cpp`, function `block_noise`.
4. Responses and weights give six fixed factors, the same for every pixel. The process stops here if
   the channels cannot tell the lines apart.
   Code: `engine/src/channels/dual_band.cpp`, functions `normal_equations` and `solve_dual_band`.
5. In every pixel the sky level is taken off and the two lines are computed with these factors. Both
   get the same small offset, so that the noise of the sky stays above 0.
   Code: `engine/src/channels/dual_band.cpp`, function `apply_dual_band`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $c$ | channel: red, green or blue |
| $y_c$, $b_c$ | sample of the channel, and its background |
| $H$, $O$ | light of H-alpha and of O III in the pixel |
| $A_{cH}$, $A_{cO}$ | response of channel $c$ to the two lines, 0 to 1; together the matrix $A$ |
| $\lambda$ | wavelength in nanometres |
| $r_c(\lambda)$ | response of channel $c$ to light of this wavelength |
| $K_c$, $F$, $Q$, $G$ | curves of the channel, the dual-band filter, the sensor and the glass |
| $k_c$ | parameters `red_factor`, `green_factor`, `blue_factor` |
| $D$ | parameter `balmer_decrement` |
| $M$ | largest of the six responses before they are scaled |
| $n$ | edge length of a block in pixels |
| $\delta_c$ | difference of the means of two neighbouring blocks in channel $c$ |
| $\sigma_c$, $\tau_c$ | noise of channel $c$ from the blocks, and from single pixels |
| $w_c$, $W$ | weight of channel $c$, and the diagonal matrix of the three |
| $N$, $P$ | matrix of the normal equations, and the matrix of the six factors |
| $\rho$ | correlation of the noise of two channels |
| $\nu_H$, $\nu_O$ | noise of the two results |
| $g_H$, $g_O$ | factor by which the separation raises the noise of a line |
| $t$, $z$ | parameter `pedestal`, and the offset of both results |

### What a channel sees

The light of the two lines adds up in a linear image:

$$
y_c - b_c = A_{cH} \thinspace H + A_{cO} \thinspace O + \text{noise}
$$

Code: `engine/src/channels/dual_band.cpp`, functions `solve_dual_band` and `apply_dual_band`.
Source: [S6] for the idea of solving the channels for the two lines; that all three channels enter
one model is Starbench's choice: the code gives no reason.

With curves, the response at one wavelength is their product. As in [Synthetic
photometry](../methods/synthetic-photometry.md#the-signal-of-a-channel), the factor $\lambda$ turns
energy into photons:

$$
r_c(\lambda) = k_c \thinspace \lambda \thinspace K_c(\lambda) \thinspace F(\lambda) \thinspace Q(\lambda) \thinspace G(\lambda)
$$

$$
A_{cH} = \frac{1}{M} \left( r_c(656.28) + \frac{r_c(486.13)}{D} \right), \qquad
A_{cO} = \frac{1}{M} \left( r_c(500.68) + \frac{r_c(495.89)}{2.98} \right)
$$

Code: `engine/src/channels/dual_band.cpp`, functions `response_at` and `dual_band_matrix`.
Source: [S1] for the decrement, 2.86 by default; [S2] for the ratio 2.98; the sum over the lines is
Starbench's derivation: from the signal of a channel, for light at single wavelengths of fixed
ratio.

- H-beta at 486.13 nm comes from the same hydrogen as H-alpha. Where the filter passes it, it counts
  as H-alpha.
- The two O III lines have a fixed ratio.
- $M$ makes the largest response 1. Both results are then on one scale: their ratio is that of the
  energy of the two lines in front of the filter.

A curve is made of straight lines between its points and is 0 outside them. With **Curves, filter by
its bands**, $F$ is 1 in the two bands and 0 elsewhere. A band is `ha_centre` and `oiii_centre` plus
and minus half of `ha_width` and `oiii_width`. The camera puts in:

| Kind of camera (`camera`) | $K_c$ | $Q$ | $G$ |
|---|---|---|---|
| Not known | blue 400 to 500 nm, green 500 to 600 nm, red 600 to 700 nm | 1 | 1 |
| Colour camera | the three curves of `colour_sensor` | 1, as the curves contain it | `glass` |
| Curves of each channel | `red_filter`, `green_filter`, `blue_filter` | `sensor` | `glass` |

With **Coefficients** the six numbers `red_ha` to `blue_oiii` are used in place of the $r_c$ sums,
divided by the largest of them. The curves that ship with Starbench and where they come from are
listed in [Distribution review of bundled data](../data-licences.md).

### Background and weights

$b_c$ and $\tau_c$ are the level and the noise width of the [clipped
median](../methods/sky-background.md#the-clipped-median) of the channel, with $k = 3$ and the
parameter `ceiling` as $c$ of that page.

Code: `engine/src/channels/dual_band.cpp`, function `solve_dual_band`.
Source: [S7], through [Sky background](../methods/sky-background.md)

The noise of single pixels would weight a debayered image wrongly. Interpolation smooths red and
blue, which have a quarter of the photosites each, more than green, which has half. So the noise is
measured on means of $n \times n$ pixels. $n$ is a 32nd of the shorter side of the image in whole
pixels, at least 1 and at most 8. Only blocks of sky count: in every channel, their mean lies within
three noise widths of the clipped median of all block means.

$$
\sigma_c = \frac{n}{\sqrt{2}} \cdot 1.4826 \thinspace \mathrm{MAD}(\delta_c), \qquad
w_c = \frac{1}{\sigma_c^2}
$$

Code: `engine/src/channels/dual_band.cpp`, functions `block_noise`, `spread` and `solve_dual_band`.
Source: [S4] for the MAD as a width; the rest is Starbench's derivation: a difference of two means
has twice the variance of one, and a mean of $n^2$ independent pixels $1/n^2$ of that of a pixel.

The neighbours lie side by side in a row of blocks; a rest at the edge that fills no block is left
out. Differences of neighbours do not change with a smooth background. With fewer than 32 pairs of
neighbouring sky blocks, as in a very small image, $\sigma_c = \tau_c$. A $\sigma_c$ below a
millionth of the largest of the three is raised to it, so that a channel without noise has a finite
weight. If all three are 0, the weights are equal. $\tau_c$ is raised in the same way for the noise
of the results below; if all three are 0, $\nu_H$, $\nu_O$ and $z$ are 0.

If two channels share their noise, the weights are no longer right. The same differences show it.
Each is divided by its own spread, which gives $u$ and $v$:

$$
\rho = \frac{S_+^2 - S_-^2}{S_+^2 + S_-^2}, \qquad
S_\pm = 1.4826 \thinspace \mathrm{MAD}(u \pm v)
$$

Code: `engine/src/channels/dual_band.cpp`, function `block_noise`.
Source: [S5]

Above 0.5 in size, a warning names the two channels. If a channel shows no spread, $\rho$ is 0.

### The two lines

Three channels give three equations for two unknowns. The [least-squares
solution](../methods/least-squares.md#normal-equations) with the weights $w_c$ is a fixed matrix:

$$
P = N^{-1} A^{\mathsf{T}} W, \qquad N = A^{\mathsf{T}} W A
$$

$$
H_{\text{out}} = \sum_c P_{Hc} \thinspace (y_c - b_c) + z, \qquad
O_{\text{out}} = \sum_c P_{Oc} \thinspace (y_c - b_c) + z
$$

Code: `engine/src/channels/dual_band.cpp`, functions `normal_equations`, `solve_dual_band` and
`apply_dual_band`.
Source: [S3], chapter 1

The noise of the results follows from that of the pixels:

$$
\nu_H = \sqrt{\sum_c P_{Hc}^2 \thinspace \tau_c^2}, \qquad
\nu_O = \sqrt{\sum_c P_{Oc}^2 \thinspace \tau_c^2}, \qquad
z = t \thinspace \max(\nu_H, \nu_O)
$$

Code: `engine/src/channels/dual_band.cpp`, function `solve_dual_band`.
Starbench's derivation: the variances of independent channels add up. The offset is Starbench's
choice: the noise of the background is to stay above 0.

Nothing is clipped. With $t = 5$ and normally distributed noise, about 3 in 10 million samples of
the noisier sky lie below 0.

### What the separation costs

Two channels that see the lines in nearly the same ratio tell them apart badly, and the noise grows.
The report states the factor for each line, against the noise it would have if the other line did
not exist:

$$
g_H = \sqrt{(N^{-1})_{HH} \thinspace N_{HH}}, \qquad g_O = \sqrt{(N^{-1})_{OO} \thinspace N_{OO}}
$$

Code: `engine/src/channels/dual_band.cpp`, function `normal_equations`.
Starbench's derivation: $(N^{-1})_{HH}$ is the variance of $H$ in the least-squares solution, and
$1 / N_{HH}$ is that variance with $H$ as the only unknown, both up to the scale of the weights.

From 2 on there is a warning. From 10 on the process stops, and also if $N$ has no inverse. The same
limit is tested before the image is measured, with three equal weights.

### Other lines and starlight

- The [N II] lines at 654.80 and 658.34 nm lie so close to H-alpha that the filter mostly passes
  them too. The channels see them as they see H-alpha, so they cannot be told from it and count as
  H-alpha.
- He I at 587.56 nm, [O I] at 630.03 nm and [S II] at 671.64 and 673.08 nm are not separated. If the
  filter passes one, a warning says how much of its light ends up in each result. For the line at
  $\lambda$ this is $\sum_c P_{Hc} \thinspace r_c(\lambda) / M$ in H-alpha, and with $P_{Oc}$ in O
  III. A line counts as passed if the filter transmits more than 1 % of what it transmits at the
  best of all ten lines.
  Code: `engine/src/channels/dual_band.cpp`, functions `dual_band_matrix` and `solve_dual_band`.
  Starbench's derivation: the factors $P$ above, applied to what the channels see of this line. The
  limit of 1 % is Starbench's choice: the code gives no reason.
- Stars and reflection nebulae shine at all wavelengths. Their light counts in the band it passes,
  as it would with a mono camera and two filters. The starlight of the O III band that red sees goes
  to O III. To take it off, use [Continuum Subtraction](continuum_subtraction.md) on the single
  lines.

A third unknown for the starlight is not solved for. Its column of responses is nearly a mixture of
the other two, so its noise would grow many times over: about 57 times for the made-up camera of
`tests/dual_band_test.cpp`. The report states the factor for your curves.

### Accuracy

The CPU computes in 64-bit arithmetic and rounds each sample once to a 32-bit float. The result does
not depend on the number of threads, bit for bit. `tests/dual_band_test.cpp` measures the separation
in a simulation: a made-up camera with overlapping channels, areas with one line, both and none, 40
stars and different noise in each channel.

- Each line comes back with the noise that follows from that of the channels, within 4 %. The noise
  stated in the report is right within 8 %.
- Where only one line shines, the other result shows no trace of it beyond four standard errors. For
  this camera, a plain split into red and into green plus blue leaves about 12 % of the O III in
  H-alpha and 8 % of the H-alpha in O III.
- If the stars are wider in green and blue than in red, a faint dark ring around stars can appear in
  H-alpha. In the test it is at most 1 % of the peak of the star deeper than with the plain split.
- On a bilinearly debayered mosaic with even noise, green gets about twice the weight of red and
  blue.

## Edge cases, NaN and colour

- NaN and infinite samples: if one channel of a pixel is not finite, both results are NaN there.
  Such samples are left out of the measurements, and so is a block that contains one.
- Values outside 0 to 1: nothing is clipped. Samples above `ceiling` do not count as background but
  are separated like all others.
- Mono images and masks: an image of one channel is refused. A mono camera takes each line through
  its own filter and needs no separation.
- Further channels: only images with three channels are accepted.
- No background: if a channel has no sample up to `ceiling`, the process stops and asks for a higher
  one.
- A line that no channel sees is refused, and so are two bands that overlap or stand in the wrong
  order. The O III band must lie wholly below the H-alpha band.
- A weak channel: if a channel responds to both lines with less than 1 % of the largest response, a
  warning asks you to check its curve. It is still used, with its small responses. A channel with
  two responses of 0 adds nothing.
- A nebula that fills most of the frame is taken for the sky. Lower **Ceiling** to just above the
  sky.
- Selection and mask: everything is measured on the whole image. A selection mixes the result with
  the old sample by its weight, and a pixel outside it keeps its bits.
- Flux calibration: the process does not count as one that keeps the scale, so the keywords of [Flux
  Calibration](flux_calibration.md) are removed from the result.

## GPU

<!-- BEGIN GENERATED GPU dual_band_separation -->

The process runs on the CPU only.

<!-- END GENERATED GPU dual_band_separation -->

[GPU exactness](../methods/gpu-exactness.md) describes the general rule. Most of the time goes into
measuring the background and the noise. The separation itself takes only a few additions and
multiplications per pixel.

## From the command line and Python

- `starbench-cli apply dual_band_separation input.xisf output.xisf --matrix filter_bands --camera colour --colour-sensor spcc.sony_imx477`
  gives one colour image; see [Command line](../cli.md).
- `starbench-cli separate-dual-band input.xisf lines` with the same options saves the two lines in
  the folder `lines`, as `input_Ha` and `input_OIII`. The report goes to the error stream.
- `starbench.dual_band_separation(image, matrix="filter_bands", camera="colour", colour_sensor="spcc.sony_imx477")`
  changes the image in place; see [Python](../python.md).
- `starbench.separate_dual_band(image, matrix="filter_bands", camera="colour", colour_sensor="spcc.sony_imx477")`
  leaves the image as it is. It returns the two lines as `h_alpha` and `oiii`, with the matrix, the
  weights, the noise and the warnings.

Each single line has the header and the plate solution of the colour image, `FILTER` as `Ha` or
`OIII`, and a `HISTORY` entry.

## Sources

- [S1] D. E. Osterbrock and G. J. Ferland, "Astrophysics of Gaseous Nebulae and Active Galactic
  Nuclei", 2nd edition, 2006. Used for: the Balmer decrement 2.86, for Case B at 10 000 K and 100
  electrons per cubic centimetre.
- [S2] P. J. Storey and C. J. Zeippen, "Theoretical values for the [O III] 5007/4959 line-intensity
  ratio and homologous cases", MNRAS 312 (2000), 813-816. Used for: the ratio of the O III lines.
- [S3] C. L. Lawson and R. J. Hanson, "Solving Least Squares Problems", Prentice-Hall, 1974, chapter
  1. Used for: the solution of all three channels.
- [S4] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", JASA 88
  (1993), 1273-1283. Used for: the MAD as a width of the noise.
- [S5] R. Gnanadesikan and J. R. Kettenring, "Robust Estimates, Residuals, and Outlier Detection
  with Multiresponse Data", Biometrics 28 (1972), 81. Used for: the correlation from the spreads of
  sums and differences.
- [S6] VeraLux Alchemy (R. Paterniti, GPL-3.0-or-later,
  https://gitlab.com/free-astro/siril-scripts, folder VeraLux). Used for: the idea of removing the
  crosstalk of the colour filters by solving for the two lines. Alchemy solves red with green and
  red with blue, each pair with tabulated responses per camera, and takes a weighted average of the
  two O III values; the matrix from the user's curves, the weighted least squares of all three
  channels and the measured weights are Starbench's choice, and no code and no table of it is used.
- [S7] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", A&AS 117 (1996), 393.
  Used for: the background of a channel.

## See also

- [Duo Narrowband Calibration](duo_narrowband_calibration.md), to balance a dual-band OSC image in RGB
- [Combine Channels, Split Channels, Extract Luminance](../procedures/channels.md), to make a
  palette from the two lines
- [Continuum Subtraction](continuum_subtraction.md), to take the starlight off one line
- [Linear Fit](linear_fit.md), to bring O III to the level of H-alpha
- [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md), where the
  camera is described in the same way
- [Least squares](../methods/least-squares.md) and [Sky background](../methods/sky-background.md)
