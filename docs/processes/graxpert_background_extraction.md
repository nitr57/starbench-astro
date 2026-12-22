<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Background Extraction (GraXpert)

`graxpert_background_extraction` · Menu: External Tools · Needs: GraXpert, installed by you

GraXpert returns the image with its background model subtracted from it or divided out of it.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

Use it on a linear image, before any stretch; the result is linear too.

Where the program is set up is on [External tools](../user/external-tools.md), with the order in
which Starbench looks for it. It looks for `GraXpert` (on Linux also `graxpert` and
`GraXpert-linux`, on Windows also `GraXpert-win64`) on `PATH`, then in `/opt/GraXpert` on Linux, the
application in `/Applications` on macOS and `GraXpert` under Program Files on Windows. Finding the
program does not run it; it only checks for an executable file. **Test** in Edit › Settings ›
External Tools and `starbench-cli tools` run it with `-v` to read what it reports.

While GraXpert is not found, the window says so and **Apply** is off.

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

- **Handing over.** Starbench writes the image with its header keywords to `input.fits`, as 32-bit
  floating point, in a new folder `starbench-graxpert-…` in the temporary directory of the system.
  The folder and its contents are removed after the run, also after a failure or a cancellation; a
  file that cannot be removed then is left behind.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

  Samples are written as they are: none is limited to a range, and NaN and infinite values stay.

- **Arguments.** `input.fits`, `-cli -cmd background-extraction -output` with the path `result` in
  the folder, `-correction Subtraction` or `Division`, `-smoothing`, `-ai_version` when
  **AI model version** is not empty, and `-gpu`. The version may hold digits and dots only and may
  not start or end with a dot.

  Code: `engine/src/external/graxpert.cpp`, type `GraxpertBackgroundExtraction`, function `prepare`;
  functions `check_ai_version` and `add_common_arguments`.

- **Running.** The program runs as a separate process with the temporary folder as its working
  directory. **Cancel** stops it, and so does the time limit (one hour unless you set another).

  Code: `engine/src/external/bridge.cpp`, function `compute`.

  Starbench reads no progress from GraXpert.

- **Result.** Starbench reads `result.fits` from the folder. It must be an image it can read, with
  the width, height and number of channels of the input. The header keywords and the ICC profile of
  your image are put back on it.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

- **Failure.** If GraXpert runs into the time limit, ends abnormally or with an exit code other than
  0, or leaves no usable result, the step fails and the image stays as it was. The message names
  GraXpert. When GraXpert ends with a failure or writes no result, the message also gives the error
  it reported, or else its last lines of output. The error is the last line GraXpert logged with the
  level `ERROR`. When GraXpert ended abnormally or with an exit code other than 0, named no error
  and was to use the graphics card, the message suggests switching **Use the GPU** off. A run on the
  graphics card that ran out of its memory says so and what to try.

  Code: `engine/src/external/bridge.cpp`, function `compute`.

## GPU

**Use the GPU** passes `-gpu true` or `-gpu false` to GraXpert. With it on, GraXpert chooses the
device. Runs that may use the graphics card take turns in one Starbench program, first come, first
served; a waiting run can be cancelled. The device chosen in Starbench does not reach the program. A
run with **Use the GPU** off does not wait.

Code: `engine/src/external/graxpert.cpp`, functions `add_common_arguments` and `tool_device`.

## Limits

- Only the corrected image comes back; the background model is not kept.
- A tool that downloads models on its first run does so on its own when the bridge runs it;
  Starbench neither downloads nor installs a tool or a model.
  ([External tools](../user/external-tools.md))
- GraXpert gets the whole image. With a selection, Starbench mixes the result with the image by the
  selection's weights afterwards.
- Images must have 1 or 3 channels.
- It cannot be an adjustment layer. The history keeps the result and does not run the program again
  for undo and redo.

## See also

- [Gradient Removal](gradient_removal.md), Starbench's own removal of a background
- [Gradient Removal by Reference](reference_gradient_removal.md)
- [Denoising (GraXpert)](graxpert_denoising.md)
- [External tools](../user/external-tools.md)
