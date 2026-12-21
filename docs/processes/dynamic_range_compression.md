<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dynamic Range Compression

This page is not written yet.

`dynamic_range_compression` · Menu: Tone · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS dynamic_range_compression -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Layers | `layers` | | whole number from 2 to 10 | `6` | | How many scales take part: structures up to about 2 to the power of Layers pixels across gain contrast against their surroundings, larger ones are scaled down with the rest of the image. 6 (the default) reaches about 64 pixels. Raise it for a large core in a large image, lower it to act on fine structure only. The shorter side of the image needs at least 33 pixels for 4 layers, 129 for 6, 513 for 8 and 2049 for 10; with more layers than it has room for, the result follows only its large-scale brightness and loses the local structure. This holds for Wavelets; Medians have no such limit. |
| Smoothing | `smoothing` | | one of `wavelet`, `median` | `wavelet` | | How the surroundings of each pixel are found at each scale. Wavelets (the default) take a weighted mean, which is fast. Medians take the middle value of a disc around each pixel, which a small bright star cannot pull up: on the sky they leave shallower dark rings around stars, and they keep sharp edges. Medians take longer, the more so the more layers: about 3 times as long as Wavelets with 6 layers, 6 times with 8 and 30 times with 10. They run on the processor, also when a GPU device is chosen.<br>`wavelet` (Wavelets): The surroundings as a weighted mean at each scale: fast.<br>`median` (Medians): The surroundings as the median of a disc at each scale: fewer rings around stars, far slower. |
| Iterations | `iterations` | | whole number from 1 to 8 | `1` | | How often the treatment is repeated on its own result. Each repetition brings out the structure further; 1 (the default) is usually enough. |
| Invert every second iteration | `inverted_iterations` | Fine tuning | `true` or `false` | `true` | | Used with two or more iterations: every second iteration treats the negative of the image and turns the result back, so that it brings out dark structure where the others bring out bright structure. On by default, since at Overdrive 0 each iteration on the image itself darkens it and each one on its negative brightens it, so that the two kinds take turns rather than darkening it further every time; with one iteration it changes nothing. |
| Overdrive | `overdrive` | | real number from 0 to 1 | `0` | | Makes the effect stronger by keeping less of the brightness of the input: at 0 (the default) the input is scaled by its local contrast, at 1 only the local contrast is left and the image looks like a relief of its structure. |
| Lightness mask | `lightness_mask` | Fine tuning | `true` or `false` | `false` | | Protects the dark parts: the result of each iteration is mixed with what the iteration started from, weighted by its brightness, so that the sky and other dark areas keep their values and their noise while bright areas take the full effect. The brightness is that of the pixel: in RGB the lightness L\* of its colour, the same for its three channels; in Lightness and Intensity the plane treated; in a mono image the sample. Off by default. |
| Midtones balance | `midtones` | | one of `automatic`, `manual`, `none` | `automatic` | | How the brightness is set after each iteration of the treatment, which darkens the image as a whole, before the lightness mask. Automatic (the default) brings the median, usually the sky, back to where it was before the iteration; Manual applies the midtone given below; None leaves the result as dark as the treatment made it.<br>`automatic` (Automatic): A midtone curve that brings the median of each iteration's result back to the median of its input, all channels together.<br>`manual` (Manual): A midtone curve with the midtone given as Midtone, after each iteration.<br>`none` (None): The result as the treatment gives it, usually much darker than the image. |
| Midtone | `midtones_balance` | | real number from 0.001 to 0.999 | `0.5` | `midtones` is `manual` | Used when Midtones balance is Manual: the brightness of the result that becomes middle grey. Values below 0.5 brighten, values above 0.5 darken, and 0.5 (the default) changes nothing. Black and white do not move. |
| Fine ringing correction | `fine_ringing` | Fine tuning | real number from 0 to 1 | `0` | | Evens out how strongly the treatment changed each pixel against its input: pixels it darkened more than most, such as the dark rims it can leave around stars and sharp edges, are brightened, and pixels it darkened less are darkened. Applied after the midtones balance with ten times this strength; if that takes the image out of the range from black to white, the whole image is scaled back into it, which at high values makes it look like its negative. 0 (the default) leaves it out; start with about 0.01. |
| Broad ringing correction | `broad_ringing` | Fine tuning | real number from 0 to 1 | `0` | | Brightens pixels that the treatment left darker than the large-scale brightness of the image around them, such as a dark halo around a bright core: by this value where the result lies furthest below that brightness, not at all where it lies furthest above. Applied after the fine ringing correction; if it takes the image above white, the whole image is scaled back into the range from black to white. 0 (the default) leaves it out. |
| Amount | `amount` | Fine tuning | real number from 0 to 1 | `1` | | How much of the result replaces the image: 1 (the default) the whole result, 0.5 the mean of the image and the result, 0 nothing. |
| Colour | `colour` | | one of `rgb`, `lightness`, `intensity` | `rgb` | | How a colour image is treated. Red, green and blue (the default) treats the three channels together, with one scale for all, which also brings back the colours of a core that the stretch made white; Lightness treats the CIE lightness and keeps a\* and b\*; Intensity treats the mean of the brightest and the darkest channel and keeps hue and saturation. Mono images and images with other than three channels are treated channel by channel, with one scale for all.<br>`rgb` (Red, green and blue): The three channels together, with one scale for all.<br>`lightness` (Lightness): The CIE L\* of each pixel (sRGB, D50 white); a\* and b\* stay.<br>`intensity` (Intensity): The mean of each pixel's brightest and darkest channel; hue and saturation stay. |
| Preserve hue | `preserve_hue` | | `true` or `false` | `false` | `colour` is `rgb` | Used with Red, green and blue: every pixel gets back the hue it had (the hue angle of CIE LCh) with its new lightness and chroma, so that colours do not shift. Off by default. |

<!-- END GENERATED PARAMETERS dynamic_range_compression -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU dynamic_range_compression -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 2E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU dynamic_range_compression -->

## From the command line and Python

## Sources

## See also
