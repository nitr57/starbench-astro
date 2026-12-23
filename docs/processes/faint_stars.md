<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Faint Stars

`faint_stars` · Menu: Stretch · Linear data: no · GPU: CPU only

Faint Stars makes the small, faint stars of a stretched image brighter and leaves the bright stars
and the sky as they are. It measures the light of each small star above its surroundings and adds
some of that light again, in the shape and colour of the star.

## When to use it

- After the stretch, when faint stars look weak and a stronger stretch would make the bright ones
  too large.
- To see or keep only the light added, set **Result** to **Lifted stars**. The rest is black.
- Not on a linear image that you want to measure or calibrate later. The lift changes the brightness
  of the stars against each other, and the result counts as stretched.

## In the program

Start with the default settings. **Amount** sets how much light is added: at 2, a star far below
**Limit** that stands clear of the noise about doubles its light. **Limit** is the height above the
sky from which on a star gains nothing. For a star that peaks at 0.4 on a sky of 0.1, that height is
0.3. If specks of noise show up, raise **Detection threshold**.

### Protecting and adding single stars

Turn on **Mark stars** to see what was found. This switches the preview on, and the marks appear
when the full preview is ready. They are available for a single layer, not for all layers together
or for an adjustment layer.

| Mark | Meaning |
|---|---|
| green circle | the star is lifted |
| dashed yellow circle | the star is at or above Limit |
| red minus | you protected this star |
| blue plus | you added this star |

- Click a mark to protect the star, for example a small galaxy or a knot of a nebula that was taken
  for one. Click it again to take that back.
- Drag a **Rectangle** or a **Freehand** outline to protect a group.
- Shift-click near a star that was missed to add it. It still needs a compact shape, enough contrast
  and a peak below Limit. Otherwise the window says that there is no such star near this point.
- Right-click a mark to see the height of the peak above the sky, the gain, and estimates of the
  width at half of the peak and the eccentricity, made from the light within 5 pixels.
- **Clear edits** removes all your marks.

Turn Mark stars off to judge the result. Your edits stay active, and the window says so. They are
stored with the process as positions in the image. Use them again only on an image whose stars lie
on the same pixels. An image of another size is refused.

## Parameters

<!-- BEGIN GENERATED PARAMETERS faint_stars -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 1 to 4 | `2` | How much to lift the faintest stars that stand clear of the noise. 2 about doubles their light and 1 leaves the image as it is. Very sharp and broad stars gain less. |
| Limit | `limit` | | real number from 0.0001 to 1 | `0.25` | The height above the local sky at which a star gains nothing itself, in image values. For a peak of 0.4 on a sky of 0.1 set 0.3. Lower it to lift only the faintest stars. |
| Detection threshold | `threshold` | Fine tuning | real number from 3 to 12 sigma | `5` sigma | How far the centre of a star must stand above its surroundings, in noise widths of that difference. Raise it to keep more noise out. Lower it to pick up fainter stars at the risk of lifting noise. |
| Result | `result` | | one of `image`, `stars` | `image` | The changed image or just the light added to it.<br>`image` (Image): The image with its faint stars lifted.<br>`stars` (Lifted stars): The light added to the stars on a black sky. |
| Star edits | `star_edits` | Fine tuning | text of at most 32000 bytes | empty | Protect or add individual stars on the preview. The image width and height precede a colon and comma-separated pixel indices, counted from zero in row order. Use - to protect, + to add or ! to protect an added star. Added stars still need a compact profile below the brightness limit.<br>Examples: `128x96:-4128,+8256` |

<!-- END GENERATED PARAMETERS faint_stars -->

The row of `star_edits` does not appear in the window, because Mark stars writes it.

## Method

1. **Brightness and noise.** The mean of red, green and blue is the brightness, or the channel
   itself in a mono image. Its noise is estimated from neighbouring samples, together with how
   strongly neighbours share their noise and how the noise grows with the brightness.

   Code: `engine/src/processes/faint_stars.cpp`, function `lift`;
   `engine/src/multiscale/neighbour_noise.cpp`, function `neighbour_noise`;
   `engine/src/multiscale/noise_level.cpp`, function `measure_noise_level`.

2. **Model of the stars.** A model of all [compact sources](../methods/compact-sources.md) holds
   their light without the sky and the nebula. Its centres are the candidates.

   Code: `engine/src/multiscale/compact_sources.cpp`, function `compact_source_model`.

3. **Checks.** Each candidate is checked for contrast, roundness, compactness, and for being a hot
   pixel. Every check gives a confidence from 0 to 1.

   Code: `engine/src/processes/faint_stars.cpp`, function `add_source`.

4. **Gain.** The height of the star above the sky sets how much of its light is added: most for a
   star far below Limit, nothing from Limit on.

   Code: `engine/src/processes/faint_stars.cpp`, function `extra_gain`.

5. **Window.** The gain acts in a soft window around the star. Pixels nearer to a brighter star are
   left out.

   Code: `engine/src/processes/faint_stars.cpp`, function `add_source`.

6. **Adding.** The model, multiplied by the gain, is added to the image or returned alone. The
   result is not clipped.

   Code: `engine/src/processes/faint_stars.cpp`, function `lift`.

## Mathematics

All soft transitions use the same step, with $u$ limited to 0 to 1:

$$
q(u) = 3u^2 - 2u^3
$$

Code: `engine/src/processes/faint_stars.cpp`, function `smooth_step`.
Starbench's choice: the code gives no reason. The step joins 0 and 1 without a corner.

| Symbol | Meaning |
|---|---|
| $P$, $S$ | brightness of a pixel, and the model of the compact sources |
| $\sigma$, $\rho(k)$ | noise width of $P$, and correlation of the noise at a distance of $k$ pixels |
| $F$ | factor of the noise at the smoothed brightness around the centre of the star, at least 1 |
| $C$, $\sigma_C$ | contrast of a candidate, and its noise width |
| $C_e$ | contrast in channel $e$ |
| $\alpha_i$ | weight of sample $i$ in the contrast |
| $z$ | Detection threshold (`threshold`); 3 for a star you added |
| $K_1$ to $K_4$ | the four confidences |
| $R$ | mean of $P$ in the ring 4 to 5 pixels from the centre |
| $R_{\max}$ | mean in the brightest of four pairs of opposite sectors of that ring |
| $h$ | height of the star above the sky |
| $H$ | Limit (`limit`) |
| $A$ | Amount (`amount`) |
| $E$ | extra gain; the star's light is multiplied by $1 + E$ |
| $p$ | mean of $S$ about 3 pixels from the centre, divided by $h_S$ |
| $h_S$ | largest value of $S$ within 5 pixels |
| $s$ | Gaussian width of the star, in pixels |
| $r$ | distance from the centre, in pixels |
| $w$ | weight of a star's window at a pixel |
| $n$ | number of channels lifted, 1 or 3 |
| $P_0$ | the brightest sample of the central $3 \times 3$ |
| $R_2$ | mean of $P$ over the 16 samples two steps from $P_0$ |
| $Q$, $l$ | what the surroundings are taken to be, and the share of $R_2$ in it |

A Gaussian width of $s$ is a full width at half maximum of $2.35 s$.

### Contrast

$$
C = \frac{1}{9}\sum_{r^2 \le 2} P - \frac{1}{36}\sum_{16 \le r^2 \le 25} P = \sum_i \alpha_i P_i
$$

Code: `engine/src/processes/faint_stars.cpp`, functions `aperture` and `add_source`.
Starbench's choice: nine samples hold the core of a small star, and the ring of 36 samples the sky.

Neighbours can share their noise, so the noise of $C$ counts every pair of samples, with $\Delta x$
and $\Delta y$ as their distances in columns and rows:

$$
\sigma_C = F \sigma \sqrt{\sum_i \sum_j \alpha_i \alpha_j \thinspace \rho(\lvert \Delta x \rvert) \thinspace \rho(\lvert \Delta y \rvert)}
$$

Code: `engine/src/processes/faint_stars.cpp`, functions `contrast_noise` and `add_source`.
Starbench's derivation: the variance of a weighted sum of correlated values. $\sigma$, $\rho$ and
$F$ are those of [Noise estimation](../methods/noise-estimation.md#from-neighbouring-samples).

$$
K_1 = q\left(\frac{C}{\sigma_C} - z\right)
$$

Code: `engine/src/processes/faint_stars.cpp`, function `add_source`.
Starbench's choice: full confidence is reached one noise width above the threshold.

### Roundness, compactness and hot pixels

$$
K_2 = q\left(\frac{0.45 - (R_{\max} - R)/C}{0.2}\right), \qquad
K_3 = q\left(\frac{0.55 - p}{0.15}\right)
$$

Code: `engine/src/processes/faint_stars.cpp`, function `add_source`.
Starbench's choice: a ridge of a nebula falls away in one direction only, so one pair of sectors
stays bright; a broad knot is still bright 3 pixels from its centre.

A star shares its light with its neighbours. A hot pixel, a pair or a short line does not. The
brightest sample $P_0$ of the central $3 \times 3$ is compared with its eight neighbours, of which
the two brightest are set aside. $Q$ is what the surroundings of the pixel are taken to be:

$$
K_4 = q\left(\frac{1}{0.4}\left(\frac{\sum_{6} (P_i - Q)}{P_0 - Q} - 0.5\right)\right), \qquad
Q = l \thinspace R_2 + (1 - l) R
$$

Code: `engine/src/processes/faint_stars.cpp`, functions `add_source` and `plane_noise`.
Starbench's choice: for a star of width 0.7 the six hold 1.2 to 1.3 times the height of the
brightest sample, for a hot pixel, a pair or a line of three nothing.

If $P_0$ is not above $Q$, $K_4$ is 0.

The share $l$, from 0 to 1, is the one that gives the six the least noise: about 0.3 for white noise,
0.94 for noise blurred by 0.7 pixels and 1 for noise blurred by 1 pixel or more. It is reckoned for a
star whose left and right neighbours are the two set aside. For other pairs it leaves at most 0.2 %
more variance than their own best share (`engine/src/processes/faint_stars.cpp`).

### Height and gain

$h$ is the larger of $h_S$ and the highest sample within 5 pixels less the sky. The sky is $R$, or
the same ring at twice the distance if that is darker, because the light of a star can reach the
first ring. The gain falls with $h/H$. For $A \le 2$ it is one map $\gamma$, for a larger Amount two
in a row:

$$
\gamma(t, a) = 1 + (a - 1)(1 - t^2)^2, \qquad t_1 = \frac{h}{H}, \qquad
t_2 = t_1 \thinspace \gamma(t_1, \min(A, 2))
$$

$$
1 + E = \gamma(t_1, \min(A, 2)) \cdot \gamma\left(t_2, \max\left(1, \frac{A}{2}\right)\right)
$$

Code: `engine/src/processes/faint_stars.cpp`, function `extra_gain`.
Starbench's choice: the lifted height rises with $h$, with a slope of at least 1/5 for each map, and
meets $h$ smoothly at $H$. So stars of the same shape, clear of the noise and of other stars, keep
the order of their measured heights, and none is lifted past Limit. Noise and blends can change
which heights are measured.

From $h = H$ on, $E = 0$. A star far below Limit that stands clear of the noise gains the full
Amount.

### The window

The width $s$ follows from how far the star has fallen at 3 pixels. The 16 samples measured there
have a mean squared distance of 37/4:

$$
s = \sqrt{-\frac{37}{8 \ln p}}, \qquad 1 \le s \le 2.8, \qquad
w = K_1 K_2 K_3 K_4 \thinspace q\left(\frac{5s - r}{3s}\right)
$$

Code: `engine/src/processes/faint_stars.cpp`, function `add_source`.
Starbench's derivation: $p = e^{-37/(8s^2)}$ for a Gaussian, solved for $s$.

The window is full up to $2s$ and ends at $5s$. Three rules cut it:

- More than 2 pixels from the centre, a pixel that is as near to a brighter peak of $S$ belongs to
  that peak. A peak within $\sqrt{8}$ pixels counts as the star itself.
- More than 5 pixels from the centre, a pixel counts only while $S$ is at most twice the Gaussian of
  the star there.
- Pixels without a value are left out.

### Adding the light

Windows can overlap. At each pixel the weighted mean of the gains is taken, times the part of the
pixel that the windows cover together. The light $L_e$ added to channel $e$ is

$$
L_e = S \cdot \frac{\sum w E \thinspace n \thinspace C_e^{+} / \sum_e C_e^{+}}{\sum w} \cdot
\left(1 - \prod (1 - w)\right), \qquad C_e^{+} = \max(0, C_e)
$$

Code: `engine/src/processes/faint_stars.cpp`, functions `add_source` and `lift`.
Starbench's choice: two centres on one star do not lift it twice, and sharing the light by the
contrast of the channels keeps the colour the star has above its own sky.

The sums and the product without an index run over the stars whose window reaches the pixel. Around
a star you protected, the covered part is multiplied by

$$
1 - q\left(\frac{5 - r}{3}\right)
$$

Code: `engine/src/processes/faint_stars.cpp`, functions `add_source` and `lift`.
Starbench's choice: nothing is added within 2 pixels, whichever star the light would come from, and
the lift is unchanged from 5 pixels on.

### What the checks achieve

These numbers come from simulations with stars, noise and defects on made-up images
(`engine/src/processes/faint_stars.cpp` and `tests/faint_stars_test.cpp`):

- Noise: at a threshold of 5 fewer than one false star per megapixel, at 4 about 15 to 22.
- Shape: for widths of 1 to 2.25 pixels the light within three widths gains as the peak does, to
  within 3.4 %. The half width changes by at most 2.6 % at Amount 2 and by at most 3.9 % at Amount 4.
- Sharp stars: well above the noise, a star of width 0.6 gains about 2.05 times its light at Amount
  2. At 0.5 it gains 1.36 times when centred on a pixel, 1.74 times between two and 2.07 times between
  four. At 0.4 it gains nothing on a pixel or between two, and 2.07 times between four.
- Broad stars gain less from a width of about 2.3 pixels and nothing from about 3.
- Pairs and lines of three bright pixels: those of 15 noise widths stay as they are, apart from rare
  cases on blurred noise. Of those of 10 noise widths a few in a thousand are lifted. For each noise
  3840 of them were tried, on 20 made-up fields, and counted as lifted if they gained more than half a
  noise width. Of 15 noise widths this was none on white noise, and 2, 3 and 1 on noise blurred by 0.5,
  0.7 and 1 pixel, by up to 4.1 noise widths, all at one place where the noise itself forms a lump. With
  $R$ alone in place of $Q$ it was 35 and 117 on noise blurred by 0.7 and 1 pixel, by up to 13 and 18
  noise widths. Of 10 noise widths it was 8 on white noise and 22, 19 and 12 on blurred noise, by up to
  11 noise widths, and with $R$ alone 13 and 58, 148 and 166.
- Stars of 15 noise widths gain with $Q$ as they would with $R$ alone from a width of 0.8 pixels on,
  within 1.2 % at 0.7 and 0.2 to 9 % less at 0.6.
- A hot pixel within 2 or 3 pixels of a star can be lifted together with it.

## Edge cases, NaN and colour

- NaN and infinite samples: keep their values, in both settings of Result. A candidate with such a
  sample within 5 pixels is skipped, and so is one less than 5 pixels from the edge of the image.
- Values outside 0 to 1: are not clipped, neither before nor after. An image kept in data numbers
  (more than half of the finite samples of a channel above 1) is refused with a message. As an
  adjustment layer the process takes what lies below it as it is.
- Colour, alpha and further channels: with three or more channels the first three are lifted, with
  two only the first. The others, such as an alpha channel, keep their values.
- No measurable noise: nothing is lifted. This happens when the noise is far below the steps of the
  stored values.
- Small galaxies and bright knots can pass as stars. Close stars can count as one, and then share
  the gain of the brighter one.
- A star at or above Limit gains nothing itself. A fainter star close beside it can still add a
  little to it.
- **Amount** 1 with Result set to **Image** leaves the image as it is, bit for bit. Only then does a
  linear image stay linear and keep its flux calibration.
- Star edits: whether an edit counts does not depend on Detection threshold. A star you add needs
  $C > 3\sigma_C$, $C \ge 0.2h$ and a pass in the other checks.
- Selection and mask: a selection mixes the result with the old image by its weight, and a pixel
  outside it keeps its bits. The noise is measured on the whole image in any case.

## GPU

<!-- BEGIN GENERATED GPU faint_stars -->

The process runs on the CPU only.

<!-- END GENERATED GPU faint_stars -->

The noise needs the whole image and single pixels matter, so the preview computes the whole image as
well.

## From the command line and Python

- `starbench-cli apply faint_stars input.xisf output.xisf --amount 2.5 --limit 0.2`; see
  [Command line](../cli.md).
- `starbench.faint_stars(image, amount=2.5, limit=0.2)`; see [Python](../python.md). The image is
  changed in place.

## Sources

The process is Starbench's own construction; the code names no published method for it. The sources
of the noise estimate and of the model of compact sources are on their method pages, linked below.

## See also

- [Compact sources](../methods/compact-sources.md), the model of the stars
- [Noise estimation](../methods/noise-estimation.md), the noise and how neighbours share it
- [Multiscale Detail](multiscale_detail.md), which uses the same model and noise
- [Star Stretch](star_stretch.md), to stretch an image of stars alone
