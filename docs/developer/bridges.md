<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Bridges

A bridge is a process whose work an outside program does. For the interfaces it is a process as any
other: its declaration gives it a window, options on the command line, a Python function and a
schema. This page says how the code finds a program, runs it and takes its result back, and how to
add a bridge. How a user installs and sets up a program is on the page
[External tools](../user/external-tools.md).

Other tools (GraXpert, StarNet, DeepSNR, Siril, RC-Astro) are run as separate programs that the
user has installed. Starbench passes files to them and reads their results. It does not link to
them and does not ship them.

## Files

All paths without a folder are in `engine/src/external/`.

| File | What it holds |
|---|---|
| `bridge.h`, `bridge.cpp` | `Bridge`, the class every bridge derives from, with the whole run in `Bridge::compute` |
| `graxpert.cpp`, `starnet.cpp`, `deepsnr.cpp`, `siril.cpp`, `rc_astro.cpp` | the bridges: declaration, arguments, reading of the output |
| `exchange.h`, `exchange.cpp` | the temporary folder, the input written, the result read back |
| `subprocess.h`, `subprocess.cpp`, `subprocess_posix.cpp`, `subprocess_windows.cpp` | `run_subprocess` |
| `graphics_turn.h`, `graphics_turn.cpp` | `GraphicsTurn`, the queue of the runs on the graphics card |
| `tool_registry.h`, `tool_registry.cpp` | the list of tools, finding a program, the version probe |
| `licences.cpp`, `sha256.cpp` | the store of accepted agreements |
| `json.h`, `json.cpp` | a reader for the JSON that programs print |
| `skyshot.cpp` | no bridge: the blind solver of [Plate Solve](../procedures/plate_solve.md), over the same layers |

The public headers are `engine/include/starbench/external_tools.h` and
`engine/include/starbench/external_tool_licences.h`.

## The bridges

The declaration of a bridge names its tool in `ProcessDeclaration::external_tool`, and the
constructor of `Bridge` makes it not repeatable.

| Process | Tool | Command line |
|---|---|---|
| [`graxpert_background_extraction`](../processes/graxpert_background_extraction.md) | `graxpert` | `<in> -cli -cmd background-extraction -output <folder>/result -correction … -smoothing … -gpu …` |
| [`graxpert_denoising`](../processes/graxpert_denoising.md) | `graxpert` | `<in> -cli -cmd denoising -output <folder>/result -strength … -batch_size … -gpu …` |
| [`starnet_star_removal`](../processes/starnet_star_removal.md) | `starnet` | `--input <in> --output <out> --stride … --machine-progress`, with `--mask` or `--unscreen` for the stars, `--upsample`, `--linear` |
| [`deepsnr_noise_reduction`](../processes/deepsnr_noise_reduction.md) | `deepsnr` | `--input <in> --output <out> --model … --stride … --quiet --machine-progress`, with `--linear`, `--shadows-clipping` and `--target-background` |
| [`siril_denoise`](../processes/siril_denoise.md), [`siril_green_noise_removal`](../processes/siril_green_noise_removal.md), [`siril_unclip_stars`](../processes/siril_unclip_stars.md) | `siril` | `-d <folder> -s <folder>/starbench.ssf` |
| [`rc_astro_star_removal`](../processes/rc_astro_star_removal.md) | `rc_astro` | `sxt <in> -o <out> --json --device … --ml-version …`, where the option for the newest version gives `--ml-version 0` (`RcAstroBridge::prepare`) |
| [`rc_astro_noise_reduction`](../processes/rc_astro_noise_reduction.md) | `rc_astro` | `nxt <in> -o <out> --json --device …`, with the strengths of the chosen combination of separations only |
| [`rc_astro_deconvolution`](../processes/rc_astro_deconvolution.md) | `rc_astro` | `bxt <in> -o <out> --json --device …` |

Only the documented command lines of the tools are used: their published documentation and the
output of their help options. The comment at the top of each bridge's source file gives the
command line it relies on.

The script of the `siril` bridges is written into the folder of the run from a fixed form. Only
numbers and switches of the parameters go into it, no text of the user.

`rc_astro_star_removal` asks the program for its parameter document before the run when the stars are
wanted or the caller takes messages. The document says whether the flag for the stars is
`--difference` or `--stars`. The message of the step gives the version requested, with the one the
document names. If an event names a version during the run, the message names that one instead.

### The model versions of `rc_astro`

**RC-Astro.** The three bridges share the model version (`ml_version`, advanced): "Newest", the
newest version the product's licence covers, gives no `--ml-version` (`rc_astro_star_removal` gives
`--ml-version 0`); an option per covered version ("ML 4", identifier `ml_4`; a bugfix release "ML
3.1" is `ml_3_1`, the same on every computer) gives `--ml-version <version>`. The registry learns
the covered versions from the products document of the probe (`rc-astro --json`, `mlVersions` per
product, the fact `ml_versions:<product>`). Before a probe only "Newest" is listed, and a version
stored earlier is kept and passed on for the program to judge (`unlisted_option`); after a probe a
version the licence does not cover is refused before the run, by the parameter set and by
`Process::check`, with a message that names the covered ones.

## Finding a program

`external_tool_status` finds the program of a tool. The first of these decides:

1. The path set with `set_external_tool_path`: from the settings of the program, from
   `--external-tool <tool>=<program>`, or from Python.
2. The environment variable of the tool: `STARBENCH_GRAXPERT`, `STARBENCH_STARNET`,
   `STARBENCH_DEEPSNR`, `STARBENCH_SIRIL`, `STARBENCH_RC_ASTRO`, `STARBENCH_SKYSHOT`,
   `STARBENCH_PYTHON`.
3. The names of the program in the folders of `PATH`.
4. The usual places of the program on this system.

A path that is set, by the first or the second way, but is no executable file makes the tool not
found, with a reason. No other program is taken in its place. Steps 3 and 4 are left out after
`set_external_tool_discovery(false)` and with `STARBENCH_EXTERNAL_TOOL_DISCOVERY=0`.

**Unavailable.** A bridge whose program is not found is unavailable (`Process::unavailable_reason`):
it fails before reading anything, with a message that names the tool, says that it is not part of
Starbench, where it comes from and where to set its path. The process window shows the message and
disables Apply; `starbench-cli apply` fails before reading the input; replaying a history with such
a step fails before the first step runs.

Finding a program does not run it. `probe_external_tool` runs it with its version option, for at most
two minutes, and keeps what it learnt while the path, the size and the time of change of the program
stay the same. A bridge reads such a fact with `probed_fact`.

The registry has two tools that no bridge runs: `python`, which runs the scripts of the user, see
[Script host](script-host.md), and `skyshot`.

## A run

`Process::apply` first asks `check_available`: the program must be found, and the agreement must be
accepted where the tool needs that. It then asks `check_size`: 1 or 3 channels, and what the bridge
adds, such as the least size for `starnet_star_removal` and `deepsnr_noise_reduction`.
`Bridge::compute` is final and does the rest:

1. Find the program and check the agreement again.
2. For a run on the graphics card, wait for the turn, see
   [One run on the graphics card at a time](#one-run-on-the-graphics-card-at-a-time).
3. Make an `ExchangeFolder`, a new folder `starbench-<tool>-…` with a random ending in the system's
   temporary directory.
4. Write the input as `input.fits` with `write_exchange_input`: 32-bit floating-point samples.
5. Let the bridge fill a `ToolRun` in `Bridge::prepare`: the arguments, and text files to write into
   the folder. `Bridge::configure_request` can still change the request for the program at hand.
6. Run the program with `run_subprocess`, in that folder as its working directory unless the
   `ToolRun` names another. Each line of its output goes to `Bridge::read_line`, which puts
   progress, an error, files written and messages into a `ToolRunState`.
7. Read the result with `read_exchange_result`. It must exist, be readable and have the width, the
   height and the channels of the input. Its samples stay as the program wrote them, also values
   outside 0 to 1 and samples without a value; `report_lost_values` says how many have no finite
   value where the image had one. It gets the header keywords and the
   colour profile of the input.

The input image is never changed, and the result replaces it only when it is complete. The destructor
of `ExchangeFolder` removes the folder with everything in it, also after a failure or a cancellation.
A file that a program still holds open can stay behind.

### Samples outside 0 to 1

The bridges of `starnet`, `deepsnr` and `rc_astro` set `ExchangeInput::limit_to_unit_range`. In the
copy they write, samples above 1 become 1, samples below 0 become 0, infinite samples become 1 or 0
by their sign, and samples without a value become 0. The same pass counts them, with the highest and
the lowest finite sample (`SampleRangeCount`). When the run has given its result, the bridge reports
the counts as findings (`SampleRangeFindings`, kind `limited`) and as a caution; a run that limited
nothing reports nothing. The process window words the findings itself
(`ProcessWindow::sample_range_message`), the command line prints the caution, Python gives it as a
`UserWarning`, and the answer of the MCP server holds the counts in `sample_range`. The bridges of
`graxpert` and `siril` write every sample as it is.

### The subprocess

`run_subprocess` starts the program from its absolute path with a list of arguments, without a shell.
Standard input is empty. Standard output and standard error are read line by line on the calling
thread; a carriage return ends a line too. A line longer than 4096 bytes is split, and only the last
64 KiB of each stream are kept.

The program runs in a process group of its own, on Windows in a job object. A cancellation or the time
limit ends the group: with SIGTERM, and with SIGKILL after 2 seconds; on Windows the job is terminated
at once. What the program left running in the group when it ended is ended too. On Linux and macOS a
process that leaves the group is not reached.

The time limit is `external_time_limit`, one hour unless `set_external_time_limit` sets another; 0
is none. The window reports the progress the program prints; until there is one, its bar has no
fraction. While the program is quiet, the bridge repeats the last progress about every 100 ms, so
that a caller which looks for a cancellation there, as Python does for Ctrl-C, gets to look.

### Errors

Each failure becomes a `ProcessError` that names the tool and says what happened. When a program
ended with an error, the message has, in this order:

- a sentence for a known exit code, from `Bridge::exit_code_message`;
- the error the program reported in the form its bridge reads (`ToolRunState::error`), otherwise the
  last lines it printed (`last_messages`: at most three lines and 600 bytes, of standard error if it
  has any);
- what the user can try, from `Bridge::failure_advice`.

A program that prints an error but ends with exit code 0 is caught by the missing result, or by
`Bridge::failure_in_output` in a bridge that overrides it; none does so now. `says_out_of_memory`
looks for a fixed list of phrases in the output of a run on the graphics card, also when the exit
code is 0 and there is no result. Such an error says that the memory ran out and adds
`Bridge::graphics_memory_advice`: to close other programs that use the graphics card, and what the
parameters of the bridge offer.

## One run on the graphics card at a time

Two programs that run their models on one graphics card share its memory, and the second one can fail
for want of it. So a run whose `Bridge::tool_device` is not the processor takes a `GraphicsTurn` first:

| Tool | `tool_device` |
|---|---|
| `starnet`, `deepsnr` | the tool chooses |
| `graxpert` | the tool chooses with `use_gpu`, else the processor |
| `rc_astro` | as the parameter `tool_device` says |
| `siril` | the processor |

There is one queue for the whole program, first come, first served, whichever window, assistant or
thread started a run. While a run waits, `ExecutionContext::waiting` tells the caller which run it
waits for, again for each run that takes the turn. The wait looks for a cancellation every 50 ms and
reports progress 0. A run that is cancelled just as its turn comes does not start.

After the wait the program and the acceptance of its licence are looked at again, the program found
once for both (the program whose agreement was accepted is the one that runs), so that an acceptance
withdrawn meanwhile holds. The turn is given on when the program has ended.

A run that its thread starts while a run of the same thread holds or waits for the turn, from a
progress callback in Python for example, would wait for itself. It fails at once with a message that
says so.

Runs of other programs on the computer are not held back, nor are those of another process of
Starbench or of a script in its own Python. No setting turns the queue off.

## Accepted agreements

A tool with `needs_licence_acceptance` in its `ExternalToolDescription` runs only when
`external_tool_licence` gives the state `accepted`. What that means for the user is on the page
[External tools](../user/external-tools.md#the-licence-check). In the code:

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

- `external_tool_agreement` finds the text and computes its fingerprint. An acceptance counts for one
  fingerprint and one path of the file. When either differs, the state is `terms_changed`.
- `Bridge::compute` asks with `LicenceCheck::verify`, which hashes the program anew where the
  fingerprint holds the program. `check_available`, which a window asks often, uses
  `LicenceCheck::preview` and may use a hash kept from before.

The dialog is `app/src/licence_dialog.cpp`. The MCP server refuses a call while `licence_pending` is
true.

## In the interfaces

- **History.** A bridge is not repeatable, since another version, another model or a graphics card
  can give another result. So the document keeps the result of a bridge step and never computes it
  again: undo, redo and a jump restore the kept state. A step after it is computed again from
  that kept state. A bridge cannot be an adjustment layer, and
  the process window offers no preview for it.
- **Settings.** `app/src/external_tool_settings.cpp` stores the paths and hands them to the engine;
  `app/src/external_tools_panel.cpp` is the page of the settings.
- **Waiting.** `app/src/image_session.cpp` words the wait for the graphics card for the windows and
  for the MCP server. The message of the step says how long it waited, and behind how many runs if there
  was more than one.
- **Command line and Python.** `--external-tool`, `--external-time-limit` and `--licence-file` belong
  to the bridges; `starbench-cli tools` lists and probes the tools. The binding is
  `python/src/external.cpp`.

## How to add a bridge

1. For a new tool, add an entry to `make_definitions` in `tool_registry.cpp`: identifier, name,
   environment variable, names and usual places of the program, the arguments that give its version,
   and a function that reads them.
2. Write a class derived from `Bridge`. The identifier of the process begins with the identifier of
   the tool. Implement `prepare` and `result_file`; add `read_line` for progress and errors,
   `check_size`, `tool_device`, `input_form` and `failure_advice` as the program needs them. Write
   numbers with `argument_text` and paths with `path_argument`. Say in the comment at the top of the
   file on which command line the bridge relies.
3. Add the factory to the list in `engine/src/processes/registry.cpp` and the file to
   `engine/CMakeLists.txt`.
4. Teach `tests/fake_external_tool.cpp` the command line, and test it in
   `tests/external_bridge_test.cpp`, which also holds the list of all bridges and the list of tools.
5. Write the page from the [template](templates/bridge.md), and do what
   [Process declarations](process-declarations.md#adding-a-process) asks of every process: a symbol,
   the texts for the translators, the decision for each parameter.

The page on licences is [Licensing](../licensing.md).

## Tests

No test finds an installed program by itself: a listener in `tests/external_test_support.cpp` turns
the search off for every run and keeps the agreements in memory.

The tests run `tests/fake_external_tool.cpp` in place of the programs. It tells from the form of its
arguments which tool it plays, writes 0.5 times the input plus 0.25 as the result and 0.5 times the
input as the stars, and misbehaves as the variable `STARBENCH_FAKE_TOOL` asks: a delay, an exit code,
a crash, a result of the wrong size, no result, a child that goes on, an error for want of memory. A
test points a tool at it with the class `FakeTool`.

| File | What it covers |
|---|---|
| `tests/external_bridge_test.cpp` | the declarations, finding and probing, the arguments of each bridge, errors, cancellation, the queue, history and layers |
| `tests/external_licence_test.cpp` | the agreements and their store |
| `tests/external_subprocess_test.cpp` | `run_subprocess`: arguments, output, time limit, cancellation, what is left running |
| `app/tests/external_tools_test.cpp`, `app/tests/licence_test.cpp` | the settings, the windows and the dialog |
| `python/tests/test_external.py` | the binding |

One test case of `tests/external_bridge_test.cpp` can run the installed programs of `graxpert`, `siril`
and `rc_astro`: those that `STARBENCH_REAL_TOOL_TESTS` names. Without the variable it is skipped.

Code: `engine/src/external/bridge.cpp` (`Bridge::compute`), `engine/src/external/exchange.cpp`
(`write_exchange_input`, `read_exchange_result`), `engine/src/external/subprocess_posix.cpp`
(`run_subprocess`),
`engine/src/external/graphics_turn.cpp` (`GraphicsTurn`), `engine/src/external/tool_registry.cpp`
(`make_definitions`, `find_program`), `engine/src/external/licences.cpp` (`external_tool_licence`).
