<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Combine Channels, Split Channels, Extract Luminance

Combine Channels makes one colour image from separate images in grey, such as those taken through
red, green and blue or through narrowband filters. Split Channels takes a colour image apart into
images in grey, and Extract Luminance gives the brightness of a colour image as an image of its own.

## When to use it

- You took red, green and blue, or narrowband lines such as Hα, O III and S II, with a monochrome
  camera and stacked each filter by itself. Combine Channels puts the stacks together, with a palette
  such as SHO or HOO, with colours you choose, or with a table of weights.
- You want to work on one channel, or on hue, saturation or lightness alone. Split the image, work on
  the part, and combine the parts again.
- You need the brightness of a colour image, for example for a mask, or to sharpen it by itself and
  put it back.

The images must show the same stars at the same pixels. Stacks made apart from each other are first
put onto each other, as [Channel alignment](channel_alignment.md) describes.

For other tasks:

- [LRGB Combination](../processes/lrgb_combination.md) for a luminance with a colour image, with
  control over lightness and saturation.
- [Add Narrowband](../processes/add_narrowband.md) to put one narrowband image into a finished colour
  image.
- [Dual-Band Separation](../processes/dual_band_separation.md) to take Hα and O III of a dual-band
  filter on a colour camera apart.
- [Continuum Subtraction](../processes/continuum_subtraction.md) to keep only the light of the line
  in a narrowband image.

## In the program

The three commands are in the menu File › Channels, and again in the group **Channels** of the
Process menu and of the Processes panel. They make new images and change none. Each result opens in a
window of its own and is not saved yet. An open image is read as the composite of all its layers,
without the display stretch.

### Combine Channels

**Palette** chooses which filter goes where. A palette makes one row for each filter it needs, and
the window looks for the open image that belongs in each row: by the filter in its header, or by its
name, as in `M42_Ha_300s` or `M42_R`. You can choose another open image or a file.

| Palette | Red | Green | Blue |
|---|---|---|---|
| `rgb` | red | green | blue |
| `sho` | S II | Hα | O III |
| `hso` | Hα | S II | O III |
| `hoo` | Hα | O III | O III |
| `h_ho_o` | Hα | half Hα, half O III | O III |
| `hs_o_o` | half Hα, half S II | O III | O III |

The table names the palettes as the command line and Python do.

Each row has the colour its image gets: a swatch, the hue in degrees and the strength from 0 to 4. The
check box **Weights** shows the same mix as a table, with the share of each image in red, green and
blue from −4 to 4. Colours and weights are two views of one mix: a change in one changes the other,
and the palette becomes **Custom mix**. A row with a negative weight has no colour, so its colour
controls are switched off. **Add Source** adds an image to the mix.

**Lightness from** takes the lightness of one more image in grey, such as a deep luminance, and
**Strength** says how much of it. The picture at the right is a reduced preview, brightened for the
screen. If the images cannot be combined, a line in the window says why. The window starts with its
defaults each time it is opened.

With **Colour space** set to another space than RGB, the three rows are the components of that space:
hue, saturation and value, for example. The window finds images by the suffixes that Split Channels
gives them. Palettes, colours and weights do not apply there, and **Lightness from** is off where the
space has a lightness of its own (CIE XYZ, CIE L\*a\*b\* and CIE L\*c\*h\*).

### Split Channels

The window follows the active image, which must have three channels. Choose the colour space, clear
the box of a component you do not need, and type names if the suggested ones do not suit you. Without
a name, an image is called like its source with a suffix:

| Colour space | Identifier | Suffixes |
|---|---|---|
| RGB | `rgb` | `_R`, `_G`, `_B` |
| HSV | `hsv` | `_H`, `_S`, `_V` |
| HSI | `hsi` | `_H`, `_S`, `_I` |
| CIE XYZ | `xyz` | `_X`, `_Y`, `_Z` |
| CIE L\*a\*b\* | `lab` | `_L`, `_a`, `_b` |
| CIE L\*c\*h\* | `lch` | `_L`, `_c`, `_h` |

### Extract Luminance

The command works at once on the active image, which must have three channels, and gives the image
`<name>_luminance`. This is the linear luminance, which suits an image that is not stretched yet. For
the lightness of a stretched image, use Split Channels in CIE L\*a\*b\* and keep only L\*.

## Method

1. Combining takes, for each of red, green and blue, the weighted sum of the images. The weights are
   used as they are, whatever they add up to. A colour given to an image is turned into three weights
   first.
2. In another colour space each component takes exactly one image, with the weight 1. One image may
   serve two components. The components are then turned into red, green and blue. A sum of two hues is
   no colour of either image, so other mixes are refused.
3. If a lightness image is given, the lightness of the result is replaced by it, and the colour is
   kept.
4. Splitting in RGB copies the three channels. In another space it computes the three components of
   each pixel, scaled to 0 to 1.
5. Extracting gives one number for each pixel: the luminance, which is a weighted sum of the linear
   channels, or the lightness, which follows the eye and suits stretched images.

The lightness is meant for stretched images. On linear data it is still defined, but the lightness of
a dark sky is then very small. The usual order is to stretch the colour image and the luminance first
and to combine them afterwards.

## Mathematics

| Symbol | Meaning |
|---|---|
| $S_s$ | sample of source image $s$ at one pixel |
| $c$ | output channel: red, green or blue |
| $w_{c,s}$ | weight of source $s$ in channel $c$ |
| $C_c$ | sample of the result in channel $c$ |
| $\theta$ | hue in degrees |
| $h$ | hue brought into one turn, from 0 up to 360 |
| $i$, $f$ | sixth of the colour circle and the place in it, $0 \le f < 1$ |
| $p_c$ | share of channel $c$ in the pure colour, from 0 to 1 |
| $a$ | strength of the colour, at least 0 |
| $q$ | saturation of the colour, from 0 to 1 |
| $M$, $m$ | largest and smallest of the three weights of a source |

### The mix

$$
C_c = \sum_{s \thinspace : \thinspace w_{c,s} \ne 0} w_{c,s} \thinspace S_s
$$

Code: `engine/src/channels/channels.cpp`, function `combine_channels`.
Starbench's choice: the weights are used as they stand and are not normalised, because narrowband
mixes are usually written this way, for example green as 0.5 Hα + 0.5 O III.

The sum is computed in double precision, in the order of the sources, and rounded once to a 32-bit
float. A channel that takes one source with the weight 1 is a copy of it, bit for bit.

### From a colour to weights

$$
h = \theta \bmod 360, \qquad i = \lfloor h/60 \rfloor, \qquad f = h/60 - i
$$

$$
(p_R, p_G, p_B) = \begin{cases}
(1, f, 0) & i = 0 \cr
(1 - f, 1, 0) & i = 1 \cr
(0, 1, f) & i = 2 \cr
(0, 1 - f, 1) & i = 3 \cr
(f, 0, 1) & i = 4 \cr
(1, 0, 1 - f) & i = 5
\end{cases}
$$

Code: `engine/src/channels/channels.cpp`, function `channel_colour_weights`.
Source: [S1].

So 0 is red, 60 yellow, 120 green, 180 cyan, 240 blue and 300 magenta. Strength and saturation then
give the weights of the source $s$:

$$
w_{c,s} = a \thinspace \bigl(p_c + (1 - q)(1 - p_c)\bigr)
$$

Code: `engine/src/channels/channels.cpp`, function `channel_colour_weights`.
Source: [S1] for the step towards white; the factor $a$ is Starbench's choice: the weights are not
scaled to equal brightness, so that every palette is a set of colours whose weights are those of the
palette, bit for bit.

A yellow source therefore counts with the full strength in red and in green, twice as much in sum as
a red one. The palettes as colours:

| Palette | Hue of each filter |
|---|---|
| `rgb` | red 0, green 120, blue 240 |
| `sho` | S II 0, Hα 120, O III 240 |
| `hso` | Hα 0, S II 120, O III 240 |
| `hoo` | Hα 0, O III 180 |
| `h_ho_o` | Hα 30, O III 210 |
| `hs_o_o` | Hα 0 and S II 0, each with strength 0.5; O III 180 |

### From weights to a colour

When you edit the table of weights, the window finds the colour that belongs to them:

$$
a = M, \qquad q = \frac{M - m}{M}
$$

$$
h = 60 \cdot \begin{cases}
\dfrac{w_G - w_B}{M - m} & M = w_R \cr
2 + \dfrac{w_B - w_R}{M - m} & M = w_G \cr
4 + \dfrac{w_R - w_G}{M - m} & M = w_B
\end{cases}
$$

Code: `engine/src/channels/channels.cpp`, function `channel_colour_of_weights`.
Source: [S1].

If the largest weight occurs twice, the first case that holds counts. A negative $h$ has 360 added.
Three equal weights are a grey with the hue 0. Three weights of 0 give the strength 0, the hue 0 and
the saturation 1. Negative weights are no colour.

### Colour spaces, lightness and luminance

The formulas are on the page [Colour spaces](../methods/colour-spaces.md): the components and their
scales under [Components as images](../methods/colour-spaces.md#components-as-images), **Lightness
from** and the extracted lightness under
[Replacing the lightness](../methods/colour-spaces.md#replacing-the-lightness), and the weights of
the luminance under [Luminance](../methods/colour-spaces.md#luminance). The preview is brightened by
the rule of the [display stretch](display_stretch.md).

## Edge cases, NaN and colour

**Refused.** Combining needs images with one channel each and the same size. It stops with a message
that names the image otherwise, and for a channel that no image goes into, a weight that is not a
finite number, or a palette whose filter is missing or given twice.

**NaN.** A source with the weight 0 is left out of the channel, so its samples without a value (NaN)
do no harm there. Any other NaN makes the result NaN in that channel, and infinite samples stay
infinite or become NaN by the usual rules of floating-point numbers. Replacing the lightness, and
splitting or combining in another space than RGB, give NaN in every channel or component of a pixel
if one of its samples is NaN or infinite. Extract Luminance gives NaN where a channel is NaN.

**Values outside 0 to 1** are kept by a mix; nothing is clipped.

**Colour.** The program treats a colour image as sRGB with the D65 white, a linear one as linear
sRGB. There is no colour management. Combined, split and extracted images get no ICC profile.
Replacing the lightness keeps the profile of the colour image.

**Header.** The result keeps the keywords on which its sources agree, and their astrometric solution if
it fits, by the rule for
[images made from images](../methods/world-coordinates.md#images-made-from-images). Why a solution
was left out is said in the console or among the warnings of the command line. The history entries
(HISTORY) name the images and their weights, for example `red = 0.5 x Ha.fits + 0.5 x SII.fits`.
In RGB, the keywords `FILTER_R`, `FILTER_G` and `FILTER_B` keep the filter of a channel that one image
makes. Split and extracted images keep the keywords of their source.

**Splitting and combining again.** In RGB this returns the image bit for bit. In the other spaces the
samples come back within 5e-7 (HSV and HSI) or 5e-6 (the CIE spaces) for samples from 0 to 1
(`tests/channel_spaces_test.cpp`). The results do not depend on the number of threads.

There is no GPU version; the CPU does the work.

## From the command line and Python

```sh
starbench-cli combine-channels output.xisf --red red.xisf --green green.xisf --blue blue.xisf
starbench-cli combine-channels output.xisf ha=ha.xisf oiii=oiii.xisf --preset hoo
starbench-cli combine-channels output.xisf ha.xisf oiii.xisf --colours "0,180:0.8"
starbench-cli split-channels input.xisf channels --space lab --format xisf
starbench-cli extract-luminance input.xisf luminance.xisf --kind luminance
```

- The mix is given in exactly one way: by `--red`, `--green` and `--blue`, by `--preset`, by
  `--colours` or by `--weights`. `--colours` takes hue, strength and saturation for each file, and
  `--weights` the shares of the files in red, green and blue.
- A palette knows the filter of a file from its header or from the name before the equals sign.
- `--luminance` and `--strength` replace the lightness. With `--colour` in place of a mix, they do so in
  an existing colour image.
- `--space` takes an identifier from the table under [Split Channels](#split-channels). Outside RGB
  `combine-channels` takes three files as the components in their order. It then refuses the options
  that name colours or palettes, and `--luminance` where the space has a lightness of its own.
- `extract-luminance` gives the lightness unless `--kind luminance` is set. This differs from the
  command in the program, which gives the luminance.

```python
import starbench
red, green, blue = (starbench.load_image(f"{name}.xisf") for name in ("red", "green", "blue"))
image = starbench.combine_channels([red, green, blue])
hue, saturation, value = starbench.split_channels(image, space="hsv")
image = starbench.combine_channels([hue, saturation, value], space="hsv")
luminance = starbench.extract_luminance(image, kind="luminance")
```

`combine_channels` also takes `weights`, `colours` or `preset` with `filters`. `replace_lightness`
gives a colour image the lightness of another. `channel_presets`, `channel_filters` and
`colour_spaces` list what can be chosen, `image_filter` names the filter of an image, and
`colour_weights` and `colour_of_weights` turn a colour into weights and back.

An assistant connected to the program can combine open images with the tool `combine_channels`. There is
no such tool for splitting or extracting.

## Sources

- [S1] A. R. Smith, "Color gamut transform pairs", SIGGRAPH 1978. Used for: the colour of a hue and
  the step towards white, and the way back from weights.

Read: Siril's RGB composition (free-astro team,
GPL-3.0-or-later, `src/gui-gtk4/compositing.c` of https://gitlab.com/free-astro/siril, read on
2026-12-11) and Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
https://github.com/setiastro/setiastrosuitepro, `narrowbandintegration.py`, version 2.2.3).
Starbench does not normalise a colour's weights to equal brightness and offers no such choice.
Starbench names its own choices (hue in degrees, strength as the largest
weight, saturation towards white); no code of either program is used.

**Reference documents** (colours of sources and Add Narrowband). The thread "New script:
NBColourMapper" of the PixInsight Forum (Pleiades Astrophoto), from 19 September 2023, by Mike
Cranfield, https://pixinsight.com/forum/index.php?threads/new-script-nbcolourmapper.21673/, and his
page https://cosmicphotons.com/scripts/; the thread "Are narrowband and RGB workflows mutually
exclusive?" of the PixInsight Forum, post by JoLo of 30 October 2015,
https://pixinsight.com/forum/index.php?threads/are-narrowband-and-rgb-workflows-mutually-exclusive.8845/;
[Siril RGB Composition][siril-rgbcomp] on assigning colours to narrowband images.
The script's code was not read. No option set, wording or layout was taken over.

[siril-rgbcomp]: https://siril.readthedocs.io/en/latest/processing/rgbcomp.html

## See also

- [Channel alignment](channel_alignment.md): put separate stacks onto each other first
- [LRGB Combination](../processes/lrgb_combination.md): a luminance with a colour image
- [Add Narrowband](../processes/add_narrowband.md): one narrowband image in a colour
- [Dual-Band Separation](../processes/dual_band_separation.md): Hα and O III from one exposure
- [Continuum Subtraction](../processes/continuum_subtraction.md): only the light of the line
- [Colour spaces](../methods/colour-spaces.md): the formulas of the components
