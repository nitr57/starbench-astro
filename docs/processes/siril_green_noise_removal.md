<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Green Noise Removal (Siril)

`siril_green_noise_removal` · Menu: External Tools · Needs: Siril (its program `siril-cli`, 1.2 or newer), installed by you

Siril returns the colour image with green lowered where it is stronger than red and blue allow.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

[External tools](../user/external-tools.md) says how to install Siril, [where Starbench looks for
it](../user/external-tools.md#how-starbench-finds-a-program) and [what the window
shows](../user/external-tools.md#when-a-tool-is-missing) while it is not found.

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

- The keywords of a flux calibration are removed from the header, since a sample no longer stands
  for the same amount of light; see [Flux scale](../methods/flux-scale.md).
- Only colour images; Starbench refuses an image with 1 channel.
- What holds for every bridge, such as the whole image going to the program and no use as an
  adjustment layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [SCNR](green_cast_removal.md), Starbench's own removal of a green cast
- [External tools](../user/external-tools.md)
