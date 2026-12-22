<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Blend modes

Used by: [Layers and masks](../user/layers-and-masks.md),
[Gradient Removal](../processes/gradient_removal.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Halo Removal](../processes/halo_removal.md),
[Line Pattern Removal](../processes/line_pattern_removal.md),
[Add Narrowband](../processes/add_narrowband.md) (the formula of Screen)

A blend mode is the rule by which a layer acts on what lies below it: it multiplies, adds, brightens,
darkens or gives its colour. Every pixel layer and every adjustment layer has one of 23 modes; for an
adjustment layer the result of its process takes the place of the layer's samples.

The processes above take their correction out of the image by the rule of Subtract, Gradient Removal
also by that of Divide. A correction layer of Gradient Removal or of Gradient Removal by Reference with
that mode therefore gives the same samples as the corrected image itself.

Where a process keeps the part it removed as a layer above, such as stars, that layer gets the mode Add
or Screen, as [Removed part](removed-part.md) describes. A [project file](../formats/project.md) stores
the mode of every layer.

## Symbols

| Symbol | Meaning |
|---|---|
| $b$ | sample below the layer, the composite of everything under it |
| $s$ | sample of the layer |
| $B(b, s)$ | the blended sample |
| $D(b)$ | helper curve of Soft light |
| $l$, $h$ | black and white of the sample below: $l = \min(0, b)$, $h = \max(1, b)$ |
| $d$ | shift of the limits in Pin light |
| $P$, $Q$ | pixel below and pixel of the layer, each of three channels |
| $C$ | the pixel that gives the colour, before its brightness is set |
| $C_i$, $E_i$, $F_i$ | channel $i$ of $C$, after the shift, and of the result |
| $Y(\cdot)$ | luminance of a pixel |
| $S(\cdot)$ | saturation of a pixel: brightest channel minus darkest |
| $T$ | the luminance the result is to have |
| $H$, $K$, $G$ | the functions of Hard light, Colour burn and Colour dodge |
| $A(P, \sigma)$ | pixel $P$ set to the saturation $\sigma$, with its darkest channel at 0 |
| $n$, $x$ | lower and upper end of the range the result is kept in |
| $\kappa$ | factor of the distance from grey, from 0 to 1 |

## How a layer acts

First the blended sample $B(b, s)$ is computed. Then it is mixed with the sample below, by the product
of the opacity and the mask, as [Mixing and tone range](mixing-and-tone-range.md) describes. The
modes below give the blended sample. Except for the four that act on colour, they treat each channel
on its own.

**Normal** takes the layer as it is: $B = s$.

## Which mode to take when

| To do this | Take |
|---|---|
| Put stars back onto a linear starless image | Add |
| Put stars back onto a stretched starless image | Screen |
| Take a model of the background out of a linear image | Subtract |
| Divide by a model of what dims the image, such as vignetting | Divide |
| Give the picture the brightness of another image, such as a luminance | Luminosity |
| Give the picture the colour of another image and keep its brightness | Colour, or Hue or Saturation for one of the two |
| Raise the contrast by a layer; black and white of the picture stay | Overlay |
| Brighten or darken gently by a layer painted lighter or darker than mid grey | Soft light |
| Do the same strongly | Hard light, Linear light or Vivid light |
| Darken only, or brighten only | Multiply, Darken, Colour burn or Linear burn; Screen, Lighten or Colour dodge |
| See where two images differ | Difference |

Screen, the contrast modes and Exclusion are meant for samples from 0 to 1, so for stretched images.
Add, Subtract and Divide have no such limit and suit linear images.

A layer of one even value leaves the picture unchanged in many modes. That value is the starting
point for a layer to paint on:

| Neutral value | Modes |
|---|---|
| 0 (black) | Lighten for samples from 0 up, Screen, Colour dodge, Add, Difference for samples from 0 up, Exclusion, Subtract |
| 1/2 (mid grey) | Overlay, Soft light, Hard light, Vivid light, Linear light, Pin light |
| 1 (white) | Darken for samples up to 1, Multiply, Colour burn, Linear burn, Divide |

## Darken, Multiply and Linear burn

$$
\begin{aligned}
\text{Darken:} \quad & B = \min(b, s) \cr
\text{Multiply:} \quad & B = b \thinspace s \cr
\text{Linear burn:} \quad & B = b + (s - 1)
\end{aligned}
$$

Code: `engine/src/document/blending.cpp`, function `blended`.
Source: [S1] for Darken and Multiply, and for Linear burn the works that [S1] names beside the
specification.

The specification does not define Linear burn. It takes away how far the layer lies below white, and
is Add with $s - 1$ in place of $s$.

## Lighten, Screen and Add

$$
\begin{aligned}
\text{Lighten:} \quad & B = \max(b, s) \cr
\text{Screen:} \quad & B = (b + s) - b \thinspace s \cr
\text{Add:} \quad & B = b + s
\end{aligned}
$$

Code: `engine/src/document/blending.cpp`, functions `blended` and `screen`.
Source: [S1] for Lighten and Screen; Add is Starbench's choice: the plain sum, as light adds up.

Screen is Multiply turned upside down: $1 - B = (1 - b)(1 - s)$. For samples from 0 to 1 it therefore
never passes white. The screen of two samples above 1 is darker than either.

## Overlay and Hard light

$$
\text{Hard light:} \quad B = H(b, s) = \begin{cases}
b \cdot 2s & s \le 1/2 \cr
(b + (2s - 1)) - b \thinspace (2s - 1) & s > 1/2
\end{cases}
$$

$$
\text{Overlay:} \quad B = H(s, b)
$$

Code: `engine/src/document/blending.cpp`, function `hard_light`.
Source: [S1].

Hard light multiplies by $2s$ where the layer is darker than mid grey and screens with $2s - 1$ where
it is lighter. Overlay is the same function with the two samples exchanged: there the picture below
decides which half applies, so its shadows get darker and its highlights brighter.

## Soft light

$$
B = \begin{cases}
b - (1 - 2s) \thinspace b \thinspace (1 - b) & s \le 1/2 \cr
b + (2s - 1)(D(b) - b) & s > 1/2
\end{cases}
\qquad
D(b) = \begin{cases}
((16b - 12) \thinspace b + 4) \thinspace b & b \le 1/4 \cr
\sqrt{b} & b > 1/4
\end{cases}
$$

Code: `engine/src/document/blending.cpp`, function `soft_light`.
Source: [S1].

A layer of black gives $b^2$ and one of white gives $D(b)$, which is close to $\sqrt{b}$. Black and
white below stay as they are.

## Colour dodge and Colour burn

Both change the contrast of the picture below. The dodge divides by how far the layer lies below
white, the burn does the same from the side of white.

$$
\text{Colour dodge:} \quad B = \begin{cases}
b & b = 0 \cr
h & s \ge 1 \text{ and } b > 0 \cr
b & s \ge 1 \text{ and } b < 0 \cr
\min\left(\max\left(\dfrac{b}{1 - s}, l\right), h\right) & \text{otherwise}
\end{cases}
$$

$$
\text{Colour burn:} \quad B = \begin{cases}
b & b = 1 \cr
l & s \le 0 \text{ and } b < 1 \cr
b & s \le 0 \text{ and } b > 1 \cr
\min\left(\max\left(\dfrac{b - (1 - s)}{s}, l\right), h\right) & \text{otherwise}
\end{cases}
$$

Code: `engine/src/document/blending.cpp`, functions `colour_dodge` and `colour_burn`.
Source: [S1] for samples from 0 to 1; the limits $l$ and $h$ are Starbench's choice: samples outside
0 to 1, such as the bright cores of linear data, are not cut.

The fraction of the burn is $1 - (1 - b)/s$ on one denominator; in this form a white layer gives
exactly $b$. For a picture from 0 to 1 the limits are 0 and 1. With layer samples from 0 to 1 the
dodge never darkens and the burn never brightens.

## Vivid light, Linear light and Pin light

These three join a darkening and a brightening mode at mid grey. The specification does not define
them; they are put together from its modes and from Add. With $K$ for Colour burn and $G$ for
Colour dodge:

$$
\text{Vivid light:} \quad B = \begin{cases}
K(b, 2s) & s \le 1/2 \cr
G(b, 2s - 1) & s > 1/2
\end{cases}
$$

$$
\text{Linear light:} \quad B = b + (2s - 1)
$$

$$
\text{Pin light:} \quad B = \min(\max(b, l + d), h + d), \qquad d = (2s - 1)(h - l)
$$

Code: `engine/src/document/blending.cpp`, functions `blended` and `pin_light`.
Source: [S1], the works it names beside the specification, for samples from 0 to 1; the limits $l$ and
$h$ are Starbench's choice: samples outside 0 to 1 are not cut, as at Colour dodge.

Linear light is Linear burn with $2s$ in the dark half and Add with $2s - 1$ in the bright half; both
give the same sum. For a picture from 0 to 1, Pin light keeps $b$ between $2s - 1$ and $2s$: it is
Darken with $2s$ in the dark half and Lighten with $2s - 1$ in the bright half.

## Difference, Exclusion, Subtract and Divide

$$
\begin{aligned}
\text{Difference:} \quad & B = \lvert b - s \rvert \cr
\text{Exclusion:} \quad & B = (b + s) - 2 \thinspace b \thinspace s \cr
\text{Subtract:} \quad & B = b - s \cr
\text{Divide:} \quad & B = b / s
\end{aligned}
$$

Code: `engine/src/document/blending.cpp`, function `blended`.
Source: [S1] for Difference and Exclusion; Subtract and Divide are Starbench's choice: the plain
difference and quotient, which undo an added background and a dimming factor.

Exclusion is a softer Difference: white inverts the picture below, and mid grey makes it grey.
Subtract can give negative samples, which are kept.

## Hue, Saturation, Colour and Luminosity

These modes act on whole pixels of images with three channels. Each takes the colour from one pixel
and the brightness from another. The brightness is the luminance, the saturation the distance between
the brightest and the darkest channel:

$$
Y(P) = 0.2126 \thinspace P_1 + 0.7152 \thinspace P_2 + 0.0722 \thinspace P_3, \qquad
S(P) = \max_i P_i - \min_i P_i
$$

Code: `engine/src/document/blending.cpp`, functions `luminance` and `saturation_of`.
Source: [S2] for the weights, [S1] for the saturation.

Starbench departs from the specification here on purpose: the weights of the luminance are those of
BT.709, which the program uses everywhere, and not the specification's own.

Hue and Saturation need a pixel $P$ with the saturation $\sigma$ of another. Its darkest channel goes
to 0, its brightest to $\sigma$, and the middle one keeps its place between them:

$$
A(P, \sigma)_i = \frac{(P_i - \min_j P_j) \thinspace \sigma}{\max_j P_j - \min_j P_j}
$$

Code: `engine/src/document/blending.cpp`, function `with_saturation`.
Source: [S1].

A grey pixel has no hue to keep and becomes black. The four modes differ only in the pixel $C$ that
gives the colour and in the luminance $T$ aimed at:

| Mode | $C$ | $T$ | The result has |
|---|---|---|---|
| Hue | $A(Q, S(P))$ | $Y(P)$ | the hue of the layer |
| Saturation | $A(P, S(Q))$ | $Y(P)$ | the saturation of the layer |
| Colour | $Q$ | $Y(P)$ | hue and saturation of the layer |
| Luminosity | $P$ | $Y(Q)$ | the brightness of the layer |

Then $C$ is shifted to the luminance $T$, by the same amount in all channels, which leaves hue and
saturation as they are. If a channel leaves the range from $n$ to $x$, the pixel moves towards the
grey of its luminance just far enough:

$$
E_i = C_i + (T - Y(C)), \qquad F_i = T + \kappa \thinspace (E_i - T)
$$

$$
\kappa = \begin{cases}
\dfrac{T - n}{T - \min_i E_i} & \min_i E_i < n \cr
\dfrac{x - T}{\max_i E_i - T} & \max_i E_i > x \cr
1 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/document/blending.cpp`, function `blend_colour_pixel`.
Source: [S1] for a range from 0 to 1; the wider range is Starbench's choice: $n$ is the smallest of 0
and the six samples of both pixels, $x$ the largest of 1 and those samples, so that linear data are
not cut.

The luminance of the result is $T$ in every case, because the weights of the luminance add up to 1.
Where $T$ itself lies at or beyond the end of the range that was passed, $\kappa$ is 0 and the result
is a grey.

A Hue layer with a Saturation layer of the same pixels above it gives the same as one Colour layer.
The exceptions are pixels that are grey below and pixels that had to be moved into the range.

## Edge cases

- **Outside 0 to 1.** Nothing is limited to 0 to 1. Add, Subtract, Multiply, Screen, Overlay, Soft
  light, Hard light, Linear burn, Linear light, Exclusion and Divide give what their formula gives. A
  result too large for a 32-bit float becomes infinite.
- **Colour dodge, Colour burn and Vivid light** never leave the range from $l$ to $h$, so they stay
  finite for finite samples. The dodge jumps only at $b = 0$ for $s \ge 1$ and the burn only at
  $b = 1$ for $s \le 0$.
- **Pin light** gives a sample from a range of the width $h - l$, which the layer shifts by $d$. For
  layer samples from 0 to 1 the result stays in the range from $l$ to $h$.
- **Divide** by 0 gives an infinity with the sign of the quotient, and 0 divided by 0 gives NaN. A
  negative divisor turns the sign. Keep a layer to divide by away from 0.
- **NaN.** In the modes that treat each channel alone, a NaN in either sample gives NaN. Normal takes
  the layer's sample whatever lies below. Infinities follow the usual arithmetic; undefined forms
  such as infinity minus infinity give NaN.
- **Hue, Saturation, Colour and Luminosity** give the pixel below, and Luminosity the layer's pixel,
  if one of the six samples is NaN or infinite. They do the same in an image with a number of
  channels other than three.
- **Hue and Saturation over a grey pixel** give grey: such a pixel has no saturation to give to the
  layer's hue, and no hue to take the layer's saturation.

## Accuracy

Normal, Darken and Lighten pick one of the two samples without rounding. The other modes compute in
double precision and round once to a 32-bit float; the mix with the sample below rounds once more. The
result does not depend on the number of threads. Layers are blended on the CPU only.

`tests/document_blend_test.cpp` compares the modes with values computed by hand and the four colour
modes, for samples from 0 to 1, with the procedures of the specification, computed with the weights of
BT.709, within $10^{-6}$. It checks
that documents with blend modes equal a plain flattening of their layers bit for bit, that a layer of
the neutral value changes no sample (for twelve of the modes), and that a Hue layer under a Saturation
layer equals a Colour layer within $10^{-5}$.

## Sources

- [S1] The specification of the modes, and the programs read for four of them. Sources: W3C,
  "Compositing and Blending Level 1", Candidate Recommendation Draft 21 March 2024, section 10
  "Blending", https://www.w3.org/TR/compositing-1/ (formulas as in the Candidate Recommendation of
  13 January 2015). ISO 32000-1:2008, section 11.3.5 "Blend Mode", tables 136 and 137, in the copy
  Adobe publishes, https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf,
  and Adobe, "Adobe Supplement to ISO 32000, BaseVersion 1.7, ExtensionLevel 5", June 2009, section
  3.1, https://www.adobe.com/content/dam/cc1/en/devnet/pdf/pdfs/adobe_supplement_iso32000_1.pdf.
  GIMP (GPL-3.0-or-later), app/operations/layer-modes/gimpoperationlayermode-blend.c,
  https://gitlab.gnome.org/GNOME/gimp, and Krita (LGPL-2.1-or-later),
  libs/pigment/compositeops/KoCompositeOpFunctions.h, https://invent.kde.org/graphics/krita, read
  for the formulas of linear burn, linear light, vivid light and pin light; no code was taken.
  Used for: every mode except Add, Subtract and Divide.
- [S2] Recommendation ITU-R BT.709-6 (2015), item 3.2. Used for: the weights of the luminance.

How the sources relate to the modes:

"W3C" is the specification "Compositing and Blending Level 1" (formulas of the Candidate
Recommendation of 2015, kept in the Candidate Recommendation Draft of 2024); its colour dodge and
burn already give 0 for b = 0 and 1 for b = 1, as the Adobe Supplement to ISO 32000 of 2009
corrected ISO 32000-1, whose first text gave 1 and 0 there. Linear burn, linear light, vivid light
and pin light are not in it; they are the compositions that GIMP and Krita compute and that the
published documentation of other implementations describes, with the burn half taking s = ½ (both
halves give b there). For samples from 0 to 1, Starbench follows the specification's cases at the
poles (division by 0) and in clipping; beyond that range the rules are its own, see
[Edge cases](#edge-cases).
