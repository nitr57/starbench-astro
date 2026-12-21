<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Bridges

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM docs/architecture.md 10959-10963 -->

Other tools (GraXpert, StarNet, DeepSNR, Siril, RC-Astro) are run as separate programs that the
user has installed. Starbench passes files to them and reads their results. It does not link to
them and does not ship them. Two tools in the registry are run by no bridge: Python, in which the user's
scripts run (Scripts below), and Skyshot, the blind solver of the plate solver (Plate solver,
Blind solving); the usual place of the latter is `~/.cargo/bin/skyshot`, where cargo puts it.

## External tools

<!-- MOVED FROM docs/architecture.md 10967-10981 -->

A bridge is a process of the process list whose work an external program does
(`engine/src/external/`). Its declaration names the tool (`ProcessDeclaration::external_tool`) and
is not repeatable (`ProcessDeclaration::repeatable` is false). The bridges:

| Process | Tool | Command line |
| --- | --- | --- |
| `graxpert_background_extraction`, `graxpert_denoising` | GraXpert | `GraXpert <in> -cli -cmd <command> -output <name> ...` |
| `starnet_star_removal` | StarNet | `starnet2 --input <in> --output <out> [--mask <stars>] ...` |
| `deepsnr_noise_reduction` | DeepSNR | `deepsnr --input <in> --output <out> --model <1\|2> --stride <n> [--linear ...]` |
| `siril_denoise`, `siril_green_noise_removal`, `siril_unclip_stars` | Siril | `siril-cli -d <folder> -s <folder>/starbench.ssf`, a script of a fixed form |
| `rc_astro_star_removal`, `rc_astro_noise_reduction`, `rc_astro_deconvolution` | RC-Astro | `rc-astro <product> <in> -o <out> --json --device <device> ...` |

Only the documented command lines of the tools are used: their published documentation and the
output of their help options. The comment at the top of each bridge's source file gives the
command line it relies on.

<!-- MOVED FROM docs/architecture.md 11065-11075 -->

**A run.** The bridge makes a new folder in the system's temporary directory (readable by the user
only, with a random name). It saves a FITS file there with 32-bit floating-point samples and
a name chosen by Starbench. It launches the tool directly with an argument vector. Standard input is
empty; standard output and standard error are read line by line. The program runs in a process group
of its own (a job object on Windows). The bridge reads the result back and checks it: the file must
exist and be an image with the width, height and channels of the input; it gets the input's header
keywords and colour profile. The result replaces the image only when it is complete, and the folder
is removed in every case, also after a failure or a cancellation. Each failure becomes an error that
names the tool and says what happened: the program not found or not executable, its exit code or the
signal that ended it, with its last lines of output or its own error message, a missing or
unreadable result, a result of the wrong size.

<!-- MOVED FROM docs/architecture.md 11090-11135 -->

**Progress, cancellation, time limit.** Progress comes from the program's output where it reports
any (the machine progress of StarNet and DeepSNR, a count of tiles done of a total; RC-Astro's
JSON events); otherwise the step has no fraction and the process window shows a busy bar.
Cancelling the step, or Ctrl-C in `starbench-cli` and Python, stops the program: its process group
gets SIGTERM, and SIGKILL after a grace time; on Windows the job is terminated. Every process the
program started in its group ends with it, and the image stays as it was. A time limit (one hour
unless set otherwise; 0 for none) stops a program that runs longer in the same way, with an error
that says so.

**One run on the graphics card at a time.** Two programs that run their models on one graphics
card share its memory, and the second one often fails for want of it. A bridge says where a run
runs its model (`Bridge::tool_device`, public as `external_tool_device` in `external_tools.h`):
the RC-Astro tools as their Device says (Automatic: the tool chooses), GraXpert with Use the GPU
where its runtime finds a graphics card, StarNet2 and DeepSNR always so (their command lines have
no choice of device), Siril on the processor. A run on any device but the processor first takes
a turn (`GraphicsTurn`, `engine/src/external/graphics_turn.h`), one small queue for the whole
program: first come, first served, whichever window, assistant, script or thread started it.
While it waits, `ExecutionContext::waiting` names the run it waits for (its process and image),
again for every new holder of the turn (runs are told apart by their place in the queue, not by
their names; the program times the wait when its work hears of a change, not when its window
does), its cancellation flag is looked at every 50 ms, and it reports progress 0 as a quiet program's
run does, so that the wait can be cancelled like the run, also by Python's Ctrl-C, which is looked
at at progress reports; a run cancelled while its turn comes does not start. After the wait the
program and the acceptance of its licence are looked at again, the program found once for both
(the program whose agreement was accepted is the one that runs), so that an acceptance withdrawn
meanwhile holds. The turn is given on when the program has ended. A run that its thread starts
while a run of that thread holds or waits for a turn (from a progress callback in Python) would
wait for itself: it fails at once with a message that says so, rather than passing the queue and
putting a second model on the card. In the program the step's text then says which run it waits
for, as the image window and the process window show it, the console has a line for it,
`list_images` names the run (`step.waiting_for`, with the seconds behind that run, in all, and the
number of runs it waited for), and the step's message says how long it waited, and behind how
many runs. Runs of other programs on the computer (another Starbench, a script in its own Python)
are not held back; no setting turns it off. A run that still fails, with words of its runtime that
say the memory ran out ("Failed to allocate memory", "out of memory", CUDA's and Vulkan's
out-of-memory codes, TensorFlow's "OOM when allocating"; an exhausted resource that is no memory,
such as a disk quota, does not count), also one that ends with exit code 0 and leaves no result,
gets a message that says so in plain words and what to try (`Bridge::graphics_memory_advice`:
close other programs that use the graphics card; the processor for RC-Astro and GraXpert, a
smaller batch for GraXpert's denoising), followed by the tool's own words.

**History.** An external program's result can differ from run to run (another version, another
model, a GPU), and it may be slow, or missing on another day. So a document's history keeps the
result of a bridge step and never computes it again: undo, redo and a jump in the history restore
the kept state exactly. A step after it is recomputed from that kept state. Bridges have no preview,
which would run the program at every change, and they cannot be adjustment layers.

## RC-Astro

<!-- MOVED FROM docs/architecture.md 10983-11002 segments 1, 2 -->

**RC-Astro.** The three bridges share the model version (`ml_version`, advanced): "Newest", the
newest version the product's licence covers, gives no `--ml-version`; an option per covered
version ("ML 4", identifier `ml_4`; a bugfix release "ML 3.1" is `ml_3_1`, the same on every
computer) gives `--ml-version <version>`. The registry learns the covered versions from the
products document of the probe (`rc-astro --json`, `mlVersions` per product, the fact
`ml_versions:<product>`). Before a probe only "Newest" is listed, and a version stored earlier is
kept and passed on for the program to judge (`unlisted_option`); after a probe a version the
licence does not cover is refused before the run, by the parameter set and by `Process::check`,
with a message that names the covered ones. The run's events do not name the version that ran,
so a step records the option it was given.
