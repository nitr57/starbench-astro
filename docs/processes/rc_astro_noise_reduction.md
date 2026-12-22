<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Noise Reduction (NoiseXTerminator)

`rc_astro_noise_reduction` · Menu: External Tools · Needs: RC-Astro's NoiseXTerminator with the command line `rc-astro`, installed by you

NoiseXTerminator returns the image with its noise reduced.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

It takes linear and stretched images and does not stretch them. **Intensity/colour separation** and
**Frequency separation** choose which strengths the window shows; the rows of the others are hidden.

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
`starbench-cli apply rc_astro_noise_reduction input.xisf output.xisf --denoise 0.8`
([Command line](../cli.md)) or `starbench.rc_astro_noise_reduction(image, denoise=0.8)`
([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS rc_astro_noise_reduction -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Intensity/colour separation | `intensity_colour_separation` | | `true` or `false` | `false` | | Reduces the noise of the intensity and that of the colour with strengths of their own. On a mono image only the intensity strengths count. |
| Frequency separation | `frequency_separation` | | `true` or `false` | `false` | | Reduces the fine and the coarse noise with strengths of their own, divided at the frequency scale. |
| Denoise | `denoise` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `false`, and `frequency_separation` is `false` | How strongly the noise is reduced, from 0 (not at all) to 1 (fully); used without intensity/colour and frequency separation. |
| Denoise intensity | `denoise_intensity` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `false` | How strongly the noise of the intensity is reduced, from 0 to 1; used with intensity/colour separation alone. |
| Denoise colour | `denoise_colour` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `false` | How strongly the noise of the colour is reduced, from 0 to 1; used with intensity/colour separation alone. It does nothing on a mono image. |
| Denoise high frequencies | `denoise_high` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `false`, and `frequency_separation` is `true` | How strongly the fine noise (small scales, below the frequency scale) is reduced, from 0 to 1; used with frequency separation alone. |
| Denoise low frequencies | `denoise_low` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `false`, and `frequency_separation` is `true` | How strongly the coarse noise (large scales, above the frequency scale) is reduced, from 0 to 1; used with frequency separation alone. |
| Intensity, high frequencies | `denoise_intensity_high` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `true` | How strongly the fine noise (small scales, below the frequency scale) of the intensity is reduced, from 0 to 1; used with intensity/colour and frequency separation. |
| Intensity, low frequencies | `denoise_intensity_low` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `true` | How strongly the coarse noise (large scales, above the frequency scale) of the intensity is reduced, from 0 to 1; used with intensity/colour and frequency separation. |
| Colour, high frequencies | `denoise_colour_high` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `true` | How strongly the fine noise (small scales, below the frequency scale) of the colour is reduced, from 0 to 1; used with intensity/colour and frequency separation. It does nothing on a mono image. |
| Colour, low frequencies | `denoise_colour_low` | Noise reduction | real number from 0 to 1 | `0.9` | `intensity_colour_separation` is `true`, and `frequency_separation` is `true` | How strongly the coarse noise (large scales, above the frequency scale) of the colour is reduced, from 0 to 1; used with intensity/colour and frequency separation. It does nothing on a mono image. |
| Frequency scale | `frequency_scale` | Noise reduction | real number from 1 to 100 px | `5` px | `frequency_separation` is `true` | Where fine noise ends and coarse noise begins, as a scale in pixels; used with frequency separation. |
| Iterations | `iterations` | Noise reduction | whole number from 1 to 5 | `2` | | How many times NoiseXTerminator denoises the image in a row; more iterations remove more noise. |
| Model version | `ml_version` | Fine tuning | one of a list that the program puts together when it runs; `starbench-cli describe rc_astro_noise_reduction` prints it | `newest` | | Which version of the AI model of NoiseXTerminator runs: the newest that its licence covers, or an earlier one, such as the one an earlier result was made with. The versions are listed once Starbench has asked the RC-Astro command line (Test in the settings of External Tools, or starbench-cli tools); a version the licence does not cover is refused. |
| Tile overlap | `overlap` | Fine tuning | real number from 0 to 0.5 | `0.2` | | How much neighbouring tiles overlap, as a fraction of a tile. More overlap can hide tile seams and takes longer. |
| Device | `tool_device` | Fine tuning | one of `auto`, `gpu`, `cpu` | `auto` | | Where the RC-Astro tool runs its AI model (its own choice of device, independent of the device chosen in Starbench).<br>`auto` (Automatic): The first usable graphics card, else the processor.<br>`gpu` (Graphics card): A graphics card.<br>`cpu` (Processor): The processor. |

<!-- END GENERATED PARAMETERS rc_astro_noise_reduction -->

## What Starbench does around the run

- **Handing over.** Starbench writes the image with its header keywords to `input.fits`, as 32-bit
  floating point, in a new folder `starbench-rc_astro-…` in the temporary directory of the system.
  The folder and its contents are removed after the run, also after a failure or a cancellation; a
  file that cannot be removed then is left behind.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** NoiseXTerminator is given samples from 0 to 1 only. Before writing, Starbench changes
  each sample $v$ into the sample $u$ of the file:

  $$
  u = \begin{cases}
  0 & v \text{ is NaN} \cr
  \min(\max(v, 0), 1) & \text{otherwise}
  \end{cases}
  $$

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.
  Starbench's choice: NoiseXTerminator takes samples from 0 to 1 only, as the description of the
  process says. By the same formula infinite values become 0 or 1 by their sign.

  After the run the step says how many samples were above 1 (with the highest), below 0 (with the
  lowest), infinite or without a value. What lay outside the range is not put back into the result.
  To keep values above 1, scale the image down with [Pixel Math](pixel_math.md) before the step and
  back up after it.

  Code: `engine/src/process/sample_range.cpp`, function `report_limited_range`.

- **Arguments.** `nxt`, `input.fits`, `-o` with `result.fits`, `--json`, `--device` (**Device**),
  `--ml-version` when **Model version** names one (none for **Newest**), `--overlap`, the strengths
  of the chosen combination, `--it` (Iterations) and, with frequency separation, `--fs` (Frequency
  scale):

  | Intensity/colour | Frequency | Strengths given |
  |---|---|---|
  | off | off | `--dn` |
  | on | off | `--di`, `--dc` |
  | off | on | `--dhf`, `--dlf` |
  | on | on | `--dihf`, `--dilf`, `--dchf`, `--dclf` |

  The two separations have no argument of their own: the strengths given say which one is meant. For
  that reason only the strengths of the chosen combination are passed.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `prepare`; type
  `RcAstroNoiseReduction`, function `add_options`.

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

- On a mono image the colour strengths do nothing.
- NoiseXTerminator gets the whole image. With a selection, Starbench mixes the result with the image
  by the selection's weights afterwards. Where nothing is selected the image keeps its own samples,
  also those outside 0 to 1.
- Images must have 1 or 3 channels.
- It cannot be an adjustment layer. The history keeps the result and does not run the program again
  for undo and redo.

## See also

- [Noise Reduction (DeepSNR)](deepsnr_noise_reduction.md)
- [Denoising (GraXpert)](graxpert_denoising.md)
- [Denoise (Siril)](siril_denoise.md)
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), Starbench's own noise reduction
- [External tools](../user/external-tools.md)
