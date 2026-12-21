<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Noise Reduction (NoiseXTerminator)

This page holds text moved from the former documentation and is not rewritten yet.

`rc_astro_noise_reduction` · Menu: External Tools · Needs: not written yet

## In the program

<!-- MOVED FROM docs/architecture.md 10983-11002 segment 4 -->

Noise Reduction
(NoiseXTerminator) has intensity/colour separation and frequency separation, two switches
without flags of their own in the program: the strengths of the chosen combination (`--dn`;
`--di --dc`; `--dhf --dlf`; `--dihf --dilf --dchf --dclf`) tell it which one is meant, with
`--fs` for frequency separation; strengths of two combinations together are a conflict the
program refuses. The rows of the other combinations are hidden; a step from before the
switches means the single strength, as then.

## Parameters

<!-- BEGIN GENERATED PARAMETERS rc_astro_noise_reduction -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Intensity/colour separation | `intensity_colour_separation` | | `true` or `false` | `false` | | Reduces the noise of the intensity and that of the colour with strengths of their own. On a mono image only the intensity strengths count. |
| Frequency separation | `frequency_separation` | | `true` or `false` | `false` | | Reduces the fine and the coarse noise with strengths of their own, divided at the frequency scale. |
| Denoise | `denoise` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `false`, and `frequency_separation` is `false` | How strongly the noise is reduced, from 0 (not at all) to 1 (fully); used without intensity/colour and frequency separation. |
| Denoise intensity | `denoise_intensity` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `false` | How strongly the noise of the intensity is reduced, from 0 to 1; used with intensity/colour separation alone. |
| Denoise colour | `denoise_colour` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `false` | How strongly the noise of the colour is reduced, from 0 to 1; used with intensity/colour separation alone. It does nothing on a mono image. |
| Denoise high frequencies | `denoise_high` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `false`, and `frequency_separation` is `true` | How strongly the fine noise (small scales, below the frequency scale) is reduced, from 0 to 1; used with frequency separation alone. |
| Denoise low frequencies | `denoise_low` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `false`, and `frequency_separation` is `true` | How strongly the coarse noise (large scales, above the frequency scale) is reduced, from 0 to 1; used with frequency separation alone. |
| Intensity, high frequencies | `denoise_intensity_high` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `true` | How strongly the fine noise (small scales, below the frequency scale) of the intensity is reduced, from 0 to 1; used with intensity/colour and frequency separation. |
| Intensity, low frequencies | `denoise_intensity_low` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `true` | How strongly the coarse noise (large scales, above the frequency scale) of the intensity is reduced, from 0 to 1; used with intensity/colour and frequency separation. |
| Colour, high frequencies | `denoise_colour_high` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `true` | How strongly the fine noise (small scales, below the frequency scale) of the colour is reduced, from 0 to 1; used with intensity/colour and frequency separation. It does nothing on a mono image. |
| Colour, low frequencies | `denoise_colour_low` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `true` | How strongly the coarse noise (large scales, above the frequency scale) of the colour is reduced, from 0 to 1; used with intensity/colour and frequency separation. It does nothing on a mono image. |
| Frequency scale | `frequency_scale` | Noise reduction | real number from 1 to 100 px | `5` px | `frequency_separation` is `true` | Where fine noise ends and coarse noise begins, as a scale in pixels; used with frequency separation. |
| Iterations | `iterations` | Noise reduction | whole number from 1 to 5 | `2` | | How many times NoiseXTerminator denoises the image in a row; more iterations remove more noise. |
| Model version | `ml_version` | Fine tuning | one of a list that the program puts together when it runs; `starbench-cli describe rc_astro_noise_reduction` prints it | `newest` | | Which version of the AI model of NoiseXTerminator runs: the newest that its licence covers, or an earlier one, such as the one an earlier result was made with. The versions are listed once Starbench has asked the RC-Astro command line (Test in the settings of External Tools, or starbench-cli tools); a version the licence does not cover is refused. |
| Tile overlap | `overlap` | Fine tuning | real number from 0 to 0.5 | `0.2` | | How much neighbouring tiles overlap, as a fraction of a tile. More overlap can hide tile seams and takes longer. |
| Device | `tool_device` | Fine tuning | one of `auto`, `gpu`, `cpu` | `auto` | | Where the RC-Astro tool runs its AI model (its own choice of device, independent of the device chosen in Starbench).<br>`auto` (Automatic): The first usable graphics card, else the processor.<br>`gpu` (Graphics card): A graphics card.<br>`cpu` (Processor): The processor. |

<!-- END GENERATED PARAMETERS rc_astro_noise_reduction -->

## What Starbench does around the run

## GPU

## Limits

## See also
