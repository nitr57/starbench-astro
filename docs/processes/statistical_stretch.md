<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Statistical Stretch

This page holds text moved from the former documentation and is not rewritten yet.

`statistical_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS statistical_stretch -->

| Parameter | Identifier | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|
| Background target | `background_target` | real number from 0.001 to 0.99 | `0.25` | | Brightness the sky background should have after the stretch, from 0 (black) to 1 (white). Around 0.25 shows faint detail well; lower values give a darker picture with more contrast, higher values bring out the faintest parts together with their noise. |
| Shadow clipping | `shadow_clipping` | real number from 0.5 to 10 sigma | `5` sigma | | How far below the sky the black point lies, in noise widths: standard deviations of the sky's noise, measured on the darker half of the samples above 0. Smaller values clip more of the noise to black and give a darker, harder background; larger values give a softer one. At 5 next to nothing of plain noise is clipped. The black point never goes below the darkest sample above 0. Statistical Stretch of Seti Astro Suite Pro counts in a narrower width: its value times 0.59 gives the value here (its 5 is about 3). |
| Channels | `channels` | one of `each`, `linked`, `luminance` | `each` | | How the channels of a colour image are stretched. Makes no difference for mono images.<br>`each` (Each on its own): Every channel gets its own black point and curve, so the background becomes neutral grey.<br>`linked` (Linked): All channels get the same black point and curve, so the colour balance stays, including a colour cast of the background.<br>`luminance` (Luminance): The brightness of each pixel is stretched and its colour channels are multiplied by one factor, which keeps the colours of the linear image. |
| Colour keeping | `colour_keeping` | real number from 0 to 1 | `0.6` | `channels` is `luminance` | With Channels set to Luminance: how much of the result keeps the colours of the linear image. 1 takes the luminance stretch alone, which gives the strongest colour; 0 takes the linked stretch; values between mix the two. |

<!-- END GENERATED PARAMETERS statistical_stretch -->

## Method

<!-- MOVED AND REWORDED FROM docs/architecture.md 474-508; 509-524 segments 1, 3 reworded, 5 reworded -->

  - `statistical_stretch`: a first stretch of a linear image from the statistics of its sky,
    after Statistical Stretch of Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
    https://github.com/setiastro/setiastrosuitepro, `stat_stretch.py` and
    `imageops/stretch.py`, read in version 2.2.3; written anew, no code taken). Per plane the
    finite samples above 0 give the sky m (their median), the noise width w = 1.4826 (m - q), q
    the median of those at or below m (as `arcsinh_stretch` measures the sky), and the darkest
    v; the black point is b = max(v, m - k w) (0 where w = 0; Shadow clipping k, default 5,
    0.5 to 10), and the midtone transfer
    function with white point 1 brings (m - b) / (1 - b) to the target (`midtone_for`). Channels:
    each on its own (default), linked (lowest black point, mean of the medians, Auto Stretch's
    rule), or luminance: the BT.709 luminance Y, rounded to float, is measured and stretched the
    same way, each of R, G, B multiplied by f(Y) / Y, kept at 0 or above, the pixel divided by
    its largest channel where that passes 1, and the result mixed with the linked stretch by
    Colour keeping (0.6); pixels with a sample that is not finite, channels after the third and
    images of fewer than three channels take the linked stretch. Unlike `auto_stretch` the sky
    is always brought to the target, also downwards (with a message); every black point and
    midtone found is reported, with what the black point clips: the finite samples above 0 at
    or below it, which become black, as a count and a share of the finite samples above 0 (per
    channel each on its own, over all channels linked, and in the luminance mode for the linked
    stretch and, over the pixels, for the luminance). Samples at or below 0 are black already
    and do not count; where the black point stops at the darkest sample, that sample is
    clipped. The counts are also the process's findings (`BlackPointClipping`,
    `starbench/stretch_curve.h`), which `statistical_stretch_clipping` gives without applying
    it: the process window shows them in a row "Clipped to black" below Shadow clipping before
    Apply, each black point's count with its share, measured in the background on the target
    pixels or mask. Changes to the settings or input cancel the measurement
    (`app/src/black_point_line.h`). A window bound to an adjustment layer measures what it receives
    (`Document::adjustment_input`, obtained by `app/src/layer_input.h`), again only when that
    changes; `apply_process` of the MCP server returns
    them as `black_points`, Python as `starbench.statistical_stretch_clipping`, and the command
    line prints the messages. No caution is given for a large share, which follows from the
    setting the user chose and is shown beforehand. At the default, about 3 in 10 million
    samples of normally distributed noise lie below the black point. Each channel and the
    linked mode run on a GPU device through the kernel of `midtone_transfer.comp`, the
    luminance mode on the CPU (the measurement dominates;
    a kernel would have to repeat the factor and the mix in emulated 64-bit arithmetic). Options to
    divide by the maximum, to add a fixed S-shaped curve and to compress the highlights with
    a Hermite knee are left out, as Histogram Stretch (white point), Curves and Dynamic Range
    Compression do those jobs. Each black point has its own count, of the samples above 0.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU statistical_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU statistical_stretch -->

## From the command line and Python

## Sources

## See also
