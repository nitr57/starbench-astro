<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Unclip Stars (Siril)

`siril_unclip_stars` · Menu: External Tools · Needs: Siril (its program `siril-cli`, 1.2 or newer), installed by you

Siril returns the image with the clipped cores of stars rounded again, and the whole image scaled so
that every sample is at most 1.

## In the program

Start it from **Process › External Tools** or from the Processes panel. It has no settings; its
window holds **Apply**. It has no preview.

[External tools](../user/external-tools.md) says how to install Siril, [where Starbench looks for
it](../user/external-tools.md#how-starbench-finds-a-program) and [what the window
shows](../user/external-tools.md#when-a-tool-is-missing) while it is not found.

Without the window: `starbench-cli apply siril_unclip_stars input.xisf output.xisf`
([Command line](../cli.md)) or `starbench.siril_unclip_stars(image)` ([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS siril_unclip_stars -->

This process has no parameters.

<!-- END GENERATED PARAMETERS siril_unclip_stars -->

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
  unclipstars
  save result
  ```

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
- What holds for every bridge, such as images of 1 or 3 channels only and no use as an adjustment
  layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [Halo Removal](halo_removal.md)
- [Star Removal (StarNet)](starnet_star_removal.md)
- [Star Removal (StarXTerminator)](rc_astro_star_removal.md)
- [External tools](../user/external-tools.md)
