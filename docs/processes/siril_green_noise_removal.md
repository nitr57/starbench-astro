<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Green Noise Removal (Siril)

`siril_green_noise_removal` · Menu: External Tools · Needs: Siril (its program `siril-cli`, 1.2 or newer), installed by you

Siril returns the colour image with green lowered where it is stronger than red and blue allow.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

Where the program is set up is on [External tools](../user/external-tools.md), with the order in
which Starbench looks for it. It looks for `siril-cli` on `PATH`, then in `/usr/bin` and
`/usr/local/bin` on Linux, the application in `/Applications` on macOS and `Siril\bin` under Program
Files on Windows. Finding the program does not run it; it only checks for an executable file.
**Test** in Edit › Settings › External Tools and `starbench-cli tools` run it with `--version` to
read what it reports.

While Siril is not found, the window says so and **Apply** is off.

Without the window:
`starbench-cli apply siril_green_noise_removal input.xisf output.xisf --method maximum_neutral`
([Command line](../cli.md)) or
`starbench.siril_green_noise_removal(image, method="maximum_neutral")` ([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS siril_green_noise_removal -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Method | `method` | one of `average_neutral`, `maximum_neutral`, `maximum_mask`, `additive_mask` | `average_neutral` | How the neutral level for green is taken from red and blue.<br>`average_neutral` (Average neutral): Green at most the average of red and blue.<br>`maximum_neutral` (Maximum neutral): Green at most the larger of red and blue.<br>`maximum_mask` (Maximum mask): A mask from the larger of red and blue; the amount applies.<br>`additive_mask` (Additive mask): A mask from red plus blue; the amount applies. |
| Amount | `amount` | real number from 0 to 1 | `1` | How strongly the masked methods act, from 0 to 1; the neutral methods do not use it. |
| Preserve lightness | `preserve_lightness` | `true` or `false` | `true` | Keeps the lightness of each pixel; off lets the image get darker where green is taken out. |

<!-- END GENERATED PARAMETERS siril_green_noise_removal -->

## What Starbench does around the run

- **Handing over.** Starbench writes the image with its header keywords to `input.fits`, as 32-bit
  floating point, in a new folder `starbench-siril-…` in the temporary directory of the system. The
  folder and its contents are removed after the run, also after a failure or a cancellation; a file
  that cannot be removed then is left behind.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

  Samples are written as they are: none is limited to a range, and NaN and infinite values stay.

- **Script.** Starbench writes `starbench.ssf` beside it. No text of yours goes into the script:

  ```text
  requires 1.2.0
  set32bits
  load input
  rmgreen [-nopreserve] <type> [<Amount>]
  save result
  ```

  The type is 0 for **Average neutral**, 1 for **Maximum neutral**, 2 for **Maximum mask** and 3 for
  **Additive mask**. **Amount** is given for types 2 and 3 only. `-nopreserve` is given when
  **Preserve lightness** is off.

  Code: `engine/src/external/siril.cpp`, type `SirilGreenNoiseRemoval`, function `command`.

  Code: `engine/src/external/siril.cpp`, type `SirilBridge`, function `prepare`.

- **Arguments.** `-d` with the temporary folder and `-s` with the script.

  Code: `engine/src/external/siril.cpp`, type `SirilBridge`, function `prepare`.

- **Running.** The program runs as a separate process with the temporary folder as its working
  directory. **Cancel** stops it, and so does the time limit (one hour unless you set another).

  Code: `engine/src/external/bridge.cpp`, function `compute`.

  Starbench reads no progress from Siril.

- **Result.** Starbench reads `result.fit`, `result.fits` or `result.fts`, whichever Siril wrote,
  from the folder. It must be an image it can read, with the width, height and number of channels of
  the input. The header keywords and the ICC profile of your image are put back on it.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

  Code: `engine/src/external/siril.cpp`, type `SirilBridge`, function `result_file`.

- **Failure.** If Siril runs into the time limit, ends abnormally or with an exit code other than 0,
  or leaves no usable result, the step fails and the image stays as it was. The message names Siril.
  When Siril ends with a failure or writes no result, the message also gives the error it reported,
  or else its last lines of output.

  Code: `engine/src/external/bridge.cpp`, function `compute`.

## GPU

Starbench passes Siril no choice of device and treats the run as one on the processor: it does not
wait for the turn on the graphics card. The device chosen in Starbench does not reach Siril.

Code: `engine/src/external/bridge.cpp`, function `tool_device`.

## Limits

- The keywords of a flux calibration are removed from the header, since a sample no longer stands
  for the same amount of light; see [Flux scale](../methods/flux-scale.md).
- Siril gets the whole image. With a selection, Starbench mixes the result with the image by the
  selection's weights afterwards.
- Only colour images; Starbench refuses an image with 1 channel.
- It cannot be an adjustment layer. The history keeps the result and does not run the program again
  for undo and redo.

## See also

- [SCNR](green_cast_removal.md), Starbench's own removal of a green cast
- [External tools](../user/external-tools.md)
