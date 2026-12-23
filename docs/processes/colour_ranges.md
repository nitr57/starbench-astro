<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Colour Ranges

`colour_ranges` · Menu: Colour · Linear data: no · GPU: bit-equal

Colour Ranges changes colours by their hue. Eight ranges from red to magenta and one free range each
have their own settings that turn the hue, make the colour stronger or weaker, and make the pixels
brighter or darker, all in one step.

## When to use it

- The red of hydrogen clouds should be stronger and a little warmer, without touching the blue of a
  reflection nebula.
- The teal of oxygen is too dark next to the red. Raise its **Lightness**.
- A trace of green noise in a stretched image should be weaker.
- To change all colours alike, use [Saturation](saturation.md). To draw the change of the hue as a
  curve, use [Curves](curves.md).
- The image is still linear. Stretch it first, for example with
  [Histogram Stretch](midtone_stretch.md); most of a linear image is so dark that the protection
  leaves it as it is.
- Stars have hues like everything else and change with the ranges. To keep them, apply the process
  with an inverted [Star Selection](star_selection.md), or as an adjustment layer with such a mask.

## In the program

The upper part of the window shows the colour circle as a strip from 0° to 360°. On top is the
weight of the range you edit, below it the hues as they are, and below them the hues as the settings
change them. Short lines mark the borders between the ranges, and a dot marks each range you have
changed. The strip does not take the protection into account. A click on it edits the range that
takes this hue most.

- The buttons **Red** to **Magenta** and **Free** choose the range you edit. The sections of the
  other ranges are hidden and keep their values. A changed range has a line under its button.
- **Pick on Image**: then click on a colour in the image. The range that takes its hue most is
  edited; if you are editing the free range, that range is centred on the hue and keeps its length.
  The colour is the mean of 3 × 3 pixels. A grey spot has no hue: nothing is chosen, and you can
  click again. With Space held you can move the image. The first click that finds a hue ends the
  picking, as do Esc and the button. It also ends if the image is closed, if another window shows
  its preview on it, or if a second window of Colour Ranges starts to pick there.
- **Reset Range** sets the edited range back, **Reset All Ranges** all nine. The protection and
  **Result** stay.

The process can also be an adjustment layer.

To see what a range takes, set **Result** to **Weight of a range**. The picture shows the range you
edit, white where it acts fully and black where not at all. **Range shown** therefore has no row in
the window; commands and scripts set it. Set **Result** back before you apply.

## Parameters

<!-- BEGIN GENERATED PARAMETERS colour_ranges -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Result | `result` | | one of `image`, `weight` | `image` | | The changed image (the default), or the weight of the range chosen in Range shown as a grey picture in place of the image: white where the range acts fully, black where not at all, the protection included.<br>`image` (Changed image): The image with the ranges changed.<br>`weight` (Weight of a range): How far the range chosen in Range shown takes each pixel, from 0 to 1 in every channel, in place of the image. |
| Range shown | `shown_range` | | one of `red`, `orange`, `yellow`, `green`, `cyan`, `blue`, `purple`, `magenta`, `free` | `red` | `result` is `weight` | The range whose weight Result: Weight of a range shows. Used only for that result.<br>`red` (Red): The range of that name.<br>`orange` (Orange): The range of that name.<br>`yellow` (Yellow): The range of that name.<br>`green` (Green): The range of that name.<br>`cyan` (Cyan): The range of that name.<br>`blue` (Blue): The range of that name.<br>`purple` (Purple): The range of that name.<br>`magenta` (Magenta): The range of that name.<br>`free` (Free range): The free range, from Start to End. |
| Hue shift | `red_hue_shift` | Red | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `red_saturation` | Red | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `red_lightness` | Red | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Width | `red_width` | Red | real number from 0 to 180 ° | `45` ° | | How much of the colour circle the range takes from its neighbours: each degree above its default moves both of its borders out by half a degree, into the neighbouring ranges; less gives them more. A border stays at least 1° away from the centres of both ranges it divides. |
| Softness | `red_softness` | Red | real number from 0 to 60 ° | `30` ° | | Over how many degrees the range fades into each neighbour at their border: the fade is the mean of the two ranges' softness wide, at most from centre to centre. 0 at both gives a sharp border, which can show as a seam where the hue of a nebula crosses it. |
| Hue shift | `orange_hue_shift` | Orange | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `orange_saturation` | Orange | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `orange_lightness` | Orange | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Width | `orange_width` | Orange | real number from 0 to 180 ° | `30` ° | | How much of the colour circle the range takes from its neighbours: each degree above its default moves both of its borders out by half a degree, into the neighbouring ranges; less gives them more. A border stays at least 1° away from the centres of both ranges it divides. |
| Softness | `orange_softness` | Orange | real number from 0 to 60 ° | `30` ° | | Over how many degrees the range fades into each neighbour at their border: the fade is the mean of the two ranges' softness wide, at most from centre to centre. 0 at both gives a sharp border, which can show as a seam where the hue of a nebula crosses it. |
| Hue shift | `yellow_hue_shift` | Yellow | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `yellow_saturation` | Yellow | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `yellow_lightness` | Yellow | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Width | `yellow_width` | Yellow | real number from 0 to 180 ° | `45` ° | | How much of the colour circle the range takes from its neighbours: each degree above its default moves both of its borders out by half a degree, into the neighbouring ranges; less gives them more. A border stays at least 1° away from the centres of both ranges it divides. |
| Softness | `yellow_softness` | Yellow | real number from 0 to 60 ° | `30` ° | | Over how many degrees the range fades into each neighbour at their border: the fade is the mean of the two ranges' softness wide, at most from centre to centre. 0 at both gives a sharp border, which can show as a seam where the hue of a nebula crosses it. |
| Hue shift | `green_hue_shift` | Green | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `green_saturation` | Green | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `green_lightness` | Green | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Width | `green_width` | Green | real number from 0 to 180 ° | `60` ° | | How much of the colour circle the range takes from its neighbours: each degree above its default moves both of its borders out by half a degree, into the neighbouring ranges; less gives them more. A border stays at least 1° away from the centres of both ranges it divides. |
| Softness | `green_softness` | Green | real number from 0 to 60 ° | `30` ° | | Over how many degrees the range fades into each neighbour at their border: the fade is the mean of the two ranges' softness wide, at most from centre to centre. 0 at both gives a sharp border, which can show as a seam where the hue of a nebula crosses it. |
| Hue shift | `cyan_hue_shift` | Cyan | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `cyan_saturation` | Cyan | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `cyan_lightness` | Cyan | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Width | `cyan_width` | Cyan | real number from 0 to 180 ° | `60` ° | | How much of the colour circle the range takes from its neighbours: each degree above its default moves both of its borders out by half a degree, into the neighbouring ranges; less gives them more. A border stays at least 1° away from the centres of both ranges it divides. |
| Softness | `cyan_softness` | Cyan | real number from 0 to 60 ° | `30` ° | | Over how many degrees the range fades into each neighbour at their border: the fade is the mean of the two ranges' softness wide, at most from centre to centre. 0 at both gives a sharp border, which can show as a seam where the hue of a nebula crosses it. |
| Hue shift | `blue_hue_shift` | Blue | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `blue_saturation` | Blue | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `blue_lightness` | Blue | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Width | `blue_width` | Blue | real number from 0 to 180 ° | `45` ° | | How much of the colour circle the range takes from its neighbours: each degree above its default moves both of its borders out by half a degree, into the neighbouring ranges; less gives them more. A border stays at least 1° away from the centres of both ranges it divides. |
| Softness | `blue_softness` | Blue | real number from 0 to 60 ° | `30` ° | | Over how many degrees the range fades into each neighbour at their border: the fade is the mean of the two ranges' softness wide, at most from centre to centre. 0 at both gives a sharp border, which can show as a seam where the hue of a nebula crosses it. |
| Hue shift | `purple_hue_shift` | Purple | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `purple_saturation` | Purple | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `purple_lightness` | Purple | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Width | `purple_width` | Purple | real number from 0 to 180 ° | `30` ° | | How much of the colour circle the range takes from its neighbours: each degree above its default moves both of its borders out by half a degree, into the neighbouring ranges; less gives them more. A border stays at least 1° away from the centres of both ranges it divides. |
| Softness | `purple_softness` | Purple | real number from 0 to 60 ° | `30` ° | | Over how many degrees the range fades into each neighbour at their border: the fade is the mean of the two ranges' softness wide, at most from centre to centre. 0 at both gives a sharp border, which can show as a seam where the hue of a nebula crosses it. |
| Hue shift | `magenta_hue_shift` | Magenta | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `magenta_saturation` | Magenta | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `magenta_lightness` | Magenta | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Width | `magenta_width` | Magenta | real number from 0 to 180 ° | `45` ° | | How much of the colour circle the range takes from its neighbours: each degree above its default moves both of its borders out by half a degree, into the neighbouring ranges; less gives them more. A border stays at least 1° away from the centres of both ranges it divides. |
| Softness | `magenta_softness` | Magenta | real number from 0 to 60 ° | `30` ° | | Over how many degrees the range fades into each neighbour at their border: the fade is the mean of the two ranges' softness wide, at most from centre to centre. 0 at both gives a sharp border, which can show as a seam where the hue of a nebula crosses it. |
| Hue shift | `free_hue_shift` | Free range | real number from -180 to 180 ° | `0` ° | | Turns the hues of the range round the colour circle, keeping their brightness: towards yellow and green above 0 (red becomes orange), towards blue and magenta below. 0 keeps the hue. |
| Saturation | `free_saturation` | Free range | real number from -100 to 300 % | `0` % | | Makes the colours of the range stronger (above 0) or weaker (below 0), keeping their brightness and hue: +100 doubles every distance from grey, -100 makes them grey. 0 keeps them. |
| Lightness | `free_lightness` | Free range | real number from -100 to 100 % | `0` % | | Makes the pixels of the range brighter (above 0) or darker (below 0) by that share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 makes them black. Values above 1 are kept, not clipped. 0 keeps them. |
| Start | `free_start` | Free range | real number from 0 to 360 ° | `180` ° | | Where the free range begins on the colour circle: from here up to End it takes the hues fully, going round with rising hue (0 red, 60 yellow, 120 green, 180 cyan, 240 blue, 300 magenta). |
| End | `free_end` | Free range | real number from 0 to 360 ° | `220` ° | | Where the free range ends on the colour circle. Below Start, the range goes on past 360 (red): Start 330 and End 30 take the reds on both sides of 0. End equal to Start takes a single hue. |
| Softness | `free_softness` | Free range | real number from 0 to 180 ° | `20` ° | | Over how many degrees beyond Start and End the free range fades out smoothly. 0 gives a sharp edge, which can show as a seam where the hue of a nebula passes it. |
| Protect colours below | `colour_limit` | Protection | real number from 0 to 0.5 | `0.02` | | Pixels whose colour is this weak or weaker stay as they are: the difference between their strongest and weakest channel. Their hue is mostly noise, as in the sky background; set it to about the colour noise of the background. 0 turns this protection off: every pixel that is not exactly grey changes, whatever the colour fade. |
| Colour fade | `colour_fade` | Protection | real number from 0 to 0.5 | `0.04` | | Over how much more colour above the limit the change grows smoothly to its full strength. 0 gives a sharp step. Without effect while Protect colours below is 0. |
| Protect shadows below | `shadow_limit` | Protection | real number from 0 to 1 | `0.25` | | Pixels with a luminance below this stay as they are, so that the colour noise of the background does not grow. Set it to about the brightness of the background; 0 changes everything brighter than black. |
| Shadow fade | `shadow_fade` | Protection | real number from 0 to 1 | `0.25` | | Over how wide a range of luminance above the shadow limit the change grows smoothly to its full strength. 0 gives a sharp step. |
| Protect highlights | `protect_highlights` | Protection | `true` or `false` | `true` | | On: the brightest pixels, such as the cores of stars, stay as they are; the change fades out towards the highlight limit. Off: they change like the rest. |
| Protect highlights above | `highlight_limit` | Protection | real number from 0 to 1 | `1` | | With Protect highlights on, pixels with a luminance above this stay as they are. |
| Highlight fade | `highlight_fade` | Protection | real number from 0 to 1 | `0.2` | | Over how wide a range of luminance below the highlight limit the change fades out smoothly. 0 gives a sharp step. |
| Keep within 0 to 1 | `keep_in_range` | Protection | `true` or `false` | `true` | | On: a pixel whose turned or stronger colour would take a channel above 1 or below 0 gets only as much colour as fits, with its brightness and new hue kept. Off: such values are kept as they come. Lightness is never limited. |

<!-- END GENERATED PARAMETERS colour_ranges -->

**Width** and **Softness**, and **Start** and **End** of the free range, do not change the image by
themselves. They decide which hues **Hue shift**, **Saturation** and **Lightness** reach.

Start with the eight ranges; they share the circle without gaps. Take the free range, which acts on
top of them, for a narrow band of hues that they do not separate, such as the teal of oxygen.

The section **Protection** keeps the sky quiet. The hue of a nearly grey pixel is mostly noise, so
neighbouring pixels of the sky would fall into different ranges and become blotchy. If faint parts
do not change as you expect, lower **Protect shadows below** or **Protect colours below**.

## Method

1. For each pixel the luminance and the hue are computed. A pixel near the border of two
   ranges belongs to both, by shares that add up to 1. So a hue between two ranges that are changed
   alike gets the change once and not twice.

   Code: `engine/src/processes/colour_ranges.cpp`, function `fixed_weights`.

2. The free range takes the hues from **Start** to **End** and fades out over its **Softness** on
   both sides.

   Code: `engine/src/processes/colour_ranges.cpp`, function `free_weight`.

3. The protection lowers the change where the pixel is dark, very bright or nearly grey.

   Code: `engine/src/processes/colour_ranges.cpp`, function `protection`.

4. The colour is turned and made stronger or weaker, with the luminance kept. If a channel would
   leave the range from 0 to 1, the pixel gets less colour with **Keep within 0 to 1**. Then the
   whole pixel is multiplied by the factor of the lightness.

   Code: `engine/src/processes/colour_ranges.cpp`, function `changed`.

## Mathematics

The hue is the angle of the point $(a, b)$ in the
[chroma plane](../methods/colour-spaces.md#the-chroma-plane-of-saturation-and-colour-ranges), which
defines $a$, $b$, the luminance $\bar{Y}$ and the hue $H$ [S1] [S2]. On this circle red is at 0°,
yellow at 60°, green at 120°, cyan at 180°, blue at 240° and magenta at 300° [S3]. $H$ is in degrees
here, on the method page a fraction of a full turn.

| Symbol | Meaning |
|---|---|
| $R$, $G$, $B$; $\bar{Y}$ | the samples of a pixel; their luminance |
| $a$, $b$; $H$ | the pixel in the chroma plane; its hue in degrees |
| $i$, $j$ | two neighbouring ranges, $j$ the one with the larger hue |
| $c_i$ | centre of range $i$: 0° red, 30° orange, 60° yellow, 120° green, 180° cyan, 240° blue, 270° purple, 300° magenta |
| $W_i$, $W_{i,0}$ | width of the range (`red_width` and so on) and its default |
| $S_i$ | softness of the range (`red_softness` and so on), in degrees |
| $\beta$, $\eta$ | border between $i$ and $j$; half the width of the fade there |
| $\sigma(t)$ | smooth step, $t^2 (3 - 2t)$, with $t$ limited to 0 to 1 |
| $w_i$, $w_F$ | weights of a range and of the free range, 0 to 1 |
| $h_F$, $\delta_1$, $\delta_2$ | middle of the free range; the distances from it up to which it acts fully and beyond which not at all |
| $P$ | protection, 0 to 1 |
| $\theta_i$, $s_i$, $l_i$ | hue shift in degrees, saturation and lightness of the range, the last two in percent divided by 100; with index $F$ those of the free range |
| $\varphi$, $k$, $f$ | turn, factor of the colour and factor of the brightness of a pixel |

### The eight ranges

The border lies halfway between the centres. Half of what a range is wider than its default moves
it outwards:

$$
\beta = \frac{c_i + c_j}{2} + \frac{W_i - W_{i,0}}{2} - \frac{W_j - W_{j,0}}{2}, \qquad
c_i + 1 \le \beta \le c_j - 1
$$

$$
\eta = \min\left(\frac{S_i + S_j}{4}, \thinspace \beta - c_i, \thinspace c_j - \beta\right)
$$

Code: `engine/src/processes/colour_ranges.cpp`, function `settings_for`.
Starbench's choice: every range keeps the weight 1 at its own centre, whatever the widths; without
the degree of distance, a border at the centre of red would give that hue the whole change of
orange.

For magenta and red, $c_j$ counts as 360°. The weights of the two ranges are

$$
\tan(H - \beta) = \frac{b \cos\beta - a \sin\beta}{a \cos\beta + b \sin\beta}, \qquad
w_j = \sigma\left(\frac{1}{2} + \frac{\tan(H - \beta)}{2 \tan\eta}\right), \qquad
w_i = 1 - w_j
$$

Code: `engine/src/processes/colour_ranges.cpp`, functions `fixed_weights` and `ramp`.
Source: [S4] for the smooth step; the rest is Starbench's choice: the weights add up to 1, there is
no seam between magenta and red, and no angle has to be computed for a pixel.

The other six ranges have the weight 0. If both ranges have the softness 0, the border is sharp and
its own hue belongs to $j$.

### The free range

With $\Delta$ = `free_end` − `free_start`, plus 360° if that is negative:

$$
h_F = \text{Start} + \frac{\Delta}{2}, \qquad \delta_1 = \frac{\Delta}{2}, \qquad
\delta_2 = \min(\delta_1 + \text{Softness}, \thinspace 180)
$$

$$
g(\delta) = \cos\delta \thinspace \lvert \cos\delta \rvert, \qquad
w_F = \sigma\left(\frac{g(H - h_F) - g(\delta_2)}{g(\delta_1) - g(\delta_2)}\right)
$$

Code: `engine/src/processes/colour_ranges.cpp`, functions `settings_for`, `free_weight` and `ramp`.
Source: [S4] for the smooth step; the rest is Starbench's choice: the weight is that of the hue
range of [Saturation](saturation.md), so that the two processes agree where they overlap.

$g(H - h_F)$ is computed from $a$ and $b$ without the angle, as $q \lvert q \rvert / (a^2 + b^2)$
with $q = a \cos h_F + b \sin h_F$. Without softness, $w_F$ is 1 up to $\delta_1$ and 0 beyond. From
0° to 360° it is 1 for every hue, whatever the softness.

### The protection

$$
P = \sigma\left(\frac{\bar{Y} - L_S}{F_S}\right) \cdot
\sigma\left(\frac{L_H - \bar{Y}}{F_H}\right) \cdot
\sigma\left(\frac{C - L_C}{F_C}\right), \qquad
C = \max(R, G, B) - \min(R, G, B)
$$

Code: `engine/src/processes/colour_ranges.cpp`, functions `protection`, `ramp` and `ramp_from_low`.
Source: [S3] for $C$, [S4] for the smooth step; the product is Starbench's choice: the code gives no
reason. If one of the three factors is 0, the pixel stays as it is.

$L_S$ and $F_S$ are `shadow_limit` and `shadow_fade`, $L_H$ and $F_H$ are `highlight_limit` and
`highlight_fade`, $L_C$ and $F_C$ are `colour_limit` and `colour_fade`. The second factor is 1 if
`protect_highlights` is off, the third if `colour_limit` is 0. A fade of 0 gives a sharp step; a
pixel exactly at the limit then changes in the first two factors and stays in the third.

### The change of a pixel

$$
\varphi = P \sum_i w_i \theta_i + P w_F \theta_F, \qquad
k = \left(1 + P \sum_i w_i s_i\right) (1 + P w_F s_F), \qquad
f = \left(1 + P \sum_i w_i l_i\right) (1 + P w_F l_F)
$$

Code: `engine/src/processes/colour_ranges.cpp`, function `changed`.
Starbench's choice: the free range acts as a second step after the eight would, so turns add and
factors multiply.

The point in the chroma plane is turned by $\varphi$. From the turned point the differences of the
three channels from the luminance follow:

$$
a' = a \cos\varphi - b \sin\varphi, \qquad b' = a \sin\varphi + b \cos\varphi, \qquad
m = -0.2126 \thinspace a' - (0.7152 - 0.0722) \frac{b'}{\sqrt{3}}
$$

$$
d_R = a' + m, \qquad d_G = \frac{b'}{\sqrt{3}} + m, \qquad d_B = -\frac{b'}{\sqrt{3}} + m
$$

Code: `engine/src/processes/colour_ranges.cpp`, functions `changed` and `cos_sin_degrees`.
Source: [S5] for the turn about the grey axis with the luminance kept, [S7] for the series of cosine
and sine; that the turn is made in the chroma plane is Starbench's choice: there the hue turns by
exactly $\varphi$ and the distance from grey stays.

The new pixel is

$$
R' = f \thinspace (\bar{Y} + k \thinspace d_R), \qquad \text{and likewise for } G' \text{ and } B'
$$

Code: `engine/src/processes/colour_ranges.cpp`, function `changed`.
Source: [S6] for the way from grey by the factor $k$; the factor $f$ is Starbench's choice: as it
multiplies the whole pixel, the hue and the strength of the colour relative to the brightness stay.

With **Keep within 0 to 1**, $k$ is lowered as the method page says, for a pixel that is turned or
has $k > 1$. The limit comes before $f$, so **Lightness** can still take a sample above 1.

With **Weight of a range**, every channel gets $P w_i$ or $P w_F$ of the range in `shown_range`.

## Edge cases, NaN and colour

With **Result** at **Changed image**:

- A pixel with a NaN or an infinite value in one of the first three channels stays as it is, bit for
  bit. So do grey pixels, which have no hue.
- Values outside 0 to 1: with **Keep within 0 to 1** a pixel that lies outside already is not
  pushed further out by its colour, and it is not cut either. Without it, and with **Lightness**
  above 0, values outside can arise and are kept.
- Mono images and images with two channels stay as they are, and so do channels after the third.

With **Weight of a range**, the weight replaces every channel, also those after the third. Grey
pixels and pixels with a NaN or an infinite value become black, and so does an image with fewer than
three channels.

With both:

- Images in data numbers are refused, because the limits count from 0 to 1. Scale them first. An
  adjustment layer does not refuse them.
- With **Protect highlights** on, the shadow limit must lie below the highlight limit; otherwise the
  process refuses to run.
- If the saturation of the free range is the only change and **Protect colours below** is 0, the
  result on the CPU is bit for bit that of [Saturation](saturation.md) with the same hue range, the
  same brightness limits and the same **Keep within 0 to 1**.
- The keywords of [Flux Calibration](flux_calibration.md) are removed from the result.

**Accuracy.** In `tests/colour_ranges_test.cpp` the weights of the eight ranges add up to 1 within
$10^{-15}$. A turn keeps the luminance within $10^{-6}$ and meets the new hue within 0.0001°.

## GPU

<!-- BEGIN GENERATED GPU colour_ranges -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU colour_ranges -->

[GPU exactness](../methods/gpu-exactness.md) says when the program takes the
CPU and when the GPU device. Cosine and sine of the borders are computed once on the CPU. Those of
the turn, which differs from pixel to pixel, come from a series of additions and multiplications, so
that the device computes the same bits. `tests/exact_gpu_processes_test.cpp` checks it.

## From the command line and Python

- `starbench-cli apply colour_ranges input.xisf output.xisf --red-saturation 30 --red-hue-shift 10`;
  see [Command line](../cli.md).
- `starbench.colour_ranges(image, red_saturation=30, red_hue_shift=10)`; see
  [Python](../python.md). The image is changed in place.

## Sources

- [S1] Recommendation ITU-R BT.709-6, "Parameter values for the HDTV standards for production and
  international programme exchange", 2015, item 3.2. Used for: the weights of the luminance.
- [S2] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson, 2008, section
  6.2.3, equation 6.2-2. Used for: the hue as an angle in the chroma plane.
- [S3] A. R. Smith, "Color gamut transform pairs", Computer Graphics 12(3) (SIGGRAPH 78), 1978,
  12-19. Used for: the circle of hues and the chroma as the largest minus the smallest channel.
- [S4] D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2. Used for: the
  smooth step.
- [S5] P. Haeberli, "Matrix operations for image processing", Grafica Obscura, Silicon Graphics,
  1993. Used for: the turn of the hue about the grey axis with the luminance kept.
- [S6] P. Haeberli and D. Voorhies, "Image processing by linear interpolation and extrapolation",
  IRIS Universe 28, 1994; a shorter version stands at
  http://www.graficaobscura.com/interp/index.html. Used for: the change of the saturation away
  from grey.
- [S7] M. Abramowitz and I. A. Stegun, "Handbook of Mathematical Functions", National Bureau of
  Standards Applied Mathematics Series, U.S. Government Printing Office, 1964, 4.3.65 and 4.3.66.
  Used for: the series of sine and cosine.

## See also

- [Colour spaces](../methods/colour-spaces.md), the plane in which the hue is measured
- [Saturation](saturation.md), for all colours alike or a single range of hues
- [SCNR](green_cast_removal.md), for green noise alone
