<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Denoising (GraXpert)

`graxpert_denoising` · Menu: External Tools · Needs: GraXpert, installed by you

GraXpert returns the image with its noise reduced.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

It takes linear and stretched images; a linear image stays linear.

[External tools](../user/external-tools.md) says how to install GraXpert, [where Starbench looks for
it](../user/external-tools.md#how-starbench-finds-a-program) and [what the window
shows](../user/external-tools.md#when-a-tool-is-missing) while it is not found.

Without the window: `starbench-cli apply graxpert_denoising input.xisf output.xisf --strength 0.5`
([Command line](../cli.md)) or `starbench.graxpert_denoising(image, strength=0.5)`
([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS graxpert_denoising -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Strength | `strength` | | real number from 0 to 1 | `0.5` | How strongly the noise is reduced, from 0 (not at all) to 1 (GraXpert's full result). |
| Batch size | `batch_size` | Fine tuning | whole number from 1 to 32 | `4` | Number of tiles GraXpert denoises at once. Larger batches can be faster on a graphics card with much memory; too large ones run out of memory. |
| AI model version | `ai_version` | Fine tuning | text of at most 20 bytes | empty | The version of GraXpert's AI model, such as 1.1; empty for the newest one GraXpert has or can download. GraXpert keeps its models itself; Starbench neither downloads nor installs any.<br>Examples: `1.1` |
| Use the GPU | `use_gpu` | Fine tuning | `true` or `false` | `true` | Lets GraXpert run its AI model on a graphics card if it can use one (its own choice of device, independent of the device chosen in Starbench). Off runs it on the processor. |

<!-- END GENERATED PARAMETERS graxpert_denoising -->

## What Starbench does around the run

How a run goes, what **Cancel** and the time limit do and what a failed run leaves is under [Running
a tool](../user/external-tools.md#running-a-tool). For GraXpert in particular:

- **Handing over.** Starbench writes `input.fits` into a new temporary folder
  `starbench-graxpert-…`. Samples are written as they are: none is limited to a range, and NaN and
  infinite values stay.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Arguments.** `input.fits`, `-cli -cmd denoising -output` with the path `result` in the folder,
  `-strength`, `-batch_size`, `-ai_version` when **AI model version** is not empty, and `-gpu`. The
  version may hold digits and dots only and may not start or end with a dot.

  Code: `engine/src/external/graxpert.cpp`, type `GraxpertDenoising`, function `prepare`; functions
  `check_ai_version` and `add_common_arguments`.

- **Result.** Starbench reads `result.fits` from the folder.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

- **Progress and errors.** Starbench reads no progress from GraXpert. The error in the message is
  the last line GraXpert logged with the level `ERROR`. When GraXpert ended abnormally or with an
  exit code other than 0, named no error and was to use the graphics card, the message suggests
  switching **Use the GPU** off. If the memory of the graphics card ran out, lowering **Batch size**
  is one of the suggestions.

  Code: `engine/src/external/graxpert.cpp`, functions `read_graxpert_line` and
  `graxpert_failure_advice`.

  Code: `engine/src/external/graxpert.cpp`, type `GraxpertDenoising`, function
  `graphics_memory_advice`.

## GPU

**Use the GPU** passes `-gpu true` or `-gpu false` to GraXpert. With it on, GraXpert chooses the
device and the run waits for its turn on the graphics card; see [Running a
tool](../user/external-tools.md#running-a-tool). A run with **Use the GPU** off does not wait.

Code: `engine/src/external/graxpert.cpp`, functions `add_common_arguments` and `tool_device`.

## Limits

- A tool that downloads models on its first run does so on its own when the bridge runs it;
  Starbench neither downloads nor installs a tool or a model.
  ([External tools](../user/external-tools.md))
- What holds for every bridge, such as images of 1 or 3 channels only and no use as an adjustment
  layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [Noise Reduction (DeepSNR)](deepsnr_noise_reduction.md)
- [Noise Reduction (NoiseXTerminator)](rc_astro_noise_reduction.md)
- [Denoise (Siril)](siril_denoise.md)
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), Starbench's own noise reduction
- [External tools](../user/external-tools.md)
