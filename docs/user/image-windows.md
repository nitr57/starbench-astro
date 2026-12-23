<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Image windows

Each open image has a window on the workspace. Open images with File › Open (Ctrl+O), a
double-click on the empty workspace or by dropping files on the window. The View menu holds the
commands for the active image.

## Zoom and pan

A new image is shown whole, at the largest of 1:1, 1:2, 1:3 … that fits, and the window is sized
to it. Its view keeps fitting that way when you resize the window, until you zoom or pan.

- The mouse wheel zooms around the pointer, one whole ratio per notch (… 1:3, 1:2, 1:1, 2:1,
  3:1 …), from 1:50 to 50:1. Zoom In and Zoom Out go by the same steps.
- Drag with the pointer tool, or with the middle button while another tool is chosen, to move
  the view. Scroll bars appear when the image is larger than the window.
- The four buttons at the bottom of the strip on the left of the window, also in View:

| Command | Key | What it does |
|---|---|---|
| Fit Window to Image | Ctrl+Shift+F | Keeps the zoom and resizes the window to the image, at most to the workspace. |
| Zoom to Fit | Ctrl+0 | Largest zoom at which the whole image fits the workspace; the window hugs it. |
| Zoom to Whole-Ratio Fit | Ctrl+Shift+R | The same at 1:1, 1:2, 1:3 …, without resampling blur. |
| Actual Pixels (1:1) | Ctrl+1 | One image pixel per screen pixel; the window keeps its size. |

When a step or preview changes the size of the image, as a crop does, the view shows a size it
has shown before as you left it, and fits a new size.

## Read the title bar

The title bar shows the pixel under the pointer: position and sample values, sky coordinates if
the image is plate solved, the selection weight, and a note for preview values. At the right
are the zoom, the size, the colour model, "plate solved", the display stretch, the layers (when
there is more than one), the running step and the selection status.

- Click the display stretch to switch it on or off. Right-click it to open its window.
- Click the selection status to switch the selection on or off (a step you can undo).
  Right-click it for the Selection menu.
- A narrow window drops the entries one by one. The selection keeps a small symbol.

## Name an image

The strip along the left edge carries the name tab. The name is at first the file name without
its extension. Hover the tab to see the file. If the name is taken, a number is added: M31.fits
and M31.xisf open as "M31" and "M31 [2]".

To rename, double-click the name tab, or choose File › Rename, or Rename in the tab's context
menu. Press Enter to take the name; Esc or leaving the field gives up. A name must not be empty,
has at most 200 characters and no line breaks, and must differ from the other open names without
regard to case. Renaming is not a step of the history. Save As gives an image the new file's
name unless you chose a name yourself.

## Copy an image

Drag the name tab onto the empty workspace, or choose File › Duplicate (also in the tab's
context menu). The copy has the layers, selection, display stretch and zoom of the original. It
shares the pixels until one of the two changes. It is named "*name* copy", has no file until
you save it, counts as modified, and its history starts with "Copy of *name*".

File › Duplicate with History takes the whole history along, undone steps included. Its first
state says whose history it is. A step still running stays with the original. Dragging the name
tab always makes a copy without history.

## Compare two images

- Drag a name tab onto another image's name tab: that view gets the same zoom and place.
  View › Match View of does the same.
- View › Compare Images (also Compare in the tab's context menu) keeps the views of the chosen
  images in step. Compare All chooses all, Stop Comparing ends it. While the active image is
  compared, Ctrl+Tab goes through the compared images only. The choice lasts for the session.

## Drop a name tab on another image

While you drag, the status line says what letting go would do, or why it cannot.

| Drop on | What happens |
|---|---|
| The picture or strip of another image | New Layer from Another Image |
| The same, with Shift held on release | Selection from Image |
| The name tab of another image | Same zoom and place |
| A layer row in the Layers panel | Mask from Another Image |

For a layer, selection or mask the window must not be running a step and the size must fit. A
layer also needs fitting channels and the same pixel scale. An image cannot be dropped onto
itself; a drop on a name tab only moves the view and works always. A minimised window takes no drop. A refused drop is also written to the
console.

## Arrange and snap

View › Arrange Windows offers Side by Side, Grid and Cascade. It restores maximised windows, fits
each image into its window and leaves minimised ones. Image windows snap to each other and to the edges of the workspace while
you move or resize them; hold Shift to place them freely. Process windows do not snap.
View › Next Image (Ctrl+PageDown or Ctrl+Tab) and Previous Image (Ctrl+PageUp or
Ctrl+Shift+Tab) go through the images in the order they were opened, passing over
minimised ones.

## Minimised windows

A minimised window stays where its title bar was, and lies in front of the windows that are not
minimised. A minimised image window shows a small picture under its bar, with the display
stretch and without the selection overlay.

- Drag it by the bar or the picture. Double-click it or press the restore button to restore it.
- The fourth button on the bar hides or shows the picture. The choice is kept for the next
  start.
- Right-click, the menu key or Shift+F10 opens its menu, which also has Show Picture and Select
  All Minimised Windows.
- Select several with Ctrl+click, Shift+click or a rubber band on the empty workspace. Then drag
  them together, or use Restore Selected, Close Selected, Show Pictures and Hide Pictures.
  Enter restores them, Delete closes them (asking once about unsaved changes and running work), Esc clears the
  selection.

## Limits

- A maximised or minimised window cannot be resized. Zoom to Fit then fits the image into the
  view, and Fit Window to Image says why nothing happened. Restore the window first.

## See also

- [Workspace](workspace.md)
- [Preview and histogram](preview-and-histogram.md)
- [Layers and masks](layers-and-masks.md)
- [Opening and saving](opening-and-saving.md)
