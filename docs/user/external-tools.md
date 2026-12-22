<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# External tools

This page says how to set up the programs of other authors that some processes run, and what you see
when one is missing. The settings are in **Edit › Settings... › External Tools**. A process that
runs one of these programs is called a bridge here.

The processes are [Background Extraction (GraXpert)](../processes/graxpert_background_extraction.md),
[Denoising (GraXpert)](../processes/graxpert_denoising.md),
[Star Removal (StarNet)](../processes/starnet_star_removal.md),
[Noise Reduction (DeepSNR)](../processes/deepsnr_noise_reduction.md),
[Denoise (Siril)](../processes/siril_denoise.md),
[Green Noise Removal (Siril)](../processes/siril_green_noise_removal.md),
[Unclip Stars (Siril)](../processes/siril_unclip_stars.md),
[Star Removal (StarXTerminator)](../processes/rc_astro_star_removal.md),
[Noise Reduction (NoiseXTerminator)](../processes/rc_astro_noise_reduction.md) and
[Deconvolution (BlurXTerminator)](../processes/rc_astro_deconvolution.md).

## Installing a tool

Some processes run a program of another author: GraXpert (background extraction, denoising),
StarNet (star removal), DeepSNR (noise reduction), Siril (denoising, green noise removal, unclipping
stars) and the command line of the RC-Astro tools (star removal, noise reduction, deconvolution).
They are listed under "External Tools" in the tool panel. These programs are not part of Starbench,
and Starbench never downloads or installs them or their models:

1. Install the tool from its authors: [GraXpert](https://graxpert.com) (it downloads its AI models
   itself the first time it needs them, and contacts a server of its project whenever it starts),
   [StarNet](https://starnetastro.com/cli-tools/starnet/)
   (the command-line package, version 2.6 or newer), [DeepSNR](https://starnetastro.com) (by the
   author of StarNet; the command-line package with the program `deepsnr` and its two model files,
   kept together as its README says), [Siril](https://siril.org) (Starbench runs `siril-cli`),
   [RC-Astro](https://rc-astro.com) (the `rc-astro` command line; each product needs its licence).
   Their windows offer the model version among the advanced settings: the newest one your
   licence covers, or an earlier one, listed once Test in Edit › Settings › External Tools has
   asked the program. Deconvolution (BlurXTerminator) has a lunar/planetary mode for images
   without stars, which sharpens details by a PSF diameter you give; Noise Reduction
   (NoiseXTerminator) has intensity/colour and frequency separation with their own strengths.
2. Starbench looks for the program on `PATH` and where the tool's installer puts it. Otherwise set
   its path in Edit › Settings › External Tools, where Test runs the program's version option and
   shows what it reports. The environment variables `STARBENCH_GRAXPERT`, `STARBENCH_STARNET`,
   `STARBENCH_DEEPSNR`, `STARBENCH_SIRIL`, `STARBENCH_RC_ASTRO` and `STARBENCH_SKYSHOT` can also
   hold a path. Skyshot, the blind solver of Plate Solve, is no process of its own; see Plate
   Solve.
3. StarNet and DeepSNR run only after you have read and accepted their licence agreement.
   Check that the file shown belongs to your copy. In Review Agreement you can choose the
   original plain-text file even when Starbench found one. A file in a shared folder is only
   a suggestion and requires explicit selection. Starbench asks again if the terms or their
   path change, or if the program changes after you selected a file manually.
   Apply shows the agreement before the first run, as
   do Choose and Test, and Edit › Settings › External Tools shows whether and when you accepted it,
   with Review Agreement and Withdraw Acceptance. On the command line `starbench-cli tools accept
   starnet` prints the agreement and records your acceptance when you type `accept` (a script
   states it with `--i-accept-the-licence`; `--path-only` prints only where the agreement is), and
   `starbench-cli tools withdraw starnet` withdraws it. In Python, read
   `terms = starbench.external_tool_agreement("starnet")` and show `terms.text`. Only after
   the user agrees, call `starbench.accept_external_tool_licence("starnet", terms.fingerprint)`.
   To select a file, use
   `--agreement <file>` with `tools accept` or pass `agreement_file=path` to both Python calls.
   Starbench stores dated acceptances in `licence-acceptances.json` in its folder for user data,
   which the program, the command line and Python share. An assistant over the MCP server
   cannot accept for you.

## How Starbench finds a program

For each program the first of these decides:

1. A path you set: in **Edit › Settings... › External Tools**, with `--external-tool
   <tool>=<program>` on the command line, or with `starbench.set_external_tool_path` in Python.
2. The environment variable `STARBENCH_<TOOL>`, such as `STARBENCH_STARNET` or `STARBENCH_PYTHON`.
3. The program's usual names on `PATH`, then the places where its installer puts it. Setting
   `STARBENCH_EXTERNAL_TOOL_DISCOVERY=0` turns this search off.

A path that is set but is not an executable file makes the program not found; another program is
never taken instead. Finding a program does not run it.

## The External Tools tab

There is one box each for GraXpert, StarNet2, Siril, RC-Astro, DeepSNR, Skyshot and Python.

| Part | What it shows or does |
|---|---|
| Status line | **Found**, with the path, how it was found and the version once known; or **Not found** |
| Program | The path. Left empty, Starbench looks for the program |
| **Choose…** | Picks the program |
| **Test** | Runs the program's version option and shows what it reports, or why it failed |

Below the boxes, **Time limit** sets how many minutes a run of any of these programs may take, 60 at
first. 0 means **No limit**.

StarNet2 and DeepSNR also have a line on their licence agreement, **Review Agreement…** and
**Withdraw Acceptance**. Until you have accepted, the dialog of an agreement has **Choose
Agreement...**, **Accept** and **Decline**; **Accept** is on once an agreement is shown. Afterwards
it has only **Close**. Skyshot has an **Index:** field. Skyshot is the blind solver of [Plate
Solve](../procedures/plate_solve.md#blind-solving).

**OK** keeps the paths and the time limit, **Cancel** drops them. Accepting an agreement or
withdrawing it takes effect at once, whatever you press here.

## The tool panel

In the tool panel, a process of these programs that cannot run has a grey row, and its tooltip says
why. The tag **not found** means that the program is missing. **unavailable** means that it is there
but cannot run, for example because you have not accepted its licence agreement; **Apply** then
opens the dialog of the agreement.

## When a tool is missing

**Unavailable.** A bridge whose program is not found is unavailable (`Process::unavailable_reason`):
it fails before reading anything, with a message that names the tool, says that it is not part of
Starbench, where it comes from and where to set its path. The process window shows the message and
disables Apply; `starbench-cli apply` fails before reading the input; replaying a history with such
a step fails before the first step runs.

## Running a tool

Such a step runs the program on a copy of the image in a temporary folder that is removed
afterwards. Images have 1 or 3 channels; [Green Noise Removal
(Siril)](../processes/siril_green_noise_removal.md) and model 1 of [Noise Reduction
(DeepSNR)](../processes/deepsnr_noise_reduction.md) take colour images only. **Cancel** stops the
program and everything it started, and so does the time limit. The history keeps the result, so undo
and redo never run the program again.

Tools that use the graphics card (RC-Astro and GraXpert unless set to the processor, StarNet2,
DeepSNR) run one at a time: a second run waits for the first, and its image says which run it waits
for, until it starts or you cancel it. If a tool still runs out of graphics memory, the message
says so and what to try.

StarNet2, DeepSNR and the RC-Astro tools take samples from 0 to 1 only, so Starbench limits the
image to that range before they see it. Where that changed samples, the step says how many were
above 1 (with the highest), below 0 or without a value, and that what lay above 1 is lost to the
tool's result. To keep those values, scale the image down with Pixel Math before the step and back
up after it.

## Keeping the stars

A star removal can keep the stars it takes away. The row **Stars** in its window stands at
**As a layer above, screened**: one run gives the starless image as the layer and the stars as a
layer of their own directly above it, so that both together show the image as it was. It can be set
while **Result** is **Starless image** and the process acts on the pixels of one layer.

| Stars | What you get |
|---|---|
| As a layer above, added | The plain difference as a layer, which fits a linear image |
| As a layer above, screened | A layer for screen blending, which fits a stretched image |
| As a separate image, added or screened | The same two forms as a new image beside the starless one |
| Not kept | The starless image alone |

Work on the starless layer, then on the stars, and hide or fade either. To put a separate stars
image, or one from another program, back, make the starless image the active one, choose **Layer ›
New Layer from Another Image** and the stars image, and set the blend mode above the layers list to
**Add** for a linear image or **Screen** for a stretched one. The new layer starts as **Normal** and
covers the starless image until then. See [Removed part](../methods/removed-part.md).

## The licence check

**Licence acceptance** (`starbench/external_tool_licences.h`, `engine/src/external/licences.cpp`).
A tool whose description says `needs_licence_acceptance` (StarNet, DeepSNR) runs only after the
user has accepted the licence agreement of their copy (docs/licensing.md says why). The engine
uses an explicit file choice first, then a saved manual choice, then automatic discovery.
After resolving links to the program it checks the parent of its directory for
`share/licenses/<name>`, `lib/<name>` and `share/doc/<name>` in order, using the tool's registered
program name. It also recognises a product directory such as `StarNet2` containing the program
directly or in `bin`. A generic licence in a shared directory is only a suggestion. The user
must choose the original agreement explicitly before it can be accepted.
The installed file's path and the SHA-256 of its text must match the acceptance. The engine
removes a byte order mark and normalises line ends to `\n`. Manually selected agreements also
bind the program's hash. Starbench rereads the text before use and rejects missing or unreadable
agreements and files larger than 1 MiB.
Only the availability preview may reuse a program hash by path, size and modification time.
A licence decision, version probe or launch reads the program again for a manual agreement.

An acceptance is the tool, the fingerprint, the date (ISO 8601, in UTC) and the agreement's
path. A store keeps them (`LicenceAcceptanceStore`): `FileLicenceAcceptanceStore` writes a small
JSON file (`{"format":1,"acceptances":[...]}`, replaced through a temporary file, read on every
question, so that the program, `starbench-cli` and Python see each other's acceptances), and
`MemoryLicenceAcceptanceStore` keeps them for a test. The caller sets the store and the advice that
a refusal gives (`set_licence_acceptance`); there is no store until a caller sets one, and then
nothing counts as accepted and nothing can be recorded. The program, the command line and the
Python module use `default_licence_acceptance_file()`, `licence-acceptances.json` in Starbench's
folder for user data (`$XDG_DATA_HOME/Starbench/Starbench` on Linux, `~/Library/Application
Support/Starbench/Starbench` on macOS, `%APPDATA%\Starbench\Starbench` on Windows), the folder of
the imported response curves. `starbench-cli --licence-file` and
`starbench.set_licence_acceptance_file` name another file; no setting turns the check off.

`external_tool_licence` gives the state (no acceptance needed, no program, accepted, not accepted,
terms changed) with the agreement and the acceptance. `accept_external_tool_licence` takes the
agreement that was shown and refuses when the terms have changed since it was read;
`withdraw_external_tool_licence` removes the acceptance. A bridge without acceptance is unavailable
(`Process::unavailable_reason`, checked again just before the program starts), and
`probe_external_tool` does not run its version option: the message names the tool, says that it
runs only once its agreement is accepted (or that the agreement changed since the date it was
accepted) and gives the caller's advice. In the program the process window keeps Apply enabled
for such a bridge and shows a note instead; Apply, an applied icon and the External Tools tab
(Choose, Test, a path stored with OK, Review Agreement) open the licence dialog
(`app/src/licence_dialog.h`), and the MCP tool `apply_process` refuses with a message that only
the user can accept.

## Limits

**Limits.** Bridges see the image only as a whole file; they cannot act on a selection or a mask by
themselves. A tool that downloads models on its first run does so on its own when the bridge runs
it; Starbench neither downloads nor installs a tool or a model.

## See also

- [Licensing](../licensing.md#other-programs)
- [Privacy and support](../privacy.md)
