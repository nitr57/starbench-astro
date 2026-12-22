<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Linear Fit

`linear_fit` · Menu: Colour · Linear data: yes · GPU: bit-equal

Linear Fit brings an image to the levels of another image of the same field, or the channels of a
colour image to the levels of one of them. Each channel gets one factor and one constant, so that
the same star and the same sky have the same values in both.

## When to use it

- You have stacks of two nights, one with a brighter sky, and want to integrate them together. Fit
  one to the other first.
- A separate luminance stack should go with a colour image in
  [LRGB Combination](lrgb_combination.md). Fit it to the colour image, whose luminance is then the
  reference.
- You want to combine narrowband images that differ much in brightness, or bring the channels of a
  colour image to a common level. For a colour image, choose one of its own channels in **Fit to**.
- Both images must be linear and registered onto each other. After a stretch no straight line leads
  from one image to the other.
- To give the stars their true colours, use
  [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md). Linear Fit only
  makes levels equal; it knows nothing of the colours of stars.
- If only the sky has a colour cast, [Neutral Background](neutral_background.md) is enough.

## In the program

**Reference image** is a list of the open images. The reference has to be open, and it is read as it
is when you apply the process. There is no preview. Apply the process, look at the result, and undo
it if it does not suit. It cannot be an adjustment layer.

The console shows what the image was fitted to, and for each channel the line, how far the pixels
lie from it on average, and how many pixels were used. A slope at or below 0 gives a warning: the
images probably do not show the same field, or they are not registered.

The history keeps the lines and not the reference. Undo, redo and a repetition of the steps work
after the reference is closed. A process icon keeps the name of the reference instead and fits anew
to the open image of that name.

The section **Recorded Lines** holds what the history writes, with numbers that read back exactly.
You need it only to enter lines yourself.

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

**Reference image** or one of the image's own channels in **Fit to**: take the reference to match
two images, and an own channel to match the channels of one image. The channel you name keeps its
values, and the others follow it.

**Low limit** and **High limit** apply to both images. They decide only which pixels the line is
fitted to. The line is then applied to every pixel.

## Method

1. The reference is chosen for each channel: the same channel of the reference image, one channel of
   the image itself, or, for a grey image and a colour reference, the
   [luminance](../methods/colour-spaces.md#luminance) of the reference.

   Code: `engine/src/processes/linear_fit.cpp`, functions `fit_linear` and
   `fit_linear_to_channel`.

2. Each pixel gives a pair: its value in the image and its value in the reference. Pairs with a
   value at or beyond one of the limits are left out, so black borders and saturated stars do not
   count.

   Code: `engine/src/processes/linear_fit.cpp`, type `Pairs`, function `used`.

3. A straight line is fitted to all the pairs that are left. A few pixels far from the line, such as
   a comet that moved between the nights, hot pixels, a satellite trail or stars that are brighter
   through another filter, hardly move it.

   Code: `engine/src/processes/linear_fit.cpp`, function `fit_channel`.

4. The line is applied to every sample of the channel, and **Clip to 0..1** limits the result if it
   is on.

   Code: `engine/src/processes/linear_fit.cpp`, functions `compute` and `clip_samples`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $x_i$ | sample of the image at pixel $i$, in the channel that is fitted |
| $y_i$ | sample of the reference at the same pixel |
| $l$, $h$ | `low_limit` and `high_limit`, each rounded to a 32-bit float |
| $n$ | number of pairs used in the channel |
| $a$, $b$ | constant and factor of the line, in `given_functions` in this order |
| $D$ | mean absolute deviation of the pairs from the line |
| $v$, $v'$ | a sample of the channel before and after the process |
| $V$, $\nu$ | variance of the samples of the image without its noise; standard deviation of that noise |

A pair counts if

$$
l < x_i < h \qquad \text{and} \qquad l < y_i < h
$$

Code: `engine/src/processes/linear_fit.cpp`, type `Pairs`, function `used`.
Source: [S3] for the interval, open at both ends; [S3] and [S4] for the default of `high_limit`.

The line is the one with the smallest mean absolute deviation:

$$
D = \min_{a, b} \thinspace \frac{1}{n} \sum_i \lvert y_i - a - b x_i \rvert
$$

Code: `engine/src/processes/linear_fit.cpp`, function `fit_channel`.
Source: [S1].

How $a$ and $b$ are found [S2] is on the method page
[Robust line fit](../methods/robust-line-fit.md#of-least-absolute-deviations). All pairs enter, no
sample of them is drawn.

$$
v' = a + b v
$$

Code: `engine/src/processes/linear_fit.cpp`, function `compute`.
Starbench's derivation: the fitted line, read at $x = v$; computed in 64-bit arithmetic and rounded
once to a 32-bit float.

## Edge cases, NaN and colour

- NaN stays NaN and never enters the fit. An infinite sample does not enter it either and follows
  the line; with a slope of 0 it becomes NaN. **Clip to 0..1** turns infinities into 0 or 1.
- Values outside 0 to 1 can arise and are kept unless **Clip to 0..1** is on.
- The image and the reference must have the same width and height; otherwise the process stops and
  asks for a registration.
- Colour: a colour image needs a reference with as many channels. To a grey reference it is not
  fitted; split it into its channels, or fit it to one of its own channels. A channel in **Fit to**
  that a colour image does not have is refused.
- An own channel in **Fit to** stays as it is, apart from the clipping. A grey image has nothing to
  be fitted to then and stays as it is in the same way.
- A line with $a = 0$ and $b = 1$ copies the channel bit for bit.
- The process stops if fewer than three pairs lie within the limits, or if all of them have the same
  value in the image. An image in data numbers far above 1 is such a case; scale it to the range 0
  to 1 first. It also stops if the search for the line does not end, and asks you to check the
  registration.
- Noise in the image that is fitted flattens the slope, by the factor $V / (V + \nu^2)$: the more,
  the larger the noise is against the differences in brightness. This is a relation for the reader,
  which the process neither computes nor corrects; the comment at the head of
  `tests/linear_fit_test.cpp` gives it. The tests have noise in the reference, and there the line is
  found (see Accuracy).
- Given lines: one line holds for all channels, otherwise there must be one for each channel.
- Flux calibration: the keywords of [Flux Calibration](flux_calibration.md) are removed from the
  result, since a sample unit then stands for another amount of light.

**Accuracy.** `tests/linear_fit_test.cpp` makes an image from a known line, with noise in the
reference only. The fit finds the factor within 0.1 % and the constant within $10^{-4}$. With other
stars on 3 % of the pixels and a satellite trail in the reference, the factor is still right within
0.1 %. Measured there, a factor of 2 comes out $1.5 \cdot 10^{-4}$ off, where the least-squares line is
0.031 off; the constant is $2 \cdot 10^{-5}$ off, against 0.016. These are simulations. The number of
threads does not change the line.

## GPU

<!-- BEGIN GENERATED GPU linear_fit -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU linear_fit -->

[GPU exactness](../methods/gpu-exactness.md) says when the program takes the
CPU and when the GPU device. The lines are always fitted on the CPU. The device only computes $v'$,
in 64-bit arithmetic, and the clipping follows on the CPU. `tests/linear_fit_test.cpp` compares both
results bit by bit.

## From the command line and Python

- `starbench-cli apply linear_fit input.xisf output.xisf --reference reference.xisf`; the lines go
  to the error stream. See [Command line](../cli.md).
- `starbench.fit_to_reference(image, reference)` fits and changes the image in place, and returns
  the lines and the parameters that repeat the step. `reference` is an image or `"red"`, `"green"`
  or `"blue"`. With `apply=False` it only fits.
- `starbench.linear_fit(image, functions="given", given_functions="-0.001, 1.25")` applies lines
  that are known. See [Python](../python.md).

## Sources

- [S1] P. Bloomfield and W. L. Steiger, "Least Absolute Deviations: Theory, Applications, and
  Algorithms", Birkhäuser, 1983. Used for: the line of least absolute deviations.
- [S2] W. H. Press, S. A. Teukolsky, W. T. Vetterling and B. P. Flannery, "Numerical Recipes", 3rd
  ed., Cambridge University Press, 2007, section 15.7. Used for: the way the line is found; the
  method only, none of its code. Starbench narrows the slope down ten times further than the book.
- [S3] J. Conejero (Pleiades Astrophoto), "New Tool: LinearFit", PixInsight Forum, 10 September
  2010, <https://pixinsight.com/forum/index.php?threads/new-tool-linearfit.2236/>. Used for: the
  limits, open at both ends, and the upper limit of 0.92. It also describes the line of least mean
  absolute deviation.
- [S4] Team free-astro, Siril documentation, "Linear Match",
  <https://siril.readthedocs.io/en/stable/processing/lmatch.html>. Used for: the upper limit of 0.92
  as the default.

## See also

- [Robust line fit](../methods/robust-line-fit.md), how the line is found
- [LRGB Combination](lrgb_combination.md), which can follow the fit of a luminance
- [Colour Balance](colour_balance.md), to set the factors of the channels yourself
- [Neutral Background](neutral_background.md), to make only the sky neutral
