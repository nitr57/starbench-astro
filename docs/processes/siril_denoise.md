<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Denoise (Siril)

`siril_denoise` · Menu: External Tools · Needs: Siril (its program `siril-cli`, 1.2 or newer), installed by you

Siril returns the image with its noise reduced.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

It takes linear and stretched images and does not stretch them.

Where the program is set up is on [External tools](../user/external-tools.md), with the order in
which Starbench looks for it. It looks for `siril-cli` on `PATH`, then in `/usr/bin` and
`/usr/local/bin` on Linux, the application in `/Applications` on macOS and `Siril\bin` under Program
Files on Windows. Finding the program does not run it; it only checks for an executable file.
**Test** in Edit › Settings › External Tools and `starbench-cli tools` run it with `--version` to
read what it reports.

While Siril is not found, the window says so and **Apply** is off.

Without the window: `starbench-cli apply siril_denoise input.xisf output.xisf --modulation 0.8`
([Command line](../cli.md)) or `starbench.siril_denoise(image, modulation=0.8)`
([Python](../python.md)).

## Parameters

<!-- BEGIN GENERATED PARAMETERS siril_denoise -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Modulation | `modulation` | | real number from 0 to 1 | `1` | How much of the denoised image the result holds, from 0 (the image unchanged) to 1 (fully denoised): modulation x denoised + (1 - modulation) x image. |
| Correct hot and cold pixels | `cosmetic_correction` | | `true` or `false` | `true` | Lets Siril correct isolated hot and cold pixels before denoising. |
| Stabilise variance | `stabilise_variance` | Fine tuning | `true` or `false` | `false` | Applies a variance-stabilising transform first, which helps images with few photons, such as short or narrowband exposures. |
| Channels separately | `independent_channels` | Fine tuning | `true` or `false` | `false` | Denoises each channel of a colour image on its own: slower, avoids rare blocky colour artefacts. |

<!-- END GENERATED PARAMETERS siril_denoise -->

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
  denoise [-nocosmetic] -mod=<Modulation> [-vst] [-indep]
  save result
  ```

  `-nocosmetic` is given when **Correct hot and cold pixels** is off, `-vst` with
  **Stabilise variance**, `-indep` with **Channels separately**.

  Code: `engine/src/external/siril.cpp`, type `SirilDenoise`, function `command`.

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

- Siril gets the whole image. With a selection, Starbench mixes the result with the image by the
  selection's weights afterwards.
- Images must have 1 or 3 channels.
- It cannot be an adjustment layer. The history keeps the result and does not run the program again
  for undo and redo.

## See also

- [Noise Reduction (DeepSNR)](deepsnr_noise_reduction.md)
- [Denoising (GraXpert)](graxpert_denoising.md)
- [Noise Reduction (NoiseXTerminator)](rc_astro_noise_reduction.md)
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), Starbench's own noise reduction
- [External tools](../user/external-tools.md)
