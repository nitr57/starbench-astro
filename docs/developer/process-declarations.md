<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Process declarations

A process is a class derived from `Process` with a declaration: a plain struct that names the
process and its parameters and says what the engine and the interfaces may assume about it. The
process window, the options of the command line, the Python functions, the schemas of the MCP server
and the tables in this documentation are made from that struct. This page says what a declaration
holds, what each part makes of it, and how to add a process.

## Files

| File | What it holds |
|---|---|
| `engine/include/starbench/process_declaration.h` | `ProcessDeclaration`, `ParameterDeclaration`, the kinds of parameters, the enums and structs they use |
| `engine/include/starbench/process.h` | `ParameterSet`, `ExecutionContext`, `Process`, the exceptions, `all_processes`, `find_process` |
| `engine/include/starbench/credit.h` | `Credit` and its texts |
| `engine/include/starbench/point_curve.h`, `engine/include/starbench/tone_range.h` | what an editor needs of the curves and the range of a point list, computed with the code of the process |
| `engine/src/process/process_declaration.cpp` | the translated copy of a declaration, the names of the types |
| `engine/src/process/parameter_set.cpp` | the checks of values, their text form, the conditions, the reduced parameters |
| `engine/src/process/process.cpp` | `Process::apply` and `Process::settle` |
| `engine/src/processes/registry.cpp` | the list of all processes |
| `engine/src/processes/` | one source file for each process, and what several of them share |
| `engine/include/starbench/frame_commands.h` | the declarations of the commands that work on frame files |

The bridges to outside programs are processes too; their sources are in `engine/src/external/`, see
[Bridges](bridges.md). The scripts of a user become processes at run time, see
[Script host](script-host.md).

## The declaration

The fields of `ProcessDeclaration`. A field that a process does not set keeps the default of the
struct.

**Names and texts**

| Field | Meaning |
|---|---|
| `identifier` | snake_case and stable: it stands on the command line, in Python, in process icons and in projects |
| `label` | the name a user sees |
| `summary` | one sentence with a full stop |
| `description` | the longer text, in paragraphs |
| `parameters` | the parameters in the order they are shown |
| `folded_groups` | groups of parameters that start folded although they are not advanced |
| `credits` | what the process takes up of others, see [Credits](#credits) |

**What the process does to an image**

| Field | Meaning |
|---|---|
| `keeps_size` | the result has the width, height and channels of the input, with `makes_selection` one channel. `Process::apply` checks it |
| `makes_selection` | the result is one channel of weights |
| `header_only` | only the header changes; the process computes metadata and no samples |
| `every_layer` | the process always acts on the pixels of every pixel layer, whatever is active or selected, because it changes the samples together with the metadata that explain them. `Document::apply` then works as `apply_to_all_layers` without the selection and gives every layer the metadata from before the step. It is no adjustment layer and acts on no mask |
| `keeps_linearity`, `changes_linearity_with`, `stretches` | see [Linearity and stretches](#linearity-and-stretches) |
| `keeps_flux_scale`, `changes_flux_scale_with` | see [The flux scale](#the-flux-scale) |
| `pointwise`, `measures_image_when`, `measures_image_with` | see [Pointwise processes](#pointwise-processes) |
| `reduced_preview`, `previewed_full_with` | how a preview may run on a reduced copy: `exact`, `scaled` or `full`. The default `undeclared` fails a test |
| `assumes_unit_range` | the process refuses an image with a channel in data numbers, one with more than half of its finite samples above 1 (`require_unit_range`), except where it runs as a layer of a composite (`ExecutionContext::composite`) |
| `reads_metadata` | the result depends on the header; the render of an adjustment layer then gets it |
| `mask_parameters` | for a process that changes the size: the values that some parameters get where a whole-image step applies it to a layer mask or the selection, in place of the step's own |

**What the process needs**

| Field | Meaning |
|---|---|
| `uses_catalogue` | it asks the star catalogue, see [The star catalogue](#the-star-catalogue) |
| `settles_catalogue` | `settle` gives parameters that need no catalogue, and `Document::apply` keeps those. Off, `Document::apply` runs the process with the catalogue and the history keeps the result |
| `uses_images`, `settles_images`, `layer_without_images`, `images_of_any_size`, `applies_to_named_images`, `needs_solution` | see [Other images](#other-images) |
| `settle_files` | see [Curves kept with a step](#curves-kept-with-a-step) |
| `external_tool`, `script`, `repeatable` | the outside program or the script that computes the result. `repeatable` is false for both |
| `defaults_incomplete` | the defaults alone do not say what to do, so the program does not offer the process as an adjustment layer. The engine does not check it |

**Where the process runs**

| Field | Meaning |
|---|---|
| `gpu` | the process has a reference path for a GPU device, with the `tolerance` of its result |
| `fast_gpu` | it has a fast variant: `tolerance`, `outlier_fraction`, `outweighs_copying`, `may_be_kept` |

What the two paths promise is on the page [GPU exactness](../methods/gpu-exactness.md); how they are
built is on the page [GPU](gpu.md).

Whether a process can be an adjustment layer is not a field of its own. The engine decides it in
`Document::add_adjustment_layer` (`engine/src/document/document.cpp`) and the program with
`suits_adjustment_layer` (`app/src/image_session.cpp`), both from the fields above.

## Parameters

A `ParameterDeclaration` has an `identifier`, a `label`, a `help` text, the flag `advanced`, an
optional `group`, an optional condition `used_when`, and a `kind`:

| Kind | Fields |
|---|---|
| `BooleanParameter` | default, `stored_default` |
| `IntegerParameter` | default, inclusive `minimum` and `maximum`, `step`, `scale` (linear or logarithmic control), `unit` |
| `RealParameter` | the same, with `decimals` to show and `minimum_positive`: where it is set, a value is 0 or at least that number |
| `ChoiceParameter` | options with identifier, label and help, a default, and the fields under [Choices](#choices) |
| `PointListParameter` | the fewest and most points, the ranges of x and y, `decimals`, examples, and the fields under [Point lists](#point-lists) |
| `TextParameter` | the most bytes, examples, and the fields under [Texts](#texts) |

**Groups.** Consecutive parameters with the same `group` form a section that a window can fold. The
parameters of a group are all advanced or none. Advanced parameters without a group stand in a
section "Fine tuning" at the end, the others without a group before the sections.

**Conditions.** `used_when` names a parameter declared earlier: a choice with the options that use
this parameter, or a boolean with `when_on`. Further conditions must hold as well (`all`) or can hold
in its place (`any`). A test counts only while the parameter it asks for is used itself.
`parameter_used` and `condition_met` evaluate the condition. The process ignores the value of a
parameter that is not used, and the form disables its row, or hides it where the outermost condition
sets `hide`.

**Lengths.** `scaling` marks a parameter that is a length in pixels (`PixelScaling::length`).
`reduced_parameters` divides such parameters for a preview on a reduced copy, and `largest_reduction`
says how far a copy may be reduced before one of them falls below its `shortest_reduced`.

**Values of one image.** `of_image` marks a value that belongs to one image and not to a way of
working: a place or rectangle in its pixels, the name of another open image, what a measurement found.
The helper `of_one_image` sets it, and `of_image_when` limits it to some settings. The engine treats
such a parameter as any other. The program leaves a settled text among them, such as the strokes of a
mask, out of a process icon (`app/src/process_icon_file.cpp`), and every such value out of the settings
it keeps for the next window of Annotation (`app/src/parameter_memory.cpp`).

### Choices

- `OptionOffer` says how an option is offered: `listed`, `on_request` (the form puts it under
  "Others"), or `hidden` (valid, but shown only while it is the value).
- `group` on an option makes the form show two lists, first the groups and then the options of the
  group chosen.
- `also_sets` carries values of other parameters that go with the option. `ParameterSet` sets them only
  where they were not given, whether the option comes before or after them. The styles of Annotate use
  it.
- `implied_by` names an option that counts as chosen when one of certain other parameters is given and
  the choice itself is not.
- `former_options` are identifiers that no longer exist. `ParameterSet` accepts one, sets the option it
  is read as and the other parameters it names, and never holds the former identifier.
- `stored_default` is the default for sets read from a file that do not name the choice, where it
  differs from the default of a call. A `BooleanParameter` has the same field.
- `current_options` is a function in place of the fixed list, for options that exist only on the
  computer the program runs on, such as imported curves. `choice_options` gives the options of any
  choice through it. A value that is not among them is refused with `unavailable_help`.
- `unlisted_option` lets such a choice accept a value that it does not list, and says how it is shown.

The choices of spectral curves come from one place, `engine/src/processes/curve_choices.h`. A
`CurveList` names the purpose: `sensor`, `front_filter`, `glass`, `red`, `green`, `blue`, `broadband`
or `white_reference`. The function `place` in `engine/src/processes/curve_choices.cpp` decides for
each curve of the kind whether the list offers it at once. Imported curves are always listed, every
other curve of the kind stays valid under "Others", and `hidden_curve` names the three that no list
offers. What each list offers a user is on the page
[Spectral curves](../procedures/spectral_curves.md).

### Point lists

A value is a `PointList` of `Point`, whose x increases strictly. The declaration says what the points
mean, so that an editor can draw what the process computes:

- `curve` says how the points are joined (`PointCurve`: `straight`, `monotone_cubic`, `akima_cubic`,
  `natural_cubic`), or `curve_choice` names the choice parameter that decides it. `point_curve_of`
  gives the curve of a parameter set, `point_curve_values` its values.
- `input` says what x stands for in the image (`PointInput`, such as the samples, the luminance or the
  hue), or `input_choice` names the choice that decides it. `point_input_of`, `point_input_image`,
  `point_inputs` and `point_input_colours` compute it.
- `stage` is the place of the list among several curves that a process applies one after the other. The
  window edits such lists in one editor.
- `range` is a `PointRange`: the names of the parameters that limit the curve to a range of tones.
  `tone_range_of` reads them, `tone_range_weights` gives the weights an editor draws, and
  `range_selection_of` gives the parameters of Range Selection that show the range as a selection.

### Texts

A text must be valid UTF-8 without control characters other than tab and line breaks. What it means,
the process checks. The declaration can say more about it:

| Field | Meaning |
|---|---|
| `reference` | what the text can use, as entries with group, usage and help. Pixel Math makes them from the tables of its parser |
| `names_image`, `image_optional` | the text is the name of another image, and may be empty |
| `names_images` | the text is a list of image names, one on each line |
| `example_labels` | what each example does, in a few words, for a menu of them |
| `holds_matrix` | the text is a matrix, which the form shows as fields |
| `settled` | the program fills the text in, and the form shows no row for it |

## Parameter sets

A `ParameterSet` holds one value for each parameter of a declaration and starts with the defaults.

- `set` and `set_from_text` refuse a value of the wrong type or outside the range with
  `ParameterError`. They never clamp. The message names the parameter, the value and what is allowed.
- A value that is refused leaves the set as it was. A former option and the values it stands for are
  taken together or not at all (`set_former_option`).
- The values that an option brings along (`ChoiceOption::also_sets`) are set after the option itself, and
  only for parameters that were not given.
- `to_text` and `set_from_text` do not depend on the locale. A real number is written with the fewest
  digits that read back as the same number. A point list is written `0,0; 0.5,0.6; 1,1`.
- Choices and texts both hold a `std::string`; the declaration tells them apart.
- Files store a set by identifier and value. A reader starts from `Process::stored_parameters`, which
  takes each `stored_default`; a call, a new window and a new layer start from
  `Process::default_parameters`. A parameter that a file does not name keeps its value from there, so a
  new parameter should have a stored default that reproduces the earlier result.
- Two sets are equal when their process and all values are equal.

## What a declaration promises

### Linearity and stretches

`keeps_linearity` says that a linear image is still linear after the process: its samples grow in
proportion to the light, apart from an offset and a factor for each channel. Three decisions need a
word:

- Invert is a factor and an offset, yet it does not keep linearity, because its samples fall where the
  light rises.
- Pixel Math does not, because its effect depends on the expression.
- SCNR and Saturation mix the channels of a pixel and count as keeping it, because they scale with the
  light or keep the luminance.

`changes_linearity_with` names the settings of a process that are an exception, such as those of
Convolution, or all but the neutral ones of Adaptive Histogram Equalisation. `keeps_linearity_with`
takes both together. `starbench-cli apply` drops the display function of its output by it, and
`describe` and Python show it.

`stretches` is narrower. It marks the processes that take an image to the tones it is looked at with.
Curves and Invert do not keep linearity either, but they are no stretches. The engine does nothing with
the mark. The program shows the result of a stretch and its preview without the display stretch, see
[Display stretch](../procedures/display_stretch.md). A stretch never keeps linearity.
`tests/process_test.cpp` holds the list of the stretches, so every new process is decided there. The
header of a script has no field for it.

### Pointwise processes

`pointwise` says that each sample of the result depends only on the samples of the same pixel and on
the parameters: not on other pixels, the size, the position, statistics or the header. The result for
any set of pixels, arranged as an image of their own, is then the result for the whole image at those
pixels, bit for bit on the CPU. A pointwise process keeps the size and makes no selection.

Some settings can take the property away. `measures_image_when` names the options of a choice that
measure the image, `measures_image_with` is a function of the parameters. Pixel Math uses the function
for expressions with a position, the size, statistics or another image. `pointwise_with` answers for a
parameter set. The quick pass of a preview asks it through `reduced_preview_with`: a pointwise set is
exact on single pixels of the image (`ReducedPreview::exact`).

### The flux scale

A flux calibration in the header holds only while one unit of the samples stands for the same light.
`keeps_flux_scale` says that it still does; the default is false, so a process that does not say loses
the calibration. `changes_flux_scale_with` names settings that are an exception.

`Process::apply` removes the keywords with `remove_stale_flux_scale` and says nothing, since it also
runs for previews and renders. Whoever runs a step for a user reports it once with
`report_flux_scale_removed`: the document for a step, the session for an adjustment layer, and
`starbench-cli apply`. A document also removes the keywords when an adjustment layer of such a process
is added or changed. The removal is part of the step, so undo brings the keywords back. What the
keywords mean is on the page [Flux scale](../methods/flux-scale.md).

## What a process reads besides the image

Such a process gets what it needs through the `ExecutionContext`. So that a history can compute a step
again, `Process::settle` turns the parameters into ones that need less: it returns a `Settlement` with
the parameters and, where the process changed the header on the way, the metadata.

### The star catalogue

- **Processes that ask the star catalogue.** `ProcessDeclaration::uses_catalogue` marks a
  process that asks the star catalogue (`starbench/star_catalogue.h`) for some of its
  parameters (`Process::needs_catalogue`; the colour calibration only when it fits its
  factors). The context then gives the catalogue (`ExecutionContext::catalogue`), sentences
  for a log (`messages` for what a process measured or fitted, `cautions` for what a user
  should not miss, such as an image left as it was, keywords removed or a run on the processor
  in place of the GPU device; without a receiver of their own these go to `messages`, and the
  program's console shows them as warnings and the others as plain lines) and what the process
  found besides its result (`findings`, a
  `std::any`); without a catalogue `apply` refuses with a message that says where it can run.
  `Process::settle` asks the catalogue and returns parameters that give the same result without
  it, with the metadata the process changed on the way (a solution it found); a document
  settles such a step before it applies it (`Document::apply`), so that its history keeps the
  settled parameters and can compute the step again. Where the declaration sets
  `settles_catalogue` to false (Broadband Star Colour), `settle` returns the parameters as they are,
  and the document applies the step with the catalogue and keeps its result. A process that asks the
  catalogue cannot be an adjustment layer, has no live preview in the program, and is left out of
  the generic tests' example sets that would need the catalogue.

### Other images

`uses_images` marks a process that reads other images by the names its parameters give.
`Process::images_read` lists the names for a parameter set, and `needs_images` says whether there are
any.

- `ExecutionContext::images` is a function from a name to an image. The program gives the renders of
  the open images, the command line reads the files at the paths named. Without the function, `apply`
  refuses with a message that says where the process can run.
- `ExecutionContext::headers` gives the keywords and the size of a named image without its pixels.
- `ExecutionContext::target_name` is the name of the image the process acts on.
- `Process::check_images` checks the named images before the run: each must have the width and height of
  the target, unless `images_of_any_size` is set, and pass `check_read_image` of the process.
- `needs_solution` marks a process that refuses an image without an astrometric solution.

With `settles_images`, which is the default, `settle_with_images` reads the images and writes what
it found into the parameters. Linear Fit writes the lines it fitted, Reproject to Sky Grid the grid,
Match Fields its whole solution. The step can then be computed again without the other images, and a
process icon made from it carries the result. Where the settled parameters still name images, as
with Continuum Subtraction, the step reads them and the history keeps its result. A process with
`settles_images` false reads the images in the step itself. Its history keeps the result instead of
a recipe, its parameters keep the names, and a replay reads the images that are open under those
names then.

A layer is computed at every change, so a process that reads other images cannot be one. The flag
`layer_without_images` allows it for parameters that read none, as an expression of Pixel Math without
`image(...)`.

`applies_to_named_images` names a parameter that lists images. The process window then offers to apply
the process to each of them, each as a step of its own history.

### Curves kept with a step

A process that reads files by the identifiers in its parameters or in the header can declare
`settle_files`. This function gets the parameters and the metadata and returns the parameters with what
was read kept in a text parameter marked `settled`. `Document::apply`, `add_adjustment_layer` and
`set_adjustment_parameters` call it before they keep a step or a layer. A render, undo, redo, a copy of
the document and a replay then give the same pixels whatever the files come to hold. A call without a
document reads the files when it runs.

Dual-Band Separation and Broadband Star Colour are such processes: they keep the imported
curves they use (`kept_curves`, `engine/src/processes/kept_curves.h`), each as the whole
curve, since the numbers derived from them (the mixing matrix, the colours of the stars)
change with other parameters and with the image; the curves that come with Starbench, fixed
within a version, are kept by their identifier alone. A curve that Broadband Star Colour reads
by a header keyword (the camera and white reference a colour calibration left, `CALRED` and
the others) is kept for that keyword and its text, and stands while the header still names it
so.

The code is `engine/src/processes/kept_curves.h`, with the class `CurveLookup`. The form shows no row for
the text, and a [process icon](../formats/process-icon.md) keeps the identifiers only. The colour
calibrations and Continuum Subtraction read curves too, but settle them into numbers, so they keep no
curves. Their choices accept the name of an imported curve that is gone (`keepable_curve_choice`), so
that a settled step still reads. Their checks refuse such a name while the curve would be read
(`unavailable_curve`).

## Credits

- **Credits.** `ProcessDeclaration::credits` (`starbench/credit.h`) names what a process takes up
  from another free program: per `Credit` its kind (method, idea, defaults, code, or data it works
  with), the work (the tool or script), the program, the author, the licence, the address and
  optionally the part of the process it concerns. `credit_text` writes it in one line ("Method: Star
  Stretch of Seti Astro Suite Pro, Franklin Marek"), `credit_full_text` with licence and address.
  The commands Debayer and Cosmetic Correction have theirs in `debayer_credits` and
  `cosmetic_correction_credits`, Integration in `common_area_credits`, Drizzle Integration in
  `drizzle_credits` and Star Measurement in `star_field_credits`.
  Papers and books stay in the Sources comments and on the pages of the processes and methods; the
  programs a bridge runs are not credits. Every interface shows them from the declaration: the
  credit line of the process window and of the frame batch windows, the list "Methods and code from
  other projects" on the Acknowledgements tab of the About window, `describe` of the command-line
  program (and the help of the commands on frame files that have credits),
  `ProcessDeclaration.credits` and the docstrings in Python, and `credits` in the MCP
  `describe_process` (the frame tools at the end of their descriptions). A test
  (`tests/credits_test.cpp`) holds the table and checks that no text of a declaration names a
  product whose sources may not be read.

## The class of a process

A process derives from `Process` and overrides what it needs. Only `compute` is required.

| Function | When it is overridden |
|---|---|
| `check_combination`, `check_combination_problem` | conditions that involve several parameters. The second form gives the place of a mistake in a text |
| `check_size` | parameters that do not fit every image, such as the rectangle of Crop |
| `check_available` | something outside the program is missing |
| `compute` | always: the result on the CPU |
| `compute_on_gpu`, `compute_fast_on_gpu`, `on_gpu_with` | with `gpu` or `fast_gpu` |
| `compute_metadata` | with `header_only` |
| `asks_catalogue`, `settle_with_catalogue` | with `uses_catalogue` |
| `names_of_images`, `check_read_image`, `settle_with_images` | with `uses_images` |
| `model_fitted`, `compute_with_model` | the process fits a model that can be shown as an image |
| `part_taken_out` | the process takes something out of the image that can be kept |
| `summarise_change`, `can_run_measured` | a text for the history; a run with an earlier measurement |

`compute_on_gpu`, `compute_fast_on_gpu`, `compute_metadata`, `settle_with_catalogue` and
`settle_with_images` throw `std::logic_error` when they are called and the process does not define them.
`compute` is pure virtual, and the others have a default.

`Process::apply` runs in this order:

1. It checks the parameters, the image, whether the process is available, whether the catalogue and the
   other images are there, the size and, where declared, the range of the samples. Nothing is computed
   when one of them fails.
2. For `header_only` it computes the new metadata, puts them in place and is done.
3. It computes the result from the unchanged input into a new image, on the path that
   `ExecutionContext::gpu` asks for. When the memory of the device does not suffice (`GpuMemoryError`),
   the CPU computes and a caution says so. Any other `GpuError` goes to the caller.
4. It checks the size of the result against the declaration, asks once more whether the run was
   cancelled, moves the result into place, removes a stale flux scale and reports the fraction 1.

So a process that fails or is cancelled leaves the image as it was. Only a cancellation during the last
report comes too late. Failures are `ProcessError`, a cancelled run is `ProcessCancelled`.

The `ExecutionContext` carries the progress callback, which is called on the calling thread only, the
cancellation flag, the limit of threads, the device, and receivers for messages, cautions, findings and
measurements. `ExecutionContext::part` maps the progress of one pass into a part of the whole. The
result of a process does not depend on the number of threads, see [Compute layer](compute-layer.md).

## The list of processes

`STARBENCH_PROCESS_LIST` in `engine/src/processes/registry.cpp` is one explicit list in alphabetical
order. Each entry `X(name)` stands for a function `make_name` that returns the process. Processes do not
register themselves with static initialisers, because the linker drops those from static libraries. The
list is built on first use. `all_processes` gives it, `find_process` looks an identifier up and then asks
the scripts of the user, which `all_processes` does not contain.

## What is made from a declaration

| Where | Code | What it makes |
|---|---|---|
| Process window | `app/src/parameter_form.h`, `app/src/process_window.h` | a row for each parameter, sections for the groups, the help view, the credit line. Panels for single processes are added to it by hand |
| Processes panel and Process menu | `app/src/process_catalogue.cpp` | a table of groups; a process that it does not name stands under "Other" |
| Command line | `cli/main.cpp`, functions `run_processes`, `run_describe`, `run_apply` | the lists of processes and parameters, and one option for each parameter, with `-` for `_`. `run_apply` has one option for a single process, `--common-area` of Crop |
| Python | `python/src/declarations.cpp`, `python/starbench/_processes.py` | a function for each process with its signature and docstring |
| MCP server | `app/src/mcp_schema.h` | the description of a process and the JSON Schema of its parameters |
| Files | `engine/src/document/process_sequence.cpp`, `engine/src/io/project_file.cpp`, `app/src/process_icon_file.cpp` | identifiers and values, read with the checks of `ParameterSet` |
| Translation | `app/src/engine_texts.cpp`, `app/src/language.cpp` | the texts for the translators, and the translated copy |

**Translation.** The declarations are written in English. `set_declaration_translator` must be called
before the first use of the list. Each process then keeps a translated copy, which `declaration` returns,
beside the original, which `source_declaration` returns. The texts for the translators are made from the
declarations by `engine_texts_source`; a test fails when `app/src/engine_texts.cpp` is out of date. See
[Translations](translations.md).

### The blocks of this documentation

`tests/docs/declaration_blocks.cpp` turns a declaration into the Markdown of the blocks `PARAMETERS` and
`GPU`, and `tests/docs/generate_blocks.cpp` puts them between the markers of the pages.

- The program reads `source_declaration`, so the texts are the English ones whatever the language.
- The blocks depend on the declaration alone. Numbers do not depend on the locale, and
  `current_options` is never called, so the curves on one computer do not reach a page.
- `used_when_text` follows a condition through the parameters it names and removes what is said twice.
  A test compares it with `parameter_used` for the parameters of all processes and frame commands.
- The pages of bridges and of frame commands have no block `GPU`.

| Call | What runs it | What it does |
|---|---|---|
| `generate_blocks --write` | the target `update_documentation` | writes the blocks into the pages |
| `generate_blocks --check` | the test `docs.parameters` | fails when a block does not say what the declaration says, and prints the difference |
| `generate_blocks --coverage` | the test `docs.process_coverage` | fails when a process or a frame command has no page with its title, markers and entry in the index, and when a page stands for none |

How to write around the blocks is on the page [Writing the documentation](documentation.md).

## Commands on frame files

Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation, Integration, Drizzle
Integration, Plate Solve and Masters are no processes: they work on files. Their options are declared
with the same `ProcessDeclaration` all the same, so that forms, icons, tools and pages are made from
them. `frame_command_declarations` in `engine/include/starbench/frame_commands.h` gives all of them. Each
has a function that turns a `ParameterSet` into the options of the engine, such as
`calibration_options`. The [Preprocessing](preprocessing.md) run uses the same declarations.

## Adding a process

[CONTRIBUTING.md](../../CONTRIBUTING.md) has the steps for the engine and for a GPU path. In short, with
Invert (`engine/src/processes/invert.cpp`) as the smallest example:

1. Write `engine/src/processes/<identifier>.cpp`: a comment with the method and its source, a function
   that fills the declaration, the class, and `make_<identifier>`.
2. Decide the fields that say something about the image: `keeps_size`, `keeps_linearity`, `stretches`,
   `keeps_flux_scale`, `pointwise`, `reduced_preview`, `reads_metadata`. Mark lengths and values of one
   image.
3. Compute with `detail::parallel_for`. Create a result whose samples are all written with
   `Image::uninitialized`, and copy the metadata.
4. Add the entry to the list in `engine/src/processes/registry.cpp` and the file to
   `engine/CMakeLists.txt`.
5. Write `tests/<identifier>_test.cpp` and add it to `tests/CMakeLists.txt`.

These places hold a table with every process, or a text of every process, and a test or a check fails
until the new one is there:

| Place | What it wants |
|---|---|
| `tests/parameter_of_image_test.cpp` | for each parameter, whether its value belongs to one image |
| `tests/process_test.cpp` | an entry in the list of stretches, for a stretch, and in the list of processes that keep the flux scale, if it does |
| `tests/credits_test.cpp` | the credits, for a process that has some |
| `app/src/process_symbols.cpp` | a symbol |
| `app/src/engine_texts.cpp` | the texts, written by the test in `app/tests/language_test.cpp` |
| `docs/processes/` | a page made from the [template](templates/process.md), linked from the index |

Give the process a group in `app/src/process_catalogue.cpp` too; without one it stands under "Other".

A parameter must not have a name that is taken already:

- by every Python function: `image`, `device`, `threads`, `progress`, `max_tile_pixels`, `gpu_accuracy`;
- by the methods of a document in Python: `layer`, `mask`, `name`, `position`, `combination`, `process`
  (`python/tests/test_document.py` checks both lists but `image`);
- by `starbench-cli apply`, with a hyphen for each underscore: `help`, `samples`, `as_stored`,
  `external_tool`, `external_time_limit`, `licence_file`, `offline`, `common_area`, and for a process that
  asks the star catalogue `local`, `cache` and `bulk_limit`.

## Tests

| Test | What it covers |
|---|---|
| `tests/process_test.cpp` | every process: a complete and consistent declaration, valid defaults, size and metadata as declared, the flux scale, the same result for any number of threads, progress, cancellation, and the GPU path against its tolerance, on any tile size and when it fails |
| `tests/parameter_set_test.cpp` | types, ranges, the text form, the locale, former options, conditions, unlisted options |
| `tests/pointwise_test.cpp` | a pointwise process gives on a crop, on every k-th column and row and on columns and rows in any order what it gives there on the whole image |
| `tests/reduced_preview_test.cpp` | every process declares its reduced preview; the reduced parameters and the largest reduction |
| `tests/parameter_of_image_test.cpp` | the decision for every parameter |
| `tests/credits_test.cpp` | the table of the credits |
| `tests/documentation_blocks_test.cpp` | the text of the generated blocks |
| `tests/dual_band_kept_curves_test.cpp` | the curves a step keeps |
| `tests/frame_commands_test.cpp` | the declarations of the frame commands |

The tests of all processes leave out the bridges, the processes that need an astrometric solution and those
that act on every layer (`every_layer`) where they have to run them (`builtin_processes` in
`tests/test_support.cpp`). The second run on solved images in `tests/sky_mosaic_test.cpp`, the last on images
with a colour profile in `tests/convert_to_srgb_test.cpp`. The checks of the declaration run on every process.
