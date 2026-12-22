<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Pixel Math

`pixel_math` · Menu: Mathematics · Linear data: either · GPU: CPU only

Pixel Math computes every sample of the image from a formula you write. The formula can use the samples
of the pixel, statistics of the image and other open images of the same size.

## When to use it

- You want to combine images, such as a palette from narrowband images, or stars that go back onto a
  starless image.
- You need a small calculation no other process offers, such as subtracting a constant or limiting the
  samples to 0 to 1.
- You have a formula from somewhere and want to try it.
- For work that has a process of its own, that process is usually the better choice, because it
  measures what it needs: [LRGB Combination](lrgb_combination.md), [Add Narrowband](add_narrowband.md),
  [Continuum Subtraction](continuum_subtraction.md), [Linear Fit](linear_fit.md) or the stretches.
- Whether the image should be linear depends on the formula. Differences and ratios of light, as in
  subtracting a continuum, need linear images; screening stars needs stretched ones. The result
  always counts as a stretched image, because a formula can change the brightness in any way.

## In the program

The field **Expression** checks the formula when you pause or leave it. It underlines a mistake where it
is and says what is wrong. Two buttons help with writing:

- **Examples** offers formulas by what they do. The names in them, such as Ha or Stars, are
  placeholders; replace them with the names of your images.
- **Reference** lists what the language offers. At its top stand the open images of the same size, each
  marked as grey, colour or by its number of channels. A double click writes the entry at the cursor,
  and names of images are quoted correctly.

**Result** says what Apply makes:

- **Change the target image** (the default) replaces the samples of the target and keeps its channels.
  The target is the active layer, or its mask while Layer › Edit Mask is chosen.
- **Make a new image** leaves the target as it is and opens the result as an image named after the
  target with `_pixel_math`. There is no preview for it. [Below](#channels) stands how many channels it
  gets.

The preview shows the part in view first if the formula uses nothing but the samples of the pixel. A
formula with a position, a size, a statistic or another image is computed on the whole image. A preview
that reads other images is computed again when one of them changes.

If the result has samples outside 0 to 1, or infinite samples or samples without a value that the
formula made, the message line of the window gives their numbers and says how to avoid them; see
[What Starbench reports](../methods/value-ranges.md#what-starbench-reports).

A formula without other images can also be an adjustment layer (Layer › New Adjustment Layer). One that
reads another image cannot, because the layer is computed anew at every change and that image may have
changed or be closed by then. The history keeps the result of such a step and does not compute it again
when the other image changes. A process icon keeps the formula but not the choice in **Result**, and
reads the images that are open under those names when it runs.

## Parameters

<!-- BEGIN GENERATED PARAMETERS pixel_math -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Expression | `expression` | text of at most 4000 bytes | `v` | The formula for every sample, such as max(0, v - 0.01) \* 1.2. v is the sample being computed and image("name") the sample of another image; the description lists the other names and the functions. The default, v, leaves the image as it is.<br>Examples: `max(0, v - 0.01) * 1.2`; `v / highest(v)`; `clamp(v, 0, 1)`; `asinh(50 * v) / asinh(50)`; `by_channel(image("Ha"), (image("Ha") + image("OIII")) / 2, image("OIII"))`; `by_channel(mix(image("Ha"), image("SII"), image("Ha")), mix(image("OIII"), image("Ha"), image("Ha")), image("OIII"))`; `1 - (1 - v) * (1 - image("Stars"))`; `max(0, v - 0.5 * (image("Red") - median(image("Red"))))`; `max(v, image("Other"))` |

<!-- END GENERATED PARAMETERS pixel_math -->

A formula holds at most 4000 bytes and 100 levels of nesting. Names are written in lower case. Numbers
have a point, not a comma, as in `0.25`, `.5` and `2.`, and may have an exponent, as in `1e-3` or
`2.5E+4`. A product always needs its operator: `2 * v`, not `2v`. Spaces, tabs and line breaks may stand
anywhere between the parts.

### Values

| Name | Meaning |
|---|---|
| `v` | the sample being computed; the formula runs for every channel |
| `r`, `g`, `b` | red, green and blue sample of the pixel; the image must have exactly 3 channels |
| `x`, `y` | column and row of the pixel, from 0 at the top left |
| `width`, `height` | size of the image in pixels |
| `pi` | 3.14159... |

### Operators

From the weakest to the strongest binding:

| Operator | Meaning |
|---|---|
| `or`, then `and`, then `not` | logic; any number other than 0 counts as true, the result is 1 or 0 |
| `<` `<=` `>` `>=` `==` `!=` | comparison: 1 if it holds, else 0; only one in a row, so `a < b < c` is a mistake |
| `+` `-` | sum and difference, from the left: `8 - 3 - 2` is 3 |
| `*` `/` | product and quotient, from the left: `8 / 4 * 2` is 4 |
| `-a` `+a` | sign |
| `^` | power, from the right: `2^3^2` is `2^9`; `-2^2` is -4; a sign may follow: `2^-1` is 0.5 |
| `( )` | parentheses: what stands in them is one value, as in `(a + b) / 2` |

After a comparison, an arithmetic operator or a sign, `not` needs parentheses: `1 - (not a)`.

### Functions

| Function | Result |
|---|---|
| `abs(a)`, `sqrt(a)`, `exp(a)` | absolute value, square root, e to the power a |
| `log(a)`, `log10(a)`, `asinh(a)` | natural logarithm, logarithm to base 10, inverse hyperbolic sine |
| `floor(a)`, `ceil(a)`, `round(a)` | rounded down, up, or to the nearest whole number (halves away from 0) |
| `pow(a, b)` | the same as `a ^ b` |
| `min(a, b, ...)`, `max(a, b, ...)` | smallest and largest of two or more values |
| `clamp(a, low, high)` | a kept within low to high |
| `mix(a, b, t)` | from a to b as t goes from 0 to 1 |
| `if(condition, a, b)` | a where the condition is true, b elsewhere |
| `finite(a)` | 1 if a has a finite value, 0 otherwise |
| `by_channel(a, b, c)` | a for the first channel, b for the second, c for the third |

`by_channel` needs one value for each channel of the result.

### Statistics

`median(v)`, `mean(v)`, `mad(v)`, `noise(v)`, `stddev(v)`, `lowest(v)` and `highest(v)` are numbers
measured once, on the whole image before the change. NaN and infinite samples do not count; for a
channel without any finite sample each of these numbers is NaN. In place of
`v` you can name `r`, `g`, `b` or another image, but not a formula. What the numbers mean is on the page
[Robust statistics](../methods/robust-statistics.md#which-measure-to-take); `mad` is the median absolute
deviation and `noise` is 1.4826 times it.

### Other images

`image("Ha")` is the sample of the image Ha at the same pixel, and `image("Ha", r)` its red one (`g`
green, `b` blue). Statistics take both: `median(image("Ha"))`, `median(image("Ha", r))`.

- The name stands in double quotation marks. A quotation mark in the name is written twice; every other
  character stands for itself. A name cannot be empty or hold a line break.
- In the program it is the name of an open image, read with all its visible layers and without the
  display stretch, as it is when the process starts.
- The image must have the width and height of the target. Register the images first and crop them alike.
- The target itself can be named. It is then read as its window shows it before the change. In an image
  with several layers that is all of them together, while `v` is the sample of the active layer. The
  window says so when a formula does this (code: `app/src/process_window.cpp`, function `reference_note`).

### Channels

- `v` and `image("Ha")` take the channel being computed. A grey image gives its one channel to every
  channel of the result.
- If the number of channels fits neither way, the process refuses and asks you to name one. It does not
  turn a colour image into a brightness by itself.
- `image("Ha", r)` needs an image with exactly 3 channels.
- A new image has as many channels as `by_channel` has values: one makes a grey image, three a colour
  image. Without `by_channel` it has the largest number among the target and the images read without a
  channel. It keeps the header of the target, and the colour profile only if the number of channels
  stays the same.

### Examples

| Task | Expression |
|---|---|
| Subtract 0.01 and brighten by a fifth | `max(0, v - 0.01) * 1.2` |
| Scale the brightest sample to 1 | `v / highest(v)` |
| Stretch with the inverse hyperbolic sine | `asinh(50 * v) / asinh(50)` |
| Replace missing and infinite samples with 0 | `if(finite(v), v, 0)` |
| Two-colour palette from two grey images, as a new image | `by_channel(image("Ha"), (image("Ha") + image("OIII")) / 2, image("OIII"))` |
| Screen stars back onto this starless image | `1 - (1 - v) * (1 - image("Stars"))` |
| Subtract half of a continuum image above its sky | `max(0, v - 0.5 * (image("Red") - median(image("Red"))))` |

## Method

1. The formula is read and checked. A mistake is reported with its place before anything is computed.

   Code: `engine/src/processes/pixel_math_language.cpp`, type `Parser`. Source: [S1].

2. The other images are fetched by name, and their sizes and channels are checked.

   Code: `engine/src/processes/pixel_math.cpp`, function `read_images`.

3. The statistics the formula asks for are measured, of the image before the change and of the others.

   Code: `engine/src/processes/pixel_math.cpp`, function `evaluate`.

4. For every channel, every pixel is computed from its own samples in 64-bit numbers. The result is
   rounded once to a 32-bit float.

   Code: `engine/src/processes/pixel_math.cpp`, function `evaluate`;
   `engine/src/processes/pixel_math_language.cpp`, function `apply_operation`.

5. The samples outside 0 to 1 are counted and reported. They are not changed.

   Code: `engine/src/processes/pixel_math.cpp`, functions `evaluate` and `reads_finite`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $E_c$ | value of `expression` for channel $c$ at a pixel, as a 64-bit number |
| $v'_c$ | sample of channel $c$ in the result |
| $\operatorname{fl}$ | rounding to the nearest 32-bit float, see [Value ranges](../methods/value-ranges.md#rounding-to-a-32-bit-float) |
| $a$, $b$, $t$ | arguments of a function |
| $l$, $h$ | arguments low and high of `clamp` |

$$
v'_c = \operatorname{fl}(E_c)
$$

Code: `engine/src/processes/pixel_math.cpp`, function `evaluate`;
`engine/src/process/float_result.h`, function `float_result`.
Starbench's choice: the code gives no reason for rounding only once, at the end.

Two functions are combinations of simpler ones:

$$
\operatorname{clamp}(a, l, h) = \min(\max(a, l), h), \qquad
\operatorname{mix}(a, b, t) = a + (b - a) \thinspace t
$$

Code: `engine/src/processes/pixel_math_language.cpp`, function `apply_operation`.
Starbench's choice: the code gives no reason.

If low is above high, `clamp` gives high. `mix` does not limit $t$; beyond 0 and 1 it goes on in a
straight line.

If the formula is only a sample, such as `v`, `image("Ha")` or `by_channel(g, r, b)`, the samples are
copied with all their bits. The sum, difference, product, quotient and square root are the correctly
rounded ones of 64-bit arithmetic. `exp`, `log`, `log10`, `asinh`, `^` and `pow` come from the C++
library of the platform, so their last bit can differ between systems.

`tests/pixel_math_test.cpp` checks that the result is the same with any number of threads.
`tests/pixel_math_images_test.cpp` compares a palette of two images bit for bit with the mix computed
by hand on the CPU.

## Edge cases, NaN and colour

- NaN: a calculation with a sample without a value has no value, also in a comparison, in `min` and
  `max`, in logic and as the condition of `if`. Exceptions:
  - `finite` gives 0 for it.
  - `if` takes only the branch the condition chooses; a missing value in the other one does not matter.
  - `^` and `pow` give 1 for the exponent 0 and for the base 1, whatever the other number is.
- No result: `0 / 0`, and `sqrt` and `log` of a negative number, give NaN. So does a negative number to
  a power that is not whole.
- Infinite values: a number other than 0 divided by 0 is infinite, and `log(0)` is minus infinity. So
  is a result too large for a 32-bit float.
- Values outside 0 to 1: nothing is clipped. Write `clamp(..., 0, 1)` around the formula to limit it, or
  multiply by a factor to keep the differences between bright samples.
- Colour, alpha and further channels: the formula runs for every channel, an alpha channel included.
  `r`, `g` and `b` need exactly 3 channels, so they cannot be used on a colour image with an alpha
  channel.
- Selection and mask: a selection mixes the result with the image before by its weight. The statistics
  and the counts of samples outside 0 to 1 are taken over the whole image all the same.

## GPU

<!-- BEGIN GENERATED GPU pixel_math -->

The process runs on the CPU only.

<!-- END GENERATED GPU pixel_math -->

There is one computation, on the CPU, whichever device is chosen; see
[GPU exactness](../methods/gpu-exactness.md).

This is on purpose. `exp`, `log`, `log10`, `asinh` and `pow` round differently from library to library,
and a formula can enlarge such a difference without limit: with `exp(1000 * v)`, with a division by
almost 0, or with a comparison that tips over. So no bound for the difference would hold for all
formulas. The analysis stands at the top of `engine/src/processes/pixel_math.cpp`.

## From the command line and Python

- `starbench-cli apply pixel_math input.xisf output.xisf --expression 'clamp(v, 0, 1)'`; see
  [Command line](../cli.md). Other images are named by the paths of their files, as in
  `image("stars.xisf")`. What lies outside 0 to 1 is written to the error stream as a warning.
- `starbench.pixel_math(image, expression="clamp(v, 0, 1)")` changes the image in place; see
  [Python](../python.md). It refuses a formula that names other images.
- `starbench.pixel_math_images(image, 'v + image("Ha")', {"Ha": ha})` takes the other images as a
  dictionary. It returns a new image and leaves the one given as it is. With `new_image=True` the
  number of channels follows the formula, as with **Make a new image**.

## Sources

- [S1] N. Wirth, "Algorithms + Data Structures = Programs", Prentice-Hall 1976, chapter 5. Used for:
  reading the formula, with one function for each level of the grammar (step 1).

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

- [LRGB Combination](lrgb_combination.md), [Add Narrowband](add_narrowband.md) and
  [Continuum Subtraction](continuum_subtraction.md), for tasks that also need measuring
- [Histogram Stretch](midtone_stretch.md), to stretch a linear image
- [Value ranges](../methods/value-ranges.md)
- [Layers and masks](../user/layers-and-masks.md)
