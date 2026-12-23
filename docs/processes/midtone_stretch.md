<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Histogram Stretch

`midtone_stretch` · Menu: Stretch · Linear data: yes · GPU: within 5e-7

Histogram Stretch makes a linear image visible. You set a black point and a white point on the
histogram, and a smooth curve brightens or darkens what lies between them while black and white stay
in place.

## When to use it

- Your image comes from stacking and looks almost black, and you want to set the stretch yourself
  while you watch the histogram.
- The background of a stretched image is too bright. Move the black point up to just below the foot
  of the histogram's peak.
- One colour channel needs a stretch of its own before all channels are stretched alike.
- To have black point and midtone found from the sky background, use
  [Auto Stretch](auto_stretch.md).
- The curve acts on each channel by itself, so strong stretches change the ratios between the
  channels and with them the colours. To keep the colour of stars and nebulae, use
  [Arcsinh Stretch](arcsinh_stretch.md).

## In the program

The window shows the histogram of the image with the curve over it, and the histogram of the result
below. Three triangles under the plot set the black point, the midtone and the white point. The
triangle of the midtone sits at the brightness that becomes middle grey, so it moves along when
black or white moves. The wheel zooms into the plot, and dragging the plot moves the part shown.

- **RGB**, **R**, **G** and **B** choose what you edit: the stretch of all channels, or a stretch of
  the red, green or blue channel's own. The triangles, the rows and the histogram are those of your
  choice. The other changed stretches are drawn pale, and their buttons are underlined.
- **Reset** sets the chosen stretch back. Its menu also has **Reset All Stretches**.
- **Whole range** switches between the whole histogram and the part zoomed into, **Log** counts on a
  logarithmic scale, and **Pointer** marks the pixel under the pointer in the image window.
- The line below says how many samples are clipped to black and to white.

The switch **Each channel by itself** is shown only while it is on, for example in settings stored
with it, or when the window Display Stretch hands over a stretch whose channels differ. While it is
on, the buttons R, G and B are switched off.

One Apply applies all stretches as one step. On an image of fewer than three channels the buttons R,
G and B are switched off. Stretches set there before are kept but not applied, and the window says
so.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. Applying the stretch to the pixels
switches the display stretch of the window off, so that the image is not brightened twice. Undo
switches it on again.

## Parameters

<!-- BEGIN GENERATED PARAMETERS midtone_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Black point | `black_point` | | real number from 0 to 1 | `0` | | Brightness that becomes pure black. Everything at or below it is clipped to black. Set it just below the darkest part of the sky background, not into it, or faint detail is lost. 0 keeps all dark values. |
| Midtone | `midtone` | | real number from 0.0001 to 0.9999 | `0.5` | | The fraction of the way from the black point to the white point that becomes middle grey. Values below 0.5 brighten the midtones, values above 0.5 darken them, and 0.5 leaves them unchanged. A linear image straight from stacking typically needs a value between about 0.001 and 0.05 to show faint nebulosity. Black and white do not move. |
| White point | `white_point` | Fine tuning | real number from 0 to 1 | `1` | | Brightness that becomes pure white. Everything at or above it is clipped to white. Leave it at 1 unless you want the brightest parts, such as star cores, to saturate so that the rest of the image becomes brighter. |
| Each channel by itself | `channels_apart` | Fine tuning | `true` or `false` | `false` | | The earlier way of giving each channel its own points. Settings stored with it keep their meaning, and Display Stretch hands over a stretch whose channels differ with it on. Off: Black point, Midtone and White point are those of all channels, after the single channels' own stretches. On: those three are the red channel's, green and blue each have their own below, further channels take the red channel's and a mono image uses the red channel's; the single channels' own stretches are not used. |
| Black point (green) | `green_black_point` | Fine tuning | real number from 0 to 1 | `0` | `channels_apart` is `true` | Brightness that becomes pure black. Everything at or below it is clipped to black. Set it just below the darkest part of the sky background, not into it, or faint detail is lost. 0 keeps all dark values. This one is for the green channel, with Each channel by itself. |
| Midtone (green) | `green_midtone` | Fine tuning | real number from 0.0001 to 0.9999 | `0.5` | `channels_apart` is `true` | The fraction of the way from the black point to the white point that becomes middle grey. Values below 0.5 brighten the midtones, values above 0.5 darken them, and 0.5 leaves them unchanged. A linear image straight from stacking typically needs a value between about 0.001 and 0.05 to show faint nebulosity. Black and white do not move. This one is for the green channel, with Each channel by itself. |
| White point (green) | `green_white_point` | Fine tuning | real number from 0 to 1 | `1` | `channels_apart` is `true` | Brightness that becomes pure white. Everything at or above it is clipped to white. Leave it at 1 unless you want the brightest parts, such as star cores, to saturate so that the rest of the image becomes brighter. This one is for the green channel, with Each channel by itself. |
| Black point (blue) | `blue_black_point` | Fine tuning | real number from 0 to 1 | `0` | `channels_apart` is `true` | Brightness that becomes pure black. Everything at or below it is clipped to black. Set it just below the darkest part of the sky background, not into it, or faint detail is lost. 0 keeps all dark values. This one is for the blue channel, with Each channel by itself. |
| Midtone (blue) | `blue_midtone` | Fine tuning | real number from 0.0001 to 0.9999 | `0.5` | `channels_apart` is `true` | The fraction of the way from the black point to the white point that becomes middle grey. Values below 0.5 brighten the midtones, values above 0.5 darken them, and 0.5 leaves them unchanged. A linear image straight from stacking typically needs a value between about 0.001 and 0.05 to show faint nebulosity. Black and white do not move. This one is for the blue channel, with Each channel by itself. |
| White point (blue) | `blue_white_point` | Fine tuning | real number from 0 to 1 | `1` | `channels_apart` is `true` | Brightness that becomes pure white. Everything at or above it is clipped to white. Leave it at 1 unless you want the brightest parts, such as star cores, to saturate so that the rest of the image becomes brighter. This one is for the blue channel, with Each channel by itself. |
| Black point (red channel) | `black_point_red` | | real number from 0 to 1 | `0` | `channels_apart` is `false` | The black point of the red channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |
| Midtone (red channel) | `midtone_red` | | real number from 0.0001 to 0.9999 | `0.5` | `channels_apart` is `false` | The midtone of the red channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |
| White point (red channel) | `white_point_red` | Fine tuning | real number from 0 to 1 | `1` | `channels_apart` is `false` | The white point of the red channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |
| Black point (green channel) | `black_point_green` | | real number from 0 to 1 | `0` | `channels_apart` is `false` | The black point of the green channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |
| Midtone (green channel) | `midtone_green` | | real number from 0.0001 to 0.9999 | `0.5` | `channels_apart` is `false` | The midtone of the green channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |
| White point (green channel) | `white_point_green` | Fine tuning | real number from 0 to 1 | `1` | `channels_apart` is `false` | The white point of the green channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |
| Black point (blue channel) | `black_point_blue` | | real number from 0 to 1 | `0` | `channels_apart` is `false` | The black point of the blue channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |
| Midtone (blue channel) | `midtone_blue` | | real number from 0.0001 to 0.9999 | `0.5` | `channels_apart` is `false` | The midtone of the blue channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |
| White point (blue channel) | `white_point_blue` | Fine tuning | real number from 0 to 1 | `1` | `channels_apart` is `false` | The white point of the blue channel's own stretch, which acts on that channel before the stretch of all channels. With its own points at 0, 0.5 and 1, the defaults, the channel has no stretch of its own; an image of fewer than three channels has none, and neither does one with Each channel by itself on. |

<!-- END GENERATED PARAMETERS midtone_stretch -->

The black point must lie below the white point in every stretch the image uses: in that of all
channels, and on an image of three or more channels in the own stretch of each colour channel. With
`channels_apart` on, the points in the second row of the table below are checked instead, as far as
the image has the channels. Otherwise the process refuses to run and names the two values.

`channels_apart` changes what the first three parameters mean:

| `channels_apart` | Stretch of all channels | Red | Green | Blue | Further channels |
|---|---|---|---|---|---|
| `false` | `black_point`, `midtone`, `white_point` | first its own (`…_red`) | first its own (`…_green`) | first its own (`…_blue`) | the stretch of all channels only |
| `true` | none | `black_point`, `midtone`, `white_point` | `green_…` | `blue_…` | as red |

A mono image takes `black_point`, `midtone` and `white_point` in both cases.

## Method

1. If a colour channel has a stretch of its own, that stretch acts first, on this channel alone. The
   result is rounded to a 32-bit float. A channel whose own points are 0, 0.5 and 1 is left out of
   this step, and so is every channel of an image of fewer than three.

   Code: `engine/src/processes/midtone_stretch.cpp`, functions `own_transfers` and
   `apply_own_then_all`.

2. The stretch of all channels acts on every channel: samples are spread from black point to white
   point, clipped, and put through the curve. With `channels_apart` on, step 1 is left out and each
   channel gets the points of the table above.

   Code: `engine/src/processes/midtone_stretch.cpp`, function `transfers_for`;
   `engine/src/processes/midtone_transfer.h`, function `apply_transfers`.

Step 2 always runs. With its default settings it only clips samples below 0 or above 1.

## Mathematics

The curve with its black and white point is the [midtone transfer](../methods/midtone-transfer.md),
in its section
[Black point, white point and curve](../methods/midtone-transfer.md#black-point-white-point-and-curve)
[S1]. The parameters are its symbols:

| Symbol | Meaning |
|---|---|
| $b$ | black point: `black_point`, and `black_point_red`, `green_black_point` and so on for a single channel |
| $m$ | midtone: `midtone`, and `midtone_red`, `green_midtone` and so on |
| $w$ | white point: `white_point`, and `white_point_red`, `green_white_point` and so on |
| $T$ | the midtone transfer with the points $b$, $m$ and $w$ of all channels |
| $T_c$ | the midtone transfer with the own points of channel $c$ |
| $v$, $v'$ | a sample before and after the process |

The sample that becomes middle grey is $b + m(w - b)$. For a channel $c$ with a stretch of its own
the two transfers follow each other, each rounded to a 32-bit float:

$$
v' = T\left(T_c(v)\right)
$$

Code: `engine/src/processes/midtone_stretch.cpp`, function `apply_own_then_all`.
Starbench's choice: the single channels come before all channels, as in [Curves](curves.md). On the
CPU, one step gives bit for bit what two steps give, the first with the points of the single
channels and the second with those of all channels.

For every other channel, $v' = T(v)$.

## Edge cases, NaN and colour

- NaN: stays NaN. Minus infinity becomes 0 and plus infinity becomes 1.
- Values outside 0 to 1: are clipped, also with the default settings. An image kept in data numbers
  (more than half of the finite samples of a channel above 1) is refused with a message. As an
  adjustment layer the process takes what lies below it as it is, and clips it.
- Colour, alpha and further channels: every channel is stretched with the same points unless you
  give a channel its own. Channels after the third are stretched as well; they have no stretch of
  their own.
- Selection and mask: a selection mixes the stretched sample with the old one by its weight, and a
  pixel outside it keeps its bits. With Layer › Edit Mask the process stretches the mask of the
  layer.

## GPU

<!-- BEGIN GENERATED GPU midtone_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU midtone_stretch -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when
the GPU device. Histogram Stretch has no fast variant, so previews and kept
steps on a GPU device both use the reference path.

When a channel has a stretch of its own, the CPU computes step 1 also with a GPU device chosen, and
the device computes step 2. If both ran on the device, the error of the first would be multiplied by
the slope of the second curve and could exceed the bound.

The bound is that of one midtone transfer in 32-bit floating point; see
[Accuracy](../methods/midtone-transfer.md#accuracy) on the method page.
`tests/midtone_transfer_gpu_test.cpp` checks it.

## From the command line and Python

- `starbench-cli apply midtone_stretch input.xisf output.xisf --black-point 0.001 --midtone 0.01`;
  see [Command line](../cli.md). A display function stored in the input is left out of the output,
  because it would brighten the result a second time.
- `starbench.midtone_stretch(image, black_point=0.001, midtone=0.01)`; see [Python](../python.md).
  The image is changed in place.

## Sources

- [S1] Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
  (MTF)", equations 1 and 2, <https://siril.readthedocs.io/en/stable/processing/stretching.html>.
  Used for: the curve with black and white point.

## See also

- [Midtone transfer](../methods/midtone-transfer.md), the curve and its accuracy
- [Auto Stretch](auto_stretch.md), the same curve with points found from the image
- [Generalised Hyperbolic Stretch](generalised_hyperbolic_stretch.md), a curve that can protect
  shadows and highlights
- [Curves](curves.md), for the fine work after the stretch
- [Display Stretch](../procedures/display_stretch.md), to see a linear image without changing it
