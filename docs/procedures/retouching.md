<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Retouching

The painting tools change an image by hand: brush and eraser, clone stamp, two healing brushes,
gradient and fill. Use them to cover a satellite trail, a hot pixel or a small star, and to paint
masks.

## When to use it

- A defect is left that no process removes: the Spot Healing Brush for a small one, the Healing Brush
  or the Clone Stamp where you want to choose the source yourself.
- A mask needs a correction by hand, or a soft transition: Brush, Eraser or Gradient on the mask.
- Part of a layer should no longer show: the Eraser.

For other tasks:

- [Cosmetic Correction](cosmetic_correction.md) finds hot and cold pixels in the frames before they
  are stacked.
- Satellite trails in single frames are best left out by the
  [rejection](../methods/pixel-rejection.md) when stacking.

A retouched place no longer shows what the sky holds there, so do not measure it.

## In the program

The tools are in the Painting Tools bar and in the Layer menu. The page [Selections and
tools](../user/selections-and-tools.md#paint-repair-and-fill) says how to use them in the window,
with their keys and options. They act on the active layer. Brush, Eraser, Gradient and Fill act on
its mask instead while the mask is chosen in the layers panel. The hint in the status line says
which it is, or why the tool cannot act. Each stroke is one step of the history. A selection that is
on limits all of them.

| Tool | Effect |
|---|---|
| Brush | paints a value; into a mask a grey |
| Eraser | hides the active layer where you paint, through its mask; paints black into a chosen mask |
| Clone Stamp | copies pixels from another place |
| Healing Brush | copies them and matches brightness and colour to the surroundings |
| Spot Healing Brush | does the same and finds the source itself |
| Gradient | paints a linear or radial transition |
| Fill with the Brush's Paint | fills the layer or mask at the opacity of the brush |

### The brush

All tools that paint strokes share one brush:

| Option | Meaning |
|---|---|
| Size | diameter in pixels of the image, 1 to 5000 |
| Hardness | the part of the radius that paints fully. At 100 % the edge is sharp, below it the paint fades out towards the edge. |
| Opacity | the most a stroke covers, however often it crosses itself |
| Flow | how much one pass covers. Where the stroke passes again, the paint builds up towards the opacity. |

The value to paint can also be picked from the image, or from the mask while you paint on it.

### Eraser

An image has no transparency. The Eraser therefore paints black into the mask of the layer, so that
the layers below show, and adds a mask if there is none. The bottom layer has nothing below it and
cannot be erased, and neither can a layer whose mask is switched off.

### Clone Stamp and Healing Brush

For the Healing Brush choose as source a clean patch with similar texture, and paint a little wider
than the defect. A marker shows where the pixels come from while you paint. With **Aligned** the
source keeps its distance from the brush from stroke to stroke; without it, every stroke starts
again at the source. With **Source** set to "Image" you can retouch on a layer of its own: the
pixels then come from the layers up to and including the active one, as they show together.

### Spot Healing Brush

Make the brush slightly wider than the defect. When you release the button, the brush looks for a
matching place nearby; a tint marks the stroke until the repair is there. The source of the Healing
Brush stays as it was. Detail the defect hides entirely cannot be recovered.

### Gradient and Fill

A linear gradient runs from the start to the end of the drag, a radial one from the centre to the
circle where it ends. On a mask its two values start as white and black. Smooth eases in and out at
both ends, so that no edge shows there.

## Method

### Strokes

The weight of each pixel is computed from its exact distance to the path of the brush, not by
stamping dabs. There is no spacing to choose, and the result does not depend on how many points the
mouse reported on a straight line. The weights times the selection then mix the paint into the image
by the common [mixing rule](../methods/mixing-and-tone-range.md#mixing-by-a-weight).

### Clone Stamp

The paint of a pixel is the pixel a whole number of columns and rows away. Nothing is interpolated,
so the noise of the source stays as it is. The source is read as it was before the stroke, so a
stroke never takes what it has just painted.

### Healing Brush

The source is copied in the same way. A correction is added for each channel: the difference in
brightness between the surroundings of the painted place and those of the source, see
[Correction of the healing brush](#correction-of-the-healing-brush).

### Spot Healing Brush

1. **Narrowing.** A brush of 40 pixels or more can cover far more nebula than the defect. If its
   centre stands out strongly and a clear margin lies around it, only the inner part is repaired,
   with a soft edge. See [When the repair is narrowed](#when-the-repair-is-narrowed).
2. **Source.** Up to 64 places around the stroke are compared: 16 directions at 1.1, 1.5, 2 and 3
   diameters. The one whose surroundings fit those of the repair best is taken for the whole stroke
   and all channels, see [Choice of the source](#choice-of-the-source).
3. **Texture.** The pixels of the source are taken as they are if its surroundings fit well. If not,
   only their fine detail is taken, limited to 5 times what is usual at the rim. For a brush (after
   the narrowing) of 40 pixels or more all channels do the same, because a star copied in one channel
   only would leave a coloured spot.
4. **Brightness.** The differences left at the rim are continued smoothly into the interior. Isolated
   stars on the rim are limited first.
5. **Filaments.** For a wide, compact repair, 96 directions are tried. If the rim shows the same light
   or dark bands on opposite sides, they are continued across the repair.

Steps 1 and 2 look at the whole stroke, also at what lies outside the selection. The selection only
limits what is painted.

Without a usable place, the brush fills the area from the rim alone (steps 4 and 5). Without any
finite pixel at the rim it does nothing.

## Mathematics

| Symbol | Meaning |
|---|---|
| $d$, $h$ | diameter and hardness of the brush |
| $o$, $\varphi$ | opacity and flow |
| $r$ | distance of the centre of a pixel from the path |
| $r_1$, $r_2$ | where the footprint leaves 1 and where it reaches 0 |
| $S(u)$ | smoothstep |
| $f$ | footprint of the brush |
| $\ell$ | length of the path |
| $q(l)$ | point of the path at the length $l$ |
| $E$, $E_0$ | paint a pixel receives along the path, and that of one straight pass through it |
| $B$ | build-up of the paint |
| $w$ | weight of the stroke at a pixel |
| $p$ | a pixel |
| $I(p)$ | sample of the source image, one channel |
| $\Delta$ | offset from the painted pixel to its source |
| $\rho$, $k$ | radius of the ring of the healing brush, and a point of the ring |
| $C$ | correction of the healing brush |
| $\delta$ | difference between a rim pixel and its source |
| $\mu_\delta$ | median of $\delta$ over the rim |
| $X$ | how far the source leaves the range of the rim |
| $Q$ | score of a place, lower is better |
| $A$, $Z$ | start and end of a gradient |
| $\tau$ | place along the gradient, 0 to 1 |
| $G$, $V_A$, $V_Z$ | value of the gradient at a pixel, at its start and at its end |

### Footprint

$$
f(r) = \begin{cases}
1 & r \le r_1 \cr
S\left(\dfrac{r_2 - r}{r_2 - r_1}\right) & r_1 < r < r_2 \cr
0 & r \ge r_2
\end{cases}, \qquad S(u) = u^2 (3 - 2u)
$$

Code: `engine/src/document/brush.cpp`, type `Footprint`.
Source: [S1] for the smoothstep.

The limits are $r_1 = h \thinspace d/2$ and $r_2 = d/2$. If they are less than 1 pixel apart, they are
moved to half a pixel on both sides of their middle. A hard brush so gets an edge one pixel wide, and a
pixel at the edge about the fraction of its area inside the circle.

Code: `engine/src/document/brush.cpp`, function `footprint_of`.
Source: [S2] for filtering an edge by the distance of the pixel's centre.

### Flow and weight

$$
E = \max\left(1, \frac{E_0}{\ell}\right) \int_0^{\ell} \max\left(0, 1 - \frac{\lvert p - q(l) \rvert^2}{r_2^2}\right) dl, \qquad
E_0 = \frac{4}{3} \thinspace r_2
$$

$$
B = 1 - (1 - \varphi)^{E/E_0}, \qquad w = o \thinspace f(r) \thinspace B
$$

Code: `engine/src/document/brush.cpp`, type `StrokePlan`, function `compute`.
Source: [S3] for the accumulation of stamps, [S4] for the kernel, [S5] for a stroke as a footprint
along a path.
Starbench's derivation: $B$ is the limit of stamps placed ever closer together. The kernel was chosen
because its integral along a segment has a closed form.

$E_0$ is the integral along a whole line through the pixel, so one straight pass covers $\varphi$. The
first factor makes a stroke shorter than that count as one pass; for a click $E$ is $E_0$ times the
kernel. With full flow $B = 1$. As $f$ and $B$ are at most 1, no pixel gets more than the opacity.

### Correction of the healing brush

$$
C = \mathrm{median}_k \left( I(p + k) - I(p + \Delta + k) \right)
$$

Code: `engine/src/document/brush.cpp`, type `HealingGrid`, function `background`.
Starbench's choice: a ring avoids the defect itself, and the median rejects isolated stars.

The $k$ are up to 32 points of a ring of radius $\rho = 0.65 \thinspace d$, at least 1 pixel and at
most half the longer side of the area that the image and the shifted source share. A point counts if
both samples have a value; if none does, $C$ is 0.

$C$ is computed on a grid with a spacing of $\rho/3$, rounded down to whole pixels and at least 1,
and interpolated linearly in between. Only the correction is interpolated, so noise and fine detail
of the source stay intact. The painted value is $I(p + \Delta) + C$.

### When the repair is narrowed

The stroke is divided into bands by the distance from its path, 1 pixel wide up to 16 pixels and
wider beyond in large brushes. The outer half of the bands gives the level of the background, the
median, and its MAD, for each channel.

- A band is strong if more than half of its pixels are more than 10 MAD away from the level. In the
  innermost band of a click, which holds up to four pixels, one is enough.
- A band is quiet if at most 10 % of its pixels are more than 4 MAD away.

One channel is enough to make a band strong, but a quiet band must be quiet in all of them. Of a
band of $n$ pixels every $(1 + \lfloor n/512 \rfloor)$-th is looked at. A pixel without a value
counts as far away, and not for the background.

The repair is narrowed if the innermost band is strong and, after the last strong band, four quiet
ones follow within the inner half. It then ends at the fourth, with a soft edge, in all channels
alike. Nothing is narrowed if a channel has fewer than 32 finite samples for the background.

Code: `engine/src/document/brush.cpp`, type `SpotSource`, function `narrow`.
Starbench's choice: the code gives no reason for the numbers.

### Choice of the source

For each place $\Delta$ and each channel, $\delta = I(p) - I(p + \Delta)$ is taken over the pixels
of the rim that have a partner. A pixel that touches the repair on several sides counts once for
each. The score is the sum over the channels:

$$
Q(\Delta) = \sum_{\text{channels}} \left( \mathrm{mean} \lvert \delta - \mu_\delta \rvert + 0.01 \thinspace \lvert \mu_\delta \rvert + X \right)
$$

Code: `engine/src/document/brush.cpp`, type `SpotSource`, function `best_match`.
Starbench's choice: the median takes out a plain difference in brightness or colour. $X$ is the
furthest that a source pixel plus $\mu_\delta$ lies outside the range of these rim pixels; it
penalises bright stars and dark holes. The code gives no reason for the factor 0.01.

A place counts only if all its pixels are finite, inside the image and outside the repair, and if at
least half of the rim has a partner.

### Filling from the rim

The differences at the rim, limited to 5 times their median deviation around the median, stay fixed.
Every point inside is moved towards the mean of its four neighbours, from coarse grids to fine ones.
A pattern found in opposite parts of the rim is subtracted before and added back after.

Code: `engine/src/document/brush.cpp`, type `CorrectionField`, function `extend`, and type `Filament`,
function `find`.
Starbench's choice: the fixed rim keeps even a wide repair tied to its surroundings. The pattern goes
around the filling so that a filament is not blurred, and only what both ends of the rim support is
used, so that a bright star on one side does not become a streak.

### Gradient

$$
\tau = \begin{cases}
\dfrac{(p - A) \cdot (Z - A)}{\lvert Z - A \rvert^2} & \text{linear} \cr
\dfrac{\lvert p - A \rvert}{\lvert Z - A \rvert} & \text{radial}
\end{cases}, \qquad
G = V_A + (V_Z - V_A) \thinspace \tau
$$

Code: `engine/src/document/gradient.cpp`, functions `gradient_ramp` and `paint_gradient`.
Source: [S6]; [S1] for the smooth ramp.

$\tau$ is limited to 0 to 1, so the gradient keeps its end values beyond the ends. With Smooth,
$S(\tau)$ takes the place of $\tau$.

### Accuracy

- `tests/document_paint_test.cpp` compares the weights of a brush with values computed by hand,
  within $10^{-6}$.
- `tests/document_clone_test.cpp` checks that a hard stroke of the clone stamp at full opacity
  copies the source bit for bit.
- The same file checks the Spot Healing Brush: a defect in a regular texture is restored exactly; a
  broad repair on a smooth background shows no seam; two filaments across a defect 210 pixels wide
  are continued with a mean error below 0.017, where they differ from the background by 0.1 and
  0.08.
- The same file checks what the Spot Healing Brush narrows a wide brush to: the thresholds of 10 and
  4 MAD, the four quiet bands, the soft edge, the diameter of 40 pixels and the 32 finite samples.
- It compares the Healing Brush with the correction from the ring written out a second time in the
  test, for brushes of 1 to 90 pixels, within $3\cdot 10^{-7}$.

## Edge cases, NaN and colour

- The Brush paints one value per channel; the window offers the range of the image's samples. A mask
  takes a grey from 0 to 1.
- Brush, Gradient and Fill need a pixel layer or a mask. An adjustment layer or a group has no
  pixels; paint on its mask. The Eraser works on these too, through their mask. The Clone Stamp and
  the healing brushes need a pixel layer and do not work on masks.
- The program and the tools of the MCP server refuse a hidden layer and a layer in a hidden group.
  Python paints on them.
- Where the source of a clone or healing stroke lies outside the image, nothing is painted.
- NaN: the Clone Stamp copies samples without a value like all others. The healing brushes leave a
  pixel as it is where they would give no finite value, and the Spot Healing Brush does not take NaN
  as source or as rim. With every tool, a pixel without a value is replaced only where the tool
  covers it fully; under a soft edge or at a lower opacity it stays without.
- A stroke that reaches no pixel, for example outside the selection, makes no step.
- All of it runs on the CPU. The result does not depend on the number of threads.
- Strokes, gradients and fills are not part of the steps a history replays on another image.

## From the command line and Python

The command line has no painting tools. In Python they are methods of `starbench.Document`, with
points in pixels of the image:

```python
import starbench

document = starbench.Document(starbench.load_image("input.xisf"))
document.clone_stroke([(410, 220), (620, 250)], offset=(0, 30), diameter=12)
document.paint_gradient((0, 0), (0, 800), 0.1, 0.0, smooth=True, opacity=0.2)
```

The others are `paint_stroke`, `erase_stroke` and `fill`. The MCP server has the tools `paint_stroke`
(also for the eraser), `clone_stroke`, `paint_gradient` and `fill`. The two healing brushes exist only
in the program's window.

The brush of Python and MCP starts with 20 pixels and hardness 0.8, that of the program with 30
pixels and 50 %.

## Sources

- [S1] D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2. Used for: the
  smoothstep.
- [S2] S. Gupta and R. F. Sproull, "Filtering edges for gray-scale displays", Computer Graphics 15(3)
  (Proceedings of SIGGRAPH 81), 1-7. Used for: the edge of a hard brush.
- [S3] T. Porter and T. Duff, "Compositing digital images", Computer Graphics 18(3) (Proceedings of
  SIGGRAPH 84), 253-259. Used for: how stamps of paint accumulate.
- [S4] V. A. Epanechnikov, "Non-parametric estimation of a multivariate probability density", Theory
  of Probability and its Applications 14 (1969), 153-158. Used for: the kernel of the build-up.
- [S5] S. Strassmann, "Hairy brushes", Computer Graphics 20(4) (Proceedings of SIGGRAPH 86), 225-232.
  Used for: a stroke as a footprint along a path.
- [S6] ISO 32000-1:2008 (PDF), section 8.7.4.5, shading types 2 and 3. Used for: linear and radial
  gradients.

## See also

- [Selections and tools](../user/selections-and-tools.md) and
  [Layers and masks](../user/layers-and-masks.md)
- [Mixing and tone range](../methods/mixing-and-tone-range.md)
- [Cosmetic Correction](cosmetic_correction.md)
