<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Curves

This page holds text moved from the former documentation and is not rewritten yet.

`curves` · Menu: Tone · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 597-636 -->

Curves are edited in a plot over the histogram of the image: click to add a point and drag it,
double-click or Delete to remove one, or use the keyboard (arrow keys, with Shift in fine steps)
and the number fields below; with Pointer on, the samples under the pointer in the image are
marked on the curve. Each of twelve targets keeps a curve of its own, and the row of buttons
below the plot chooses the one you edit: under Channels RGB (every channel alike; the one channel
of a grey image) and R, G or B alone for the colour balance of the shadows or the highlights;
under Brightness the luminance or the CIE lightness L* with the colour kept; under Colour the CIE
axes a* (green to red) and b* (blue to yellow), whose middle is grey, and, with the lightness
kept, the chroma c* (how colourful a pixel looks, one scale for every colour), the relative
chroma c*% (the chroma as a share of the most its lightness and hue allow, which fills colours of
every hue evenly up to their limit and keeps the CIE hue), and the hue H and saturation S of HSV.
A line under a button marks a changed curve, the other changed curves are drawn pale behind the
one you edit, Reset Curve and Reset All Curves set them back, and one Apply applies them all in
one step, in a fixed order (the channels, RGB, the luminance, L*, a*, b*, c*, c*%, H, S). The
histogram behind the curve shows the quantity of the target as the curves before it leave the
image, and a strip of colours along the axes helps to read the hue, a* and b*; on a grey image
the targets of colour and the single channels are kept but not applied. Curve shape joins the
points of all curves alike: Akima's gently bending curve, the default, which may go slightly
beyond the points; a monotone curve that never does; the smoother cubic spline, which swings
furthest; or straight lines. Settings stored without a curve shape keep the monotone curve they
were made with; commands and scripts that name none get Akima. Range limits all curves to a range
of tones: drag the two small handles below the plot to the lower and the upper limit (with Shift
to set the softness) or type the numbers in the section Range. By default the curves fade out
beyond the limits. Inward softness keeps both transitions inside the chosen range, each up to
half its width. The plot dims where the curves act less. Gaussian blur smooths the automatic
mask across neighbouring pixels before inversion and brush edits. Set the radius to 0 to turn
it off. Limit by chooses which value to measure, initially luminance. For example, you can
apply a saturation curve just to the bright parts. Invert Range reverses the mask. Show Range
tints the pixels the curves leave alone. Reset Range clears the automatic limits and blur.

In Curves, open Range and turn on Mask Brush to paint on the preview. Add includes areas,
Remove protects them, and Eraser restores the automatic range underneath. With the full
range, every pixel starts included. Choose size in image pixels, hardness, opacity and flow.
Use [ and ] (Ö and # on a German keyboard) to change size. Hold Shift with those keys to
change hardness. Alt+drag with the left or right mouse button changes size horizontally or hardness
vertically. Ctrl+Alt+drag also works. Escape restores the settings from before the drag.
Switch Show Range off to see the effect of the curves. A blurred or painted mask uses a
full-resolution preview to keep the radius and strokes in image pixels. Changing or resetting
the limits keeps the strokes. Undo, Redo and Clear affect only the brush edits for this image.
Escape cancels a stroke. Apply uses the same mask. Process icons omit image-specific strokes.

## Parameters

<!-- BEGIN GENERATED PARAMETERS curves -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| RGB, every channel alike | `points` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of RGB: every colour channel passes through it alike (the one channel of a grey image); a contrast curve also makes colours stronger. A point above the straight line brightens, one below it darkens. With Acts on naming another target, the curve of that target. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Red channel | `points_red` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the red channel alone; green and blue stay as they are. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Green channel | `points_green` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the green channel alone; red and blue stay as they are. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Blue channel | `points_blue` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the blue channel alone; red and green stay as they are. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Luminance, keep colour | `points_luminance` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the luminance of each pixel; its channels are scaled together, so hue and saturation stay where no channel would go above white. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Lightness (CIE L\*), keep colour | `points_lightness` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the CIE lightness L\* of each pixel (L\* / 100 on both axes), brightness on a scale even to the eye; its colour, a\* and b\*, stays where no channel would leave 0 to 1. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| a\* (CIE), green to red | `points_lab_a` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the CIE a\* of each pixel, from green (left) to red (right), as 0.5 + a\* / 256 on both axes with grey at 0.5: lifting the middle warms greys towards red, lowering it turns them green. Lightness and b\* stay; a colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| b\* (CIE), blue to yellow | `points_lab_b` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the CIE b\* of each pixel, from blue (left) to yellow (right), as 0.5 + b\* / 256 on both axes with grey at 0.5: lifting the middle turns greys yellow, lowering it blue. Lightness and a\* stay; a colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Chroma (CIE C\*), keep lightness | `points_chroma` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of how colourful each pixel looks, its CIE chroma C\* (C\* / 200 on both axes, 0 for grey), applied after a\* and b\*: above the straight line colours become stronger. Lightness and hue stay; a colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Relative chroma (CIE), keep lightness and hue | `points_relative_chroma` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of how much of its possible colour each pixel has: its CIE chroma as a share of the most a colour of its lightness and hue can have within 0 to 1 (0 grey, 1 the purest such colour), applied after Chroma. Unlike Saturation it keeps the CIE hue as well as the lightness and cannot take a colour out of range; unlike Chroma it measures every colour against its own limit, so that a boost brings pale colours of every hue and lightness evenly towards their purest. Take Chroma for an even change of colour strength, this to fill colours up to their limit, Saturation for the HSV saturation of other programs. Near black little colour fits, so dark pixels count as fairly colourful here too, less than for Saturation. A colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Hue (HSV), keep lightness | `points_hue` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the hue of HSV (H / 360 on both axes: 0 and 1 red, 1/3 green, 2/3 blue): a point above the straight line turns that hue towards the next round the circle. Saturation stays and the pixel keeps its CIE lightness; greys stay. Keep both ends of the curve at the same height, or hues next to red jump. A colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Saturation (HSV), keep lightness | `points_saturation` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the saturation of HSV, how far a pixel is from grey relative to its brightest channel (0 grey, 1 a colour with a channel at 0), applied after Hue; hue stays and the pixel keeps its CIE lightness. Dark pixels count as saturated with little colour, so that it also strengthens colour noise in dark parts. A colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Curve shape | `interpolation` | | one of `monotone`, `akima`, `spline`, `linear` | `akima` | How the curves run between their points, one shape for all: Akima (the default), bending smoothly through every point and going slightly beyond the points next to a peak or a valley; monotone, never beyond them; a cubic spline, the smoothest, which swings furthest beyond them; or straight lines from point to point. Settings stored without a curve shape keep Monotone.<br>`monotone` (Monotone): Never goes beyond the points: between two points the curve only rises, only falls or stays level. At a point higher or lower than both its neighbours it turns sharply.<br>`akima` (Akima): The default: bends smoothly through every point (Akima's interpolation) and may go a little above a peak or below a valley next to it; it never goes below 0 or above 1.<br>`spline` (Cubic spline): The smoothest curve through the points (the natural cubic spline): it bends without any kink and swings furthest beyond the points, most where they lie close together; it never goes below 0 or above 1.<br>`linear` (Linear): Straight lines from point to point, with a corner at each point. |
| Acts on | `acts_on` | | one of `each_channel`, `red`, `green`, `blue`, `luminance`, `lightness`, `lab_a`, `lab_b`, `chroma`, `hue`, `saturation`, `relative_chroma` | `each_channel` | The target whose curve points gives: RGB unless given. Every target has a list of its own (points for RGB, points_red to points_saturation for the others), and one step applies all that are not the straight line. Settings written before the targets had lists of their own name one curve this way, such as Acts on Chroma with points; with another target than RGB named here, RGB keeps the straight line and that target's own list must stay the straight line.<br>`each_channel` (RGB): points is the curve of RGB: every channel passes through it alike.<br>`red` (Red): points is the curve of the red channel; points_red stays straight.<br>`green` (Green): points is the curve of the green channel; points_green stays straight.<br>`blue` (Blue): points is the curve of the blue channel; points_blue stays straight.<br>`luminance` (Luminance, keep colour): points is the curve of the luminance; points_luminance stays straight.<br>`lightness` (Lightness, keep colour): points is the curve of the CIE lightness L\*; points_lightness stays straight.<br>`lab_a` (a\*, green to red): points is the curve of the CIE a\*; points_lab_a stays straight.<br>`lab_b` (b\*, blue to yellow): points is the curve of the CIE b\*; points_lab_b stays straight.<br>`chroma` (Chroma, keep lightness): points is the curve of the CIE chroma; points_chroma stays straight.<br>`hue` (Hue, keep lightness): points is the curve of the hue of HSV; points_hue stays straight.<br>`saturation` (Saturation, keep lightness): points is the curve of the saturation of HSV; points_saturation stays straight.<br>`relative_chroma` (Relative chroma, keep lightness and hue): points is the curve of the relative chroma; points_relative_chroma stays straight. |
| Lower limit | `range_lower` | Range | real number from 0 to 1 | `0` | Lower end of the tonal range on the horizontal axis. Raise it to protect the shadows. |
| Upper limit | `range_upper` | Range | real number from 0 to 1 | `1` | Upper end of the tonal range. Lower it to protect bright areas such as star cores. |
| Softness | `range_softness` | Range | real number from 0 to 0.5 | `0.1` | Width of the tonal transition at each limit. 0 gives a hard edge. |
| Inward softness | `range_inward` | Range | `true` or `false` | `false` | Fade inside the limits instead of extending the range. Each transition covers at most half the range. |
| Gaussian blur | `range_blur` | Range | real number from 0 to 50 px | `0` px | Smooth the range mask in the image before brush edits. Gaussian radius in pixels, 0 to switch off or at least 0.3. |
| Limit by | `range_source` | Range | one of `luminance`, `lightness`, `red`, `green`, `blue`, `maximum`, `minimum`, `saturation` | `luminance` | The value of each pixel that the limits apply to, measured before the curves, one value for the whole pixel: the luminance by default, which for a grey pixel is its value on the curve's horizontal axis. It need not be what a curve acts on: a curve of Hue or Saturation limited by the lightness changes the colours of the bright or the dark parts alone. The same choices as Range Selection's Select by, measured on the samples as they are. A grey image has one value per pixel, which every choice takes, except Saturation (0 for grey).<br>`luminance` (Luminance): The brightness of the pixel: red, green and blue weighted as the eye sees them.<br>`lightness` (Lightness): The CIE lightness L\* of the pixel, from 0 for black to 1 for white: brightness on a scale even to the eye.<br>`red` (Red): The red channel.<br>`green` (Green): The green channel.<br>`blue` (Blue): The blue channel.<br>`maximum` (Brightest channel): The largest of red, green and blue: a saturated colour counts as bright as its strongest channel.<br>`minimum` (Darkest channel): The smallest of red, green and blue.<br>`saturation` (Saturation): How coloured the pixel is: 0 for grey, 1 for a pure colour ((largest - smallest) / largest of red, green and blue). |
| Invert Range | `range_invert` | Range | `true` or `false` | `false` | Reverses the range mask after blurring and before brush edits. |
| Mask brush | `mask_strokes` | Range | text of at most 4194304 bytes that the program fills in; the window has no field for it | empty | Local corrections painted on the automatic mask in image coordinates. |

<!-- END GENERATED PARAMETERS curves -->

## Method

<!-- MOVED AND REWORDED FROM docs/architecture.md 846-867; 868-871 segments 1, 2 reworded, 3, 4 reworded, 5; 872-931; 932-934 segments 1, 2 reworded -->

  - `curves`: maps brightness through piecewise cubics through 2 to 16 points, level beyond the
    first and last point and continued with slope 1 outside 0 to 1. Each of twelve targets has a
    point list of its own (`points` for RGB, `points_red` to `points_saturation`, each with its
    `stage`), and a step applies every list that is not the straight line in a fixed order: red,
    green and blue, RGB, luminance, L*, a*, b*, chroma, relative chroma, hue, saturation. Each
    curve acts on the float result of the ones before with the function of a step of that curve
    alone, so a step of several curves equals the single steps in that order bit for bit, and
    one curve gives what it always gave; the conversions of one colour model are not shared
    between curves, which would skip that rounding. `acts_on`, from before the targets had lists
    of their own, names the target `points` gives the curve of (RGB unless given), so stored
    sets keep their meaning; with another target named, that target's own list must stay the
    straight line. The window always writes `acts_on` as RGB and moves the points of an older
    set to their target's list. The targets act on every channel alike, on
    the BT.709 luminance of each pixel with its channels scaled together (desaturated towards
    grey only where a channel would go above white), on one of red, green and blue with the
    others copied bit for bit, on CIE L* / 100 with a* and b* kept, or on the chroma C* / 200
    of CIE LCh(ab) with a* and b* scaled together, which keeps L* and the hue angle. Lightness
    and chroma use the conversions of `channels/lightness.h` (sRGB, D65), as the lightness
    replacement of Channels does; a colour that leaves the range gets the factor of its a* and
    b* lowered just as far as needed, found by bisection, as Saturation's "Keep within 0 to 1"
    lowers its factor, which keeps L* and the hue angle (moving towards the grey of the
    luminance in linear RGB, as Channels does, turned hues by up to 17 degrees). 200 is the
    colour space lch of Channels and leaves every sRGB colour (C* up to about 134) on the axis.
    Source of the idea: the VeraLux scripts for Siril (R. Paterniti, GPL-3.0-or-later, whose idea of
    curves on L* and chroma this follows, no code taken). a* and b* take 0.5 + a* / 256, the scale of the colour space lab
    of Channels (grey at 0.5, every sRGB colour within 0.08 to 0.89), and keep L* and the other
    axis; a colour that leaves the range moves its own axis back towards the pixel as it was, by
    bisection, so the other axis stays (a curve on one axis turns hues by intent). Hue and
    saturation are those of HSV (Smith 1978) on the samples, as the colour space hsv of Channels
    and the public documentation of two other implementations describe them: the curve gives
    the new H (modulo a turn, 0 and 1 both red; the curve does not wrap, so ends at different
    heights make hues next to red jump) or S, and the pixel then gets back its CIE L* by one
    factor on its samples, found by Newton's method within a bracket, which keeps H and S; a
    result beyond the range keeps L* and its hue angle and loses chroma, as the chroma mode does.
    Greys and pixels with a sample below 0 stay. Each mode is a function from the curve and a
    pixel to the pixel, sharing only the conversions. A grey image takes the lightness of each
    sample as a grey; chroma, relative chroma, a*, b*, hue and saturation refuse it, and the
    window keeps their curves (and those of single channels) without applying them to such an
    image. The relative chroma is C* / C*max, the chroma as a share of the largest chroma of the
    pixel's L* and hue angle within linear 0 to 1, found where the line of that L* and hue from
    the grey first leaves the range (steps, then bisection) in L*a*b*, the model of the chroma,
    a* and b*; the new chroma is C*max times the curve's value, with a* and b* scaled as for the
    chroma, so L* and the hue angle stay and a pixel within the range stays there, except where
    that line bulges beyond the range for bright yellows, where the rule of the range acts. A
    pixel within the range beyond the first edge counts as share 1, a pixel beyond the range has
    a share above 1, where the curve continues with slope 1, and one whose luminance is not
    between 0 and 1 stays. L*u*v* would give C*max in closed form (the method of HSLuv) but a
    chroma and hue of another model. The modes of L*a*b* and HSV run on the CPU also on a GPU
    device (a power of 2.4 and a cube root, which the kernels would repeat only with functions
    of their own), and a step with any of them runs on the CPU as a whole; the single channels,
    RGB and the luminance run in `curves.comp` bit for bit, one pass per curve, and the fast
    kernel takes only steps of one curve. `interpolation` chooses the curve, one for all
    targets: the monotone cubic of Steffen (1990), which never goes beyond the points (the
    default before Akima: its `stored_default`, so that a set stored without the choice keeps its
    result); the interpolation of Akima (1970, identifier `akima`, shown as "Akima", the default
    of calls, new windows and new layers), whose
    slopes come from the five points around each point with Akima's rule for the ends; it is
    rounder at a peak and may swing beyond the points next to it, and is cut to 0 to 1; the
    natural cubic spline (`spline`; de Boor 2001, Stoer and Bulirsch 2002), whose slopes solve
    the tridiagonal system of a continuous second derivative with 0 at the ends, the smoothest
    and the one that swings furthest, cut to 0 to 1 as well; and straight lines (`linear`,
    `PointCurve::straight`), pieces with a = b = 0. All four have the same rules outside the
    points (level within 0 to 1, slope 1 beyond) and differ only in the coefficients; the host
    computes the coefficients of the pieces and the limits of their values once, and the kernels
    take them without knowing which curve it is, so neither kernel changed for the spline and the
    lines. The fast kernel takes the spline and the lines only where every piece keeps the bounds
    of its error analysis (`ToneCurve::keeps_fast_bounds`). The option `each_channel` is shown as
    "RGB" and `akima` as "Akima"; the identifiers stayed, so stored settings keep their meaning.
    The range (`range_lower`, `range_upper`, `range_softness`, `range_source`, `range_invert`,
    the group Range, which starts folded) limits the whole step to a range of tones: each
    sample of the result is mixed with the same sample of the input, by the mixing rule of
    layers and the selection, with the weight of the input pixel in the range. The value and
    the weight are Range Selection's (its sources, its smooth step outside the limits, its
    Invert), measured on the samples as they are, without Scale by value and blur, so the step
    stays pointwise: one value per pixel read from the input, before any curve, so a curve of
    hue can be limited by the lightness. The display stretch Range Selection can measure by is
    left out, because it comes from statistics of the whole image. Limits at 0 and 1 without
    Invert, the defaults and what older settings give, do not apply the range at all, so every
    result stays the same bit for bit. The code is shared (`engine/src/process/tone_range.h`
    and `.cpp`, used by Range Selection as well, and `tone_range.glsl` in the prelude of every
    tile kernel). On a GPU device a step of one curve with a range not read from the lightness
    mixes in `curves.comp`, bit for bit, or in `curves_fast.comp`, whose weight is the exact
    one and whose error stays below 8.1e-5 + 6e-8; a step of several curves or a range by the
    lightness runs its curves on the device as before and mixes on the CPU by the same code.
    Selections and layer masks mix the result once more, so their weights multiply with the
    range's. The other implementations read for the comparison are listed in
    `docs/provenance.md`.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU curves -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU curves -->

## From the command line and Python

## Sources

## See also
