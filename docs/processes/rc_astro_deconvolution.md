<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Deconvolution (BlurXTerminator)

This page holds text moved from the former documentation and is not rewritten yet.

`rc_astro_deconvolution` · Menu: External Tools · Needs: not written yet

## In the program

<!-- MOVED FROM docs/architecture.md 10983-11002 segment 3 -->

Deconvolution (BlurXTerminator) has a
lunar/planetary mode (`lunar_planetary`): it gives `--lp` with the PSF diameter and the
sharpening of details only, since the mode disables Sharpen stars, Adjust star halos and
Automatic PSF, and it refuses a diameter of 0 there, with which the program accepts the run
but sharpens no details. Correct only pins everything else, the mode included.

## Parameters

<!-- BEGIN GENERATED PARAMETERS rc_astro_deconvolution -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Correct only | `correct_only` | | `true` or `false` | `false` | | Only corrects star shapes, without sharpening; the other parameters except the model version, tile overlap and device are then not used. |
| Lunar/planetary mode | `lunar_planetary` | | `true` or `false` | `false` | `correct_only` is `false` | For images without stars, such as the Moon or a planet: BlurXTerminator then sharpens details only, by the PSF diameter that you give (the FWHM in pixels that stars would have with the same telescope, camera and processing), and Sharpen stars, Adjust star halos and Automatic PSF are not used. Not used with Correct only. |
| Sharpen stars | `sharpen_stars` | | real number from 0 to 0.7 | `0.5` | `correct_only` is `false`, and `lunar_planetary` is `false` | How much stars are sharpened (made smaller), from 0 to 0.7. Not used with Correct only or in lunar/planetary mode. |
| Adjust star halos | `adjust_halos` | | real number from -0.5 to 0.5 | `0` | `correct_only` is `false`, and `lunar_planetary` is `false` | Makes star halos smaller (below 0) or larger (above 0). Not used with Correct only or in lunar/planetary mode. |
| Sharpen details | `sharpen_nonstellar` | | real number from 0 to 1 | `0.5` | `correct_only` is `false` | How much everything but the stars is sharpened, from 0 to 1. Not used with Correct only. |
| Automatic PSF | `automatic_psf` | PSF | `true` or `false` | `true` | `correct_only` is `false`, and `lunar_planetary` is `false` | Lets BlurXTerminator measure the blur of details from the stars of the image; off uses the PSF diameter below. Not used with Correct only or in lunar/planetary mode, which always takes the diameter. |
| PSF diameter | `psf_diameter` | PSF | real number from 0 to 8 px | `0` px | `correct_only` is `false`, and (`lunar_planetary` is `true`, or `automatic_psf` is `false`) | The blur of details as a diameter in pixels (the FWHM of the stars), used when Automatic PSF is off and in lunar/planetary mode. In that mode it is the FWHM that stars would have with the same telescope, camera and processing, above 0; outside it, it must be 0 while Automatic PSF is on. |
| Model version | `ml_version` | Model, tiles and device | one of a list that the program puts together when it runs; `starbench-cli describe rc_astro_deconvolution` prints it | `newest` | | Which version of the AI model of BlurXTerminator runs: the newest that its licence covers, or an earlier one, such as the one an earlier result was made with. The versions are listed once Starbench has asked the RC-Astro command line (Test in the settings of External Tools, or starbench-cli tools); a version the licence does not cover is refused. |
| Tile overlap | `overlap` | Model, tiles and device | real number from 0 to 0.5 | `0.2` | | How much neighbouring tiles overlap, as a fraction of a tile. More overlap can hide tile seams and takes longer. |
| Device | `tool_device` | Model, tiles and device | one of `auto`, `gpu`, `cpu` | `auto` | | Where the RC-Astro tool runs its AI model (its own choice of device, independent of the device chosen in Starbench).<br>`auto` (Automatic): The first usable graphics card, else the processor.<br>`gpu` (Graphics card): A graphics card.<br>`cpu` (Processor): The processor. |

<!-- END GENERATED PARAMETERS rc_astro_deconvolution -->

## What Starbench does around the run

## RC-Astro

## GPU

## Limits

## See also
