<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Noise Reduction (NoiseXTerminator)

`rc_astro_noise_reduction` · Menu: External Tools · Needs: RC-Astro's NoiseXTerminator with the command line `rc-astro`, installed by you

NoiseXTerminator returns the image with its noise reduced.

## In the program

Start it from **Process › External Tools** or from the Processes panel. Its window holds the
settings below and **Apply**. It has no preview.

It takes linear and stretched images and does not stretch them. **Intensity/colour separation** and
**Frequency separation** choose which strengths the window shows; the rows of the others are hidden.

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
| Model version | `ml_version` | Fine tuning | one of a list that the program puts together when it runs; `starbench-cli describe rc_astro_noise_reduction` prints it | `newest` | | Which version of the AI model of NoiseXTerminator runs: the newest that its licence covers, or an earlier one, such as the one an earlier result was made with. Test in the settings of External Tools asks the RC-Astro command line for the versions; they are then listed here until Starbench closes, and one that the licence does not cover is refused. Without that answer the version is passed on as it is. |
| Tile overlap | `overlap` | Fine tuning | real number from 0 to 0.5 | `0.2` | | How much neighbouring tiles overlap, as a fraction of a tile. More overlap can hide tile seams and takes longer. |
| Device | `tool_device` | Fine tuning | one of `auto`, `gpu`, `cpu` | `auto` | | Where the RC-Astro tool runs its AI model (its own choice of device, independent of the device chosen in Starbench).<br>`auto` (Automatic): The first usable graphics card, else the processor.<br>`gpu` (Graphics card): A graphics card.<br>`cpu` (Processor): The processor. |

<!-- END GENERATED PARAMETERS rc_astro_noise_reduction -->

## What Starbench does around the run

How a run goes, what **Cancel** and the time limit do and what a failed run leaves is under [Running
a tool](../user/external-tools.md#running-a-tool). For NoiseXTerminator in particular:

- **Handing over.** Starbench writes `input.fits` into a new temporary folder
  `starbench-rc_astro-…`.

  Code: `engine/src/external/exchange.cpp`, functions `ExchangeFolder` and `write_exchange_input`.

- **Range.** NoiseXTerminator is given samples from 0 to 1 only. What becomes of the others, and
  what the step says about them, is under [Running a
  tool](../user/external-tools.md#running-a-tool).

  Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.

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
  asked and the answer lists the model versions of this product, one that is not in the list is
  refused. Otherwise the version is passed on and the program decides.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `check_combination`.

- **Result.** Starbench reads `result.fits` from the folder.

  Code: `engine/src/external/exchange.cpp`, function `read_exchange_result`.

- **Progress and errors.** Progress and error messages come from the program's JSON lines. Exit code
  77 has a message of its own.

  Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, functions `read_line` and
  `exit_code_message`.

## GPU

**Device** passes `--device auto`, `gpu` or `cpu` to the command line. Runs with **Automatic** or
**Graphics card** wait for their turn on the graphics card; see [Running a
tool](../user/external-tools.md#running-a-tool). A run with **Processor** does not wait.

Code: `engine/src/external/rc_astro.cpp`, type `RcAstroBridge`, function `tool_device`.

## Limits

- On a mono image the colour strengths do nothing.
- What holds for every bridge, such as images of 1 or 3 channels only and no use as an adjustment
  layer, is under [Running a tool](../user/external-tools.md#running-a-tool).

## See also

- [Noise Reduction (DeepSNR)](deepsnr_noise_reduction.md)
- [Denoising (GraXpert)](graxpert_denoising.md)
- [Denoise (Siril)](siril_denoise.md)
- [Wavelet Noise Reduction](wavelet_noise_reduction.md), Starbench's own noise reduction
- [External tools](../user/external-tools.md)
