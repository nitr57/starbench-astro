<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Pixel Math

This page holds text moved from the former documentation and is not rewritten yet.

`pixel_math` · Menu: Mathematics · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 648-694 segment 5 -->

Pixel math
expressions are typed into a field that checks them when you pause, underlines a mistake where
it is and says what is wrong; Examples and Reference list what the language offers.
An expression can read other open images of the same size by name: `image("Ha")` is the sample
of the image Ha at the same pixel, `image("Ha", r)` its red channel, and `median(image("Ha"))`
its median. A grey image gives its one channel to every channel of a colour result. The
Reference list starts with the open images of the target's size; a double click writes the name
correctly quoted (a quotation mark in a name is doubled). With Result set to "Make a new image"
the target stays as it is and the result opens as a new image, whose channels the expression
says: `by_channel(image("Ha"), (image("Ha") + image("OIII")) / 2, image("OIII"))` makes a colour
palette from two grey images. The history keeps what such a step made, and a process icon reads
the images open under the names it holds; an expression that reads another image cannot be an
adjustment layer. Pixel Math clips nothing: when the expression gives samples above 1 or below 0,
the line of the step says how many, with the highest and lowest (counted over the whole image,
before a selection or mask), and how to keep the result within 0 to 1 (`clamp(..., 0, 1)`, or a
factor to scale by); infinite samples and samples without a value that the expression made, such
as by a division by 0, it counts apart.

## Parameters

<!-- BEGIN GENERATED PARAMETERS pixel_math -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Expression | `expression` | text of at most 4000 bytes | `v` | The formula for every sample, such as max(0, v - 0.01) \* 1.2. v is the sample being computed and image("name") the sample of another image; the description lists the other names and the functions. The default, v, leaves the image as it is.<br>Examples: `max(0, v - 0.01) * 1.2`; `v / highest(v)`; `clamp(v, 0, 1)`; `asinh(50 * v) / asinh(50)`; `by_channel(image("Ha"), (image("Ha") + image("OIII")) / 2, image("OIII"))`; `by_channel(mix(image("Ha"), image("SII"), image("Ha")), mix(image("OIII"), image("Ha"), image("Ha")), image("OIII"))`; `1 - (1 - v) * (1 - image("Stars"))`; `max(0, v - 0.5 * (image("Red") - median(image("Red"))))`; `max(v, image("Other"))` |

<!-- END GENERATED PARAMETERS pixel_math -->

## Method

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 1081-1099 -->

  - `pixel_math`: computes every sample from an expression in Starbench's own small language
    (`processes/pixel_math_language.h`: grammar, functions, NaN rules). The text is tokenized and
    parsed by recursive descent into a syntax tree stored in post-order, checked with the position
    of every mistake, and compiled per channel into a register program over rows of 512 doubles,
    with constant parts folded; statistics of the input enter as constants. Arithmetic is in
    double precision, rounded once to float. `image("name")` reads another image of the same
    size; see "Pixel Math with other images". Nothing is clipped; each block of the loop counts
    the samples it writes outside 0 to 1, with the extremes, and the infinite samples and samples
    without a value where every sample the program names at that pixel had a value (a division
    by 0; a sample named in a branch of if() that the pixel does not take counts too), and the
    counts are added under a lock, so they do not depend on the threads; a context without
    cautions, messages or findings counts nothing. The counts are the expression's over the whole
    image: the document mixes a selection or a layer mask in afterwards. Where there
    are any, the step reports a caution for each kind (with the pointer to `clamp(..., 0, 1)` and
    a factor to scale by, or to `if(finite(...), ..., 0)`) and the counts as findings
    (`SampleRangeFindings`, kind `computed`, `starbench/sample_range.h`); so do a new image and
    an adjustment layer of Pixel Math, which the window shows in its message line and the MCP
    tools add_adjustment_layer and change_layer return (a render tags findings with their layer,
    `LayerFindings`, so that a change returns those of the layer changed). No pixel changes.

## Pixel Math with other images

<!-- MOVED FROM docs/architecture.md 7842-7959 -->

The expression of `pixel_math` reads other images by name, besides the image it acts on. The
process is in `engine/src/processes/pixel_math.cpp`, the language in
`processes/pixel_math_language.{h,cpp}`, and the public part (the new image and its checks) in
`starbench/pixel_math_images.h`.

**Syntax.** `image("Ha")` is the sample of the image named Ha at the same pixel, `image("Ha", r)`
(or `g`, `b`) one channel of a colour image. The name is written in double quotation marks, a
quotation mark in it doubled (`image("say ""hi"" [2]")`); every other character, brackets,
commas and backslashes included, stands for itself, since names on the command line are paths
(with backslashes on Windows). A name cannot be empty or hold a line break. The statistics
functions take a reference as their argument: `median(image("Ha"))`, `mad(image("Ha", r))`; a
reference without a channel gives the statistics of the channel being computed, by the channel
rule below. Coordinates (`x`, `y`, `width`, `height`) are those of the image acted on, which all
other images must match in width and height. A quoted text anywhere else, and `Image(...)`, are
mistakes with their position. `pixel_math_image_reference(name)` writes the reference for a
name, as the editor's list inserts it.

**The channel rule.** For a result of N channels, computed from an image of M channels:
- `v` is the same channel of the image acted on where M = N, its one channel where M = 1 (a grey
  image into a colour result), and otherwise a mistake that asks for `r`, `g` or `b`.
- `image("X")` without a channel is the same channel of X where X has N channels, its one channel
  where X is grey, and otherwise a mistake that names X and asks for a channel
  (`image("X", r)`); a colour image is not made into a luminance, which would assume an encoding
  that the samples do not say.
- `image("X", r)` needs a colour image with three channels.

This is the rule of layers made from an image: the same channels as they are, one channel into
every channel.

**Resolving the names.** Before anything is computed: each name is read through
`ExecutionContext::images`; one that the context does not give is refused with "Pixel Math:
there is no image NAME to read."; then `Process::check_images` checks width and height ("Pixel
Math: the image NAME is W x H pixels, and the image it acts on W x H. The images must have the
same size: register them onto each other first, and crop them alike.") and the channel rule
(`check_read_image`, with the position of the reference). A context without images refuses
the settings as for every process that reads other images. The image acted on may be named
too: the context then gives it as it was before the step (in the program, the render of its
document; in a document with several layers this is the composite, while `v` is the target
layer), and the window notes it.

**History and icons.** `pixel_math` declares `uses_images` with `settles_images = false`, as
`lrgb_combination` does: a step's parameters keep the expression with the names, the history
keeps its result (undo and redo do not read the images again, and the step is not recomputed
when the other image changes afterwards), and a replay or a process icon reads the images open
under those names when it runs. The Result choice is not part of the parameters, so an icon
keeps the expression only.

**Adjustment layers.** `ProcessDeclaration::layer_without_images` lets a process that reads other
images be an adjustment layer with parameters that read none: Pixel Math stays an adjustment
layer for expressions without `image(...)`, and `Document::add_adjustment_layer` and
`set_adjustment_parameters` refuse an expression that names one, since a layer is computed at
every change and the other image may change or be closed. The program's
`suits_adjustment_layer` follows the flag, `ImageSession::add_adjustment_layer` refuses such
parameters, and a window bound to the layer shows the refusal in its problem line.

**Pointwise.** `pixel_math` declares `pointwise`, with `ProcessDeclaration::measures_image_with`
for the expressions that are not: any of `x`, `y`, `width`, `height`, a statistics function, or
`image(...)` (`Expression::measures_image`). `pointwise_with` is false for them, so a preview on
a region (the quick pass) takes only expressions of the samples of the same pixel. A reference
reads another image at the same pixel, which a region of the target does not hold, and
statistics of a reference measure the whole other image; such expressions get the full preview,
which reads the open images as they are when it is asked for.

**New images.** `pixel_math_new_image(image, parameters, context)` computes the expression on
the image without changing it and returns a new image of its width and height. Its channels
(`pixel_math_new_image_channels`): the number of values of `by_channel` where the expression
has it (one makes a grey image, three a colour image); otherwise the most channels among the
image acted on and the images read without a channel. So a grey target with
`by_channel(image("Ha"), image("OIII"), image("OIII"))` gives a colour image, and a grey target
with `v + image("RGB")` a colour image whose `v` is the grey channel everywhere. The new image
has the metadata of the image acted on, without its colour profile when the channels differ.
`pixel_math_new_image_problem` says why it cannot be made, for the window.

**The program.** The Result choice above the settings offers "Change the target image" and
"Make a new image" (as Dual-Band Separation, with a target). With the latter Apply asks
`ChannelCommands::make_pixel_math_image` to compute on the pool from the target's render and the
renders of the images named, the target's header taken over, and open the result as
"<target>_pixel_math", its history starting with "Copy of the Pixel Math result of <target>";
the target and its history stay as they are. The expression editor's list has a group "Open
images of this size" at its top: the open images of the target's width and height, by name,
each written as `pixel_math_image_reference` writes it, with "grey", "colour" or the number of
channels, and the target itself marked; a double click writes the reference at the cursor as it
is. `MainWindow::notify_open_images_changed` tells the windows when an image opens, closes, is
renamed or its history moves: the list, the problem line (a name that is not open, an open image
of another size, the channel rule) and a preview that reads other images follow.

**Examples.** The Examples menu names each example by what it does
(`TextParameter::example_labels`), its text in the tooltip: a two-colour palette from two grey
images, a three-colour palette whose mix follows the brightness of one of them, the stars of
another image screened back onto a starless one, a continuum image subtracted with a factor,
and the larger of two images. They use placeholder names (Ha, OIII, SII, Stars, Red, Other),
not the open images: the examples are part of the declaration, shared with the command line,
Python and MCP, and which open image plays which part is not something the program can tell;
the list of open images is beside them to replace a name.

**Command line, Python, MCP.** `starbench-cli apply pixel_math` reads the files the names are
paths of, as `linear_fit` reads its reference, with the same messages; nothing was added for it.
Python has `starbench.pixel_math_images(image, expression, images, new_image=False)`, images a
dict from name to image; it returns a new image and leaves the one given as it is.
`starbench.pixel_math` (the generated function) has no other images and refuses an expression
that names one. MCP's `apply_process` reads the open images an expression names, and refuses a
name that is not open as for the other processes that read images.

**Tests.** `tests/pixel_math_images_test.cpp`: the names and their quoting (a quotation mark and
brackets), mistakes with their positions; a two-image palette from synthetic one-channel images
equal bit for bit to the mix computed by hand; a grey image in every channel, in place and as a
new image, special values copied as they are; channel references; statistics of a reference;
the messages for an unknown name, another size, the channel rule and no images, and the image
itself read as it was; a document step that keeps the names, undo and redo after the other image
changed, and a replay on other images of the same names; the adjustment layer allowed without
references and refused with them; `pointwise_with` for expressions with and without position,
statistics and references; the examples parse and are named. `app/tests/pixel_math_window_test.cpp`:
the editor's list (sizes, order, quoting, a double click), a name that is not open, is renamed,
closed or changes size while the window is open, the note for the target itself, the preview and
the step with another image, the adjustment layer, and a new image that leaves the target and its
history untouched. `app/tests/mcp_tools_test.cpp`, `python/tests/test_channels.py` and the
command-line tests `apply_pixel_math_images`, `_missing_image` and `_other_size` cover the other
ways in.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU pixel_math -->

The process runs on the CPU only.

<!-- END GENERATED GPU pixel_math -->

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 7961-7971 -->

**Sources.** Read for the syntax of other images, their channels, new images and other sizes:
- Siril (free-astro team, GPL-3.0, https://siril.org): the documentation of the command `pm`,
  [Siril Pixel Math](https://siril.readthedocs.io/en/latest/processing/pixelmath.html)
  and `src/pixelMath/pixel_math_runner.c` (https://gitlab.com/free-astro/siril).
- Seti Astro Suite Pro (Seti Astro, GPL-3.0, https://github.com/setiastro/setiastrosuitepro):
  `pixelmath.py` and `docs/pixel_math.html`.
- PixInsight: J. Conejero, "New version of the PixelMath tool (PixelMath module 1.8.0)", forum
  post, 21 January 2021,
  https://pixinsight.com/forum/index.php?threads/new-version-of-the-pixelmath-tool-pixelmath-module-1-8-0.15964/

No code was taken from any of them; the syntax and the rules above are Starbench's own.

## See also
