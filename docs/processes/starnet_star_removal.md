<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Removal (StarNet)

`starnet_star_removal` · Menu: External Tools · Needs: StarNet2 2.6 or newer (the program `starnet2`), installed by you

StarNet2 returns the image without its stars, or the stars alone.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

For a linear image (before any stretch), switch **Linear image** on: StarNet2 then brightens the
image for its network and reverses that afterwards, so that the result is linear too.

The window has a row **Stars** that keeps the stars taken out, by default
**As a layer above, screened**; it can be set only while **Result** is **Starless image** and the
process acts on the pixels of one layer. The added forms fit a linear image, the screened forms a
stretched one, so for a linear image choose **As a layer above, added**. See
[Removed part](../methods/removed-part.md). Starbench computes that part itself, so the program runs
once. The command line and Python do not offer it; there ask for the stars with **Result**.

**Stars, unscreened** is the form for adding stars to a stretched image with screen blending.

[External tools](../user/external-tools.md) says how to install StarNet2, [where Starbench looks for
it](../user/external-tools.md#how-starbench-finds-a-program) and [what the window
shows](../user/external-tools.md#when-a-tool-is-missing) while it is not found. Starbench does not
check the version of StarNet2.

StarNet and DeepSNR run only after you have read and accepted their licence agreement. See [External
tools](../user/external-tools.md) and [Licensing](../licensing.md#other-programs).

Without the window: `starbench-cli apply starnet_star_removal input.xisf output.xisf --result stars`
([Command line](../cli.md)) or `starbench.starnet_star_removal(image, result="stars")`
([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS starnet_star_removal -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Result | `result` | | one of `starless`, `stars`, `stars_unscreened` | `starless` | What becomes the image: the image without stars, or the stars alone.<br>`starless` (Starless image): The image with the stars removed.<br>`stars` (Stars, subtracted): The stars alone: image minus starless image, at least 0.<br>`stars_unscreened` (Stars, unscreened): The stars alone as a layer for screen blending with the starless image. |
| Linear image | `linear` | | `true` or `false` | `false` | On for a linear image (before any stretch): StarNet2 stretches it for its network and reverses the stretch afterwards. Off for a stretched image. |
| Upsample | `upsample` | | `true` or `false` | `false` | Lets StarNet2 work at twice the size, for small, tight stars; takes about four times as long. |
| Stride | `stride` | Fine tuning | whole number from 2 to 512 px | `256` px | Step between the tiles StarNet2 processes, an even number of pixels. Its author recommends the default of 256. |

<!-- END GENERATED PARAMETERS starnet_star_removal -->

**Stride** must be even.

## What Starbench does around the run

How a run goes, what **Cancel** and the time limit do and what a failed run leaves is under [Running
a tool](../user/external-tools.md#running-a-tool). For StarNet2 in particular:

- **Handing over.** Starbench writes `input.fits` into a new temporary folder `starbench-starnet-…`.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** StarNet2 is given samples from 0 to 1 only. What becomes of the others, and what the
  step says about them, is under [Running a tool](../user/external-tools.md#running-a-tool).

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.

  Code: `engine/src/process/sample_range.cpp`, function `report_limited_range`.

- **Arguments.** `--input`, `--output` (`starless.fits`); `--mask` (`stars.fits`) for
  **Stars, subtracted** or `--unscreen` (`stars.fits`) for **Stars, unscreened**; `--stride`;
  `--upsample` and `--linear` when on; `--machine-progress`, from whose lines Starbench shows the
  progress and takes error messages.

  Code: `engine/src/external/starnet.cpp`, type `StarnetStarRemoval`, functions `prepare` and
  `read_line`.

- **Result.** Starbench reads `starless.fits`, or `stars.fits` for the stars alone, from the folder.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

  Code: `engine/src/external/starnet.cpp`, type `StarnetStarRemoval`, function `result_file`.

## GPU

StarNet2's command line gets no choice of device from Starbench, which counts every run as one that
may use the graphics card. Such runs take turns; see [Running a
tool](../user/external-tools.md#running-a-tool).

## Limits

- The image must be at least 512 x 512 pixels, or 256 x 256 with **Upsample**.
- Starbench does not check which version of StarNet2 it runs.
- What holds for every bridge, such as images of 1 or 3 channels only and no use as an adjustment
  layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [Star Removal (StarXTerminator)](rc_astro_star_removal.md)
- [Removed part](../methods/removed-part.md)
- [Star Stretch](star_stretch.md)
- [External tools](../user/external-tools.md)
