<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Display Stretch

The display stretch brightens a linear image for the screen, so that you see the nebula and not a
black picture. It changes only what is drawn; the samples of the image stay as they are.

## When to use it

- Your image comes from stacking, looks almost black, and you want to work on it while it is still
  linear.
- You are looking for gradients or faint clouds in the background: **Stronger** shows them with about
  1.8 times the contrast.
- The background of a colour image has a cast, and you want to see the structure without it: let the
  channels be stretched apart.

For other tasks:

- To stretch the image itself, use [Auto Stretch](../processes/auto_stretch.md),
  [Histogram Stretch](../processes/midtone_stretch.md) or another process of the group Stretch.
- To judge colours before the calibration, keep the channels together: apart, the colour cast is
  hidden.

## In the program

Each image window has its own switch: View › Display Stretch, a click on the cell of the display
stretch in the bar of the window, or Ctrl+A. In a text field, in a list of several rows and among
the process icons, Ctrl+A selects as usual.

A new window starts with the switch off and shows the samples as they are, because the program
cannot know whether a file is linear. The exception is an XISF file
[saved with a display stretch](#in-xisf-files). A copy of an image takes the switch from its source.

The cell says how the image is shown:

| Text | Meaning |
|---|---|
| display stretch off | the samples as they are |
| display stretch auto | brightened by the statistics of the image |
| display stretch set by hand | brightened with your points |
| display stretch from file | brightened with the display function stored in the file |
| display stretch off for the preview | the preview of a stretch is shown as it is, the switch stays on |

", per channel" is added to "auto", "set by hand" and "from file" while the channels of a colour
image are stretched apart.

### Together or apart

View › Stretch Channels Together is on at first: all channels get the same transfer, which keeps the
balance of the colours. Without it red, green and blue are each brought to the same background. That
shows a background with a colour cast grey, and hides the cast. The entry is disabled while the
display stretch is off and for a grey image.

### The window Display Stretch

It opens from View › Adjust Display Stretch..., from the group Stretch of the Processes panel, or
with the right mouse button on the cell. It works on the active image window, and every change shows
at once.

| Control | Effect |
|---|---|
| On | the switch |
| Mode | Automatic follows the image after every step and undo. Set by hand keeps your points whatever the image becomes. |
| Histogram | the histogram of what the window shows, with the curve over it. Drag the handles for black point, midtone and white point; the wheel zooms. |
| Channel, Channels together | which channel the points belong to while the channels are apart, and whether they are |
| Black point, White point | from 0 to 1, or up to 65535 for an image in [data numbers](#edge-cases-nan-and-colour): what is at or below, and at or above, is shown black or white |
| Midtone | from 0.0001 to 0.9999: the place between black and white point shown middle grey; below 0.5 brightens |
| Background target | Automatic: brightness of the background on the screen, 0.01 to 0.5, default 0.25 |
| Shadow clipping | Automatic: distance of the black point below the background in noise widths, 0.5 to 10, default 2.8 |
| Stronger | Automatic with target 0.40 and clipping 2.0 |
| Copy To | gives the switch and the settings to all other image windows or to one |
| Reset | Automatic with the defaults, switched on |
| Apply to the Image | makes the picture shown a step of the image, see below |

Moving a point sets the stretch by hand. It starts from the values shown, so only that point changes.
The handle that keeps the settings as an icon puts them on the workspace; an icon dropped on an image
sets its display stretch without a step.

### When the image is stretched

A stretch applied to the pixels switches the display stretch off, so that the result is not
brightened twice. This holds for every way to apply it: a process window, an icon, a script or the
MCP server. Undo switches the display stretch on again as it was, and redo switches it off. That
ends when you set the switch yourself, when a new step replaces the stretch, or when you restore a
snapshot.

A stretch of a layer's mask or of the weights of a selection, or one in an adjustment layer, leaves
the switch alone, and so do all other steps.

### Previews

A preview is shown with the display stretch of the image before the step. It differs from the image
only by what the step does; measured anew on each result, a brighter image would look unchanged.
After Apply the automatic stretch is measured on the new state, so the picture can change then.

The preview of a stretch applied to the image is shown without display stretch. That is the picture
Apply leaves.

### Apply to the Image

This button turns the picture shown into a step:

- Automatic: [Auto Stretch](../processes/auto_stretch.md#in-the-program) with the settings of the
  window.
- Set by hand, or from the file: [Histogram Stretch](../processes/midtone_stretch.md) with the points,
  each channel by itself where they differ.

Afterwards the display stretch is off and the picture looks the same. The button is disabled, and its
tooltip says why, if the step could not give this picture:

- The display stretch is off, or changes nothing.
- A selection is on or a mask is chosen, so that the step would act on a part only.
- The image has several layers: the step would act on one of them, but the picture shows all.
- The display function of the file widens the range of the picture. Move a point first.
- A point lies beyond the ranges of Histogram Stretch.
- Another step is running.

One case is not caught by this. With Automatic, the button also works for an image in [data
numbers](#edge-cases-nan-and-colour) and, with the channels apart, for one where the median of only
some channels is 1 or more. Auto Stretch then refuses the step. Bring the image to the range from 0
to 1 first.

### In XISF files

Saving as XISF stores the display stretch the window applies as the display function of the file, and
the file opens as it was shown. With the display stretch off the file gets none. A stretch set by
hand opens as set by hand again, and channels stretched apart open apart.

A window whose file has a display function that changes the picture starts with the display stretch
on. The function describes the pixels of the file. It is therefore used only for the state in which
the file was opened, and only while the automatic settings are the defaults and the choice for the
channels is the one it was made with. Any other state gets the automatic stretch. This does not
concern a stretch stored as set by hand, which holds for every state. Saving the unchanged image
again keeps the function of the file exactly.

A duplicate of the image keeps the function of the file if it was made from the state in which the
file was opened. Saving a later state over the file does not change that. A duplicate with the history
always keeps it, for that first state.

Other formats have no place for a display function. The export dialog can apply the display stretch to
the samples of the file it writes.

## Method

1. The median of each channel is taken as the brightness of the background, and its
   [median absolute deviation](../methods/robust-statistics.md#median-absolute-deviation) as the
   measure of its noise.
2. The black point is set some noise widths below the background, and the midtone so that the
   background gets the target. This is the rule of [Auto Stretch](../processes/auto_stretch.md).
3. While drawing, each sample goes through the
   [midtone curve](../methods/midtone-transfer.md#on-the-screen) with these points.
4. Zoomed out, each screen pixel is the mean of the image pixels under it. The curve comes first and
   the mean second, so that a reduced view is as bright and looks as noisy as the full one. Zoomed
   in, a screen pixel shows the nearest image pixel.
5. The value becomes a level from 0 to 255.

There is no colour management: the values go to the screen without a monitor profile. The picture is
always made on the CPU.

The program does not guess from the history whether an image is linear. The switch means the same in
every state, and if you invert an image twice you see the picture from before.

## Mathematics

| Symbol | Meaning |
|---|---|
| $M_c$, $D_c$ | median and MAD of channel $c$ |
| $k$ | Shadow clipping, in noise widths |
| $t$ | Background target |
| $b_c$ | black point of channel $c$ by itself |
| $n$ | number of channels with a finite sample |
| $b$, $w$, $M$ | black point, white point and brightness of the background that enter the curve |
| $x$ | the background between black and white point |
| $\sigma$ | noise width, $1.4826 \thinspace D_c$ |
| $f$ | shown value, the [midtone curve](../methods/midtone-transfer.md) |
| $s$ | zoom: screen pixels per image pixel |
| $i$ | number of the screen pixel along an axis, from 0 |
| $x_0$ | place in the image where the first screen pixel starts |
| $p$ | image pixel along an axis, from 0 |
| $z$, $g$ | shown value from 0 to 1, and its level from 0 to 255 |

### Black point and midtone

$$
b_c = \begin{cases}
\max(0, M_c - k \cdot 1.4826 \thinspace D_c) & D_c > 0 \cr
0 & D_c = 0
\end{cases}
$$

Code: `engine/src/display/display.cpp`, function `black_point`.
Source: [S1] for a black point a number of noise widths below the background; [S2] for the noise
width $1.4826 \thinspace D_c$, which is the standard deviation for normally distributed noise. The
black point 0 for a MAD of 0 is Starbench's choice: there is no noise width to measure with, and so
nothing is clipped. For the lower limit 0 the code gives no reason.

With the channels together, all share one black point and one background:

$$
b = \min_c b_c, \qquad M = \frac{1}{n} \sum_c M_c
$$

Code: `engine/src/display/display.cpp`, function `suggest_display_transfers`.
Starbench's choice: a common black point above the background of the darkest channel would turn most
of that background black and change its colour, which linking is meant to keep.

With the channels apart, $b = b_c$ and $M = M_c$. The background then lies at

$$
x = \frac{M - b}{w - b}
$$

Code: `engine/src/display/display.cpp`, function `transfer_for`.
Source: [S1].

These are the formulas of [Auto Stretch](../processes/auto_stretch.md#mathematics), where $w$ is
always 1. The midtone that brings $x$ to $t$ is on the page [Midtone
transfer](../methods/midtone-transfer.md#the-midtone-for-a-target). Here $w$ is 1, or 65535 for an
image in [data numbers](#edge-cases-nan-and-colour), which so looks as Auto Stretch shows it once it
is scaled to the range from 0 to 1. The defaults 0.25 and 2.8 are those of Auto Stretch.

### The stronger setting

How well a faint structure shows depends on how steep the curve is at the background. For one noise
width it rises there by about

$$
\Delta f \approx \frac{t \thinspace (1 - t)}{k}
$$

Code: `engine/include/starbench/display.h`, constant `strong_display_stretch`.
Starbench's derivation: the slope of the curve is $f(1 - f)/(x(1 - x))$. At the background $f = t$,
and one noise width $\sigma/(w - b)$ is $x/k$. That gives $t(1 - t)/(k(1 - x))$, with $x$ close to 0.

With 0.40 and 2.0 this is 0.12, with the defaults 0.067. The price is that about 2 % of the samples
of the background are shown black, against 0.3 %.

### Zoom

For $s \ge 1$ a screen pixel shows the image pixel under its centre. For $s < 1$ it shows the mean of
the curve values of the image pixels $p_1$ to $p_2 - 1$ along each axis:

$$
p = \left\lfloor x_0 + \frac{i + 0.5}{s} \right\rfloor \quad (s \ge 1), \qquad
p_1 = \left\lfloor x_0 + \frac{i}{s} \right\rfloor, \quad
p_2 = \left\lfloor x_0 + \frac{i + 1}{s} \right\rfloor \quad (s < 1)
$$

Code: `engine/src/display/display.cpp`, function `spans`.
Starbench's choice: with these limits every image pixel counts in exactly one screen pixel.

### Levels

$$
g = \lfloor 255 z + 0.5 \rfloor
$$

Code: `engine/src/display/display.cpp`, function `to_8_bits`.
Starbench's derivation: rounding to the nearest of 256 equally spaced levels.

### Accuracy

`tests/display_test.cpp` checks that the picture with the automatic display stretch equals, pixel for
pixel, the picture of the image after Auto Stretch with the same settings. After Apply to the Image
the picture stays within one of the 256 levels (`app/tests/display_stretch_window_test.cpp`).

## Edge cases, NaN and colour

- NaN: a screen pixel is magenta if one of its shown channels has no sample with a value there. Zoomed
  out, NaN samples are left out of the mean. Infinite samples are shown black or white.
- Colour: an image with three or more channels shows its first three as red, green and blue. One with
  fewer shows its first channel in grey.
- Background at or above the target, at or below 0, or at or above 1: the samples are shown as they
  are, while the switch stays on. With the channels together one channel at or above 1 is enough.
  Apart, each channel decides for itself.
- A channel without a finite sample is not measured and is shown without the curve.
- No measurable noise (MAD 0): the black point is 0.
- Data numbers: if every channel with finite samples has its median at or above 1 and below 65535, the
  image counts as kept in data numbers. The white point is then 65535. Such a stretch cannot be stored
  in an XISF file, which allows points from 0 to 1.
- A preview that shows another number of channels than the image is measured by itself.
- A display function that shows nothing of the image (equal clipping points, or a midtone of 0 or 1)
  or changes nothing leaves the automatic stretch to decide. Its part for the lightness is ignored.
- The Histogram panel counts the samples without any stretch.

## From the command line and Python

The display stretch is a command of the program and not a process, so `starbench-cli apply` does not
have it. Its automatic picture comes from Auto Stretch:

```python
import starbench

image = starbench.load_image("input.xisf")
starbench.apply(image, "auto_stretch", **starbench.display_stretch_settings(strong=True))
```

`display_stretch_settings()` gives the default settings, with `strong=True` those of **Stronger**.
`Image.display_function` reads and sets the display function an XISF file stores.

`starbench-cli info input.xisf` shows the display function of a file. A stretch applied with
`starbench-cli apply` leaves it out of the output, because it would brighten the result a second time.

The tool `render_view` of the MCP server returns a picture of an image with the automatic display
stretch, without one, or with that of its window.

## Sources

- [S1] Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
  (MTF)" and the command "autostretch",
  <https://siril.readthedocs.io/en/stable/processing/stretching.html>. Used for: an automatic
  stretch set by a clipping of the shadows in noise widths below the background and a target for the
  background.

  Sources. Read, nothing taken: Free-Astro Team, Siril documentation, "Main Toolbar",
  https://siril.readthedocs.io/en/stable/GUI/toolbar.html, read 2026-12-12; Siril source,
  `src/filters/mtf.c` (GPL-3.0-or-later), https://gitlab.com/free-astro/siril, read 2026-12-12;
  Franklin Marek, Seti Astro Suite Pro, `src/setiastro/saspro/imageops/stretch.py` (GPL-3.0),
  https://github.com/setiastro/setiastrosuitepro, read 2026-12-12.

- [S2] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283, section 1. Used for: the noise width from
  the MAD.

## See also

- [Auto Stretch](../processes/auto_stretch.md) and [Histogram Stretch](../processes/midtone_stretch.md)
- [Midtone transfer](../methods/midtone-transfer.md), the curve
- [Preview and histogram](../user/preview-and-histogram.md) and
  [Image windows](../user/image-windows.md)
- [Image files](../formats/image-files.md)
