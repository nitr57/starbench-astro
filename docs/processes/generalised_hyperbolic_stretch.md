<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Generalised Hyperbolic Stretch

`generalised_hyperbolic_stretch` · Menu: Stretch · Linear data: either · GPU: CPU only

Generalised Hyperbolic Stretch brightens an image with a curve that gives the most contrast to a
brightness you choose. Below and above that brightness the gain falls off, and you can protect the
darkest parts and the stars from it.

## When to use it

- You want to spread out the faint signal just above the sky of a linear image, and decide yourself
  where the contrast goes.
- An image is already stretched and one range of brightness, such as the arms of a galaxy, needs
  more contrast. Set the symmetry point to that brightness and stretch gently. Several gentle
  stretches one after the other give more control than one strong one.
- Stars would grow and turn white under a strong stretch. Lower the highlight protection to just
  above the brightness that matters to you.
- You want to undo such a stretch: apply it again with the same settings and **Inverse** on.
- To have the background found for you, use [Auto Stretch](auto_stretch.md). For the plain curve
  with three handles, use [Histogram Stretch](midtone_stretch.md).

With the default settings the process leaves the image as it is, because the stretch factor is 0.

## In the program

The window shows the histogram of the image with the curve over it, and the histogram of the result
below. A good way through a linear image:

1. Press **Peak**. It sets the symmetry point to the peak of the histogram, which is usually the
   sky. Move the point a little to the right of it.
2. Raise **Stretch factor** until the image is bright enough. A linear image needs about 5 to 12 in
   one step.
3. If the stars come out too large, move the highlight protection to the left. If the sky turns too
   dark, move the shadow protection to the right.

Three triangles under the plot stand for the shadow protection, the symmetry point and the highlight
protection. They cannot pass each other. A click into the plot sets the symmetry point. The wheel
zooms, and dragging the plot moves the part shown. With the curve **Linear** there is one triangle,
the black point, a click sets that, and a line below says how much is clipped to black.

- **RGB**, **R**, **G** and **B** choose what you edit: the stretch of all channels, or a stretch of
  the red, green or blue channel's own. The triangles, the rows and the histogram are those of your
  choice. The other changed stretches are drawn pale, and their buttons are underlined.
- **Reset** sets the chosen stretch back. Its menu also has **Reset All Stretches**.
- **Whole range** switches between the whole histogram and the part zoomed into, **Log** counts on a
  logarithmic scale, and **Pointer** marks the samples of the pixel under the pointer in the image
  window.
- **Fine adjustment**, at the end of the section **Points**, moves one of the points in very small
  steps, which a linear image needs; the points have seven decimals. The section is folded when the
  window opens.

Rows that the chosen curve does not use are switched off and keep their values. One Apply applies
all stretches as one step. On an image of fewer than three channels the buttons R, G and B are
switched off. Stretches set there before are kept but not applied, and the window says so.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. Applying the stretch to the
pixels switches the display stretch of the window off, so that the image is not brightened twice.
Undo switches it on again.

## Parameters

<!-- BEGIN GENERATED PARAMETERS generalised_hyperbolic_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Curve | `curve` | Stretch | one of `generalised_hyperbolic`, `midtone_transfer`, `arcsinh`, `power_law`, `linear` | `generalised_hyperbolic` | | The kind of curve. The local intensity belongs to the generalised hyperbolic curve; Linear uses only the black point.<br>`generalised_hyperbolic` (Generalised hyperbolic): The curve of D. Payne and M. Cranfield, shaped by the local intensity.<br>`midtone_transfer` (Midtone transfer): The curve of the Histogram Stretch, mirrored at the symmetry point.<br>`arcsinh` (Arcsinh): Rises like a logarithm away from the symmetry point and keeps contrast in bright parts.<br>`power_law` (Power law): 1 - (1 - t)^(1 + D): close to the exponential curve, ending exactly at black and white.<br>`linear` (Linear): A black point alone: what lies at or below it becomes black, the rest is spread evenly up to white. |
| Curve (red channel) | `curve_red` | Stretch | one of `generalised_hyperbolic`, `midtone_transfer`, `arcsinh`, `power_law`, `linear` | `generalised_hyperbolic` | | The curve of the red channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none.<br>`generalised_hyperbolic` (Generalised hyperbolic): The curve of D. Payne and M. Cranfield, shaped by the local intensity.<br>`midtone_transfer` (Midtone transfer): The curve of the Histogram Stretch, mirrored at the symmetry point.<br>`arcsinh` (Arcsinh): Rises like a logarithm away from the symmetry point and keeps contrast in bright parts.<br>`power_law` (Power law): 1 - (1 - t)^(1 + D): close to the exponential curve, ending exactly at black and white.<br>`linear` (Linear): A black point alone: what lies at or below it becomes black, the rest is spread evenly up to white. |
| Curve (green channel) | `curve_green` | Stretch | one of `generalised_hyperbolic`, `midtone_transfer`, `arcsinh`, `power_law`, `linear` | `generalised_hyperbolic` | | The curve of the green channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none.<br>`generalised_hyperbolic` (Generalised hyperbolic): The curve of D. Payne and M. Cranfield, shaped by the local intensity.<br>`midtone_transfer` (Midtone transfer): The curve of the Histogram Stretch, mirrored at the symmetry point.<br>`arcsinh` (Arcsinh): Rises like a logarithm away from the symmetry point and keeps contrast in bright parts.<br>`power_law` (Power law): 1 - (1 - t)^(1 + D): close to the exponential curve, ending exactly at black and white.<br>`linear` (Linear): A black point alone: what lies at or below it becomes black, the rest is spread evenly up to white. |
| Curve (blue channel) | `curve_blue` | Stretch | one of `generalised_hyperbolic`, `midtone_transfer`, `arcsinh`, `power_law`, `linear` | `generalised_hyperbolic` | | The curve of the blue channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none.<br>`generalised_hyperbolic` (Generalised hyperbolic): The curve of D. Payne and M. Cranfield, shaped by the local intensity.<br>`midtone_transfer` (Midtone transfer): The curve of the Histogram Stretch, mirrored at the symmetry point.<br>`arcsinh` (Arcsinh): Rises like a logarithm away from the symmetry point and keeps contrast in bright parts.<br>`power_law` (Power law): 1 - (1 - t)^(1 + D): close to the exponential curve, ending exactly at black and white.<br>`linear` (Linear): A black point alone: what lies at or below it becomes black, the rest is spread evenly up to white. |
| Stretch factor | `stretch_factor` | Stretch | real number from 0 to 20 | `0` | `curve` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | How strongly the image is stretched, as ln(D + 1); 0 leaves it unchanged. A linear image needs about 5 to 12 in one step. Not used by the linear curve. |
| Stretch factor (red channel) | `stretch_factor_red` | Stretch | real number from 0 to 20 | `0` | `curve_red` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The stretch factor of the red channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Stretch factor (green channel) | `stretch_factor_green` | Stretch | real number from 0 to 20 | `0` | `curve_green` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The stretch factor of the green channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Stretch factor (blue channel) | `stretch_factor_blue` | Stretch | real number from 0 to 20 | `0` | `curve_blue` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The stretch factor of the blue channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Local intensity | `local_intensity` | Stretch | real number from -5 to 15 | `0` | `curve` is `generalised_hyperbolic` | How narrowly the contrast gathers at the symmetry point: high values narrowly, 0 gently, negative values broadly, -1 as a logarithm. Generalised hyperbolic curve only. |
| Local intensity (red channel) | `local_intensity_red` | Stretch | real number from -5 to 15 | `0` | `curve_red` is `generalised_hyperbolic` | The local intensity of the red channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Local intensity (green channel) | `local_intensity_green` | Stretch | real number from -5 to 15 | `0` | `curve_green` is `generalised_hyperbolic` | The local intensity of the green channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Local intensity (blue channel) | `local_intensity_blue` | Stretch | real number from -5 to 15 | `0` | `curve_blue` is `generalised_hyperbolic` | The local intensity of the blue channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Symmetry point | `symmetry_point` | Points | real number from 0 to 1 | `0` | `curve` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | Brightness that gains the most contrast; for a linear image just above the peak of the sky background. Not used by the linear curve. |
| Symmetry point (red channel) | `symmetry_point_red` | Points | real number from 0 to 1 | `0` | `curve_red` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The symmetry point of the red channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Symmetry point (green channel) | `symmetry_point_green` | Points | real number from 0 to 1 | `0` | `curve_green` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The symmetry point of the green channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Symmetry point (blue channel) | `symmetry_point_blue` | Points | real number from 0 to 1 | `0` | `curve_blue` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The symmetry point of the blue channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Shadow protection | `shadow_protection` | Points | real number from 0 to 1 | `0` | `curve` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | Below it the curve is a straight line, so that the darkest parts are not pressed into black. At most the symmetry point. Not used by the linear curve. |
| Shadow protection (red channel) | `shadow_protection_red` | Points | real number from 0 to 1 | `0` | `curve_red` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The shadow protection of the red channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Shadow protection (green channel) | `shadow_protection_green` | Points | real number from 0 to 1 | `0` | `curve_green` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The shadow protection of the green channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Shadow protection (blue channel) | `shadow_protection_blue` | Points | real number from 0 to 1 | `0` | `curve_blue` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The shadow protection of the blue channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Highlight protection | `highlight_protection` | Points | real number from 0 to 1 | `1` | `curve` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | Above it the curve is a straight line, so that stars keep their size. At least the symmetry point; 1 protects nothing. Not used by the linear curve. |
| Highlight protection (red channel) | `highlight_protection_red` | Points | real number from 0 to 1 | `1` | `curve_red` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The highlight protection of the red channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Highlight protection (green channel) | `highlight_protection_green` | Points | real number from 0 to 1 | `1` | `curve_green` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The highlight protection of the green channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Highlight protection (blue channel) | `highlight_protection_blue` | Points | real number from 0 to 1 | `1` | `curve_blue` is `generalised_hyperbolic`, `midtone_transfer`, `arcsinh` or `power_law` | The highlight protection of the blue channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Black point | `black_point` | Points | real number from 0 to 0.9999999 | `0` | `curve` is `linear` | Linear curve only: what lies at or below it becomes black, the rest is spread evenly up to white. Set it just below the foot of the peak of the sky background. |
| Black point (red channel) | `black_point_red` | Points | real number from 0 to 0.9999999 | `0` | `curve_red` is `linear` | The black point of the red channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Black point (green channel) | `black_point_green` | Points | real number from 0 to 0.9999999 | `0` | `curve_green` is `linear` | The black point of the green channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Black point (blue channel) | `black_point_blue` | Points | real number from 0 to 0.9999999 | `0` | `curve_blue` is `linear` | The black point of the blue channel's own stretch, which acts on that channel before the stretch of all channels (after it with Inverse). Unless its curve is Linear, a stretch factor of 0, the default, leaves the channel without a stretch of its own; an image of fewer than three channels has none. |
| Keep colour | `keep_colour` | Colour and inverse | `true` or `false` | `false` | | On: all channels of a pixel are multiplied by one factor, from their mean, so that colours stay. Off: each channel is stretched on its own, which pales bright colours. For the stretch of all channels; the single channels' own stretches act on their channel either way. |
| Inverse | `inverse` | Colour and inverse | `true` or `false` | `false` | | Applies the inverse of the whole step, which undoes a stretch with the same settings: the inverse of the stretch of all channels first, then those of the single channels. Samples clipped to black, or darkened at white with Keep colour, do not come back exactly. |

<!-- END GENERATED PARAMETERS generalised_hyperbolic_stretch -->

Shadow protection must not lie above the symmetry point, nor highlight protection below it. This
holds for the stretch of all channels and for the own stretch of each colour channel, also when the
image has no colour channels. Otherwise the process refuses to run and names the two values. With
the linear curve the three points are not checked.

The curves differ in how steep they are at the symmetry point, so the same stretch factor does not
give the same brightness with each. The [table below](#the-base-curves) gives the slopes.

## Method

1. If a colour channel has a stretch of its own, that stretch acts first, on this channel alone. The
   result is rounded to a 32-bit float.

   Code: `engine/src/processes/generalised_hyperbolic_stretch.cpp`, functions `own_mappings` and
   `stretch_own`.

2. The stretch of all channels acts on every channel, each on its own.

   Code: `engine/src/processes/generalised_hyperbolic_stretch.cpp`, function `stretch_channels`.

3. With **Keep colour** (`keep_colour`), step 2 is replaced: the curve acts on the mean of the
   channels, and all channels of the pixel are multiplied by the same factor. Step 1 stays as it is.

   Code: `engine/src/processes/generalised_hyperbolic_stretch.cpp`, function
   `stretch_keeping_colour`.

With **Inverse** (`inverse`) the order is reversed. The inverse of the stretch of all channels comes
first, then those of the single channels.

A stretch that changes nothing is left out. That is the case for every curve but the linear one when
its stretch factor is 0. The linear curve is never left out: even with a black point of 0 it sets
negative values to 0 (with Keep colour only in pixels whose mean is 0, negative or infinite). With
**Inverse** a black point of 0 gives every value back as it is, but Keep colour still divides a pixel by
its brightest channel where that is above 1.

## Mathematics

| Symbol | Meaning |
|---|---|
| $x$, $f(x)$ | a sample before and after the stretch |
| $D$ | strength of the curve; the parameter Stretch factor (`stretch_factor`) is $\ln(D + 1)$ |
| $b$ | Local intensity (`local_intensity`) |
| $p$ | Symmetry point (`symmetry_point`) |
| $l$, $h$ | Shadow protection (`shadow_protection`) and Highlight protection (`highlight_protection`), with $l \le p \le h$ |
| $t$ | distance of a sample from the symmetry point |
| $G(t)$, $g(t)$ | base curve and its slope |
| $T(x)$ | the curve before it is scaled to 0 and 1 |
| $B$ | Black point (`black_point`) of the linear curve |
| $y$ | a stretched sample that the inverse takes back |

The strength follows from the parameter as $D = e^{\text{stretch factor}} - 1$. A factor of 5 gives
$D \approx 147$, a factor of 10 gives $D \approx 22025$. Below $D = 10^{-12}$ the curve counts as
unchanged.

### The base curves

Every curve starts as a function $G$ of the distance $t$ from the symmetry point. It is 0 at
$t = 0$, rises most steeply there, and flattens with distance. The **generalised hyperbolic** curve
has the local intensity $b$ as its shape:

$$
G(t) = \begin{cases}
1 - (1 + bDt)^{-1/b} & b > 0 \cr
1 - e^{-Dt} & b = 0 \cr
\dfrac{(1 - bDt)^{(b + 1)/b} - 1}{-(b + 1)} & b < 0,\thinspace b \ne -1 \cr
\ln(1 + Dt) & b = -1
\end{cases}
$$

Code: `engine/src/processes/hyperbolic_curve.h`, type `HyperbolicCurve`, function `base`.
Source: [S1], section 5.2.2; a constant factor in the branch $b < 0$ is left out, because the
scaling below cancels it.

$$
g(t) = \begin{cases}
D(1 + bDt)^{-(1 + b)/b} & b > 0 \cr
D e^{-Dt} & b = 0 \cr
D(1 - bDt)^{1/b} & b < 0
\end{cases}
$$

Code: `engine/src/processes/hyperbolic_curve.h`, type `HyperbolicCurve`, function `slope`.
Source: [S1], section 5.2.2, with the same factor left out.

High values of $b$ gather the contrast in a narrow range around the symmetry point. Negative values
spread it broadly. The cases join without a jump at $b = 0$ and $b = -1$, so moving the slider
through these values changes the image smoothly.

The other curves have no local intensity:

| Curve | $G(t)$ | $g(t)$ | Slope at $t = 0$ |
|---|---|---|---|
| Generalised hyperbolic | above | above | $D$ |
| Midtone transfer | $\dfrac{(2D + 1)t}{1 + 2Dt}$ | $\dfrac{2D + 1}{(1 + 2Dt)^2}$ | $2D + 1$ |
| Arcsinh | $\operatorname{arsinh}(Dt)$ | $\dfrac{D}{\sqrt{1 + (Dt)^2}}$ | $D$ |
| Power law | $1 - (1 - t)^{1 + D}$ | $(1 + D)(1 - t)^D$ | $1 + D$ |

Code: `engine/src/processes/hyperbolic_curve.h`, type `HyperbolicCurve`, functions `base` and
`slope`.
Source: [S1], section 5.2.2.

With $p = 0$, $l = 0$ and $h = 1$ the midtone transfer is the curve of Histogram Stretch. It takes
the brightness $1/(2(D + 1))$ to middle grey; see
[Midtone transfer](../methods/midtone-transfer.md#by-the-factor-of-the-hyperbolic-curves).

### The whole curve

The base curve is used forwards above the symmetry point and mirrored below it. Beyond the two
protections it goes on as a straight line with the slope it has there:

$$
T(x) = \begin{cases}
-G(p - l) + g(p - l)(x - l) & x < l \cr
-G(p - x) & l \le x < p \cr
G(x - p) & p \le x \le h \cr
G(h - p) + g(h - p)(x - h) & x > h
\end{cases}
$$

Code: `engine/src/processes/hyperbolic_curve.h`, type `HyperbolicCurve`, function `raw`.
Source: [S1], section 5.2.3.

$T$ is then shifted and scaled so that black stays 0 and white stays 1:

$$
f(x) = \frac{T(x) - T(0)}{T(1) - T(0)}
$$

Code: `engine/src/processes/hyperbolic_curve.h`, type `HyperbolicCurve`, function `operator()`.
Source: [S1], section 5.2.3.

A straight line stretches all brightness differences on it alike. That is what the protections do:
above $h$ the profile of a star is kept in shape instead of being pushed into white, and below $l$
the darkest parts are not pressed together.

### The linear curve

$$
f(x) = \max\left(0, \frac{x - B}{1 - B}\right)
$$

Code: `engine/src/processes/hyperbolic_mapping.h`, type `BlackPointLine`, function `operator()`.
Source: [S1], section 5.1, with the white point at 1.

### The inverse

The inverse first undoes the scaling, $T = T(0) + y \thinspace (T(1) - T(0))$. Comparing this value
with $T(l)$, $T(p) = 0$ and $T(h)$ tells which piece of the curve it belongs to. On a straight piece
the line is solved for $x$. On the curved pieces $t$ follows from $G$, and $x = p + t$ above or
$x = p - t$ below the symmetry point:

| Curve | $t$ for a given $G$ |
|---|---|
| Generalised hyperbolic, $b > 0$ | $\dfrac{(1 - G)^{-b} - 1}{bD}$ |
| Generalised hyperbolic, $b = 0$ | $-\dfrac{\ln(1 - G)}{D}$ |
| Generalised hyperbolic, $b < 0$, $b \ne -1$ | $\dfrac{1 - \left(1 - (b + 1)G\right)^{b/(b + 1)}}{bD}$ |
| Generalised hyperbolic, $b = -1$ | $\dfrac{e^G - 1}{D}$ |
| Midtone transfer | $\dfrac{G}{(2D + 1) - 2DG}$ |
| Arcsinh | $\dfrac{\sinh G}{D}$ |
| Power law | $1 - (1 - G)^{1/(1 + D)}$ |

Code: `engine/src/processes/hyperbolic_curve.h`, type `HyperbolicCurve`, functions `inverse` and
`inverse_base`.
Source: [S1], section 5.2.4.

The inverse of the linear curve is

$$
x = B + y(1 - B)
$$

Code: `engine/src/processes/hyperbolic_mapping.h`, type `BlackPointLine`, function `inverse`.
Starbench's derivation: the formula of the linear curve solved for $x$. Samples that were clipped to
black come back as $B$.

### With Keep colour

The curve acts on the mean of the channels that have a value, and one factor carries the result over
to all channels. If the brightest channel would pass 1, the whole pixel is divided by it. It becomes
darker than the curve asks for, and keeps its colour. Both formulas are on the page
[Colour-preserving stretch](../methods/colour-preserving-stretch.md#one-factor-for-all-channels).

## Edge cases, NaN and colour

- NaN: stays NaN. With Keep colour a channel without a value is left out of the mean, and the others
  are still stretched.
- Infinite samples: stay infinite on a straight piece of the curve that rises. If the slope there is
  0 in double precision, they take the value of the level part. Minus infinity becomes 0 with the
  linear curve, unless Inverse is on.
- Values outside 0 to 1: there is no clipping step. The straight pieces go on beyond 0 and 1 with
  the slope the curve has there. With the default curve and Local intensity at 0, a strong stretch
  without highlight protection makes that slope practically 0, and samples above 1 become 1. The
  linear curve sets what lies at or below its black point to 0. An image kept in data numbers (more
  than half of the finite samples of a channel above 1) is refused with a message. As an adjustment
  layer the process takes what lies below it as it is.
- Colour, alpha and further channels: without Keep colour every channel goes through the same curve,
  which pales bright colours. Channels after the third have no stretch of their own but take part in
  the stretch of all channels, and with Keep colour also in the mean.
- A pixel whose mean is 0, negative or infinite has no common factor. With Keep colour its channels
  are stretched each on its own.
- Mono images: give the same result with and without Keep colour.
- Inverse: gives the image back to the precision of a 32-bit float where the curve is not almost
  level. Samples clipped to black, and pixels that Keep colour darkened at white, do not come back.
- Selection and mask: a selection mixes the stretched sample with the old one by its weight, and a
  pixel outside it keeps its bits. With Layer › Edit Mask the process stretches the mask of the
  layer.

## GPU

<!-- BEGIN GENERATED GPU generalised_hyperbolic_stretch -->

The process runs on the CPU only.

<!-- END GENERATED GPU generalised_hyperbolic_stretch -->

## From the command line and Python

- `starbench-cli apply generalised_hyperbolic_stretch input.xisf output.xisf --stretch-factor 7`;
  see [Command line](../cli.md). A display function stored in the input is left out of the output,
  because it would brighten the result a second time.
- `starbench.generalised_hyperbolic_stretch(image, stretch_factor=7, symmetry_point=0.002)`; see
  [Python](../python.md). The image is changed in place and keeps a stored display function; set
  `image.display_function = None` before you save it as XISF, or the file is shown brightened a second
  time.

## Sources

- [S1] D. Payne and M. Cranfield, "Generalized Hyperbolic Stretch" (2021 to 2023), documentation of
  version 3.0.4 (2023), sections 5.1 and 5.2,
  https://www.ghsastro.co.uk/doc/tools/GeneralizedHyperbolicStretch/GeneralizedHyperbolicStretch.html.
  Used for: the curves, how the whole curve is built from them, the linear curve, and the inverses.

## See also

- [Midtone transfer](../methods/midtone-transfer.md), one of the curves in all its forms
- [Colour-preserving stretch](../methods/colour-preserving-stretch.md), what Keep colour computes
- [Histogram Stretch](midtone_stretch.md), the same window with the simplest curve
- [Arcsinh Stretch](arcsinh_stretch.md), a stretch that keeps colours, with a black point from the
  sky
- [Curves](curves.md), for the fine work after the stretch
