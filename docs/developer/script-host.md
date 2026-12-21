<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Script host

This page holds text moved from the former documentation and is not rewritten yet.

## Scripts

<!-- MOVED FROM docs/architecture.md 11195-11213 -->

A script of the user is a process of the program (`engine/include/starbench/scripts.h`,
`engine/src/scripts`, `app/src/script_processes.h`); how to write one is in
[scripts.md](../scripts.md).

- **Declaration.** A script is one Python file in the script folder (`scripts` in the user's data
  folder of Starbench). Its inline metadata block of PEP 723 holds a table `[tool.starbench]` that
  declares the label, summary and parameters as a process of Starbench declares them. Starbench
  reads the block with a small TOML reader of its own, without running the script; a mistake is
  reported with its file and line, in the log and in the menu Scripts. The process's
  identifier is `script_` and the file name in snake_case.
- **Run.** The process writes the image as a `.npy` file (float32, channels × height × width),
  the parameters and header keywords as JSON, the approved text of the script and a runner of its
  own (`script_runner.py`, embedded in the engine) into an exchange folder, and runs the runner
  in the user's Python (the external tool `python`, found and set like the other external tools)
  through the layer of the bridges: no shell, cancellation ends the process group, the time
  limit of external tools applies. The runner calls `process(image, parameters, context)` and
  saves the result; it reports progress, messages, a missing package and errors as lines on its
  standard output. Starbench installs nothing and reaches no network for a script; a missing
  package is named with the command that installs it.

<!-- MOVED FROM docs/architecture.md 11228-11237 -->

- **Siril's Python module.** A file that imports `sirilpy` needs no block: it runs with a stand-in
  of that module (`sirilpy_stand_in.py`, written beside the script), which follows the published
  interface of sirilpy 1.1. It serves the image's pixels (float32, top row first), its header and
  keywords, statistics, progress and log messages, and takes the pixels the script sets. Every
  other call is refused by its name: Siril's commands through `cmd` with `CommandError`, naming a
  process of Starbench that does what the command does where there is one, other methods with
  `SirilError`. `ensure_installed` installs nothing; a missing package is named when the script
  imports it. Siril's script files (`.ssf`) and a
  translation of its commands are not offered; such scripts run in real Siril, through the Siril
  bridge for the processes it serves.
