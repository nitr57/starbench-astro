<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Saturation

`saturation` · Menu: Colour · Linear data: no · GPU: bit-equal

Saturation makes colours stronger or weaker and leaves the brightness and the hue of every pixel as
they are. You can limit it to a range of hues, and it can spare the dark background and the brightest
parts.

## When to use it

- The image is stretched, its colours and its background are right, and nebulae, galaxies or stars look
  pale.
- Only one colour should become stronger, for example the red of hydrogen clouds: set **Hue** to 0 and
  **Hue range** to 60.
- The colours are too strong: an amount below 1 makes them weaker, and 0 makes the image grey.
- Several ranges of colour need different changes, or a hue should turn: use
  [Colour Ranges](colour_ranges.md).
- The colours are wrong rather than weak: use [Colour Balance](colour_balance.md) first.

## In the program

The window has the parameters below, with no editor of its own. The preview computes the whole image; a
reduced version may appear first. The process can also be an adjustment layer.

### Where to start

- An amount between 1.2 and 2 is typical. If the colour becomes blotchy, a little colour noise reduction
  afterwards helps.
- Set **Protect shadows below** to about the brightness of your background, which holds mostly colour
  noise. The default of 0.25 suits a background as [Auto Stretch](auto_stretch.md) leaves it.
- If nothing seems to change, look at the brightness of the object. With the defaults the full effect is
  reached only from a luminance of 0.5 on.
- To make the whole image grey, set **Amount**, **Protect shadows below** and **Shadow fade** to 0,
  leave **Hue range** at 360 and switch **Protect highlights** off. Otherwise the protected parts
  and the other hues keep some of their colour.

## Parameters

<!-- BEGIN GENERATED PARAMETERS saturation -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 0 to 4 | `1.5` | How strong the colours become: 1 leaves them as they are, above 1 makes them stronger (2 doubles every pixel's distance from grey), below 1 weaker, 0 makes the image grey. |
| Hue | `hue_centre` | | real number from 0 to 360 degrees | `0` degrees | The colour in the middle of the hue range, on the colour circle: 0 red, 60 yellow, 120 green, 180 cyan, 240 blue, 300 magenta. Has no effect while the hue range is 360. |
| Hue range | `hue_width` | | real number from 0 to 360 degrees | `360` degrees | How wide the range of hues around Hue is that changes fully. 360 changes every hue; less leaves the other hues as they are. Pure grey has no hue and never changes. |
| Hue falloff | `hue_falloff` | Fine tuning | real number from 0 to 180 degrees | `30` degrees | Over how many degrees beyond either end of the hue range the effect fades out smoothly. 0 gives a sharp edge, which can show as a seam where the hue of a nebula passes the end of the range. |
| Protect shadows below | `shadow_limit` | | real number from 0 to 1 | `0.25` | Pixels with a luminance below this stay as they are, so that the colour noise of the background does not grow. Set it to about the brightness of the background; 0 changes everything brighter than black. |
| Shadow fade | `shadow_fade` | Fine tuning | real number from 0 to 1 | `0.25` | Over how wide a range of luminance above the shadow limit the effect grows smoothly to its full strength. 0 gives a sharp step. |
| Protect highlights | `protect_highlights` | | `true` or `false` | `true` | On: the brightest pixels, such as the cores of stars, keep their colour; the effect fades out towards the highlight limit. Off: they change like the rest. |
| Protect highlights above | `highlight_limit` | Fine tuning | real number from 0 to 1 | `1` | With Protect highlights on, pixels with a luminance above this stay as they are. |
| Highlight fade | `highlight_fade` | Fine tuning | real number from 0 to 1 | `0.2` | Over how wide a range of luminance below the highlight limit the effect fades out smoothly. 0 gives a sharp step. |
| Keep within 0 to 1 | `keep_in_range` | Fine tuning | `true` or `false` | `true` | On: a pixel whose stronger colour would take a channel above 1 or below 0 gets only as much more colour as fits, with its brightness and hue kept. Off: such values are kept as they come. |

<!-- END GENERATED PARAMETERS saturation -->

With `protect_highlights` on, `shadow_limit` must be below `highlight_limit`. Otherwise the process
refuses to run, because no pixel would change.

A pixel that is exactly grey has no colour to change and stays as it is, also with a `hue_width` of 360.

## Method

1. The luminance of the pixel decides how much of the effect it gets: none in the protected shadows and
   highlights, and all of it between the fades.

   Code: `engine/src/processes/saturation.cpp`, functions `saturated` and `ramp`.

2. If the hue range is below 360, the hue of the pixel decides as well.

   Code: `engine/src/processes/saturation.cpp`, function `hue_weight`.

3. The colour is moved away from the grey of the same luminance, or towards it. With **Keep within 0 to
   1** on, a pixel gets only as much more colour as fits into the range.

   Code: `engine/src/processes/saturation.cpp`, function `saturated`.

## Mathematics

The change of the colour by a factor $k$, the chroma plane with its coordinates $a$ and $b$, and the limit
of **Keep within 0 to 1** are on the page
[Colour spaces](../methods/colour-spaces.md#the-chroma-plane-of-saturation-and-colour-ranges) [S1] [S3].
This section says how $k$ follows from the settings.

| Symbol | Meaning |
|---|---|
| $\bar{Y}$ | [luminance](../methods/colour-spaces.md#luminance) of the pixel, from the samples as they are [S2] |
| $k$ | factor for the distance of the pixel from its grey |
| $A$ | `amount` |
| $w_s$, $w_h$, $w_c$ | weights for shadows, highlights and hue, each from 0 to 1 |
| $L$, $F_s$ | `shadow_limit` and `shadow_fade` |
| $T$, $F_h$ | `highlight_limit` and `highlight_fade` |
| $h$ | hue of the pixel: the angle of $(a, b)$ |
| $h_0$, $D$, $E$ | `hue_centre`, `hue_width` and `hue_falloff`, in degrees |
| $r(v; l, u)$ | smooth step of $v$ from 0 at $l$ to 1 at $u$ |

### The factor

$$
k = 1 + (A - 1) \thinspace w_s w_h w_c
$$

Code: `engine/src/processes/saturation.cpp`, functions `settings_for` and `saturated`.
Starbench's choice: where a weight is 0 the pixel stays as it is, and where all are 1 it gets the full
amount.

$w_h = 1$ with `protect_highlights` off, and $w_c = 1$ with a `hue_width` of 360.

### Shadows and highlights

$$
r(v; l, u) = \begin{cases}
1 & v \ge u \cr
0 & v \le l, \thinspace v < u \cr
t^2 (3 - 2t), \quad t = \dfrac{v - l}{u - l} & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/saturation.cpp`, function `ramp`.
Source: [S5].

$$
w_s = r(\bar{Y}; L, L + F_s), \qquad w_h = r(-\bar{Y}; -T, -(T - F_h))
$$

Code: `engine/src/processes/saturation.cpp`, functions `settings_for` and `saturated`.
Starbench's choice: the colour noise of the background and the cores of stars stay as they are.

With the defaults the effect grows from a luminance of 0.25 to 0.5, is full up to 0.8, and falls to
nothing at 1. With a fade of 0, a pixel exactly at the limit changes.

### The range of hues

The weight is found without computing an angle. With

$$
s = a \cos h_0 + b \sin h_0, \qquad q = \frac{s \lvert s \rvert}{a^2 + b^2}
$$

$q$ equals $\cos(h - h_0) \lvert \cos(h - h_0) \rvert$. It falls from 1 to $-1$ as the hue moves from $h_0$
to the opposite side of the colour circle.

Code: `engine/src/processes/saturation.cpp`, function `hue_weight`.
Source: [S3] and [S4] for the hue and its circle; the weight without an angle is Starbench's choice: it
is exact and cheap to compute.

$$
w_c = r(q; q_o, q_i), \qquad q_i = \cos\frac{D}{2} \left\lvert \cos\frac{D}{2} \right\rvert, \qquad
q_o = \cos e \thinspace \lvert \cos e \rvert, \quad e = \min\left(\frac{D}{2} + E, 180\right)
$$

Code: `engine/src/processes/saturation.cpp`, functions `settings_for` and `hue_weight`.
Starbench's choice: the weight is 1 up to $D/2$ on either side of $h_0$, 0 from $D/2 + E$ on, and falls
smoothly between.

With $D = 60$ and $E = 30$ around red, hues up to 30 degrees from red get the full effect. At 45 degrees
it is half, and from 60 degrees, yellow or magenta, there is none.

## Edge cases, NaN and colour

- NaN: a pixel with NaN or an infinite value in one of its three colours stays as it is, bit for bit.
- Values outside 0 to 1: a pixel that starts outside the range may stay there. With `keep_in_range` on,
  its channels stay between its own smallest and largest value where these lie beyond 0 or 1. With it off,
  stronger colours can go below 0 and above 1, and nothing is clipped.
- Dark pixels: a pixel with a luminance below 0 never changes, and neither does one of exactly 0 while the
  shadow fade is above 0.
- Colour, alpha and further channels: images with one or two channels stay as they are. Channels after
  the third stay as they are.
- Selection and mask: a selection mixes the new sample with the old one by its weight. A mask has one
  channel, so the process leaves it as it is.
- Header: the keywords of a [Flux Calibration](flux_calibration.md) are removed, because the colours no
  longer stand for the measured light.

## GPU

<!-- BEGIN GENERATED GPU saturation -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU saturation -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. Saturation has no fast variant, so previews and kept steps on a GPU device both use the
reference path.

The result is bit-equal because the kernel repeats the operations of the CPU in the same order with
64-bit arithmetic. The cosines and sines of the hue settings are computed once on the CPU and handed to the
device. `tests/exact_gpu_processes_test.cpp` compares the bits.

## From the command line and Python

- `starbench-cli apply saturation input.xisf output.xisf --amount 1.4 --hue-centre 0 --hue-width 60`; see
  [Command line](../cli.md).
- `starbench.saturation(image, amount=1.4, hue_centre=0, hue_width=60)`; see [Python](../python.md). The
  image is changed in place.

## Sources

- [S1] P. Haeberli and D. Voorhies, "Image processing by linear interpolation and extrapolation", IRIS
  Universe 28, Silicon Graphics, 1994; a shorter version stands at
  http://www.graficaobscura.com/interp/index.html. Used for: moving a pixel away from its grey or
  towards it.
- [S2] Recommendation ITU-R BT.709-6, "Parameter values for the HDTV standards for production and
  international programme exchange", 2015, item 3.2. Used for: the luminance weights.
- [S3] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson 2008, section 6.2.3,
  equation 6.2-2. Used for: the hue as an angle about the grey axis.
- [S4] A. R. Smith, "Color gamut transform pairs", Computer Graphics 12(3) (Proceedings of SIGGRAPH 78),
  12-19. Used for: the colour circle with red at 0 degrees.
- [S5] D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2. Used for: the
  smooth step.

## See also

- [Colour spaces](../methods/colour-spaces.md)
- [Colour Ranges](colour_ranges.md), for several ranges, with hue and lightness
- [Curves](curves.md), for a curve on the chroma
- [Colour Balance](colour_balance.md) and [SCNR](green_cast_removal.md), to use before
