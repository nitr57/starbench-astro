<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Add Narrowband

This page holds text moved from the former documentation and is not rewritten yet.

`add_narrowband` · Menu: Channels · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 874-923 segment 4 -->

Add Narrowband, a process as well, puts
a one-channel image such as H-alpha or O III into a colour image in a colour you choose by hue
and strength, as one step of that image's history: Add for linear images, Screen for stretched
ones, Lighten where it should only brighten; the source's sky level is measured and taken off
first, so that it does not tint the image.

<!-- MOVED FROM docs/architecture.md 14676-14679 -->

- **Add Narrowband** is a process window of its own, built from the declaration as every process
  window is: Source lists the open images, Hue and Strength are number and slider rows,
  Blend a choice, Source background and Saturation under Fine tuning; Preview shows the
  result on the target while the settings change, as for LRGB Combination.

## Parameters

<!-- BEGIN GENERATED PARAMETERS add_narrowband -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Source | `source` | | text of at most 1024 bytes: the name of an image | empty | The one-channel image to add, such as the H-alpha or O III stack, chosen by name among the open images in the program, or as a file path on the command line. It must have the colour image's width and height.<br>Examples: `M42_Ha` |
| Hue | `hue` | | real number from 0 to 360 ° | `0` ° | The colour of the source on the colour wheel, in degrees: 0 red (H-alpha, S II), 60 yellow, 120 green, 180 cyan, 210 turquoise blue (O III), 240 blue, 300 magenta. 0 by default. |
| Strength | `strength` | | real number from 0 to 4 | `1` | How strongly the source goes in, from 0 to 4: the weight of the strongest channel of its colour. 1, the default, adds it as it is; 2 twice as bright. |
| Blend | `blend` | | one of `add`, `screen`, `lighten` | `add` | How the coloured source combines with the image: Add for linear images (the default), Screen for stretched images, Lighten only where it is brighter.<br>`add` (Add (linear)): Each channel plus the coloured source: light adds, so this is the arithmetic of linear images. Stretch after.<br>`screen` (Screen (stretched)): As two exposures on one frame: brightens, never beyond white. For stretched images within 0 to 1.<br>`lighten` (Lighten): Each channel becomes the coloured source where that is brighter and stays elsewhere: a channel that already holds the line's light does not count it twice. |
| Source background | `background` | Fine tuning | one of `measured`, `none` | `measured` | Measured (the default): the source's sky level is measured and taken off, so that it does not tint the image. None: the source is used as it is, for one whose background is removed already.<br>`measured` (Measured): The median of the source's sky, stars and nebula left out, is taken off before it is added.<br>`none` (None): The source is added as it is: its background must be 0 already. |
| Saturation | `saturation` | Fine tuning | real number from 0 to 1 | `1` | The purity of the colour, from 0 to 1: at 1, the default, the pure colour of the hue; lower values mix it towards white, so that the source goes into the other channels too; at 0 it goes into all three alike. |

<!-- END GENERATED PARAMETERS add_narrowband -->

## Method

<!-- MOVED FROM docs/architecture.md 7756-7814 -->

`add_narrowband` (`engine/src/processes/add_narrowband.cpp`, `starbench/narrowband_colour.h`) puts a
one-channel image, such as an H-alpha or O III stack, in a colour into a colour image in one step:
H-alpha in red into an RGB image, O III in turquoise. It is a process on the colour image whose
parameter `source` names the one-channel image (`TextParameter::names_image`), which it reads
through `ExecutionContext::images` as LRGB Combination and Pixel Math read theirs: in the program an
open image (the process window lists them), on the command line a file (`apply add_narrowband in
out --source Ha.fits`), in Python `add_narrowband_image(image, source, ...)`, over MCP
`apply_process` with the name of an open image. Its result depends on the source throughout, so it
does not settle the image it reads (`settles_images` false): the step is one entry of the image's
history, undone and redone like any other without the source, and a replay or a process icon reads
the image of that name again. It cannot be an adjustment layer. Without a source the image stays as
it is, with a caution.

The colour is that of Combine Channels (`channel_colour_weights` above): w_k = strength x the
hexcone colour of the hue, mixed towards white by the saturation (Fine tuning). Per channel k with
w_k != 0, v = w_k (s - b) with s the source's sample and b its background level, in double
precision, rounded once to float, by the setting Blend (`blend`; not `combination`, which the
Python Document reserves for its own argument):

    add       x_k + v                                   linear images (the default)
    screen    x_k + c (1 - x_k), c = v limited to 0..1  stretched images
    lighten   max(x_k, v)                               only where it brightens

A channel with w_k = 0 is copied bit for bit, as is every sample where screen's c is 0 or lighten
keeps the channel. Adding is the arithmetic of linear data, where light adds; it may take bright
parts above 1, which the stretch that follows handles, and it is the default. Screen is the
combination of two exposures on one frame: a colour image within 0 to 1 stays within it, which is
what a stretched image needs. Lighten takes the coloured source only where it is brighter than the
channel: a broadband channel already holds the line's light, which adding counts twice; it suits
both kinds of data. Added to an image of zeros, a source in a colour gives what Combine Channels
gives with that colour, bit for bit (tested).

The background. A source's sky added in a colour would tint the whole image. With Source
background Measured (the default) b is the clipped median of neutral_background (E. Bertin and S.
Arnouts, A&AS 117, 1996, 393: the median and 1.4826 MAD of the samples up to 1, then of those
within 3 widths of the median, until the set or the level settles; P. J. Rousseeuw and C. Croux,
JASA 88, 1993): stars and nebula drop out, b is taken off, the sky then adds nothing on average and
its noise stays (nothing is clipped). The messages say the level. With None the source is used as
it is, for a source whose background is removed already (a continuum-subtracted line, a gradient
removal to 0). The help tells the user: linear colour image and linear, background-free or
measured source with Add, then stretch; stretched images with Screen; Lighten for either.

Special values: a NaN in the source makes the channels its colour reaches NaN; a NaN in the image
stays; infinities follow the formulas (add gives infinity, screen 1, lighten infinity); a sum too
large for a float becomes infinite. Sizes: the source must have one channel and the image's width
and height (`check_images`: the same message as for LRGB Combination and Linear Fit, with the
advice to register), the image three channels (a one-channel image is refused with the advice to
use Combine Channels). Every pixel is computed from its own samples in blocks of a fixed size, so
the result does not depend on the number of threads; it runs on the CPU.

Why a process and not a source of Combine Channels. Of the two ways, (a) Combine
Channels taking one colour image as a base besides one-channel sources would make a new image,
leaving the colour image and its history behind, and would need a second kind of source in the
window, the command line and Python; (b) a process on the colour image that reads the other image
by name keeps the image, its history and undo, and the process mechanism carries it as it carries
LRGB Combination and Linear Fit (`uses_images`, a document keeps the result of the step, process
icons, the command line's `apply` with files, MCP's `apply_process` with open images), with a
preview in its window. Starbench does (b). (a) can be had with (b): the image a combination made,
then Add Narrowband on it.

<!-- MOVED FROM docs/architecture.md 7825-7838 -->

**Tests.** `tests/add_narrowband_test.cpp`: the declaration, and the image left as it is without a
source; add in red and in hue 210 at strength 2 against sums by hand, values above 1 kept and
channels of weight 0 bit for bit; a source in a colour added to zeros equal to Combine Channels
with that colour; screen and lighten against values by hand, screen within 0 to 1 at strength 4;
the measured background of a sky with a nebula (its level in the messages, the sky adding nothing,
and None tinting by the sky); NaN, infinities and overflow in each combination; sizes, channels,
a missing name and no images refused with their messages, before anything is read as well; equal
results for 1, 7, 8 and 9 threads; and a document step that keeps the name, undo, redo and no
adjustment layer. `tests/channel_colours_test.cpp`: the six principal hues, turns either way,
hues between (30, 100, 210, 330), strength and saturation, weights back to colours, the presets as
colours equal to the presets as weights bit for bit, the refusals, and a combination with colours.
`app/tests/channels_test.cpp` and `app/tests/add_narrowband_window_test.cpp`, the command line
(`tests/CMakeLists.txt`) and `python/tests/test_channels.py` cover the window, `--colours`,
`colours=`, `add_narrowband_image` and the process applied with a file.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU add_narrowband -->

The process runs on the CPU only.

<!-- END GENERATED GPU add_narrowband -->

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 7816-7823 segments 1 reworded, 2, 3 reworded, 4, 6 -->

Read (sources above, under Channels): Siril's composition and Seti Astro Suite Pro's narrowband integration (`narrowbandintegration.py`, its `_screen` of `a + b - ab`). Published
HaRGB recipes (reference documents above, under Channels) add the brightened line less its median
to red, screen it into a stretched image, or take the larger of the two. Add, Screen and Lighten
with a measured background are those three arithmetics; no code of any program is used.

## See also
