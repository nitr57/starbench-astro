<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Histogram Stretch

This page holds text moved from the former documentation and is not rewritten yet.

`midtone_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 648-694 segment 1 -->

Histogram Stretch and Generalised Hyperbolic Stretch have targets as well, in a row of buttons
below their histogram: RGB, the stretch of every channel alike, and R, G and B, a stretch of the
red, green or blue channel's own, which acts before the stretch of every channel, as the single
channels' curves come before RGB in Curves (the inverse of the hyperbolic stretch undoes both in
the reverse order). The handles, the rows and the histogram are those of the target you edit, the
other changed stretches are drawn pale, Reset Stretch and Reset All Stretches set them back, and
one Apply applies them all; on a grey image the single channels' stretches are kept but not
applied. Settings made with Each channel by itself, the earlier way of giving Histogram Stretch's
channels their own points, keep their meaning.

## Parameters

<!-- BEGIN GENERATED PARAMETERS midtone_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Black point | `black_point` | | real number from 0 to 1 | `0` | | Brightness that becomes pure black. Everything at or below it is clipped to black. Set it just below the darkest part of the sky background, not into it, or faint detail is lost. 0 keeps all dark values. |
| Midtone | `midtone` | | real number from 0.0001 to 0.9999 | `0.5` | | The fraction of the way from the black point to the white point that becomes middle grey. Values below 0.5 brighten the midtones, values above 0.5 darken them, and 0.5 leaves them unchanged. A linear image straight from stacking typically needs a value between about 0.001 and 0.05 to show faint nebulosity. Black and white do not move. |
| White point | `white_point` | Fine tuning | real number from 0 to 1 | `1` | | Brightness that becomes pure white. Everything at or above it is clipped to white. Leave it at 1 unless you want the brightest parts, such as star cores, to saturate so that the rest of the image becomes brighter. |
| Each channel by itself | `channels_apart` | Fine tuning | `true` or `false` | `false` | | The earlier way of giving each channel its own points, kept so that settings stored with it keep their meaning. Off: Black point, Midtone and White point are those of all channels, after the single channels' own stretches. On: those three are the red channel's, green and blue each have their own below, further channels take the red channel's and a mono image uses the red channel's; the single channels' own stretches are not used. |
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

## Method

<!-- MOVED FROM docs/architecture.md 332-348 -->

  - `midtone_stretch`, `auto_stretch` and `arcsinh_stretch`: stretches of a linear image (see the
    processes on a GPU device below).
  - `midtone_stretch` and `generalised_hyperbolic_stretch` have, besides the stretch of all
    channels, one of red, green and blue each (`StretchTarget`, `starbench/stretch_curve.h`):
    the parameters of all channels again with `_red`, `_green` and `_blue` appended
    (`processes/stretch_targets.h`). As in `curves`, the single channels act first, each on its
    channel, and the stretch of all channels on their float result;
    `generalised_hyperbolic_stretch` with Inverse applies the inverse of the whole step, that of
    all channels first. A single channel at its defaults (points 0, 0.5 and 1; stretch factor 0
    with a curve other than linear) is skipped, so that sets without the new parameters (history
    steps, icons, commands and scripts that name none) give what they gave, bit for bit; an image
    of fewer than three channels takes none, and its further channels only that of all
    channels. Keep colour belongs to the stretch of all channels. `channels_apart` with
    `green_*` and `blue_*`, the earlier way of giving the midtone stretch's channels their own
    points, keeps its identifiers and its computation; while it is on the single channels'
    stretches are not used. On a GPU device the midtone stretch computes the single channels on
    the CPU and the stretch of all channels with its kernel, within the kernel's tolerance.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU midtone_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU midtone_stretch -->

## From the command line and Python

## Sources

## See also
