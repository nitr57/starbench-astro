<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Linear Fit

This page holds text moved from the former documentation and is not rewritten yet.

`linear_fit` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1742-1752 -->

Process › Colour › Linear Fit matches the levels of a linear image to those of another open image of
the same field, registered onto it: the stack of a second night with a brighter sky before the two
are integrated together, or a separate luminance stack before LRGB Combination. Choose the Reference
image in the window's list of open images; each channel is fitted to the same channel of the
reference with a straight line, y = a + b x, which pairs of pixels far from it (a comet that moved
between the sessions, hot pixels) hardly move, and the console shows the line of each channel. Only
pixels between Low limit and High limit in both images count, so black borders and saturated stars
stay out. Fit to can also name a channel of the colour image itself, to which its other channels are
fitted; a grey image is fitted to the luminance of a colour reference. Clip to 0..1 clips the
result. The history keeps the fitted lines, so undo, redo and the steps opened again do not need the
reference; a process icon keeps the reference's name and fits again to the open image of that name.

## Parameters

<!-- BEGIN GENERATED PARAMETERS linear_fit -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Fit to | `fit_to` | | one of `reference_image`, `red`, `green`, `blue` | `reference_image` | | Whose levels the image takes: those of a second image, or those of one channel of this colour image.<br>`reference_image` (Reference image): Each channel follows the same channel of Reference image.<br>`red` (Own red channel): Green and blue follow red; red is left unchanged.<br>`green` (Own green channel): Red and blue follow green; green is left unchanged.<br>`blue` (Own blue channel): Red and green follow blue; blue is left unchanged. |
| Reference image | `reference` | | text of at most 1024 bytes: the name of an image | empty | `fit_to` is `reference_image` | The image to match: in the program the name of an open image, on the command line the path of a file. It must have the width and height of the image. A colour image needs a colour reference; a grey image takes a grey one, or a colour one whose luminance is used.<br>Examples: `Ha` |
| Low limit | `low_limit` | | real number from 0 to 1 | `0` | | Pairs in which either sample is at or under this value are left out of the fit: zero borders after registration, or pixels without signal. From 0 to 1; the default 0 leaves out exact zeros only. |
| High limit | `high_limit` | | real number from 0 to 1 | `0.92` | | Pairs in which either sample is at or over this value are left out of the fit, so that clipped stars do not bend the line. From 0 to 1, and above Low limit; 0.92 by default. Lower it, to 0.8 for instance, when many large stars reach high values. |
| Clip to 0..1 | `clip` | | `true` or `false` | `false` | | Off (the default), results below 0 or above 1 are kept, so that nothing is lost. On, they are cut to 0 and 1, for programs that hold no other values. |
| Functions | `functions` | Recorded Lines | one of `fit`, `given` | `fit` | | Fit computes the lines from the images, as Fit to says. Given takes them from Given functions and opens no other image; the history stores every fit in this form.<br>`fit` (Fit): Computes one line per channel from the pairs of samples.<br>`given` (Given): Uses the lines in Given functions; no reference is needed. |
| Given functions | `given_functions` | Recorded Lines | text of at most 4000 bytes | `0, 1` | `functions` is `given` | One line per channel, written a, b for y = a + b x, with the channels in their order (red; green; blue) separated by semicolons, for example -0.001, 1.25; 0, 1.1; 0.0005, 1.4. A single line is used for every channel.<br>Examples: `0.002, 2.9`; `-0.0005, 0.8` |

<!-- END GENERATED PARAMETERS linear_fit -->

## Method

<!-- MOVED FROM docs/architecture.md 1079-1080 -->

  - `linear_fit` estimates gain and offset per channel using least absolute deviations
    on registered data. See “Linear fit” below.

<!-- MOVED FROM docs/architecture.md 6657-6728 -->

`linear_fit` (`starbench/reference_fit.h`, `engine/src/processes/linear_fit.cpp`) models a
change of exposure, filter or sky between registered linear images by a gain and offset. Each
channel x of the image is paired with the same channel y of the reference, a straight line
y = a + b x is fitted to the pairs, and every sample v becomes float(double(v) b + a). Uses:
narrowband masters brought to the levels of one of them before they are combined, the channels
of a colour stack to the least noisy one, the panels of a mosaic in their overlap.

- **The line** has the least mean absolute deviation (1/n) Σ |y_i - a - b x_i| (the L1 line;
  P. Bloomfield and W. L. Steiger, "Least Absolute Deviations: Theory, Applications, and
  Algorithms", Birkhäuser, 1983), which pairs far from it pull much less than they pull the
  least-squares line. It is found as in W. H. Press, S. A. Teukolsky, W. T. Vetterling and
  B. P. Flannery, "Numerical Recipes", 3rd ed., Cambridge University Press, 2007, section 15.7:
  for a slope b the best offset is the median of y_i - b x_i, and the L1 slope is the root of
  f(b) = Σ x_i sgn(y_i - a(b) - b x_i). The search starts at the least-squares line with the
  standard error s_b of its slope, steps 3 s_b where f points and grows each step by 1.6 until f
  changes sign (at most 200 steps), and bisects the bracket down to 0.001 s_b (the book stops at
  0.01 s_b), or until its midpoint is one of its ends in double precision; the slope is the
  midpoint of the last bracket and the offset the median at it. A pure line (s_b = 0) is its own
  least-squares line. Every pair takes part; nothing is sampled. The medians are exact (radix
  selection over the residuals in double precision, `engine/src/radix_selection.h`, shared with
  the statistics) and the sums are added per block of 2^16 samples and then in block order, so
  the line is the same with any number of threads.
- **Which pairs.** A pair is fitted when both its samples lie strictly between Low limit
  (default 0) and High limit (default 0.92), each rounded to the nearest float, so that a sample
  that shows the value of a limit counts as at the limit; NaN and infinities never lie between
  them. Pure black (borders of a registered frame) and saturated stars thus stay out. At least
  three pairs are needed, and the image's samples among them must not all be the same.
- **What it is fitted to** (`fit_to`): the reference image, named by `reference`, with as many
  channels as the image, each channel to its own; a grey image to the linear luminance
  0.2126 R + 0.7152 G + 0.0722 B of a colour reference; or one channel of the image itself (red,
  green or blue), to which the other channels are fitted and which stays as it is (a grey image
  stays as it is). A colour image is not fitted to a grey reference, which would give all its
  channels the same levels: the message says to split it first, or to fit it to one of its own
  channels. The images must have the same size.
- **The result.** Nothing is clipped unless `clip` is on, which clips to 0..1; NaN stays NaN and
  infinities follow the line. A line 0 + 1 x copies the channel bit for bit. The process
  reports, as messages, what it was fitted to and the line of each channel with its mean
  absolute deviation, the number of pairs and their share of the pixels, and a warning for a
  slope at or below 0 (images that do not show the same field); as findings a
  `LinearFitResult` with the lines, the least-squares lines they started from and the counts.
- **Settled lines.** `functions` is `fit` or `given`; `given_functions` holds the lines as
  "a, b; a, b; a, b" (one line alone applies to every channel), each number with the fewest
  digits that read back as the same double. A document settles a fit into given lines
  (`Process::settle`), so its history needs the reference no more; a process icon keeps
  `fit` with the reference's name and the limits, and fits again to the open image of that name
  where it is applied.
- **Where it runs.** The program reads the reference among the open images by its name
  (`ImageSession::set_image_source`, the same name first, else without regard to case; read on
  the GUI thread when the step starts, so the step uses the reference as it is then) and
  refuses a step whose reference is not chosen or not open. The process window chooses the
  reference in a list of the open images (`ParameterForm::set_image_names`) and has no preview
  switch; what the process reports goes to the console as information. The tool panel lists it
  in the group Colour, first: it matches channels and images before the colour is calibrated.
  The MCP tool `apply_process` reads an open image by its name as well, refuses a name no open
  image has before the step starts (naming the parameter and `list_images`), and returns the
  lines (`found`). `starbench-cli apply linear_fit <input> <output> --reference <file>` reads the
  file and writes the lines to the error stream; Python has `starbench.fit_to_reference(image,
  reference)`, which takes the reference as an image (or `"red"`, `"green"`, `"blue"`), fits,
  applies unless `apply=False`, and returns the lines and the settled parameters, while
  `starbench.linear_fit` applies given lines.
- **GPU.** The fit runs on the CPU; the line is applied by `channel_scale.comp` in its
  factor-and-offset form, bit for bit (tolerance 0). Clipping follows on the host. There is no
  fast variant.
- **Tests** (`tests/linear_fit_test.cpp`, `python/tests/test_linear_fit.py`,
  `cli.apply_linear_fit*`): synthetic fields with known lines and noise in the reference only
  (noise in the image would flatten any fit of y on x), from which the lines come back within
  2e-4 of the slope and 1e-5 of the offset; a reference with stars of another filter on 3 % of
  the pixels and a satellite trail, which moves the L1 slope by about 1e-4 of itself and the
  least-squares slope by about 2 %; the limits at and next to their values; the refusals; given
  lines with special values; the same line with 1 thread and with all; progress and
  cancellation; the history, replay and the adjustment layer that is refused; the GPU result
  bit for bit.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU linear_fit -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU linear_fit -->

## From the command line and Python

## Sources

## See also
