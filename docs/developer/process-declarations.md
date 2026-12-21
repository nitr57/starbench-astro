<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Process declarations

This page holds text moved from the former documentation and is not rewritten yet.

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 21-292 -->

A process declares its parameters as data: name, type, range, default and help text. The process
window, the command-line options, the Python signature, the MCP description and the explanations
in the user interface are generated from that declaration. Only special parts, such as a histogram
display, are built by hand.

Process and parameter names are Starbench's own. Saved process icons use Starbench's own file format.

What exists in the engine (`starbench/process_declaration.h`, `starbench/process.h`):

- **Declarations** are plain structs. A `ProcessDeclaration` holds a snake_case identifier, a label,
  a one-sentence summary (the tooltip of the help button), a longer description, its parameters, whether
  the process keeps the image size (only those can become adjustment layers), whether it keeps
  linearity (below), and whether it has a GPU implementation, with that implementation's
  tolerance (see below), and the groups whose sections start folded although they are not
  advanced (`folded_groups`, for room on a small screen). A `ParameterDeclaration` holds an
  identifier, a label, a help text, an "advanced" flag (folded away at first), optionally the
  group it belongs to (`group`, a short title: consecutive parameters of one group form a
  section that a user interface can fold; the parameters of a group are all advanced or none,
  advanced ones without a group go to a section "Fine tuning" at the end, and parameters
  without a group come before the sections), optionally the condition under
  which it is used (`used_when`: a choice parameter declared before it and the options that use
  it, or a boolean declared before it and whether on or off uses it, with further conditions
  that must all hold as well (`all`) or of which one may hold instead (`any`), so that "used
  unless Correct only, and then in lunar/planetary mode or with Automatic PSF off" can be said;
  a test of a parameter that is not used itself does not hold; `parameter_used` and
  `condition_met` tell, the process ignores the value otherwise and the form disables the row,
  or hides it where the condition says `hide`) and one of six kinds: boolean;
  integer or real, with default, inclusive minimum and maximum, suggested step, linear or
  logarithmic control, optional unit and, for reals, the number of decimals to show; a choice
  among options that each have an identifier, label and help text; a point list (`PointList` of
  `Point {x, y}`) with the least and most number of points, the ranges of x and y and the
  decimals to show, whose x must increase strictly from point to point; or a text with a most
  number of bytes, which must be valid UTF-8 without control characters other than tab and line
  breaks (what the text means is checked by the process). Point lists and texts also declare
  example values, which the generic tests, the editors of the graphical program and the MCP
  schemas use. A point list says how its points are joined (`PointCurve`: straight lines, the
  monotone cubic, the Akima cubic or the natural cubic spline of `curves`, all with the rules of
  `curves` outside the points), or names a choice parameter whose options
  choose the curve (`PointCurveChoice`; `point_curve_of` gives the curve a parameter set
  chooses); `point_curve_values` (`starbench/point_curve.h`) computes that curve with the code
  the process uses, so that what an editor draws is the curve applied. It also says what x
  stands for in the image (`PointInput`: the samples, the luminance, L* / 100, C* / 200,
  0.5 + a* / 256, 0.5 + b* / 256, the HSV hue or saturation, the relative chroma C* / C*max, or
  one channel), or names the choice that says it (`PointInputChoice`, `point_input_of`), and,
  for one of several curves a process applies one after another, its place in that order
  (`PointListParameter::stage`; the window edits such lists in one editor with a button per
  list and shows the histogram as the earlier ones leave the image); `point_input_image` and
  `point_inputs` compute that quantity as the process does, `point_input_colours` the colours
  of a strip along the axis of the hue, a* and b*. A point list may name the parameters of a
  range of tones that limits its curves (`PointListParameter::range`, a `PointRange`: lower
  and upper limit, softness, invert, the value read); `starbench/tone_range.h` reads them
  (`tone_range_of`), gives the weights the editor draws (`tone_range_weights`) and the
  parameters of Range Selection that show the range as a selection (`range_selection_of`). A
  text may carry a reference of what it can use (`TextReference`: group, usage, help), which
  `pixel_math` generates from the tables of its language's parser. Identifiers are stable; they
  are used on the command line, in Python and in saved files.
- **Credits.** `ProcessDeclaration::credits` (`starbench/credit.h`) names what a process takes
  up from another free program: per `Credit` its kind (method, idea, defaults or code), the work
  (the tool or script), the program, the author, the licence, the address and optionally the
  part of the process it concerns. `credit_text` writes it in one line ("Method: Star Stretch of
  Seti Astro Suite Pro, Franklin Marek"), `credit_full_text` with licence and address. The
  commands Debayer and Cosmetic Correction have theirs in `debayer_credits` and
  `cosmetic_correction_credits`. Papers and books stay in the Sources comments and in this
  document; data and the programs a bridge runs are not credits. Every interface shows them from
  the declaration: the credit line of the process window and of the frame batch windows, the
  list "Methods and code from other projects" on the Acknowledgements tab of the About window,
  `describe` of the command-line program (and the help of `debayer` and `cosmetic-correction`),
  `ProcessDeclaration.credits` and the docstrings in Python, and `credits` in the MCP
  `describe_process` (the frame tools at the end of their descriptions). The descriptions keep
  their own sentences on how a process compares with the original. A test
  (`tests/credits_test.cpp`) holds the table and checks that no text of a declaration names a
  product whose sources may not be read.
- **Linearity.** `ProcessDeclaration::keeps_linearity` says whether a linear image is still linear
  after the process: its samples still grow in proportion to the light that reached the sensor,
  apart from an offset and a factor per channel. It is true for crop, gradient removal, background
  neutralisation and colour balance, and false for the stretches, curves, dynamic range compression,
  invert (1 - v is a factor of -1 and an offset, but the samples then fall where the light rises,
  which the display stretch cannot show) and pixel math (whose effect depends on the expression; its
  result counts as stretched). SCNR and saturation mix the channels of a pixel, but are no stretches
  and count as keeping linearity: SCNR with a neutral method scales with the light (a pixel t times
  as bright gives a result t times as bright, also when it adds grey or scales the pixel to keep the
  luminance); its masks and its CIE lightness depend on the level of the pixel, but only lower one
  channel by a factor between 1 - amount and 1 or give back the luminance that took, so that the
  brightness scale stays; saturation keeps the luminance of every pixel. It says nothing about
  images that are stretched already. A process that keeps linearity may name settings whose
  result counts as stretched (`changes_linearity_with`: Convolution's Absolute and Rescaled);
  `keeps_linearity_with` (`starbench/process.h`) takes the field and those settings together,
  and the command line's `apply` drops the display function of its output by it. The command
  line (`describe`) and Python (`ProcessDeclaration.keeps_linearity`,
  `linearity_depends_on_settings`) show it, with the exception where there is one; the graphical
  program does not use it for the display stretch, for which it is too wide (see the next entry).
- **Stretches.** `ProcessDeclaration::stretches` marks the processes that take an image to the
  tones it is meant to be looked at with: `auto_stretch`, `statistical_stretch`, `balanced_stretch`,
  `detail_preserving_stretch`, `masked_stretch`, `midtone_stretch`, `arcsinh_stretch`,
  `generalised_hyperbolic_stretch` and `star_stretch`. Faint Stars is in the same group but
  leaves the viewing tones of the sky alone. The flag is narrower than a result that counts
  as stretched. Curves, an inversion, pixel math, the selections and the morphological filter
  do not keep linearity either, but say nothing about how their result is to be looked at.
  A stretch never keeps linearity. The engine does
  nothing with the mark; the graphical program shows the result of a stretch, and its preview,
  as they are, without the display stretch (see "Display stretch" under Windows). A test
  (`tests/process_test.cpp`) lists the stretches, so that a new process is decided when it is
  declared. The header of a script cannot declare it yet.
- **Pointwise processes.** `ProcessDeclaration::pointwise` says that each sample of the result
  depends only on the samples of the same pixel of the input (all its channels) and on the
  parameters: not on other pixels, not on statistics or the size of the image, not on the pixel's
  position and not on the metadata. Then the result for any set of pixels, arranged as an image
  of their own, is the result for the whole image at those pixels, bit for bit, on the CPU. A
  pointwise process keeps the size and makes no selection; the selection, which mixes the result
  with the input per pixel, keeps the property. Curves, the midtone, arcsinh and generalised
  hyperbolic stretches, colour balance, SCNR, saturation and Pixel Math declare it. A pointwise
  process whose settings can also be found from the image names the choices that do so
  (`ProcessDeclaration::measures_image_when`, the arcsinh stretch's strength from the
  background and black point from the sky), or a function of the parameters
  (`measures_image_with`: Pixel Math's expressions with position, size, statistics or other
  images, see "Pixel Math with other images"); `pointwise_with(parameters)` says whether a
  parameter set keeps the property, and the tests and the quick pass ask it. The others do not: auto
  stretch and background neutralisation measure the image, gradient removal fits a surface over the
  positions, blurs, unsharp mask,
  wavelets and morphology read neighbours, the selections are made from measurements and
  neighbours, and crop changes the size. The GPU variants are not covered; a fast variant agrees
  with the reference within its tolerance. `tests/pointwise_test.cpp` checks the property for
  every process that declares it: on images with special values, with the default parameters,
  example point lists and every choice, the result on a crop, on every k-th column and row and
  on arbitrary columns and rows in any order equals the same pixels of the whole result. Python
  (`ProcessDeclaration.pointwise`) shows it; the graphical program uses it for the quick pass of
  previews.
- **Parameter sets** (`ParameterSet`) hold one value per parameter, start with the defaults, and
  are read and written by identifier. Values of the wrong type and values outside the declared
  range are rejected with `ParameterError`, never clamped; the message names the parameter, the
  value and what is allowed. Single values convert to and from text independently of the locale of
  the program, and reals take the fewest digits that read back as exactly the same number. A point
  list is written `x,y; x,y; ...` (`0,0; 0.5,0.6; 1,1`), a text as it is. Choices and texts both
  hold a `std::string` in `ParameterValue`; they are told apart by the declaration. Parameter sets
  are stored by identifier (process icons, history steps); a parameter added later takes its
  default where a stored set does not name it, so a new parameter's default reproduces the
  earlier behaviour where it can. A choice whose default changed keeps the earlier one for
  stored sets (`ChoiceParameter::stored_default`): the readers of process icons and of history
  steps start from `stored_defaults` (`Process::stored_parameters`), and calls, new windows and
  new layers from the defaults, so that a set stored without the choice keeps its result (the
  curve shape of `curves`: Akima for a call, Monotone for an icon or a step that does not name
  it). Where an option was taken apart instead, the choice keeps it
  as a former option (`ChoiceParameter::former_options`): `set` and `set_from_text` accept its
  identifier and set the option it is read as together with the other parameters it names,
  such as a check box that took over part of its meaning. A set never holds a former option,
  and user interfaces do not offer it.
- **Values of one image** (`ParameterDeclaration::of_image`, set by a helper with
  `of_one_image`) mark a parameter whose value belongs to one image rather than to the way of
  working: a place or a rectangle in its pixels, the names of other open images, a centre on its
  sky, what a measurement or a step of one image found and the choice that takes it as given.
  The engine treats them as any other; the graphical program leaves a settled text among them
  (the strokes of a mask) out of the text of a process icon (`app/src/process_icon_file.cpp`).
  Until process windows opened with the defaults every time, the program also left these values
  out of the settings it kept for a window's next opening; nothing keeps such settings any
  more. The test
  `tests/parameter_of_image_test.cpp` lists every parameter of every process with its decision,
  so that a new parameter is decided when it is declared.
- **Choices filled at run time.** A choice whose options exist only where the program runs (the
  spectral curves, built-in and imported, of the colour calibration) gives a function instead of
  a fixed list (`ChoiceParameter::current_options`); `choice_options` gives the options of any
  choice, and the form, the command line's help and `describe`, the Python signatures, the MCP
  schemas and process icons all list them through it, so they show the curves of the moment. A
  value that is not among them (a curve that was removed) is refused with the choice's
  `unavailable_help`, which says how to get it back or what to choose, also when a stored set
  (an icon file, a sequence) that names it is read. A form that shows such a value when it
  lists the options again (`ParameterForm::refresh_choices`) keeps it, marked "not available",
  and its problem line says why until another is chosen. The generic tests check the
  snake_case rule only for fixed options. Such a choice may also accept a value it does not list
  (`ChoiceParameter::unlisted_option`, the option the value stands for, or nothing): the model
  version of the RC-Astro bridges, while the program has not said which versions it has, takes
  any version stored before, which counts as a hidden option and is left to the program to judge.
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
  settled parameters and can compute the step again. Such a process cannot be an adjustment
  layer, has no live preview in the program, and is left out of the generic tests' example
  sets that would need the catalogue.
- **Processes that read other images.** `ProcessDeclaration::uses_images` marks a process that
  reads other images besides the one it changes, by the names its parameters give
  (`Process::images_read`, `needs_images`; `linear_fit` its reference, unless it fits to a
  channel of the image itself or applies given lines). The context gives them
  (`ExecutionContext::images`, a function from a name to an image, which throws for a name it
  does not know); the program gives the renders of the open images by their names, the command
  line reads the files the names are paths of, and Python's `fit_to_reference` takes the
  reference as an image. `pixel_math` reads the images its expression names
  (`image("name")`, see "Pixel Math with other images"). Without the function `apply` refuses
  with a message that says where the process can run. As with the catalogue,
  `Process::settle` reads the images and returns
  parameters that read none (the lines given), which a document's history keeps, so undo, redo,
  recomputation and the steps opened again need no other image; a parameter set that still
  reads one replays only where the images are given. Such a process cannot be an adjustment
  layer (`Document::add_adjustment_layer` refuses it: a layer would read the other image at
  every render; one that declares `layer_without_images`, `pixel_math`, can be one with
  parameters that read none), has no live preview in the program, and the generic tests run
  it with the option `given` of a choice (`defaults_without_catalogue`). A text parameter that
  names an image says so (`TextParameter::names_image`), so that the form offers the open
  images, and whether naming none is a valid choice (`image_optional`, the four images of
  `lrgb_combination`), so that the form keeps offering "None". `Process::check_images` checks
  the named images by their names and sizes against the image the process acts on, with a
  message that names the image: the same width and height for every process, and what the
  process asks besides (`check_read_image`: one channel for `lrgb_combination`); the program's
  process window runs it on the open images before Apply, and a process runs it on the images it
  reads. A process whose result depends on the other images throughout, which no parameters can
  stand in for, declares `settles_images = false` (`lrgb_combination`): `Process::settle` leaves
  its parameters as they are, `Document::apply` runs the step with the images, the step has no
  recipe (the history keeps its result), its parameters keep the names (a replay or a process
  icon reads the images of those names again), and the program previews it with the open images
  as they are when the preview is asked for. The processes of a mosaic (see Mosaics) read a list
  of images, one name per line (`TextParameter::names_images`), of any size
  (`images_of_any_size`: `check_images` leaves sizes alone), and their headers as well
  (`needs_solution`: the context's `headers` gives each named image's keywords and size, and the
  process refuses an image without an astrometric solution, which the generic tests therefore
  leave out; `tests/sky_mosaic_test.cpp` runs their checks on solved images). A process that
  names in `applies_to_named_images` a parameter that lists images can be applied to each of them
  in turn: the program's process window offers "Apply to All" with the parameter's label.
- **Settled curves.** A process that reads files by the identifiers its parameters or the
  header of the image give, and whose step can be computed again or which can be an adjustment
  layer, declares `ProcessDeclaration::settle_files`: given the parameters and the metadata of
  the image acted on, it returns the parameters with what they read kept in a text parameter
  marked `TextParameter::settled`. `Document::apply`, `add_adjustment_layer` and
  `set_adjustment_parameters` settle every step and layer before they keep it, so that a render
  with or without the render cache, undo and redo, a copy of the document, a recomputed history
  step and a replay give the same pixels whatever the files come to hold; a call without a
  document (the command line, Python's `apply`, the process functions) reads the files at the
  call. Dual-Band Separation and Broadband Star Colour are such processes: they keep the imported
  curves they use (`kept_curves`, `engine/src/processes/kept_curves.h`), each as the whole
  curve, since the numbers derived from them (the mixing matrix, the colours of the stars)
  change with other parameters and with the image; the curves that come with Starbench, fixed
  within a version, are kept by their identifier alone. A curve that Broadband Star Colour reads
  by a header keyword (the camera and white reference a colour calibration left, `CALRED` and
  the others) is kept for that keyword and its text, and stands while the header still names it
  so. The folder of imported curves is not watched: a kept curve stays until the user takes the
  imported one in its place. The form shows no row for a settled text and keeps the value it is
  given; a process icon keeps the identifiers only (`docs/formats/process-icon.md`). The colour
  calibration and Continuum Subtraction read curves only to settle numbers (the factors, the
  share of the line) before the step is kept, so their steps need no kept curves. Their choices
  take the name of an imported curve that is not available now all the same
  (`keepable_curve_choice`), so that a settled step that still names a curve removed since reads
  and replays; their checks refuse such a name while the curves would be read (a fit of the
  factors, the share of the line from the curves; `unavailable_curve`), with what to do.
  Settings from before `kept_curves` existed read the folder when they run, as they did, and a
  document keeps the curves of the step it makes from them.
- **Processes** (`Process`) carry their declaration, an optional check of conditions that involve
  several parameters (it returns a message for the user; `check_problem` gives the same message
  with the parameter and byte offset of a mistake in a text, where the process knows one, as
  `pixel_math` does), an optional check of the parameters
  against the size of an image (`check_for`, which crop uses for its rectangle; by default every
  size is accepted), and `apply`, which replaces the image with the result and refuses an image that
  the parameters do not fit with the message of `check_for`. A process computes the result from the
  unchanged input into a new image, which is moved into place only when it is complete, so a failed
  or cancelled process leaves the image as it was; a process may change the image size unless its
  declaration says otherwise. The cancellation flag is checked once more just before the result is
  moved into place, so a cancellation requested during any progress report but the last (fraction 1,
  which follows the move) leaves the image as it was. Failures are reported as `ProcessError`,
  cancellation as `ProcessCancelled`.
- **The execution context** (`ExecutionContext`) gives `apply` a progress callback (fraction 0 to
  1, called on the calling thread only), a cancellation flag that long loops poll, and a thread
  limit (0 means one thread per core). The engine's parallel loop over index ranges honours all
  three. Results never depend on the number of threads: blocks are split by size, not by thread.
  A part of a context (`ExecutionContext::part`) maps its progress into a sub-range, so that a
  process working in several passes reports progress from 0 to 1 once. The context also names
  the GPU device to use, if any (`ExecutionContext::gpu`); parts keep it.

<!-- MOVED FROM docs/architecture.md 327-329 -->

- **The process list** is one explicit list in `engine/src/processes/registry.cpp`, with lookup by
  identifier (`all_processes`, `find_process`). Processes do not register themselves through static
  initialisers, which the linker drops from static libraries.

<!-- MOVED FROM docs/architecture.md 1430-1436 -->

- **The command line** is generated from the declarations: `starbench-cli processes` lists them,
  `starbench-cli describe <process>` prints the description and every parameter, under the
  title of its group where the process has groups, and
  `starbench-cli apply <process> <input> <output> --<parameter> <value>...` applies one, with the
  parameter identifier written with `-` instead of `_` (`--black-point 0.01`), and `--device`
  chooses the CPU or a GPU device. The command-line program contains no code for a particular
  process.
