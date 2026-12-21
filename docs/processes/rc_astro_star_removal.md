<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Removal (StarXTerminator)

This page is not written yet.

`rc_astro_star_removal` · Menu: External Tools · Needs: not written yet

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS rc_astro_star_removal -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Result | `result` | | one of `starless`, `stars`, `stars_unscreened` | `starless` | What becomes the image: the image without stars, or the stars alone.<br>`starless` (Starless image): The image with the stars removed.<br>`stars` (Stars, subtracted): The stars alone: image minus starless image.<br>`stars_unscreened` (Stars, unscreened): The stars alone as a layer for screen blending with the starless image. |
| Model version | `ml_version` | Fine tuning | one of a list that the program puts together when it runs; `starbench-cli describe rc_astro_star_removal` prints it | `newest` | Which version of the AI model of StarXTerminator runs: the newest that its licence covers, or an earlier one, such as the one an earlier result was made with. The versions are listed once Starbench has asked the RC-Astro command line (Test in the settings of External Tools, or starbench-cli tools); a version the licence does not cover is refused. |
| Tile overlap | `overlap` | Fine tuning | real number from 0 to 0.5 | `0.2` | How much neighbouring tiles overlap, as a fraction of a tile. More overlap can hide tile seams and takes longer. |
| Device | `tool_device` | Fine tuning | one of `auto`, `gpu`, `cpu` | `auto` | Where the RC-Astro tool runs its AI model (its own choice of device, independent of the device chosen in Starbench).<br>`auto` (Automatic): The first usable graphics card, else the processor.<br>`gpu` (Graphics card): A graphics card.<br>`cpu` (Processor): The processor. |

<!-- END GENERATED PARAMETERS rc_astro_star_removal -->

## What Starbench does around the run

## GPU

## Limits

## See also
