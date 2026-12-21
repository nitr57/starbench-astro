<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# LRGB Combination

This page holds text moved from the former documentation and is not rewritten yet.

`lrgb_combination` · Menu: Channels · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 874-923 segment 2 -->

Beside them is LRGB Combination, a process: it gives a colour image the lightness of a luminance
image and the colour of red, green and blue images chosen among the open images, with curves for
the lightness and the saturation and a noise reduction of the colour, or makes a new colour image
from them; a luminance ratio method suits linear images. Its process icons keep the names of the
images and read the images open under those names when they are applied.

<!-- MOVED FROM docs/architecture.md 14652-14667 -->

- **LRGB Combination** is a process in the group Channels, beside Combine Channels; its window is
  a process window whose Luminance, Red, Green and Blue images are rows of the form that list the
  open images, as Linear Fit's reference does (`ParameterForm::set_image_names`, from
  `MainWindow::open_image_names`), with "None" always offered (`image_optional`). The window
  checks the open images that the settings name against the target (`Process::check_images`,
  through `ProcessWindow::set_image_source`, from `MainWindow::open_image_named`), and a
  one-channel target with images named, in the problem line. The preview reads the open images
  as they are when it is asked for (`ImageSession::show_preview`), and Apply as they are when the
  step starts (`ImageSession::apply`). A Result choice above the settings offers "Change the
  target image" or "Make a new image"; with the latter the window needs no target and has no
  preview: Apply asks `ChannelCommands::make_lrgb_image` to run `lrgb_combine` on the pool with
  the open images named and the headers of their documents (`MainWindow::open_session_named`),
  and open the result as "LRGB", its history starting with "Copy of the LRGB combination of
  M42_L, M42_R, M42_G, M42_B"; the window's message line and the console say how it ended. Keep
  as Icon keeps the names. `app/tests/lrgb_window_test.cpp` covers the rows, the preview, the
  step, the refusals, the new image and the catalogue entry.

## Parameters

<!-- BEGIN GENERATED PARAMETERS lrgb_combination -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Luminance image | `luminance` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the lightness: a one-channel image such as the clear-filter stack, chosen by name among the open images in the program, or as a file path on the command line. Empty: the colour image keeps its own lightness.<br>Examples: `M42_L` |
| Red image | `red` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the red of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own red is used.<br>Examples: `M42_R` |
| Green image | `green` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the green of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own green is used.<br>Examples: `M42_G` |
| Blue image | `blue` | | text of at most 1024 bytes: the name of an image, or empty for none | empty | | Supplies the blue of the colour: a one-channel image, chosen like the luminance image. Empty: the colour image's own blue is used.<br>Examples: `M42_B` |
| Method | `method` | | one of `lab`, `luminance_ratio` | `lab` | | CIE L\*a\*b\* (the default) exchanges the lightness of stretched images; Luminance ratio scales the pixels of linear images.<br>`lab` (CIE L\*a\*b\* (stretched)): For stretched images: L\* is exchanged, a\* and b\* are kept. Only this method has the curves and the noise reduction.<br>`luminance_ratio` (Luminance ratio (linear)): For linear images: every pixel is scaled by its new luminance over its old one, which keeps the proportions of its channels; stretch afterwards. No curves, no noise reduction. |
| Lightness | `lightness` | | real number from 0.001 to 0.999 | `0.5` | `method` is `lab` | Midtones balance of the new lightness, from 0.001 to 0.999. At 0.5, the default, it changes nothing; under 0.5 the image gets brighter, over it darker, with black and white fixed. CIE L\*a\*b\* method only. |
| Saturation | `saturation` | | real number from 0.001 to 0.999 | `0.5` | `method` is `lab` | Midtones balance of the chroma, the strength of the colour, from 0.001 to 0.999. At 0.5, the default, it changes nothing; under 0.5 colours get stronger, over it weaker. Hues are kept and greys stay grey. A value a little under 0.5 gives back the colour that a brighter luminance has paled. CIE L\*a\*b\* method only. |
| Luminance | `luminance_weight` | Channels | real number from 0 to 1 | `1` | | How far the lightness moves from the colour's own towards that of the luminance image, from 0 to 1: at 1, the default, all the way; at 0.5 halfway; at 0 not at all. No effect without a luminance image. |
| Match the luminance | `match_luminance` | Channels | `true` or `false` | `false` | | Before the combination, multiplies the luminance image by the median of the colour's own lightness (of its luminance with Luminance ratio) over the luminance image's median, so that the two agree in the middle tones and the colour is neither paled nor darkened. Off by default; stretching both images to a similar level does the same. |
| Red | `red_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the red image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own red. |
| Green | `green_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the green image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own green. |
| Blue | `blue_weight` | Channels | real number from 0 to 1 | `1` | | Multiplies the blue image named above, from 0 to 1 (1 by default); with Uniform RGB ranges after the three weights are divided by the largest. It does not act on the colour image's own blue. |
| Uniform RGB ranges | `uniform_rgb` | Channels | `true` or `false` | `true` | | On (the default), the three weights are divided by the largest one, so that the strongest channel is used at full scale and the ratios between them stay. With all weights at 1 it changes nothing. |
| Noise reduction | `chrominance_noise_reduction` | Colour Noise Reduction | one of `off`, `on` | `off` | `method` is `lab` | Smooths a\* and b\* of CIE L\*a\*b\* in their finest scales, where colour noise is; the lightness is not touched. Off by default; CIE L\*a\*b\* method only.<br>`off` (Off): The colour is used unchanged.<br>`on` (On): The finest scales of a\* and b\* are removed. |
| Smoothed layers | `smoothed_layers` | Colour Noise Reduction | whole number from 1 to 6 | `4` | `chrominance_noise_reduction` is `on`, and `method` is `lab` | Number of fine scales removed from a\* and b\*, from 1 to 6. Each scale is twice the size of the one before (1 to 2 pixels, 2 to 4, and so on), so the default 4 acts up to about 16 pixels. Only with Noise reduction on. |
| Protected layers | `protected_layers` | Colour Noise Reduction | whole number from 0 to 5 | `2` | `chrominance_noise_reduction` is `on`, and `method` is `lab` | In this many of the finest removed scales, from 0 to 5 and at most Smoothed layers (2 by default), coefficients more than 3 noise widths strong are kept, so that small stars and sharp edges keep their colour. Only with Noise reduction on. |
| Keep within 0 to 1 | `keep_in_range` | Fine tuning | `true` or `false` | `true` | | On (the default), a colour that the new lightness or saturation pushes outside 0 to 1 moves towards the grey of the same lightness until it fits: lightness and hue stay, saturation drops. Off, nothing is limited. |

<!-- END GENERATED PARAMETERS lrgb_combination -->

## Method

<!-- MOVED FROM docs/architecture.md 7572-7677 -->

`lrgb_combination` (`engine/src/processes/lrgb_combination.cpp`, the pixel arithmetic in
`engine/src/channels/lrgb.h`, the public part in `starbench/lrgb_combine.h`) gives a colour
image the lightness of a one-channel luminance image (L) and the colour of one-channel red, green
and blue images (R, G, B), with transfer curves for the lightness and the saturation and a
noise reduction of the colour. Unlike the functions above it is a process: it changes one
document, the colour image, as a step that undo takes back. It reads the other images as Linear
Fit reads its reference (see "Processes that read other images" in the engine overview): the
text parameters `luminance`, `red`, `green` and `blue` name them, each optional, and the context
gives them by name (`ExecutionContext::images`); it does not settle them (`settles_images` is
false), so a document keeps the result of its step. `lrgb_combine` makes a new image from red,
green and blue instead: it reads each named image once, applies the process to a black image of
their size with the header of the first image given (`result_metadata`; the caller may give the
headers, as the program gives those of the documents) and a HISTORY entry ("Starbench
lrgb_combination: M42_L M42_R M42_G M42_B, lightness 0.5, saturation 0.5"). The command line
applies the process to a colour image with `apply` (`--luminance L.fits`, files by path, as for
Linear Fit) and makes a new image with `lrgb`; Python has `lrgb_combine` (keywords `red`,
`green`, `blue`, `luminance`, `colour`, `parameters`, `names`) and the generated
`starbench.lrgb_combination(image)` for the image's own channels; the MCP tool `apply_process`
takes the names of open images among the parameters.

**Colour space.** The samples are taken as sRGB-encoded values with the primaries, the D65 white
and the transfer function of IEC 61966-2-1:1999, *Multimedia systems and equipment - Colour
measurement and management - Part 2-1: Default RGB colour space - sRGB*, as everywhere in the
program: linear RGB to CIE XYZ through the matrix of `channels/lightness.h`, normalised to the
white, and CIE 1976 L\*a\*b\* as CIE 15:2004, *Colorimetry*, 3rd edition, section 8.2.1, and
ISO/CIE 11664-4:2019, *Colorimetry - Part 4: CIE 1976 L\*a\*b\* colour space*, define it:
L\* = 116 f(Y/Yn) - 16, a\* = 500 (f(X/Xn) - f(Y/Yn)), b\* = 200 (f(Y/Yn) - f(Z/Zn)), with the
chroma C\* = sqrt(a\*² + b\*²) and the hue angle h = atan2(b\*, a\*) of CIE L\*C\*h. The lightness
of a one-channel sample l is that of the grey (l, l, l), as `replace_lightness` and
`extract_luminance` take it. The luminance of the ratio method is Y = 0.2126 R + 0.7152 G +
0.0722 B of the samples as they are (ITU-R BT.709-6).

**Method.** CIE L\*a\*b\* (the default, for stretched images), for every pixel:

1. The colour. Each of R, G, B that is given replaces its channel, multiplied by its weight; with
   Uniform RGB ranges the three weights are first divided by the largest of them. A channel
   without an image is the colour image's own.
2. The lightness. f(Y/Yn) moves the fraction w_L (Luminance weight) of the way to that of the
   luminance sample; with w_L = 1 the pixel takes the luminance image's L\*. Then L\*/100 goes
   through the midtones balance curve with m_L (Lightness).
3. The colour's chroma. a\* and b\* stay as the colour has them, smoothed first by the noise
   reduction if it is on; C\*/200 (the c of L\*c\*h\* as `split_channels` writes it) goes through
   the midtones balance curve with m_S (Saturation), and a\* and b\* are scaled by the same factor,
   so that h stays exactly.
4. Back through XYZ to linear RGB, encoded. With Keep within 0 to 1 a colour outside the range
   (widened to the colour's own samples and the new luminance, so that neither is cut) moves in
   linear RGB towards the grey of its luminance just as far as needed (`move_into_range`): L\* and
   the hue stay, the saturation drops. Without it nothing is limited.

The luminance ratio (for linear images) multiplies the colour of step 1 by Y'/Y, where Y' is Y
moved the fraction w_L of the way to the luminance sample: the pixel gets the luminance Y' and
keeps the ratios of its channels, and so hue and saturation in linear light. A pixel with Y <= 0
becomes the grey Y'. The range rule is that of step 4 on the samples; the transfers and the noise
reduction belong to L\*a\*b\* and are not used (their controls are hidden).

Match the luminance multiplies the luminance image by the ratio of the median of the colour's
own lightness sample (or Y) to its own median, before anything else, so that both have the same
brightness in the middle; when either median is not above 1e-8 nothing is matched, and the
messages say what was done. The midtones balance curve is the midtone transfer function of the
stretches, f(x) = (m - 1) x / ((2m - 1) x - m), continued beyond 0 and 1 along its tangents;
m = 0.5 is the identity bit for bit, lower values raise, higher ones lower.

The noise reduction works on the a\* and b\* planes of step 1's colour, each decomposed with the
starlet transform (`multiscale/starlet.h`); the noise sigma comes from the multiresolution
support (`multiscale/noise_estimate.h`), sigma_j = sigma e_j in layer j. The Smoothed layers
finest layers are taken away, except that in the Protected layers finest of them a coefficient
above 3 sigma_j stays (the colour of small stars). The lightness is not touched.

**Parameters.**

| Parameter | Range (default) | Meaning |
|---|---|---|
| `luminance`, `red`, `green`, `blue` | names (empty) | The other images: open images by name in the program, files on the command line; empty for none. |
| `method` | `lab`, `luminance_ratio` (`lab`) | CIE L\*a\*b\* for stretched images, or the luminance ratio for linear ones. |
| `lightness` | 0.001 to 0.999 (0.5) | Midtones balance of the new L\*; below 0.5 brighter. L\*a\*b\* only. |
| `saturation` | 0.001 to 0.999 (0.5) | Midtones balance of the chroma; below 0.5 more saturated. L\*a\*b\* only. |
| `luminance_weight` | 0 to 1 (1) | The share of the luminance image in the new lightness. |
| `match_luminance` | on, off (off) | Scale the luminance image to the colour's median brightness. |
| `red_weight`, `green_weight`, `blue_weight` | 0 to 1 (1) | Factors of the R, G, B images; unused for a channel without an image. |
| `uniform_rgb` | on, off (on) | Divide the three weights by the largest. |
| `chrominance_noise_reduction` | `off`, `on` (`off`) | Smooth a\* and b\* at the finest scales. L\*a\*b\* only. |
| `smoothed_layers` | 1 to 6 (4) | Starlet layers taken away. |
| `protected_layers` | 0 to 5 (2) | Of those, the finest that keep coefficients above 3 sigma; at most `smoothed_layers`. |
| `keep_in_range` | on, off (on) | Keep the result within 0 to 1 by lowering the saturation. |

The named images are each one channel of the size of the image; `check_images` refuses another
size ("register them onto each other first, and crop them alike"; there is no resampling) and
another number of channels, naming the image. A one-channel image is returned as it is when no
image is named, and refused (`check_size`) when one is.

**Linear images, special values, range.** L\*a\*b\* and the sRGB encoding are meant for
stretched samples; the description says so and offers the ratio method. The engine cannot tell a
linear image from a stretched one, so it does not warn. A pixel with a sample that is not finite,
in the image or in an input that takes part, is NaN in all three channels and takes no part in the
noise reduction (normalised convolution). With Keep within 0 to 1 the result lies within 0 to 1
where the colour's samples and the new luminance do (wider where they are wider); without it the
result is not limited. Results are computed in double precision, rounded once to float, and do not
depend on the number of threads. Progress: matching 15 %, noise reduction 60 % (when used), the
pixels the rest; the process stops between blocks when cancelled.

**Not on the GPU.** The pixel needs the sRGB transfer (a power), the cube root of L\*a\*b\* and the
hypotenuse of a\* and b\*, which a kernel reproduces only through the double-double functions of
the dynamic range compression kernel, within a tolerance, and the noise reduction needs the
starlet transform and a median on whole planes, which have no GPU path of their own. The process
runs on the CPU, and the CLI and the program say so as for any process without a GPU
implementation.

<!-- MOVED FROM docs/architecture.md 7729-7752 -->

**The other images in a step.** The step's parameters keep the names, so the history shows which
images were read; the step has no recipe (the history keeps its result, so undo and redo need the
images no more); a replay (`process_sequence`, `Document::replay`) reads the images of those
names again where the context gives images, and is refused where it does not; a process icon
keeps the names and reads the images open under them when it is applied. The process cannot be
an adjustment layer, since a layer would read the other images at every render.

**Tests.** `tests/lrgb_combination_test.cpp`: the midtones balance curve (identity at 0.5, the
tangents, monotony); the image's own lightness, or its own R, G, B, give the image back within
2e-6, as do no images; the result's L\* is the luminance's within 2e-6, and a weight of 0.25 a
quarter of the way within 1e-3; the lightness transfer follows the curve within 1e-3; the hue
stays within 1e-4 rad while the chroma follows its curve within 2e-3; weights and uniform ranges
(bit for bit against the halved image); a channel without an image is the image's own; the
refusals and their messages; the noise reduction on a flat grey with colour noise (sigma 0.02):
the spread of a\* falls from 3.73 to 0.58 and of b\* from 3.65 to 0.56 (below a fifth) while
L\* moves less than 1e-3, and a coloured star of 4 x 4 pixels keeps about half its chroma with
two protected layers (41 of 76) and almost none without (2.2); NaN and infinities; equal results
for 1 and many threads, both methods, with matching and noise reduction; the ratio method on a
doubled luminance within 1e-6 and its range rule; matching a luminance three times as bright
gives the image back; `check_images` for both `lrgb_combination` and `linear_fit`, and the
refusals of a name the context does not give and of no images at all; `lrgb_combine` with the
header and HISTORY, each image read once; and a step that keeps the name, undo, redo, a replay on
another image that reads the image again (and is refused without images), and no adjustment
layer. The catalogue-wide tests of `process_test.cpp` cover it as every process.

## What is reconstruction

<!-- MOVED FROM docs/architecture.md 7679-7696 -->

**What is reconstruction.** [Siril RGB Composition][siril-rgbcomp] describes replacing
lightness in CIE L\*a\*b\*. For stretched images Starbench offers lightness and chroma
transfers and optional chrominance noise reduction. A balance of 0.5 is neutral.
Lower values brighten the image or increase chroma at constant hue.
Starbench makes the following choices in `channels/lrgb.h` and `processes/lrgb_combination.cpp`:

- the curve of each transfer (the midtone transfer function on L\*/100 and on C\*/200, with
  tangents beyond 0 and 1);
- the luminance weight as the share of the luminance in f(Y/Yn), not a factor of the luminance
  image;
- Uniform RGB ranges as division by the largest weight;
- the order of noise reduction and saturation (noise first), the wavelet (starlet, B3 spline),
  the noise estimate (from the multiresolution support) and the use of each layer's
  noise width in the protection test,
- the range rule (towards the grey of the luminance in linear RGB).

The luminance ratio and the median match follow published ideas of two open-source programs
(GPL-3.0); no code of theirs is used.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU lrgb_combination -->

The process runs on the CPU only.

<!-- END GENERATED GPU lrgb_combination -->

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 7714-7727 -->

**Reference documents.** [U.-L. Pen, p. 2][pen-filter] gives three noise widths as
an example of a wavelet threshold. Other sources include the replies in the PixInsight Forum
(Pleiades Astrophoto) by Juan Conejero on 5 May 2009 in the
thread *L-(L)RGB Combines*
(https://pixinsight.com/forum/index.php?threads/l-l-rgb-combines.1092/), of 26 October 2010 in
*LRGB combination* (https://pixinsight.com/forum/index.php?threads/lrgb-combination.2409/) and
of 17 January 2011 in *Brain dead, I think*
(https://pixinsight.com/forum/index.php?threads/brain-dead-i-think.2667/), and the thread *LRGB
Blows Up Star Colors while Channel Combination Does Not?* of October 2023
(https://pixinsight.com/forum/index.php?threads/21958/); the tutorial *Combining Monochrome R, G
and B Images into a Colour RGB Image and applying Luminance* of Light Vortex Astronomy
(https://www.lightvortexastronomy.com, no longer served, read in the copy of 2023-03-28 at
https://web.archive.org); and the documentation of two open-source programs on RGB composition
and luminance recombination.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15170, 15171 -->

[siril-rgbcomp]: https://siril.readthedocs.io/en/latest/processing/rgbcomp.html
[pen-filter]: https://arxiv.org/pdf/astro-ph/9904170#page=2

## See also
