<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Multiscale Detail

`multiscale_detail` · Menu: Noise and Detail · Linear data: either · GPU: bit-equal

Multiscale Detail takes the image apart into scales, that is, into structures of 1, 2, 4 … 128 pixels.
You strengthen, weaken or remove each scale on its own and reduce its noise.

## When to use it

- The structure of a galaxy or nebula at one size, such as dust lanes of 8 to 16 pixels, should become
  more distinct and everything else stay as it is.
- The noise is grain in the small scales and blotches in the larger ones, and each needs a strength of
  its own. The process also suits images whose noise is spread over neighbouring pixels by registration
  and stacking, because it measures how far.
- You want to strengthen a nebula without brightening its stars.
- A colour image has colour noise: set **Colour** to **Colour** and reduce the noise of the small scales.
- For a noise reduction or a sharpening with a few settings for all scales together, use
  [Wavelet Noise Reduction](wavelet_noise_reduction.md) or [Wavelet Sharpening](wavelet_sharpening.md).

It works on linear and on stretched images.

## In the program

The window shows a table with one row for each scale from 1 to 128 pixels and the columns **Amount**,
**Threshold** and **Noise reduction**. **Result**, **Layers**, **Colour**, **Protect stars** and **Blend**
stand above it, beside a plot of the amounts.

- The box before a scale skips it without losing its settings. They stay in the window until you reset
  it or load settings; saved settings hold zeros for a skipped scale.
- The eye switches the preview on and shows the scale alone, as it is in the original image. Grey is zero,
  brighter parts stand above their surroundings and darker parts below. Click it again, or change a setting,
  to see the result. Apply uses all scales that are switched on, also while the eye shows one of them.
- The arrow at the end of a row resets the scale.
- A bar on the left marks the scales that affect the image.
- The buttons **Fine**, **Medium** and **Coarse** below the plot are starting points. Each replaces the
  settings of all scales and switches **Protect stars** on; the other settings stay.

| Preset | Scales in pixels | Amount with **Add** | Amount with **Hard light** | Threshold |
|---|---|---|---|---|
| Fine | 1, 2 and 4 | 1 | 3 | 3 |
| Medium | 8 and 16 | 1 | 3 | 3 |
| Coarse | 32 and 64 | 1 | 3 | 3 |

Some fields are switched off while they would have no effect: all three of a skipped scale,
**Noise reduction** while the threshold is 0, **Threshold** and **Noise reduction** while the amount is -1,
**Protect stars** while no scale that is switched on has an amount above 0, and **Blend** while **Colour** is
set to **Colour**.

The preview always computes the whole image at full size. The larger the largest scale in use, the longer
the process takes, above all with **Median-wavelet**.

## Parameters

<!-- BEGIN GENERATED PARAMETERS multiscale_detail -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Result | `result` | | one of `image`, `details` | `image` | | The changed image (the default), or the details: what the settings change, around 0.<br>`image` (Image): The image with its scales changed.<br>`details` (Details): The sum of the changes of all scales, around 0, in every channel. |
| Layers | `layers` | | one of `median_wavelet`, `wavelet` | `median_wavelet` | | How the image is split into scales. Median-wavelet keeps stars and bright cores out of the larger scales, so that a boost draws far weaker dark rings around them than Wavelet; Wavelet is faster, but strengthening its small scales draws dark rings around bright stars.<br>`median_wavelet` (Median-wavelet): Medians keep bright stars and cores out of smooth wavelet layers.<br>`wavelet` (Wavelet): Smooth wavelet layers alone: faster, and linear. |
| Colour | `colour` | | one of `each_channel`, `brightness`, `colour` | `each_channel` | | How a colour image is treated. Each channel (the default) treats red, green and blue on their own. Brightness keeps their ratios in bright pixels and their differences near black. Colour changes only the colour, for colour noise, and leaves an image of one channel as it is. Images of two or more than three channels are treated channel by channel.<br>`each_channel` (Each channel): Treats red, green and blue each on its own.<br>`brightness` (Brightness): Changes red, green and blue by the same factor in bright pixels and by the same amount near black or when the result falls to black or below.<br>`colour` (Colour): Treats the colour and keeps the brightness of every pixel. |
| Protect stars | `protect_stars` | | `true` or `false` | `false` | | Strengthens everything but the stars, which keep their light: without it, strengthening the scales of 1 and 2 pixels makes bright stars brighter. Off by default. |
| Blend | `blend` | | one of `add`, `hard_light` | `add` | `colour` is `each_channel` or `brightness` | How the strengthening is laid over the image. Add (the default) suits every image. Hard light is for a stretched image: it strengthens less towards white and black and keeps values within 0 to 1. In a colour image it changes the brightness alone, also with Each channel. It needs larger amounts. It does nothing with Colour set to Colour.<br>`add` (Add): Adds the strengthened details to the image.<br>`hard_light` (Hard light): Strengthens less towards white and black, for a stretched image. |
| 1 px | `scale_1_amount` | Amount | real number from -1 to 5 | `0` | | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 2 px | `scale_2_amount` | Amount | real number from -1 to 5 | `0` | | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 4 px | `scale_4_amount` | Amount | real number from -1 to 5 | `0` | | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 8 px | `scale_8_amount` | Amount | real number from -1 to 5 | `0` | | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 16 px | `scale_16_amount` | Amount | real number from -1 to 5 | `0` | | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 32 px | `scale_32_amount` | Amount | real number from -1 to 5 | `0` | | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 64 px | `scale_64_amount` | Amount | real number from -1 to 5 | `0` | | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 128 px | `scale_128_amount` | Amount | real number from -1 to 5 | `0` | | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 1 px | `scale_1_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 2 px | `scale_2_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 4 px | `scale_4_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 8 px | `scale_8_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 16 px | `scale_16_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 32 px | `scale_32_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 64 px | `scale_64_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 128 px | `scale_128_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 1 px | `scale_1_reduction` | Noise reduction | real number from 0 to 1 | `0` | | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 2 px | `scale_2_reduction` | Noise reduction | real number from 0 to 1 | `0` | | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 4 px | `scale_4_reduction` | Noise reduction | real number from 0 to 1 | `0` | | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 8 px | `scale_8_reduction` | Noise reduction | real number from 0 to 1 | `0` | | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 16 px | `scale_16_reduction` | Noise reduction | real number from 0 to 1 | `0` | | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 32 px | `scale_32_reduction` | Noise reduction | real number from 0 to 1 | `0` | | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 64 px | `scale_64_reduction` | Noise reduction | real number from 0 to 1 | `0` | | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 128 px | `scale_128_reduction` | Noise reduction | real number from 0 to 1 | `0` | | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |

<!-- END GENERATED PARAMETERS multiscale_detail -->

### Which settings when

- **Layers**: keep **Median-wavelet** if you strengthen the scales of 1 and 2 pixels in an image with
  bright stars. **Wavelet** draws dark rings around them. It is faster.
- **Protect stars**: switch it on if the stars should keep their light while you strengthen small
  scales. The nebula then gains less at the same amount and threshold.
- **Colour**: **Each channel** is the general choice. **Brightness** strengthens structure without raising
  the colour noise of the dark sky. **Colour** leaves the brightness of every pixel and is meant for colour
  noise.
- Keep **Blend** at **Add** on linear images. On a stretched image **Hard light** strengthens less near
  white and black, so it needs about three times the amount or more. Values within 0 to 1 stay in that
  range. A strong boost can still reach black or white. In a colour image it changes the brightness alone
  and keeps the colours, also with **Each channel**.
- **Threshold**: 3 keeps almost all noise out of a strengthening. A threshold alone changes nothing; it
  acts together with an amount above 0 or with a noise reduction.
- **Noise reduction**: a place to start is the setting the tests use for the scales of 1, 2, 4 and 8
  pixels, with thresholds of 3, 2, 1 and 0.5 and reductions of 1, 0.7, 0.5 and 0.3.
- **Amount** below 0: weakening acts on stars as well, also with Protect stars. Removing the scales of 1
  and 2 pixels with Median-wavelet takes about three quarters of the light of bright stars within 8 pixels,
  as the comment at the top of `engine/src/processes/multiscale_detail.cpp` states. With Wavelet it takes
  little but leaves a bright halo.

## Method

1. The image is taken as single channels, as its brightness, or as two colour planes.

   Code: `engine/src/processes/multiscale_detail.cpp`, type `MultiscaleDetail`.

2. The noise of one pixel is measured, and how far neighbouring pixels share it. The noise of every scale
   follows from both. No scale is measured itself, because a nebula in it would be taken for noise.

   Code: `engine/src/processes/multiscale_detail.cpp`, function `change_of_plane`.

3. For a noise reduction, and for a strengthening with Protect stars, the stars and compact knots are
   taken out of the image. What is left is called the rest.

   Code: `engine/src/processes/multiscale_detail.cpp`, functions `change_of_plane` and
   `signed_source_model`.

4. The image, and the rest where it is needed, is split into layers, one for each scale up to the largest
   one that changes something.

   Code: `engine/src/processes/multiscale_detail.cpp`, functions `needs_of` and `for_each_layer`.

5. In each layer the noise part and the amount give the change of the scale. The noise part comes from
   the layers of the rest, so stars lose no light to the noise reduction and get no halo.

   Code: `engine/src/processes/multiscale_detail.cpp`, function `change_of_plane`.

6. The changes of all scales are added to the image. With **Blend** set to **Hard light** the
   strengthening is kept apart and laid over the result of the other changes.

   Code: `engine/src/processes/multiscale_detail.cpp`, type `MultiscaleDetail`, functions
   `hard_light_change` and `hard_light_brightness`.

7. With **Result** set to **Details** the process gives the result minus the image.

   Code: `engine/src/processes/multiscale_detail.cpp`, type `MultiscaleDetail`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $s$ | scale in pixels: 1, 2, 4 … 128 |
| $x$, $x'$ | a sample of the treated plane before and after |
| $w_s$ | layer of scale $s$ of the image |
| $w^R_s$ | layer of scale $s$ of the rest $R$ |
| $S$ | model of the stars and compact knots |
| $\kappa$ | core weight of the model: 1 at the centre of a star, near 0 from 2 pixels on |
| $\sigma$, $b$ | noise of one sample, and the width of the blur that neighbouring pixels share |
| $e_s(b)$ | noise factor of the layer for such noise |
| $k_s$ | threshold of the scale (`scale_1_threshold` to `scale_128_threshold`), in noise widths |
| $t_s$, $u_s$ | threshold for the strengthening and for the noise reduction |
| $F$ | factor by which the noise at the sample exceeds that of the sky, at least 1 |
| $a_s$ | amount of the scale (`scale_1_amount` to `scale_128_amount`) |
| $\rho_s$ | noise reduction of the scale (`scale_1_reduction` to `scale_128_reduction`) |
| $n_s$ | noise part of the layer |
| $r_s$ | what the noise reduction removes |
| $\Delta_s$ | change of the scale |
| $d$ | sum of the strengthenings of all scales, for Hard light |
| $y$ | the sample with all changes except the strengthenings |
| $C$, $I_1$, $M$ | a channel of $y$ in a colour image, the mean of the three and the largest of them |
| $q$ | share of the ratio in a change of the brightness, 0 near black and 1 in bright pixels |

### Layers

The parameter Layers (`layers`) chooses between the
[median-wavelet transform](../methods/multiscale-median.md#the-median-wavelet-transform) [S2], with the
median of one disc, and the [starlet transform](../methods/starlet-transform.md#the-layers) [S1] [S3].
The layer of scale $s = 2^j$ is layer $j$ on those pages. It holds structures of $s$ to $2s$ pixels.

With the mean of the medians of two discs, which Dark Structure Enhancement takes, a strengthening of the
scales of 1 and 2 pixels dug a ring about twice as deep around the brightest star
(`engine/src/processes/multiscale_detail.cpp`).

### Noise and thresholds

$\sigma$ and $b$ are measured
[from neighbouring samples](../methods/noise-estimation.md#from-neighbouring-samples), and $F$ is fitted
as the [noise that grows with the brightness](../methods/noise-estimation.md#noise-that-grows-with-the-brightness).

$$
t_s = k_s \sigma e_s(b), \qquad u_s = t_s F
$$

Code: `engine/src/processes/multiscale_detail.cpp`, function `change_of_plane`.
Source: [S3] for a threshold for each scale from the noise; the two thresholds are Starbench's choice: in
linear data a bright nebula has more noise than the sky, and a reduction with $t_s$ would take it for
structure and leave it. A strengthening keeps $t_s$, so that a detail of the nebula gains as much as an
equally strong one on the sky.

### Noise reduction

The [model of the compact sources](../methods/compact-sources.md) gives $S$ and $\kappa$, and the rest is
$R = x - S$.

$$
n_s = \min(\max(w^R_s, -u_s), u_s), \qquad r_s = \rho_s n_s (1 - \kappa)
$$

Code: `engine/src/processes/multiscale_detail.cpp`, function `change_of_plane`.
Starbench's choice: the light of a star is in $S$, so the threshold takes nothing of it and leaves no halo;
$\kappa$ keeps the noise at the centre of a star.

$r_s$ is 0 if the noise reduction or the threshold of the scale is 0. In the colour planes a star can stand
above or below its surroundings. There $S$ is the model of the plane minus that of its negative, and
$\kappa$ the larger of the two weights.

### The change of a scale

$$
\Delta_s = \begin{cases}
a_s \left(w_s - \min(\max(w_s, -t_s), t_s)\right) - r_s & a_s \ge 0 \cr
(1 + a_s)(w_s - r_s) - w_s & a_s < 0
\end{cases}
\qquad x' = x + \sum_s \Delta_s
$$

Code: `engine/src/processes/multiscale_detail.cpp`, functions `change_of_plane`, `reduces` and
`from_image`, type `MultiscaleDetail`.
Source: [S1] for changing the layers of a decomposition; the two rows are Starbench's choice: a
strengthening acts only on what stands out of the noise and grows continuously from the threshold on, so
no edge appears.

With $a_s = 1$ the part beyond the threshold is doubled. With $a_s = -1$ the second row gives
$\Delta_s = -w_s$, and the scale is gone. With $a_s = -0.5$ half of the scale stays and half of its noise
reduction acts.

With Protect stars (`protect_stars`) the first row takes $w^R_s$ in place of $w_s$. The stars are not in
the rest and keep their height. The second row always acts on the image.

With Result (`result`) set to Details the process gives $x' - x$ for every channel, with values around 0.

### Hard light

With Blend (`blend`) set to Hard light, $x' = x + \sum_s \Delta_s$ holds for the weakening and the noise
reduction only and gives $y$. The strengthenings, the terms with $a_s > 0$ in the first row above, are summed
on their own:

$$
d = \min\left(\max\left(\sum_{a_s > 0} a_s \left(w_s - \min(\max(w_s, -t_s), t_s)\right), -1\right), 1\right)
$$

$$
x' = \begin{cases}
y + d y & d < 0 \cr
y + d (1 - y) & d \ge 0
\end{cases}
$$

Code: `engine/src/processes/multiscale_detail.cpp`, functions `change_of_plane` and `hard_light_change`.
This is [Hard light](../methods/blend-modes.md#overlay-and-hard-light) of a layer $1/2 + d/2$ over
$y$. Leaving the noise reduction out is Starbench's choice: near black the two signs of the noise would get
different weights, and the sky would become brighter.

The factors $y$ and $1 - y$ take $y$ as 0 below 0 and as 1 above 1. A sample within 0 to 1 therefore stays
there, and one outside does not move further out.

In a colour image $d$ comes from the brightness $I_1$, also with Each channel. There the weakening and the
noise reduction stay those of each channel. Details of each channel laid over it with Hard light would change
the channels by different factors and so the hue. A darkening multiplies every channel by the same factor, and
a brightening follows the largest channel:

$$
C' = \begin{cases}
C + d C & d < 0 \cr
C + d (1 - M) \dfrac{(1 - q) + q C / I_1}{(1 - q) + q M / I_1} & d \ge 0
\end{cases}
$$

with $q$ as in [Putting a new brightness back](../methods/opponent-colour.md#putting-a-new-brightness-back).

Code: `engine/src/processes/multiscale_detail.cpp`, functions `each_channel_with_hard_light` and
`hard_light_brightness`; `engine/src/multiscale/opponent_colour.h`, function `ratio_share`.
Starbench's choice: the largest channel gets exactly what Hard light gives it, and the others follow in the
same ratio. This keeps the hue. Near black $q$ is 0, and a brightening adds the same
amount to every channel, so that colour noise does not grow. In a grey pixel both rows are Hard light itself.
A channel below 0 counts as 0 in both rows. If $M$ is above 1, the first row takes $d / M$ in place of $d$, and
nothing is brightened.

With **Protect stars**, the boost comes from the layers of the background $R$. Hard light also acts
on the background when the layers are put back together. In one channel, apply the rule to $y - S$
and add the model $S$ back. Limit a brightening to the room left up to white in the full sample $y$.
Otherwise a dark lane could take the light of a star in it, or a bright band could push it above 1.

In RGB the model estimates the brightness of the star. For positive $I_1$, set aside the fraction
$\min(S / I_1, 1)$ of each channel, otherwise zero. Darken the remaining part of each channel by the
same factor. For a brightening, compute the change of the largest channel on its remaining part, limit
it to the room up to white and distribute it by the same shares as above.

With Colour (`colour`) set to Colour the brightness does not change, and Blend has no effect.

### Colour

**Each channel** treats every channel with its own noise. The other two split the pixel as described in
[Opponent colour](../methods/opponent-colour.md):

- **Brightness** treats $I_1$ and [puts the new brightness
  back](../methods/opponent-colour.md#putting-a-new-brightness-back). Bright pixels keep the ratios of
  their channels; near black the change is added.
- **Colour** treats $I_2$ and $I_3$, each with its own noise, and keeps $I_1$.

### What it does to stars and sky

`tests/multiscale_detail_test.cpp` measures the process on made-up scenes of one channel: a star field with a
nebula, and dark lanes beside stars. The comments and limits of the test state these results.

**Noise reduction** on the scales of 1, 2, 4 and 8 pixels, with thresholds of 3, 2, 1 and 0.5 and reductions
of 1, 0.7, 0.5 and 0.3, with either choice of Layers:

- On the clear sky away from stars 0.14 of the noise is left.
- Faint stars of 3 to 10 noise widths keep 97 % of their peak, and at least 99 % of their light within 4
  pixels. Both are medians over the stars.
- Bright stars of 100 to 1000 noise widths get no halo. Between 3 and 10 pixels from the centre the light
  differs from the true one by 0.3 to 0.6 % of the light of the star, as the median over the stars.

**Strengthening.** All rows have a threshold of 3. The contrast is that of the nebula in the scales that are
strengthened, where its structure stands out of the noise. The ring is the darkest circle around a bright
star, against the same image without the bright stars, in noise widths of the sky, for the worst star. The
light is that within 8 pixels of a bright star, as the median over the stars.

| Scales in pixels | Layers | Amount | Protect stars | Contrast | Ring on the sky | Ring on the nebula | Light |
|---|---|---|---|---|---|---|---|
| 1 and 2 | Median-wavelet | 2.5 | off | 1.57 times | 0.01 | 0.10 | 2.8 times |
| 1 and 2 | Median-wavelet | 4.5 | off | 2.02 times | 0.03 | 0.32 | not stated |
| 1 and 2 | Median-wavelet | 3 | on | 1.08 times | below 0.1 | below 0.1 | 1.00 times |
| 1 and 2 | Wavelet | 1 | off | not stated | 8.3 | not stated | not stated |
| 4 and 8 | Median-wavelet | 1 | off | 1.7 times | at most 0.09 | at most 0.09 | not stated |
| 16 and 32 | Median-wavelet | 1 | off | 2.0 times | at most 0.09 | at most 0.09 | not stated |

The noise of the sky grows by 0.9 % in the first row and by 1.7 % in the second. In the last two rows a dark
lane within 40 pixels of a star deepens 1.00 to 1.02 times as much as without the star.

On made-up star fields a strengthening of 1 and 2 pixels with Median-wavelet to a contrast of 1.5 times
raises the light of bright stars within 8 pixels 1.4 to 3 times, unless Protect stars keeps it
(`engine/src/processes/multiscale_detail.cpp`).

No limit acts on the rings. They become deeper with larger amounts and beside saturated areas, whose flat
top the medians keep in the smoothing. A white square of 5 × 5 pixels on black, with the scale of 1 pixel
strengthened by 1, darkens the pixel beside the middle of its edge by 9/32 of its height, and by 5/16 with
Wavelet.

**Noise that neighbouring pixels share.** With a threshold of 3 and full reduction on every scale of an empty
sky, 0.0105 of the noise power is left with Median-wavelet and 0.0092 with Wavelet, if the noise is blurred by
0.6 pixels. Of independent noise 0.0046 and 0.0031 are left. Two to three times as much shared noise therefore
stays, mostly noise that the model of the compact sources holds.

## Edge cases, NaN and colour

- All amounts and noise reductions at 0: the image stays as it is, bit for bit, whatever the thresholds
  are. With **Result** set to **Details** the result is then 0.
- NaN and infinite values: stay as they are, also in the details, and do not affect their neighbours.
  With **Brightness** and **Colour** this holds for the whole pixel if one of its channels has no finite
  value; in the details its finite channels are then 0. With **Each channel** and **Hard light** such a pixel
  is not strengthened, and its finite channels are still weakened or freed of noise.
- Values outside 0 to 1: nothing is clipped. A strengthening with **Add** can give values below 0 and above
  1; with **Hard light** it does not. Samples
  near the largest 32-bit float can become infinite.
- No noise to measure: the thresholds are 0. A strengthening then acts on every detail, and a noise
  reduction removes nothing.
- An image of one channel: **Brightness** acts on it as Each channel does. **Colour** changes nothing, and
  the process says so.
- Images of two channels, or of more than three, are treated channel by channel, whatever **Colour** is
  set to.
- Selection and mask: the noise and the stars are measured in the whole image. A selection mixes the result
  with the old sample by its weight.
- A strengthening with **Hard light** makes a linear image count as stretched and removes a flux calibration
  from the header.
- With all other settings a flux calibration in the header stays, because a unit of the samples still stands for the same light.
  The light of single stars can change all the same.

## GPU

<!-- BEGIN GENERATED GPU multiscale_detail -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU multiscale_detail -->

A device computes the medians of radius 8, 16, 32 and 64: those of the layers with Median-wavelet, and
the last one of the model of the [compact sources](../methods/compact-sources.md), which noise reduction
and **Protect stars** use. Everything else stays on the CPU. The page
[GPU exactness](../methods/gpu-exactness.md) says when the program takes which device.

The whole process runs on the CPU if the settings need no such median, and with **Colour** on an image of
one channel. It also does so on a device that cannot compute the medians, and then says why. The device
needs fast 64-bit floating point and 16 bytes of its memory for each pixel and up to 64 MiB more; with less
memory it takes the image in strips.

`tests/median_gpu_test.cpp` compares the bits of the result with those of the CPU.

## From the command line and Python

- `starbench-cli apply multiscale_detail input.xisf output.xisf --scale-8-amount 0.5 --scale-8-threshold 3`;
  see [Command line](../cli.md).
- `starbench.multiscale_detail(image, scale_8_amount=0.5, scale_8_threshold=3)`; see
  [Python](../python.md). The image is changed in place.

## Sources

- [S1] J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The Multiscale
  Approach", Cambridge University Press (1998), chapter 1. Used for: the wavelet layers and changing the
  layers of a decomposition.
- [S2] J.-L. Starck, F. Murtagh and J. M. Fadili, "Sparse Image and Signal Processing", Cambridge
  University Press (2010), chapter 6. Used for: the median-wavelet transform.
- [S3] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer (2006),
  chapters 2 and 6. Used for: the starlet transform and thresholds for each scale from the noise.

The noise part from the rest without the compact sources, the core weight, the part beyond the threshold,
weakening and noise reduction together, the strengthening of the rest, and the choice of the constants are
Starbench's own construction, and no code was taken from anywhere. The sources of the noise measurement and
of the model of the compact sources are on the method pages linked above.

## See also

- [Multiscale median](../methods/multiscale-median.md), [Starlet transform](../methods/starlet-transform.md),
  [Compact sources](../methods/compact-sources.md) and
  [Detail layer thresholds](../methods/detail-layer-thresholds.md), the mathematics
- [Wavelet Noise Reduction](wavelet_noise_reduction.md) and [Wavelet Sharpening](wavelet_sharpening.md), with
  a few settings for all scales
- [Dark Structure Enhancement](dark_structure_enhancement.md), to deepen dark nebulae only
- [Faint Stars](faint_stars.md), to lift faint stars
