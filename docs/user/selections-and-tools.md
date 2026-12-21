<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Selections and tools

This page holds text moved from the former documentation and is not rewritten yet.

## Selections

<!-- MOVED FROM README.md 696-712 -->

A selection limits where processes act: the Selection menu makes one with Select Stars or Select
by Range (previewed over the image before you make it, and combined with the selection there is
if you like), or from another open image of the same size, and inverts, clears,
feathers, grows, shrinks and switches it off and on; each of these is a step you can undo. While
an image has a selection, its window says so at the bottom left, in the status line and in the
title, and the target line of a process window reads "Target: *image* through the selection".
The selection symbol beside the window buttons stays visible even when the overlay is hidden.
Click it to switch the selection off or on without losing its shape. Right-click it to open
the Selection menu for that image. In a narrow window, hover over the symbol for its status.
Both the selection and Display Stretch use the accent colour while switched on.
The Selection menu lets you show protected areas as a tint, view the selection in grey or
hide the overlay. Choose the tint with Overlay Colour and Overlay Opacity. The Tint slider in
the Layers panel adjusts the same opacity from 0 to 100 % for all images. It starts at 25 %
and remembers your choice. Without a selection, the overlay shows the active layer's mask,
even while you edit the layer's pixels. The label at the bottom left names the masked layer.
If you also have a selection, click the mask thumbnail to edit and view the mask or the image
thumbnail to return to the selection view.

## Drawing selections

<!-- MOVED FROM README.md 792-822 segment 1 -->

You can also draw a selection: choose Rectangle (R), Ellipse (E), Lasso (L) or Polygon Lasso
(Shift+L) in the tool bars above the workspace or at the top of the Selection menu, and drag in
an image window. Before the first click, hold Shift to add to the selection (+), Ctrl to
subtract (−) or both to intersect (×). The pointer shows the corresponding sign.
Drag an ellipse from its centre or a rectangle from a corner.
Press C while resizing either shape to switch between the centre and a corner of its bounding
box for that drag.
For either shape, hold Alt during the drag to rotate around the centre or Ctrl to move the
shape. Release Alt or Ctrl to resume resizing along the rotated axes. If you held a modifier
at the first click, release it and press it again to use it during the drag. Shift snaps
rotations to 15° steps and makes a circle or square when resizing. Release the mouse button
to select or press Escape to cancel.
The polygon lasso takes a corner per click and closes with a double-click or Enter;
Backspace takes back a corner, Escape cancels. Edges are soft by the share of each pixel inside
the shape, and the Feather field softens them further. The Magic Wand (W) selects with a click
the pixels similar to the one you click, within the tolerance in the options bar: only those
connected to it (Contiguous) or all over the image, measured as the window shows them or on the
sample values, with the same Shift and Ctrl combinations. It compares the values smoothed over a
few pixels (Smooth, 2 px unless you change it), so that a click on a noisy background takes the
background rather than stopping at every noisy pixel; 0 compares single pixels. Pointer (P)
gives the view back its usual dragging.

## Drawing selections and tool bars

## The graphical program

<!-- MOVED FROM docs/architecture.md 12061-12087 -->

- **Selection.** The Selection menu (`selection_menu.{h,cpp}`) acts on the active image: Select
  Stars and Select by Range open the process windows of the two generators, Selection from
  Image takes the grey of another open image of the same size, and Invert, Clear, Feather, Grow,
  Shrink and Use Selection (on or off) are steps of the history like any other, undone with
  Edit › Undo and listed in the history panel with the engine's descriptions. The window of a
  process that makes a selection has a choice of how the new selection combines with the one
  there is, and its button says "Select in <image>"; the button of any other process says "Apply
  to <image> through the selection" while a selection is on, and its preview says "Preview
  through the selection". An image with a selection says so in words, not by colour alone: a mark
  at the bottom left of the view (a dashed frame, filled while the selection is on, half filled
  when inverted, with "Selection on", "Selection on, inverted", "Selection off: processes act
  everywhere" or "New selection (preview)"), a cell of the title bar ("selection: on"), the
  window title ("(selection)") and the selection's weight in the pointer readout. The **selection
  overlay** (`selection_overlay.{h,cpp}`, chosen in the Selection menu for all image windows)
  shows the selection as a tint over the protected parts (red by default, at half opacity where
  a pixel is fully protected; Overlay Colour and Overlay Opacity of the menu choose both, and
  the settings keep them), alone as grey (white selected,
  black protected), or hidden; a preview of a new selection is always shown with the tint. The
  selection's samples are converted for the screen by the engine at the view's zoom and position
  and composed with the frame, so the cost depends on the size of the view only: 3 to 7 ms for a
  614 × 545 view of the 6224 × 4168 RGB image at 10 %, 100 % and 400 % (the frame with overlay
  6 to 19 ms). A crop crops the selection with the image. Without a selection,
  the overlay follows the active layer's mask even when processes act on pixels. A selection
  takes precedence unless the mask is chosen for editing. A preview of a new selection always
  wins. `ImageSession::Shown::mask` supplies the overlay, including a process preview's result.
  `chosen_mask` identifies the mask targeted for editing independently of the overlay. The mark
  at the bottom left names the masked layer and says when its mask is switched off.

<!-- MOVED FROM docs/architecture.md 12268-12397 -->

- **Selection tools** (`selection_tools.{h,cpp}`). Pointer, Rectangle, Ellipse, Lasso, Polygon
  Lasso and Magic Wand are chosen at the top of the Selection menu (P, R, E, L, Shift+L, W) or in
  their tool bars at the top of the main window, whose options bar holds the feather radius (kept
  while the program runs, not stored). A hint says what the tool does now
  (`SelectionTools::hint`); the status line shows it at rest, so the image never moves as the
  tool or its state changes. The
  tests check every tool and state at 1366 pixels: the hint is in the status line, whole where it
  fits and whole in the tooltip where it is cut, and short enough in characters to fit with a
  font of ordinary width. Modifiers
  held when a shape starts choose the combination: none replaces, Shift adds, Ctrl subtracts,
  Shift+Ctrl intersects; the pointer (a cross with +, − or ×) and the hint show which. Ellipses
  start at the centre and rectangles at a corner. For either shape, C switches between centre
  and bounding box corner for the current drag. Ctrl moves the centre and Alt rotates about it.
  Shift makes a square or circle while resizing and snaps rotations to multiples of 15°.
  Resizing resumes in local axes on release, keeping the opposite corner or centre fixed.
  Modifiers held since the initial press count for these actions only after being released
  and pressed again. Escape cancels a drag. The polygon lasso closes with a
  double-click, Enter or a click on its first corner, and Backspace takes back a corner. The
  wheel, the middle button and Space with the left button still zoom and pan while drawing; a
  click without a drag clears the selection. The outline is kept in image coordinates and drawn
  over the view at every zoom and scroll position; on release the shape becomes a step through
  the session on a worker thread. Pressing Alt after the mouse button avoids conflicts with
  Linux window managers that use Alt and a mouse press for moving windows.
- **Painting tools** (`paint_tools.{h,cpp}`). Brush (B) and Eraser (X) are tools of the Painting
  Tools bar, also in the Layer menu, with their options in the options bar instead of the feather
  radius: size, hardness, opacity, flow, and the paint (a value per channel within the image's range
  with a swatch, or for a mask a grey with White and Black). They paint on the active layer, or on
  its mask when the mask is chosen; the hint says which ("Brush on *image* › mask of *layer*") or
  why not (hidden layer, a layer in a hidden group, adjustment layer or group for the brush, bottom
  layer for the eraser). The clone stamp, the gradient and fill tools, the move tool and Layer >
  Transform refuse a group in the same way, with the reason in the hint. The outline of the brush
  follows the pointer at the current zoom; [ and ] change the size and, with Shift, the hardness by
  25 % (Ö and # do the same, the keys at those places on a German keyboard, where the brackets need
  AltGr), Ctrl+click picks the paint from the image (or the mask), Escape cancels. Alt+drag, with
  the left or the right button, changes the brush shared by the three painting tools without
  painting: sideways the size, with the edge of the outline following the pointer (the diameter on
  the screen changes by 2 px per pixel moved, converted to pixels of the image by the view's zoom,
  so that it feels the same at every zoom), up softer and down harder (the whole range of the
  hardness over 200 px of the screen), both clamped to the ranges of their fields, which follow
  live, as does the status line. The first 8 px moved choose the axis and only that value changes
  during the drag, because the drift of a hand dragging sideways would otherwise change the hardness
  by a few percent; an Alt+click within the 8 px changes and paints nothing. The outline stays where
  the drag began, filled with the brush's footprint (`starbench/brush.h`) as a tint of the accent
  colour drawn with a `QRadialGradient`, so that the hardness can be read also at 0 and 1, where the
  inner circle is not drawn. Releasing keeps the brush, Escape puts back the one from before; Alt
  counts only at the press, with or without Ctrl: Ctrl+Alt+drag is the same gesture, and it reaches
  the program also where the window manager takes Alt with either button for moving and resizing
  windows; the wheel does not zoom during the drag, and the context menus of the mouse are swallowed
  from an Alt press with the right button until the next press, whether the platform sends them at
  the press or the release. A press during a stroke or with another button held does nothing; with
  Space held the left button pans as without Alt. The right button does the same as the left where
  the desktop takes Alt with the left button for moving windows. The tests drive the gesture with
  synthetic events at three zooms with both buttons, check the clamping, Escape, that nothing is
  painted, the outline's place, a press during a stroke, and that no context menu reaches the image
  window through the window system. While dragging, the stroke is drawn over the view as a cheap
  preview (two antialiased path strokes); on release it becomes a step through the session
  (`ImageSession::paint_stroke`) on a worker thread. A stroke released while the previous one is
  computed waits for it; any other running step refuses new strokes with a message.
- **Clone Stamp** (`clone_stamp.{h,cpp}`, in `paint_tools.{h,cpp}`). The third painting tool (S)
  shares the brush options and adds Aligned and the source (this layer or the image).
  Ctrl+click sets the source pixel; the first stroke after it takes the offset from the pixel
  under its first point to the source, and with Aligned later strokes keep that offset. Without
  a source a stroke is refused with a message that says how to set one. The source belongs to
  the image's view: it survives switching tools and is forgotten when the image is closed or its
  size changes. While dragging, the preview shows the source as converted for display, shifted
  by the offset and clipped to the stroke, and a marker shows the source moving with the brush.
- **Spot Healing Brush** (Shift+J, in `paint_tools.cpp`, `clone_stamp.cpp` and
  `document/brush.cpp`). The tint marks the stroke until the worker has found a source. A byte
  per pixel records distance bands across the stroke before the selection is applied.
  At diameters of 40 px or more, the outer half of the bands supplies the per-channel
  background and median absolute deviation. The innermost 16 bands stay one pixel wide.
  An exceptional central band followed by four clear bands allows a narrower repair
  with a feathered margin. All channels share the mask.
  Up to 64 translations of the repair are scored. All workers share one translation into
  finite, unmarked pixels. The score uses differences around the rim after a median shift,
  a penalty for values outside the rim's range and a small preference for similar backgrounds.
  When the rims differ strongly only bounded fine texture is transferred. A wide repair makes
  this decision jointly for all channels to avoid transferring a star in a single colour.
  For a broad compact repair, opposite rim profiles are compared along 96 directions.
  Where their local contrast agrees strongly, the common light or dark profile guides the
  fill. Each channel interpolates the remaining differences on successive grids, keeping
  the boundary fixed, then adds the profile back. Without a usable translation the same
  method interpolates the rim itself. Without any surrounding samples no step is made.
- **Gradient tool and Fill** (`gradient_tool.{h,cpp}`). Gradient (G) is a tool of the same bar
  and the Layer menu; it paints where the brush paints and refuses what it refuses. Its options
  are the shape (linear, radial), opacity, Smooth, and the start and end values (per channel with
  swatches, or greys for a mask, white to black by default, with Swap); Ctrl+click and
  Shift+Ctrl+click pick them from the image. While dragging, the line (and circle) and a cheap
  preview through `QLinearGradient` or `QRadialGradient` in the display colours are drawn over
  the view; Shift keeps 45° steps, Escape cancels; on release the gradient becomes a step
  (`ImageSession::paint_gradient`). Layer › Fill with the Brush's Paint (Shift+F) fills the same
  target with the brush's paint and opacity through the selection (`ImageSession::fill`).
- **Magic Wand** (`magic_wand.{h,cpp}`). A click selects the pixels similar to the one under
  the pointer (`ImageSession::select_similar`), combined by the modifiers as the shapes are; the
  options bar holds the tolerance, the smoothing (Smooth, in pixels), Contiguous, the measure (as
  shown, sample values) and the shared feather radius, and says that the wand measures the
  composite.
- **Move tool and Layer › Transform** (`move_tool.{h,cpp}`, `transform_window.{h,cpp}`,
  `image_session_transform.cpp`). Move (V) is a tool of the Pointer and Move bar, also in the
  Layer menu, without options; the hint names the layer it moves or why it cannot (hidden
  layer, a layer in a hidden group, a group, adjustment layer without a mask; `transform_problem`, which the Free
  Transform window shows as its reason line and the MCP tool as its refusal). Dragging moves the
  active layer by whole pixels: the preview draws the layer's pixels as the view converts them,
  shifted (`ImageView::converted_shifted`, converted again only when the whole-pixel offset or
  the view changes), and the moved frame; Shift keeps
  the move horizontal or vertical, Escape cancels, and the release is one step
  (`ImageSession::transform_layer`). The arrow keys move by 1 pixel, with Shift by 10, each press
  a step; presses during a running nudge are added up into the next step. The arrows act
  whenever Move is the tool and an image window is the current window of the workspace, wherever
  the focus is in the main window (an application event filter of `MoveTools`), except in fields
  that use the arrows themselves (line edits, spin boxes, combo boxes, sliders, text editors, the
  name editor of a list, and lists other than the list of layers) and while Free Transform is
  open. Layer › Transform has the flips
  and the 90° and 180° rotations as direct steps and Free Transform… (Ctrl+T): a non-modal tool
  window with the move in X and Y, the width and height in percent (linked on request), the
  rotation, the centre the layer turns about (nine buttons for the corners, the centres of the
  edges and the middle of the layer's frame, fields in image pixels, and a marker on the image;
  the default is the centre of the image, as for MCP and Python, and changing it never moves the
  layer: the move fields make up for it) and the interpolation. Its frame, eight handles and the
  centre's marker are drawn over the image (`transform_handles.{h,cpp}`, geometry without
  widgets): the left button drags inside the frame to move, a handle to scale about the opposite
  handle (Shift or Keep proportions keep the ratio), outside to rotate about the centre (Shift
  in steps of 15°), and the marker to move the centre; the pointer and the hint in the status line
  say what a press would do, and Enter and Escape apply and cancel also with the focus on the
  image. Apply is one step. Under the fields one place of fixed height (a `SteadyTextPlace`)
  holds one message at a time: the problem, else the note about the preview, else what Apply and
  Cancel do. It is as
  high as the longest of these texts at the window's width, so that the window keeps its size and
  its buttons their place as the messages change; a longer text (one that names a layer) is cut
  at the end of its last line and whole in the tooltip.
