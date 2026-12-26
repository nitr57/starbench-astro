<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Concepts

This page explains what a process changes when you press Apply. The target line at the bottom of
each process window (Process menu) says it in words.

## Which image

A process window follows the active image. The line reads "Target: *image*", with "follows the
active image" beside it. The pin at the end of the line keeps the window on that image,
whichever image is active: "Target: *image* · pinned". Release the pin, or close the image,
and the window follows the active image again. Dropping a process onto an image opens its
window pinned to that image. The window of an adjustment layer is bound to its layer instead.

With no image open the line reads "Target: no image is open" and Apply is disabled. The
exception is a new image made from chosen images, by [LRGB Combination](../processes/lrgb_combination.md)
or [Join Fields](../processes/field_join.md).

## Which layer

A pinned window still acts on the layer chosen in that image's Layers panel. For a process that
keeps the size of the image and changes its pixels:

- A layer is selected: the process acts on its pixels.
- A layer mask is selected: it acts on the mask.
- An adjustment layer is selected: it acts on the next pixel layer below, since an adjustment
  layer has no pixels of its own.
- A group is selected: it acts on the next pixel layer below the group's row, which is the top
  pixel layer in the group, or the one below the group if the group holds none.

If there is no pixel layer below, the step is refused. Choose a pixel layer in the Layers panel.

Other kinds of process do not follow this:

- [Star Selection](../processes/star_selection.md) and
  [Range Selection](../processes/brightness_selection.md) read the image as its layers show it
  together.
- [Crop](../processes/crop.md), [Rotate](../processes/rotate.md),
  [Resample](../processes/resample.md),
  [Reproject to Sky Grid](../processes/sky_grid_reprojection.md) and
  [Join Fields](../processes/field_join.md) change the size. Changing the image, they act on
  every layer, mask and the selection.
- [Convert to sRGB](../processes/convert_to_srgb.md) acts on the pixels of every layer, whichever is
  selected. It is refused while a layer mask is selected.
- [Image Header](../processes/image_header.md) changes only the header, of the image as a whole.

## All layers

In an image with more than one pixel layer, the target line has a chooser: the active layer, or
"All layers". With all layers, the process is applied to the pixels of every pixel layer, hidden
ones included, from the bottom up, as one step of the history. Adjustment layers are skipped and
masks are not changed. A selection limits each layer alike, and a process that measures the image
measures each layer by itself. If one layer fails or you cancel, nothing changes.

For Convert to sRGB the chooser always says all layers, and the selection does not limit it. The chooser
cannot be set to all layers for processes that make a selection, change only the header or change the size
(the last act on everything already), while Edit Mask is selected, or
while the result makes a new image. It goes back to the active layer when the window moves to
another image or all layers is no longer offered.

## Selection

While a selection is switched on:

- A process that keeps the size and changes the image changes the selected pixels only, and the
  target line says "through the selection".
- Crop, Rotate, Resample, Reproject to Sky Grid and Join Fields are not limited by it: the
  selection is transformed with the image.
- Image Header and Convert to sRGB are not limited by it.
- A selection process makes a new selection; "New selection" says how the two combine.
- A result opened as a new image is not limited by it.
- [Gradient Removal](../processes/gradient_removal.md) with a Background sampling other than
  Automatic uses the selection to say where it measures, and corrects the whole image.

See [Selections and tools](selections-and-tools.md).

## See also

- [Process windows](process-windows.md)
- [Layers and masks](layers-and-masks.md)
