<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Range Selection

`brightness_selection` · Menu: Selection · Linear data: either · GPU: CPU only

Range Selection selects the pixels whose brightness, colour channel or saturation lies between two
limits, with soft edges. The image itself stays as it is; the result is a mask image or the selection
of the image.

## When to use it

- You want to sharpen or brighten the object without raising the noise of the dark sky. Select from
  just above the sky upwards.
- You want to stretch or reduce noise without burning out bright cores and stars. Select the bright
  parts and switch on **Invert**, or select only the sky and the faint parts.
- You want to work on the coloured parts of an image, or on what is bright in one channel, such as a
  red nebula. Change **Select by**.
- To select stars whatever lies behind them, take [Star Selection](star_selection.md). A range takes in
  every pixel of the right brightness, whether star, nebula or galaxy.
- To limit [Curves](curves.md) to a range of tones, use the section **Range** of its own window. It
  works by the same rules, and no selection is needed.

## In the program

Open the window with Selection › Select by Range... or with the entry **Range Selection** in the group
Selection of the Process menu or in the Processes panel. The process reads the image as its layers
show it together, not the active layer alone.

The editor above the settings shows how many pixels have each value, for the value chosen in **Select
by** and measured as **Measured on** says. The curve over this histogram is the weight each value gets.

- Drag the two triangles below it to set the limits. The lower one belongs just above the peak of the
  sky if you want the object.
- The wheel zooms, a drag moves the part shown, and **Whole range** goes back to 0 to 1. **Log** counts
  on a logarithmic scale, so that few pixels show beside the many of the sky.
- **Pointer** marks the value of the pixel under the pointer in the image window. Point at a place you
  want to select and set the limit just below that value.
- The strip below shows how many pixels get each weight, before the blur: selected ones at the right,
  protected ones at the left.

**Link limits**, below the upper limit, keeps the width of the range: moving one limit moves the other
by as much, until one of them reaches the end of its range. It belongs to the window and is not kept
with the settings.

**Result** says what Apply makes:

- **Make a mask image** (the default) leaves the target as it is and opens a grey image named after
  the target with `_range_mask`, white where the process would select. Drag it by its name onto a layer
  in the Layers panel to make it the mask of that layer, or with Shift held onto an image window to
  make it the selection of that image. Both need an image of the same width and height.
- **Select in the target image** makes the selection at once; the button is then called **Select**.
  **New selection** says how it combines with a selection the image already has: replace it, add to
  it, subtract from it or intersect with it. The field is greyed out while the image has no selection,
  and with **Make a mask image**.

The preview shows the new selection as a tint over the image, in both cases, always computed on the
whole image at full resolution. Range Selection cannot be an adjustment layer and does not act on
several layers at once.

## Parameters

<!-- BEGIN GENERATED PARAMETERS brightness_selection -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Select by | `source` | | one of `luminance`, `lightness`, `red`, `green`, `blue`, `maximum`, `minimum`, `saturation` | `luminance` | The value of each pixel that the limits apply to. A grey image has one value per pixel, which every choice takes, except Saturation (0 for grey).<br>`luminance` (Luminance): The brightness of the pixel: red, green and blue weighted as the eye sees them.<br>`lightness` (Lightness): The CIE lightness L\* of the pixel, from 0 for black to 1 for white: brightness on a scale even to the eye.<br>`red` (Red): The red channel.<br>`green` (Green): The green channel.<br>`blue` (Blue): The blue channel.<br>`maximum` (Brightest channel): The largest of red, green and blue: a saturated colour counts as bright as its strongest channel.<br>`minimum` (Darkest channel): The smallest of red, green and blue.<br>`saturation` (Saturation): How coloured the pixel is: 0 for grey, 1 for a pure colour ((largest - smallest) / largest of red, green and blue). |
| Lower limit | `lower` | | real number from 0 to 1 | `0.5` | Pixels with at least this value are selected (0 is black, 1 white). Raise it above the background to select only the object and the stars. |
| Upper limit | `upper` | | real number from 0 to 1 | `1` | Pixels with at most this value are selected. Lower it to leave out the brightest parts, such as star cores. |
| Softness | `softness` | | real number from 0 to 0.5 | `0.1` | Width of the soft transition beyond each limit, in the same units as the limits: pixels this much below the lower limit (or above the upper) are no longer selected. 0 gives a hard edge. |
| Scale by value | `screening` | | `true` or `false` | `false` | Multiplies the selection by the value of each pixel, so that within the range brighter pixels are selected more and the selection follows the image's own shading. |
| Blur | `blur` | | 0, or a real number from 0.3 to 50 px | `0` px | Blurs the selection with a Gaussian of this radius in pixels, which softens its edges in the image. 0 (the default) does not blur; otherwise it must be at least 0.3. |
| Invert | `invert` | | `true` or `false` | `false` | Selects everything except the pixels between the limits. |
| Measured on | `brightness` | Fine tuning | one of `stretched`, `samples` | `stretched` | Whether the value is measured on the image as it looks with the display stretch or on its samples as they are.<br>`stretched` (As shown stretched): As the image looks with the display stretch: the same for linear and stretched images.<br>`samples` (Sample values): The samples as they are. |
| Mask brush | `mask_strokes` | | text of at most 4194304 bytes that the program fills in; the window has no field for it | empty | Local corrections painted on the automatic mask in image coordinates. |

<!-- END GENERATED PARAMETERS brightness_selection -->

- **Select by:** which value suits which image is described on the page
  [Mixing and tone range](../methods/mixing-and-tone-range.md#the-value-of-a-pixel).
- **Limits and softness:** the transitions lie outside the limits. Every value from the lower to the
  upper limit is selected fully, and the width of a transition does not change when a limit moves. The
  lower limit must not be above the upper one; the two may be equal.
- **Measured on:** with **As shown stretched** the limits mean the same on a linear and on a stretched
  image. The stretch is the one Starbench suggests for the image, also when the display stretch of the
  window is off or set by hand. With **Sample values** the limits apply to the samples themselves,
  which in a linear image lie mostly close to 0.
- **Mask brush** has no field here. [Curves](curves.md) fills it when its **Show Range** displays a range
  on which strokes were painted.

## Method

1. If **Measured on** is **As shown stretched**, each channel goes through the display stretch Starbench
   suggests for the image. It is one stretch, found from all channels together. For an image that is
   stretched already the suggestion is to change nothing.

   Code: `engine/src/processes/brightness_selection.cpp`, function `measured_values`;
   `engine/src/display/display.cpp`, function `suggest_display_transfers`.

2. Each pixel gets one value, by **Select by**. Values below 0 count as 0 and values above 1 as 1.

   Code: `engine/src/process/tone_range.h`, functions `range_value` and `range_lightness`.

3. The value gets a weight: 1 from the lower to the upper limit, falling to 0 over the softness on
   either side. With **Scale by value** the weight is multiplied by the value.

   Code: `engine/src/process/tone_range.h`, type `ToneBand`, function `smooth_step`.

4. With **Blur** above 0 the weights are smoothed with a Gaussian, which softens the edges in the
   picture as the softness does in the values. Then **Invert** swaps selected and not selected.

   Code: `engine/src/process/tone_range.cpp`, function `finish_range_mask`.

5. Strokes of a mask brush, if the settings hold any, change the weights last.

   Code: `engine/src/processes/brightness_selection.cpp`, type `BrightnessSelection`, function
   `compute`.

## Mathematics

The value of a pixel, its weight and the scaling by the value are on the page
[Mixing and tone range](../methods/mixing-and-tone-range.md#the-weight-of-a-value), because Curves uses
them too. The parameters enter there and here as follows:

| Symbol | Meaning |
|---|---|
| $v$ | value of the pixel that `source` names, of the samples or of the stretched samples as `brightness` says |
| $u$ | $v$ limited to 0 to 1 |
| $l$, $h$ | parameters `lower` and `upper` |
| $s$ | parameter `softness` |
| $w$ | weight of the pixel before the blur; with `screening` it is $w' = w \thinspace u$ |
| $\sigma$ | parameter `blur`: standard deviation of the Gaussian, in pixels |
| $G_\sigma$ | the Gaussian, see [Convolution and boundaries](../methods/convolution-and-boundaries.md#gaussian) |
| $W$ | the weight in the result, before the brush |

The stretch of step 1 is the
[midtone transfer](../methods/midtone-transfer.md#black-point-white-point-and-curve). Its black point
and midtone are found by the rule of [Auto Stretch](auto_stretch.md#mathematics) with linked channels and
the default settings.

The blur runs over the weights, not over the image. With $*$ for the smoothing along rows and columns
and $w$ standing for $w'$ if `screening` is on,

$$
W = \min(\max(G_\sigma * w, 0), 1) \qquad \text{or, inverted,} \qquad
W = 1 - \min(\max(G_\sigma * w, 0), 1)
$$

Code: `engine/src/process/tone_range.cpp`, function `finish_range_mask`;
`engine/src/process/tone_range.h`, function `finished_weight`.
Starbench's choice: the blur softens the edges in space as the softness does in value, and the limits 0
and 1 stand against its rounding.

The second form is that of `invert`. At 0 the blur is left out. Beyond the border the weights continue
[as their mirror image](../methods/convolution-and-boundaries.md#mirror-rule).

`tests/brightness_selection_test.cpp` compares the weights with a computation of its own. They agree
within 1e-6 on the samples and within 1e-5 through the display stretch. The blur has the bits of
[Gaussian Blur](gaussian_blur.md) on the CPU.

## Edge cases, NaN and colour

- NaN: a pixel gets the weight 0 if a sample its value is made of is NaN, and 1 with **Invert**.
  **Blur** and brush strokes act on this weight as on any other. A NaN
  in red does not matter when you select by green.
- Infinite values: they count as 0 or 1 by their sign. With **Sample values**, or where the stretch
  changes nothing, two values have no result for them, the lightness and the saturation, and neither
  has the luminance of plus and minus infinity together; such a pixel is treated as NaN. A stretch that
  changes something has turned the infinite samples into 0 and 1 before that.
- Values outside 0 to 1: they count as 0 or 1. An upper limit of 1 therefore takes in everything above
  1 too. A lower limit of 0 and an upper limit of 1 have no transition on their side. An image kept in
  data numbers up to 65535 needs **As shown stretched**; as sample values, nearly all of it counts as 1.
  If its median is above about 16384, the display stretch changes nothing either: scale it to 0 to 1
  first.
- Colour, alpha and further channels: the value of a pixel comes from the first three channels. In an
  image of one or two channels it is the first sample; for **Lightness** it is the lightness of that
  grey, for **Saturation** 0.
- An alpha channel and the stretch: the stretch of **As shown stretched** is found from all channels,
  so an alpha channel takes part in it. One that is 1 in most pixels makes the stretch change nothing,
  and the limits then apply to the samples themselves.
- Selection and mask: a selection on the image does not limit the measurement. With **Select in the
  target image** the new selection combines with it as **New selection** says.

## GPU

<!-- BEGIN GENERATED GPU brightness_selection -->

The process runs on the CPU only.

<!-- END GENERATED GPU brightness_selection -->

There is one computation, on the CPU, whichever device is chosen; see
[GPU exactness](../methods/gpu-exactness.md). The result is the same with any number of threads.

## From the command line and Python

- `starbench-cli apply brightness_selection input.xisf mask.xisf --lower 0.3 --softness 0.05` writes the
  selection as a grey image; see [Command line](../cli.md).
- `starbench.brightness_selection(image, lower=0.3, softness=0.05)` turns the image given into the
  selection, a grey image. To keep the image and select in it, use
  `document.select("brightness_selection", lower=0.3)`; see [Python](../python.md).

## Sources

The band with its soft edges is Starbench's own. The sources of the luminance, the lightness, the
saturation and the cubic step are listed on the page
[Mixing and tone range](../methods/mixing-and-tone-range.md#sources), those of the display stretch on the
page [Auto Stretch](auto_stretch.md#sources).

## See also

- [Star Selection](star_selection.md), to select stars by their shape
- [Morphological Filter](morphological_filter.md), to grow or shrink a mask image
- [Curves](curves.md), which limits its effect with the same range
- [Selections and tools](../user/selections-and-tools.md)
- [Mixing and tone range](../methods/mixing-and-tone-range.md)
