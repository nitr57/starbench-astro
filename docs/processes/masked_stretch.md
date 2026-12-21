<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Masked Stretch

This page holds text moved from the former documentation and is not rewritten yet.

`masked_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS masked_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Background target | `background_target` | | real number from 0.001 to 0.99 | `0.125` | | Value of the sky's median after the last step, from 0 (black) to 1 (white); 0.125 by default. A higher target shows fainter outer structure, at the price of a brighter and noisier sky. |
| Steps | `steps` | | whole number from 1 to 1000 | `100` | | Into how many weighted parts the stretch is split, 1 to 1000; 100 by default. More parts hold the stars back more evenly and take proportionally longer. With one part, or two on a very dark sky, the curve can turn downwards so that a brighter part of a star ends darker than a fainter one; from three on it cannot. |
| Clipped to black | `clipped_to_black` | Fine tuning | real number from 0 to 1 % | `0.05` % | | At 0 the black point is the darkest sample, so that one dead pixel can decide it. Above 0, that percentage of all samples, the darkest ones, is set to 0 instead (up to 1 %; 0.05 % by default), which puts the black point a little under the sky. |
| Protect by | `protect_by` | Fine tuning | one of `mean`, `brightest` | `mean` | | Which value of a pixel decides how much of each step it takes. It makes no difference for mono images.<br>`mean` (Mean of the channels): The average of the channels. Stars end a little brighter than with Brightest channel.<br>`brightest` (Brightest channel): Use the maximum of R, G and B. A single bright channel then protects all three, preserving the colour of vivid stars. |
| Measured on | `background_area` | Background | one of `whole`, `rectangle` | `whole` | | Which pixels the sky's median is taken from. Choose Rectangle when a large object would raise the median of the whole image.<br>`whole` (Whole image): All pixels.<br>`rectangle` (Rectangle): The pixels inside Left, Top, Width and Height. |
| Left | `area_left` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Column where the rectangle starts, counted from 0 at the left edge of the image. Only for Measured on Rectangle. |
| Top | `area_top` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | Row where the rectangle starts, counted from 0 at the top edge of the image. Only for Measured on Rectangle. |
| Width | `area_width` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many columns the rectangle spans; 0 takes every column up to the right edge. Only for Measured on Rectangle. |
| Height | `area_height` | Background | whole number from 0 to 1000000 px | `0` px | `background_area` is `rectangle` | How many rows the rectangle spans; 0 takes every row down to the bottom edge. Only for Measured on Rectangle. |
| Floor | `background_floor` | Background | real number from 0 to 0.5 | `0` | | Samples of the measured area at or under this value do not count as sky, for instance the zero borders that registration leaves. From 0 to 0.5; 0 by default. |
| Ceiling | `background_ceiling` | Background | real number from 0.0001 to 1 | `0.05` | | Samples of the measured area above this value do not count as sky, up to 1. The default 0.05 leaves out the stars and bright nebulosity of a linear image; under a bright sky raise it (the process asks for that when it finds the sky above it). |

<!-- END GENERATED PARAMETERS masked_stretch -->

## Method

<!-- MOVED FROM docs/architecture.md 371-372; 373-384 segment 1; 385-458 -->

  - `masked_stretch`: each pass towards the requested sky level uses the current pixel
    brightness to limit the midtone correction. The effect is strongest on the faint sky,
    while bright stellar cores change little.     The midtone transfer function is
    f(x) = ((m - 1) x) / ((2m - 1) x - m) of `processes/midtone_transfer.h`, as described in the
    Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
    (MTF)". The method:
    1. Black point b: the sample at rank floor(share * count) of all finite samples of all
       channels, at least 0 (Clipped to black, 0.05 % by default); every sample becomes
       x = (v - b) / (1 - b), limited to 0..1.
    2. Background: per channel, the exact median of the samples of the background area (the whole
       image, or a rectangle of it with Left, Top, Width and Height, 0 reaching the edge) above
       Floor (0) and at or below Ceiling (0.05), spread as in 1.
    3. One midtone m for all steps, found by bisection so that Steps steps (100, 1 to 1000) take a
       pixel at the background levels to a mean of Background target (0.125, 0.001 to 0.99).
    4. Steps: at every pixel, the protection k is the mean of its channels or, with Protect by
       Brightest channel, the largest; every channel x becomes t + k (x - t) with t = f(x). Every
       channel goes through the same steps, so colours are kept.

    Documented are the iterated masked transfer functions, the point operation, the parameters
    and their defaults, the black point by fraction, the background between limits, one midtones
    balance for all steps and the mix by the pixel's brightness. Reconstructed (written so that
    it agrees with all of that, and kept in small functions of `processes/masked_stretch.h` so
    that it can be changed): the mix as t + k (x - t) with k taken before the step, the rank of
    the black point, the target for a colour image as the mean of the channels' backgrounds, the
    lower limit exclusive and the upper inclusive, and the bisection. The announcement says that
    the tool computes the curves of its steps otherwise than the earlier script, not how. An image
    stretched before is left as it is, with a message: its background is at or above the target,
    or its background area has no sample between the limits but brighter ones whose median (the
    mean over the channels) lies at or above the target (so that applying the process twice, or
    as an adjustment layer above a stretch, does no harm). An area without
    any sample above Floor, a background at the black point, or a target the steps cannot reach
    is refused. So is a channel whose sky lies above Ceiling: fewer than half of the area's
    samples above Floor lie at or below it, and those are the faint end of the sky's noise (fewer
    than 5 %, or their median nearer Ceiling than 1.35 times its distance from their lower
    quartile; for normally distributed noise that ratio is 1.08 to 1.27 with Ceiling 0.5 to 4
    noise widths below the sky, and a sky of its own below Ceiling gives 2 or more), or none
    does, while another channel has a background between the limits or the sky lies below the
    target (a linear sky above Ceiling with little noise, which was once taken for a stretched
    one and left unchanged). The message
    names the measured sky, the share and Ceiling, and suggests twice the sky. The public
    descriptions leave open whether the limits apply before or after the black point. After it,
    they would catch a flat sky above Ceiling, but not one whose black point is 0 (borders) or
    far below it (a gradient), and the result would not show it; Starbench applies them to the
    image as it is and says so where they miss the sky. Each pixel goes
    through its steps in double precision on
    its own and is rounded once, so the result does not depend on the threads; NaN stays NaN and
    takes no part in a pixel's protection. The CPU computes several pixels side by side in the
    vector extensions of GCC and Clang (`processes/masked_steps_lanes.h`: two doubles per register
    on every x86-64 and AArch64 processor, on x86-64 also AVX2 and AVX-512F in files of their own
    compiled for them and chosen at run time, the build's instruction set unchanged), with the
    same operations in the same order as for one pixel, so with the same bits; the scalar steps
    stay the reference, and a test compares every path with them.
    On a GPU device the statistics and the midtone come
    from the CPU (the medians without the MAD, which the process does not use, and the counts on
    all threads) and a kernel makes the steps, bit for bit (images with more than four channels
    run on the CPU): `masked_stretch.comp`, in either way of the prelude's 64-bit arithmetic
    (see "Exact kernels in two ways" below; the mean of three channels is corrected from a
    product with 1/3). It runs on tiles of a fixed size and splits the steps of a tile over
    several kernel runs that keep the doubles in the tile's scratch planes, so that a large
    device stays busy and a run stays short with many steps. The program computes its
    previews and steps on a GPU device with the fast variant `masked_stretch_fast.comp` instead
    (see "Fast variants" below): the same measurements on the CPU, the steps in 32-bit floats,
    which divide and add the change to whichever of x and 1 - x is smaller so that nothing
    cancels, with a bound on the error carried through the steps per pixel; a pixel whose bound
    passes 8e-5 (subnormal samples just above the black point, for instance) is computed again
    on the CPU, so every sample lies within the declared 1e-4 of the exact result, about 6.5
    levels of 16-bit data. A one-channel image whose samples take few distinct values (8-bit and
    16-bit data) is computed on the CPU from a table of those values (`masked_steps_table.h`),
    exactly, on every path; the table is decided on a sample of the image, and floating-point
    images, almost all of whose values are distinct, keep the steps per pixel. The
    process measures the whole image, so it is not pointwise, and it can be an adjustment layer.
    With 100 steps a star of peak 0.9 ends at 0.93 instead of 1.0 after one midtone stretch to
    the same background, and its width at half maximum is about a tenth smaller. A single strong
    step (or two on a very dark background) makes the curve fall over part of the range, so that
    a star's brighter ring ends darker than its fainter one; from three steps on it rises
    everywhere.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU masked_stretch -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU masked_stretch -->

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 373-384 segments 2, 3 reworded -->

The public sources include the announcement of
    the tool MaskedStretch of
    PixInsight 1.8.1 by Juan Conejero (Pleiades Astrophoto), thread "New MaskedStretch Tool" of
    the PixInsight Forum, 23 January 2014,
    https://pixinsight.com/forum/index.php?threads/new-maskedstretch-tool.6420/ (weaker midtone
    transfer functions one after another, each masked with the result of the previous one, a
    point operation, up to a target background, which a region of interest may measure);
    V. Peris, "Dynamic Range and Local Contrast", tutorial, Pleiades Astrophoto,
    https://pixinsight.com/tutorials/NGC7023-HDR/ (masked histogram transformations repeated up
    to a chosen mean background). [C. van den Berge, CEDIC 2017, slide 30][cedic-masked]
    shows target, iteration count, mask type and limits.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15156 -->

[cedic-masked]: https://www.cedic.at/arc/c17/dwn/pub/CEDIC17_L04_Christian_vd_Berge.pdf#page=30

## See also
