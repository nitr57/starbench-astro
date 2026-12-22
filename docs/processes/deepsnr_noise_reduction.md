<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Noise Reduction (DeepSNR)

`deepsnr_noise_reduction` · Menu: External Tools · Needs: DeepSNR (the program `deepsnr`), installed by you

DeepSNR returns the image with its noise reduced.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

For a linear image (before any stretch), switch **Linear image** on: DeepSNR then brightens each
channel for its network and reverses that afterwards, so that the result is linear too.

[External tools](../user/external-tools.md) says how to install DeepSNR, [where Starbench looks for
it](../user/external-tools.md#how-starbench-finds-a-program) and [what the window
shows](../user/external-tools.md#when-a-tool-is-missing) while it is not found.

StarNet and DeepSNR run only after you have read and accepted their licence agreement. See [External
tools](../user/external-tools.md) and [Licensing](../licensing.md#other-programs).

Without the window:
`starbench-cli apply deepsnr_noise_reduction input.xisf output.xisf --linear true`
([Command line](../cli.md)) or `starbench.deepsnr_noise_reduction(image, linear=True)`
([Python](../python.md)).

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

**Stride** must be even. **Shadows clipping** and **Target background** reach DeepSNR only with
**Linear image** on.

## What Starbench does around the run

How a run goes, what **Cancel** and the time limit do and what a failed run leaves is under [Running
a tool](../user/external-tools.md#running-a-tool). For DeepSNR in particular:

- **Handing over.** Starbench writes `input.fits` into a new temporary folder `starbench-deepsnr-…`.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** DeepSNR is given samples from 0 to 1 only. What becomes of the others, and what the
  step says about them, is under [Running a tool](../user/external-tools.md#running-a-tool).

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.

  Code: `engine/src/process/sample_range.cpp`, function `report_limited_range`.

- **Arguments.** `--input`, `--output` (`denoised.fits`), `--model 1` or `2`, `--stride`; with
  **Linear image** also `--linear`, `--shadows-clipping` and `--target-background`; at the end
  `--quiet` and `--machine-progress`, from whose lines Starbench shows the progress and takes error
  messages.

  Code: `engine/src/external/deepsnr.cpp`, type `DeepsnrNoiseReduction`, functions `prepare` and
  `read_line`.

- **Result.** Starbench reads `denoised.fits` from the folder.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

## GPU

DeepSNR's command line gets no choice of device from Starbench, which counts every run as one that
may use the graphics card. Such runs take turns; see [Running a
tool](../user/external-tools.md#running-a-tool).

## Limits

- DeepSNR is made for noise that changes from pixel to pixel, as in a stack of many frames, not for
  noise that is correlated over several pixels, such as walking noise.
- The image must be at least 512 x 512 pixels.
- Model 1 takes colour images only; Starbench refuses a mono image with it. DeepSNR itself counts a
  colour image whose three channels are equal as mono, which model 1 does not take.
- There is no setting for the strength of the reduction.
- What holds for every bridge, such as images of 1 or 3 channels only and no use as an adjustment
  layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [Denoising (GraXpert)](graxpert_denoising.md)
- [Noise Reduction (NoiseXTerminator)](rc_astro_noise_reduction.md)
- [Denoise (Siril)](siril_denoise.md)
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), Starbench's own noise reduction
- [External tools](../user/external-tools.md)
