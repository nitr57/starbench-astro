<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Noise Reduction (DeepSNR)

`deepsnr_noise_reduction` · Menu: External Tools · Needs: DeepSNR (the program `deepsnr`), installed by you

DeepSNR returns the image with its noise reduced.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

For a linear image (before any stretch), switch **Linear image** on: DeepSNR then brightens each
channel for its network and reverses that afterwards, so that the result is linear too.

Where the program is set up is on [External tools](../user/external-tools.md), with the order in
which Starbench looks for it. It looks for `deepsnr` on `PATH`, then for `/usr/bin/deepsnr` and
`/usr/local/bin/deepsnr` on Linux (on Windows and macOS only `PATH` is searched). Finding the
program does not run it; it only checks for an executable file. **Test** in Edit › Settings ›
External Tools and `starbench-cli tools` run it with `--version` to read what it reports.

StarNet and DeepSNR run only after you have read and accepted their licence agreement. See
[External tools](../user/external-tools.md) and [Licensing](../licensing.md#other-programs). While
DeepSNR is not found, the window says so and **Apply** is off.

Without the window:
`starbench-cli apply deepsnr_noise_reduction input.xisf output.xisf --linear true`
([Command line](../cli.md)) or `starbench.deepsnr_noise_reduction(image, linear=True)`
([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS deepsnr_noise_reduction -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Model | `model` | | one of `v2`, `v1` | `v2` | The neural network DeepSNR uses: model 2, its default, for colour and mono images, or the older model 1 for colour images only.<br>`v2` (Model 2): For colour and mono images.<br>`v1` (Model 1): The older model, for colour images only. |
| Linear image | `linear` | | `true` or `false` | `false` | On for a linear image (before any stretch): DeepSNR stretches each channel for its network and reverses the stretch afterwards. Off for a stretched image. |
| Stride | `stride` | Fine tuning | whole number from 2 to 512 px | `480` px | Step between the tiles of 512 pixels DeepSNR processes, an even number of pixels. Smaller steps let the tiles overlap more and take longer; DeepSNR's default is 480. |
| Shadows clipping | `shadows_clipping` | Fine tuning | real number from -10 to -0.1 sigma | `-2.8` sigma | Used with Linear image only: where the black point of DeepSNR's stretch lies, in noise widths from the background (normalised median absolute deviations), a negative number. DeepSNR's default is -2.8. |
| Target background | `target_background` | Fine tuning | real number from 0.01 to 0.99 | `0.25` | Used with Linear image only: the brightness the background has in DeepSNR's stretch, from 0 (black) to 1 (white). DeepSNR's default is 0.25. |

<!-- END GENERATED PARAMETERS deepsnr_noise_reduction -->

**Stride** must be even. **Shadows clipping** and **Target background** reach DeepSNR only with
**Linear image** on.

## What Starbench does around the run

- **Handing over.** Starbench writes the image with its header keywords to `input.fits`, as 32-bit
  floating point, in a new folder `starbench-deepsnr-…` in the temporary directory of the system.
  The folder and its contents are removed after the run, also after a failure or a cancellation; a
  file that cannot be removed then is left behind.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** DeepSNR is given samples from 0 to 1 only. Before writing, Starbench changes each
  sample $v$ into the sample $u$ of the file:

  $$
  u = \begin{cases}
  0 & v \text{ is NaN} \cr
  \min(\max(v, 0), 1) & \text{otherwise}
  \end{cases}
  $$

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.
  Starbench's choice: DeepSNR takes samples from 0 to 1 only, as the description of the process
  says. By the same formula infinite values become 0 or 1 by their sign.

  After the run the step says how many samples were above 1 (with the highest), below 0 (with the
  lowest), infinite or without a value. What lay outside the range is not put back into the result.
  To keep values above 1, scale the image down with [Pixel Math](pixel_math.md) before the step and
  back up after it.

  Code: `engine/src/process/sample_range.cpp`, function `report_limited_range`.

- **Arguments.** `--input`, `--output` (`denoised.fits`), `--model 1` or `2`, `--stride`; with
  **Linear image** also `--linear`, `--shadows-clipping` and `--target-background`; at the end
  `--quiet` and `--machine-progress`, from whose lines Starbench shows the progress and takes error
  messages.

  Code: `engine/src/external/deepsnr.cpp`, type `DeepsnrNoiseReduction`, functions `prepare` and
  `read_line`.

- **Running.** The program runs as a separate process with the temporary folder as its working
  directory. **Cancel** stops it, and so does the time limit (one hour unless you set another).

  Code: `engine/src/external/bridge.cpp`, function `compute`.

- **Result.** Starbench reads `denoised.fits` from the folder. It must be an image it can read, with
  the width, height and number of channels of the input. The header keywords and the ICC profile of
  your image are put back on it.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

- **Failure.** If DeepSNR runs into the time limit, ends abnormally or with an exit code other than
  0, or leaves no usable result, the step fails and the image stays as it was. The message names
  DeepSNR. When DeepSNR ends with a failure or writes no result, the message also gives the error it
  reported, or else its last lines of output. A run on the graphics card that ran out of its memory
  says so and what to try.

  Code: `engine/src/external/bridge.cpp`, function `compute`.

## GPU

DeepSNR's command line gets no choice of device from Starbench, which counts every run as one that
may use the graphics card. Runs that may use the graphics card take turns in one Starbench program,
first come, first served; a waiting run can be cancelled. The device chosen in Starbench does not
reach the program.

## Limits

- DeepSNR is made for noise that changes from pixel to pixel, as in a stack of many frames; noise
  that is correlated over several pixels, such as walking noise, gives poor results.
- The image must be at least 512 x 512 pixels.
- Model 1 takes colour images only; Starbench refuses a mono image with it. DeepSNR itself counts a
  colour image whose three channels are equal as mono, which model 1 does not take.
- There is no setting for the strength of the reduction.
- DeepSNR gets the whole image. With a selection, Starbench mixes the result with the image by the
  selection's weights afterwards. Where nothing is selected the image keeps its own samples, also
  those outside 0 to 1.
- Images must have 1 or 3 channels.
- It cannot be an adjustment layer. The history keeps the result and does not run the program again
  for undo and redo.

## See also

- [Denoising (GraXpert)](graxpert_denoising.md)
- [Noise Reduction (NoiseXTerminator)](rc_astro_noise_reduction.md)
- [Denoise (Siril)](siril_denoise.md)
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), Starbench's own noise reduction
- [External tools](../user/external-tools.md)
