<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Deconvolution (BlurXTerminator)

`rc_astro_deconvolution` · Menu: External Tools · Needs: RC-Astro's BlurXTerminator with the command line `rc-astro`, installed by you

BlurXTerminator returns the image with its stars and details sharpened, or with its star shapes
corrected only.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

Use it on a linear image, before any stretch. The window offers three ways to run it:

- With both switches off: stars and details are sharpened.
- **Lunar/planetary mode**: for images without stars, such as the Moon or a planet. Only details are
  sharpened, by the **PSF diameter** you give.
- **Correct only**: star shapes are corrected, without sharpening.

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
`starbench-cli apply rc_astro_deconvolution input.xisf output.xisf --correct-only true`
([Command line](../cli.md)) or `starbench.rc_astro_deconvolution(image, correct_only=True)`
([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS rc_astro_deconvolution -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Correct only | `correct_only` | | `true` or `false` | `false` | | Only corrects star shapes, without sharpening; the other parameters except the model version, tile overlap and device are then not used. |
| Lunar/planetary mode | `lunar_planetary` | | `true` or `false` | `false` | `correct_only` is `false` | For images without stars, such as the Moon or a planet: BlurXTerminator then sharpens details only, by the PSF diameter that you give (the FWHM in pixels that stars would have with the same telescope, camera and processing), and Sharpen stars, Adjust star halos and Automatic PSF are not used. Not used with Correct only. |
| Sharpen stars | `sharpen_stars` | | real number from 0 to 0.7 | `0.5` | `correct_only` is `false`, and `lunar_planetary` is `false` | How much stars are sharpened (made smaller), from 0 to 0.7. Not used with Correct only or in lunar/planetary mode. |
| Adjust star halos | `adjust_halos` | | real number from -0.5 to 0.5 | `0` | `correct_only` is `false`, and `lunar_planetary` is `false` | Makes star halos smaller (below 0) or larger (above 0). Not used with Correct only or in lunar/planetary mode. |
| Sharpen details | `sharpen_nonstellar` | | real number from 0 to 1 | `0.5` | `correct_only` is `false` | How much everything but the stars is sharpened, from 0 to 1. Not used with Correct only. |
| Automatic PSF | `automatic_psf` | PSF | `true` or `false` | `true` | `correct_only` is `false`, and `lunar_planetary` is `false` | Lets BlurXTerminator measure the blur of details from the stars of the image; off uses the PSF diameter below. Not used with Correct only or in lunar/planetary mode, which always takes the diameter. |
| PSF diameter | `psf_diameter` | PSF | real number from 0 to 8 px | `0` px | `correct_only` is `false`, and (`lunar_planetary` is `true`, or `automatic_psf` is `false`) | The blur of details as a diameter in pixels (the FWHM of the stars), used when Automatic PSF is off and in lunar/planetary mode. In that mode it is the FWHM that stars would have with the same telescope, camera and processing, above 0; outside it, it must be 0 while Automatic PSF is on. |
| Model version | `ml_version` | Model, tiles and device | one of a list that the program puts together when it runs; `starbench-cli describe rc_astro_deconvolution` prints it | `newest` | | Which version of the AI model of BlurXTerminator runs: the newest that its licence covers, or an earlier one, such as the one an earlier result was made with. The versions are listed once Starbench has asked the RC-Astro command line (Test in the settings of External Tools, or starbench-cli tools); a version the licence does not cover is refused. |
| Tile overlap | `overlap` | Model, tiles and device | real number from 0 to 0.5 | `0.2` | | How much neighbouring tiles overlap, as a fraction of a tile. More overlap can hide tile seams and takes longer. |
| Device | `tool_device` | Model, tiles and device | one of `auto`, `gpu`, `cpu` | `auto` | | Where the RC-Astro tool runs its AI model (its own choice of device, independent of the device chosen in Starbench).<br>`auto` (Automatic): The first usable graphics card, else the processor.<br>`gpu` (Graphics card): A graphics card.<br>`cpu` (Processor): The processor. |

<!-- END GENERATED PARAMETERS rc_astro_deconvolution -->

The PSF is the point spread function, the shape a point of light takes in the image; its diameter is
the full width at half maximum (FWHM) in pixels. With **Correct only** off, Starbench refuses two
settings before the run:

- in lunar/planetary mode a **PSF diameter** of 0; its message says that with 0 BlurXTerminator does
  not sharpen the details;
- outside that mode a **PSF diameter** other than 0 while **Automatic PSF** is on.

Code: `engine/src/external/rc_astro.cpp`, type `RcAstroDeconvolution`, function `check_options`.

## What Starbench does around the run

- **Handing over.** Starbench writes the image with its header keywords to `input.fits`, as 32-bit
  floating point, in a new folder `starbench-rc_astro-…` in the temporary directory of the system.
  The folder and its contents are removed after the run, also after a failure or a cancellation; a
  file that cannot be removed then is left behind.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** BlurXTerminator is given samples from 0 to 1 only. Before writing, Starbench changes
  each sample $v$ into the sample $u$ of the file:

  $$
  u = \begin{cases}
  0 & v \text{ is NaN} \cr
  \min(\max(v, 0), 1) & \text{otherwise}
  \end{cases}
  $$

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.
  Starbench's choice: BlurXTerminator takes samples from 0 to 1 only, as the description of the
  process says. By the same formula infinite values become 0 or 1 by their sign.

  After the run the step says how many samples were above 1 (with the highest), below 0 (with the
  lowest), infinite or without a value. What lay outside the range is not put back into the result.
  To keep values above 1, scale the image down with [Pixel Math](pixel_math.md) before the step and
  back up after it.

  Code: `engine/src/process/sample_range.cpp`, function `report_limited_range`.

- **Arguments.** `bxt`, `input.fits`, `-o` with `result.fits`, `--json`, `--device` (**Device**),
  `--ml-version` when **Model version** names one (none for **Newest**), `--overlap` and then:

  | Way to run it | Further arguments |
  |---|---|
  | Correct only | `--correct-only` |
  | Lunar/planetary mode | `--lp`, `--nsd` (PSF diameter), `--sn` (Sharpen details) |
  | Both switches off | `--ss` (Sharpen stars), `--ash` (Adjust star halos), `--sn`; with Automatic PSF off also `--ansp=false` and `--nsd` |

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `prepare`; type
  `RcAstroDeconvolution`, function `add_options`.

- **Before the run.** Once Test (or `starbench.probe_external_tool` in the same Python session) has
  asked, a model version that the answer did not list is refused. Otherwise the version is passed on
  and the program decides.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `check_combination`.

- **Running.** The program runs as a separate process with the temporary folder as its working
  directory. **Cancel** stops it, and so does the time limit (one hour unless you set another).

  Code: `engine/src/external/bridge.cpp`, function `compute`.

  Progress and error messages come from the program's JSON lines.

- **Result.** Starbench reads `result.fits` from the folder. It must be an image it can read, with
  the width, height and number of channels of the input. The header keywords and the ICC profile of
  your image are put back on it.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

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

- BlurXTerminator gets the whole image. With a selection, Starbench mixes the result with the image
  by the selection's weights afterwards. Where nothing is selected the image keeps its own samples,
  also those outside 0 to 1.
- Images must have 1 or 3 channels.
- It cannot be an adjustment layer. The history keeps the result and does not run the program again
  for undo and redo.

## See also

- [Star Removal (StarXTerminator)](rc_astro_star_removal.md)
- [Noise Reduction (NoiseXTerminator)](rc_astro_noise_reduction.md)
- [Wavelet Sharpening](wavelet_sharpening.md), Starbench's own sharpening
- [External tools](../user/external-tools.md)
