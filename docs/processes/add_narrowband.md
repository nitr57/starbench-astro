<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Add Narrowband

This page is not written yet.

`add_narrowband` · Menu: Channels · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU add_narrowband -->

The process runs on the CPU only.

<!-- END GENERATED GPU add_narrowband -->

## From the command line and Python

## Sources

## See also
