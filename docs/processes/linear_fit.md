<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Linear Fit

This page is not written yet.

`linear_fit` · Menu: Colour · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU linear_fit -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU linear_fit -->

## From the command line and Python

## Sources

## See also
