<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Layers and masks

An image is a stack of layers, shown in the Layers panel. Processes and painting act on the active
layer. A layer can have a mask that says where it shows. The commands are in the Layer menu, in the
panel's buttons and in the right-click menu of a row.

## The Layers panel

View › Layers (Ctrl+Shift+L) shows or hides it. With more than one layer, process windows and the
image window name the layer that is acted on.

- A row is a layer or a group; click it to make it active. The eye shows or hides it. The chevron
  folds a group in the list only.
- **Blend mode** sets how the layer combines with what lies below and **Opacity** how much of it
  shows. A group has no blend mode of its own.
- **Tint** does not change the image: it sets how strongly the overlay of masks and selections
  covers the picture, in all images (see [Selections and tools](selections-and-tools.md)).
- The buttons at the bottom are New Layer, New Adjustment Layer, Layer Mask, Group, Move Up, Move
  Down and Remove. A button or menu entry that cannot act is greyed out, and its tooltip says why.
- Click a mask thumbnail to edit the mask, and elsewhere on the row to edit the pixels.
  Shift+click the thumbnail switches the mask off and on; the row then says "Mask off".
- Double-click a name, or press F2, to rename. Double-clicking an adjustment layer opens its window.
- With the list focused, Up and Down choose a row, Return opens it, and Delete or Backspace removes
  it.
- Drag rows to reorder them or to move them into a group. Drag a row onto the empty workspace to
  open a new image of that layer.

The top of the panel says how many layers there are and how much memory they take.

### Several layers at once

Ctrl+click on a row selects its layer as well, or takes it out again. Shift+click selects the rows
from the active layer to the one you click, in place of what was selected; on a mask thumbnail it
still switches the mask. With three of five layers selected, the top of the panel says "3/5". A
plain click goes back to one layer.

Duplicate, Remove, Group and Merge act on all selected layers, and one undo takes that back. Their
menu entries say how many layers they act on. Everything else acts only on the active layer, the one
with its name in bold: processes, painting, opacity, Hide Layer, moving and dragging. The frame
around a picture shows what processes act on, as with one layer.

- The copies lie together above the topmost selected layer, and they are selected then. So Ctrl+J
  followed by Ctrl+E turns copies of the background and the stars into one layer that you can write
  on, for example with Annotation, while the originals stay. For a layer with everything the image
  shows, New Pixel Layer from Image is shorter.
- Merging puts the layers into the lowest of them. They must lie directly above each other; see
  [Merge, group and clip](#merge-group-and-clip).
- Folding a group away takes the layers in it out of the selection. If the active layer was one of
  them, the group is active and selected instead.

## Add, copy and remove layers

| Command | Key | What it does |
|---|---|---|
| New Pixel Layer from Image | Ctrl+Shift+N | a pixel layer with what the image shows |
| New Empty Pixel Layer | | a black layer; it covers what lies below until you lower its opacity or give it a mask |
| Duplicate Layer | Ctrl+J | a copy of the layer or group, or of all selected layers |
| Rename Layer… | | |
| Remove Layer, Remove Group | | removes the layer or all selected ones; a group goes with all its layers; greyed out if it would remove the last pixel layer |
| Move Layer Up, Move Layer Down | Ctrl+], Ctrl+[ | moves the layer; a group moves as a whole |
| Hide Layer, Show Layer | | the same as the eye |

**New Image from Layer** (**New Image from Group** for a group) opens a new, unsaved image. A pixel
layer gives its own pixels, without its mask, opacity and blend mode. A group gives what its layers
show on their own. An adjustment layer has no pixels of its own: flatten it first, or put it into a
group.

### A layer from another image

**New Layer from Another Image** lists the other open images. The new pixel layer holds a copy of
what the chosen image shows, its layers flattened and without the display stretch. The other image
can be closed afterwards. The layer is in Normal mode: to add stars back onto a starless image, set
**Add** on linear data and **Screen** on stretched data.

The image must fit:

- It has the same width and height.
- Where both images give a pixel scale (from a solution or the header), the scales differ by at most
  1 %. If they differ more, register the two images to each other first.
- It has the same number of channels, or is grey, or is a colour image going into a grey one, which
  then takes its luminance.

An entry that does not fit is greyed out and says why.

## Adjustment layers

An adjustment layer keeps a process and its settings instead of pixels. You can change the settings
at any time, and the pixels below stay as they are. Choose it under **New Adjustment Layer**, or
drag a process icon or a process from the tool panel onto a row of the list: the layer goes directly
above that row. A new layer starts with the defaults of its process, one of Annotation with the
settings Annotation had last. Processes that change the image size, make a selection, need other
images, use the star catalogue or run an outside program are not offered, and neither is Halo
Removal, which needs the star's position first. If a selection is active, it becomes the mask of the
new layer and is cleared, so the layer acts only there; one undo brings both back. A selection that
is switched off stays as it is. Layer › **Edit Adjustment Layer…** opens the window of the active
layer too.

The window of an adjustment layer is bound to it. It has no Apply button: changes show at once and
are kept a moment after you stop. **Flatten into the pixels** (or **Flatten into** and a layer's
name) writes the result into the pixels and closes the window. The Layer menu has **Flatten
Adjustment Layer** too.

## Merge, group and clip

| Command | Key | What it does |
|---|---|---|
| Merge Down | Ctrl+E | joins the layer with the one below; refused where the result would look different or the two cannot be joined |
| Merge 2 Layers (or more) | Ctrl+E | with several layers selected: joins them into the lowest |
| Flatten Image | Ctrl+Shift+E | keeps one pixel layer of what you see; hidden layers are dropped |
| Group Layer | Ctrl+G | puts the layer, or all selected ones, into a new group |
| Ungroup | Ctrl+Shift+G | removes the group; its opacity and mask are lost, so what the group hid or dimmed shows fully |
| New Group | | an empty group above the active layer |
| Merge Group | | joins the layers of a group into one |
| Clip to Layer Below, Release from Layer Below | Ctrl+Alt+G | the layer shows only where the layer below does |

Merging and flattening work the opacity and the mask of a layer into the pixels, where they can no
longer be edited. Merge Group keeps those of the group on the merged layer, and Merge Down those of
a base layer that a clipped layer is merged into. If the lower of two unclipped layers lets
something show through, Merge Down gives the merged layer an opacity or a mask made from both. A
mask that is switched off counts as no mask and is dropped. Merge Group and Flatten Image drop
hidden layers. Flatten Adjustment Layer can merge several layers below into one.

Merging several selected layers never takes in what lies below them. So one of them must cover what
is below it: a pixel layer with the mode Normal, full opacity and no mask. Without such a layer only
normal pixel layers can be merged, or a pixel layer with layers clipped to it. Otherwise the entry
is greyed out, and its tooltip says why. To merge them all the same, group them and use Merge Group,
which takes in what shows from below.

When several layers are copied, grouped or merged, the layers clipped to them come along. A clipped
layer that goes into a group without the layer it is clipped to is no longer clipped, so it then
acts on everything below it. So does its copy, unless all selected layers are clipped to the same
one.

Alt+click on the line between two rows clips and releases too. A group cannot be clipped. A layer
cannot be clipped to a group or at the bottom of its group. Hiding a base layer hides the layers
clipped to it.

## Blend modes

The list offers 23 modes, grouped by their effect, from Normal through darkening, lightening,
contrast and difference modes to Hue, Saturation, Colour and Luminosity. Each has a tooltip. What
each computes, and which to take when, is on [Blend modes](../methods/blend-modes.md). For mixing a
layer by mask and tone range, see [Mixing and tone range](../methods/mixing-and-tone-range.md).

## Masks

White in a mask shows the layer, black hides it, grey lets it show in part. Every layer and group
can have a mask.

| Command | What it does |
|---|---|
| Add Mask from Selection | makes the mask from the selection and clears the selection |
| Add Mask Showing All, Reset Mask to Show All | a white mask |
| Mask from Another Image | takes the grey of another open image of the same size as the mask; an existing mask is replaced |
| Invert Mask | swaps black and white |
| Remove Mask | removes it |
| Disable Mask, Enable Mask | switches its effect off and on |
| Hide Mask, Show Mask (M) | shows or hides only the coloured overlay of the mask |
| Edit Mask | makes painting and processes act on the mask |

A colour image used as a mask gives its luminance. To paint on a mask, see
[Selections and tools](selections-and-tools.md).

### Mask images

A selection can be made as a grey image of its own, worked on like any image and attached later. In
the Select Stars and Select by Range windows, **Result** is **Make a mask image** at first.
Selection › **Selection as Image** opens the current selection as an image. The new image has a name
such as "M42_star_mask", "M42_range_mask" or "M42_selection". Neither way changes the original.

To attach it, drag its name tab onto a layer row (mask) or, with Shift held, onto an image
(selection). Only the size must match. If you cropped, rotated or resampled an image after you made
its mask image, make the mask image again: a size that happens to match proves nothing.

## Drag a name tab

Drag the name tab of an image window:

- onto the picture or the free part of another window's tab strip: a new layer there, with the rules
  of New Layer from Another Image;
- the same with Shift held, onto an image of the same size: its grey (a colour image gives its
  luminance) becomes the selection, in place of the one there is;
- onto another window's name tab: matches the view (zoom and position);
- onto a layer row: a mask;
- onto the empty workspace: a copy of the image.

A refused drop says why in the status line and the console. A minimised window takes no drop.

## Move tool and layer transform

The **Move** tool (V) drags the active layer by whole pixels; Shift holds it to one direction and
Esc cancels. With Move chosen, the arrow keys move it by 1 pixel, with Shift by 10. The Layer menu's
**Transform** submenu has:

- **Free Transform…** (Ctrl+T)
- Flip Layer Horizontally and Vertically
- Rotate Layer 90° Clockwise, 90° Anticlockwise and 180°

The flips and fixed turns use the centre of the image; Free Transform turns about its Centre, which
you can set. A layer and its mask move together. The image keeps its size: what a move or transform
pushes out of the picture is cut off, and only Undo brings it back. Where a layer above the bottom
one no longer covers the picture, its mask hides that part; a bottom layer without a mask turns
black there. Groups, hidden layers and adjustment layers without a mask cannot be transformed. The
selection does not limit a transform.

A move or transform of the only pixel layer moves the astrometric solution along. With several pixel
layers, moving or transforming one of them, even by one arrow-key press, removes the solution.
Nothing asks first; only a line in the console says so. Undo brings the solution back, or run Plate
Solve again.

In the **Free Transform** window you set Move X and Y, Width and Height (a negative value flips),
Rotation, Centre and Interpolation (Lanczos-3 unless you change it), with **Keep proportions** and a
**Preview** switch. On the image, drag inside the frame to move, a handle to scale (Shift keeps
proportions), outside to rotate (Shift in steps of 15°) and the marker to move the centre. Enter
applies, Esc cancels. Apply is one step.

## Limits

- Showing and hiding a layer, and switching a mask off and on, are not steps: Undo does not change
  them. They do count as unsaved changes.
- Choosing the active layer, or the mask to edit, is not a step either.
- Layers and masks are kept in a project file. An export or a plain picture file holds only the
  flattened picture. See [Opening and saving](opening-and-saving.md).

## See also

- [Selections and tools](selections-and-tools.md)
- [History and variants](history-and-variants.md)
- [Image windows](image-windows.md)
- [Value ranges](../methods/value-ranges.md)
