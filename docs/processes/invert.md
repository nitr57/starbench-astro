<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Invert

This page holds text moved from the former documentation and is not rewritten yet.

`invert` · Menu: Tone · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 648-694 segment 4 -->

Invert, also
in the Tone group, turns the image into its negative (every value v becomes 1 - v), to look for
faint structure dark on a light ground in a stretched mono image or to invert a mask (with Layer
› Edit Mask); it has nothing to set, so Ctrl+I, its entry in the Process menu and the tool
panel apply it at once to the active image as a step you can undo, with no window.

## Parameters

<!-- BEGIN GENERATED PARAMETERS invert -->

This process has no parameters.

<!-- END GENERATED PARAMETERS invert -->

## Method

<!-- MOVED FROM docs/architecture.md 1071-1078 -->

  - `invert`: every sample v of every channel becomes 1 - v, computed in double precision and
    rounded once, so that it is exact for v from 0.5 to 2 and for the multiples of 2^-24 from 0
    to 1, where inverting twice gives v back bit for bit (-0 comes back as +0); values from 0 to
    0.5 come back within 2^-25. Nothing is clipped, NaN stays NaN and an infinity turns its
    sign. No parameters; pointwise; not linear (its samples fall where the light rises, and the
    command line drops a display function of the input). Its GPU implementation is
    `channel_scale.comp` with the factor -1 and the offset 1, bit for bit; it has no fast
    variant, since the fast kernel keeps infinities as they are.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU invert -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

<!-- END GENERATED GPU invert -->

## From the command line and Python

## Sources

## See also
