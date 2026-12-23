<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Add Narrowband

`add_narrowband` · Menu: Channels · Linear data: either · GPU: CPU only

Add Narrowband colours a black and white image, such as an H-alpha stack, and puts it into a colour
image. You choose the colour by its hue and say how strongly it goes in.

## When to use it

- You have an RGB image of a nebula or galaxy and a separate H-alpha image, and want the red gas to
  stand out.
- You want to add O III in turquoise to an image that already has its stars and its colours.
- To make a palette from narrowband images alone, use [Combine Channels](../procedures/channels.md).
  It makes a new image; Add Narrowband changes one that exists.
- A narrowband image also holds starlight. Take it out first with [Continuum
  Subtraction](continuum_subtraction.md) if the stars and galaxies of the colour image are to keep
  their colours.

The narrowband image must show the same field at the same size, pixel on pixel. Register it with
[Star Alignment](../procedures/star_alignment.md) first.

### Which blend to take

| Blend | For | What it does |
|---|---|---|
| Add (linear) | linear images | Light adds up, as on the sensor. Bright parts can go above 1; the stretch that follows brings them back. |
| Screen (stretched) | stretched images | Brightens, but white stays white. An image from 0 to 1 stays in this range. |
| Lighten | both | Only pixels where the coloured source is brighter than the channel change. |

A red filter already lets H-alpha through, so the red channel holds this light, and **Add** counts
it a second time. **Lighten** does not. It compares the source without its background with the
channel as it is, sky included, so a faint nebula below the sky level of the channel does not show.

## In the program

**Source** lists the open images. **Hue** and **Strength** set the colour: a hue of 0 is red, for
H-alpha or S II; about 210 is turquoise, for O III. **Source background** and **Saturation** are in
the folded section **Fine tuning**.

The preview shows the result on the target. It computes the whole image at full size, with the
source as it is open at that moment. If the source has another size or more than one channel, a line
in the window says so, and **Apply** is off. Without a source, **Apply** leaves the image as it is
and says so.

The step stands in the history of the colour image. It keeps the name of the source and the result,
so undo and redo work after the source is closed. A process icon reads the image that is open under
this name when you apply it. The process cannot be an adjustment layer, because a layer would have
to read the source again and again.

## Parameters

<!-- BEGIN GENERATED PARAMETERS add_narrowband -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Source | `source` | | text of at most 1024 bytes: the name of an image | empty | The one-channel image to add, such as the H-alpha or O III stack, chosen by name among the open images in the program, or as a file path on the command line. It must have the colour image's width and height.<br>Examples: `M42_Ha` |
| Hue | `hue` | | real number from 0 to 360 ° | `0` ° | The colour of the source on the colour wheel, in degrees: 0 red (H-alpha, S II), 60 yellow, 120 green, 180 cyan, 210 turquoise blue (O III), 240 blue, 300 magenta. 0 by default. |
| Strength | `strength` | | real number from 0 to 4 | `1` | How strongly the source goes in, from 0 to 4: the weight of the strongest channel of its colour. 1, the default, adds it as it is; 2 twice as bright. |
| Blend | `blend` | | one of `add`, `screen`, `lighten` | `add` | How the coloured source combines with the image: Add for linear images (the default), Screen for stretched images, Lighten only where it is brighter.<br>`add` (Add (linear)): Each channel plus the coloured source: light adds, so this is the arithmetic of linear images. Stretch after.<br>`screen` (Screen (stretched)): As two exposures on one frame: brightens, never beyond white. For stretched images within 0 to 1.<br>`lighten` (Lighten): Each channel becomes the coloured source where that is brighter and stays elsewhere: a channel that already holds the line's light does not count it twice. |
| Source background | `background` | Fine tuning | one of `measured`, `none` | `measured` | Measured (the default): the source's sky level is measured and taken off, so that it does not tint the image. None: the source is used as it is, for one whose background is removed already.<br>`measured` (Measured): The median of the source's sky, stars and nebula left out, is taken off before it is added.<br>`none` (None): The source is added as it is: its background must be 0 already. |
| Saturation | `saturation` | Fine tuning | real number from 0 to 1 | `1` | The purity of the colour, from 0 to 1: at 1, the default, the pure colour of the hue; lower values mix it towards white, so that the source goes into the other channels too; at 0 it goes into all three alike. |

<!-- END GENERATED PARAMETERS add_narrowband -->

**Strength** is the weight of the strongest channel, not the brightness for the eye. At the same
strength, a green source looks brighter than a blue one.

Leave **Source background** at **Measured** unless the sky of the source is at 0 already, for
example after [Gradient Removal](gradient_removal.md) with **Keep background level** off. Otherwise
the grey sky of the source goes in as well and tints the whole image in the chosen colour.

## Method

1. Hue, strength and saturation become one weight for each of red, green and blue.
   Code: `engine/src/channels/channels.cpp`, function `channel_colour_weights`.
2. With **Measured**, the sky level of the source is measured. A message states it.
   Code: `engine/src/processes/add_narrowband.cpp`, function `background_level`.
3. In every pixel this level is taken off the source, the rest is multiplied by the weight of the
   channel and blended with it. A channel with the weight 0 is copied.
   Code: `engine/src/processes/add_narrowband.cpp`, function `compute`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $h$ | parameter `hue`, in degrees; 360 counts as 0 |
| $a$ | parameter `strength` |
| $p$ | parameter `saturation`, the purity of the colour |
| $i$, $\varphi$ | sector of the colour wheel, 0 to 5, and the place in it, from 0 up to 1 |
| $r_c$ | share of channel $c$ in the pure colour of the hue, 0 to 1 |
| $w_c$ | weight of channel $c$ |
| $s$ | sample of the image named in `source` |
| $b$ | background of the source |
| $v$ | what the source brings to the channel |
| $x$, $x'$ | sample of the colour image in channel $c$, before and after |

### The colour

The colour wheel has six sectors of 60 degrees. At each border one or two channels are full and the
others empty; between the borders one channel rises or falls in a straight line:

$$
i = \lfloor h / 60 \rfloor, \qquad \varphi = h / 60 - i
$$

| Sector $i$ | Hues | $(r_R, r_G, r_B)$ |
|---|---|---|
| 0 | red to yellow | $(1, \varphi, 0)$ |
| 1 | yellow to green | $(1 - \varphi, 1, 0)$ |
| 2 | green to cyan | $(0, 1, \varphi)$ |
| 3 | cyan to blue | $(0, 1 - \varphi, 1)$ |
| 4 | blue to magenta | $(\varphi, 0, 1)$ |
| 5 | magenta to red | $(1, 0, 1 - \varphi)$ |

$$
w_c = a \thinspace (r_c + (1 - p)(1 - r_c))
$$

Code: `engine/src/channels/channels.cpp`, function `channel_colour_weights`.
Source: [S1]

These are the colours of [HSV](../methods/colour-spaces.md#hsv) at the value $a$. Hue 0 gives the
weights $(1, 0, 0)$ at strength 1, hue 210 gives $(0, 0.5, 1)$. A saturation below 1 fills the empty
channels, and at 0 all three weights are $a$.

[Combine Channels](../procedures/channels.md) uses the same weights. With **Source background** at
**None**, a source added to a black image gives exactly what Combine Channels gives with this
colour.

### The background

With **Measured**, $b$ is the [clipped median](../methods/sky-background.md#the-clipped-median) of
the source, with $k = 3$ and the ceiling $c = 1$ of that page. With **None**, $b$ is 0.

Code: `engine/src/processes/add_narrowband.cpp`, function `background_level`.
Source: [S2], through [Sky background](../methods/sky-background.md)

The clipped median leaves out stars and nebula. The sky of the source then adds nothing on average,
while its noise stays.

### The blend

$$
v = w_c \thinspace (s - b)
$$

| Blend | $x'$ |
|---|---|
| Add | $x + v$ |
| Screen | $x + t \thinspace (1 - x)$, with $t = \min(\max(v, 0), 1)$ |
| Lighten | $\max(x, v)$ |

Code: `engine/src/processes/add_narrowband.cpp`, function `compute`.
Source: [S3] for Add, [S4] for Screen; Lighten is the blend mode of that name, and the clipped
median as the background in all three blends is Starbench's own.

Screen is the combination of two exposures on one frame: what is left up to white, $1 - x$, shrinks
by the factor $1 - t$. See also [Blend modes](../methods/blend-modes.md).

### Accuracy

The CPU computes in 64-bit arithmetic and rounds each sample once to a 32-bit float. The result does
not depend on the number of threads, bit for bit. `tests/add_narrowband_test.cpp` checks this, the
three blends against values computed by hand, and that a source added to a black image equals the
result of Combine Channels bit for bit on the CPU.

## Edge cases, NaN and colour

- NaN: a NaN in the source makes the channels NaN that its colour reaches; a channel with the weight
  0 is not touched. A NaN in the image stays.
- Infinite samples in the source, in the channels its colour reaches: at plus infinity Add and
  Lighten give infinity, and Screen gives 1 in an image from 0 to 1. At minus infinity Add gives
  minus infinity, and the other two keep the sample.
- Values outside 0 to 1: Add clips nothing. In Lighten, noise below the background never wins
  against a channel above 0. Screen limits only what the source brings: a sample of the image that
  is above 1 already is pulled towards 1.
- Dark pixels: where $v$ is 0 or below, Screen keeps the sample bit for bit. Add makes the pixel
  darker where $v$ is below 0, as noise has to.
- Background: if the source has no finite sample up to 1, such as an image in data numbers, nothing
  is taken off and a message says so.
- Mono images: an image of one channel is refused; make a colour image with Combine Channels first.
- Further channels: only images with three channels are accepted. The source must have one.
- Another width or height of the source is refused. The process does not resample.
- Selection and mask: a selection mixes the result with the old sample by its weight, and a pixel
  outside it keeps its bits. The background is always measured on the whole source.
- Flux calibration: the process does not count as one that keeps the scale, so the keywords of [Flux
  Calibration](flux_calibration.md) are removed from the result.

## GPU

<!-- BEGIN GENERATED GPU add_narrowband -->

The process runs on the CPU only.

<!-- END GENERATED GPU add_narrowband -->

[GPU exactness](../methods/gpu-exactness.md) describes the general rule. The process reads a second
image, which keeps it out of adjustment layers. It has no path for a GPU device. A pixel takes only
a few additions and multiplications, so the speed of the memory sets the pace.

## From the command line and Python

- `starbench-cli apply add_narrowband input.xisf output.xisf --source ha.xisf --hue 0 --strength 2`;
  the source is given as a path. See [Command line](../cli.md).
- `starbench.add_narrowband_image(image, ha, hue=0, strength=2)` returns a new image and leaves
  `image` as it is; see [Python](../python.md). `blend`, `background` and `saturation` are arguments
  too.
- `starbench.colour_weights(210)` returns the three weights of a hue.

## Sources

- [S1] A. R. Smith, "Color gamut transform pairs", Computer Graphics (SIGGRAPH '78 Proceedings)
  12(3), 1978, pp. 12-19. Used for: the colour of a hue.
- [S2] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", A&AS 117 (1996),
  393-404; P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", JASA 88
  (1993), 1273-1283. Used for: the background of the source.
- [S3] JoLo, PixInsight Forum (Pleiades Astrophoto), thread "Are narrowband and RGB workflows
  mutually exclusive?", post of 30 October 2015,
  https://pixinsight.com/forum/index.php?threads/are-narrowband-and-rgb-workflows-mutually-exclusive.8845/.
  Used for: Add, the line less its median, times a factor, added to red, which is the same as in
  that post.
- [S4] Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro), `narrowbandintegration.py`. Used for: Screen, a
  narrowband image coloured by a hue screened into a colour image, which is the same as in that
  program; no code of it is used.

Lighten is the blend mode of that name; the clipped median as the background and its use in all
three blends are Starbench's own.

## See also

- [Combine Channels](../procedures/channels.md), a new colour image from several images
- [Continuum Subtraction](continuum_subtraction.md), only the light of the line from a narrowband
  image
- [Dual-Band Separation](dual_band_separation.md), H-alpha and O III from one colour image
- [LRGB Combination](lrgb_combination.md), a deeper brightness for a colour image
- [Pixel Math](pixel_math.md), for a blend of your own
- [Sky background](../methods/sky-background.md), how the level of the source is measured
