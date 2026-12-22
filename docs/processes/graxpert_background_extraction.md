<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Background Extraction (GraXpert)

`graxpert_background_extraction` · Menu: External Tools · Needs: GraXpert, installed by you

GraXpert returns the image with its background model subtracted from it or divided out of it.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

Use it on a linear image, before any stretch; the result is linear too.

[External tools](../user/external-tools.md) says how to install GraXpert, [where Starbench looks for
it](../user/external-tools.md#how-starbench-finds-a-program) and [what the window
shows](../user/external-tools.md#when-a-tool-is-missing) while it is not found.

Without the window:
`starbench-cli apply graxpert_background_extraction input.xisf output.xisf --correction division`
([Command line](../cli.md)) or
`starbench.graxpert_background_extraction(image, correction="division")` ([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS graxpert_background_extraction -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Correction | `correction` | | one of `subtraction`, `division` | `subtraction` | How the background is taken out: subtracted (for light pollution and gradients) or divided (for vignetting that the flats did not correct).<br>`subtraction` (Subtraction): The background is subtracted.<br>`division` (Division): The image is divided by the background. |
| Smoothing | `smoothing` | | real number from 0 to 1 | `0` | How strongly GraXpert smooths the background model, from 0 (none) to 1 (most). |
| AI model version | `ai_version` | Fine tuning | text of at most 20 bytes | empty | The version of GraXpert's AI model, such as 1.1; empty for the newest one GraXpert has or can download. GraXpert keeps its models itself; Starbench neither downloads nor installs any.<br>Examples: `1.1` |
| Use the GPU | `use_gpu` | Fine tuning | `true` or `false` | `true` | Lets GraXpert run its AI model on a graphics card if it can use one (its own choice of device, independent of the device chosen in Starbench). Off runs it on the processor. |

<!-- END GENERATED PARAMETERS graxpert_background_extraction -->

## What Starbench does around the run

How a run goes, what **Cancel** and the time limit do and what a failed run leaves is under [Running
a tool](../user/external-tools.md#running-a-tool). For GraXpert in particular:

- **Handing over.** Starbench writes `input.fits` into a new temporary folder
  `starbench-graxpert-…`. Samples are written as they are: none is limited to a range, and NaN and
  infinite values stay.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Arguments.** `input.fits`, `-cli -cmd background-extraction -output` with the path `result` in
  the folder, `-correction Subtraction` or `Division`, `-smoothing`, `-ai_version` when
  **AI model version** is not empty, and `-gpu`. The version may hold digits and dots only and may
  not start or end with a dot.

  Code: `engine/src/external/graxpert.cpp`, type `GraxpertBackgroundExtraction`, function `prepare`;
  functions `check_ai_version` and `add_common_arguments`.

- **Result.** Starbench reads `result.fits` from the folder.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

- **Progress and errors.** Starbench reads no progress from GraXpert. The error in the message is
  the last line GraXpert logged with the level `ERROR`. When GraXpert ended abnormally or with an
  exit code other than 0, named no error and was to use the graphics card, the message suggests
  switching **Use the GPU** off.

  Code: `engine/src/external/graxpert.cpp`, functions `read_graxpert_line` and
  `graxpert_failure_advice`.

## GPU

**Use the GPU** passes `-gpu true` or `-gpu false` to GraXpert. With it on, GraXpert chooses the
device and the run waits for its turn on the graphics card; see [Running a
tool](../user/external-tools.md#running-a-tool). A run with **Use the GPU** off does not wait.

Code: `engine/src/external/graxpert.cpp`, functions `add_common_arguments` and `tool_device`.

## Limits

- Only the corrected image comes back; the background model is not kept.
- A tool that downloads models on its first run does so on its own when the bridge runs it;
  Starbench neither downloads nor installs a tool or a model.
  ([External tools](../user/external-tools.md))
- What holds for every bridge, such as images of 1 or 3 channels only and no use as an adjustment
  layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [Gradient Removal](gradient_removal.md), Starbench's own removal of a background
- [Gradient Removal by Reference](reference_gradient_removal.md)
- [Denoising (GraXpert)](graxpert_denoising.md)
- [External tools](../user/external-tools.md)
