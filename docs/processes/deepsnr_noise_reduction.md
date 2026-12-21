<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Noise Reduction (DeepSNR)

This page holds text moved from the former documentation and is not rewritten yet.

`deepsnr_noise_reduction` · Menu: External Tools · Needs: not written yet

## In the program

<!-- MOVED FROM README.md 1216-1219 -->

DeepSNR is made for stacks whose noise changes from pixel to pixel; correlated noise such as walking
noise gives poor results. It takes colour and mono images of at least 512 x 512 pixels (its older
model 1 colour images only). For a linear image switch on "Linear image" in its window: DeepSNR then
stretches the image for its network and reverses the stretch, so that the result stays linear.

## Parameters

<!-- BEGIN GENERATED PARAMETERS deepsnr_noise_reduction -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Model | `model` | | one of `v2`, `v1` | `v2` | The neural network DeepSNR uses: model 2, its default, for colour and mono images, or the older model 1 for colour images only.<br>`v2` (Model 2): For colour and mono images.<br>`v1` (Model 1): The older model, for colour images only. |
| Linear image | `linear` | | `true` or `false` | `false` | On for a linear image (before any stretch): DeepSNR stretches each channel for its network and reverses the stretch afterwards. Off for a stretched image. |
| Stride | `stride` | Fine tuning | whole number from 2 to 512 px | `480` px | Step between the tiles of 512 pixels DeepSNR processes, an even number of pixels. Smaller steps let the tiles overlap more and take longer; DeepSNR's default is 480. |
| Shadows clipping | `shadows_clipping` | Fine tuning | real number from -10 to -0.1 sigma | `-2.8` sigma | Used with Linear image only: where the black point of DeepSNR's stretch lies, in noise widths from the background (normalised median absolute deviations), a negative number. DeepSNR's default is -2.8. |
| Target background | `target_background` | Fine tuning | real number from 0.01 to 0.99 | `0.25` | Used with Linear image only: the brightness the background has in DeepSNR's stretch, from 0 (black) to 1 (white). DeepSNR's default is 0.25. |

<!-- END GENERATED PARAMETERS deepsnr_noise_reduction -->

## What Starbench does around the run

## GPU

## Limits

## See also
