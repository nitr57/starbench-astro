# Your own processes as Python scripts

This page holds text moved from the former documentation and is not rewritten yet.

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
     What the script prints appears in the console too.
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
| `pointwise` | `true` if each pixel of the result depends only on the same pixel of the input (all its channels) and the parameters, not on other pixels, the image's size, statistics or header; the preview then computes only the pixels it shows. |

Each parameter is a table `[[tool.starbench.parameters]]` with `identifier` (snake_case),
`label`, `kind`, and optionally `help`, `default`, `advanced` and `group`. The kinds:

| `kind` | More keys |
|---|---|
| `"real"` | `minimum`, `maximum` (required), `step`, `decimals`, `unit`, `scale` (`"linear"` or `"logarithmic"`) |
| `"integer"` | `minimum`, `maximum` (required), `step`, `unit`, `scale` |
| `"boolean"` | |
| `"choice"` | the options as tables `[[tool.starbench.parameters.options]]` with `identifier`, `label` and `help` |
| `"text"` | `maximum_length` |

A mistake in the block is reported with the file and the line, in the console and in
the menu **Scripts**. Starbench reads the folder again when a file in it changes.

Labels, summaries and help texts are shown as the block writes them, in every language of the
program: the block has no translated texts.

## The sample script Finishing

[scripts/samples/finishing.py](../scripts/samples/finishing.py) comes with Starbench (**Scripts ›
Add Sample Scripts**). It gives a stretched image its last touches with familiar sliders, needs
numpy only, and is written to be read as a model.

**The block.** After a header that says what the script does and where its methods come from,
the block declares the process: `label = "Finishing"`, a summary, a short description,
`keeps_linearity = false` (it bends the tones) and `pointwise = false`. Ten parameters follow,
each with a `help` text that the window shows. Exposure is a `real` in stops from -3 to 3; the
others are `integer` controls from -100 to 100; Clarity's radius is a `real` in pixels with
`scale = "logarithmic"`, since a radius of 10 and one of 200 matter alike. Every control has the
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
Highlights are small enough that their curves rise everywhere. Clarity fades out towards 0 and 1
and leaves samples above 1 as they are. Saturation and Vibrance may push channels above 1 or below
0, which are kept.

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
shows its whole text and asks; it runs only after **Allow**. When the file changes, it asks
again. Starbench itself makes no network access for a script, and runs it in a separate process
with a temporary folder that only you can read. The command line, Python and the MCP server run
only scripts that you allowed in the program.

## Scripts written for Siril

A script written for Siril's Python module, `sirilpy`, can be put in the script folder as it is;
it needs no block, and its label is its file name. Starbench gives it a stand-in for `sirilpy`
that serves the image's pixels, header, keywords and statistics, progress and log messages, and
takes the pixels it sets with `set_image_pixeldata`. Siril's commands (`cmd`) and the other calls
are refused with a message that names them; where a process of Starbench does what a command
does, the message names it. Siril's own script files (`.ssf`) do not run in Starbench. The
stand-in is Starbench's own, written from the published interface; it does not come from the
authors of Siril, who are not connected with Starbench.

## Scripts

<!-- MOVED FROM docs/architecture.md 11214-11227 -->

- **Trust.** A script runs only after the user has seen its whole text and allowed that file with
  that text (SHA-256), in a dialog whose default is Cancel; a changed file is asked for again.
  The allowances are a small JSON file beside the script folder. The command line, Python and the
  MCP server apply only scripts that the user allowed in the program.
- **History.** A script's process is not repeatable: the document keeps its result. The step's
  description names the script's file and version (the first eight hexadecimal digits of the
  SHA-256). Each version that was loaded lives as long as the program, so that a window or a step
  of an earlier version stays valid. The window previews a script once it is allowed, running it
  again at each change.
- **Samples.** The sample scripts are files of `scripts/samples` in the repository, embedded in
  the engine as text like the runner (`sample_scripts`, `add_sample_scripts`). Scripts › Add
  Sample Scripts copies them into the script folder, never over a file of the same name, and
  shows the folder; there they are scripts like any other, allowed by no one in advance. Their
  labels are English: a script's block has no translated texts.
