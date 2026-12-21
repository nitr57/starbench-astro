<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Green Noise Removal (Siril)

This page is not written yet.

`siril_green_noise_removal` · Menu: External Tools · Needs: not written yet

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS siril_green_noise_removal -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Method | `method` | one of `average_neutral`, `maximum_neutral`, `maximum_mask`, `additive_mask` | `average_neutral` | How the neutral level for green is taken from red and blue.<br>`average_neutral` (Average neutral): Green at most the average of red and blue.<br>`maximum_neutral` (Maximum neutral): Green at most the larger of red and blue.<br>`maximum_mask` (Maximum mask): A mask from the larger of red and blue; the amount applies.<br>`additive_mask` (Additive mask): A mask from red plus blue; the amount applies. |
| Amount | `amount` | real number from 0 to 1 | `1` | How strongly the masked methods act, from 0 to 1; the neutral methods do not use it. |
| Preserve lightness | `preserve_lightness` | `true` or `false` | `true` | Keeps the lightness of each pixel; off lets the image get darker where green is taken out. |

<!-- END GENERATED PARAMETERS siril_green_noise_removal -->

## What Starbench does around the run

## GPU

## Limits

## See also
