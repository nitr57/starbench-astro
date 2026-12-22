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

See [External tools](../user/external-tools.md) and [Licensing](../licensing.md#other-programs).

Where the program is set up is on [External tools](../user/external-tools.md), with the order in
which Starbench looks for it. It looks for `rc-astro` on `PATH`, then in `/opt/rc-astro` on Linux,
in `/Applications/RC-Astro/CLI` on macOS and in `RC-Astro\CLI` under Program Files on Windows.
Finding the program does not run it; it only checks for an executable file. **Test** in Edit ›
Settings › External Tools and `starbench-cli tools` run it with `--json` to read what it reports.

While RC-Astro is not found, the window says so and **Apply** is off.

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
| Model version | `ml_version` | Fine tuning | one of a list that the program puts together when it runs; `starbench-cli describe rc_astro_star_removal` prints it | `newest` | Which version of the AI model of StarXTerminator runs: the newest that its licence covers, or an earlier one, such as the one an earlier result was made with. The versions are listed once Starbench has asked the RC-Astro command line (Test in the settings of External Tools, or starbench-cli tools); a version the licence does not cover is refused. |
| Tile overlap | `overlap` | Fine tuning | real number from 0 to 0.5 | `0.2` | How much neighbouring tiles overlap, as a fraction of a tile. More overlap can hide tile seams and takes longer. |
| Device | `tool_device` | Fine tuning | one of `auto`, `gpu`, `cpu` | `auto` | Where the RC-Astro tool runs its AI model (its own choice of device, independent of the device chosen in Starbench).<br>`auto` (Automatic): The first usable graphics card, else the processor.<br>`gpu` (Graphics card): A graphics card.<br>`cpu` (Processor): The processor. |

<!-- END GENERATED PARAMETERS rc_astro_star_removal -->

## What Starbench does around the run

- **Handing over.** Starbench writes the image with its header keywords to `input.fits`, as 32-bit
  floating point, in a new folder `starbench-rc_astro-…` in the temporary directory of the system.
  The folder and its contents are removed after the run, also after a failure or a cancellation; a
  file that cannot be removed then is left behind.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** StarXTerminator is given samples from 0 to 1 only. Before writing, Starbench changes
  each sample $v$ into the sample $u$ of the file:

  $$
  u = \begin{cases}
  0 & v \text{ is NaN} \cr
  \min(\max(v, 0), 1) & \text{otherwise}
  \end{cases}
  $$

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.
  Starbench's choice: StarXTerminator takes samples from 0 to 1 only, as the description of the
  process says. By the same formula infinite values become 0 or 1 by their sign.

  After the run the step says how many samples were above 1 (with the highest), below 0 (with the
  lowest), infinite or without a value. What lay outside the range is not put back into the result.
  To keep values above 1, scale the image down with [Pixel Math](pixel_math.md) before the step and
  back up after it.

  Code: `engine/src/process/sample_range.cpp`, function `report_limited_range`.

- **Arguments.** `sxt`, `input.fits`, `-o` with `result.fits`, `--json`, `--device` (**Device**),
  `--ml-version` (0, which asks for the newest, when **Model version** is **Newest**), `--overlap`,
  `--depth 32F`; for the stars alone also `--difference`, and `--unscreen` for **Stars, unscreened**
  (both added by `configure_request`).

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `prepare`; type
  `RcAstroStarRemoval`, function `add_options`.

- **Before the run.** Once Test (or `starbench.probe_external_tool` in the same Python session) has
  asked, a model version that the answer did not list is refused. Otherwise the version is passed on
  and the program decides.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `check_combination`.

- **Asking the program first.** For the stars alone, and where messages of the step are shown,
  Starbench first runs `rc-astro sxt --ml-version <version> --json` without an image, for at most 15
  seconds. If the answer lists only the older argument `--stars`, that is passed instead of
  `--difference`. The step's message names the version that was requested and the one the program
  reported, or says that it reported none. If the run itself reports a version, the message names
  only that one.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroStarRemoval`, functions `configure_request`
  and `read_line` of `RcAstroBridge`.

- **Running.** The program runs as a separate process with the temporary folder as its working
  directory. **Cancel** stops it, and so does the time limit (one hour unless you set another).

  Code: `engine/src/external/bridge.cpp`, function `compute`.

  Progress and error messages come from the program's JSON lines.

- **Result.** Starbench reads `result.fits` (for the stars alone, the other file the program reports
  as written) from the folder. It must be an image it can read, with the width, height and number of
  channels of the input. The header keywords and the ICC profile of your image are put back on it. A
  stars file outside the temporary folder is not read.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroStarRemoval`, function `result_file`.

- **Failure.** If RC-Astro runs into the time limit, ends abnormally or with an exit code other than
  0, or leaves no usable result, the step fails and the image stays as it was. The message names
  RC-Astro. When RC-Astro ends with a failure or writes no result, the message also gives the error
  it reported, or else its last lines of output. Exit code 77 has a message of its own. A run on the
  graphics card that ran out of its memory says so and what to try.

  Code: `engine/src/external/bridge.cpp`, function `compute`.

## GPU

**Device** passes `--device auto`, `gpu` or `cpu` to the command line. Runs with **Automatic** or
**Graphics card** may use the graphics card. Runs that may use the graphics card take turns in one
Starbench program, first come, first served; a waiting run can be cancelled. The device chosen in
Starbench does not reach the program. A run with **Processor** does not wait.

Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `tool_device`.

## Limits

- StarXTerminator gets the whole image. With a selection, Starbench mixes the result with the image
  by the selection's weights afterwards. Where nothing is selected the image keeps its own samples,
  also those outside 0 to 1.
- Images must have 1 or 3 channels.
- It cannot be an adjustment layer. The history keeps the result and does not run the program again
  for undo and redo.

## See also

- [Star Removal (StarNet)](starnet_star_removal.md)
- [Removed part](../methods/removed-part.md)
- [Star Stretch](star_stretch.md)
- [External tools](../user/external-tools.md)
