<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Removal (StarXTerminator)

`rc_astro_star_removal` · Menu: External Tools · Needs: RC-Astro's StarXTerminator with the command line `rc-astro`, installed by you

StarXTerminator returns the image without its stars, or the stars alone.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

It takes linear and stretched images.

The window has a row **Stars** that keeps the stars taken out, by default
**As a layer above, screened**; it can be set only while **Result** is **Starless image** and the
process acts on the pixels of one layer. The added forms fit a linear image, the screened forms a
stretched one, so for a linear image choose **As a layer above, added**. See
[Removed part](../methods/removed-part.md). Starbench computes that part itself, so the program runs
once. The command line and Python do not offer it; there ask for the stars with **Result**.

**Stars, unscreened** is a layer for screen blending with the starless image.

[External tools](../user/external-tools.md) says how to install RC-Astro, [where Starbench looks for
it](../user/external-tools.md#how-starbench-finds-a-program) and [what the window
shows](../user/external-tools.md#when-a-tool-is-missing) while it is not found. See also
[Licensing](../licensing.md#other-programs).

**Model version** lists further versions after **Test** in Edit › Settings › External Tools has
asked the program. Starbench keeps the answer until it is closed or the program file changes. Where
the answer rules the product out, the window says why and **Apply** is off. `starbench-cli tools`
asks in its own run: its answer reaches neither the window nor a later `starbench-cli apply`, which
passes the chosen version on for the program to decide. In Python,
`starbench.probe_external_tool("rc_astro")` holds for the same session.

Without the window:
`starbench-cli apply rc_astro_star_removal input.xisf output.xisf --result stars`
([Command line](../cli.md)) or `starbench.rc_astro_star_removal(image, result="stars")`
([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS rc_astro_star_removal -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Result | `result` | | one of `starless`, `stars`, `stars_unscreened` | `starless` | What becomes the image: the image without stars, or the stars alone.<br>`starless` (Starless image): The image with the stars removed.<br>`stars` (Stars, subtracted): The stars alone: image minus starless image.<br>`stars_unscreened` (Stars, unscreened): The stars alone as a layer for screen blending with the starless image. |
| Model version | `ml_version` | Fine tuning | one of a list that the program puts together when it runs; `starbench-cli describe rc_astro_star_removal` prints it | `newest` | Which version of the AI model of StarXTerminator runs: the newest that its licence covers, or an earlier one, such as the one an earlier result was made with. Test in the settings of External Tools asks the RC-Astro command line for the versions; they are then listed here until Starbench closes, and one that the licence does not cover is refused. Without that answer the version is passed on as it is. |
| Tile overlap | `overlap` | Fine tuning | real number from 0 to 0.5 | `0.2` | How much neighbouring tiles overlap, as a fraction of a tile. More overlap can hide tile seams and takes longer. |
| Device | `tool_device` | Fine tuning | one of `auto`, `gpu`, `cpu` | `auto` | Where the RC-Astro tool runs its AI model (its own choice of device, independent of the device chosen in Starbench).<br>`auto` (Automatic): The first usable graphics card, else the processor.<br>`gpu` (Graphics card): A graphics card.<br>`cpu` (Processor): The processor. |

<!-- END GENERATED PARAMETERS rc_astro_star_removal -->

## What Starbench does around the run

How a run goes, what **Cancel** and the time limit do and what a failed run leaves is under [Running
a tool](../user/external-tools.md#running-a-tool). For StarXTerminator in particular:

- **Handing over.** Starbench writes `input.fits` into a new temporary folder
  `starbench-rc_astro-…`.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** StarXTerminator is given samples from 0 to 1 only. What becomes of the others, and what
  the step says about them, is under [Running a tool](../user/external-tools.md#running-a-tool).

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.

  Code: `engine/src/process/sample_range.cpp`, function `report_limited_range`.

- **Arguments.** `sxt`, `input.fits`, `-o` with `result.fits`, `--json`, `--device` (**Device**),
  `--ml-version` (0, which asks for the newest, when **Model version** is **Newest**), `--overlap`,
  `--depth 32F`; for the stars alone also `--difference`, and `--unscreen` for **Stars, unscreened**
  (both added by `configure_request`).

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `prepare`; type
  `RcAstroStarRemoval`, function `add_options`.

- **Before the run.** Once Test (or `starbench.probe_external_tool` in the same Python session) has
  asked and the answer lists the model versions of this product, one that is not in the list is
  refused. Otherwise the version is passed on and the program decides.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `check_combination`.

- **Asking the program first.** For the stars alone, and where messages of the step are shown,
  Starbench first runs `rc-astro sxt --ml-version <version> --json` without an image, for at most 15
  seconds. If the answer lists only the older argument `--stars`, that is passed instead of
  `--difference`. The step's message names the version that was requested and the one the program
  reported, or says that it reported none. If the run itself reports a version, the message names
  only that one.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroStarRemoval`, functions `configure_request`
  and `read_line` of `RcAstroBridge`.

- **Result.** Starbench reads `result.fits` (for the stars alone, the other file the program reports
  as written) from the folder. A stars file outside the temporary folder is not read.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroStarRemoval`, function `result_file`.

- **Progress and errors.** Progress and error messages come from the program's JSON lines. Exit code
  77 has a message of its own. If the program reports no stars file, the message says so, names
  StarXTerminator and gives the program's last output.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, functions `read_line` and
  `exit_code_message`; type `RcAstroStarRemoval`, function `result_file`.

## GPU

**Device** passes `--device auto`, `gpu` or `cpu` to the command line. Runs with **Automatic** or
**Graphics card** wait for their turn on the graphics card; see [Running a
tool](../user/external-tools.md#running-a-tool). A run with **Processor** does not wait.

Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `tool_device`.

## Limits

- What holds for every bridge, such as images of 1 or 3 channels only and no use as an adjustment
  layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [Star Removal (StarNet)](starnet_star_removal.md)
- [Removed part](../methods/removed-part.md)
- [Star Stretch](star_stretch.md)
- [External tools](../user/external-tools.md)
