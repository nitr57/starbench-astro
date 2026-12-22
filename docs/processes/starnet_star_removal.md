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

Where the program is set up is on [External tools](../user/external-tools.md), with the order in
which Starbench looks for it. It looks for `starnet2` on `PATH`, then in `/usr/bin` and
`/usr/local/bin` on Linux, in `/usr/local/bin` on macOS and in `StarNet2\bin` under Program Files on
Windows. Finding the program does not run it; it only checks for an executable file. **Test** in
Edit › Settings › External Tools and `starbench-cli tools` run it with `--version` to read what it
reports.

StarNet and DeepSNR run only after you have read and accepted their licence agreement. See
[External tools](../user/external-tools.md) and [Licensing](../licensing.md#other-programs). While
StarNet2 is not found, the window says so and **Apply** is off.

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

- **Handing over.** Starbench writes the image with its header keywords to `input.fits`, as 32-bit
  floating point, in a new folder `starbench-starnet-…` in the temporary directory of the system.
  The folder and its contents are removed after the run, also after a failure or a cancellation; a
  file that cannot be removed then is left behind.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** StarNet2 is given samples from 0 to 1 only. Before writing, Starbench changes each
  sample $v$ into the sample $u$ of the file:

  $$
  u = \begin{cases}
  0 & v \text{ is NaN} \cr
  \min(\max(v, 0), 1) & \text{otherwise}
  \end{cases}
  $$

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.
  Starbench's choice: StarNet2 takes samples from 0 to 1 only, as the description of the process
  says. By the same formula infinite values become 0 or 1 by their sign.

  After the run the step says how many samples were above 1 (with the highest), below 0 (with the
  lowest), infinite or without a value. What lay outside the range is not put back into the result.
  To keep values above 1, scale the image down with [Pixel Math](pixel_math.md) before the step and
  back up after it.

  Code: `engine/src/process/sample_range.cpp`, function `report_limited_range`.

- **Arguments.** `--input`, `--output` (`starless.fits`); `--mask` (`stars.fits`) for
  **Stars, subtracted** or `--unscreen` (`stars.fits`) for **Stars, unscreened**; `--stride`;
  `--upsample` and `--linear` when on; `--machine-progress`, from whose lines Starbench shows the
  progress and takes error messages.

  Code: `engine/src/external/starnet.cpp`, type `StarnetStarRemoval`, functions `prepare` and
  `read_line`.

- **Running.** The program runs as a separate process with the temporary folder as its working
  directory. **Cancel** stops it, and so does the time limit (one hour unless you set another).

  Code: `engine/src/external/bridge.cpp`, function `compute`.

- **Result.** Starbench reads `starless.fits`, or `stars.fits` for the stars alone, from the folder.
  It must be an image it can read, with the width, height and number of channels of the input. The
  header keywords and the ICC profile of your image are put back on it.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

  Code: `engine/src/external/starnet.cpp`, type `StarnetStarRemoval`, function `result_file`.

- **Failure.** If StarNet2 runs into the time limit, ends abnormally or with an exit code other than
  0, or leaves no usable result, the step fails and the image stays as it was. The message names
  StarNet2. When StarNet2 ends with a failure or writes no result, the message also gives the error
  it reported, or else its last lines of output. A run on the graphics card that ran out of its
  memory says so and what to try.

  Code: `engine/src/external/bridge.cpp`, function `compute`.

## GPU

StarNet2's command line gets no choice of device from Starbench, which counts every run as one that
may use the graphics card. Runs that may use the graphics card take turns in one Starbench program,
first come, first served; a waiting run can be cancelled. The device chosen in Starbench does not
reach the program.

## Limits

- The image must be at least 512 x 512 pixels, or 256 x 256 with **Upsample**.
- Starbench does not check which version of StarNet2 it runs.
- StarNet2 gets the whole image. With a selection, Starbench mixes the result with the image by the
  selection's weights afterwards. Where nothing is selected the image keeps its own samples, also
  those outside 0 to 1.
- Images must have 1 or 3 channels.
- It cannot be an adjustment layer. The history keeps the result and does not run the program again
  for undo and redo.

## See also

- [Star Removal (StarXTerminator)](rc_astro_star_removal.md)
- [Removed part](../methods/removed-part.md)
- [Star Stretch](star_stretch.md)
- [External tools](../user/external-tools.md)
