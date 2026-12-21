<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Removed part

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## External tools

<!-- MOVED FROM docs/architecture.md 11137-11157 -->

**The part taken out.** A process can say that it takes a part out of the image
(`Process::takes_out`, which names the part for given parameters): the star removals name "Stars"
while their result is the starless image. `removed_part` (`starbench/removed_part.h`) computes that
part from the image before and after the process, to be added (before minus after, at least 0) or to
be screened (the difference divided by one minus the sample after, at most 1), so that the blend
modes Add or Screen put it back. In the program the process window of such a process has a row named
after the part, with "Not kept", "As a layer above, added", "As a layer above, screened", "As a
separate image, added" and "As a separate image, screened"; a new window stands at "As a layer
above, screened" (`standard_removed_part`), and an icon with the defaults of the process keeps the
part the same way. Kept as a layer, the part becomes a
pixel layer directly above the layer the process acted on, in the run of the step itself, so the
program is run once; the history gets the step of the process, the new layer and its blend mode, and
the layer the process acted on stays the active one. Kept as a separate image, the part is computed
in the same run and handed to the main window (`ImageSession::part_taken_out`), which opens it as a
new unsaved image named after the image and the part ("M42_stars", its history starting with "Copy
of the stars of M42"), as the commands on channels open theirs (`MainWindow::open_made_image`); the
image the process acted on gets the step of the process only and stays the active image. The row is
off while the result is not the image without the part (a star removal asked for the stars alone)
and while the process would act on a mask. A part kept as a separate image goes back onto the
image without it through Layer › New Layer from Another Image, with the blend mode of its form
set in the layers panel (Add for added, Screen for screened).

## Edge cases

## Accuracy

## Sources
