<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Combine Channels, Split Channels, Extract Luminance

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

## Method

## Narrowband processes

<!-- MOVED FROM README.md 874-923 segment 3 -->

Dual-Band Separation,
a process too, takes H-alpha and O III of a dual-band image apart, and Continuum Subtraction
keeps only the line of a narrowband image (see below).

## Channels

<!-- MOVED AND REWORDED FROM docs/architecture.md 7331-7390; 7391-7392 segments 1, 2 reworded, 3; 7393-7402; 7403-7404 segments 1, 3; 7405-7406 -->

`starbench/channels.h` (`engine/src/channels/channels.cpp`) makes colour images from one-channel
images and takes them apart again. These are not processes: a process changes one document,
while combining reads several images and splitting makes several, so they are functions of their
own, offered by the command line (`combine-channels`, `split-channels`, `extract-luminance`),
Python (`combine_channels`, `replace_lightness`, `split_channels`, `extract_luminance`,
`channel_presets`, `channel_filters`, `colour_spaces`, `image_filter`, `colour_weights`,
`colour_of_weights`) and File › Channels in the program, whose commands the tool panel and the
Process menu list as well (group Channels). Add Narrowband, a process, puts a one-channel image in
a colour into a colour image (below).

**Colour space.** The program assumes the primaries and the D65 white of sRGB and BT.709 for
every colour image and has no colour management: the luminance weights 0.2126, 0.7152, 0.0722 of
ITU-R BT.709-6 (2015) are used by the brightness of blending, Saturation and Curves
(`processes/brightness.h`), and the same assumption is made here. A linear image is taken as
linear sRGB, a stretched image as sRGB-encoded; what the samples were measured through is not
known to the engine.

**Combining.** A `ChannelMix` gives each of red, green and blue one weight per source:

    C(x, y) = sum over sources s with w[C][s] != 0 of  w[C][s] * S_s(x, y)

summed in double precision in the order of the sources (the first term starts the sum, so -0
stays -0) and rounded once to float; a channel with a single weight of 1 is a copy of its source,
bit for bit, so plain red, green and blue is exact. A source with weight 0 is left out of the
channel, together with its NaN samples; any other NaN or infinity follows IEEE 754. Weights may be
negative (a continuum subtraction) and need not sum to 1: the mix is used as it stands, as
narrowband combinations are usually written (for example R = Ha, G = 0.5 Ha + 0.5 OIII, B = OIII).
The sources must have one channel each and the same size; otherwise the message names the image,
both sizes, and says to register the frames onto each other first. A channel to which no source
contributes, a weight that is not finite or a row of the wrong length are refused with their
message (`ParameterError` for the mix). The result's header is that of `result_metadata` for
the contributing sources in the order they first contribute (see "Images made from images" under
World coordinates): the astrometric solution of solved sources that agree, the keywords they agree
on without FILTER and NCOMBINE; then HISTORY entries that name each channel's sources and weights
("red = 0.5 x Ha.fits + 0.5 x SII.fits"). A source may give its header apart from its samples
(`ChannelSource::metadata`), as the program does for the composite of an open image, which has
none. Why a solution was not carried over goes to the context's messages: the program's console
and the command line's warnings.

**Presets** are a table (`channel_presets`): each names the filters that feed red, green and blue
with their weights, and is named by what it maps (rgb; sho, hso and hoo; h_ho_o for green as half
H-alpha and half O III; hs_o_o for red as half H-alpha and half S II; letters as in
`channel_mix_letters`, which also names results: "SHO", "H[HO]O"). `preset_channel_mix` turns a
preset into a mix for sources whose filters are known and refuses, naming the filter, when one is
missing or marked twice. A source's filter is the one its header records (FILTER), recognised by
`recognise_channel_filter` from the usual spellings (R, Red, L, Lum, Ha, H-alpha, Hα, O3, OIII,
S2, SII, with a band width such as "3nm" after it left aside); otherwise the user's assignment
(the command line's `ha=file`, the program's filter of a row).

**Colours of sources.** A `ChannelColour` (hue, strength, saturation) is a way to state a
source's three weights, not a second arithmetic: `channel_colour_weights` gives

    h = hue mod 360, i = floor(h / 60), f = h / 60 - i
    pure p: i = 0 (1, f, 0), 1 (1 - f, 1, 0), 2 (0, 1, f),
            3 (0, 1 - f, 1), 4 (f, 0, 1), 5 (1, 0, 1 - f)
    w = strength x (p + (1 - saturation) (1 - p))

the colour of the hexcone of A. R. Smith ("Color gamut transform pairs", SIGGRAPH 1978) at the
value 1: 0 red, 60 yellow, 120 green, 180 cyan, 240 blue, 300 magenta, and towards white as the
saturation falls (0 gives equal weights). The weights are not scaled to equal brightness: a yellow
source weighs the strength in red and in green, twice a red one in sum. That is what makes every preset a set of colours whose weights are the
preset's bit for bit: SHO is S II at 0, H-alpha at 120 and O III at 240; HOO H-alpha at 0 and
O III at 180; h_ho_o H-alpha at 30 (1, 0.5, 0) and O III at 210 (0, 0.5, 1); hs_o_o H-alpha and
S II at 0 with the strength 0.5 and O III at 180. `channel_colour_of_weights` is the inverse (the
strength the largest weight, the saturation (largest - smallest) / largest, the hexcone's hue; 0
for a grey), defined for weights from 0 and giving them back within rounding, exactly for those
of the presets; `preset_channel_colours` gives a preset's colours for sources of known filters;
`colour_channel_mix` the mix of a list of colours, refusing a hue that is not finite, a strength
that is not a finite number from 0 or a saturation outside 0 to 1 (`channel_colour_problem`,
naming the source). Negative weights, such as a continuum subtraction, are no colour: they stay
weights. Hue and strength are the settings of a source; the saturation is there for a colour
mixed towards white (a paler O III, the colour of stars that otherwise turn one hue), and the window keeps it as the weights give it. The result of a combination
with colours records its weights as every mix does: HISTORY entries with the weights, FILTER_R,
FILTER_G, FILTER_B where one source makes a channel.

<!-- MOVED FROM docs/architecture.md 7408-7421 segment 8 -->

The command line takes
colours as `--colours "hue[:strength[:saturation]],..."` per image; Python as
`colours=[hue or (hue, strength[, saturation]), ...]`, with `colour_weights` and
`colour_of_weights`, and `channel_presets()` gives each preset's colours.

<!-- MOVED FROM docs/architecture.md 7532-7543 -->

**Splitting and extracting.** `split_channels` gives three one-channel images that are the
channels bit for bit, with the image's keywords (the astrometric solution too, since the pixels
stay where they are) and a HISTORY entry ("the red channel of M42"), so splitting and combining
again with the plain mix gives the image back exactly.
`extract_luminance` gives the lightness (the grey with each pixel's L\*, the counterpart of
`replace_lightness`: putting it back at strength 1 returns the image within rounding) or the
linear luminance 0.2126 R + 0.7152 G + 0.0722 B, for linear images. Both are offered, because a
stretched image wants the first and a linear one the second.

**Determinism.** Every pixel is computed from its own samples, in blocks of a fixed size on the
threads of `detail::parallel_for`, in double precision with one rounding to float; the results do
not depend on the number of threads (tested with 1, 7, 8 and 9).

<!-- MOVED FROM docs/architecture.md 14581-14651 -->

File › Channels (`channel_commands.{h,cpp}`) holds Combine Channels..., Split Channels... and
Extract Luminance; the lightness of an image is the L\* of Split Channels in CIE L\*a\*b\*, with
the other two components left out. They are in the File menu next to Duplicate because, like it,
they make new images and change none. Since users look for them among the processes, the tool panel
and the Process menu list them too, in the group Channels, and run them through the same
`ChannelCommands::run` (see the tool panel above); File › Channels stays as it is, as the place of
commands that make images, and is no copy beside the Process menu.

- **Split and extract** act on the active image if it has three channels (otherwise the entries
  are off, and the command says why in the status line). They take the image as its window shows
  it without the display stretch: the composite of all its layers, as `ImageSession::image()`
  gives it; a layered image is therefore split as it looks, not layer by layer. The work runs on
  the program's thread pool; each result opens as a new image in a window of its own, named
  after its source ("M42_R", "M42_G", "M42_B", "M42_lightness", "M42_luminance", made unique;
  a source the user named with an extension, "M42.fits", loses it by `name_without_extension`),
  not saved, and the console says what was made and how long it took.
- **Combine Channels** is one floating window of the workspace (`channel_dialog.{h,cpp}`), as
  Preprocessing is; chosen again it comes to the front. The Palette chooses a preset or a custom
  mix. Sources are rows of a filter and an image: the image list offers the open one-channel
  images by name (following the workspace as images open, close or change) and files that are not
  open (read on the pool when chosen). A preset makes one row per filter it needs and fills each
  with the image whose header (FILTER) or name says that filter ("Ha" in "M42_Ha_300s.fits"; a
  single letter only as the last word, as in the "M42_R" that Split makes, so that split channels
  go back together by the RGB preset); an image chosen before for the same filter stays. In RGB
  each row ends in the colour of its source (`ChannelColour`): a swatch (`hue_swatch_colour` of
  `style.h`), the hue in whole degrees as a number with a slider beside it (page steps of 30
  degrees, the number wraps from 360 to 0) and the strength from 0 to 4, the range of the
  weights; the saturation of the row's weights is kept when its hue or strength changes. A
  preset fills the colours from its weights (`channel_colour_of_weights`), and a changed colour
  writes the row's weights and makes the mix custom. Weights, a check box, shows the Mix on
  demand (hidden at first): a table with the rows red, green and blue and a column per source;
  a preset and the colours fill it, and editing a weight makes the mix custom and gives its row the
  colour of its weights; a row with a negative weight has no colour, its swatch shows the
  workspace grey and its colour controls are off until its weights are a colour again. The table
  holds three decimals, so a hue typed by hand comes back from the table within a fraction of a
  degree; the presets' colours are exact. Outside RGB the colour controls are hidden with the
  filters and the table is shown, Weights disabled: it is then what says which image makes which
  component. Lightness from takes the lightness of another
  one-channel image with a strength from 0 to 1 (`replace_lightness`). A line in the problem
  colour says why Combine is not possible: an image to choose, a file that could not be read, a
  filter the palette needs, or the engine's message for images of different sizes (with the
  advice to register them first). The picture at the right is the result made from reduced
  sources: the middle pixel of each block for the statistics, whose suggested display stretch is
  applied to block means, so that it looks as the image window will show the result. Combine
  runs on the pool; the result opens as a new image, not saved, named by its letters ("RGB",
  "SHO", "LRGB" with the lightness), and the console gives its mix and time. The Colour space
  above the palette chooses what the sources are: RGB, or the components of HSV, HSI, CIE XYZ,
  CIE L\*a\*b\* or CIE L\*c\*h\*. In another space there are three rows, labelled with the
  components (each explains its mapping to 0..1 under the pointer) in the place of the filters,
  which are hidden there and keep their values for RGB: a filter "Red" beside "Hue" would read as
  the component's source. The weights stay in place, disabled, as the 1s each component takes,
  with the components as their rows and columns, so that nothing in the window names red, green
  or blue and the window does not change its size; the palette, Add Source and Remove are
  disabled with their values and say under the pointer that they apply in RGB only, as is
  Lightness from in CIE XYZ, L\*a\*b\* and L\*c\*h\*. Choosing a space gives each component the
  open image whose name ends in its suffix as its last word, as Split names them ("M42_H",
  "M42_a"; `component_in_name`, which tells the cases apart, so that the b\* of "M42_b" is no blue
  and the h\* of L\*c\*h\* no hue), else the image its row had; images that open while the window
  is open (a split made meanwhile) fill the rows that have none, by their suffixes or, in RGB,
  by their filters, one mechanism for both (`suggested_key`, `fill_empty_rows`). A preset chosen
  meanwhile is kept for RGB; going back to RGB gives the rows and mix of RGB again, with the
  images chosen meanwhile for the first rows, but not those found by their suffixes, which are
  components and no channels. The result is named by the suffixes of the components ("HSV",
  "Lab") and its history starts with "Copy of the combination of M42_H, M42_S and M42_V as HSV".
  The window keeps no choices between runs, the space included. Split Channels opens a window
  (`channel_split_window.{h,cpp}`) for the active colour image: the colour space, a box per
  component to leave it out, and a field per component for the name of its image, which left
  empty is the image's name with the component's suffix ("M42_L", "M42_a", "M42_b"); a
  component's history starts with "Copy of a* of M42 in CIE L*a*b*". The window has the size
  its contents need and follows the active image. A command that cannot act (no image, or one
  that is not a colour image) says so in the status line and in the console.

## History

<!-- MOVED FROM docs/architecture.md 14668-14671 -->

- **History.** A made image has no file and no history of its own yet: it is opened as a copy of
  a session named after its origin, so its history starts with "Copy of the red channel of M42"
  or "Copy of the combination of SII, Ha and OIII"; its header carries the engine's HISTORY
  entries, which name the sources by their image names too.

## MCP

<!-- MOVED FROM docs/architecture.md 14672-14675 -->

- **MCP.** The MCP server has no tools for the commands on channels: its tools are processes on
  one image, and these commands read and make several. LRGB Combination is a process:
  `apply_process` takes the names of open images in its parameters `luminance`, `red`, `green`
  and `blue`, as it takes the reference of `linear_fit`, and Add Narrowband the name in `source`.

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 7408-7421 segments 1 reworded, 2, 3 reworded, 4, 5 reworded, 6 reworded, 7 -->

Read: Siril's RGB composition (free-astro team,
GPL-3.0-or-later, `src/gui-gtk4/compositing.c` of https://gitlab.com/free-astro/siril, read on
2026-12-11) and Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
https://github.com/setiastro/setiastrosuitepro, `narrowbandintegration.py`, version 2.2.3). Starbench does not normalise a colour's weights to equal brightness and
offers no such choice. Starbench names its own choices (hue in degrees, strength as the largest
weight, saturation towards white); no code of either program is used.

<!-- MOVED FROM docs/architecture.md 7423-7430 -->

**Reference documents** (colours of sources and Add Narrowband). The thread "New script:
NBColourMapper" of the PixInsight Forum (Pleiades Astrophoto), from 19 September 2023, by Mike
Cranfield, https://pixinsight.com/forum/index.php?threads/new-script-nbcolourmapper.21673/, and his
page https://cosmicphotons.com/scripts/; the thread "Are narrowband and RGB workflows mutually
exclusive?" of the PixInsight Forum, post by JoLo of 30 October 2015,
https://pixinsight.com/forum/index.php?threads/are-narrowband-and-rgb-workflows-mutually-exclusive.8845/;
[Siril RGB Composition][siril-rgbcomp] on assigning colours to narrowband images.
The script's code was not read. No option set, wording or layout was taken over.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15170 -->

[siril-rgbcomp]: https://siril.readthedocs.io/en/latest/processing/rgbcomp.html

## See also
