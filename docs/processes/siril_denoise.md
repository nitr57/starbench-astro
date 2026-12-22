<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Denoise (Siril)

`siril_denoise` · Menu: External Tools · Needs: Siril (its program `siril-cli`, 1.2 or newer), installed by you

Siril returns the image with its noise reduced.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

It takes linear and stretched images and does not stretch them.

[External tools](../user/external-tools.md) says how to install Siril, [where Starbench looks for
it](../user/external-tools.md#how-starbench-finds-a-program) and [what the window
shows](../user/external-tools.md#when-a-tool-is-missing) while it is not found.

Without the window: `starbench-cli apply siril_denoise input.xisf output.xisf --modulation 0.8`
([Command line](../cli.md)) or `starbench.siril_denoise(image, modulation=0.8)`
([Python](../python.md)).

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

How a run goes, what **Cancel** and the time limit do and what a failed run leaves is under [Running
a tool](../user/external-tools.md#running-a-tool). For Siril in particular:

- **Handing over.** Starbench writes `input.fits` into a new temporary folder `starbench-siril-…`.
  Samples are written as they are: none is limited to a range, and NaN and infinite values stay.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Script.** Starbench writes `starbench.ssf` beside it. No text of yours goes into the script:

  ```text
  requires 1.2.0
  set32bits
  load input
  denoise [-nocosmetic] -mod=<Modulation> [-vst] [-indep]
  save result
  ```

  `-nocosmetic` is given when **Correct hot and cold pixels** is off, `-vst` with
  **Stabilise variance**, `-indep` with **Channels separately**.

  Code: `engine/src/external/siril.cpp`, type `SirilDenoise`, function `command`.

  Code: `engine/src/external/siril.cpp`, type `SirilBridge`, function `prepare`.

- **Arguments.** `-d` with the temporary folder and `-s` with the script.

  Code: `engine/src/external/siril.cpp`, type `SirilBridge`, function `prepare`.

- **Progress.** Starbench reads no progress from Siril.

  Code: `engine/src/external/bridge.cpp`, function `read_line`.

- **Result.** Starbench reads `result.fit`, `result.fits` or `result.fts`, whichever Siril wrote,
  from the folder.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

  Code: `engine/src/external/siril.cpp`, type `SirilBridge`, function `result_file`.

## GPU

Starbench passes Siril no choice of device and treats the run as one on the processor: it does not
wait for the turn on the graphics card.

Code: `engine/src/external/bridge.cpp`, function `tool_device`.

## Limits

- What holds for every bridge, such as images of 1 or 3 channels only and no use as an adjustment
  layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [Noise Reduction (DeepSNR)](deepsnr_noise_reduction.md)
- [Denoising (GraXpert)](graxpert_denoising.md)
- [Noise Reduction (NoiseXTerminator)](rc_astro_noise_reduction.md)
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), Starbench's own noise reduction
- [External tools](../user/external-tools.md)
