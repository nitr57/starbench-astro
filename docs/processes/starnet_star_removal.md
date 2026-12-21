<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Removal (StarNet)

This page is not written yet.

`starnet_star_removal` · Menu: External Tools · Needs: not written yet

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS starnet_star_removal -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Result | `result` | | one of `starless`, `stars`, `stars_unscreened` | `starless` | What becomes the image: the image without stars, or the stars alone.<br>`starless` (Starless image): The image with the stars removed.<br>`stars` (Stars, subtracted): The stars alone: image minus starless image, at least 0.<br>`stars_unscreened` (Stars, unscreened): The stars alone as a layer for screen blending with the starless image. |
| Linear image | `linear` | | `true` or `false` | `false` | On for a linear image (before any stretch): StarNet2 stretches it for its network and reverses the stretch afterwards. Off for a stretched image. |
| Upsample | `upsample` | | `true` or `false` | `false` | Lets StarNet2 work at twice the size, for small, tight stars; takes about four times as long. |
| Stride | `stride` | Fine tuning | whole number from 2 to 512 px | `256` px | Step between the tiles StarNet2 processes, an even number of pixels. Its author recommends the default of 256. |

<!-- END GENERATED PARAMETERS starnet_star_removal -->

## What Starbench does around the run

## GPU

## Limits

## See also
