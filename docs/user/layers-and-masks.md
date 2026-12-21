<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Layers and masks

This page holds text moved from the former documentation and is not rewritten yet.

## Mask images

<!-- MOVED FROM README.md 714-720 -->

A selection can also be a grey image of its own, a mask image, to work on with any process before
it is used. Select Stars and Select by Range make one by default (Result: Make a mask image,
named like "M42_star_mask"; Select in the target image makes the selection at once), and
Selection › Selection as Image opens the selection there is, however it was made. Neither changes
the image. Drag the mask image by its name onto a layer in the layers panel to make it that layer's
mask, or with Shift held onto an image to make it that image's selection; it needs the same size,
so after a crop or a rotation make it again.

## Layers

<!-- MOVED FROM README.md 722-790 -->

An image is a stack of layers. The layers panel at the right above the history panel (View › Layers,
Ctrl+Shift+L; both fold away together; its header says how many layers there are and how much memory
they take) lists them from the top: an eye to show or hide each, a small picture or the mark of an
adjustment layer, its mask, its name and, at the right, its blend mode when it is not Normal and its
opacity when it is not 100 %; an adjustment layer or a group says what it is on a second line. Click
a layer to make it the one processes act on, or its mask to act on the mask; double-click or F2
renames, dragging reorders, and the blend mode and opacity of the active layer are set in the row
above the list. The 23 blend modes are listed in groups by what they do: darkening (Darken,
Multiply, Colour burn, Linear burn), lightening (Lighten, Screen, Colour dodge, Add), contrast
(Overlay, Soft light, Hard light, Vivid light, Linear light, Pin light), difference (Difference,
Exclusion, Subtract, Divide) and colour (Hue, Saturation, Colour, Luminosity); each one's tip says
in a sentence what it does to the picture below. They work on linear data as well: a neutral layer
leaves samples above 1 as they are, and no mode clips to 0 to 1. Panels you arranged yourself
stay where you put them; View › Default Arrangement puts the layers above the history. The Layer menu, the panel's buttons and its context menu add a
copy of the image or an empty layer, an adjustment layer, duplicate (Ctrl+J), rename, move (Ctrl+]
and Ctrl+[), hide and remove layers, and add a mask from the selection or from the grey of another
open image of the same size (Mask from Another Image, which replaces a mask), invert or remove it.
Layer › Add Mask from Selection turns the selection into a mask on the active layer and
clears the selection in one step. Undo restores the selection and any previous mask.
Selection › Hide Selection and Selection › Show Selection as Tint control the overlay for
all images. Turning a selection into a mask preserves that setting.
Press **M** to hide or show the active layer's mask overlay without changing the mask's
effect. You can also right-click the layer and choose **Hide Mask** or **Show Mask**.
The next overlay choice in the Selection menu applies to all layers again.
**Edit Mask** selects the mask for editing. Click the layer thumbnail to edit pixels again.
The framed thumbnail and the label below the layer name show whether you are editing the
pixels or the mask, even when the mask is disabled.
Shift+click a mask in the layers panel, or Layer › Disable Mask, to switch it off without removing
it: the layer then shows as without it, a cross marks the mask's picture and the row says "Mask
off"; Shift+click again, or Enable Mask, switches it on. Like the eye, this is no step: undo and
redo leave it as it is, and merging and flattening treat a mask that is off as none.
New Layer from Another Image lists the other open images and adds what the one you choose shows (its
layers flattened, without the display stretch) as a layer named after it above the active layer; it
is a copy, so changing or closing that image afterwards does not change it. It needs the same width
and height and, where both headers give a pixel scale (a plate solution, else focal length and pixel
size), the same scale within 1 %: images of other pixels must be registered to each other first. A
grey image goes into a colour one as the same grey in every channel, a colour image into a grey one
as its luminance (0.2126 R + 0.7152 G + 0.0722 B, which the history and the console say), and the
entries that do not fit say why. Dragging an image's name tab onto another image's strip (below its
name) or picture does the same, and dropping it on a layer in the layers panel makes its grey the
mask of that layer, as Mask from Another Image does; while you drag, the status line says what
letting go will do, or why it cannot, and a drop that was refused says why in the status line and
the console. Layer › New Image from Layer, also in the panel's context menu, or dragging a row of
the layers panel onto the empty workspace, opens a new image named "*image* - *layer*" that holds
only the pixels of that layer, without its mask and opacity, with the image's header; of a group,
what its layers make on their own over black. An adjustment layer has no pixels of its own, so the
command says so instead; the image itself does not change.
Each of these is a step you can undo, except showing and hiding: that is looking, so it adds nothing
to the history and keeps the steps you can redo, and undo and redo leave what is shown and hidden as
it is. With more than one layer, process windows say which layer they act on ("Target: *image* ›
*layer*"), and so does the image window. An **adjustment layer** keeps a process with its settings
and applies it live to the layers below it, so the pixels stay as they are: New Adjustment Layer
offers the processes that keep the image size and run with their defaults (not Halo Removal, which
needs the star's position first), and opens the process window bound to the new layer, whose target
line says so ("Bound to *image* › *layer*"). That window has no Apply button and no
pin, because the layer acts continuously: a change shows at once and is stored in the layer by
itself once you stop changing it, and one editing run is one step you can undo. "Flatten into
*layer*" in the window, or Layer › Flatten Adjustment Layer, puts what the layer does into the
pixels below it; double-clicking the layer opens the window again. Merge Down (Ctrl+E) merges the
active layer into the one below it and Flatten Image (Ctrl+Shift+E) makes one layer of all, dropping
hidden layers; the image looks the same before and after each, and where it would not, the entry is
off and says why. Layer › Clip to Layer Below (Ctrl+Alt+G), or Alt+click on the line between two
rows, clips a layer to the layer below it: it then acts only on that layer and shows only where that
layer shows, by its opacity and mask; the row is indented with a small arrow down to that layer, and
the same entry releases it again. Save as "XISF with layers (Starbench project)" to keep the
layers editable. Saving a flat picture leaves the layered image marked as modified. The MCP tool
`save_image` defaults to a project for layered or edited images saved as float32 XISF. Use
`project: false` for a flat XISF. The result reports the layer count in `flattened_layers` when
the file holds only the composite.

## Move tool and layer transform

<!-- MOVED FROM README.md 865-872 -->

The Move tool (V, in the tool bars or the Layer menu) moves the active layer where you drag it,
by whole pixels, with its mask; Shift keeps the move horizontal or vertical, Escape cancels, and
the arrow keys move it by 1 pixel (with Shift by 10), each press a step you can undo. Layer ›
Transform flips the layer, turns it by 90° or 180°, and with Free Transform… (Ctrl+T) moves,
scales and rotates it by numbers in a small window, with the new frame drawn on the image until
you apply it; Lanczos-3 interpolation is the default, kept from ringing around stars. The image
keeps its size: where the layer no longer covers it, it becomes transparent, and the bottom layer
black. Whole-pixel moves, flips and quarter turns copy the pixels exactly.

## The graphical program

<!-- MOVED FROM docs/architecture.md 12088-12267 -->

- **Mask images** (`mask_images.{h,cpp}`, `starbench/mask_image.h`). A selection made as a grey
  image of its own, worked on as an image and attached again. The windows of Select Stars and
  Select by Range have a Result box: "Make a mask image" (what a new window chooses) opens the
  selection the process would make, as Replace makes it (the combination box is disabled), as a
  new image of the target's size, white where it selects (`selection_mask_image`, computed on the
  pool from a copy of the target's current state); "Select in the target image" makes the
  selection as before, and the button then says Select. Selection › Selection as Image opens the
  selection there is as it acts, inverted, feathered and combined (`selection_image`). Neither
  changes the image or adds a step to it. The new image is named after its image ("M42_star_mask",
  "M42_range_mask", "M42_selection"), has its header keywords and solution with HISTORY lines that
  say what it was made from, its history starts with "Copy of the mask of M42 by Star Selection",
  and it becomes the active image. It is attached by dragging its name tab onto a layer row
  (Mask from Another Image) or, with Shift, onto an image (Selection from Image); both take the
  grey as it is and need the same size only. An image cropped, rotated or resampled after its mask
  image was made has another size, and the refusal says to make the mask image again; where the
  sizes happen to match, nothing can tell that the pixels no longer lie on each other. Process
  icons keep the choice (`result` in the file, format 1.3); an icon without it makes the
  selection, as every icon did before. Python has `Document.selection_mask_image(process, ...)`
  and `Document.selection_image()`; the MCP server `make_selection` with `result: "mask_image"`
  and the tool `selection_as_image`; the command line's `apply` of a selection process writes the
  weights image as it did before.
- **Layers.** The layers panel (`layers_panel.{h,cpp}`), above the history at the right, lists the
  layers of the active image from the top: an eye, a small picture of a pixel layer (made once per
  image and kept while the image lives) or the mark of an adjustment layer, the mask as grey, the
  name, and at the right end of the name's line, in the muted text colour, the blend mode when it
  is not Normal and the opacity when it is not 100 % ("Screen · 80 %"); an adjustment layer or a
  group says what it is on a second muted line ("Adjustment layer, mask", "Group of 2 layers"), and
  the tooltip says everything in words. The header gives at its right the number of layers and the
  memory their pixels and masks take ("5 · 27 MB", each shared image once), with the image's name
  and file in its tooltip. The active layer is a selected row with an accent bar at its left edge
  and its name in semibold, and the target (its pixels or its mask) is framed in the accent colour;
  a label below the name identifies the editing target when there is a mask. With an active
  adjustment layer or group, both marks follow the actual target, which may be the pixels
  of a layer below. Groups have a chevron and a folder. Their layers follow them,
  indented, and layers in a hidden group are drawn dimmed. A click on the chevron folds the group's
  layers away or lists them again (view state of the panel per image, not a step); the active layer
  is always listed. Clicks choose the layer or its mask (`ImageSession::set_active_layer`, not a
  step), the eye shows or hides, double-click or F2 renames in place, dragging reorders: a line,
  indented to the level the row goes to, shows a drop between rows, and a frame around a group row a
  drop into the group (at the top of its layers); in the lower half of the last row of a group the
  pointer's distance from the left chooses between that group and the groups around it, and below
  the last row is the bottom of the stack. Above the list one row holds the choice of the active
  layer's blend mode at the left (disabled for a group; cut with an ellipsis where the panel is
  narrow, whole in its tooltip) and its opacity as a number field at the right; there is no slider,
  since beside the two it would have no usable length at the panel's narrowest width of 200
  pixels. Below the list one compact row of buttons of 24 pixels: New Layer, New Adjustment Layer,
  Layer Mask and Group with their menus at the left, Move Up and Move Down at the right, and Remove
  at the right end. The actions
  (`layer_actions.{h,cpp}`) are shared by the Layer menu, the panel's buttons and its context menu:
  new pixel layer from the image (a copy of the composite) or empty (black: the document has no
  transparency), New Layer from Another Image, New Adjustment Layer with the processes that
  `suits_adjustment_layer` accepts by their declaration (they keep the size, are repeatable, make
  no selection, need no external tool and run with their defaults: Halo Removal, whose defaults
  lack the star's position, `defaults_incomplete`, is not offered, since the layer is made with
  the defaults before its window opens), duplicate, rename, remove, move up and down, hide,
  masks (from the selection, which is cleared in the same step, showing all, inverted as
  1 − m, removed), Edit Mask, Hide Mask and Show Mask. The latter two toggle a per-layer
  visibility override in `ImageView` until the next global overlay choice. Actions for
  groups: New Group, Group Layer (Ctrl+G), Ungroup (Ctrl+Shift+G; its tip says that the group's
  opacity and mask are dropped) and Merge Group, also under the panel's group button (a folder);
  with a group active the entries for a layer read
  "Group" (Duplicate Group, Remove Group, Hide Group, ...). Move Up and Move Down move a layer
  past the next layer of its group, a group as a whole, and never into a group; at the top or
  bottom of its group they move it out, to just above or below the group. Every change is one
  step of the session on a worker thread, in the history and undone like any other, except
  showing and hiding (the eye, Hide Layer) and switching a mask off and on (Shift+click on the
  mask's picture, Disable Mask and Enable Mask in the Layer menu, the row's context menu and the
  panel's mask button), which run on a worker thread as well but add no entry to the history and
  keep the steps that can be redone; a mask that is off is crossed out in the problem colour,
  its row says "Mask off" (on the kind line of an adjustment layer or a group, "…, mask off"),
  and the mark of the image window says "switched off" while the mask is chosen; refusals
  (the only pixel layer, nothing to change, a step running) come back as messages. With more than
  one layer, process windows say what they act on in their target line ("Target: M31 › Stars",
  "› Stars › mask", or "(all layers)" for a process that changes the size), and so do the image
  window's title bar and the step's message. An adjustment layer opens in its process window
  bound to the layer (`ProcessWindow::bind_to_adjustment_layer`), which acts continuously, as the
  layer does: it has no Apply, no preview switch and no pin, and its target line says which image
  and layer it is bound to ("Bound to M31 › Curves"). A change shows at once
  (`ImageSession::show_adjustment_preview`) and is stored in the layer by itself once it has settled
  (400 ms without a change and no mouse button held). The stores of one editing run are one step
  (`ParameterEdit::continue_step`) as long as the history is as the window's last store left it; any
  other step, undo or redo ends the run. Settings with a problem are not stored and the problem line
  says why; a failed store is reported and leaves the layer as it was; closing the window stores a
  change that waits. "Flatten into Image" in the window puts the layer into the pixels and closes
  the window. A double-click on the layer opens its window again with the parameters stored. The
  Layer menu and the context menu add Flatten Adjustment Layer, Merge Down (Ctrl+E) and Flatten
  Image (Ctrl+Shift+E), disabled with the engine's reason as tip where it would refuse. Saving
  writes the composite shown; File › Save As asks first when the image
  has layers to flatten, and the session's message says so after saving.
- **Layer from another image.** New Layer from Another Image (Layer menu, the panel's New Layer
  button and its context menu, beside New Pixel Layer from Image) is a submenu that lists every
  other open image when it is about to show, as Selection from Image does; the main window hands
  `LayerActions` its image windows (`set_open_images`) and brings the submenu's state up to date
  with every change of its actions. The chosen image's render, the composite its window shows
  without display stretch and preview, becomes a pixel layer above the active layer through
  `ImageSession::add_layer_from_image`: one step, `Document::add_image_layer` with
  `NewPixelLayer` (blend mode, opacity and the source's name for the description, "Add the pixel
  layer 'M42_stars' from 'M42_stars'"), named after the source (numbered if a layer has the
  name). The layer holds a copy of the samples, so the source may change or close. What fits is
  decided once, by `layer_from_image_problem`, for the menu (entries that do not fit are disabled
  with the reason as tip; the submenu is disabled with the reason when none fits), the session
  (which refuses with it) and the MCP tool: an image with pixels, of the document's width and
  height ("A is 151 × 100 pixels and B is 160 × 120; a layer from another image needs the same
  size."), of the document's pixel scale where both have one, and of the document's
  number of channels, one channel, which a colour document takes in each channel (a grey image is
  the same grey in every channel, so nothing is lost), or three channels into a grey document,
  which take their BT.709 luminance (0.2126 R + 0.7152 G + 0.0722 B, `detail::brightness_plane`,
  the weighting of Extract Luminance), said in the step's description ("..., as grey by its
  luminance") and so in the console. Two channels, or four, have no rule and are refused. Every
  open image holds 32-bit floating-point samples, so the file's sample format plays no part, and
  an image has no transparency of its own: the masks of its layers are already in its composite.
  The pixel scale (`image_pixel_scale`, in arcseconds per pixel) is the astrometric solution's,
  which describes the pixels as they are, also after a resampling that carried the solution
  along, else the one `approximate_pointing` reads from the acquisition keywords (FOCALLEN with
  the pixel size, else PIXSCALE or SCALE). The pixel size XPIXSZ is the size after binning, as the
  SBIG FITS extension defines it, so a binned image is compared at the scale of its binned pixels
  and XBINNING is not applied again; a header that writes the unbinned size gives the unbinned
  scale, which a plate solution of the image corrects. Two scales that differ by more than 1 % of
  the smaller one (`pixel_scale_tolerance`, well above the rounding of header values and the
  scatter of solutions of one setup) are refused with both and the advice to register the images
  to each other first; where one image or both give no scale the size alone decides. Pixels of
  another size or scale do not lie on the same sky, so a layer of them would mislead. The size is
  checked first, then the scale, then the channels; the menu marks an entry that does not fit by
  the first of them, "(w × h: another size)", "(s″ per pixel: another scale)" or "(n channels)".
  The engine can place an image of another size (`Document::add_image_layer`; not offered by the
  program, which refuses such an image before it gets there): `centred_placement`, pixel for
  pixel without resampling:
  its top-left pixel lands at (⌊(W − w) / 2⌋, ⌊(H − h) / 2⌋) for an image of w × h in a document
  of W × H, rounding towards minus infinity, so that the image's centre lies on the document's
  centre, or half a pixel left of or above it where the difference is odd. Pixel layers always
  have the document's size and the document has no alpha, so `add_image_layer` stores the layer
  as an image of the document's size: the overlap copied (rows in parallel, so the result does
  not depend on the number of threads), 0 elsewhere, and a mask of 1 over the overlap and 0
  elsewhere, which hides the layer where the image does not reach, so that the composite there
  stays what lay below, bit for bit. The bottom layer gets no mask (below it is black, as the
  zeros are), nor does an image that covers the whole document; what lies beyond the document is
  cut off. Layer, mask and settings are one step, described with the placement ("..., 20 x 15
  pixels placed centred with its top-left pixel at (10, 7)"); the step keeps the layer's images
  as any added layer does, so undo, redo and moves through the history give the same samples.
  The engine's tests (`document_image_layer_test`) cover it. A colour image going into a grey
  one is said in the menu entry's tip and the drag's words (`layer_from_image_conversion`), and
  the MCP tool's result says it as `as_grey`. The new layer
  is Normal, as every new layer, which shows the stars alone until the blend mode below the list
  is set; the blend mode's tip, and those of Add and Screen in its list, say that Add puts stars
  back onto a linear image and Screen onto a stretched one, the rule of the star removals' kept
  part (`RemovedPartForm`). Two actions, choosing the image and the mode, make the starless image
  with its stars. Dragging the image's name tab onto the starless image's strip or picture does
  the same (Drops of a name tab, below).
- **Image from a layer.** New Image from Layer (Layer menu and the panel's context menu, beside
  Duplicate Layer; "New Image from Group" for a group) opens a new image whose only layer holds the
  pixels of the active layer: `MainWindow::new_image_from_layer` takes a copy of the current state
  (`Document::copy_of_current_state`, as File › Duplicate does), computes `layer_image` on a worker
  thread and opens the result through `open_made_image`, so that it is unsaved, named "<image> -
  <layer>" (numbered if the name is taken) and its history starts with "Copy of the layer 'Stars' of
  M42". A pixel layer gives its own samples as they are: the document has no alpha, so there is no
  transparency to keep or to flatten, and the layer's mask, opacity and blend mode are not applied
  (the new image's single layer is Normal, opaque, without mask). A group gives what its layers make
  on their own: on the copy every layer outside the group's block is hidden and the groups it lies
  in are shown, and `Document::merge_group` computes its composite over black, as if the group
  itself were visible and opaque, without its mask. An adjustment layer has no pixels of its own,
  and an empty group shows nothing: `layer_image_problem` says so, and the command is disabled with
  the reason as its tip and status tip. The new image takes the source's metadata through
  `copied_metadata`, the one place that decides it: what Duplicate carries (the document's metadata,
  header keywords and astrometric solution). The source does not change and gets no step. Dragging a
  row of the layers panel onto the empty workspace does the same for that row's layer: the list's
  drag offers a copy besides its own move, and `MainWindow::image_drop_event` accepts the row's data
  where no image window lies, for a layer without `layer_image_problem`.
- **Mask from another image.** Mask from Another Image (Layer menu, the panel's mask button and
  the context menu, beside the other mask commands) lists the other open images as New Layer from
  Another Image does; the grey of the chosen image's render becomes the mask of the active layer,
  or replaces its mask, through `ImageSession::set_mask_from_image`: one step,
  `Document::set_layer_mask` with the source's name, described "Add a mask from 'Lum' to the
  layer 'Stars'" or "Replace the mask of the layer 'Stars' with one from 'Lum'". The grey is
  `grey_weights`, as Selection from Image takes it: a single channel as it is, colour by its
  luminance (BT.709), limited to 0 to 1, computed in the step on the worker thread. Only the size
  must fit (`mask_from_image_problem`). Pixel layers, adjustment layers and groups all have masks,
  so every layer takes one; the active layer is the one the mask commands act on, whatever its
  kind. A replaced mask is replaced in the one step without asking, since undo brings it back.
  Python has it as `set_layer_mask(layer, mask, source=...)`, the MCP server as the tool
  `set_mask_from_image` (by default on the active layer).
