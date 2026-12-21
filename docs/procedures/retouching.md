<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Retouching

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

<!-- MOVED FROM README.md 824-863 -->

To retouch, paint with the Brush (B) or the Eraser (X), in the tool bars or the Layer menu. The
brush paints on the active layer, or on its mask when you chose the mask in the layers panel;
the options bar says which, and holds the size, hardness, opacity and flow and the value to paint
(Ctrl+click on the image picks it; a mask takes a grey, with White and Black at a click). The
eraser hides the active layer where you paint, through its mask (added if it has none), so that
the layers below show; the bottom layer has nothing below it and cannot be erased, nor can a
layer whose mask is switched off (on the mask itself the eraser paints black). [ and ]
change the size and, with Shift, the hardness (Ö and # on a German keyboard do what the
brackets do). Alt+drag on the image changes the brush without painting: sideways its size, up
softer and down harder; use Ctrl+Alt+drag where the desktop takes Alt with the mouse for moving
windows. Escape cancels a stroke, and each stroke is a step you can undo. The Gradient
(G) paints a linear or radial gradient where you drag, on the same target, from the start value
to the end value in the options bar (white to black on a mask); Shift keeps 45° steps. Layer ›
Fill with the Brush's Paint (Shift+F) fills the layer or mask with the brush's paint, limited by
the selection.

The Clone Stamp (S) paints the active layer with pixels from another place of the image, to
cover a satellite trail, a hot pixel or a small star: Ctrl+click where the pixels are to come
from, then paint. They are copied whole, without interpolation, so their noise stays as it is.
With Aligned (the default) the source keeps its distance from the brush from stroke to stroke;
without it every stroke starts again at the source. Source "This layer" takes the layer's own
pixels, "Image" what the layers up to the active one show together, so that you can retouch on
a layer of its own. A marker shows where the pixels come from while you paint.

The Healing Brush (J) shares the source and alignment settings of the Clone Stamp. Ctrl+click a
clean patch with similar texture, then paint over the artefact with a brush a little wider than
the defect. The tint marks the stroke. When you release the button, the brush matches each
channel to the surrounding background while retaining the fine detail of the source. Undo
reverts the whole stroke.

For a small defect, choose Layer › Spot Healing Brush (Shift+J). Make the brush slightly wider
than the defect, then click once or paint along a trail. Source chooses between the active
layer and the image up to that layer. Esc cancels an unfinished stroke. The source point and
alignment of the manual Healing Brush stay as you left them.

On release the brush looks outside the repair for nearby texture and adjusts it to the local
brightness and colour. From 40 px in diameter, a strong central defect with a clear margin
can be repaired more narrowly to preserve the nebula around it. Where a broad repair crosses
a filament, matching light and dark bands on opposite sides guide the fill. Detail hidden
entirely by the defect cannot be recovered.

## Method

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

## See also
