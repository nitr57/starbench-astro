<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Colour Ranges

This page holds text moved from the former documentation and is not rewritten yet.

`colour_ranges` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Method

<!-- MOVED FROM docs/architecture.md 774-809 -->

  - `colour_ranges` (`processes/colour_ranges.{h,cpp,comp}`, `starbench/colour_ranges.h`): turns
    the hue and changes the saturation and lightness by ranges of hues, in saturation's colour
    space: the BT.709 luminance Y and the chroma plane a = R - (G + B)/2, b = (sqrt 3)/2 (G - B)
    (Gonzalez and Woods), whose angle is the hue (red 0, yellow 60, green 120, cyan 180, blue 240,
    magenta 300, as the hexcone of Smith 1978 at its primaries and secondaries). Eight fixed
    ranges, centred at 0, 30, 60, 120, 180, 240, 270 and 300 degrees with default widths 45, 30,
    45, 60, 60, 45, 30 and 45 (their sum 360), share the circle as a partition of unity: between
    two neighbours i and j the border lies halfway between their centres, moved by half of each
    one's width beyond its default and kept between the centres, at least 1 degree off each, so
    that a centre keeps the weight 1 for its own range at every width; the two cross-fade over a half
    width h of the mean of their softness halved, at most the room to either centre, by a
    smoothstep of (1 + tan(H - B)/tan h)/2, computed from the chroma vector as the ratio of its
    parts across and along the border's direction, so that the weights are a hue's two ranges'
    shares, add up to exactly 1 and need no angle. A hue between two ranges changed alike gets
    that change once, and 0/360 is no seam. The free range is saturation's hue range (centre
    the middle of Start to End, width their distance, falloff its softness), acting on top of
    the eight as a second step would: turns add, factors multiply. With P the protection (the
    shadow and highlight ramps of saturation times a smoothstep ramp of the hexcone chroma
    max - min over Protect colours below and Colour fade, so that grey sky noise keeps its
    hue; at or below the limit a pixel stays also without a fade, and a limit of 0 protects no
    colour whatever the fade), the pixel becomes f (Y + D(k R(phi) (a, b))): phi = P (sum w_i theta_i + w_f
    theta_f), k = (1 + P sum w_i s_i)(1 + P w_f s_f), f = (1 + P sum w_i l_i)(1 + P w_f l_f),
    R the rotation in the chroma plane (Haeberli 1993, hue rotation about the grey axis), D the
    map back to the channels with luminance 0 (Haeberli and Voorhies 1994). Keep within 0 to 1
    limits k as saturation does (k = 1 at the most for a turn alone); the lightness factor f
    scales the pixel afterwards and is never limited. The cosine and sine of the turns and the
    tangents of the borders come from a power series (Abramowitz and Stegun 4.3.65, 4.3.66) of
    basic operations, so that the kernel, in the emulated double precision of saturation, gives
    the CPU's bits (tolerance 0). Result: Weight of a range writes P times the weight of the
    range shown in every channel. With only the free range's saturation set and Protect colours
    below at 0 (Colour fade as it may be) the result equals saturation's with the same hue range
    bit for bit. Its window
    (`app/src/colour_ranges_panel.{h,cpp}`) shows above the settings a hue strip (the weight of
    the range edited, the hues before and after), a button per range, underlined where it is
    changed, Pick on Image and the resets; the settings show the section of the range edited
    only.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU colour_ranges -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU colour_ranges -->

## From the command line and Python

## Sources

## See also
