<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Halo Removal

This page is not written yet.

`halo_removal` · Menu: Background · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS halo_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Star x | `x` | | real number from -1 to 1000000 px | `-1` px | | The star's position across the image, in pixels from the left edge; -1 (the default) is not set, and the process asks for it. The process finds the centre near it (within 16 pixels). |
| Star y | `y` | | real number from -1 to 1000000 px | `-1` px | | The star's position down the image, in pixels from the top edge; -1 (the default) is not set. |
| More stars | `more_stars` | | text of at most 1000 bytes | empty | | The positions of further stars whose halos are removed in the same step, each as x, y in pixels, separated by semicolons ("812.4, 300; 1520, 988.5"); empty (the default) for the one star of Star x and Star y. Each star is measured with the models of the others taken out, so that halos that overlap are not taken twice. At most 15 positions.<br>Examples: `812.4, 300; 1520, 988.5` |
| Wing shape | `star_shape` | | one of `each`, `shared` | `each` | | Each star (the default): the wing of every star measured on its own. Shared: one wing shape measured from all the stars together, each star with its own brightness from its inner rings, which is steadier far from the stars; a star whose halo differs, or whose rings are too few, keeps its own. Only with More stars.<br>`each` (Each star): The wing of every star measured on its own.<br>`shared` (Shared): One wing shape from all the stars, with a brightness for each star. |
| Reach | `reach` | | real number from 0 to 20000 px | `0` px | | How far from the star the halo is removed, in pixels. 0 (the default) finds it from the profile, where the halo has faded well below the noise. A smaller reach leaves the faint outer halo; a larger one measures the background farther out. |
| Channels | `channels` | | one of `shared`, `independent` | `shared` | | Shared (the default): one halo shape from all channels, scaled for each. Independent: each channel measured on its own, for a halo whose shape changes with the colour.<br>`shared` (Shared): One shape measured from all channels together, with a brightness for each channel.<br>`independent` (Independent): Each channel measured and modelled on its own. |
| Strength | `strength` | | real number from 0 to 1 | `1` | | How much of the measured halo is subtracted, from 0 (nothing) to 1 (all, the default). |
| Result | `result` | | one of `corrected`, `model` | `corrected` | | Corrected image (the default), or the halo model: what is subtracted, in place of the image.<br>`corrected` (Corrected image): The image with the halo subtracted.<br>`model` (Halo model): The modelled halo of every channel, in place of the image: what is subtracted, 0 beyond the reach. |
| Free halo centre | `free_centre` | Fine tuning | `true` or `false` | `false` | | Off (the default): the halo is centred on the star. On: its centre is searched within Centre bound of the star, for a halo that optics tilted or placed off the axis have shifted aside, which leaves a dark crescent on one side otherwise. |
| Centre bound | `centre_bound` | Fine tuning | real number from 1 to 64 px | `12` px | `free_centre` is `true` | How far from the star the halo centre may lie, in pixels. Only with Free halo centre. |
| Cap per ring | `ring_cap` | Fine tuning | `true` or `false` | `true` | | On (the default): in each ring the model never rises above the darkest pixels of the ring, with their noise, so that the halo is never taken deeper than the ring allows. Off only to see what the model alone gives. |
| Pixel clamp | `pixel_clamp` | Fine tuning | `true` or `false` | `false` | | On: also keeps each pixel at or above its surrounding background (a 5 x 5 median), so that nothing ends darker than the sky. Off by default: it leaves an imprint of the noise and of the structure. The process says how many pixels it lowered. |
| Reflection disc | `disc` | Reflection Disc | `true` or `false` | `false` | | On: also finds and subtracts the reflection disc of the star, an evenly lit disc with a sharp edge, often with a dark hole in its middle and often coloured, that a reflection in the optics throws about it, on the star or beside it. Off (the default): the round halo alone. Where no disc stands out, none is subtracted, and the process says so. |
| Disc x | `disc_x` | Reflection Disc | real number from -1 to 1000000 px | `-1` px | `disc` is `true` | Near where the disc's centre lies across the image, in pixels from the left edge; -1 (the default) looks for it about the star. Only with Reflection disc. |
| Disc y | `disc_y` | Reflection Disc | real number from -1 to 1000000 px | `-1` px | `disc` is `true` | Near where the disc's centre lies down the image, in pixels from the top edge; -1 (the default) looks for it about the star. Only with Reflection disc. |
| Disc bound | `disc_bound` | Reflection Disc | real number from 1 to 256 px | `32` px | `disc` is `true` | How far from Disc x and Disc y (or from the star) the disc's centre may lie, in pixels. Only with Reflection disc. |

<!-- END GENERATED PARAMETERS halo_removal -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU halo_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU halo_removal -->

## From the command line and Python

## Sources

## See also
