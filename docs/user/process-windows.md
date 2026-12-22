<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Process windows

A process window holds the settings of one process and applies it to an image. Open one from the
Process menu, from the tool panel (Enter or double-click), from a process icon, from a step in the
history or by dragging a process onto an image. A window opened from the menu or the tool panel
starts with the default settings; one opened from an icon or a history step starts with theirs.

## Set and apply

- Each row has a label, a number field and a slider, or a check box or list. A setting that the
  current values do not use is greyed or not shown, and keeps its value.
- Section titles fold with a click, or Space or Enter. Advanced sections start folded; ungrouped
  advanced settings are under "Fine tuning". The program remembers what you folded, per process.
  Loading an icon or step unfolds the sections whose values differ from the defaults.
- Values that are not valid are named under the settings, and Apply is disabled.
- Press Apply. With "Select in the target image" the button of a selection process reads Select.
  While it runs, a progress bar with the time and a Cancel button take its place. Afterwards the
  button reads "Applied"; you can press it again.
- Reset sets the settings back to their defaults.
- Some windows also have an Apply to All button for the images ticked in a list.
- The target line above the buttons names the image and layer, and has the pin. See
  [Concepts](concepts.md).
- Preview shows the result first. See [Preview and histogram](preview-and-histogram.md).

Gradient Removal has a Method choice at the top: Polynomial, Flexible surface or By reference.
Reset keeps the method. The method of the other process cannot be chosen while a step runs or
in the window of an adjustment layer.

## Choose where the result goes

Some windows have a Result or similar list among their settings:

- Selection processes: "Make a mask image" (default), which opens a grey image, or "Select in the
  target image" with New selection: Replace, or add to, subtract from or intersect with the
  selection.
- Processes that can make a new image, such as Pixel Math, offer that or changing the target.
- Where a process takes a part out of the image, the part can be discarded, kept as a layer above
  or opened as a separate image, added or screened. A fitted model can be kept as a separate
  image or as a layer that corrects.

## Processes without settings

Invert has no window to set up. Choosing it (or Ctrl+I) applies it at once to the active layer
or mask, through the selection. It is greyed when there is no image or target or a step runs.

## Adjustment layers

The window of an adjustment layer has no Apply, Preview or pin. Changes show at once and are
stored once the settings rest. The button "Flatten into *layer*" writes the result into the
pixels; when the layer cannot be flattened, it is greyed and its tooltip says why. See [Layers
and masks](layers-and-masks.md).

## Read help and credits

The "?" button beside Reset, or F1, opens the help of the process below its settings: its
description and what each setting does, as text to read and copy. The button or Escape closes
it. Help in the context menu of the tool panel (or F1 there) opens a window with it open.

A process that takes up the method or code of another free program names it in a quiet line above
its settings ("Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek"); Help › About
Starbench lists them all, also those that take up an idea or defaults, under Acknowledgements.

- **Credit line and help view** (`app/src/process_help.{h,cpp}`). A process whose method or
  code comes from another program, or which works with data of others (`line_credits` of
  `ProcessDeclaration::credits`), has a credit line above its settings; a credit for an idea or
  for defaults stands in the help view, in the About window and in the other interfaces only.
  The line is a `SteadyText` in the secondary text colour, one line per credit ("Method: Star Stretch of Seti Astro Suite Pro,
  Franklin Marek"), at most two lines each and cut with an ellipsis beyond them, so that it asks
  no width; selectable with the mouse and, once Tab reaches it, with the keyboard. It stands at
  the top of the settings' scroll area (`ParameterForm::set_leading_line`, below a plot where
  there is one), so that on a small screen it scrolls away with the settings and the window's
  least height does not grow. Its explanation adds the licence and the address. A process
  without such credits has no line and no spacing for one. The words around the names go through `tr()`;
  work, program and
  author are shown as written. The frame batch window of Debayer has the same line at its top. The help button "?" of the command row (before Reset), or F1 in the
  window, opens the help view (`ProcessHelpView`) below the settings and their panels: read-only
  plain text with the summary, the description, the credits with licence and address, and under
  "Settings" the help of each setting as its tooltip gives it, in the sections of the
  form, with the options of each choice that are offered. It is as high as 12 lines of text
  (down to 4 where the room is small) and asks for no width, so the window grows only in height
  while it is open and is back to its former size when it closes: by the button, by Escape in
  the view or on the button (the focus goes back to the button), or with the window. Nothing is
  kept: a window opens with it closed, and it opens at its top. In the tool panel, Help in the
  context menu of a process with a window, or F1 on its row, opens its window with the help open
  (`ToolPanel::help_requested`, `ProcessWindow::show_help`). Scripts and bridges are process
  windows and have it alike; their descriptions come from their declarations.

## Move and size the window

A process window floats above the main window, also on a second screen, or lies over the
workspace. It opens where the last window of that process was, otherwise at the top right of the
workspace. Drag its title bar to move it. Windows of the Stretch group and windows with a plot, a table or
a text field can be resized from an edge. Image Header, Curves and the Stretch group keep their
size. On Wayland the windows float and their position is not kept.

The button on the bar, a double-click on the bar or Ctrl+M minimises the window onto the
workspace. Restored, it returns to where it was. There is no maximise button.

## Keep a process as an icon

A process icon is a process with its settings, kept on the workspace.

- Press Keep as Icon in the window, or drag a process from the tool panel onto the workspace
  (defaults).
- The Keep as Icon button can be dragged too: onto the workspace to place the icon, onto an
  image to apply the settings as one step, onto another window of the process to load them, or
  onto the Layers panel to add an adjustment layer. An icon or a process from the tool panel can
  be dropped on the Layers panel too. Settings that are not valid cannot be dragged.
- Double-click an icon to open its window with its settings. Drag it onto an image to apply it as
  a step, or onto the window of the same process to load its settings. An icon applied to an
  image runs in the window of its process, which opens or takes the icon's settings, so progress
  and Cancel are in sight. An icon of a process without settings is applied on double-click.
- Select several icons and choose "Apply N Selected in Order to *image*" in the context menu. The
  order is that of the rows from the top, each from the left; a number at each selected icon
  shows it. It stops at the first step that fails and says which.

The windows of Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation,
Integration and Drizzle Integration have Keep as Icon too. Their icon keeps the settings, the
masters or reference files, the list of frames and the output. Double-clicking it opens the
window with all of them; missing files are named. A list or path the icon does not hold stays
as it is in the window, except the output folder of Integration, which is then emptied. Such an
icon is never applied to an image. The pages of these processes in the Preprocessing window have
Keep as Icon too.

The icon of Plate Solve keeps the search radius, the distortion order, the Blind solve choice
and a centre or scale you typed. A centre or scale from the header is not kept; it is read from
each image. Dropped on an image, it solves that image in the Plate Solve window, with progress
and Cancel (see [Plate Solve](../procedures/plate_solve.md)). A Display Stretch icon sets the display stretch
of the image it is dropped on, without a step.

## Arrange the icons

The icons lie behind the windows. View › Process Icons in Front (Ctrl+Shift+I) brings them up
until Esc, a click on an empty place or a window. View › Arrange Process Icons puts them in
rows. Select with a click, Ctrl or Shift and a click, a rubber band or Ctrl+A. Move them by
dragging or with Ctrl and the arrow keys. F2 renames, Ctrl+D duplicates, Delete removes. The
context menu has the same commands and Save Selected Icons. The arrow keys go from icon to
icon, Space selects, Enter opens and the Menu key opens the context menu. The tooltip and the
status line list the settings that differ from the defaults.

Icons last until you quit; a named [workspace](workspace.md) keeps them too. File › Save Process Icons and Load Process Icons keep them in a file
([format](../formats/process-icon.md)). With "Keep the process icons between runs" in
Edit › Settings (off at first) they are kept in your data folder.

## Edit the image header

The Image Header window has a tab Keywords (number, name, value, comment, status) with a search,
Add (keyword, COMMENT or HISTORY), Remove, Move Up, Move Down and Copy, and a tab Properties.
Records that the program writes itself are dimmed and cannot be removed. Move needs the table
sorted by number and no search. Press Apply to take the changes. It acts on the image, not on
a layer or selection. See [Image Header](../processes/image_header.md) for editing.

## Edit curves

In [Curves](../processes/curves.md) and other windows with a curve:

- Click to add a point and drag it. Double-click or press Delete to remove it. Esc during a
  drag puts it back.
- Arrow keys move the selected point (with Shift in the smallest step); Ctrl+Left and Ctrl+Right,
  Home and End choose another; Insert adds one halfway to the next. The fields below give the point exactly.
- Examples, Default (or Reset Curve and Reset All Curves), Pointer and Log are below the plot.
  Pointer marks the values under the pointer in the image.

## Edit a stretch

Histogram Stretch, Generalised Hyperbolic Stretch, Arcsinh Stretch, Balanced Stretch and Range
Selection show a histogram with the curve. Drag its handles or use the number fields. Balanced
Stretch has no handles; its curve follows from the image.

- The first view fits the sky background. The wheel zooms, a drag on the empty plot moves the
  range, Whole range shows 0 to 1. A click sets the symmetry point or black point where the
  curve has one.
- [Histogram Stretch](../processes/midtone_stretch.md),
  [Arcsinh Stretch](../processes/arcsinh_stretch.md),
  [Balanced Stretch](../processes/balanced_stretch.md) and
  [Generalised Hyperbolic Stretch](../processes/generalised_hyperbolic_stretch.md) with its
  linear curve say how many samples are clipped.
- In [Range Selection](../processes/brightness_selection.md), Link limits moves both limits together.
- In Generalised Hyperbolic Stretch, the folded row Fine adjustment changes a chosen setting
  with a slider that springs back to the centre.

## Edit expressions and kernels

A text field is checked when you pause typing or leave it; a mistake is underlined. Examples
fills in a ready text; in the Reference list a double-click writes a name. The matrix editor of
[Convolution](../processes/convolution.md) has a size up to 15 by 15 with odd numbers,
Templates, the sum of the weights, pasting of a table and a switch to text. A view draws the
kernel and gives its size.

## See also

- [Concepts](concepts.md)
- [Preview and histogram](preview-and-histogram.md)
- [Processes](../processes/README.md)
- [History and variants](history-and-variants.md)
