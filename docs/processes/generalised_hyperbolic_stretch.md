<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Generalised Hyperbolic Stretch

This page holds text moved from the former documentation and is not rewritten yet.

`generalised_hyperbolic_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Method

<!-- MOVED FROM docs/architecture.md 712-733 -->

  - `generalised_hyperbolic_stretch`: the generalised hyperbolic stretch of D. Payne and M.
    Cranfield (the documentation of Generalized Hyperbolic Stretch 3.0.4, 2023, section 5,
    "Transformation equations"), with the stretch factor given as s = ln(D + 1), the local
    intensity b, the symmetry point SP where the slope is greatest, and the shadow and highlight
    protection LP and HP beyond which the curve continues as a straight line. The curve
    (`processes/hyperbolic_curve.h`) is evaluated in double precision through log1p and expm1 of
    ratios that tend to their limits, so that it joins without a special case at b = 0 (an
    exponential) and b = -1 (a logarithm); it is normalised so that 0 and 1 stay. The choice
    `curve` puts another base function of the same documentation into the same construction
    (mirrored at SP, straight beyond LP and HP, normalised): the midtone transfer function
    (2D + 1) t / (1 + 2D t), arcsinh asinh(D t) and the power law 1 - (1 - t)^(1 + D), each
    with the slope at SP that the documentation gives it (D, 2D + 1, D, 1 + D), so the same
    stretch factor stretches them differently; the local intensity belongs to the generalised
    hyperbolic curve alone. The linear curve is a black point BP alone, (x - BP) / (1 - BP) and
    at least 0, without the other parameters (`processes/hyperbolic_mapping.h` chooses). Per
    channel, or on the mean of the channels with the pixel scaled (desaturated towards grey
    only where a channel would go above white); with Inverse the curve's closed-form inverse,
    which undoes a stretch with the same values (what the linear curve clipped to black does not
    come back). The points SP, LP, HP and BP have seven decimals. The defaults (generalised
    hyperbolic, s = 0) leave the image unchanged bit for bit.
    `starbench/stretch_curve.h` gives the curves of this process, of `midtone_stretch` and of
    `arcsinh_stretch` for a list of values, as the editor of the graphical program draws them.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU generalised_hyperbolic_stretch -->

The process runs on the CPU only.

<!-- END GENERATED GPU generalised_hyperbolic_stretch -->

## From the command line and Python

## Sources

## See also
