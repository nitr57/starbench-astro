<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Your own processes as Python scripts

A Python script in your script folder becomes a process of Starbench: it is listed in the tool
panel under **Scripts** and in the menu **Scripts**, opens a process window made from what it
declares, shows its progress, can be cancelled and previewed, and its result is one step of the
history that you can undo. The step names the script and its version. In an image with several
pixel layers its window can act on all layers, as any process window can: the script then runs
once per pixel layer, each run a start of Python of its own, the step keeps each layer's result,
and a layer the script fails on leaves the whole image as it was.

## What you need

- Python 3 with numpy, and the packages your script imports. Starbench installs nothing: it uses
  the Python on your PATH (`python3`, or `python` on Windows), or the one you choose in
  **Edit › Settings › External Tools** (also `--external-tool python=<program>` on the command
  line, or the environment variable `STARBENCH_PYTHON`). If a package is missing, the process says
  which one and the command that installs it.
- The script folder: **Scripts › Open Script Folder** creates it and shows it in the
  File Browser, where a script opens its process. It is
  `scripts` in Starbench's data folder: `~/.local/share/Starbench/Starbench/scripts` on Linux,
  `~/Library/Application Support/Starbench/Starbench/scripts` on macOS,
  `%APPDATA%\Starbench\Starbench\scripts` on Windows.
- **Scripts › Add Sample Scripts** copies the sample scripts that come with Starbench into the
  script folder and shows it. A file of the same name that is there already is left as it is.
  A sample is a script like any other: it runs only after you have allowed it (see Trust).

## What a script folder holds

Starbench reads the files that end in `.py` directly in the script folder; files whose name begins
with a dot and files larger than 1 MiB declare no process. A script's process has the identifier
`script_` followed by the file name without its extension, in lower case, with every run of other
characters than the letters a to z and digits made one underscore, and none at the start or the end:
`Local-Contrast.py` gives `script_local_contrast`. Two files that would get the same identifier
cannot both declare a process. The menu **Scripts** lists the processes, and below them the files
that declare none, with the reason. It also has **Open Script Folder**, **Add Sample Scripts** and
**Reload Scripts**.

## A script

A complete example is [scripts/local_contrast.py](scripts/local_contrast.py). A script has two
parts:

1. A block at the top, in comment lines from `# /// script` to `# ///` (the inline script
   metadata of Python's packaging, PEP 723). Its table `[tool.starbench]` declares the process.
   Starbench reads it without running the script.
2. A function `process(image, parameters, context)`:
   - `image` is a numpy array of float32 with the shape (channels, height, width), the pixels of
     the layer the process acts on, in the range of the image (usually 0 to 1).
   - `parameters` is a dict from the identifiers of the parameters to their values.
   - `context.progress(fraction)` reports progress from 0 to 1, `context.message(text)` writes a
     line in the console, and `context.keywords` is a dict of the header keywords, name to value.
     What the script prints on its standard output appears in the console too. Of its standard
     error, where Python's warnings go, the last lines (at most 20) appear as one message after a
     run that succeeds.
   - It returns an array of the same shape (an image of one channel may also come back as
     (height, width)).

The keys of `[tool.starbench]`:

| Key | Meaning |
|---|---|
| `api` | Required: `1`, the version of this interface. |
| `label` | Required: the name in the lists and the window. |
| `summary` | Required: one sentence, shown as the tooltip. |
| `description` | Optional: a longer explanation. |
| `keeps_linearity` | `true` if a linear image stays linear (default `false`). |
| `pointwise` | `true` if each pixel of the result depends only on the same pixel of the input (all its channels) and the parameters, not on other pixels, the image's size, statistics or header (default `false`). The preview of a script runs on the whole image either way. |

Each parameter is a table `[[tool.starbench.parameters]]` with `identifier` (snake_case),
`label`, `kind`, and optionally `help`, `default`, `advanced` and `group`. The kinds:

| `kind` | More keys |
|---|---|
| `"real"` | `minimum`, `maximum` (required), `step`, `decimals`, `unit`, `scale` (`"linear"` or `"logarithmic"`) |
| `"integer"` | `minimum`, `maximum` (required), `step`, `unit`, `scale` |
| `"boolean"` | |
| `"choice"` | the options as tables `[[tool.starbench.parameters.options]]` with `identifier`, `label` and `help` |
| `"text"` | `maximum_length` |

A `"real"` or `"integer"` without a `default` starts at its minimum, a `"boolean"` at `false`, a
`"choice"` at its first option and a `"text"` empty. Without a `step`, an integer steps by 1 and a
real by about a hundredth of its range, rounded down to a power of ten; a logarithmic scale needs
a minimum above 0. A `"text"` takes at most 1000 bytes unless `maximum_length` says otherwise (1
to 100000). The parameters of a `group` follow each other and are all `advanced` or none. A key
that is not listed for its table is refused, as is a default outside its range and an `api` newer
than the one this Starbench offers. The list `dependencies` of the block, outside
`[tool.starbench]`, is shown when a package is missing; Starbench installs none of them.

A mistake in the block is reported with the file and the line, in the console and in
the menu **Scripts**. Starbench reads the folder again when a file in it changes.

Labels, summaries and help texts are shown as the block writes them, in every language of the
program: the block has no translated texts.

## Running a script

In the program a script's process is applied from its window like any process. The command line
and Python run it by its identifier once you have allowed it in the program:

```bash
starbench-cli describe script_local_contrast
starbench-cli apply script_local_contrast input.xisf output.xisf --radius 12
```

```python
import starbench

image = starbench.load_image("input.xisf")
starbench.apply(image, "script_local_contrast", radius=12.0)
```

`starbench-cli processes` and `starbench.processes()` list Starbench's own processes only, and
Python has no function of a script's name. See [Command line](cli.md) and [Python](python.md).

While a script runs, what it prints on its standard output appears in the console (on the command line on standard
error) with its label in front. The run stops at the time limit for external programs (one hour
unless you set another) and when you cancel it. In each case below the image stays as it was, and
the message says why:

- the script is not allowed, or has changed since you allowed it;
- no Python is found, or it lacks numpy or another package the script imports;
- the script raises an error or cannot be read by your Python (the message names the line);
- there is no function `process`, or it returns nothing, values that are no numbers, or an array
  of another shape;
- a script for Siril ends without calling `set_image_pixeldata`.

A script runs in a temporary folder that is removed afterwards.

### Modules beside the script

A script can import Python files of the script folder: a file beside it (`import helper`), and a
folder with its modules (`import tools.curves`). A module of that name that your Python has goes
first. The modules belong to the script: the question before the first run shows them with it, each
on a tab, and a change of one asks again. A module file that declares no process stands in the menu
**Scripts** as such.

Starbench finds the modules by the import statements in the texts, also those that a module imports
itself; of a package, a folder with `__init__.py`, it takes every module. A module that the script
imports in another way, by a name it puts together while it runs, is refused with a message. Name
such a module in a plain statement; it need not run:

```python
if False:
    import helper
```

Import a module by its name, as above, not by the path of its file (`runpy.run_path`,
`importlib.util.spec_from_file_location`): that is refused also for a module that was shown, since the
file can have changed.

Compiled modules (`.so`, `.pyd`, `.pyc`) in the script folder are not imported, since they cannot be
shown: install them as a package of your Python. Nor is a module larger than 1 MiB imported, nor
what goes beyond 500 modules or 16 MiB for one script.

A script can change into its folder and start further processes, for example with `multiprocessing`.
With Python 3.10 or older, such a process can load a file of the folder that was not shown: use 3.11
or newer if the folder holds files you have not read. A script that puts its folder into `PYTHONPATH`,
or hands it to `site.addsitedir`, can also make Python run a file of the folder that was not shown
(`sitecustomize.py`, a `.pth` file). A Python program that the script starts itself
is not shown, and does not find modules beside it; if it needs them, start it with an environment
without `PYTHONSAFEPATH`.

## The sample script Finishing

[scripts/samples/finishing.py](../scripts/samples/finishing.py) comes with Starbench (**Scripts ›
Add Sample Scripts**). It gives a stretched image its last touches with familiar sliders, needs
numpy only, and is written to be read as a model.

**The block.** After a header that says what the script does and where its methods come from,
the block declares the process: `label = "Finishing"`, a summary, a short description,
`keeps_linearity = false` (it bends the tones) and `pointwise = false`. Ten parameters follow,
each with a `help` text that the window shows. Exposure is a `real` in stops from -3 to 3; the
others are `integer` controls from -100 to 100; Clarity's radius is a `real` in pixels with
`scale = "logarithmic"`, since a radius of 10 and one of 200 matter alike. Every control but the radius has the
default 0, and 0 changes nothing: with all of them at 0 the script hands the image back bit for
bit, because each step runs only when its control is moved.

**The order.** `process` reads the parameters and runs the steps in the order of the window:

1. **Exposure** multiplies every channel by 2 to the power of the stops.
2. **Blacks** and **Whites** move the two ends of the tone range by up to 0.1.
3. **Shadows** and **Highlights** lift or lower the dark and the bright tones; 0 and 1 stay.
4. **Contrast** is an S-curve around the middle grey 0.5.
5. **Clarity** adds local contrast to the middle tones: the difference to a blurred copy, an
   unsharp mask of a large radius.
6. **Vibrance** raises saturation, most where a pixel has little colour.
7. **Saturation** raises or lowers it alike everywhere; -100 makes the image grey.

Steps 2 to 5 compute the luminance (the weights of ITU-R BT.709), bend it with one curve after
the other, and give the new luminance back to the channels in `with_luminance`: the colour
differences of a pixel keep their direction, so its hue stays. Vibrance and Saturation scale the
differences from the luminance and keep the luminance. On a monochrome image they do nothing and
say so in the console.

**Samples outside 0 to 1.** Starbench allows them, and Finishing clips none. Each tone curve is
defined from 0 to 1 and continues outside as a straight line with the slope it has at its end
(`curve_with_straight_ends`), so it keeps rising and samples above 1 stay apart: Whites at +100
makes 1 into 1.1, and Contrast at +100 makes 1.5 into about 1.17. The weights of Shadows and
Highlights are small enough that their curves rise everywhere. Clarity fades out towards a luminance
of 0 and 1 and leaves pixels with a luminance above 1 as they are. Saturation and Vibrance may push
channels above 1 or below 0, which are kept.

**Speed and preview.** Everything is vectorised numpy, a few passes over the image per step. The
blur of Clarity is three box filters in a row computed from running sums, so its time does not
depend on the radius. On an image of 6000 × 4000 pixels in three channels, all controls moved,
Clarity takes about as long as the other steps together, and a run takes some seconds on a desktop
processor besides the time to hand the image to Python and back. Clarity looks at the
neighbourhood of a pixel, so the script is not pointwise; the window previews it by running it on
the whole image again after each change, and Apply records one step in the history that names
`finishing.py` and its version.

**To make it yours**, copy it under another file name, change the `label`, and change or add
parameters and steps: the window follows the block.

## Trust

A script is a program that runs with your rights. Before a script runs the first time, Starbench
shows its whole text and asks; it runs only after **Allow**. When the file changes, it asks again.
In the question, characters that are not seen, or that change the direction of writing, are written
as their numbers, such as `[U+202E]`. The modules of the script folder that the script imports are
shown and asked for with it (see [Modules beside the script](#modules-beside-the-script)). The
packages of your Python, and what a script loads from elsewhere on the computer or the network, are
not shown: allow a script only if you trust its author or have read it. Starbench itself makes no
network access for a script, and runs it in a separate process with a temporary folder that, on
Linux and macOS, only you can read. The command line, Python and the MCP server run only scripts
that you allowed in the program.

## Scripts written for Siril

A script written for Siril's Python module, `sirilpy`, can be put in the script folder as it is;
it needs no block, and its label is its file name. Starbench gives it a stand-in for `sirilpy`
that serves the image's pixels, header, keywords and statistics, progress and log messages, and
takes the pixels it sets with `set_image_pixeldata`. Siril's commands (`cmd`) and the other calls
are refused with a message that names them, except `requires`, which is answered; where a process of Starbench does what a command
does, the message names it. Siril's own script files (`.ssf`) do not run in Starbench. The
stand-in is Starbench's own, written from the published interface; it does not come from the
authors of Siril, who are not connected with Starbench.

## Trust, history and samples

- **Trust.** A script runs only after the user was shown its whole text and that of the modules it
  imports from the script folder, and allowed them (SHA-256 over all), in a dialog whose default is
  Cancel; a change of one is asked for again. Any other file of the script folder is refused when
  the script imports it.
  The allowances are a small JSON file beside the script folder. The command line, Python and the
  MCP server apply only scripts that the user allowed in the program.
- **History.** A script's process is not repeatable: the document keeps its result. The step's
  description names the script's file and version (the first eight hexadecimal digits of the
  SHA-256 of the text and its modules). Each version that was loaded lives as long as the program, so
  that a window or a step
  of an earlier version stays valid. The window previews a script once it is allowed, running it
  again at each change.
- **Samples.** The sample scripts are files of `scripts/samples` in the repository, embedded in
  the engine as text like the runner (`sample_scripts`, `add_sample_scripts`). Scripts › Add
  Sample Scripts copies them into the script folder, never over a file of the same name, and
  shows the folder; there they are scripts like any other, allowed by no one in advance. Their
  labels are English: a script's block has no translated texts.
