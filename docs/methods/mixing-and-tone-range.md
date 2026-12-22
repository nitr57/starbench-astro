<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Mixing and tone range

Used by: [Range Selection](../processes/brightness_selection.md), [Curves](../processes/curves.md),
[Blend modes](blend-modes.md), [Layers and masks](../user/layers-and-masks.md),
[Selections and tools](../user/selections-and-tools.md), [Retouching](../procedures/retouching.md),
[Star Selection](../processes/star_selection.md) (the smooth step)

Mixing takes a pixel part of the way from one image to another, by a weight from 0 to 1. The opacity
and the mask of a layer, the selection that limits a process, the brush, the gradient tool and the
range of Curves all mix by the same rule, so that a weight means the same everywhere.

The tone range is one way to get such weights: it gives every pixel a weight by its brightness, or by
another value of the pixel. Range Selection makes a selection of these weights. Curves uses them to
limit its effect. The same numbers give the same weights in both.

## Symbols

| Symbol | Meaning |
|---|---|
| $b$ | sample below, or the sample before a process |
| $a$ | sample above, or the result of the process |
| $r$ | the mixed sample |
| $w$ | weight of a pixel, from 0 to 1 |
| $o$ | opacity of a layer, from 0 to 1; 1 for a selection |
| $e$ | value of the mask or the selection at the pixel, from 0 to 1 |
| $R$, $G$, $B$ | samples of the pixel whose value is measured |
| $v$ | value of the pixel that the limits apply to |
| $u$ | $v$ limited to 0 to 1 |
| $l$, $h$ | lower and upper limit between which the weight is 1 |
| $l_0$, $h_0$ | the limits as they are set in Curves |
| $s$, $s_0$ | softness: width of the transition at each limit, and the softness as it is set in Curves |
| $t$ | place in the transition: 1 at the limit, 0 at its far end |
| $f$ | function of the CIE lightness, see [Colour spaces](colour-spaces.md) |
| $Y$ | relative luminance of the pixel after decoding, see [Colour spaces](colour-spaces.md) |

## Mixing by a weight

$$
r = b + (a - b) \thinspace w
$$

Code: `engine/src/document/mixing.h`, function `mix`.
Starbench's choice: the plain weighted mean; at the ends it is replaced by the samples themselves, so
that nothing is rounded there.

With $w = 0$ the result is $b$ and with $w = 1$ it is $a$, bit for bit on the CPU. In between it lies
between the two samples.

The weight of a pixel is the product of the opacity and the mask:

$$
w = o \thinspace e \qquad \text{or, inverted,} \qquad w = o \thinspace (1 - e)
$$

Code: `engine/src/document/mixing.h`, type `MixWeights`, function `at`.
Starbench's choice: opacity and mask each weaken the layer on their own; the inverted form applies an
inverted selection without computing it anew.

What $b$ and $a$ are depends on the place:

| Where | $b$ | $a$ | $w$ |
|---|---|---|---|
| Layer | what lies below it | the sample the [blend mode](blend-modes.md) gives | opacity times mask |
| Process with a selection | the image before the process | the result of the process | the selection |
| Curves with a range | the image before the curves | the result of the curves | the weight of the tone range |
| Brush and gradient tool | the sample that is painted over | the colour or the clone source | coverage of the tool |

**Weights multiply.** If Curves has a range and the image a selection, the image is mixed twice: first
by the weight $w_1$ of the range, then by the weight $w_2$ of the selection. Inserting the first
result into the second mix gives $b + (a - b) w_1 w_2$. The same holds for the mask of an adjustment
layer.

## The value of a pixel

The limits of a tone range apply to one value per pixel. Range Selection (`source`) and Curves
(`range_source`) offer the same eight. For an image of three or more channels, red, green and blue
are the first three:

| Choice | Value $v$ |
|---|---|
| **Luminance** | $0.2126 \thinspace R + 0.7152 \thinspace G + 0.0722 \thinspace B$ |
| **Lightness** | $(116 f(Y) - 16)/100$ |
| **Red**, **Green**, **Blue** | $R$, $G$ or $B$ |
| **Brightest channel** | $\max(R, G, B)$ |
| **Darkest channel** | $\min(R, G, B)$ |
| **Saturation** | $(\max(R, G, B) - \min(R, G, B)) / \max(R, G, B)$; 0 where the maximum is not above 0 |

Code: `engine/src/process/tone_range.h`, functions `range_value` and `range_lightness`.
Source: [S1] for the weights of the luminance, [S2] for the lightness, [S3] for the saturation; to
offer the single channels and their extremes is Starbench's choice: they let a range follow one
colour.

The lightness is $L^*/100$ of CIE L\*a\*b\*, for which the samples are taken as sRGB-encoded. In an
image of one or two channels the first sample is the value. Only two choices differ there: the
lightness is that of a grey of this sample, and the saturation is 0.

Range Selection can also measure the image as the display stretch shows it (`brightness`). The
samples then first go through the [midtone transfer](midtone-transfer.md) of the display stretch.
Curves always measures the samples as they are before the curves.

Which value to take:

- **Luminance** suits most images and most ranges.
- **Lightness** spreads the dark tones of a stretched image evenly to the eye, which makes limits in
  the shadows easier to set.
- **Brightest channel** counts a strongly coloured pixel as bright as its strongest channel. It takes
  in red nebulae and blue stars that the luminance counts as dark.
- **Darkest channel** is high only where all channels are bright, so it finds white and grey parts.
- **Red**, **Green** and **Blue** follow one channel.
- **Saturation** separates coloured from grey parts, whatever their brightness. In a dark sky it is
  mostly noise.

## The weight of a value

Between the limits the weight is 1. Outside, it falls to 0 along a smooth step over the width $s$:

$$
u = \min(\max(v, 0), 1), \qquad
t = \begin{cases}
\max\left(0, 1 - \dfrac{l - u}{s}\right) & u < l \cr
1 & l \le u \le h \cr
\max\left(0, 1 - \dfrac{u - h}{s}\right) & u > h
\end{cases}
$$

$$
w = t^2(3 - 2t)
$$

Code: `engine/src/process/tone_range.h`, type `ToneBand`, function `smooth_step`.
Source: [S4] for the cubic step; the limits with their transitions are Starbench's choice: the step has
slope 0 at both ends, which leaves no visible edge in the weights.

In Range Selection $l$, $h$ and $s$ are the parameters `lower`, `upper` and `softness`. With $s = 0$
the edge is hard: the weight is 0 right outside the limits. A lower limit of 0 and an upper limit of 1
have no transition on their side, because $u$ does not go beyond them.

**Scale by value** (`screening`), which only Range Selection has, multiplies the weight by $u$. Within
the range the selection then follows the brightness of the image.

$$
w' = w \thinspace u
$$

Code: `engine/src/process/tone_range.h`, type `ToneBand`.
Starbench's choice: bright parts are selected more strongly than dark ones without a second mask.

## Transitions inside the limits

Curves (`range_lower`, `range_upper`, `range_softness`) has the switch **Inward softness**
(`range_inward`), which lays the transitions inside the limits. If the softness is above 0, the
weight is then 0 at the limits themselves and beyond. The formula above stays; only its numbers are
converted first:

$$
s = \min\left(s_0, \frac{h_0 - l_0}{2}\right), \qquad
l = \min\left(\frac{l_0 + h_0}{2}, l_0 + s\right), \qquad
h = \max\left(\frac{l_0 + h_0}{2}, h_0 - s\right)
$$

Code: `engine/src/process/tone_range.cpp`, type `ToneRange`, function `effective`.
Starbench's choice: in a narrow range the two transitions meet in the middle at the full weight,
instead of overlapping.

With the switch off, $l = l_0$, $h = h_0$ and $s = s_0$, as in Range Selection.

## Blur, invert and brush

After the weight of each pixel is known, up to three steps follow, in this order:

1. **Blur** (`blur`, in Curves `range_blur`): a Gaussian blur of the weights with this value as its
   standard deviation in pixels. It softens the edges in the picture, as the softness does in the
   tones. [Convolution and boundaries](convolution-and-boundaries.md) describes the blur. Afterwards
   the weights are limited to 0 to 1.
2. **Invert** (`invert`, in Curves `range_invert`): $w$ becomes $1 - w$.
3. **Brush strokes** painted on the mask change the weights last.

The function `finish_range_mask` in `engine/src/process/tone_range.cpp` does the first two.

## Edge cases

- **NaN in a mix.** If $a$ is NaN the result is NaN, and so it is if $b$ is NaN. Only at the ends of
  the weight does a NaN of the other sample not matter: with $w = 0$ the result is $b$, with
  $w = 1$ it is $a$.
- **Infinities in a mix**, for a weight between 0 and 1: if one sample is infinite, so is the result.
  Two infinities of the same sign stay, two of opposite sign give NaN.
- **A pixel without a value.** A NaN in a sample the value is made of gives the weight 0. With
  **Invert** such a pixel gets the weight 1.
- **Infinite samples.** Curves measures them as they are, and so does Range Selection with **Sample
  values** or where the display stretch changes nothing. The lightness then has no value, nor has the
  saturation of a colour image, and neither has the luminance where one channel is plus infinity and
  another minus infinity; such a pixel is treated as one with a NaN. With one or two channels the
  saturation is 0, as for finite samples. Otherwise plus infinity counts as 1 and minus infinity
  as 0. A display stretch that changes something turns infinite samples into 1 and 0 before the value
  is computed, so the pixel has a value.
- **Values outside 0 to 1** count as 0 or 1. A range from some limit up to 1 therefore takes in bright
  cores above 1.
- **An open range.** From 0 to 1 without **Invert**, and without inward transitions of a width above
  0, a range limits nothing. Curves then skips the mix, also for pixels without a value. If strokes
  are painted, they work on a mask that is 1 everywhere.
- **A lower limit above the upper one** is refused with a message.
- **Masks and selections** hold weights from 0 to 1.

## Accuracy

Weights are computed in double precision and rounded once to a 32-bit float, and so is the mix. The
result does not depend on the number of threads.

Layers, masks and selections are mixed on the CPU. Curves with a range on a GPU device mixes in its
kernel, whose weights are those of the CPU bit for bit (`engine/src/process/tone_range.glsl`). The
curves run on the device and the mix on the CPU if the range goes by lightness, has a blur or brush
strokes, or if the step has several curves. A step with a curve of lightness, chroma, relative chroma,
a\*, b\*, hue or saturation runs on the CPU as a whole. The fast variant of Curves is within 1e-4 of the
CPU. Range Selection runs on the CPU only.

`tests/curves_test.cpp` checks that Curves mixes by the weights of Range Selection and that a range
multiplies with the selection and with the mask of a layer. `tests/brightness_selection_test.cpp`
checks the transitions, NaN and **Invert**.

## Sources

- [S1] Recommendation ITU-R BT.709-6 (2015), item 3.2. Used for: the weights of the luminance.
- [S2] CIE 15:2004, "Colorimetry", 3rd ed., 8.2.1. Used for: the lightness.
- [S3] A. R. Smith, "Color gamut transform pairs", Computer Graphics (SIGGRAPH '78 Proceedings) 12(3),
  1978, pp. 12-19. Used for: the saturation.
- [S4] D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2. Used for: the
  cubic step.

The idea of limiting a curve to a range of tones was read in these open programs and documents; no
code was taken from any of them:

- Siril (GPL-3.0-or-later), <https://gitlab.com/free-astro/siril>, `src/filters/curve_transform.c`:
  the range of its curves; and its documentation on masks,
  <https://siril.readthedocs.io/en/latest/processing/masks.html>.
- darktable (GPL-3.0-or-later), user manual, "parametric masks",
  <https://docs.darktable.org/usermanual/stable/en/darkroom/masking-and-blending/masks/parametric/>.
- Seti Astro Suite Pro by F. Marek (GPL-3.0), <https://github.com/setiastro/setiastrosuitepro>,
  `mask_creation.py`: a mask made from a range.
