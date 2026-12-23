<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Unsharp Mask

`unsharp_mask` · Menu: Noise and Detail · Linear data: no · GPU: bit-equal, fast variant

Unsharp Mask sharpens edges and fine detail. It subtracts a blurred copy from the image, which leaves the
detail, and adds that detail to the image once more.

## When to use it

- The stretched image needs a last touch of crispness.
- Not on a linear image: there it draws dark rings around stars at once. Use
  [Wavelet Sharpening](wavelet_sharpening.md) on linear data.
- For noisy images Wavelet Sharpening is the better choice too. It measures the noise and leaves it
  alone, while this process sharpens noise as well as detail unless you set a threshold.

## In the program

The window has a row for each parameter. A way to start:

1. Keep **Radius** small and **Amount** moderate.
2. If the background becomes grainy, raise **Threshold** to a few times the noise of the background.
3. If dark rings appear around stars, raise **Deringing**.
4. If the cores of stars become too bright or grow into white discs, raise **Star protection**.

While you look at the image reduced in size, the preview may sharpen a reduced copy, with the radius
reduced alike. It always uses the full image with **Star protection** above 0, and with **Threshold**
above 0 while **Radius** is below 5 pixels. Apply always computes the full image.

## Parameters

<!-- BEGIN GENERATED PARAMETERS unsharp_mask -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Radius | `radius` | real number from 0.3 to 50 px | `1.5` px | The standard deviation (sigma) of the blur, in pixels: details of about this size and smaller are sharpened. |
| Amount | `amount` | real number from 0.05 to 5 | `0.5` | How much of the difference to the blurred copy is added: 0.5 (the default) is moderate, 1 doubles the fine detail. |
| Threshold | `threshold` | real number from 0 to 0.5 | `0` | Differences smaller than this, in the units of the image (0 to 1), are not sharpened, and larger ones only by what exceeds it. 0 (the default) sharpens everything, noise included. |
| Colour | `colour` | one of `each_channel`, `brightness` | `each_channel` | How a colour image is sharpened. Each channel (the default) sharpens red, green and blue on their own, so that the details keep their colour. Brightness only keeps the ratios of the channels in bright pixels and their differences near black to avoid amplifying colour noise. On a linear image the faint rim of a coloured star therefore keeps the star's colour where it should take that of the sky, wherever the rim lies six or more widths of the sky noise above black and its sharpened brightness stays above black. Mono images and images with other than three channels are always sharpened channel by channel.<br>`each_channel` (Each channel): Sharpens red, green and blue each on its own.<br>`brightness` (Brightness only): Changes red, green and blue by the same factor in bright pixels and by the same amount near black or when the result falls to black or below. |
| Deringing | `deringing` | real number from 0 to 1 | `0` | How much of the dark ring around stars and other small bright objects is prevented: the part of the darkening that the bright object itself causes. 1 prevents it, 0 (the default) lets it go. Dark lanes and the edges of larger structures are sharpened either way, except right beside a bright object. |
| Star protection | `star_protection` | real number from 0 to 1 | `0` | How much stars are kept as they are: bright compact objects that make up most of their pixels' value are left unsharpened, so their cores do not brighten or grow, while fainter detail is sharpened as before. 0 (the default) sharpens stars as well; 1 holds them almost unchanged: in tests, the peaks of stars that make up most of their pixels' value did not rise and no pixel turned white, though at large radii a wide star on bright nebula can still gain up to a tenth in flux or lose some of its core. Bright compact nebula detail, such as bright knots and filaments on dark sky, and the cores of galaxies are held like stars. |

<!-- END GENERATED PARAMETERS unsharp_mask -->

- **Each channel** or **Brightness only**: keep Each channel where the colour of faint edges matters, such
  as the rim of a coloured star against the sky. Brightness only sharpens the three channels together, so
  bright pixels keep the ratios of their channels.
- **Deringing** or **Star protection**: Deringing takes away most of the dark ring but lets the stars
  brighten. Star protection leaves the stars nearly as they are, without a brighter core and without a
  ring of their own. Both can be used together.

## Method

1. The image is blurred with a Gaussian, and the difference between image and blur is the detail.
   Differences within **Threshold** are set to 0 and larger ones reduced by it.

   Code: `engine/src/processes/unsharp_mask.cpp`, functions `sharpened` and `with_difference`.

2. With **Star protection** the part that small bright objects have in the difference is taken out
   first.

   Code: `engine/src/processes/unsharp_mask.cpp`, functions `bright_compact_part`, `spread_share` and
   `protected_part`.

3. The difference, times **Amount**, is added to the image.

   Code: `engine/src/processes/unsharp_mask.cpp`, function `with_difference`.

4. With **Deringing** the darkening that a small bright object causes around itself is given back, up to
   the old value of the pixel.

   Code: `engine/src/processes/unsharp_mask.cpp`, function `deringed`.

5. With **Brightness only** the steps act on the brightness of a colour image, and the new brightness is
   put back into the three channels.

   Code: `engine/src/processes/unsharp_mask.cpp`, type `UnsharpMask`.

## Mathematics

The blur is the [Gaussian](../methods/convolution-and-boundaries.md#gaussian) of Gaussian Blur, with
Radius (`radius`) as its standard deviation in pixels.

| Symbol | Meaning |
|---|---|
| $x$, $x'$ | a sample of the image before and after |
| $G * x$ | the image blurred with the Gaussian |
| $a$ | Amount (`amount`) |
| $t$ | Threshold (`threshold`), in the units of the image |
| $d$ | difference to the blurred copy |
| $v$ | the sharpened sample, before the deringing |
| $h$, $h_p$ | half width of the square for the deringing and for the star protection, in pixels |
| $T_h(x)$ | the bright, compact part of the image: the image minus the opening of its lightly smoothed copy, with a square of half width $h$; 0 where this is negative |
| $s$ | the bright, compact part for the deringing |
| $e$ | how far this part alone would pull the result down |
| $D$ | Deringing (`deringing`) |
| $s_p$ | the bright, compact part for the star protection |
| $\varrho$ | share of $s_p$ in the value of the sample, from 0 to 1 |
| $\varrho_9$ | largest $\varrho$ within 9 × 9 pixels |
| $W$ | weight of the protection, from 0 to 1 |
| $P$ | Star protection (`star_protection`) |
| $p$ | the protected part |

### Sharpening

$$
d = x - G * x, \qquad v = x + a \thinspace \mathrm{sign}(d) \max(\lvert d \rvert - t, 0)
$$

Code: `engine/src/processes/unsharp_mask.cpp`, functions `sharpened` and `with_difference`.
Source: [S1] for the difference and its addition; the threshold is Starbench's choice: noise within it is
not sharpened, and the change grows continuously beyond it, without the edge a hard cut would draw.

Without the two rules below, $x' = v$. With $a = 1$ and $t = 0$ the fine detail is doubled.

### Deringing

Beside a star the blurred copy is brighter than the image. The difference is negative there, and
sharpening draws a dark ring. The rule finds the bright, compact part of the image, computes the ring that
this part alone would cause, and gives it back.

The [top-hat](../methods/morphology.md#top-hat) $T_h(x)$ holds every bright object into which a square of
$2h + 1$ pixels does not fit. Nebulae and the background are larger and are not in it. The opening starts
from the image after the first smoothing of the [starlet transform](../methods/starlet-transform.md), so
that single noisy pixels do not lower it. It is subtracted from the image itself, so the core of a star
stays in $T_h(x)$.

$$
s = T_h(x), \qquad h = \lceil 2 \cdot \text{radius} \rceil, \qquad
e = \max(a (G * s) - (1 + a) s, \thinspace 0)
$$

$$
x' = \begin{cases}
\min(x, \thinspace v + D e) & v < x \cr
v & v \ge x
\end{cases}
$$

Code: `engine/src/processes/unsharp_mask.cpp`, functions `smoothed_for_opening`,
`bright_compact_part` and `deringed`, type `UnsharpMask`.
Source: [S2] and [S3] for the opening and the top-hat; the smoothing before the opening and the link to the
ring are Starbench's choice: single noisy pixels then do not lower the opening, and only the darkening that
the bright object itself causes is given back.

$e$ follows from sharpening $s$ alone without a threshold: $s + a(s - G * s) = (1 + a)s - a(G * s)$. Where
this is below 0 it is the ring, and $e$ is its depth. The limit $\min(x, \dots)$ lets a darkening become
weaker but never turns it into a brightening, and where sharpening brightens, nothing changes.

Dark lanes away from bright objects have $s = 0$ and $G * s = 0$, so the rule does nothing there. Right
beside a bright star a dark structure loses part of its deepening, up to all of it. With a threshold above
0 the same $e$ meets a smaller darkening, so the rule takes a larger share of it.

### Star protection

Sharpening raises the core of a star and makes the white disc of a bright star grow. This rule takes the
star's own part out of the difference:

$$
s_p = T_{h_p}(x), \qquad h_p = \max(\lceil 2 \cdot \text{radius} \rceil, 8), \qquad
\varrho = \frac{s_p}{\max(x, s_p)}
$$

$$
W = \min\left(\max\left(\frac{\varrho_9 - 0.3}{0.3}, \thinspace 0\right), 1\right), \qquad
p = P W s_p
$$

$$
d = (x - G * x) - (p - G * p)
$$

Code: `engine/src/processes/unsharp_mask.cpp`, functions `smoothed_for_opening`,
`bright_compact_part`, `spread_share`, `protection_weight`, `protected_part` and `sharpened`.
Source: [S2] and [S3] for the opening and the top-hat; the smoothing before the opening, the weight and
taking out the part are Starbench's choice: single noisy pixels then do not lower the opening, and a star
makes up most of the value of its core, faint nebula detail only little.

This $d$ takes the place of the first one, before the threshold. $\varrho$ is 0 where $s_p = 0$. Up
to a share of 0.3 nothing is protected, from 0.6 on everything. Where $P = 1$ and $W = 1$ as far as
the blur reaches, the star's own difference $s_p - G * s_p$ is gone. Its peak does not rise, its own
ring does not appear, and its light stays, because $p - G * p$ adds up to 0. The least half width of
8 pixels lets the square pass over the white core of a saturated star of up to about 7 pixels'
radius. The spread over 9 × 9 pixels keeps the weight even over the core.

In an image of three channels with **Each channel**, all channels share the weight $W$ of the brightness
$I_1$. A weight of its own for each channel would hold a coloured star in one channel and sharpen it in
another, and change its colour.

### Brightness only

The formulas act on the brightness $I_1$. [Putting a new brightness
back](../methods/opponent-colour.md#putting-a-new-brightness-back) describes how the three channels follow:
in bright pixels they are multiplied, near black the change is added, and in between the two are mixed. A
change that would bring the brightness to 0 or below is always added.
The noise of the sky, which sets the limits, is measured
[from neighbouring samples](../methods/noise-estimation.md#brightness-of-a-colour-image), for a preview on a
reduced copy in that copy.

### What the two rules do and cost

The comment at the top of `engine/src/processes/unsharp_mask.cpp` states these results. They were measured
on made-up stars of 1.7 and 4 pixels width (standard deviation) on sky and nebula, with radii from 1.5 to
20.

**Deringing** at 1, with Amount 1 and no threshold:

- The ring of the brightest star falls from up to 12 noise widths to about 1, and to 2.2 on the nebula at
  radius 20.
- A dark lane away from stars keeps 0.83 to 0.93 of its deepening from radius 3 on, and 0.58 at radius
  1.5. With a threshold it keeps less: at radius 3 it is 0.65 with a threshold of one noise width and 0.37
  with 2.5.
- Empty sky becomes 0.20 to 0.26 noise widths brighter, because its darker grains are lifted.

**Star protection** at 1, with Amount 0.5 and 1, Threshold 0 and 0.01 and Deringing 0 and 1, for stars that
make up at least 0.7 of the value of their core:

- The peak changes by a factor of 0.99 to 1.00, and no pixel turns white that was not white before.
- The width stays within 1.5 % and the light within 7 %. At radius 20 a wide saturated star on a bright
  nebula can gain up to 10 % of light, and the core of a wide bright star there can shrink to 0.85 of its
  area, measured at 0.9 of the peak.
- Faint nebula detail with a share below 0.3 keeps its sharpening, at least three quarters of it 8 pixels
  beside a star.

The protection judges brightness against the surroundings, not shape. What it holds back besides stars:

- Bright knots and filaments on a dark sky and small planetary nebulae. A knot of 0.2 on a nebula of 0.25
  keeps about half of its sharpening; knots and filaments of 0.3 on a sky of 0.1 keep none.
- The cores of galaxies. From radius 8 on they come out 4 to 7.5 noise widths darker than before, with a
  faint bright ring.
- Noise and the faintest stars on a linear image whose background is near 0, where every grain has a high
  share.

A saturated star whose white core is wider than about 8 pixels' radius gets no protection below radius 4.
The share does not change when the image is multiplied by a factor, but it does with the level of the sky
under it.

## Edge cases, NaN and colour

- NaN and infinite values: stay as they are, and are left out of the blur and the openings. With **Brightness
  only** this holds for the whole pixel if one of its channels has no finite value. The shared weight of the
  star protection leaves such a pixel out as well, but its finite samples are still sharpened.
- Values outside 0 to 1: nothing is clipped. Sharpened stars can become brighter than white, and dark
  pixels can fall below 0.
- Samples of 0 or below with a bright, compact part count as fully protected ($\varrho = 1$).
- Colour, alpha and further channels: an image of three channels follows **Colour**. Any other image is
  sharpened channel by channel, with a weight of the star protection for each channel.
- Selection and mask: a selection mixes the sharpened sample with the old one by its weight.
- A flux calibration in the header stays, because a unit of the samples still stands for the same light.

## GPU

<!-- BEGIN GENERATED GPU unsharp_mask -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample, except near values that lie within rounding of a threshold and may be decided the other way; the tests allow this for a fraction of 1E-05 of the samples of their images. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU unsharp_mask -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the GPU
device. Previews use the fast variant, also while the CPU is chosen if the computer has a discrete or
integrated graphics card. Apply, the command line, Python and the MCP server use the bit-equal path when a
device is chosen.

Every setting runs on the device. **Deringing**, **Star protection** and **Brightness only** look further
around each pixel than the blur alone, with Star protection up to 406 pixels at radius 50. If the device
cannot hold tiles that large, the step fails with a message.

The bit-equal path repeats the operations of the CPU in the same order in 64-bit arithmetic;
`tests/exact_gpu_processes_test.cpp` compares the bits. The bound of the fast variant follows from the
rounding errors of its steps (`engine/src/processes/gaussian_smoothing_fast.comp`, and
`engine/src/processes/unsharp_mask_fast.comp` with one of the three settings above). In two cases a preview
takes the bit-equal path instead:

- The bound for the settings would exceed 1e-4. At radius 1.5 that begins at an Amount of about 4 with
  Deringing, 2.7 with Star protection, 2 with both, 4 with Brightness only and 0.6 with all three.
- Star protection is on, and the image holds a sample other than 0 that is smaller than $2^{-100}$ in
  magnitude.

With **Brightness only** a pixel can differ by more than the bound where its sharpened brightness is almost
0, because rounding then decides whether the change is added or multiplied.

## From the command line and Python

- `starbench-cli apply unsharp_mask input.xisf output.xisf --radius 2 --amount 0.7 --deringing 1`; see
  [Command line](../cli.md).
- `starbench.unsharp_mask(image, radius=2, amount=0.7, deringing=1)`; see [Python](../python.md). The image
  is changed in place.

## Sources

- [S1] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008), section 3.6.3
  (unsharp masking and highboost filtering). Used for: the sharpening.
- [S2] R. Fisher, S. Perkins, A. Walker and E. Wolfart, "Hypermedia Image Processing Reference" (HIPR2),
  University of Edinburgh (2003), "Morphology - Opening",
  <https://homepages.inf.ed.ac.uk/rbf/HIPR2/open.htm>. Used for: the opening of an image.
- [S3] "Top-hat transform", English Wikipedia, <https://en.wikipedia.org/wiki/Top-hat_transform> (read
  2026-12-20). Used for: the image minus its opening.

The soft threshold, the deringing and the star protection are Starbench's own rules.

## See also

- [Convolution and boundaries](../methods/convolution-and-boundaries.md), [Morphology](../methods/morphology.md)
  and [Opponent colour](../methods/opponent-colour.md), the mathematics
- [Wavelet Sharpening](wavelet_sharpening.md), which measures the noise and leaves it alone
- [Multiscale Detail](multiscale_detail.md), with settings for each scale
- [Gaussian Blur](gaussian_blur.md), the blur alone
