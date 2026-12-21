<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# SCNR

This page holds text moved from the former documentation and is not rewritten yet.

`green_cast_removal` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS green_cast_removal -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Colour to remove | `colour` | | one of `green`, `red`, `blue` | `green` | The colour that is lowered; the other two set how far and stay as they are.<br>`green` (Green): Removes a green cast; red and blue set the level.<br>`red` (Red): Removes a red cast, such as one a narrowband blend leaves; green and blue set the level.<br>`blue` (Blue): Removes a blue cast; red and green set the level. |
| Amount | `amount` | | real number from 0 to 1 | `1` | How much of the colour cast is removed: 1 all of it, 0.5 half, 0 none. |
| Protection method | `reference` | | one of `average`, `maximum`, `additive_mask`, `maximum_mask` | `average` | How much of the colour a pixel keeps, from its other two colours.<br>`average` (Average neutral): The colour may reach the mean of the other two. Removes more, also from yellow and cyan tints.<br>`maximum` (Maximum neutral): The colour may reach the larger of the other two. Removes only what is above both, so yellow and cyan stay.<br>`additive_mask` (Additive mask): Lowers the colour everywhere, the less the brighter the sum of the other two (up to 1). Strong on a dark noisy background.<br>`maximum_mask` (Maximum mask): Lowers the colour everywhere, the less the brighter the larger of the other two. Removes more than the additive mask. |
| Preserve lightness | `preserve_lightness` | | `true` or `false` | `true` | Gives each corrected pixel back the brightness that the removed colour took with it. |
| How lightness is kept | `keep_luminance` | Fine tuning | one of `lightness`, `shift`, `scale` | `lightness` | How Preserve lightness gives the brightness back; used only while it is on.<br>`lightness` (CIE lightness): The pixel gets back its CIE L\* and keeps the colour it has after the removal.<br>`shift` (Add grey): The same amount is added to all three colours: the luminance is kept and a neutral result stays neutral, a little less saturated.<br>`scale` (Scale channels): The three colours are multiplied by one factor: the luminance and the corrected colour are kept, but the other two may go above 1. |

<!-- END GENERATED PARAMETERS green_cast_removal -->

## Method

<!-- MOVED FROM docs/architecture.md 750-767 -->

  - `green_cast_removal`, shown as SCNR (subtractive chromatic noise reduction): lowers one
    channel c, green by default or red or blue, as far as the other two a and b allow, by an
    amount k. The neutral methods limit c to the mean or the larger of a and b,
    c' = c - k max(0, c - m), and leave every pixel below that level alone; the mask methods
    take a mask w from a + b or max(a, b), limited to 0 to 1, and lower c in every pixel,
    c' = c (1 - k) (1 - w) + w c, so that dark parts lose up to k of it and bright parts keep it.
    Preserve lightness (on by default) gives back the pixel's CIE L* with the a* and b* of the
    corrected pixel (samples as linear light in BT.709 primaries, the matrix and f of
    `channels/lightness.h`, the cube root from Newton steps so that the kernel repeats it), or,
    under Fine tuning, the BT.709 luminance by adding grey or by scaling the pixel. The
    identifier is that of the first version, Green Cast Removal, which stored settings name;
    their Keep luminance "off" is a former option that turns Preserve lightness off, so they
    give their results bit for bit.
    For CIE lightness the GPU uses three separately compiled kernels. The first lowers the
    channel and computes XYZ. The second evaluates f independently for the original Y and the
    three corrected coordinates. The last restores lightness and converts back to RGB. Each
    intermediate double is stored as two 32-bit words. Four scratch planes per channel bring
    the total from two planes to six, so the usual tile limit is divided by three.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU green_cast_removal -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU green_cast_removal -->

## From the command line and Python

## Sources

## See also
