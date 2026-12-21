<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Denoise (Siril)

This page is not written yet.

`siril_denoise` · Menu: External Tools · Needs: not written yet

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS siril_denoise -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Modulation | `modulation` | | real number from 0 to 1 | `1` | How much of the denoised image the result holds, from 0 (the image unchanged) to 1 (fully denoised): modulation x denoised + (1 - modulation) x image. |
| Correct hot and cold pixels | `cosmetic_correction` | | `true` or `false` | `true` | Lets Siril correct isolated hot and cold pixels before denoising. |
| Stabilise variance | `stabilise_variance` | Fine tuning | `true` or `false` | `false` | Applies a variance-stabilising transform first, which helps images with few photons, such as short or narrowband exposures. |
| Channels separately | `independent_channels` | Fine tuning | `true` or `false` | `false` | Denoises each channel of a colour image on its own: slower, avoids rare blocky colour artefacts. |

<!-- END GENERATED PARAMETERS siril_denoise -->

## What Starbench does around the run

## GPU

## Limits

## See also
