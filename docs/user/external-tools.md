<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# External tools

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM docs/architecture.md 11004-11063 -->

**Finding a tool** (`starbench/external_tools.h`). For each tool the first of these decides: the
path set in the program's settings (Edit › Settings › External Tools), with `--external-tool
<tool>=<program>` on the command line or `starbench.set_external_tool_path` in Python; the
environment variable `STARBENCH_<TOOL>` (`STARBENCH_GRAXPERT`, `STARBENCH_STARNET`,
`STARBENCH_DEEPSNR`, `STARBENCH_SIRIL`, `STARBENCH_RC_ASTRO`, `STARBENCH_SKYSHOT`,
`STARBENCH_PYTHON`); the program's usual names on `PATH`;
the places where the tool's installer puts it. A path that is set but is not an executable file
makes the tool not found; another program is never taken instead. Finding a program does not run
it. Its version is learnt by running its version option on request (the Test button,
`starbench-cli tools`, `starbench.probe_external_tool`). `STARBENCH_EXTERNAL_TOOL_DISCOVERY=0`
turns off the search on `PATH` and in the usual places; the tests use it, so that they never find a
real tool by themselves.

**Unavailable.** A bridge whose program is not found is unavailable (`Process::unavailable_reason`):
it fails before reading anything, with a message that names the tool, says that it is not part of
Starbench, where it comes from and where to set its path. The process window shows the message and
disables Apply; `starbench-cli apply` fails before reading the input; replaying a history with such
a step fails before the first step runs.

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

<!-- MOVED FROM docs/architecture.md 11189-11191 -->

**Limits.** Bridges see the image only as a whole file; they cannot act on a selection or a mask by
themselves. A tool that downloads models on its first run does so on its own when the bridge runs
it; Starbench neither downloads nor installs a tool or a model.

## Installing a tool

<!-- MOVED FROM README.md 1174-1214 -->

Some processes run a program of another author: GraXpert (background extraction, denoising),
StarNet (star removal), DeepSNR (noise reduction), Siril (denoising, green noise removal, unclipping
stars) and the command line of the RC-Astro tools (star removal, noise reduction, deconvolution).
They are listed under "External Tools" in the tool panel. These programs are not part of Starbench,
and Starbench never downloads or installs them or their models:

1. Install the tool from its authors: [GraXpert](https://graxpert.com) (it downloads its AI models
   itself the first time it needs them), [StarNet](https://starnetastro.com/cli-tools/starnet/)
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

## Running a tool

<!-- MOVED FROM README.md 1221-1231 -->

Such a step runs the program on a copy of the image in a temporary folder that is removed
afterwards. Cancel stops the program and everything it started, and so does the time limit (one
hour unless set otherwise in the same tab). The history keeps the result, so undo and redo never run
the program again. Tools that use the graphics card (RC-Astro and GraXpert unless set to the
processor, StarNet, DeepSNR) run one at a time: a second run waits for the first, and its image
says which run it waits for, until it starts or you cancel it. If a tool still runs out of
graphics memory, the message says so and what to try. StarNet, DeepSNR and the RC-Astro tools take
samples from 0 to 1 only, so Starbench limits the image to that range before they see it; where
that changed samples, the step says how many were above 1 (with the highest), below 0 or without a
value, that what lay above 1 is lost to the tool's result, and how to keep those values: scale the
image down with Pixel Math before the step and back up after it.

## Keeping the stars

<!-- MOVED FROM README.md 1233-1243 -->

A star removal keeps the stars it takes away: Stars in its window stands at "As a layer above,
screened", and one run gives the starless image as the layer and the stars as a layer of their own
directly above it, so that both together show the image as it was; "added" keeps them as the
plain difference instead, which fits a linear image, and "Not kept" keeps the starless image
alone. Work on the starless layer, then on the stars, and hide or
fade either. Choose "As a separate image" instead and the stars open as a new image beside the
starless one, in the same two forms, for work that needs them apart. To put such a stars image
back, or one from another program, make the starless image the active one, choose Layer › New
Layer from Another Image › *the stars image*, and set Blend below the layers list to Add for a
linear image or Screen for a stretched one: the new layer starts as Normal and covers the
starless image until then.
