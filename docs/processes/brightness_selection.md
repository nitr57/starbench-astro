<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Range Selection

This page holds text moved from the former documentation and is not rewritten yet.

`brightness_selection` · Menu: Selection · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS brightness_selection -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Select by | `source` | | one of `luminance`, `lightness`, `red`, `green`, `blue`, `maximum`, `minimum`, `saturation` | `luminance` | The value of each pixel that the limits apply to. A grey image has one value per pixel, which every choice takes, except Saturation (0 for grey).<br>`luminance` (Luminance): The brightness of the pixel: red, green and blue weighted as the eye sees them.<br>`lightness` (Lightness): The CIE lightness L\* of the pixel, from 0 for black to 1 for white: brightness on a scale even to the eye.<br>`red` (Red): The red channel.<br>`green` (Green): The green channel.<br>`blue` (Blue): The blue channel.<br>`maximum` (Brightest channel): The largest of red, green and blue: a saturated colour counts as bright as its strongest channel.<br>`minimum` (Darkest channel): The smallest of red, green and blue.<br>`saturation` (Saturation): How coloured the pixel is: 0 for grey, 1 for a pure colour ((largest - smallest) / largest of red, green and blue). |
| Lower limit | `lower` | | real number from 0 to 1 | `0.5` | Pixels with at least this value are selected (0 is black, 1 white). Raise it above the background to select only the object and the stars. |
| Upper limit | `upper` | | real number from 0 to 1 | `1` | Pixels with at most this value are selected. Lower it to leave out the brightest parts, such as star cores. |
| Softness | `softness` | | real number from 0 to 0.5 | `0.1` | Width of the soft transition beyond each limit, in the same units as the limits: pixels this much below the lower limit (or above the upper) are no longer selected. 0 gives a hard edge. |
| Scale by value | `screening` | | `true` or `false` | `false` | Multiplies the selection by the value of each pixel, so that within the range brighter pixels are selected more and the selection follows the image's own shading. |
| Blur | `blur` | | real number from 0 to 50 px | `0` px | Blurs the selection with a Gaussian of this radius in pixels, which softens its edges in the image. 0 (the default) does not blur. |
| Invert | `invert` | | `true` or `false` | `false` | Selects everything except the pixels between the limits. |
| Measured on | `brightness` | Fine tuning | one of `stretched`, `samples` | `stretched` | Whether the value is measured on the image as it looks with the display stretch or on its samples as they are.<br>`stretched` (As shown stretched): As the image looks with the display stretch: the same for linear and stretched images.<br>`samples` (Sample values): The samples as they are. |
| Mask brush | `mask_strokes` | | text of at most 4194304 bytes that the program fills in; the window has no field for it | empty | Local corrections painted on the automatic mask in image coordinates. |

<!-- END GENERATED PARAMETERS brightness_selection -->

## Method

<!-- MOVED FROM docs/architecture.md 10214-10242 -->

- **Range Selection** (`brightness_selection`, `engine/src/processes/brightness_selection.cpp`,
  which states the method in full) selects the pixels whose value lies between a lower and an
  upper limit. The value (`source`) is the BT.709 luminance (the default), the CIE L* / 100 of
  the pixel as the colour space `lab` of `split_channels` gives it, one of red, green and blue,
  the largest or the smallest of them, or the saturation of the hexcone model as the colour
  space `hsv` gives it; a grey image has one value, its sample (L* / 100 of that grey for the
  lightness, 0 for the saturation). It is measured on the samples or, by default, after the
  display stretch the engine suggests for the image (`brightness`). The steps, in this order:
  1. v, the value limited to 0..1;
  2. the weight w = 1 for lower <= v <= upper and, over the softness s beyond each limit, the
     smooth step 3 u^2 - 2 u^3 with u = 1 - d / s at the distance d from the limit (0 beyond
     it; s = 0 a hard edge);
  3. with `screening` (Scale by value), w v;
  4. a Gaussian blur of the weights (`blur`, mirror rule), then the weights limited to 0..1;
  5. with `invert`, 1 - w, the last step.

  A NaN in a channel the value uses gives the weight 0 (1 inverted), as does a sample that is
  not finite for the lightness and the saturation. The softness lies outside the limits and is
  given in the units of the limits, so the limits are always the values that are selected
  fully, and the width of a transition does not change when a limit moves. Parameter sets
  stored before `source` and `screening` existed take their defaults and give the same images
  bit for bit (`tests/brightness_selection_test.cpp` keeps their fingerprints). The steps are
  per pixel apart from the blur, so the result is the same on any number of threads. There is
  no GPU path: like `star_selection` it runs on the CPU, and the blur of the selection is the
  part that costs. `starbench/selection_curve.h` gives the values (`range_selection_values`) and
  the weights before the blur (`range_selection_weights`) by the code of the process, for the
  histogram of its window. The value, the band and Invert are in `engine/src/process/tone_range.h`,
  which the range of Curves uses as well (see `curves`), with `tone_range.glsl` repeating them on
  a GPU device.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU brightness_selection -->

The process runs on the CPU only.

<!-- END GENERATED GPU brightness_selection -->

## From the command line and Python

## Sources

## See also
