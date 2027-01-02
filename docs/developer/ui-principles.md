<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# User interface principles

These rules come out of the mockup reviews. They apply to every window that is added.

## Look

Dense and technical, not smooth or decorative. Two themes, dark (the default) and light, give
the panels, bars and controls their greys; the workspace is the darkest surface in both, near
black in the dark theme and a mid grey in the light one (see Themes below).

- Areas are told apart by steps of brightness, not by outlines. In the dark theme the workspace
  is darkest, panels are a step brighter, bars and title bars a step brighter again, and controls
  sit as fills on them; fields for typing are darker than the panel they sit in. The light theme
  takes the same steps the other way: panels are light, bars and title bars a step darker, and
  controls darker fills on them; fields are lighter than their panel, and the workspace is
  darker than all of them.
- One accent colour marks the active tool, the selection, previews, keyboard focus and the
  primary button. Each window has at most one primary button.
  Other buttons are normal or quiet. Edit › Settings › Appearance offers two accent schemes: teal,
  the default, or violet, the program's first look. Besides the theme and the scheme, the user
  chooses only whether the empty workspace shows the logo and whether the start picture shows
  (see The workspace below). See Accent schemes below.
- Borders are quiet at rest; the fill of a control is what sets it apart. Under the pointer the
  border gets stronger (brighter in the dark theme, darker in the light one), and keyboard focus
  draws the border in the accent colour.
- Floating windows have square corners and no shadows. The active one has a brighter title in
  the weight of every title and an accent line at the top of its title bar; an inactive one's
  title is grey and of the regular weight. Their frame is a line two pixels wide; a window is
  resized from a band along it that is wider than the line and not drawn, 8 pixels outside the
  frame and 3 within it (the line included), where the pointer shows which edges it would move.
  The band belongs to the window on top at that place, also where it lies over another window: a
  press there resizes that window and makes it the active one in one go.
- An image window moved by its bar or resized from its band snaps: an edge that comes within 8
  pixels of an edge of another image window or of the workspace jumps flush to it, side by side
  or lined up, across and up and down each on its own; moving on beyond the 8 pixels lets go at
  once. Holding Shift while dragging places the window exactly where the pointer puts it (not
  Alt, which many desktops take with the mouse for moving the main window). Minimised windows
  snap to each other and to the workspace's edges. Process windows snap to nothing and nothing
  snaps to them: they lie over the images, wherever they are put.
- View › Arrange Windows places the image windows that are not minimised, in the order they
  were opened: Side by Side (one column each, the whole height), Grid (rows and columns as
  nearly square as the number allows, more along the longer side of the workspace, a last row
  that is not full sharing its width) and Cascade (two thirds of the workspace each, a title bar
  apart, the last in front and active). Tiled frames touch and end at the workspace's edges, so
  they line up as snapped windows do; a maximised window is restored first, and each image is
  fitted into its window. Minimised windows, process windows and process icons stay put.
- The look comes from the program's own style and palette (`style.h`). Widgets use its named
  colours instead of colours of their own and never use style sheets.
- Titles have one weight, medium: the headers of the panels, the titles of sections and the
  title of the active window. Light text on the dark greys looks heavier than it is, and a title
  takes its rank from its brightness and its place as much as from its weight.
- A section has one title wherever it is, in a process window, in the Settings dialog and in
  the groups of the process list (`section_title.h`): a pixel smaller than the text, medium,
  slightly spaced, in the secondary grey; a section that folds has its chevron (7 pixels) centred
  12 pixels from its left edge and its title from 22 pixels on, one that does not fold its title
  at the left edge of its contents; 8 pixels of air before it. The sections of a process window
  keep the bar colour behind their titles, since they frame controls.
- The rows of every list speak one language (`list_rows.h`): the process list, the layers, the
  history, the files of the File Browser and the frames of the windows of preprocessing. A row is
  20 pixels high (more only where the font needs it), whatever its symbols; the current or
  selected row has the selection's fill and the accent bar of 3 pixels at its left edge; symbols
  are grey at rest, in the text colour under the pointer and in the selected text colour on a
  selected row; what a row says at its right end beside its name (a size, a date, a remark) is
  quiet. A colour that says something, such as a problem's, stays.
- An empty side panel says in one muted line in its middle what it will show; so does the empty
  list of a window of frames, saying how frames come in ("Add lights, or drop files and folders
  here.").
- Space comes in five steps on a grid of 4 pixels (`spacing.h`), and every margin and spacing of
  a window, a dialog, a panel and a form is one of them: the closer two things belong together,
  the smaller the step between them. Like the other measures they are pixels that the display's
  scale enlarges and the font does not.

  - 4 pixels: the parts inside a control; a symbol and its text, and a label and its field in
    the options of a tool; the rows of settings of a process window; the lines of a table of
    figures; the parts of a window one below the other that belong together, such as the lines
    below the settings of a process window or a row of buttons and its list; the header, list
    and buttons of a side panel, and the inset of a list's rows and of the row of controls below
    it from the panel's edges.
  - 8 pixels: a label and its field, and the controls of one row; the paragraphs and parts of a
    dialog; the margin of a window and of a dialog, and the padding of a panel.
  - 12 pixels: the rows of a form and the columns of a table of figures.
  - 16 pixels: the sections of a window: groups of settings, the columns of a window, and the
    row of buttons below its contents, which has no margins of its own.
  - 24 pixels: independent blocks of a dialog.

  A layout that sets none gets the steps from the style: the margin of a window, the padding of a
  panel and the spacing of related controls. A place that needs a measure of its own names it
  beside its use with its reason (the frame of a floating window, the hairlines of the rows of
  the Layers panel, which fit its narrowest width, the lines below the histogram that begin
  under its plot);
  `spacing_test.cpp` checks that no layout writes a bare number as a measure (a count that
  multiplies a step and the place a space is inserted at are no measures) and that the layouts
  of the process windows and the Settings dialog keep the steps.

### The workspace

Images are judged for colour and faint detail on the workspace, so the workspace is a neutral,
even grey wherever an image can lie, near black in the dark theme and a mid grey in the light one,
and nothing on it may tint it or make it uneven: no colour fields, no gradients, nothing darker
than the surface, no pictures behind the windows. The view of an image window shows the same grey
around the image.

- The line about opening an image shows only on the empty workspace. Below it are a link to
  start the tutorial and, under "Recently opened", up to four of the images opened last:
  text alone in the workspace's grey,
  each the file's name, a quarter larger than the texts around it since it is what is clicked, and
  its folder; under the pointer the name is brighter
  and underlined, the tooltip gives the whole path, and a click opens it as File › Open does. A
  file that is gone says so and leaves the list. File › Open Recent lists the last ten, with
  Clear Recent. With an image open the lock-up alone stays, at the same place: the list never
  moves the lock-up or the line, and an entry that does not fit below them is left out.
- The workspace shows the lock-up of
  the program, the mark and "starbench astro", centred a little above the middle and scaled with
  the workspace, in a neutral grey a small step above the surface (1.17:1), its star the one
  trace of the accent scheme (at most 1.45:1 and below 8 in CIELAB chroma); below it, in a quiet
  grey of the workspace, one line says how to open an image: the shortcut of File › Open, a
  double-click on
  the workspace, or a file dropped on the window. Process icons and process windows lie over it
  as over the plain surface. `workspace_background_test.cpp` checks these bounds over the whole
  workspace.
- Edit › Settings › Appearance › Workspace background chooses between Logo (the default) and
  Plain, at once in every window; Show the start picture switches the picture shown while the
  program starts on or off.
- The start picture is an opaque rectangle with a frame in the separator grey, in the greys of
  the dark theme whichever theme is chosen (a picture of its own), not a shaped or translucent
  window, and is never kept above other programs' windows. It shows the real steps of
  the start and goes when the main window is up; a start by hand keeps it at least 0.6 s, which a
  click or a key ends (`start_picture.h`).

### Themes

Edit › Settings › Appearance › Theme chooses Dark (the default) or Light. The choice shows at once
in every open window, floating process windows, minimised windows, menus, tooltips and dialogs
included, and is stored and used from the next start on. Each named colour of `style.h` has a
value in both themes (`ThemeTones` in `style.cpp`); widgets keep asking for the named colours when
they paint, and a palette a widget was given of its own follows the new theme too.

- The light greys are neutral: fields `#fcfcfc`, panels `#f0f0f0`, bars `#e5e5e5`, title bars
  `#dfdfdf`, controls `#d8d8d8`, the hover fill `#cecece` and the pressed fill (the separator grey)
  `#c5c5c5`. The divider is `#c0c0c0`, the quiet border `#b4b4b4`, the frame of a window that is
  not active `#9a9a9a`, and the border under the pointer `#6b6b6b`.
- Text is `#1a1a1a` (10.08:1 on the pressed fill, 15.27:1 on panels), secondary text `#484848`
  (5.30:1 at least), muted text `#5f5f5f` (4.79:1 on title bars at least), disabled text `#707070`
  (3.15:1 on the hover fill), selected text black. Problems are a dark orange, `#a33a12` (4.97:1
  on title bars). The red, green and blue of channels are darker in the light theme (`#c62828`,
  `#2e7d32`, `#1e5fd6`), at 3:1 or more on panels and bars. The line of no change in the plot of a
  curve is a dark yellow, `#8a6a00` (4.94:1 on fields).
- The workspace of the light theme is `#555555`, a neutral mid grey: 6.54:1 below the panels,
  so that the steps still read and it is the darkest surface, and dark enough that the near-black
  background of a stretched image is not washed out beside it (2.33:1 above `#1a1a1a`), yet no
  longer black beside the light panels. The view of an image window shows it around the image
  too. A window that is not the active one keeps its frame grey at 2.65:1 on it.
- What lies on the light workspace has the same ratios as in the dark theme: the line about
  opening an image is `#dadada` (5.33:1), the lock-up `#5f5f5f` (1.17:1), its star a slightly
  brighter grey with 8 % of the dark theme's tint (at most 1.38:1, below 8 in chroma). The light
  accents are too dark for a mid grey, so what lies on the workspace (the frame and the top line
  of its active window, selected minimised windows and process icons, the dashes of a preview, a
  drop frame, the focus of a process icon) takes lighter tones of the hue, listed under Accent
  schemes; process windows, over the workspace or floating above the main window, keep the
  accent of the theme.
- The start picture, the marks on images (black boxes with white text) and the strokes on image
  pixels are the same in both themes. The About window shows the logo drawn for a light
  background in the light theme.
- `theme_test.cpp` checks every named colour in both themes, the steps above, the contrast rules
  of Legibility and of what lies on the workspace in both themes and both schemes, the controls
  as the style draws them, and the workspace, its logo and the grey around an image after a
  change of theme.

### Accent schemes

Every tone of the accent is defined once, in the scheme (`AccentTones` in `style.cpp`), and every
widget asks for it when it paints; a new choice shows at once in every open window. Violet keeps
the tones of the first look exactly, so that choosing it gives that look again.

The accent fills primary buttons, check boxes, switches and sliders, and draws the marks on
images, the line of the active window and links.

| Role | Teal | Violet | Teal, light | Violet, light |
| --- | --- | --- | --- | --- |
| Accent | `#2fb5a6` | `#9a7cff` | `#00766a` | `#6a4fd6` |
| Accent fill under the pointer | `#3ccfbf` | `#a68cff` | `#00665b` | `#5c41c6` |
| Primary button pressed | `#279488` | `#886de0` | `#00544b` | `#4b33ab` |
| Text and symbols on those fills | `#031613` | `#17122b` | `#ffffff` | `#ffffff` |
| Keyboard focus (borders, rings) | `#3ccfbf` | `#9a7cff` | `#00766a` | `#6a4fd6` |
| Muted accent: frame of the active floating window | `#357870` | `#7462b0` | `#4f968e` | `#8e7ecf` |
| Accent and focus on the workspace | as above | as above | `#4fd8c8` | `#b49dff` |
| Frame of the active window on the workspace | as above | as above | `#80c4bc` | `#b2a6d8` |
| Tint of selected rows over their surface (under the pointer) | 20 % (26 %) | 22 % (28 %) | 18 % (24 %) | 18 % (24 %) |
| Tint of checked buttons over their surface (under the pointer) | 24 % (32 %) | 26 % (34 %) | 30 % (38 %) | 30 % (38 %) |

The teal tones and their contrast ratios (WCAG 2), checked by `accent_scheme_test.cpp`:

- White text has only 2.54:1 on the teal, so the text of primary buttons is a teal almost black:
  7.34:1 on the accent, 9.64:1 under the pointer, 5.03:1 pressed (violet: 5.79, 6.75 and 4.59).
- The fill under the pointer and the pressed one are clear steps from the accent (1.31:1 and
  1.46:1) and from each other (1.91:1); violet's were 1.17:1 and 1.26:1.
- The accent as a line or as text: 7.33:1 on the workspace, 6.65:1 on panels, 6.20:1 on bars,
  5.97:1 on title bars, 5.66:1 on controls, 4.98:1 on the hover fill and 4.49:1 on the separator
  grey. The focus is the brighter teal: 6.54:1 on the hover fill, 5.89:1 on the separator grey.
- Teal is brighter than violet at the same share, so its tints are a little weaker and look as
  strong: a selected row on a panel is `#213b38`, with white text at 12.02:1 (12.95:1 in fields,
  10.52:1 under the pointer; violet 12.05:1), 1.40:1 against the panel, and the grey of a disabled
  selected row keeps 3.13:1 on it under the pointer. A checked button differs from the bar by
  1.52:1 and from the hover fill by 1.23:1 (violet 1.49:1 and 1.20:1). The frame of the active
  window has 2.93:1 on the title bar (violet 2.97:1).
- In the light theme the tones are darker, so that white text lies on the fills: 5.53:1 on the
  teal, 6.88:1 under the pointer, 8.86:1 pressed (violet 5.67, 6.94 and 8.90). The accent as a
  line or as text has 4.85:1 on panels, 3.51:1 on the hover fill and 3.20:1 on the separator
  grey (violet 4.98, 3.60 and 3.29); focus is the accent itself. On the mid grey of the workspace
  the lighter tones have 4.26:1 (violet 3.27:1), the frame of the active window 3.74:1 (violet
  3.32:1). A
  selected row on a panel (teal `#c5dad8`) has black text at 14.39:1 and 1.28:1 against the
  panel; a checked button differs from the bar by 1.49:1 and from the hover fill by 1.20:1.

What does not follow the accent: the greys; the red, green and blue of channels in histograms,
curves and markers; the yellow line of no change in the plot of a curve; problems and warnings
(orange); the tint of the selection overlay, which the user chooses; the white and black of handles and dashed outlines on images; and the program's
icon. In the curves and histograms the accent marks the chosen point and the focus next to the
channel colours. Teal lies between their green and blue, but stays apart from both (CIEDE2000
19 from the green, 37 from the blue; violet was 13 from the blue), and the chosen point is also
told by its size and ring, so the accent is kept there.

## It must always be clear what a process will change

- The target is named in the target line of a process window, directly above its buttons: the
  target symbol, "Target: *image* › *layer*" (the layer only with more than one) and, muted,
  "follows the active image". The apply button reads only "Apply" ("Select" for a process that
  makes a selection); its tooltip says the whole of it, "Apply to *image* › *layer*", with the
  image's file. Where the line is narrow the muted words give way first, then the image's name is
  cut in its middle; the end of the line (layer, mask, selection, pin) stays.
- A pin at the right end of the target line fixes the target: pinned, the line reads "Target:
  *image* · pinned" and the window keeps acting on that image whichever image is active, on the
  layer chosen in that image's layers panel. Released, or once the image is closed (the window's
  message line says so), the window follows the active image again. The pin belongs to the window
  and is not kept for the next start. A window bound to an adjustment layer has no pin; its line
  reads "Bound to *image* › *layer*", muted "adjustment layer, acts at once". Without an image the
  line reads "Target: no image is open".
- In an image with more than one pixel layer the layer part of the target line is a small
  chooser in the line itself: the active layer's name, or "All layers (3)". All layers applies
  the process to the pixels of every pixel layer as one step of the history, which one undo
  takes back: hidden layers and layers in groups included, adjustment layers skipped, masks
  untouched, the selection limiting every layer alike, and a process that measures the image
  measures each layer for itself (the chooser's help says so). The apply button's tooltip names
  it ("Apply to *image* › all 3 layers"). The choice belongs to the window as the pin does: it
  starts at the active layer, falls back to it when the window's image changes or the choice is
  no longer offered, and is not kept for the next start; a process icon (Keep as Icon) does not
  carry it, and a process without a window acts on the active layer. Where all layers make no
  sense the chooser is shown but disabled, naming what the process acts on, and its tip says
  why: a process that makes a selection (it reads the composite), one that changes only the
  header, one that changes the size or always acts on every layer, as Convert to sRGB does (it
  acts on every layer already), a window bound to an adjustment layer, Edit Mask, or a
  Result that makes new images. The preview of all layers
  shows the composite with every layer processed, computed as Apply computes it: about as long
  as applying, one run of the process per pixel layer, after a reduced first pass as for one
  layer.
- In the plot of a curve the line of no change, where output equals input, is dashed in a yellow
  of its own (`guide_colour`, at 3:1 or more on the field of the plot in both themes, less where a
  range dims it): the grid is grey, the curve has the text colour and the channels are red, green
  and blue.
- A preview is marked by form as well as by colour: a dashed border in the accent colour and the
  words "not applied". Colour alone is not enough. The words say what is shown: "computing" before
  the first result, "(updating)" while a newer one is computed, and, while only the pixels in view
  are computed, "(for the view; the whole image follows)" or, below 50 % or at a reduced preview
  resolution, where the means of blocks of 4 × 4 pixels are shown, which are exact nowhere,
  "(reduced to 1/4 for the view; the exact one follows)"; a process that scales on a reduced
  copy, "(reduced to 1/4, lengths scaled; the exact one follows)"; where a stretch above the
  change ran with what it measured before the change, "(for the view, approximate; the exact one
  follows)" or "(reduced to 1/4 for the view, approximate; the exact one follows)", and the
  readout says "reduced preview". No word calls a reduced picture exact. Where the full preview
  waits to be asked for, the words end "Full Preview for the exact one" instead. The title bar
  then reads "preview 1/4 of 6000 × 4000", and the process window says the same, short and quiet,
  in its message line while that has no message ("Preview: reduced to 1/4; full follows."); while
  the full preview waits to be asked for, Full Preview stands beside the Preview switch, where the
  busy indicator is still.
- The program does not convert the colours of an image on its own. An image whose colour profile is
  not sRGB looks wrong, and the program says so when it opens: in the console and the status line,
  and for a stretched image in one message box for all images that arrive while it is open, with
  **Convert to sRGB** (German: "Nach sRGB umwandeln") and **Leave as It Is** (German: "So lassen"),
  which Escape chooses. Nothing is offered where the conversion does not fit, as for an image that
  looks linear, nor asked again for a project or an image that a workspace brings back. An image
  without a problem is not mentioned. What the program only judges, it says as a judgement ("looks
  linear") and names the way for whoever knows better.
- An active selection is marked the same way: words at the bottom left of the image ("Selection
  on", "inverted", "off") with a dashed frame, in the title bar of its window and in the window's
  title, and the target line reads "Target: *image* through the selection". The title bar
  keeps the selection symbol at the right even when space is tight. An enabled selection
  has an accent fill, a disabled one a neutral fill and a preview a dashed outline.
  Hiding the overlay leaves this status visible. A click switches the selection off or on,
  and a right-click opens the Selection menu for the image. A preview only offers the menu.

## Easy to learn

- Help › Tutorials and the link on the empty workspace open a picker. It shows a title,
  description and completion status for each tutorial. Completion is stored locally when the
  last required task succeeds. An optional exercise has no effect on that status. The current
  tutorial can continue while its practice image is open.
- Choosing a tutorial opens the Learn panel above Processes in the default arrangement, with
  a simulated practice image. Each step has a progress segment. A gold frame with a dark rim
  marks the next control in both themes and follows a menu title to its entry when opened.
  The centre stays clear so the control remains legible. The Next button gets the same frame
  as soon as it is enabled, even when an optional control is still marked. Close gets a frame
  at the end of each tutorial and the optional exercise. The frames take no clicks or focus
  and disappear when the panel folds or hides. The panel follows only the practice image and
  pauses when a different one is active. Each step gives an action and explains the result when
  it is visible. The user chooses when to move on. Going back changes
  the instructions alone. Starting again opens a fresh simulation and keeps the previous one.
- The first two tutorials teach navigation on a visible star field. The first frames the view
  and checks that dragging moves the image. The second frames each of the four view buttons
  on the left strip. Clicking the indicated button counts even when the zoom already matches.
  The frame then follows the name tab to Duplicate and moves to the copy for renaming.
  Dragging the tab onto the empty workspace also counts. The copy needs a new, accepted name.
  Both exercises leave the image history empty.
- When the nebula tutorial asks for Display Stretch, the gold frame also marks the switch
  in the practice image’s title bar. Click it to toggle the view or right-click to adjust it.
  In a narrow window the readout gives way to the switch during these steps if the switch
  fits. The View menu remains available throughout.
- The masks exercise starts with one layer and an active selection. The learner duplicates
  the layer and turns the selection into a mask on the copy. This clears the selection in the
  same undoable step. Histogram Stretch changes the pixels of the whole copy. Disabling the
  mask reveals the stretched sky. Hiding or showing the tint changes only the view.
  The exercise keeps the chosen overlay colour and opacity.
- The stacking exercise uses the Preprocessing window with a separate set of simulated frames
  and a temporary output folder. Next and Back show the first light, dark, bias and flat
  with individual display stretches and expand the matching groups. Instructions above the
  pages then follow the highlighted rows, starting with Masters. The run must produce a stack
  and the learner must open it to complete the tutorial.
- View › Workflows shows the active image's ordered groups and pending steps. Applying a guided
  step marks it done. Undo and redo follow the matching history entry. Users may skip, reopen
  or complete steps manually. A saved project keeps its own copy of the workflow.
  Changing the method in a guided window keeps the step and its target. A step bound to one
  layer or mask cannot use Apply to All Fields. If the target is missing or ambiguous, the
  editor keeps the binding until the user chooses another target or selects Active target.
- History shows saved steps above the state at which undo starts. A saved step can supply its
  settings. The plus button captures a numbered snapshot immediately. A tinted row with a
  diamond marks it in the list. Arrow keys skip these markers. Restoring a snapshot keeps the
  previous state as another snapshot. Recomputing through a later step requires an explicit
  request and opens a separate image.
- A process window opens with an "Auto" button and one or two sliders. Everything else is folded
  away.
- A process without settings, such as Invert, has no process window to set it up, since the window
  would hold only its Apply button. Choosing it in the Process menu, in the tool panel or by its
  shortcut (Ctrl+I for Invert) applies it at once to what processes act on in the active image (the
  active layer, or its mask with Edit Mask, through the selection), as one step that undo takes
  back; the status line says what was done and the console records it. Dragged from the tool panel
  onto an image it is applied to that image, and a double-click on its process icon applies the
  icon, whose menu then offers Apply rather than Open. Its entry is one action wherever the menus
  list it, with its shortcut beside it, and is disabled, with the reason as its tip, while no image
  is open, while a step runs on the active image and where there is no target. Its window opens only
  for an adjustment layer of it, where it names the layer and flattens it; a step of it in the
  history has no settings to open again. A process that runs an external program or a script keeps
  its window even without settings, for its progress and Cancel.
- A process with many settings shows them in a few sections of related settings, each under a
  section title with a fold arrow on the bar colour (see Look). A click on the title or the
  arrow, or Space or Enter while it has the focus, folds the section to its title and unfolds it
  again, the rows below it sliding to their places in 120 milliseconds; Tab reaches it as it
  reaches the controls. A process of a few settings has no sections. Titles are short and plain,
  in title case like the labels, and never repeat the label of a row in them. A folded section
  may say at the right of its title, quiet and short, what holds in it, also what "Automatic"
  gives ("automatic: per channel · trimmed 5 %"); an open one says nothing there.
- A section of settings that most images need at their defaults starts folded; settings of that
  kind outside a section are kept at the end under "Fine tuning", folded. A section also starts
  folded where the window would not fit a screen of 768 pixels with it open, and the settings
  can be reached another way: the points of the hyperbolic stretch, which have handles on its
  histogram. Such a section is open where the workspace has the room for the window with it;
  unfolded where it has not, the settings scroll (see Windows and panels).
- The window remembers which sections the user folded, per process, also at the next start;
  Reset changes the settings, not the sections. A step opened from the history unfolds the
  sections whose settings differ from their defaults.
- All sections share their columns: labels, number fields and sliders line up from one section
  to the next and stay in place when a section folds. A row reads label, number, slider: the
  number fields of a window have one width, the widest any of them needs for the longest value of
  its range, with the digits at the right, and the sliders take the rest of the row. Check boxes,
  choices and other controls start at the left edge of the numbers. The rows of settings lie
  closer together than other forms (4 pixels instead of 12); the controls keep their size.
- Multiscale Detail puts the three settings of each scale on one row, with the amount plotted
  above. Tint marks changed settings and a bar marks a scale that contributes to the result.
  The threshold alone does nothing. Noise reduction is a percentage and needs a positive
  threshold. Removing a scale disables both noise settings. Protect stars needs a positive
  amount on at least one enabled scale. The buttons of the presets lie below the plot and
  replace the settings of all scales.
- Unticking a scale keeps its settings in the window. Apply and process icons take zeroes for
  it. The arrow resets one row. The eye shows the original scale in isolation with zero at
  middle grey. Editing a setting, clicking the eye again or turning off Preview leaves that
  view. Apply always uses the enabled rows and the chosen result. Adjustment layers have no
  separate preview, so their eyes are disabled.
- A setting that the current choices do not use keeps its value and stays in its place, disabled, or
  is hidden where its declaration says so; its help says when it applies.
- A command that takes another open image (Selection from Image, New Layer from Another Image)
  lists every other open image; one that does not fit stays listed, disabled, and says why. New
  Layer from Another Image is disabled, with the reason as its tip, when none fits.
- A window of frames that asks for exactly one image file (a master of Calibration, the reference
  of Local Normalisation and of Star Alignment) takes an open image in its place: Choose... lists
  the open images by name, and the field shows "M31 (open image)", never a path. The run takes the
  image as it is when it starts and names it by its name; closed, the image stays named
  "M31 (not open)" and the run is refused with that reason. Lists of frames take open images too
  (Add Open Images...), under their names; the list of Drizzle Integration comes from its
  registration record and holds files only.
- A layer made by a command of the Layer menu starts Normal and opaque, whatever it holds: the
  program does not guess how a layer is meant to mix (the stars a star removal keeps as a layer
  get the mode chosen in its window). Where a mode is the usual one for a purpose (Add for stars
  over a linear starless image, Screen over a stretched one), the tips of the blend mode control
  say so. Every mode in the list has a tip of one plain sentence on what it does to the picture
  below, and separators divide the list into the groups of the engine (darkening, lightening,
  contrast, difference, colour).
- A window explains the control under the pointer in its tooltip, so that the explanation takes
  no room: what the control says of itself first (such as why it cannot act now), then what it
  does, the same text once. What a process does is in the tooltip of the help button "?", and in
  a window without one where the pointer rests on an empty part. The side panels explain their
  rows and lists the same way. The keyboard focus shows no explanation.
  Messages of a tool window that come and go share one place of fixed height, so that the window
  keeps its size and its buttons stay where they are.
- A text that changes while a window is used (an explanation, a problem, a message, a state, a
  hint, a progress) never resizes the window or moves a control. Its place is as wide as the
  layout makes it and as high as a stated number of lines or as the tallest of the texts it can
  show, measured at that width in the texts as translated; it is measured again when the width,
  the font or the style changes, never when the text does. A text longer than its place is cut at
  the end of its last line with an ellipsis and can be read whole in its tooltip. **Show All**
  (German: "Alles anzeigen") stands after the ellipsis, in the colour of links; a click on the
  text opens it whole in front of the window, to select and copy, since a window of a fixed size
  cannot be made larger for it. A click beside it or Escape closes it. A place whose click has a
  meaning of its own that leads to the whole text offers no Show All. The marks over an image cut
  the message of a step and the reason of a failed preview after three lines in the same way, with
  Show All in the white of their words. A line shown only at times keeps its room while it is
  hidden (it shares the fixed place of the messages), or stands where it takes room from a list
  rather than moving the buttons under the pointer.
  Showing or hiding rows, folding a section and switching to another panel change a window as
  before. The transition of a fold is drawn inside the settings alone, below the section's
  title: the window takes its new size at once, as without it, so that its buttons move once and
  never during the transition, and nothing above the folded rows moves.
- A run that waits for the network shows what it waits for and how far it is: the stage in words,
  the request k of n with what it asks for (such as the magnitude limit), what has arrived so far
  (stars, bytes), what came from the cache or a local copy instead, and the time since it started.
  The text wraps rather than being cut. The bar counts what can be counted and only moves where
  nothing can, such as an answer that does not announce its length. The place of the text keeps
  the room of its longest wording with the largest figures, so that the window keeps its size.
- The main window has one status line at the bottom for its hints and explanations, instead of
  rows and boxes of their own: a message (the result of an action, or a problem, said in words) for
  its time; otherwise what is under the pointer or has the keyboard focus explains itself there
  (menu entries, the tools of the tool bars, the rows of the side panels); otherwise, at rest,
  the hint of the active tool. An explanation goes when the pointer leaves and never wipes out a
  message. A text too long for the line is cut at its end and can be read whole in its tooltip.
- A form whose settings hold for many things and can differ for one shows **Settings for**
  above it (German: "Einstellungen für"). A value that differs for the one shown is an **own
  setting** (German: "eigene Einstellung"), marked before its label by a filled diamond in the
  text colour (form, not colour: the accent is not for it), with the value for all in
  its tooltip; its label's menu has **As for All**, and **All as for All** stands beside the
  chooser. Changing a value for all leaves own settings alone.
- Findings before a long run are listed under Problems, Warnings and Notes, each with its place,
  to which a double-click or Enter goes; problems keep the primary button disabled, warnings do
  not, and the line above the command row names the first problem.
- The steps of a long run are a tree under their parts with their frames, state (waiting, running,
  done, partly done, failed, not run, cancelled), time and report; "not run" always with its
  reason.

## Names

- The list of steps is the **history log** (German: "Protokoll"). "Verlauf" is avoided in German
  because it also means gradient.
- A **selection** (German: "Auswahl") limits where a process acts. A **layer mask** (German:
  "Ebenenmaske") controls the visibility of a layer. The two are never mixed.
- Three commands invert, each named after what it inverts: **Invert** (Process menu, Ctrl+I) the
  image, or the mask with Edit Mask, where the selection selects; **Invert Selection**
  (Selection menu) the selection, leaving the image; **Invert Mask** (Layer menu) the mask of the
  active layer. Their tips say so.
- The **selection overlay** (German: "Auswahlüberlagerung") shows the selection over the image: a
  tint over what it protects (its colour and its opacity are chosen in the Selection menu), or
  the selection alone as grey. It is a way of looking, not a step.
  Without a selection it shows the active layer's mask, including while editing pixels.
  A selection takes precedence unless the mask is the editing target. The mark at the bottom
  left names the layer and says when its mask is switched off. Converting a selection into a
  mask preserves the overlay setting, including an explicit choice to hide it.
  **Hide Mask** and **Show Mask** override the overlay for one layer until the next overlay
  choice in the Selection menu. **Edit Mask** selects the editing target. **Disable Mask**
  and **Enable Mask** control the mask's effect on the composite.
- A **mask image** (German: "Maskenbild") is an ordinary grey image, white where it selects or
  shows, made from a selection (Select Stars or Select by Range with the Result "Make a mask
  image", Selection › Selection as Image) to be worked on as any image. Attached to a layer it
  becomes a layer mask, attached to an image its selection; it stays an image of its own, and the
  words never call it a selection or a layer mask.
- **Favourites** (German: "Favoriten") are what the user keeps at hand, in the user's order and
  under the user's names where names can be given: processes in the process panel, folders in
  the File Browser. Added by "Add to Favourites", taken out by "Remove from Favourites", ordered
  by Move Up and Move Down; never "pinned", which says that a window keeps its target image.
- The **arrangement** (German: "Anordnung") of the preprocessing window is what the user
  put together there: the frames and their kinds, the choices of masters, the names of targets,
  the references chosen, the settings of the processes and the output folder. It is saved and
  loaded as a file of its own.
- The arrangement of the main window (where its panels and tool bars are, and their sizes) is
  **locked** by View › **Lock Arrangement** (German: "Anordnung sperren"; locked: "gesperrt"; the
  German entry has no mnemonic, since every one of its letters is taken in the View menu, and
  "geschützt" is what a selection leaves untouched). Locking holds
  and never hides: what is locked is still shown, folded, unfolded and chosen.
- The **preview resolution** (German: "Vorschauauflösung") is how finely a preview follows a
  change: Automatic (about as many pixels as the view shows, the default), Full, 1/2, 1/4 or 1/8.
  It is chosen in View › Preview Resolution and holds for all windows and images and the next
  start; it acts on the processes that can be previewed on a **reduced preview** (German:
  "verkleinerte Vorschau"). A reduced preview is either *reduced for the view*, the means of
  blocks of k × k pixels of the part shown, which look as the result does at that zoom, or
  *reduced with lengths scaled*, about what the result looks like; the words say which and never
  call it the result or exact. **Full Preview** (German: "Volle Vorschau") asks for the whole
  image at full resolution where it does not follow on its own.
- A **target** (German: "Objekt") is what a light shows; its lights of every filter and night are
  registered onto one **reference** (German: "Referenz"), a light of the target, so that its
  **stacks** (German: "Stacks"), one per filter and exposure, lie on each other pixel for
  pixel.
- **Channels separately** (German: "Kanäle einzeln") is the option of Star Alignment that aligns
  the **colour channels** (German: "Farbkanäle") of colour frames each by itself onto the
  reference's green. Per frame and channel it reports the **shift** (German: "Verschiebung") and the
  **scale** (German: "Skalierung") against the **frame's transformation** (German: "Transformation
  der Aufnahme"); a channel with too few stars **keeps the frame's transformation** (German:
  "behält die Transformation der Aufnahme"). The causes are named as the user knows them: the
  **dispersion of the air** (German: "Dispersion der Luft") and the **lateral colour** (German:
  "Farbquerfehler") of the optics; never "correction of chromatic aberration", which would promise
  more than a shift and a scale.
- **Annotation** (German: "Beschriftung") is the process, and the adjustment layer, that draws
  into a solved picture what it shows. Its parts: a **marker** (German: "Markierung"), the shape
  around an object whose form and colour tell the kind; a **label** (German: "Bezeichnung"), the
  designation and the name beside it, joined by a **leader** (German: "Hinweislinie") where it
  stands further away; a **region label** (German: "Gebietsname"), the name in spaced capitals
  across an object larger than the picture; the **coordinate grid** (German: "Koordinatennetz") of
  right ascension and declination; the **compass** (German: "Kompass"), north and east; the
  **scale bar** (German: "Maßstab"); the **caption** (German: "Bildunterschrift"), the band with
  the field's data, the **legend** (German: "Legende") of the markers and the credit line; the
  **constellation borders** (German: "Sternbildgrenzen") and **constellation names** (German:
  "Sternbildnamen"); the **constellation lines** (German: "Sternbildlinien"), the stick figures
  that join a constellation's stars, kept in the setting **Figures** (German: "Figuren"), and
  their set in Catalogues, **Figure lines of the constellations** (German: "Figurenlinien der
  Sternbilder"). A **joint marker** (German: "gemeinsame Markierung") stands for objects of
  about one size whose markers overlap, under one label. The **style** (German: "Stil"; parameter
  `style`) is **Quiet** (`quiet`, German: "Ruhig"), **Poster** (`poster`, German: "Plakat") or
  **Chart** (`chart`, German: "Karte"). Poster's names stand as **callouts** (German:
  "Randbeschriftungen") in the **margins** (German: "Ränder") around the **frame** (German:
  "Bildrahmen"), each joined by a **leader** (German: "Hinweislinie", as in Quiet) that bends once
  at the frame; its grid is **ticks** (German: "Teilstriche") on the frame. Chart's markers are
  **symbols** (German: "Symbole"), each with the **mark** (German: "Farbpunkt") of its colour
  before the label. "Label" never means a text of the user
  interface in its words; "object catalogue" is the catalogue of objects and star names it reads,
  the "star catalogue" stays the Gaia catalogue. The further catalogues it can draw are
  **catalogues** (German: "Kataloge") in the window, "optional sets" only in the code and the
  command line's `--set`; each is named by its author or its usual short name (Sharpless,
  Lynds, Barnard, van den Bergh, Arp, Hickson, UGC, Abell, Strasbourg-ESO).
- A **mosaic** (German: "Mosaik") joins **fields** (German: "Felder"), plate-solved images of
  neighbouring parts of the sky, on one **sky grid** (German: "Himmelsraster"): one projection
  with one centre, scale and rotation, of which each field keeps its **box** (German: "Kasten").
  The steps are named for what they do: **Reproject to Sky Grid** and **Join Fields**, in the
  group Mosaic. "Field" is the word because a field of view is what a frame shows; "panel"
  already names the side panels of the window and "tile" suggests pieces that touch without
  overlapping. Texts about mosaics call the colour pattern of a sensor the "colour filter array",
  so that "mosaic" means one thing there. The alternatives weighed for the processes
  were "Align by Solution" (the reprojection also aligns images of one target, which its help
  says, but the name would hide the grid) and "Sky Mosaic" or "Mosaic Join" (both name the
  result rather than the step). The names are constants in `starbench/sky_mosaic.h`, so that a
  rename is one change there besides the texts that explain them.
- **Match Fields** (German: "Felder angleichen") stands between the two in the group Mosaic. A
  field's correction is its **gain** (German: "Verstärkung"), a factor per channel, and its
  **background** (German: "Hintergrund"), an offset, a plane or a gently curved surface; the
  **reference** (German: "Referenzfeld") is the field that keeps its values. A term that no
  overlap pins is **held** (German: "festgehalten"): at 1 for a gain, at 0 for a slope; the
  table and the console say "held", never "fixed" or "frozen". The **step** (German: "Stufe")
  of an overlap is the difference of its two fields in units of their noise, the same figure Join
  Fields reports; a field's **misfit** (German: "Restabweichung") is how far its overlaps still
  differ after the matching, in the same units. Fields that overlap none of the others form a
  **group** (German: "Gruppe") of their own. The alternatives weighed were "Normalise Fields"
  (normalisation already names the step of integration that scales frames) and "Mosaic
  Gradient" (the process matches brightness too, and Gradient Removal takes the gradient all
  fields share). The name is a constant in `starbench/field_matching.h`.
- A field's **placement** (German: "Lage") is where its content lands on the sky grid: **As
  solved**, **Refined from overlap stars** (German: "Aus Sternen der Überlappungen verfeinert")
  or **Recorded** (German: "Aufgezeichnet"), the corrections an applied step keeps. A field's
  **correction** (German: "Korrektur") is the small displacement the refinement gives it; a
  **star pair** (German: "Sternpaar") is one star measured in both fields of an overlap, and an
  overlap whose pairs still lie apart after the refinement **disagrees** (German: "passt nicht"),
  as in Match Fields. **Keep in place** (German: "Festhalten") chooses what a correction common
  to all fields does; its choices say "the mean of the fields" and "the most connected field",
  not "gauge", which stays a word of the code and of `docs/methods/mosaic-placement.md`. "Refined" was
  chosen over "aligned" (alignment is the registration of frames of one target) and "adjusted"
  (too vague to say that stars are used).
- Join Fields' **Seam** (German: "Naht") is **Feathered mean** (German: "Gewichtetes Mittel")
  or **Seam lines** (German: "Nahtlinien"): each pixel of an overlap from one field, the fields
  mixed only in the **band** (German: "Band") across each line. "Seam" also names the visible
  step between fields that the matching takes away; the help says "seam line" for the line the
  join chooses, so the two do not mix.
- Match Fields' Reference **Catalogue stars** (German: "Katalogsterne") ties every gain to the
  stars of the star catalogue; the console gives per field the catalogue stars that measured its
  gain, and a field the catalogue cannot measure is **refused** (German: "abgelehnt") with what
  to do, never matched another way. "Anchor" stays a word of the code.
- Field Illumination's Situation **Stack** (German: "Stack") is any image combined from
  frames: an integration, a drizzle integration or a joined mosaic, of Starbench or another
  program; the verdict says "stack" and "its frames", never "master light", which names a stack
  only in the headers of other programs. Its **zero point** (German: "Nullpunkt") is the level
  the stack has where no light fell; the verdict says it is not known rather than asking for a
  bias. The flat of a corrected image or a stack is **its master flat**; Flat's entry **Look for
  it** (German: "Suchen") looks for it, and the words of where it came from are fixed: **named by
  the image's HISTORY**, **found beside the image**, **found in the subfolder ... beside the
  image**, **found in the folder above the image's**, **found in the subfolder ... of the folder
  above the image's**, and **chosen** (German: "benannt von der HISTORY des Bildes",
  "neben dem Bild gefunden", "im Ordner darüber gefunden", "gewählt"). A file the search lists
  is a flat that **fits** (German: "passt") the image; one that does not is **refused**
  (German: "abgelehnt") with its reason, as in Match Fields. "Found" never stands for a flat the
  user chose, and "guessed" is not used: of several that fit, none is taken.
- **Frame Review** (German: "Bildsichtung"; the button **Review...**, German: "Sichten...") is the
  view for looking through frames before stacking. It names the task, not a tool of another
  program; "blink" was weighed and left out as its name, because it names one way of looking
  (flicking between two frames) rather than the review with numbers and marks. It is a search
  word of its entry only (German as well: "blink"), since users who know such a tool by that name
  look for it so. The review shows its **own list** (German: "eigene Liste") or **the list of**
  a window (German: "die Liste von", "die Liste von Integration"); frames are added (**Add
  Files...**, **Add Folder...**, German: "Dateien hinzufügen...", "Ordner hinzufügen...") and
  taken **out of the review** (German: "aus der Sichtung genommen") by **Remove Selected**
  (German: "Auswahl entfernen") and **Clear** (German: "Leeren"), never deleted. Its questions
  answer **Add** or **Cancel** (German: "Hinzufügen", "Abbrechen") and **Replace** or **Keep Own
  List** (German: "Ersetzen", "Eigene Liste behalten"); "Keep" alone is not used there, since
  "kept" is the mark of a frame. A frame the user leaves out
  there is **rejected** (German: "aussortiert")
  and the others are **kept** (German: "behalten"); the count says "12 of 80 kept". "Rejected"
  in Integration means samples left out by pixel rejection; the texts of the review always say
  "rejected frame" or "rejected file", never "rejection", and Integration's texts never say
  "rejected frame". The subfolder the rejected files can be moved into is **rejected** by
  default. The **reference** (German: "Referenz") of the review is the frame whose stretch is the
  one for all and that C shows; it is not the reference of registration, which the review never
  sets. The stretches are **One for all** (German: "Eine
  für alle") and **Each frame** (German: "Jede Aufnahme"); a mosaic is shown in **Grey** or **Quick
  colour** (German: "Grau", "Schnelle Farbe").
- Dynamic Range Compression's **Smoothing** (German: "Glättung") is **Wavelets** (German:
  "Wavelets") or **Medians** (German: "Mediane"): how the surroundings of each pixel are found at
  each scale. The texts say "median of a disc" and "multiscale median transform" for what the
  second does, never "median filter" alone (which names one window of one size), and keep
  "Layers" for the number of scales of either.
- Curves' **Range** (German: "Bereich") limits all curves to a range of tones: **Lower limit**
  and **Upper limit** (German: "Untergrenze", "Obergrenze"), **Softness** (German: "Weichheit"),
  **Limit by** (German: "Begrenzen nach", the choices of Range Selection's Select by) and
  **Invert Range** (German: "Bereich umkehren"), with **Reset Range** (German: "Bereich
  zurücksetzen") and **Show Range** (German: "Bereich zeigen"). "Range" rather than "mask":
  nothing is stored as a mask and no layer mask is made; Range Selection makes a selection
  from the same numbers where the edge is to be blurred. The range is set where the curve is
  drawn: two small handles in a band below the plot, on its horizontal axis, a drag of one
  moving its limit and, with Shift, the softness, and the plot dimmed with the panel's colour
  where the curves act less, so the soft edges show as a fade. At the defaults only the two
  handles, quiet at the ends of the axis, are new; the section Range starts folded, since the
  handles reach it as well, and its rows give the exact numbers and the keyboard. Show Range
  shows where the range acts with the selection overlay (the protected part tinted), as the
  preview of a selection does; a window of an adjustment layer, which previews nothing, does not
  offer it.
- Flux Calibration's result is a **zero point** per channel (German: "Nullpunkt"), always with
  **AB** and in **magnitudes**, and its **factor** (German: "Faktor") in **janskys per unit** of
  the summed samples; "zero point" here is never the level of no light of Field Illumination,
  whose verdict says "the stack's zero point". The brightness of an area is **surface
  brightness** (German: "Flächenhelligkeit") in **mag/arcsec²**, of the sky **the sky's
  brightness** (German: "Himmelshelligkeit"); "calibrated" alone is not used for it, since
  calibration names the frames' darks and flats. The samples scaled by it are in **Jy/arcsec²**.
- **Detail-Preserving Stretch** (German: "Detailerhaltender Stretch") takes a linear image to
  finished tones in one step with a curve that adapts to the surroundings of each pixel; the
  name says what it gives (the structure of bright parts kept), not how (no "multiscale" or
  "adaptive" in the name). Its
  **Highlight protection** (German: "Lichterschutz") says how far bright surroundings adapt the
  curve, **Contrast recovery** (German: "Kontrastrückgewinnung") how much of the plain stretch's
  contrast areas of medium brightness keep, **Scale separation** (German: "Skalentrennung") the
  largest scale of the surroundings in layers; **Background target** and **Shadow clipping** are
  those of Statistical Stretch. The texts say **surroundings** (German: "Umgebung") for what the
  curve follows, never "local mean" or "adaptation level", which stay words of the code.
- **Gradient Removal by Reference** (German: "Gradientenentfernung mit Referenzbild") is the method
  **By reference** in the window of Gradient Removal and has no entry of its own in the group
  Background. It is named for what it does and with what, so that the two are told apart. Its
  **reference** (German: "Referenzbild") is the other image of the same sky, never "survey" (most
  references are the user's own wide-field frames) nor "template"; its **scale** (German: "Maßstab
  der Referenz", in the texts "scale") is the factor between the two, never "gain" or "weight",
  which name other things; its **coverage** (German: "Abdeckung") is the share of the image the
  reference covers, and the **field ratio** (German: "Feldverhältnis") how many times as wide the
  reference's field is. The alternatives weighed were "Reference Gradient Removal" (reads as
  removing the reference's gradient, which Reference gradient does as one of its settings) and
  "Survey Gradient Removal" (too narrow, see above). Its setting **Reference** (German: "Referenz")
  chooses between **Image** (German: "Bild"), an open image, and the **H-alpha all-sky map**
  (German: "H-Alpha-Himmelskarte"), the composite map of Finkbeiner (2003); the texts call it "the
  H-alpha all-sky map" and name its source once, never "MARS", "template" or the identifier of its
  HiPS outside the credits. What the step fetches is a **cutout** (German: "Ausschnitt") of the map
  for the image's field from **hips2fits at the CDS** (German: "hips2fits am CDS"), kept in the
  **cache** (German: "Cache") of the star catalogue; the map's **resolution** (German: "Auflösung",
  "6'" or "about 1 degree") is what it resolves, never "beam" in the texts (BMAJ stays a keyword).
  The **surveys** (German: "Durchmusterungen") are VTSS, SHASSA and WHAM, named as such only where
  the texts say where the map is fine or coarse.
- The **area all frames cover** (German: "der von allen Aufnahmen abgedeckte Bereich") is the
  largest upright rectangle of a stack in which the frames have data; Crop's button **To the Area
  All Frames Cover** (German: "Auf den von allen Aufnahmen abgedeckten Bereich") takes it, and
  Integration's and Drizzle Integration's **Crop to the area all frames cover** (German: "Auf den
  von allen Aufnahmen abgedeckten Bereich zuschneiden") and **Frames for the area** (German:
  "Aufnahmen für den Bereich") set it. "All" stays although the share may be below 1: the share is
  said
  beside it ("11 of the 12 frames"). The words weighed and left out were "autocrop" (says how,
  not what), "common area" (unclear what is common;
  it stays a word of the code and of the command line, `--common-area`) and "overlap" (two
  frames overlap, a stack does not). A pixel there **has data** (German: "hat Daten") from a
  frame; a border is **without a value** (German: "ohne Wert") for NaN and **of exactly 0**
  (German: "genau 0") for zeros, never "empty" or "black" alone, which black sky also is.
- **Line Pattern Removal** (German: "Linienmusterentfernung") removes offsets of whole rows and
  columns of the sensor; its section of Cosmetic Correction is **Line Pattern** (German:
  "Linienmuster") with **Remove line pattern** (German: "Linienmuster entfernen"). A **line**
  (German: "Linie") is a row (German: "Zeile") or a column (German: "Spalte"), the same word for
  both, so that the name covers them; **banding** (German: "Streifenbildung") is the word users
  search for and stands in the description, not in the name, because it suggests rows only and a
  camera fault. **Partly defective lines** (German: "Teilweise fehlerhafte Linien") are lines
  whose offset changes part way, never "bad columns", which are defects of Cosmetic Correction;
  **Step limit** (German: "Stufengrenze") says how certain such a change must be, **Pieces along
  a line** (German: "Abschnitte je Linie") follow an offset that changes gradually, **Object
  limit** (German: "Objektgrenze") what is left out as an object, **Background scale** (German:
  "Hintergrundmaßstab") as in Gradient Removal, and **Each colour on its own** (German: "Jede
  Farbe für sich") the measurement of a raw colour frame colour by colour. Its Result **Line
  pattern** (German: "Linienmuster") shows what is subtracted, as Gradient Removal's
  Background model does. The alternatives weighed were "Banding Reduction" (rows only, and
  "reduction" suggests a part is left on purpose) and "Line Defect Repair" (reads as replacing
  pixels, which Cosmetic Correction does).
- **Find defects that recur in the frames** (German: "Wiederkehrende Defekte der Aufnahmen
  finden"; in Calibration and Preprocessing **Find defects that recur in the lights**, German:
  "Wiederkehrende Defekte der Lights finden") finds the hot and cold pixels that stand out at the
  same place in nearly every frame of the run, from their average; it stands beside **Find
  defects in each frame**, whose words it shares, and its report names them **defects that
  recur** (German: "wiederkehrende Defekte"). The alternatives weighed were "series" (a word of
  the code and of the command line, `--no-series`, not of the windows), "persistent" (sounds like
  a setting that is kept) and "fixed-pattern" (a term of sensor makers that also covers the
  offsets of Line Pattern).
- **Line Profile** (German: "Helligkeitsprofil") is the window that shows the values along a line.
  The German name says what is shown, since "Linienprofil" also means the profile of a spectral
  line.

## Windows and panels

- Image windows float inside the workspace. Process windows are windows of their own: several
  can be open at once, they do not dock, and they can lie over the workspace, beside the main
  window or on another screen. The other tool windows that are no dialogs open the same way:
  Plate Solve, Combine Channels, Split Channels, Preprocessing, Calibration, Local Normalisation,
  Integration, Statistics, Line Profile, Star Measurement, Aberration Inspector and the program
  log (Help › Show Program Log). Image windows stay in the workspace, which is where the image is
  worked on. The panels and the tool
  bars can leave the main window too.
- An open process window that lies wholly within the visible workspace belongs to the workspace:
  it stacks with the image windows by activation, so that a click on an image brings the image in
  front of it and a click on the process window brings it back, as does calling it again (its
  entry in the Process menu or the tool panel for a window that opens once, the layers panel, a
  process icon). It stays where it was put in the visible workspace: scrolling does not move it,
  and a workspace that becomes smaller moves it in as far as needed and lets it back when it
  grows again. A process window that lies beside the main window or on another screen floats: it
  stays above the main window but never above other programs, has no entry of its own in the
  task bar, hides while the main window is minimised and comes back with it. Which of the two it
  is changes only when it is moved by its bar: it floats as soon as the drag takes it beyond the
  workspace, and it joins the workspace when it is let go wholly within it; it keeps its place on
  the screen, its size and everything in it (parameters, target, preview, sections, a running
  step, scroll positions, the keyboard focus). Opened or restored where its frame lies within the
  workspace it joins the workspace, a window whose height follows its contents also where it fits
  only once its settings scroll. Where the system places the windows itself (Wayland), the
  program cannot tell where a window lies, and every process window floats.
- Either way a process window closes with the program and looks and behaves the same: the
  program's own bar with its title, the accent line while it is active, and the buttons to
  minimise and close it (no maximise button), the bar's menu, moving, resizing,
  tooltips, status tips and dropped process icons. Being active, it does not change the active
  image, which it acts on and follows; the main window's shortcuts (undo, redo, the menus) keep
  working and act on the active image. File › Close closes it. Next Image and Previous Image pass
  it over. File › Close All Process Windows closes every process and tool window at once,
  floating, held or minimised, and File › Close All Images every image, asking once about the
  unsaved changes of all of them. A run or step that closing would cancel is named in the same one
  question, whose default keeps it running.
- Minimising a process window (the button of its bar, a double click on the bar, Minimise in the
  bar's menu, or View › Minimise Process Window, Ctrl+M, for the one in front) takes it off the
  screen and puts it on the workspace as a minimised window, in front of the images and of the
  open process windows as every minimised window is: where its bar was if that was over the
  workspace, otherwise where the user left it minimised the last time. Restoring that window in
  any way (a double click, its restore button, its menu, Ctrl+M while it is the active window of
  the workspace) brings it back at the place and size it had, in the workspace or floating as
  that place means. It keeps everything on the way (parameters, target, preview, sections, a
  running step). Process icons dropped on it, open or minimised, load their settings into it.
- The Preview of a process window has a key, Ctrl+P (View › **Preview On or Off**; German:
  "Vorschau ein oder aus"), for comparing before and after without reaching for the switch. It
  acts on the process window in front; while an image window is in front, on the process window
  whose Preview is on, or else on the one opened last that offers a preview. The switch's tip
  names the key. Ctrl+A is the same for the display stretch: it switches it on and off.
- A process icon applied to an image (dropped on it, or Apply in the icon's menu or by its key)
  runs in the window of its process, so that the progress bar, the percentage, what the step does
  and Cancel are in sight: an open window of the process that runs nothing is used, floating
  again if it was minimised and brought to the front, and the status line says that the icon's
  settings replaced its own; otherwise a new one opens. The window takes all of the icon's
  settings and is pinned to the image the icon is applied to. Icons applied together run one
  after the other, each in the window of its process, the window of the running step in front;
  the windows stay open afterwards with the result in their message line. A run stops at the
  first icon that fails, is refused (also by a dialog that comes before the run) or is cancelled
  in its window, and says which. An icon of a process without settings has no window and is
  applied at once. Calibration, Cosmetic Correction, Debayer, Star Alignment, Local
  Normalisation, Integration and Drizzle Integration, which work on files, Plate Solve and Display
  Stretch are kept
  as icons from their windows too (below); the other commands with
  windows of their own (the channel commands, Statistics, Line Profile, Star Measurement,
  Aberration Inspector) cannot be kept as icons. The MCP tools
  that apply processes open no windows.
- An icon of Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation,
  Integration or Drizzle Integration opens the one window of its command (a double-click, Enter,
  Open in its menu) with all
  of its settings; a window that is
  open takes them in place of its own, and the status line says so, as for an icon applied in an
  open process window. The files the icon holds take the place of the window's; where it holds none,
  the window's stay, but an icon of Integration without an output folder empties that field. A
  window that runs refuses them with a
  message, and a master the icon names that is not there is named in a message and stays in its
  field, where the window's problem line names it too. Dropped on its window, floating or minimised,
  the icon loads its settings there. It is never applied to an image: dropped on one, or applied
  from its menu (whose Apply is disabled and says "works on files") or among other icons, it is
  refused with the reason before anything runs. Renaming, duplicating, deleting, selecting, moving,
  saving and loading it work as for every icon; its tooltip lists the options and the window's other
  settings that differ from a new window's, a master by its path.
- An icon of Plate Solve keeps the search radius, the distortion order and the choice of Blind
  solve, and the centre and the scale only where the user gave them: what the window took from the
  image's header (or the
  image's own solution) is kept as "from the image", never as fixed numbers, so that the icon
  applied to another image takes that image's centre and scale, as the window does for a newly
  active image. Its tooltip says what comes from the image. Opened, it fills the window as icons
  of the other commands do, what it leaves to the image from the active image. It is applied to
  an image as a process icon is, in every way (dropped on the image, Apply in its menu, among
  other icons in order): the image becomes the active one, the window of Plate Solve opens or
  comes to the front with the icon's settings and solves it as Run does, with its progress,
  Cancel and result in sight; the solution is written as Run writes it, as a step of the
  history. Where Run would not start (no centre), or the solve fails or is cancelled, the window
  shows why as for Run; while another solve runs, the icon is refused and the window keeps that
  solve. The run of icons stops there with the same words.
- What a header suggests for settings is shown, not set: the colour calibration and Dual-Band
  Separation say in a line each what the header suggests for the camera and set it only with
  Take Suggestions. The one exception is what follows from the data alone and changes no result
  by itself (a colour camera from the mosaic pattern), taken only into a window whose settings
  nobody has changed, loaded from an icon or the history, or reset, and given back when the next
  image suggests nothing certain. Settings of an icon or a step are never changed by a suggestion.
- A process icon keeps everything its window was set to, in every way it is made (Keep as Icon,
  its handle dragged, the file of icons): the parameters, and the window's choices that are no
  parameters, what becomes of the part a star removal takes out and of the background Gradient
  Removal fits, and how a new selection combines. Left out are the strokes of a mask brush, which
  were painted on one image and are not written to a file of icons, and the copy of imported curves
  that a step keeps: an icon reads the curves anew. The history's "Open with These Settings" and
  "Keep as Icon" carry what became of the background too.
  Its tooltip lists them where they differ from a new window's.
- A process window opens with the defaults of its process, every time, also when a window of the
  process was set otherwise a moment ago: nearly every setting is chosen for one image (how far
  to stretch, how much noise to take out, where the background lies), so what suited the last
  image is a wrong start for the next one, and a window that silently opens with it has to be
  reset before it can be trusted. Settings that are worth keeping are kept on purpose and stay
  in sight: a process icon (Keep as Icon), and a step of the history with "Open with These
  Settings", which open the window with their own settings, as the window of an adjustment
  layer opens with the layer's. Reset gives the defaults, and a new window's choices that are no
  parameters; the method stays. Nothing in the settings chooses otherwise. The windows of the
  commands that work on frames keep their options in their own way (below): their options
  belong to the equipment and the way of working, not to one image.
- Keep as Icon is the same button in every window that has it. A click (or the keyboard) keeps the
  icon in a free place; dragged, the button is the icon with these settings, and every place
  treats it as it treats such an icon dragged from the workspace: the workspace makes the icon
  where it is let go, an image applies it (an icon of a command that works on files
  is refused with its message), and another window of the process, or the window of the command,
  takes the settings. Its own window, any other place and Escape do nothing. The pointer carries
  the icon as the workspace would show it. Settings that fail the process's check are not
  dragged: the drag keeps the icon as a click does. Its tooltip and explanation say where it can
  be dragged and what each place does.
- A process dropped on the layers panel becomes an adjustment layer of the image the panel shows,
  as New Adjustment Layer makes one, in one step: the button Keep as Icon and a process icon with
  their settings, a process of the tool panel with its defaults. Dropped on a layer it lands
  directly above that layer, on the empty part of the list at the top; while dragging, a line
  shows where. A process that cannot be an adjustment layer, an icon of a command and several
  icons at once are refused with the reason, in the status line while dragging and in the panel
  on letting go. Its process window then opens bound to the layer, as after the menu.
- A process window opens where the window of its process was last, in the workspace or floating
  as that place means, at the top right of the workspace (in the workspace) the first time;
  windows opened one after another there lie a step apart. Where it is, and the size of one
  resized by hand, is kept for the next start; a place on a screen that is no longer there is
  brought onto one. Where the system places windows itself (Wayland) the program neither places
  nor remembers them: the system moves and resizes them.
- A process window moved by its bar or resized from its band lies exactly where the pointer puts
  it: it does not snap, in the workspace or floating, and the image windows do not snap to it.
  Let go with its bar and its sides within the workspace it is in the workspace from then on,
  also where its lower part would reach below it: its height gives way and its settings scroll,
  as where it opens there. Only a process window that reaches beyond the workspace at its top
  or its sides, or that is not resized by its contents and does not fit, floats in front of the
  images.
- A process window is never maximised: its bar and its menu have no maximise entry, and it opens
  in front of a maximised image without changing it; a click on the maximised image brings the
  image in front, and the process window lies behind it until it is called again. Arranging the
  image windows leaves the process windows where they are.
- A process window has the size its contents
  need and cannot be resized by hand, unless it has a part that gains from room, a plot or an
  expression field (Curves, Histogram Stretch, Generalised Hyperbolic Stretch, Pixel Math):
  those are resized from the band around them as other windows are. Either way the height
  follows the contents when a section folds or rows appear; only a window whose contents take
  any height, the table of Image Header, is resized in both directions and keeps its size. A
  window that grows stays where it
  is: it does not move over what lies above it. It moves up only by what its contents need at
  the least, so that its buttons stay in sight.
- A process window is never taller than the room between its top and the lower edge of the
  workspace, while it is in the workspace, or of the screen it is on, while it floats. Where its
  contents need more, a plot gives way first, down to its least height; then the settings below
  it scroll, with a scroll bar of their own, while the plot above them and the target line and
  buttons below them stay in sight. What a run found that can be higher than a low workspace
  (the fields of Match Fields, the figures, warnings and plots of the colour calibrations and of
  Continuum Subtraction) stands below the settings and scrolls with them. A section unfolded by
  the user, and new findings, are scrolled into view. Where everything fits there is no scroll bar
  and the window looks as it would without this rule. A window resized by hand can likewise be
  made lower than its settings, which then scroll.
- Every image window has a strip along its left edge: the **name tab** with the image's name, and
  small buttons for Fit Window to Image, Zoom to Fit, Zoom to Whole-Ratio Fit and Actual Pixels,
  which the View menu offers too. The strip is a quiet bar: the bar colour, quiet buttons, line
  symbols of the program's set. In a short window the tab gives way before the buttons.
- As soon as the image at its zoom is larger than the view, the image window shows a scroll bar
  in that direction, along the bottom or the right edge of the view, and hides it when the image
  fits again: a fitted image has none. The bars are the program's thin bars on the panel colour,
  with a plain corner between them; they show where the view lies in the image and how much of it
  is seen, and move it by the handle, a click in the trough or the wheel over them, while the
  wheel over the image still zooms. A bar takes its room from the view without changing the zoom
  or moving the image under the view's top left corner, never takes the keyboard focus, and the
  window's sizes (Fit Window to Image, Zoom to Fit) count the room of the view without bars.
- The name is not said twice: the title bar of an image window shows, in place of the name, the
  values under the pointer (with RA and Dec after x and y when the image has an astrometric
  solution) and cells for the zoom, size, colour model, display stretch, layers, running step
  and selection. In a narrow window the selection symbol keeps its place beside the buttons.
  The "plate solved" cell gives way first, followed by the colour model, size, display stretch,
  layers, zoom and running step. Each cell
  explains itself in its tooltip; a click on the display stretch cell switches the display
  stretch on or off, and the right button opens the window Display Stretch. An accent fill
  marks the switch while it is on. The text says
  whether the switch is on and how the stretch is made: "auto", "set by hand", "from file" or
  "off"; the user sets it, and of what a process does to the image only a stretch touches the
  switch (next entry); nothing changes how it is made. Where the colour channels are stretched
  each by itself (View › Stretch
  Channels Together unchecked), it adds "per channel", since the picture then hides a colour cast
  of the data. A minimised window shows its name
  there. There is no foot line: the image
  gets its room.
- A stretch ends the display stretch. The display stretch stands in for the stretch that a
  linear image has not had yet; once a stretch (Histogram Stretch, Auto Stretch and the others of
  the group Stretch) is applied to the image, the image is as it is meant to be seen, and the
  display stretch on top would brighten it a second time. So the step switches the display
  stretch of the image's window off if it is on, whatever applied it, and its message says so:
  "The display stretch is off now, so that the image shows as the stretch left it; undoing the
  step brings it back." The switch-off belongs to the step: undoing the stretch shows the linear
  image, which the user was looking at with the display stretch, so the display stretch comes
  back on, and redoing the stretch switches it off again; each message says which. That holds
  until the user sets the switch, which is theirs from then on. The preview of a stretch is shown
  the same way, as the stretch leaves the image and without the display stretch on top, so that
  Apply gives the picture of the preview and nothing jumps; the cell reads "display stretch off
  for the preview" meanwhile, and ending the preview shows the image with the display stretch
  again. What is no stretch of the image leaves the switch alone: every other process, also one
  that makes an image non-linear on the way to something else (curves, an inversion, pixel
  math), a stretch of a mask or of the selection, and an adjustment layer of a stretch, whose
  effect comes and goes with the layer's visibility.
- A minimised window always lies in front of the windows that are not minimised, image and
  process windows alike, whichever of them becomes active, comes to the front, is maximised or
  opens; among themselves minimised
  windows keep their order, the one made active in front. Restored, a window goes back among the
  others as the active one.
- A window is minimised where its bar was: the top left corner of the minimised window is the
  top left corner the window had, or it lies below a minimised window that is there already.
  Minimised again, it goes back to the place it had the last time, wherever the restored window
  was moved or resized to meanwhile.
  From there it stays where the user drags it, by its bar or by what it shows below the bar,
  until it is restored; it never leaves the visible workspace. A process window that floated
  beside the workspace goes to the bottom of the workspace from the right, where the process
  icons are not.
  A minimised image window shows below its bar a picture of the image as its view shows it,
  filling the window without a border, and its bar keeps the buttons to restore, maximise and
  close it, with one more left of them that folds the picture away for room and unfolds it again
  (also Show Picture in the window's menu). The choice is the window's own; the one made last
  applies to windows minimised from then on and at the next start. A double click restores it,
  and its tooltip gives the name that the bar cuts.
- Minimised windows are selected together as process icons are: a click on one selects it alone,
  Ctrl+click adds or removes it, Shift+click adds it, and the rubber band on the empty workspace
  selects the minimised windows it touches along with the icons, also while the icons are in
  front. A click on the empty workspace or Escape clears the selection; a window restored,
  closed or shaded leaves it. A selected minimised window shows its bar as a selected row framed
  in the accent colour, unlike the active window's accent line. Dragging one of them drags all,
  each kept inside the visible workspace. While several are selected, the menu of one of them
  begins with Restore Selected (that window becomes the active one), Close Selected (one question
  about all unsaved changes; declined, none closes) and Show Pictures or Hide Pictures; on the
  active selected window Enter restores them and Delete closes them. The window's menu of every
  minimised window has Select All Minimised Windows. A double click still restores only the
  window double-clicked.
- A newly opened image is shown whole at the largest whole ratio that fits (1:1, 1:2, 1:3 …), as
  Zoom to Whole-Ratio Fit shows it, in a window exactly as large as it needs, each new window a
  step lower and further right than the one before.
- An image has a **name** of its own, at first its file name without the extension ("M31" for
  M31.fits), shown and accepted everywhere: in titles, buttons, panel headers, messages, the
  console and the MCP tools. Where the file matters, it is shown whole, with its folder and
  extension: in the tooltips of the name tab and the panel headers, and in the Save dialog. It is
  renamed in place next to the name tab; a refused name is explained next to the field instead of
  in a dialog. Two open images never have the same name.
- Dragging the name tab onto the empty workspace makes a **copy** of the image there, to try
  something without touching the original. A copy has no file until it is saved and says in its
  history what it was copied from.
- The name tab dropped on another image window lands in one of two zones, which are the widgets
  themselves so that the narrow strip cannot blur them: on the other window's **name tab** it
  shows that image at the zoom and position of the dragged one (looking, no step); anywhere else
  on that window, the rest of its strip with the view buttons and its picture, it adds the
  dragged image as a **layer**, which needs the same size and, where both headers give one, the
  same pixel scale. With Shift held when it is let go there, its grey becomes that image's
  **selection** instead (needing the same size only), and the words of the drag say so. Dropped
  on a row of the layers panel it becomes the **mask** of that layer. A row of the layers panel
  dropped on the empty workspace opens a new image of that layer. Each has a menu command too
  (View › Match View of, Layer › New Layer from Another Image, Layer › Mask from Another Image,
  Layer › New Image from Layer, Selection › Selection from Image): nothing can be done by
  dragging alone.
- **Compare Images** (German: "Bilder vergleichen", View › Compare Images, and Compare in the
  context menu of a name tab) chooses open images that keep one zoom and position: zooming or
  panning one shows the others alike. It is looking, not a step, and it is not stored. The
  submenu stays open while images are chosen. While the active image is compared, Next Image and
  Previous Image go through the compared images only, and the strip of a compared image shows
  two buttons for the same, so that images lying on top of each other can be blinked.
- While something is dragged, the place a drop would land on is marked with the accent (a frame,
  on the strip and the tab with the checked fill), and the status line says what letting go does
  ("Drop to add 'Stars' as a layer of 'Starless'."). Where a drop cannot work, nothing is marked,
  the pointer shows it, and the status line says why; letting go there anyway says it once more,
  in the status line and the console ("Not dropped: ..."), so that a refusal is never silent.
  Dragging does not change the active image.
- The panels around the workspace (the tool panel, the process icons, the history, the layers, the
  histogram, the console) are moved by their headers: to another edge of the main window, onto
  another panel to share its place as tabs, or out of the window, where a panel floats as a window
  of its own, also on another screen.
  The header is the panel's only title bar, docked or floating, so that every panel looks the same
  wherever it is. Moving and folding do not get in each other's way: a click folds, a drag moves.
  What can be dragged shows it: a grip at the right end of the header and an open hand as the
  pointer.
- A panel folds along its edge: at a side to a narrow strip with its name written downwards, at
  the top or bottom (the console by default) and as a floating window to its header alone, at the
  very edge, so that the workspace gets all the room. It unfolds to the size it had. The panels at
  one edge fold together, since they share it. The console, unfolded, can be made as low as two
  lines of messages.
- The View menu shows and hides each panel, and each tool bar under Tool Bars, and puts every
  panel and tool bar back in their default places. Where the panels and the tool bars are, folded
  or hidden, and the place, size and state of the main window (maximised or not) are kept for the
  next start; what cannot be used any more gives the default arrangement, keeping the window's
  place and which panels were folded, and a window that would lie on no screen is brought onto
  one.
- View › Lock Arrangement (a switch, checked while on, without a key) holds the panels and the
  tool bars where they are and at their sizes, so that nothing is moved by accident while
  working: a header, a tool bar's handle, a separator between the panels or beside the workspace,
  the frame of a floating panel and the tabs of stacked panels are then not dragged. A refused
  drag shows no resize pointer and no open hand, and the status line says once per press that
  the arrangement is locked and where it is unlocked; no dialog, no sound. The headers and the
  handles show no grip while it holds, which is its quiet sign; a floating panel hides its
  buttons that put it back and hide it, and the header's menu disables Float, Put Back and Hide
  with a tip that says why. What is a deliberate click or command stays free: everything inside
  the panels, choosing a tab, folding and unfolding, and showing and hiding panels and tool bars
  from the View menu (a panel shown again comes back at its place). Default Arrangement is
  disabled while it holds, since it would throw the held arrangement away at one click, and its
  tip says why. The main window itself (its size, maximising, another screen) is not held: the
  panels keep their widths as without the lock. The image windows, the process windows and the
  process icons stay free. The lock is kept for the next start with the arrangement; one kept by
  a version without it comes back unlocked.
- Image files dragged from a file manager onto the main window open as with File › Open, wherever
  in the window they are dropped; files that are not images are left out, and the console says
  how many.
- The **File Browser** (File › Browse Files, Ctrl+Shift+O) is a tool window for frames: it lists
  the image files of a folder with what their headers say, filters and groups them by type,
  filter, exposure and night, and marks a frame whose temperature, gain, offset, binning or size
  differs from the others of its kind. The choice of kind before the filters shows all image
  files, one format, or all files; a file that is no image shows its name, size and date, is
  never read and cannot be opened as an image, and the summary counts the files of other kinds
  left out. At the right, on unless switched off, the details of the current file, the fields a
  frame is checked for first on top, each on one line, cut with the whole value in its tooltip;
  above them the **preview** (switch Preview): reduced from every n-th row and column where the
  file allows (FITS, uncompressed XISF and TIFF), decoded whole otherwise, loaded in the
  background once the cursor rests, never holding the window; one that would read much over a
  network drive or much anywhere waits for its button ("Show preview: 830 MB over the network").
  It is shown as the program shows the image (the display stretch), a mosaic grey and said so in
  one line under it. Back and Forward go through the folders visited, also by Alt+Left and
  Alt+Right and the mouse's side buttons anywhere in the window, and give a folder back its
  selection and scroll position; Up, Alt+Up and Backspace in the list go to the folder above
  with the one come from selected. Open opens the files and closes the browser; adding to the
  window of frames chosen under To keeps it open for the files of other folders, as its button's
  tip says. Its rows can be dragged onto the workspace, the windows of frames and the
  Favourites. The windows of frames have a Browse... button beside Add Files and Add Folder that
  opens it with them as target. A folder that does not answer is said to do so, with Stop
  Waiting, and never holds the window; the browser writes nothing into the folders it lists but
  a folder made by New Folder, and reads nothing of a file beyond its header and its preview.
- The File Browser is also the program's way to its own files that are no images, never the
  system's file manager: Open Script Folder and Open Log Folder show their folder in it, with
  Scripts or Texts and logs as the kind. Under such a kind the details show what the current file
  holds in the place of the preview, and Open, Return and a double click do what the program's
  menu entry for that file does, the Open button's tip and the details' Open line saying which.
  A text, a log or a file the program has no use for goes by Open to the system's program, which
  a row's menu also offers (Open with the System's Program); a script only from that menu, and a
  program never.
- The program asks for files, a folder or a program through the File Browser only
  (`file_dialogs.h`), never through the system's dialog directly; the system's dialog is used
  only where the setting below chooses it. The File Browser answers in a dialog
  of its own over the window that asked, whose title names the request and that window: Open,
  Choose, Choose This Folder or Save as its button, Cancel and Esc to cancel, Enter and a double
  click to take. Choosing a folder shows the files quieter; saving takes a name and a format,
  each following the other's extension, asks in the window before replacing a file, and refuses
  a folder that is missing or takes no files before anything is written. New Folder asks for
  the name in the window and says why a name cannot be. Edit › Settings › Appearance › Files
  chooses the system's dialog instead; in a sandbox that is the default, as the
  line under the choice says. A dialog of its own rather than the tool window, because the asking
  windows wait for the answer, some of them modal, and the tool window keeps its own folder and
  selection. Asked from a modal dialog, it stands in front of that dialog, modal to it, and gives
  the focus back where it was; closing the dialog that asked cancels the request. Asked for files
  that are no images, it shows no filters, groups, details or preview, only name, size, date and,
  where the file says, what it holds (the processes of process icons, the kind and frames of an
  arrangement). Asked for a program, it lists Programs (and All files), and refuses a file that
  cannot run with the reason in its footer.
- **Favourites** (German: "Favoriten") of the File Browser are folders the user keeps at hand, in
  a section of their own under Places, named by the user (the folder's name at first, asked in
  place) and in the user's order: added by the button beside the path (Ctrl+D), the menu of a
  folder or place, or by dragging a folder or the path onto them; Rename, Remove from Favourites,
  Move Up and Move Down in their menu. A favourite whose folder is not found stays, shown as
  missing.
- Add Files and Add Folder of a window of frames start in the folder that window added from last,
  each window its own.
- Above the list of a window of frames stands what adds frames; where that row would otherwise
  set the window's width, the count, Remove and Clear stand below the list.
- A window that writes files names what becomes of a file that exists already "Existing
  results", with Fail, Replace and Skip (German: "Vorhandene Ergebnisse": "Fehlschlagen",
  "Ersetzen", "Überspringen"), in every window of frames and in Preprocessing alike.
- **Frame Review** is one tool window. Its entry in the Processes panel and Process ›
  Preprocessing, at the head of the group, opens it empty with a list of its own the first time,
  as it was left afterwards; the message line says how frames come in. Add Files..., Add
  Folder... (with subfolders), files and folders dropped on the window and Review... of the File
  Browser (footer and row menu: the selected image files when two or more are, else all shown)
  add frames after those there, never one twice, the marks and numbers there kept. Review...
  beside Browse... above the list of every window of frames shows that list (in its order)
  instead. The line above the list says which list is shown and what follows: Review... of a
  window replaces the own list only after asking where it holds rejected frames, and frames added
  by hand to a window's list ask first, since the review then has a list of its own and no longer
  acts on the window's. Remove Selected and Clear take frames out of the review only and say so.
  It shows each frame at the same zoom and place, the picture never waiting for a file:
  a frame not read yet leaves the picture before it and the line below says so, one that cannot
  be read says why. Keys work wherever the focus is but in a field: Left and Up, Right and Down,
  Home and End, Space to play and pause, X to reject or keep the frame shown, C held to show the
  reference frame in its place, F to fit, 1 for actual pixels; the wheel over the list goes one
  frame a notch, over the picture it zooms. Measuring is optional and can be stopped. What the
  marks do is said on the buttons: Leave Out in Integration (or the window it came from), which
  the list's own Undo Review takes back while the list is unchanged; Add Kept to a window of
  frames chosen under To; Move Rejected Files..., which asks in the message line with the count
  and the folder before anything moves, never deletes and never writes over a file, and Move
  Back while the window is open. The marks stay while the program runs.
- The tools lie in **tool bars** (German: "Werkzeugleisten"), one per group, named by what they
  hold: Undo and Redo, Pointer and Move, Selection Tools, Painting Tools; by default side by side
  at the top in that order. Each can be dragged by its handle on its own to any edge, where it
  stands upright at the left and right, or out of the window, where it floats as a small window
  with its name; the handle shows the same grip as a panel's header, an open hand as the pointer
  and a tooltip with the bar's name. The tools of all bars are one choice, and a hidden bar's
  tools are still chosen by their keys and menus. The options of the active tool stay at the top
  in the **options bar**, after the tool bars there, so that none of them is ever out of reach in
  a narrow vertical bar.
- The first tool bar can also hold the commands used most, as buttons with their names beside
  their symbols: Open, Save As and Show Selection Only around Undo and Redo, which keep their
  symbols alone. It is then the **main tool bar** (German: "Hauptwerkzeugleiste"), in a row of its
  own directly under the menus, since one row does not hold it with the tools and their options
  at 1366 pixels. The **labelled buttons** are an option of the View menu, on by default; off, the
  first bar is Undo and Redo as before, in the row of the others, and the window looks as without
  the option. A labelled button is the menu's own entry (its text, tip, shortcut and state); a
  button of one choice of a group, which a second click cannot take back, offers the others of the
  group under its arrow. At the left and right edges the labelled buttons show their symbols
  alone, as the tools do. A command shows once in the bars.
- The Process menu lists the processes in the groups of the tool panel, in the same order and
  under the same names, one submenu per group.
- A command that users look for among the processes is listed there too, in a group of its own
  with a plain title, with a symbol and a one-line summary like a process, found by the search and
  kept among the entries used last. Its entry does what the command does elsewhere, with the same
  messages; it stays enabled where a process would. What only a process can do (applied again
  from the history, reached as a process by the MCP tools and Python) a command does not.
- Every row of the list can be dragged, and the status line says where the dragged row can be
  dropped: on Favourites; on the workspace, where a process, or a command that keeps its settings
  as icons, becomes a process icon with its defaults; on an image, where a process opens fixed on
  that image and a command that acts on the active image (Plate Solve, Statistics, Line Profile,
  Star Measurement, Aberration Inspector, Split Channels, Extract Luminance, Display Stretch) is
  opened with that image made the active one. A place where the drop would do nothing refuses it.
- Display Stretch, first in the group Stretch, is listed among the processes because it is looked
  for there, but it is a way of looking, not a step: its window, built like a process window and
  following the active image as one does, changes only how the image window shows the image, at
  once and without computing anything of the image, and no history records it. It has no
  Preview and no Apply of a process; its one step, Apply to the Image, says in its tooltip which
  process it makes (Auto Stretch for an automatic stretch, Histogram Stretch for one set by hand),
  is disabled with the reason where that step would not give the picture shown, and switches the
  display stretch off so that the picture stays. A point moved while the stretch is automatic sets
  it by hand from the values shown, so that nothing jumps; Stronger is one click and says its
  numbers in its tooltip. Its icon, dropped on an image, sets that window's display stretch and
  makes no step.
- Processes that work on files rather than on an image, Calibration, Cosmetic Correction,
  Debayer, Star Alignment, Local Normalisation, Integration and Drizzle Integration, are such
  commands, in the group
  Preprocessing, the first of the
  list, in the order they are used, since their results are what the other groups work on.
  Frame Review leads the group: it changes no frame and has no primary button, and it keeps
  nothing as an icon. Their
  windows float, minimise and keep their place as a process window does, each with one primary
  button (Calibrate, Correct, Debayer, Align, Normalise, Integrate, Drizzle) and without a target
  line or
  Preview. Keep as
  Icon stands where a process window has it, at the left of the command row, and does what it
  does there: the icon appears on the workspace and the window stays open. The icon keeps the
  options and the window's other settings (the keyword of the weights; the reference file and the
  suffix of the normalised frames; the suffix of the aligned frames; the suffix of the corrected or
  debayered frames and the source files of Cosmetic Correction; the keyword of the input
  pedestal, the suffix and the masters), and the files a run works on (the lights and the output
  folder of Calibration, the frames and the output folders of Cosmetic Correction, Debayer, Star
  Alignment and Local Normalisation, the list of frames, the output folder and the folder of the
  local normalisation data of Integration, the registration record, the frames in use, the output
  file and the weight-map file of Drizzle Integration). The masters and the
  reference are kept because a calibration is set up with the same masters night after night. A
  file of icons names the paths of all these files and folders. The windows also keep their options
  themselves
  for the next time they open, also after a restart, but not their files. Preprocessing, which
  arranges the frames of whole nights, stays in the File menu.
- Every process has a symbol of its own, shown wherever processes are listed or kept: in the rows
  of the tool panel, in the entries of the Process menu and on the process icons; so has every
  command listed among them. A symbol is a picture of what the process does, not of a word, in
  the hand of the line icons, so that it sits beside them as one family and takes their colours
  under the pointer, selected and disabled. The processes of one group may share a way of being
  drawn. A process that runs another program has the symbol of its purpose, its own, with one
  common mark, an arrow leaving at the top right; never a product's logo or mark. Symbols do not
  change the height of the tool panel's rows or the width of the panels. A process window's title
  bar shows the symbol of its process before its title, 16 pixels in the grey of quiet text,
  floating and minimised, so that open windows are told apart at a glance; a minimised one keeps
  at least six letters of its title beside the symbol and its buttons.
- Commands that make new images and change none are in the File menu, next to Duplicate: File ›
  Channels combines one-channel images into a colour image, splits the active image into its
  channels and extracts its lightness or luminance. Each result opens in a window of its own,
  unsaved; the image it came from is left as it was. Since they are looked for among the
  processes, the tool panel and the Process menu list them too, in the group Channels.
- A command that writes something other than pixels into the image is a step of its history like
  a process: Plate Solve (Process › Astrometry) writes the solution into the header keywords,
  undone with Ctrl+Z. Its window floats as a process window does, not a dialog: it follows the
  active image, refills its hint from the header when another image becomes active and keeps the
  user's entries while the same image stays active. Keep as Icon stands at the left of its row of
  Run, as in a process window.
- A command that only tells about an image changes nothing in it and makes no step: Statistics
  (Process › Information) shows exact statistics of the image every process sees (its layers
  flattened), never of the display stretch. Its window follows the active image or one pinned in
  it, measures again after every step, undo and redo in the background, and dims the values while
  it does, without a change of size: every column is as wide as the widest number it can show.
  Since it keeps no settings that could be applied to an image, it cannot be kept as an icon.
- Image Header, the process that edits the header keywords, stands beside Statistics in the
  group Information, since the header is looked at and corrected at any point of the work. Its
  window shows the header as a table in the place of settings: changes wait, marked in words in
  a column of their own, until Apply makes them one step; what cannot be edited is shown dimmed
  with the reason as its tip, never hidden.
- Star Measurement and Aberration Inspector (Process › Information) tell about the stars of an
  image in the same way: they follow the active image or a pinned one, measure in the background,
  drop a measurement that a newer one replaced, dim their figures while they measure and never
  change size: every cell is as wide as the widest value, tables scroll within pages of a fixed
  size. Their figures say their units (pixels, and arcseconds where the header gives the scale),
  maps carry a legend in a colour scale that grows steadily in lightness, and a verdict says what
  is notable in words with the figures it rests on, or that nothing is, and what one frame cannot
  tell.
- When a tool is active, the options bar holds its options and the status line says what it will
  paint on, for example the layer mask of a named layer.
- With a painting tool, Alt+drag on the image changes the brush on the spot without painting:
  right larger, left smaller, up softer, down harder; the first pixels moved choose which, so
  that one value changes at a time. The outline stays where the drag began and shows the
  brush's falloff as a tint; the options bar and the status line follow live. Releasing keeps
  the brush, Escape puts back the one from before. The right button does the same as the left,
  and Ctrl+Alt+drag does the same as Alt+drag, for desktops that take Alt with the mouse for
  moving and resizing windows. The keys [ and ] change the size and, with Shift, the hardness;
  on a German keyboard, where the brackets need AltGr, Ö and # do the same.
- A process window whose process has a shape on the image (the frame of Crop) draws it on its
  target while it is open and its preview is off, and the left button drags it as Free Transform
  drags its frame: inside moves, a handle resizes (Shift keeps the proportions), just outside a
  corner turns (Shift in steps of 15°). Presses elsewhere stay the image's and its tool's, so the
  window can stay open. The fields follow the drag at once and the image is not computed until
  the preview is switched on or the step applied; the status line says what a drag would do; Escape takes back the drag in progress, then the changes made on the image; Enter applies.
- A process window that takes a point of the image (the star of Halo Removal) has a button for
  it, Pick on Image, which the user switches on: while it is on, the pointer over the target is a
  cross, the status line says what a click does, and one click with the left button sets the
  point and ends it; Escape or the button again end it without a point, and Space held pans
  wherever the focus is. While it is off, every click is the image's and its tool's. One window
  picks on an image at a time. What such a window measured is drawn over its target while it is
  open, in white or the accent over a black line, what was left out in the colour of problems,
  and never goes into the image, its export or its history; while another window's preview shows
  the image in other coordinates, the marks and picking wait, and the status line says so.
  A measurement made on another layer or state of the image is grey, as one with other settings.
- Line Profile (Process › Information) draws its line on the image it measures, white over black,
  with a round handle at the start and a square one at the end. **Draw on Image** (German: "Im
  Bild zeichnen") is a state as Pick on Image is, and the two end each other: one drag draws the
  line and ends the state; measuring another image ends it too. Afterwards only a press within a few
  screen pixels of the line or a handle is the line's, whichever tool is chosen; a shape in
  progress, zoom and pan always come first. The line belongs to the window, not to the image: it
  shows while the window does, is never saved or exported, and is put away when the size of the
  image changes, with a word on how it comes back. A missing value is a gap in the curve, never a
  0 and never bridged; the curves of red, green and blue are therefore solid and carry their
  letters instead of a line pattern. Copy and Save never give values of an earlier line, width or
  image: until the new ones are there they do nothing and the window says so.
- The side panels give their space to their lists; what they explain about a row is said in its
  tooltip, not in a box below them. A message of a panel (an operation that failed) takes its
  room from the list, above the buttons, which stay where they are.
- The process icons have a panel too (German: "Prozess-Symbole"), a list of the icons that lie on
  the workspace, for when windows cover it or for a second screen. Hidden until View › Process Icons
  shows it, also after Default Arrangement, since it repeats what the workspace shows; then below
  the tool panel. Selection, names and order are one in both places. A row gives the process quiet
  at its right where the name does not say it, and its number while several are selected.
- At the right the layers panel lies above the history, by default and after Default Arrangement;
  an arrangement the user made is kept. The layers header gives at its right, quiet, the number of
  layers and the memory they take ("4 · 1.25 GB"); the history header the image's name. Directly
  above the list one row holds the blend mode at the left and the opacity as a number field at the
  right; below it one compact row of symbols, with removing at the right end and every other
  command of the panel kept in the row. A row says at its right, quiet, only what differs from a
  plain layer: the blend mode when it is not Normal, the opacity when it is not 100 %, both joined
  by a dot; an adjustment layer or a group says what it is on a second quiet line. History rows
  carry their number at the left (the opened state is 1) and the time of day of their step at the
  right, in digits of one width. The active layer and the current state are a selected row with
  an accent bar at its left edge. Layers selected together with the active one are selected rows
  as well; the active one alone has its name in semibold, and the header then gives both numbers
  ("2/4 · 1.25 GB"). Everything fits a panel at its narrowest, 200 pixels: what is too long is cut
  with an ellipsis and whole in the tooltip.
- Below the history lies the **histogram panel** (German: "Histogramm"), by default, after
  Default Arrangement and, the first time, in an arrangement the user made before it existed,
  which otherwise stays as it was. It shows the histogram of the active image as its view shows
  it: its layers, and the result of a preview while a process window shows one. It counts the
  sample values from 0 to 1, not what the display stretch makes of them, and the whole image
  whatever is selected. A colour image has its three channels as areas in their colours, faint
  and added up where they overlap, so that the plot beside the image stays quiet, each with its
  outline; a grey image one; the grid is quiet and the values 0 to 1 stand below it. Its header
  names the image, quiet, as the history's does, and holds the switch Log, which puts the counts
  on a logarithmic scale and is kept for the next start. Below the plot one line gives the share
  of the samples clipped at 0 and at 1, and one the value under the pointer and each channel's
  share of its samples there, and otherwise each channel's median, its letter after a short bar
  of its colour. Without an image the panel says "No image". It counts nothing while it is hidden or
  folded, never holds up the program, and while a slider moves it counts only the latest state.
- The bottom of a process window, below the target line, is one row of commands: Keep as Icon and
  the Preview switch at the left, Reset and the apply button at the right, where the progress and
  Cancel take the apply button's place while a step runs. Keep as Icon and Reset keep their names:
  a button shows its symbol alone only where a menu offers the same command by name (the view
  commands of an image window's strip, the buttons of the layers panel and of a panel's header,
  the cross that clears a file field whose Choose... menu has Clear), and no menu offers these
  two.
- A process window that the user opens to set and apply starts with its preview on
  (`MainWindow::start_preview`), from a menu, the tool panel, an icon, a workflow or a drop on an
  image; Edit › Settings › Workspace switches that off for all windows. While there is nothing to
  show yet, the switch is on and the preview waits: the image stays as it is, without the mark of a
  failed preview. So it is while settings are missing, such as the star of Halo Removal, which the
  problem line says, while a step runs on the image, and while Histogram Stretch or Generalised
  Hyperbolic Stretch still has the defaults that change nothing, since the preview of a stretch
  leaves out the display stretch and a linear image would turn nearly black before anything is set.
  Applying ends the preview, and it stays off. Without a preview open: Crop, which ends the preview
  of another window, since its frame is dragged on the image itself; a script of the user, which
  runs only when asked; a step of the history, whose effect the image shows already; and a window
  opened to read its help, to run a process icon or with a workspace.
- A process whose settings list images it can act on, one by one, has "Apply to All" with the
  list's label (Apply to All Fields) between Reset and the apply button: it applies the process
  to every image ticked in the list, each as a step of its own history, all started at once so
  that each reads the others as they were. The apply button still acts on the target alone.
- A process whose run is too slow or too costly to repeat at every change (one that asks the star
  catalogue) has no Preview switch, and its window says so in a quiet line below the settings.
  What such a run found besides the image (factors, stars, a plot) stays shown in the window until
  the next run, which takes it away when it starts.
- An adjustment layer's process window has no apply button, because it acts continuously. It offers
  to flatten the adjustment into the pixels. A change is stored in the layer once it has settled,
  and one editing run is one step of the history. What the window measures for its settings (the
  histogram of a stretch or curve, finding from the sky, Clipped to black) is what the layer
  receives from the layers below it, not the image, which shows the layer's own effect.
- The history marks which steps can be replayed on another image and which exist only in this image.
- A program of another author whose licence asks for the user's acceptance (StarNet2, DeepSNR) is
  accepted in a dialog of its own, the one place where the user agrees to terms: it names the
  product and says that it is not part of Starbench, shows the whole agreement of the user's copy
  read-only and scrollable, with the file it came from and the official site, and has Accept and
  Decline. Decline is the default button, so Enter and Escape decline; nothing is ticked in
  advance, and only a press of Accept accepts. It opens when the tool is about to be used for the
  first time (Apply, an icon, Choose or Test in the settings) and again when the terms change,
  never at start-up. Until then the process window keeps Apply enabled and says in its problem
  line that Apply shows the agreement first; after a decline the window and the tool's row in the
  settings say that the tool does not run and where the agreement is shown again.
- Showing and hiding a layer or a group (its eye) is a way of looking, not a step: switching a
  layer off and on to compare neither fills the history nor discards the steps that can be redone,
  and undo and redo leave what is shown and hidden as it is.
- Switching a layer's **mask off** and on is looking in the same way: Shift+click on the mask's
  picture in the layers panel, and Layer › Disable Mask, which reads Enable Mask while the mask is
  off (also in the row's context menu and under the panel's mask button). The layer then shows as
  without its mask, which it keeps; a plain click still chooses the mask. A mask that is off is
  crossed out in the problem colour and its row says so in words ("Mask off", "…, mask off" on
  the kind line, "mask off" in the tooltip and the accessible description), so it is told apart
  by form and words as well as colour; while it is chosen, the mark of the image window says
  "switched off". The eraser does not erase a layer whose mask is off and says why.
- A layer **clipped** to the layer below it (German: "Schnittmaske") acts only on that layer, its
  **base**, and shows only where the base shows. The Layer menu and a row's context menu offer
  **Clip to Layer Below** (Ctrl+Alt+G), which on a clipped layer reads **Release from Layer
  Below**; it is disabled, with the reason as its tip, where a layer cannot be clipped (a group,
  the bottom layer of the image or of a group, a layer directly above a group). Alt+click on the
  line between two rows does the same for the upper row. A clipped row is indented by a small
  bent arrow, drawn in the row's text colour, that points down to its base; its tooltip names the
  base. While the base is hidden, its clipped rows are dimmed like the layers of a hidden group.
  New layers, adjustment layers among them, start unclipped: the program does not guess.
- A tool window made of pages lists them at its left in sections (a rail), each row with its
  state quiet at its right end and the warning symbol where its page has a problem; a row of a
  part that can be switched off carries its check box, which is the switch, with no second one
  on the page. Preprocessing is such a window.
- In Preprocessing, Remove and Clear (German: "Leeren") stand below the list of the Frames page;
  Clear takes every frame off the list without asking, as in the other windows of frames, and the
  settings stay. Reset (German: "Zurücksetzen") stands in the command row at the right before
  Run and sets every setting of the processes, their own settings, the recognition switches and
  the options of the run back to those of a new window (Balanced), without asking, as in a
  process window; the frames with their choices, the output folder and the folding of the
  sections stay. Each process's page has **Reset Page** (German: "Seite zurücksetzen") at its
  bottom right, as Reset stands in a process window: it sets that process's settings back to
  those of the preset chosen and takes its own settings away; its switch stays. All three are
  disabled while a run goes, and withdraw a run that waits for the content of the frames. Reset
  puts **Review before integrating** off again; the lights left out by hand stay with the frames.
- Frame Review's **Review before integrating** (German: "Sichtung vor dem Integrieren"), off by
  default, stops a run of Preprocessing before local normalisation and integration. The stop is
  information, not a failure: the Run page says **Waiting for the review of N stacks** (German:
  "Wartet ... auf die Sichtung von N Stacks") with the time of the run so far, the rail's Run and
  Frame Review rows read **waiting** (German: "wartet"), and the console has the same line as
  information. Beside it stand the waiting stack to look at (**Stack**), **Review...** and
  **Undo Review**, as in every window of frames, and in the place of Resume **Continue** (German:
  "Weiter"): one button that goes on, never two, since both go on with the same run with Skip.
  Review... opens Frame Review on the stack's registered lights with the stack's rules and the
  measures the run took, none measured again; there its **Leave Out in Preprocessing** leaves the
  lights rejected by hand out of the stack and takes back those no longer rejected, and what the
  rules reject the run leaves out by itself. A light kept by hand against the rules goes in only
  where the stack's rules keep it, and the message says so. Closing the window or the program
  keeps the run waiting, since the record of the output folder holds it. A run that goes on
  counts its own time; the times of the parts are not added up.

### The process list

The tool panel lists every process that the user has not hidden, and the commands looked for among
them, in groups.

- The tool panel's list is quiet and its groups are set apart by room, not by lines or boxes: a
  group's title is a section title (see Look) with its count at the right; the rows are the rows
  of every list, the symbol in grey, the name in the text colour. A click on a title folds the
  group, its rows sliding in or out in 120 milliseconds below the title; Alt with the click folds
  all others, ← and → fold and unfold from the keyboard; the folding is kept for the next start,
  and a search opens every group with a match without changing it. Scrolled into a group, its
  title stays at the top of the list, where a click on it folds it too.
- **Favourites** come first, then the entries **used last**, then the groups; an entry is listed
  in one of the two at most, the favourite winning. Making a favourite has a mouse way and a
  keyboard way: dragging a row onto the top of the list (or onto Favourites), and the row's
  context menu (also by the menu key or Shift+F10), which also removes it and moves it up and
  down. Both lists are kept for the next start. While searching, entries are found in their
  groups only.
- Processes the user does not need can be hidden in the settings, singly or by the group. They
  leave the groups, the favourites and the entries used last; a search and the menus still have
  them, so that hiding never puts a process out of reach. With everything hidden the panel says
  where the processes are shown again.
- A process that runs a program Starbench does not find is still listed and opens (its window
  says what is missing and where to set it), but its name is grey and its row says "not found"
  where the width allows, a warning sign where it does not, and why in its tooltip and the status
  line, as on the External Tools page of the settings. Looking for the program never runs it.
- A search without a match says so where the list was, with what was searched; where a word one
  letter away (one more, one less, one other, two swapped) would find something, a button offers
  that search.
- Folding moves nothing on the workspace and nothing above the folded rows. Its transition is
  off where the system's animations are off, and the tests switch it off or finish it at once.

## Legibility

- A control at rest may have a quiet border, as long as its fill differs from its surroundings.
  The border under the pointer and the focus border have at least 3:1 contrast against the
  background. Focus never changes only the hue: the focus border also differs in brightness.
- Outlines that carry the meaning on their own, such as the box of a check box or the ring of a
  radio button, have at least 3:1 contrast against their background.
- Text has at least 4.5:1 contrast against its background, also secondary and muted text and text
  on a selected row; disabled text and symbols have at least 3:1, also on a selected row, where
  they take a stronger grey that still keeps the row from looking enabled. `style_test.cpp` checks
  these ratios, `theme_test.cpp` in both themes.
- Text that informs rather than controls, such as versions, paths, licences and credits, can be
  selected and copied. A path too long for its place is cut in its middle and is whole in its
  tooltip and in every text that is copied. A link opens in the system's browser when it is
  clicked, and the program reaches the network for it no other way.
- Layouts are checked at 1366 × 768 as well as at larger sizes.
