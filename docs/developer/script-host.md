<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Script host

A script of the user is one Python file that declares a process. Starbench reads the declaration
without running the file, makes a `Process` of it, and runs the script in a separate Python process
when the user applies it. How to write a script, and when one may run, is on the page
[Your own processes as Python scripts](../scripts.md).

## Files

| File | What it holds |
|---|---|
| `engine/include/starbench/scripts.h` | the public functions: reading a block, loading a folder, the allowances, the samples |
| `engine/src/scripts/script_header.cpp` | `read_script_header`: the block of PEP 723 into a `ProcessDeclaration` |
| `engine/src/scripts/toml_subset.cpp` | the reader of the part of TOML that a block uses |
| `engine/src/scripts/script_library.cpp` | `load_scripts`, `script_processes`, the file of allowances |
| `engine/src/scripts/script_modules.cpp` | `find_script_modules`: the modules of the folder that a script imports |
| `engine/src/scripts/script_process.cpp` | `ScriptProcess`: the run |
| `engine/src/scripts/npy.cpp` | `write_npy`, `read_npy` |
| `engine/src/scripts/sample_scripts.cpp` | the sample scripts and `add_sample_scripts` |
| `engine/src/scripts/script_runner.py` | the runner, which loads and calls the script in Python |
| `engine/src/scripts/sirilpy_stand_in.py` | the module a script gets that imports `sirilpy` |
| `app/src/script_processes.cpp` | `ScriptLibrary`: the folder in the program, the menu, the dialog |

The two Python files and the samples of `scripts/samples/` are embedded in the engine as text by
`starbench_embed_kernels` in `engine/CMakeLists.txt`.

## From a file to a process

`load_scripts` reads the files of a folder that end in `.py`, in the order of their names. Files in
folders below it, files whose name begins with a dot, and files larger than 1 MiB give no process.
For each other file:

1. `script_identifier` makes the identifier: `script_` and the file name in snake_case.
2. `read_script_header` finds the block, reads it with `parse_toml` and fills the declaration from the
   table `[tool.starbench]`. It refuses a key it does not know, a value outside its range, and an `api`
   above `script_interface_version`. A problem becomes a `ScriptError` with the file and the line.
3. `make_script_process` makes the process.

Before that, `find_script_modules` reads the import statements of the text and collects the modules of
the folder that it imports, and those that these import (`ScriptSource::modules`). `ScriptSource::sha256`
is the SHA-256 of the text; of a script with modules, that of a list with the SHA-256 of the text and
the name and SHA-256 of each module. An allowance holds for this value.

A file with a problem, or whose identifier is taken, is listed in `ScriptFolderScan` with the reason
and declares no process. A file keeps its process if neither it nor a module it imports has changed.
Processes of earlier loads are never destroyed, so a window or a step that refers to one stays valid
and runs the text it was made with.

`find_process` asks `find_script_process` for an identifier that no process of Starbench has. If no
folder was loaded, the first identifier that begins with `script_` loads `default_script_folder`, the
folder `scripts` in the user's data folder of Starbench. This is how the command line and Python find a
script. `all_processes` does not hold the scripts; `script_processes` gives them.

The declaration is the same struct as for any process (see
[Process declarations](process-declarations.md)), with these fields set for every script:

| Field | Value |
|---|---|
| `script` | the path of the file |
| `repeatable` | false: the document keeps the result of a step and does not run the script again |
| `keeps_size` | true |
| `reduced_preview` | `full`: a preview runs on the whole image |

## A run

- **Run.** The process writes the image as a `.npy` file (float32, channels × height × width),
  the parameters and header keywords as JSON, the approved text of the script and a runner of its
  own (`script_runner.py`, embedded in the engine) into an exchange folder, and runs the runner
  in the user's Python (the external tool `python`, found and set like the other external tools)
  through the layer of the bridges: no shell, cancellation ends the process group, the time
  limit of external tools applies. The runner calls `process(image, parameters, context)` and
  saves the result; it reports progress, messages, a missing package and errors as lines on its
  standard output.
  Starbench installs nothing and reaches no network for a script; a missing
  package is named with the command that installs it.

`ScriptProcess::compute` starts Python with `-u -B`, the runner and the folder, in the folder as the
working directory. The files of the folder:

| File | Content |
|---|---|
| `input.npy` | the samples |
| `request.json` | the kind of the script, its file name and folder, the names and files of its modules, the parameters, the same parameters as arguments of a command line for a script that uses `sirilpy`, the keywords |
| `script.py` | the text of the script |
| `module_<n>.txt` | the text of a module |
| `starbench_runner.py` | the runner |
| `sirilpy/__init__.py` | the stand-in, only for a script that imports `sirilpy` |
| `output.npy` | the result, written by the runner |

The runner talks to Starbench in lines on standard output that begin with `starbench:`. Any other line
is something the script printed and becomes a message. Standard error is not followed while the script
runs, since a progress bar there makes a line each time it is drawn. After a run that succeeds, its last
lines (at most 20, without empty ones) become one message, marked as error output; after a run that
fails without a message of the runner, `last_messages` puts them in the error.

| Line | Meaning |
|---|---|
| `starbench:progress <fraction>` | the share done; only a larger one than before counts |
| `starbench:message <text>` | a message |
| `starbench:missing <package>` | a package that could not be imported |
| `starbench:error <text>` | why the run failed, with the line of the script where it is known |

`read_npy` accepts little-endian 32-bit floating-point samples with the shape of the input, or
(height, width) for an image of one channel. The result gets the metadata of the input. The runner has
converted the array before: it accepts any real numbers of the right shape. In every other case, and
after a cancellation, the image stays as it was, and `ExchangeFolder` removes the folder.

The run uses the same layers as a bridge (see [Bridges](bridges.md#the-subprocess)) but is no
`Bridge`: it takes no turn on the graphics card.

The script folder is not on the module path. The class `ScriptFolder` of the runner stands first in
`sys.meta_path`. It lets Python look for a module first, then in the script folder. A file of that
folder runs only if it is one of the modules of the request, and then from the text of the exchange
folder (`ShownModule`), not from the file or its `__pycache__`; `__file__` names the file, so a
module finds data beside it. Any other file of the folder ends in an `ImportError` with a plain
message, which the console shows even if the script catches the error. An audit hook refuses the
same for a Python text that is run by its path, also for a module that was shown, since the file can
have changed. A process that `multiprocessing` starts for the script reads the runner again and gets
the same checks. So that no file of the folder runs before the guard stands,
`ScriptProcess::compute` takes the script folder and the folders in it out of `PYTHONPATH`, and the
runner sets `PYTHONSAFEPATH`: a Python that the script starts does not look for modules in the
current folder, nor beside the program it runs. A process of `multiprocessing` gets the module path
of the script; `order_paths_of_children` puts the script folder last on it, behind the modules of
Python that the process loads before it reads the runner, and has a fork server read the runner before
the modules the script names for it (`set_forkserver_preload`). Python before 3.11 does not know
`PYTHONSAFEPATH`; there a script that changes into its folder and then uses `multiprocessing` can run a
file of the folder that was not shown. So can, with any Python, a script that puts its folder into
`PYTHONPATH` or hands it to `site.addsitedir`. The hook and the finder guard against a file the user has not
seen; they do not confine the script, which runs with the user's rights.

`ScriptProcess::check_available` refuses to run without a Python and while `script_approved` is false
for the file, its text and its modules; `compute` asks again. In the program,
`ask_for_script_approval` shows the dialog before the process window or a process icon applies a script.

## Scripts that import `sirilpy`

`imports_sirilpy` looks for a line that begins with `import sirilpy` or `from sirilpy`. Such a script
has the kind `ScriptKind::siril`. Without a block it is declared with its file name as the label and no
parameters.

- **Siril's Python module.** A file that imports `sirilpy` needs no block: it runs with a stand-in
  of that module (`sirilpy_stand_in.py`, written beside the script), which follows the published
  interface of sirilpy 1.1. It serves the image's pixels (float32, top row first), its header and
  keywords, statistics, progress and log messages, and takes the pixels the script sets.

Most other calls are refused by their name: commands through `cmd`, except `requires`, which
compares versions, with `CommandError`, other methods with `SirilError`. Message boxes become
messages. `image_lock` and `undo_save_state` do nothing. For a command that a process of Starbench
does as well, the message names the process (`_EQUIVALENTS` in `sirilpy_stand_in.py`); a process
that is renamed must be renamed there too. The runner executes such a script as a main program, and
the result is what it passed to `set_image_pixeldata`. That function takes float32 and uint16 only,
and divides uint16 by 65535.

`ensure_installed` installs nothing; a missing package is named when the script imports it. Siril's
script files (`.ssf`) and a translation of its commands are not offered; such scripts run in real
Siril, through the Siril bridge for the processes it serves.

## In the program

`ScriptLibrary` loads the folder at the start and again after a file in it changed. It watches the
folder, its files and the modules of the scripts with a `QFileSystemWatcher` and waits a moment after a
change, so that several changes give one load. A problem is written to the console once, not at every
load. The processes stand in the group "Scripts" of the tool panel (`app/src/process_catalogue.cpp`).

## How to extend it

- **A key of the block.** Read it in `read_script_header` or `read_parameter`, add it to the list of
  known keys there, and describe it on the page [Your own processes as Python scripts](../scripts.md).
  Raise `script_interface_version` when a script that uses the key cannot work without it.
- **A sample.** Put the file into `scripts/samples/`, name it in `engine/CMakeLists.txt` and in the list
  in `engine/src/scripts/sample_scripts.cpp`.
- **A line of the runner.** Add it to `script_runner.py` and to the reader of lines in
  `ScriptProcess::compute`. The stand-in writes the same lines.

## Tests

`tests/script_test.cpp` covers the reader of TOML, the block and its errors, the exchange of samples,
a run, its errors and its cancellation, the stand-in, the folder and the samples. The cases that run a
script need the Python of the build with the Python interface (`STARBENCH_WITH_PYTHON`), which must
have numpy. `app/tests/script_processes_test.cpp` covers the tool panel, the dialog and the menu.

Code: `engine/src/scripts/script_process.cpp` (`ScriptProcess::compute`),
`engine/src/scripts/script_library.cpp` (`load_scripts`, `find_script_process`),
`engine/src/scripts/script_modules.cpp` (`find_script_modules`),
`engine/src/scripts/script_header.cpp` (`read_script_header`, `imports_sirilpy`),
`engine/src/scripts/npy.cpp` (`write_npy`, `read_npy`), `app/src/script_processes.cpp`
(`ScriptLibrary`, `ask_for_script_approval`).
