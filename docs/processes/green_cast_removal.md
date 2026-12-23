<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# SCNR

`green_cast_removal` · Menu: Colour · Linear data: either · GPU: bit-equal

SCNR removes a green cast, or a red or blue one. In each pixel it lowers that colour as far as the
other two colours do not support it. The name stands for subtractive chromatic noise reduction.

## When to use it

- After the colour balance, the background or faint parts still look green.
- A narrowband blend leaves a red or blue cast. Choose that colour in **Colour to remove**.
- Dark parts of the image have coloured noise. The two mask methods lower it strongly.
- The colours are off as a whole: use [Colour Balance](colour_balance.md) first. A sky with an even
  tint is a task for [Neutral Background](neutral_background.md).
- Be careful where the colour is real. Oxygen in a nebula shines green, and so may a channel you
  assigned to green yourself. The process sees only the three values of a pixel and cannot tell a cast
  from such light. Check the preview, and select the background if only that needs the correction.

## In the program

The window has the parameters below and a line that credits the source of the method. The preview
computes the whole image; a reduced version may appear first. The process can also be an adjustment
layer.

### Which protection method to take

| Protection method | What it changes | Take it for |
|---|---|---|
| Average neutral | pixels whose colour is above the mean of the other two | a cast in the whole image, also in yellow and cyan tints |
| Maximum neutral | pixels whose colour is above both others | images whose cyan or yellow should stay, such as nebulae rich in oxygen |
| Additive mask | nearly every pixel, dark ones most | coloured noise in a dark background |
| Maximum mask | the same, and more strongly | the same, when the additive mask leaves too much |

In a noisy background the two neutral methods change only the pixels whose noise happened to give them
more of the colour. On average this tints the background a little towards the opposite colour, magenta
when green is removed. Make the background neutral first, lower **Amount**, or leave the background out
with a selection.

## Parameters

<!-- BEGIN GENERATED PARAMETERS green_cast_removal -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Colour to remove | `colour` | | one of `green`, `red`, `blue` | `green` | The colour that is lowered; the other two set how far. With Preserve lightness off they stay as they are.<br>`green` (Green): Removes a green cast; red and blue set the level.<br>`red` (Red): Removes a red cast, such as one a narrowband blend leaves; green and blue set the level.<br>`blue` (Blue): Removes a blue cast; red and green set the level. |
| Amount | `amount` | | real number from 0 to 1 | `1` | How much of the colour cast is removed: 1 all of it, 0.5 half, 0 none. |
| Protection method | `reference` | | one of `average`, `maximum`, `additive_mask`, `maximum_mask` | `average` | How much of the colour a pixel keeps, from its other two colours.<br>`average` (Average neutral): The colour may reach the mean of the other two. Removes more, also from yellow and cyan tints.<br>`maximum` (Maximum neutral): The colour may reach the larger of the other two. Removes only what is above both, so yellow and cyan stay.<br>`additive_mask` (Additive mask): Lowers the colour everywhere, the less the brighter the sum of the other two (up to 1). Strong on a dark noisy background.<br>`maximum_mask` (Maximum mask): Lowers the colour everywhere, the less the brighter the larger of the other two. Removes more than the additive mask. |
| Preserve lightness | `preserve_lightness` | | `true` or `false` | `true` | Gives each corrected pixel back the brightness that the removed colour took with it. |
| How lightness is kept | `keep_luminance` | Fine tuning | one of `lightness`, `shift`, `scale` | `lightness` | How Preserve lightness gives the brightness back; used only while it is on.<br>`lightness` (CIE lightness): The pixel gets back its CIE L\* and keeps the colour it has after the removal.<br>`shift` (Add grey): The same amount is added to all three colours: the luminance is kept and a neutral result stays neutral, a little less saturated.<br>`scale` (Scale channels): The three colours are multiplied by one factor: the luminance and the corrected colour are kept, but the other two may go above 1. |

<!-- END GENERATED PARAMETERS green_cast_removal -->

If settings stored by the first version hold `off` for `keep_luminance`, they are read as
`preserve_lightness` off.

## Method

1. Each pixel gets a level or a mask from its other two colours, by the protection method, and the
   chosen colour is lowered. If that changes nothing, the pixel keeps its bits.

   Code: `engine/src/processes/green_cast_removal.cpp`, function `corrected`.

2. Lowering a colour makes the pixel darker. With **Preserve lightness** on, the pixel gets its
   brightness back, in the way that **How lightness is kept** says.

   Code: `engine/src/processes/green_cast_removal.cpp`, functions `corrected` and `with_lightness`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $c$, $c'$ | the sample of the colour to remove (`colour`), before and after it is lowered |
| $a$, $b$ | the samples of the other two colours |
| $k$ | `amount` |
| $m$ | the level up to which a neutral method keeps the colour |
| $w$ | the mask of a mask method |
| $d$ | the part taken away, $c - c'$ |
| $\omega_c$ | luminance weight of the colour to remove: 0.2126 for red, 0.7152 for green, 0.0722 for blue |
| $X$, $Y$, $Z$ | CIE coordinates of the pixel, each divided by that of white; $Y$ is the luminance |
| index 0, 1, no index | before the colour is lowered, after it, and in the result |
| $f$ | the function of CIE L\*a\*b\* |

### The neutral methods

$$
m = \begin{cases}
\dfrac{a + b}{2} & \text{Average neutral} \cr
\max(a, b) & \text{Maximum neutral}
\end{cases}
$$

$$
c' = c - k \max(0, c - m)
$$

Code: `engine/src/processes/green_cast_removal.cpp`, function `corrected`.
Source: [S1] for the two levels and the limit; that the amount acts here too is Starbench's choice:
the first version did it, and its results are kept bit for bit.

With $k = 1$ this is $c' = \min(c, m)$. A pixel with $c \le m$ is never changed.

### The mask methods

$$
w = \begin{cases}
\min(1, \max(0, a + b)) & \text{Additive mask} \cr
\min(1, \max(0, \max(a, b))) & \text{Maximum mask}
\end{cases}
$$

$$
c' = c \thinspace (1 - k)(1 - w) + w c = c \thinspace (1 - k(1 - w))
$$

Code: `engine/src/processes/green_cast_removal.cpp`, function `corrected`.
Source: [S1] for the masks, the formula and the upper limit of the additive mask; the other limits are
Starbench's choice: with values outside 0 to 1 the colour then never moves away from 0, and never
loses more than the share $k$.

The colour is multiplied by a factor between $1 - k$, where the other two are dark, and 1, where they
are bright.

An example with green removed, red 0.2, green 0.5, blue 0.4 and $k = 1$: green becomes 0.3 with Average
neutral, 0.4 with Maximum neutral, 0.3 with the additive mask and 0.2 with the maximum mask.

### Preserving the lightness

**CIE lightness** (`lightness`) gives the pixel the $L^*$ it had before, and leaves $a^*$ and $b^*$ as
they are after the removal:

$$
Y = Y_0, \qquad f(X) = f(Y_0) + f(X_1) - f(Y_1), \qquad f(Z) = f(Y_0) + f(Z_1) - f(Y_1)
$$

Code: `engine/src/processes/green_cast_removal.cpp`, functions `xyz_of` and `with_lightness`.
Source: [S1] for keeping $L^*$, [S3] for $f$, through `engine/src/channels/lightness.h`.

The formula follows from those of $L^*$, $a^*$ and $b^*$ in the same way as in
[Replacing the lightness](../methods/colour-spaces.md#replacing-the-lightness).
$f$, its inverse and the matrix from the samples to $X$, $Y$ and $Z$ are on the page
[Colour spaces](../methods/colour-spaces.md#cie-xyz). The samples go into the matrix as linear light,
without decoding, also on a stretched image. Where $f$ is a straight line, for $X$, $Y$ and $Z$ up to
$(6/29)^3 \approx 0.0089$, the formula adds the same grey to all three colours.

**Add grey** (`shift`) adds the lost luminance to all three colours:

$$
s = \omega_c d
$$

Code: `engine/src/processes/green_cast_removal.cpp`, function `corrected`.
Source: [S2] for the weights; the shift is Starbench's choice: the weights add up to 1, so $s$ gives back
exactly the luminance that was lost, and a neutral result stays neutral.

**Scale channels** (`scale`) multiplies all three colours by

$$
\frac{Y_0}{Y_1}
$$

Code: `engine/src/processes/green_cast_removal.cpp`, functions `corrected` and `luminance`.
Source: [S2] for the weights; the factor is Starbench's choice: it keeps the luminance and the ratios
between the channels of the corrected pixel.

If $Y_1 \le 0$ no factor can restore the luminance, and the shift is used instead.

## Edge cases, NaN and colour

- NaN: a pixel with NaN or an infinite value in one of its three colours stays as it is, bit for bit.
- Values outside 0 to 1: only the masks are limited. The samples are used as they are, and nothing is
  clipped. Preserving the lightness can take the other two colours above 1, and CIE lightness can also
  take a colour below 0.
- Colour, alpha and further channels: images with one or two channels stay as they are. Channels after
  the third stay as they are.
- Selection and mask: a selection mixes the new sample with the old one by its weight. A mask has one
  channel, so the process leaves it as it is.
- Header: the keywords of a [Flux Calibration](flux_calibration.md) are removed, because the colours no
  longer stand for the measured light.

## GPU

<!-- BEGIN GENERATED GPU green_cast_removal -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU green_cast_removal -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. SCNR has no fast variant, so previews and kept steps on a GPU device both use the reference
path.

The result is bit-equal because the kernel repeats the operations of the CPU in the same order with
64-bit arithmetic. CIE lightness needs more memory on the device than the other settings. If the device
refuses the memory, the CPU computes. `tests/exact_gpu_processes_test.cpp` compares
the bits.

## From the command line and Python

- `starbench-cli apply green_cast_removal input.xisf output.xisf --amount 0.8 --reference maximum`; see
  [Command line](../cli.md).
- `starbench.green_cast_removal(image, amount=0.8, reference="maximum")`; see [Python](../python.md).
  The image is changed in place.

## Sources

- [S1] Free-Astro Team, Siril 1.4.4 documentation, "Other Color Tools", section "Remove Green Noise" and
  command rmgreen, 2025, <https://siril.readthedocs.io/en/stable/processing/colors.html>. Used for: the
  four protection methods, their formulas and the defaults. That the amount also blends the two neutral
  methods is Starbench's own.
- [S2] Recommendation ITU-R BT.709-6, "Parameter values for the HDTV standards for production and
  international programme exchange", 2015, item 3.2. Used for: the luminance weights.
- [S3] CIE 15:2004, "Colorimetry", section 8.2.1. Used for: the function $f$, $L^*$, $a^*$ and $b^*$.

## See also

- [Colour Balance](colour_balance.md) and [Neutral Background](neutral_background.md), to use before
- [Saturation](saturation.md), for stronger colours afterwards
- [Colour Ranges](colour_ranges.md), to change the hues of one range only
- [Colour spaces](../methods/colour-spaces.md)
- [Selections and tools](../user/selections-and-tools.md)
