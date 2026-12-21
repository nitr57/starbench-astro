<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# GUI

This page holds text moved from the former documentation and is not rewritten yet.

## Windows

<!-- MOVED FROM docs/architecture.md 11301-11308 -->

Image windows float inside the workspace of the main window. They are not operating-system
windows, because Wayland does not let an application position or restore those. Process windows,
and the other tool windows opened like them, are windows of the workspace where they lie within
it and operating-system windows of their own above the main window elsewhere, also on a second
screen; minimised, they lie in the workspace as minimised windows (Floating process windows,
below). Process windows do not dock. The panels around the workspace
are dock widgets of the main window and can float as windows of their own (Panels and their
arrangement, below).

## The graphical program

<!-- MOVED FROM docs/architecture.md 11312-11314 -->

The program `starbench` (directory `app/`) is built with Qt 6 Widgets, from Qt 6.4 on, when
`STARBENCH_WITH_APP` is on (the default). It uses only the public headers of the engine; the
engine has no Qt dependency.

<!-- MOVED FROM docs/architecture.md 11547-11554 -->

- **Identity** (`branding.{h,cpp}`, `branding_drawing.{h,cpp}`). The program draws its mark and
  the lock-up with "starbench astro" itself, as vector paths, so that they are sharp at every
  size and pixel ratio without Qt SVG: `packaging/icons/generate.py` reads the mark (line, star,
  the light under the curve, the glow) from `icon.svg` and the lettering from `logo-on-dark.svg`
  and writes them as streams of path operations with their colours into `branding_drawing.cpp`
  (`generate.py --drawing` writes only that file and needs neither Inkscape nor Pillow).
  `paint_lockup()` draws the lock-up into a rectangle in given colours, flat or with the mark
  glowing as the large icon shows it; any window that shows the logo can use it.

<!-- MOVED FROM docs/architecture.md 11651-11733 -->

- **Icons** (`icons.{h,cpp}`). Every symbol of the program comes from one set of line icons that
  the program draws itself as vectors: the tools, the eye, chevrons and arrows, the folder of a
  group and the mark of an adjustment layer, the target and its pin, the sliders of a process
  without a symbol of its own (process symbols, below), the marks of where a state of the
  history is kept, the points of a layer's frame, the mark of the selection on the image and the
  symbols a window frame needs, the question mark of a help button included. They are designed
  on a
  grid of 16 by 16 units with about 1.5 units of air, in lines 1.4 units wide with round caps and
  joins; only what must be solid is filled, and the selection tools draw their shapes in dashes
  that divide each edge or curve evenly. `draw_icon()` draws an icon into a box in a given
  colour, for rows and overlays that paint themselves; at 16 pixels on a ratio of 1 it places
  lines along the axes on pixel centres (on pixel edges where a line is an even number of device
  pixels wide), and where the colour is translucent it draws on a layer of its own, so that
  crossing lines do not show darker. `line_icon()` makes a `QIcon` whose engine draws the icon at
  the size in device pixels that Qt asks for, in a colour of the application's palette read at
  that moment (button text; bright text when hovered or on, as for a checked tool; highlighted
  text when selected; disabled button text, which the style lifts to a lighter grey on a selected
  row of a disabled list, where it would fall below 3:1), so that buttons, menus and lists need no
  prepared pixmaps and follow a changed palette; an icon can have a drawing of its own for the
  state On (the pin, upright when the target is fixed). The tool bars hold undo and redo (the
  actions of the Edit menu, whose tooltips name the step) and the tools in groups: pointer and
  move, the selection tools, the painting tools, with buttons of 30 pixels and icons of 18. The mouse
  pointers of the tools (crosses with a badge, white over black so that they show on any image)
  and the pictures of curves in the examples menus are drawn where they are used, since they are
  not symbols of the set. `starbench_app_tour --symbols` draws a sheet of every icon at 16, 20 and
  32 pixels in each ink for review.
- **Process symbols** (`process_symbols.{h,cpp}`). Every process of the engine, and every command
  the tool panel lists among them, has a symbol of its own, keyed by the identifier and drawn in
  the hand of the icons: the same grid,
  line width, caps and joins, placed on the device's pixels by the same `IconSnap` and drawn by
  `draw_icon_drawing()`, the two things `icons.h` offers for drawings outside its file. Each
  pictures what the process does: crop marks for Crop; a rising line brought down to a level
  line for Gradient Removal and three levels joined into one for Neutral Background; for the
  commands on channels a row of three solid tiles (one-channel images) led into a wide outlined
  rectangle (a colour image) for Combine Channels and out of it for Split Channels, and a sun
  with its rays for Extract Luminance; three
  overlapping circles for Colour Balance, three bars with the middle one pushed down for Green
  Cast Removal and a drop filled to half for Saturation; for the stretches a histogram, pushed to
  the right for Auto Stretch, with the black, midtone and white points under it for Histogram
  Stretch, the curve of the inverse hyperbolic sine on its axes for Arcsinh Stretch, a curve
  that is steepest above its one marker for Generalised Hyperbolic Stretch, the bell of the sky
  cut at the black point on its flank, the median marked, for Statistical Stretch, a cumulative
  histogram between black and white for Balanced Stretch, a steep curve from black, a flatter
  one below it and a small star in a ring for Detail-Preserving Stretch,
  a star beside an arrow up from the base line for Star Stretch and a group of bright and
  faint stars for Faint Stars. A tone curve through two points in its square for Curves,
  a dark square and a light one under an
  arrow that points both ways for Invert; for the processes of noise and detail a
  profile of brightness along a row of pixels (grainy turning smooth for Wavelet Noise
  Reduction, the Mexican-hat wavelet of the finest scale for Wavelet Sharpening, an edge with
  its overshoots for Unsharp Mask, the bell curve for Gaussian Blur); for the selections their
  result (a star in a dashed ring, a range of a histogram filled, a square and the outline a disk
  grows it to); a sum sign for Pixel Math. A bridge to an external tool has a picture of its own
  purpose, different from the built-in process of the same purpose and from the other bridges,
  and one common mark: an arrow leaving at the top right, that says another program does the
  work; no symbol imitates a product's mark. A process without a symbol of its own gets the
  sliders. `draw_process_symbol()` draws a symbol in a given colour; `process_symbol_icon()`
  makes a `QIcon` whose engine draws it in the ink of `icon_ink()` for the mode and state, as
  `line_icon()` does, so that a symbol takes the colours of the line icons beside it: in a row
  of the tool panel the button text, and the highlighted text when the row is selected (the
  style lifts it on a disabled selected row as for every icon); in a menu the button text, also
  under the pointer, and the disabled ink for a disabled entry. The symbols are shown in the rows
  of the tool panel (also among the recently used and in search results), in the entries of the
  Process menu, on the process icons of the workspace and before the title in the bar of a
  process window, floating or minimised: the main window names it with the property
  `title_symbol_property` (`title_bar_contents.h`) on a window whose place key has a symbol, and
  the style draws it at 16 pixels at the bar's inset in the secondary grey (muted while the
  window is inactive) and moves the title's label 22 pixels to the right
  (`section_title_test.cpp`).
  `process_symbols_test.cpp` checks that every process of the engine and every command of the
  list has a symbol and no other identifier has one, and every bridge, and only a bridge, the mark
  (a process added without one fails it); that each command's symbol draws at 16, 24 and 48
  pixels and is not the sliders; that each paints
  inside its box in a share of it between a fortieth and a half, in its ink and nothing else;
  that at 16 pixels each differs from every other process symbol and from every icon of the set
  in at least 40 pixels by more than 96 of alpha, as the selection tools must differ; that at a
  ratio of 2 each is the same drawing with four times the pixels and its ink in the same place;
  the fallback; the ink of every mode and state; and that the rows of the tool panel, the
  entries of the Process menu and the process icons carry the symbol of their process.
  `starbench_app_tour --symbols` draws the process symbols with their names in the same sheets
  as the icons, the symbols beside their names at 16 pixels as the tool panel lists them, and
  the Process menu at 1366 × 768 with the submenus Channels, Noise and Detail and External Tools
  open in turn.

<!-- MOVED FROM docs/architecture.md 11883-11895 -->

  - *How the button is made.* The bar of a `QMdiSubWindow` is a complex control of the style
    whose buttons are its parts. The button is one part more that only the program's style has
    (`MinimisedWindows::face_button`, `QStyle::SC_CustomBase`): the style places it, narrows the
    title by it, draws it and finds it under the pointer (`hitTestComplexControl`) for a
    minimised window with a picture of a workspace that `MinimisedWindows` looks after (it marks
    the window with a property). The floating window then shows it under the pointer and pressed
    with the fills of its own buttons, as it asks the style for the part under the pointer, and
    does nothing when it is clicked, which `MinimisedWindows` turns into the switch. A press on
    it never drags the window; a double click on it switches once and does not restore the
    window, which the floating window would do, as it does not know the part. This keeps the
    button one of the bar's buttons in every respect with the least code; a child widget laid
    over the bar would have needed the style to narrow the title all the same, and would have
    had to copy the look of the drawn buttons and follow the bar's states itself.

<!-- MOVED FROM docs/architecture.md 11944-11966 -->

- **Scroll bars.** `ImageViewLayout` (`image_view_layout.{h,cpp}`) shares the room right of the
  strip between the view, a horizontal and a vertical scroll bar and the plain corner between
  them; all are children of the image window, so the view keeps its place and the overlays of the
  tools, children of the view, their coordinates. A bar shows exactly when the image at the zoom,
  rounded up as Fit Window to Image rounds it (`ImageView::size_for`), is larger than the room in
  its direction, or than the room less the other bar where that one shows
  (`scroll_bars_needed`): a function of the room, the zoom and the image size alone, so a bar
  cannot swing in and out. The fitting commands and the least zoom fit the room
  (`ImageView::room`), not the view the bars leave, so a fitted image has no bar and a bar never
  changes the zoom; a bar that appears takes its room as a smaller window would, keeping the image
  point at the view's top left corner. The view is kept within the image at the size the bars it
  needs leave it (`ImageView::laid_out_size`, from the room and the bars' thickness the layout
  gives it), also before they are laid out, so the look a new window takes from its source
  (`ImageView::set_look`) keeps an origin at the far end. The bars count widget pixels at the
  zoom (range how far the view can move, rounded up so the far edge is reached; page step the
  view's extent; value its position) and are set without signals on every `ImageView::view_changed`; only a bar the
  user moves moves the view (`ImageView::set_origin`). They take no focus. `image_window.h`
  measures the window's sizes (Fit Window to Image, Zoom to Fit, new windows) by the room, and
  the room's least size is the view's former least size, so the window's least size is
  unchanged. `image_scroll_bars_test.cpp` checks when the bars show, each direction alone, range,
  page step and value, panning by a bar at several zooms, the zoom and corner kept when bars
  appear, the boundary sizes without swinging, and the window in the workspace, maximised and
  minimised.

<!-- MOVED FROM docs/architecture.md 12398-12426 -->

- **Live preview of Free Transform** (`transform_preview.{h,cpp}`). While the window is open
  (Preview, on by default), the image shows the result before Apply, computed on a worker
  thread of its own at the resolution of the screen: a grid of blocks of k × k image pixels (k
  the whole number of image pixels per screen pixel, larger if the visible area would need too
  many blocks) over the visible part of the image and a margin. Each layer's pixels are reduced
  to block means once and kept in a small cache; the layers below the active one are composited
  once per grid into a proxy document. With groups the proxy documents have the same groups
  (hidden ones left out unless the active layer is in them; opacities, and masks reduced like
  layer masks), and what is composited once is what lies below the outermost group around the
  active layer: the layers below it in its groups stay layers, since a group mixes its layers'
  result with what lies below it; the active layer goes back into its group at its index. For
  each request the active layer is sampled through the
  inverse transform (bilinear, or nearest when that is the interpolation), its coverage of each
  block estimated from the distance to the frame's edges and applied as `transform_layer` applies
  it (to the pixels of the bottom layer, the one at position 0 in a group or not, as a mask, or
  to the layer's own mask), and
  the proxy document with the transformed layer and the layers above is rendered by
  `Document::render`, so masks, opacities, blend modes and adjustment layers apply. The view
  draws the result as a stand-in (`ImageView::set_stand_in`) over its own conversion with the
  display stretch of the image before the transform, marked "Preview of the transform: not
  applied". The stand-in carries the transformed layer's mask, including any new coverage mask,
  so the overlay uses the same grid and position as the preview. The session and history stay
  unchanged. Removing the preview restores the original view. A pending request is replaced
  by any newer one, so at most one result is late; panning or zooming beyond the computed area
  asks again. Approximations: the interpolation (bilinear at screen resolution instead of the
  chosen one at full resolution), adjustment layers above the layer computed on block means
  (the window says so when there are any), and the display stretch of the image before. On the
  6224 × 4168 test image a change of the fields is shown after 5 to 10 ms (16 to 18 ms for the
  first request, which reduces the layers).

<!-- MOVED FROM docs/architecture.md 12824-12913 -->

- **Process icons of commands** (`app/src/command_icons.{h,cpp}`). A `ProcessIcon` holds either an
  engine process (`process`) or an `IconCommand` (`command`), never both. An `IconCommand` is a row
  of a small table: the identifier of a `CatalogueCommand`, the declaration of the options its
  window shows in a `ParameterForm` (`calibration::options_declaration`,
  `cosmetic_correction_declaration`, `debayer_declaration`, `star_alignment_declaration`,
  `local_normalisation_declaration`, `integration_declaration`, `drizzle_declaration`) or
  in fields of its own (`plate_solve_declaration`), its fields, the window's settings that are no
  parameters, each a text with a key (in Calibration, Cosmetic Correction, Debayer, Star
  Alignment, Local Normalisation, Integration and Drizzle Integration the object name of the
  window's field), a label in the window's words, the text of a new window, a longest length and
  whether it names a file, and whether its icons are applied to an image (`applies_to_image`, with
  `image_note`, the tooltip's sentence on what comes from the image). The icon's `parameters` are
  a full set of that declaration and `fields` holds every field by key, so the description, the
  summary (`parameter_differences` and the fields that differ from a new window's, a file by its
  path in the tooltip and by its name in the status line), renaming, duplicating, moving,
  selecting, deleting, the store file and the files of icons work for both kinds without a branch.
  `ProcessIcon::identifier` and `label` give the process's or the command's for the symbol and the
  second line of the chip. In the file (version 1.2) such an icon names `command` instead of
  `process`, its options under `parameters` in the text form the windows keep in the settings
  (`preprocessing::add_option_texts`), and `fields`; reading checks them against the declaration
  and the table and leaves out, with a sentence, an icon of a command this version does not keep
  (also a command of the catalogue without a row, such as `split_channels`), an unknown or
  over-long field, or a refused option. Calibration keeps the keyword of the input pedestal, the
  suffix and the five masters; Star Alignment the suffix; Local Normalisation the reference file
  and the suffix of the normalised frames; Integration and Drizzle Integration the weight
  keyword. The masters and the reference are kept because they are what a user reuses from
  night to night. From version 1.5 an icon also holds what the window works on, as it holds it:
  `lists` (`IconCommand::lists`; the lights, the frames, each an `IconListFile` with its path,
  whether it is used and whether it is the one marked as the reference) and `paths`
  (`IconCommand::paths`; the output folder or file, Drizzle's record and weight-map file,
  Integration's folder of local normalisation data). Unlike the fields they are held only where
  the window had them, so an icon of an earlier version, or one kept from an empty window,
  leaves the window's as they are when it is opened. What a window measures of its files is not
  kept: it reads it again as for files added. Reading never looks at the file system; a file
  that is not there is reported when the icon is opened (`CommandIconWindow::load_icon` names it
  in `IconMissing`, the workspace shows the message): a master or a path stays in its field,
  where the window's problems name it too; a file of a list is left out, as Add Files leaves it
  out, since these lists mark no file as not there; a frame of Drizzle's record stays in the
  list, marked as not found, as for any record.
  The windows are `CommandIconWindow`s: `icon_command`, `icon` (the settings as the window has
  them), `load_icon` (refused while a run goes on) and `keep_button`, a `ProcessIconHandle` at the
  left of the command row that emits `keep_as_icon_requested`, which the main window connects to
  `ProcessIconWorkspace::keep`; the window stays open. `ProcessIconWorkspace::open_window` opens a
  process window for an icon of a process and `open_command` for one of a command:
  `MainWindow::open_command_window` opens or raises the one window (as its catalogue entry does)
  and the icon's settings replace the window's, with a status line when it was open with other
  settings, as an icon applied in an open process window says. The files the window works on are
  replaced by those the icon holds.
  An icon of a command dropped on the window of its command, floating or minimised, loads there;
  for Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation and
  Integration every way to an image
  (`apply`, which drops, Apply in the menu and Apply Selected in Order go through) refuses before
  anything runs, with a message that names the icon and says that the command works on files, and
  the menu's Apply is disabled with "Apply: Calibration works on files". `ProcessIcon::step` is only
  for icons of processes, and nothing turns an icon of a command into a step of an engine process or
  an adjustment layer. No MCP tool and no part of the Python API reads or lists process icons. The
  channel commands have no settings to keep.
  Plate Solve (`plate_solve_declaration` in `plate_solve_window.{h,cpp}`) keeps as options the
  scale (`image`, `pixel_scale`, `optics`, `unknown`) with the pixel scale, the focal length and
  the pixel size in the window's units and ranges, the search radius and the distortion order
  (`none`, `order_2` to `order_5`), and as fields the right ascension and the declination as
  typed. `PlateSolveWindow` notes what its fields held when it last filled them from an image
  (`fill_centre`, `fill_scale`, called by `fill_hint`); `icon` keeps a centre or a scale only where
  the fields differ from that, so what the header or the image's solution gave stays "from the
  image" (empty centre fields, scale `image`) rather than becoming numbers, and the numbers of a
  scale from the image stay at their defaults. `load_icon` fills what the icon leaves to the
  image from the hint of the window's image as it is now (`set_target` keeps it). The window's
  Keep as Icon is at the left of the row of Run; `PlateSolveCommand::open_window` connects it,
  and `MainWindow::open_command_window` opens the window as the catalogue entry does (not without
  an image). An icon of Plate Solve is applied to an image: `apply` refuses only icons of commands
  that do not have `applies_to_image`, and `Run::step` hands an icon of a command to
  `PlateSolveCommand::apply_icon`, which activates the image's window (the window of Plate Solve
  follows the active image), opens or raises the window, loads the icon, takes the window's `job`
  and runs `solve` as Run does, showing the result in the window; a run that cannot start (a solve
  runs already, no centre) shows why there and ends at once. The run follows the solve through
  the callback of `solve`, which comes when the step that writes the solution has ended (or when
  the image had that solution already), not through `step_finished` of the session, whose step
  belongs to the command; it advances when the solution was written and otherwise stops with the
  command's message. Cancel is the window's. The command line and the MCP tool `plate_solve` take
  the same hint from the header with what is given instead, so the icon needs no answer from the
  user beyond what Run may ask (the catalogue access, which may ask before going online).
  `app/tests/command_icons_test.cpp` covers the file format with every option and field, files
  of versions 1.0 and 1.1, unknown commands and fields, mutated files, the words, the model (rename,
  duplicate, delete, select, store, save and load), Keep as Icon in both windows and the icons
  opened again (closed, open with other settings, running, a missing master), drops on the windows
  and the refusals on the image paths; `app/tests/plate_solve_icon_test.cpp` covers the icons of
  Plate Solve: the declaration and the file with every setting, older files, the words, Keep as
  Icon with what the image gave left to the image and opened on another image, drops on the
  window, and applying to an image from the menu, in order with a process icon, dropped on an
  image window and from the window's handle, with a failure, a refusal and Cancel.

<!-- MOVED FROM docs/architecture.md 12973-13007 -->

- **Explanations in tooltips** (`app/src/help_tip.{h,cpp}`). A window or side panel explains
  the part under the pointer in its tooltip, so that the explanation takes no room. Its
  `HelpTip`, scoped to the window, holds the explanation the window keeps up to date as the
  pointer moves (the help of a watched control on `Enter` and `Leave`, the part of a plot or a
  row of a list). An application-wide event filter answers `QEvent::ToolTip` for the widgets of
  the scope: it lets the widget and its parents show what they would on their own (the event is
  sent again while no tip handles it), then shows that text first and the explanation below it,
  the same text once, as rich text that wraps at words; a tooltip on screen follows a new
  explanation while the pointer stays on its widget. A fallback (what the window does, how a
  panel's list is used) shows where the pointer rests on the scope or a plain container and
  nothing else explains the place; of nested scopes the innermost explains. The keyboard focus
  shows no explanation. What concerns the image while the pointer is over it (what a click does
  while Halo Removal or Colour Ranges picks, what the frame of Crop does there, what keeps
  picking from working) is the process window's `image_hint`, which the main window shows in its
  status line, as it shows what letting go of a process dragged from the tool panel does, since
  no tooltip shows during a drag.
- **Texts that change without moving anything** (`app/src/steady_text.{h,cpp}`). Every text that
  changes while a window is used is a `SteadyText`: problem and message lines, the states of the settings panels (external
  tools, star catalogue, MCP server), the progress and result texts of Plate Solve and the
  catalogue download, the notes of Spectrophotometric Colour Calibration and the clipping line of
  the stretch editor. A `SteadyText` is a word-wrapping `QLabel` whose size hints do not depend
  on its text: it asks for the width of a short line, takes what the layout gives, and is as high
  as its `TextReserve` at that width, the most of a stated number of lines and the lines of the
  tallest of the texts it can show (`set_possible_texts`, built from the translated wordings
  with the largest figures), bounded by `set_most_lines` where set. It measures again when its
  width, font or style changes, never on `setText`, and signals `reserve_changed` when its
  height does. A text longer than the place is laid out with `QTextLayout` (at words, and within
  a word longer than a line, such as a path), cut at the end of the last line that fits with an
  ellipsis, and shown whole in its tooltip. `SteadyTextPlace` gives several texts that come and go (a
  problem and a message) one such place: it keeps its height whether any shows, and lays out the
  ones shown one below the other, the last taking the rest. Lines shown only at times that are
  not in such a place either keep their room while hidden (`QSizePolicy::retainSizeWhenHidden`)
  or, in the side panels, take their room from the list above the buttons. Labels of one line
  whose width would follow their text (counts, the target of Free Transform, the range of the
  stretch editor) ask for the width of their longest text or are an `ElidedLabel`.

<!-- MOVED FROM docs/architecture.md 13066-13204 -->

- **Size of a process window.** The form reports whether it has a part that gains from room (a
  histogram plot, a curve editor, a text editor: `ParameterForm::gains_from_room`), and the
  process window passes it on (`ProcessWindow::resizable`). A floating window without such a
  part has a fixed size, what its contents need, and no band to resize it from; no floating
  window has a maximise button. A minimised one lies in a sub-window without the maximise hint
  and with `Qt::MSWindowsFixedSizeDialogHint`, which the sub-window takes as "not resizable" and
  `WindowEdgeGrip` as "no band". The workspace does not carry a maximised state to the next
  window activated (`QMdiArea::DontMaximizeSubWindowOnActivation`); the main window does so for
  image windows alone. Process windows are not restored at a start; the size kept for a
  resizable kind gives only the width of a process window, whose height follows its contents.
- **Settings that scroll.** The rows of a `ParameterForm` lie in a frameless scroll area (object
  names `rows` and `rows_area`) below the stretch editor, which stays outside it. The area's
  size hint is that of the rows, so a form that fits looks and measures as it would without it;
  only a form in a process window may scroll (`ParameterForm::allow_scrolling`, so the forms of
  the preprocessing window keep their least size), and its least height is then that of the
  rows replaced by what the area keeps (the stretch editor's least height or a scroll bar's).
  The host already caps a process window at the screen's available room
  (`FloatingProcessWindow::fit_to_contents`), at least at the window's least size, so this
  lower least size is all that the rule needs: below what the contents want the plot gives
  way first, then the rows, and the box layout leaves the plot at its least height once the
  total is below everyone's least. A form that may scroll gives the height its rows need at its
  width (a steady text among them, such as the credits) as its size hint and not as a height
  for its width, which a box layout would take for its least height: the window's panels and
  texts would give way before the rows scroll. The target line and the command row are outside the form and keep their height. A window without a part
  that gains from room keeps its fixed size and gets a scroll bar only where the screen is too
  low for it. When the user unfolds a section of a form that scrolls, it is scrolled into view,
  queued after the host has resized the window.
- **Floating process windows** (`app/src/floating_process_window.{h,cpp}`). Every process window
  lies in a `FloatingProcessWindow`, its frame; so do the other tool windows that the main window
  opens like it (`MainWindow::open_tool_window`: Plate Solve, Combine Channels, Split Channels,
  Preprocessing, Integration, Statistics). The frame is held by the workspace or floats (below).
  Minimised, the same widget moves into a `QMdiSubWindow` of the workspace that is shown
  minimised (`minimise_process_window`, `add_minimised_sub`); restored, it moves back into a new
  frame (`restore_process_window`). Moving the widget (`QMdiSubWindow::setWidget(
  nullptr)` and `FloatingProcessWindow::take_contents` give it up without destroying it) carries
  its parameters, target, pin, preview, sections, a change that waits and a running step
  untouched; nothing is copied.
  - *Held or floating.* A frame that lies wholly within the visible workspace is held
    (`FloatingProcessWindow::held`): it is the widget of a `QMdiSubWindow` of the workspace with
    `Qt::FramelessWindowHint` (`holder`; a frameless sub-window takes no other flag, so the holder
    of a frame of fixed size gets that fixed size, and the band of `window_edge_grip.h` leaves it
    alone), so `QMdiArea` stacks
    it with the image windows by activation and gives it the keyboard as it does for them, and
    `MinimisedWindows` keeps the minimised windows in front of it as of every other window. Any
    other frame floats as a window of its own (*Window flags*). The change (`hold`,
    `float_free`) gives the frame itself another parent, never its contents, so the widgets keep
    their state, sizes and scroll positions; the frame keeps its place on the desktop and its
    size, and the widget that had the keyboard focus gets it back. It happens only when the frame
    is moved by its bar or shown: a held frame dragged so that it would leave the workspace
    floats at once and the bar grabs the pointer (`QWidget::grabMouse`) so that the drag goes on
    in the new window; a floating frame let go within the workspace is held there; a frame
    opened or restored (`show_at`) is held where it lies within the workspace. In all three
    cases one whose height follows its contents counts as within the workspace also where only
    its least height fits below its top (`lies_within_workspace`): let go or opened low, its
    height gives way and its settings scroll, so that a window is not left floating in front of
    the images for the rows that would reach below the workspace. Floating while it is dragged
    out keeps the drag free of the workspace's clipping; holding it only when it is let go never
    makes it jump while the pointer holds it. A held frame stays at its place in the viewport
    (`place_held`): it moves back when the workspace scrolls it, is moved in as far as needed when
    the viewport becomes smaller and goes back when it grows, as minimised windows do. Where the
    system places the windows (Wayland) no workspace is given to the frame (`set_workspace`), and
    every frame floats. The workspace's list of windows has the holders: the image
    windows are those whose widget is an `ImageWindow` (`image_windows`), so Next and Previous
    Image, the lists of open images and the active image never meet a tool window; the main
    window has no tile or cascade command, and the workspace is set never to maximise a window
    that becomes active (`DontMaximizeSubWindowOnActivation`), so a held frame is never
    maximised and a maximised image stays maximised behind or in front of it.
  - *Window flags.* A floating frame is a child of the main window with `Qt::Tool |
    Qt::FramelessWindowHint`, which makes the main window its transient parent. On X11 that is a
    window of type UTILITY with `WM_TRANSIENT_FOR`: the window manager keeps it above the main
    window and only above it, gives it no task bar entry, and minimises it with its group. On
    Windows it is an owned tool window: above its owner, no task bar button, hidden with it. On
    macOS it is a floating panel that hides while the program is not active. Qt's shortcut map
    keeps a window-wide shortcut of the parent working while a tool child is the active window,
    as for the floating panels, so the menus' shortcuts act on the active image. `Qt::Dialog`
    was not taken: dialogs are centred over their parent by some window managers and may go
    behind it on macOS, and their frame offers no way to minimise onto the workspace. A plain
    window with a transient parent was not taken either: it gets a task bar entry on X11 and can
    go behind the main window on macOS. `Qt::WindowStaysOnTopHint` is never set, so the windows
    are never above other programs.
  - *Our own bar.* It draws its own bar with the style's `CC_TitleBar`, the same code that draws
    a sub-window's bar, rather than taking the system's frame: it looks the same on every system,
    holds exactly the buttons it needs (minimise onto the workspace, close; no maximise) and
    matches the floating panels and tool bars, which have no system frame either; held, it looks
    active while its holder is the workspace's active window. The bar moves the window itself
    (`QWidget::move`, or the holder's move, from the pointer's offset) and a resizable floating
    one is resized by hand from a band inside its frame line, a held one from the workspace's
    band (`WindowEdgeGrip`), none of it snapping: the frame goes exactly where the pointer puts
    it. On Wayland, where a client can neither place its windows nor learn where they are
    (`FloatingProcessWindow::system_places_windows`, the platform name), the bar asks the system
    to move (`QWindow::startSystemMove`) and to resize (`startSystemResize`), and no place is
    remembered or restored; the window
    opens where the compositor puts it, and every other part (minimise, restore, the key, drops,
    sizes) works as elsewhere. Moving across monitors needs nothing of its own: the frame is in
    global coordinates and `fit_to_contents` takes the room of the screen it lies on most.
  - *Size.* A window without a part that gains from room has a fixed size (`setFixedSize`),
    which also tells the system not to resize it; `fit_to_contents` sets it again whenever the
    contents ask for another height (`ProcessWindow::size_hint_changed`,
    `PlateSolveWindow::size_hint_changed`, connected queued in `make_floating`) and whenever
    their layout changed without saying so (a line of text set or hidden posts a layout request
    to the floating window, which queues one fit for all of them), at least as wide
    as its contents ask, no taller than the room between its top and the lower edge of its
    room (`FloatingProcessWindow::room`: the visible workspace while it is held, its screen while
    it floats) as far as its contents give way, moved up only by what they need at the least so
    that its command row stays in that room. A resizable process window keeps its width and
    follows its contents in height as well; one whose contents take any height (the table of
    Image Header) and the other resizable tool windows (Combine Channels, Preprocessing) keep the
    size they were given (`FloatingProcessWindow::keeps_size`).
  - *Minimise and restore.* The bar's minimise button, a double click on its title, Minimise in
    its menu and View › Minimise Process Window (Ctrl+M, `FloatingProcessWindow::
    minimise_shortcut`) emit `minimise_requested`; the main window keeps the frame on the desktop
    on the widget (property `starbench_floating_frame`), removes the frame and its holder
    (`FloatingProcessWindow::dismiss`) and puts the widget into a new minimised sub-window, which
    `MinimisedWindows` keeps in front of the image windows and the held frames. Where the user
    left it minimised is kept on the widget too (`starbench_minimised_place`) and given to
    `MinimisedWindows::move_to` once the workspace has minimised it, since `MinimisedWindows`
    keeps places per sub-window and each minimising makes a new one. The main window filters
    those sub-windows: a `WindowStateChange` out of the minimised state, from whatever restores
    it (a double click, the restore button, the system menu, `showNormal`), is taken and the
    widget gets a frame again, queued, at its kept frame brought onto a screen, held where that
    lies within the workspace, so a restored tool window never shows as a restored window of the
    workspace with the workspace's own bar. It comes back as the active window, unless another
    window became the workspace's active one since the restore began (Restore Selected makes the
    window whose menu was used the active one): then a held frame comes back behind it. Ctrl+M
    on the minimised one in front restores it; its text then reads Restore Process Window.
  - *Activation.* Activating a floating window deactivates the main window, and the workspace
    reports no active sub-window; activating a held one makes its holder the workspace's active
    window. The main window takes only image windows from those reports for the active image
    (`sub_window_activated`), so the image a tool window acts on stays the active one in both
    cases, and the menus, undo and redo, the status line and the other tool windows go on
    speaking of it. After minimising, the main window becomes active again with the image
    activated last. What File › Close and View › Minimise Process Window act on is the frame that
    is active, held or floating (`FloatingProcessWindow::active`, `current_tool_window`), else
    the workspace's active window if it is a minimised tool window; the actions follow
    `QGuiApplication::focusWindowChanged`, the workspace's activation and `held_changed`. Closed,
    a held frame closes its holder, so that the workspace activates the window behind it. The
    main window shows tooltips while another window of the program is active
    (`Qt::WA_AlwaysShowToolTips`), as the floating frames do, so a held frame's tooltips show
    while a floating one is active.

<!-- MOVED FROM docs/architecture.md 13329-13340 -->

- **Height of a process window.** A process window opens no taller than the available part of
  its screen (a histogram plot shrinks to its least height, then the settings scroll: see
  Settings that scroll), and grows and shrinks with rows shown or hidden after it opened, a
  section folded or unfolded among them, up to that height, moving up so that the command row
  stays on the screen. Sections folded only for room open where the screen has room for them.
  The tests give the offscreen screen the room of a screen of 1366 x 768 and open Points of the
  hyperbolic stretch (window as high as the room, plot at its least height, settings scrolled to
  the section, buttons unchanged, and as before when folded again), a
  window without a plot with all sections open in a low room, a window made lower than its
  settings, and every process form with and without scrolling at the same size hint. A window
  kept on the screen stays so even where its least height reaches below the lower edge; one the
  user left reaching below the edge is not moved.

<!-- MOVED FROM docs/architecture.md 13376-13386 -->

- **Image session.** One session object per open image (`ImageSession`) holds the image's
  `Document`, made from the file's image without copying its samples, with the document's render
  and its statistics, the preview, and the step running on it. The windows show the render. It is
  the only place that starts computations on image data; windows never call `Process::apply` or
  `Document::apply`. Its interface (the image and statistics shown, preview requests, steps, undo
  and redo, saving) is the boundary between the windows and the document model. Saving,
  exporting and Flatten Image take the samples of the render shown, with the document's
  metadata, and do not render again: after a GPU fallback a new render could differ. A project
  also keeps the layers. A flat save of layers clears the saved history position so that
  closing still asks about unsaved changes. Each save started in the main window has a progress
  bar in the status line until it succeeds or fails.

<!-- MOVED FROM docs/architecture.md 13411-13503 -->

- **Quick pass of previews.** A preview of a pointwise process (`ProcessDeclaration::pointwise`)
  shows within milliseconds, whatever the size of the image, a result for the pixels the view shows,
  and the exact preview of the whole image replaces it (`app/src/quick_preview.h`,
  `ImageSession::show_view_area`). The view tells the session, at every frame, which part of the
  image it shows at which zoom (`ViewArea`). The quick pass takes the view's route from samples to
  the screen (display conversion) on blocks of the image: blocks of k by k pixels, the stride
  k = floor(1 / scale) (with a rounding margin, so that it is k at the view's whole ratio 1:k) or 1
  from 50 % up, that start at the multiples of k and hold a pixel of the part shown or of a margin
  of an eighth of it on each side, cut at the image's edges. The whole document reduced to the
  means of those blocks (`Document::reduced_copy` with `block_means`, of the document's own linear
  samples, a NaN taking no part; at k = 1 its pixels; every layer's pixels, every mask and the
  selection, each image once) is a small document of its own, made once per grid and state; each
  request applies the process to a copy of it with `Document::apply`, or gives an adjustment layer
  its new settings, and renders it. At k = 1 its samples are exactly those of the exact result
  while every adjustment layer is pointwise (layers, masks, opacities, blend modes and the
  selection mix pixel by pixel). The view draws them over the image shown, each output pixel the
  mean of the blocks that start in its span (or the block that holds a span in which none
  starts), summed in the order of `render_display`. With Automatic and pointwise layers, the
  picture is exact from 50 % up if the measurements still apply. Below 50 % the quick pass
  usually applies the process to a block mean. The exact
  picture averages the processed pixels. With a strong stretch a single bright pixel can lift
  the mean enough to turn the entire block almost white in the quick pass.
  When editing a pointwise adjustment layer in a pointwise stack, the quick pass therefore
  splits each block into two groups. Each pixel goes into the brighter group if its brightest
  display channel in the current document render exceeds the block average of that value.
  All layers, masks and the selection use the same groups. The reduced document holds two
  adjacent samples per block, one mean per group. After the render, each contributes in
  proportion to its pixel count. This keeps small stars distinct from the background while
  the reduced picture remains approximate. A layer that needs spatial neighbours still uses
  one mean per block.
  Showing a coarse result first and refining it follows progressive refinement (L. Bergman, H.
  Fuchs, E. Grant and S. Spach, Image rendering by adaptive refinement, SIGGRAPH 1986). The quick
  pass is used for previews of processes, on the target or on all layers, and of adjustment
  layers' settings whose reduced preview is exact or scaled (see "Preview resolution" below)
  while every other adjustment layer that takes part is exact, scales (the whole quick result is
  then one that scales, with the layer's lengths scaled as well) or measures the image and can run
  with a kept measurement; processes that make a selection or change the size, a preview
  resolution of Full and all other cases compute only the exact result. Kept measurements: a
  process that measures what it receives and can run with that measurement again
  (`Process::runs_measured`) reports it in every render. Auto Stretch reports the channel
  statistics including the median and MAD. Balanced Stretch reports the mean median, lowest
  fitted foot, maximum and its count. Statistical Stretch reports the sky of each channel
  and, where needed, the luminance (`ExecutionContext::measurements`, with the
  layer as `LayerFindings`); the session keeps the last few of each adjustment layer with the key
  of its input then (`Document::adjustment_input_key`), and the reduced copy runs the layer with
  the one of its input now (`ExecutionContext::measured`, a `LayerMeasurements` for the render),
  on which the process is pointwise. Where the previewed change cannot reach that input
  (`Document::adjustment_input_depends_on`: a layer above it or outside its unit, or the layer's
  own settings, which a measurement serves as long as it holds what they act on) the quick
  result can be exact at stride 1. Where it can reach that input, the result is approximate
  even at stride 1 (`QuickPreview::approximate`), marked
  as a scaled one is ("approximate" in the marker and the process window, "reduced preview" in
  the readout). Without a kept measurement of the input as it is (an image opened from cached
  composites, which measured nothing) or for a measuring process that cannot run with one (every
  other: Detail Preserving Stretch, Masked Stretch, Arcsinh Stretch and Pixel Math
  where they measure the image, Dynamic Range Compression, Gradient Removal, Neutral Background
  and the like), the exact result alone is
  computed as before; a measuring process previewed on its target or on all layers also stays on
  the exact pass. Only the adjustment layers whose process the render runs decide this
  (`Document::adjustment_runs_in_render`, from the render's own plan): not one that is hidden,
  clipped to a hidden base or below a layer that covers everything below it. It needs no
  statistics of its result:
  a preview is shown with
  the display stretch of the document's state, whose transfers the view applies to each sample of
  the reduced copy exactly as `render_display` does (`display_values`) before it averages.
  This preserves exact results at stride 1. At larger strides the display stretch acts on
  the rendered blocks. The exact preview starts once the parameters have
  rested for 150 ms, so that while a curve point is dragged (the editor reports at most every 60 ms)
  the threads compute quick results; started at once it would compete with them and be cancelled by
  the next request. If storing an adjustment cancels the exact preview, the quick picture
  stays visible until the session adopts the stored result. A new request for the same grid
  and state reuses the reduced document and group proportions even if the previous render was
  cancelled. A pan within the margin needs nothing new. A pan beyond it or a zoom to another
  stride reduces again. Zooming and panning ask for a quick result of the new area until the exact
  result is there;
  where the view reaches beyond the quick result's grid, the state under it shows only until that
  result arrives. Both passes follow latest wins. While the quick result is shown the marker says
  "(for the view; the whole image follows)", or "(reduced to 1/4 for the view; the exact one
  follows)" below 50 %, and the session is busy with the preview (`preview_busy`). The readers of
  values (the readout of the title bar, the colour pickers of the painting tools) take the samples
  of the state shown from `ImageSession::shown_samples`, which computes the asked pixels as the
  quick pass does at stride 1, also where the view shows blocks' means: the step's values, not a
  block's.
  No quick result enters the document, its history, a saved file, a copy of the image or the MCP
  server's answers; Apply computes the step with the reference. A fast GPU variant computes the
  exact result as for other previews; the quick result is the CPU reference's.
  `app/tests/quick_preview_test.cpp` checks the route against `render_display` bit for bit at stride
  1, below 50 % the blocks' means within the samples about each span at random zooms and the exact
  picture within a level at whole ratios, a single bright pixel that fills no pixel of the screen,
  the quick result shown first and the exact one replacing it (held back by `hold_exact_preview`,
  without waiting for a time), latest wins in both passes, the view's pictures at Zoom to Fit, 1:1,
  400 %, 1:4 and after a pan, the selection, every case that falls back, the readers, and that
  ending the preview, undo, redo, Apply, a copy and closing leave no quick result anywhere.

<!-- MOVED FROM docs/architecture.md 13567-13605 -->

- **Kept preview.** When a preview ends while it shows the exact result of its latest request
  (Preview switched off, the window following another image, the window closed, the settings of
  an adjustment layer back at the stored ones), the session keeps that result with its findings,
  the request it answered (process or adjustment layer, parameters, devices, accuracies) and the
  document's state, identified as the reduced copy identifies it (`QuickSource::same`). The same
  preview asked again shows it at once and computes nothing, neither pass
  (`ImageSession::end_preview`, `show_preview`). Any change of the document, another preview
  that computes, a step that ends the preview and the image's closing drop it; so does the render
  cache's limit, beside whose composites it must fit, and it counts in `render_cache_memory`. A
  quick result, a failure, a result still computing (cancelled as before) and a preview that
  reads other open images are not kept. An eligible reference still serves Apply after the
  preview ends (`app/tests/preview_keep_test.cpp`).
- **Repeated measurements.** Document steps and adjustment layers identify exact working copies
  by a weak reference to the immutable original. Auto Stretch keeps channel statistics and the
  two wavelet processes share noise estimates and optional background medians between CPU and
  device runs. Channel and opponent planes have separate entries. Each cache holds at most eight
  entries and keeps no image alive. Standalone wavelet calls use a full sample fingerprint.
  On Qt builds, `engine_benchmark interactive <process> cpu|gpu 24|60 1|3 [profile|sweep]` runs
  five synthetic images through full preview, a parameter change and Apply. Use `auto_stretch`,
  `wavelet_noise_reduction` or `wavelet_sharpening`. The optional profile waits for each device
  dispatch to measure transfers and kernels separately. Compare timings without this option.
  The sweep times five consecutive slider changes after a first preview of the same image.
- **Threads.** Previews, steps, opening and saving run on threads of a thread pool; the results
  come back to the GUI thread through Qt's future watchers, and no Qt object is touched from
  engine threads. The session's document is used by the GUI thread only. Each piece of work gets
  its own copy of the document, made when it starts; copying a document copies no image, only the
  bookkeeping of its layers and history. A step changes its copy and renders it, and when it has
  succeeded the copy and its render replace the session's document and what is shown; a step
  that fails or is cancelled is dropped, which leaves the document, its history and what is shown
  as they were. While a step runs, the windows keep showing the last render, an immutable image
  held by shared pointers, and the GUI thread reads the history for the labels of the Edit menu.
  Each preview computation has its own cancellation flag, which the engine polls. A new preview
  request sets the flag of the running computation and waits for it; only the latest waiting
  request is computed next, and a result is shown only if no newer request came and the document
  did not change meanwhile (latest wins). Statistics of a render are kept with it, so that undo
  and redo, which hand back an image the history holds, do not measure them again; the session
  also keeps them by history position, since a state read back or recomputed is a new image with
  the same samples, and uses them when the render is the state's pixel layers as they are
  (`render_is_exact`).

## Workspace, style and theme

<!-- MOVED FROM docs/architecture.md 11316-11411 -->

- **Workspace.** The main window holds the workspace, in which image windows float and minimised
  process windows lie, and around it the panels: by default below it a console that shows the
  log (each message after its time, its further lines under its first), at the left the tool
  panel and at the right the layers panel with the history panel and the histogram panel below
  it. The menus include File (Open, Preprocessing, Save, Save As, Export (PNG and JPEG for sharing,
  `export_dialog.{h,cpp}`; the image is not changed, `ImageSession::export_image`),
  Close, Duplicate, Duplicate with History, Rename, Channels, Save and Load Process Icons, Quit),
  Edit (Undo and Redo of the
  active image), View (Fit Window to Image, Zoom to Fit, Zoom to Whole-Ratio Fit, Actual Pixels,
  zoom in and out, display stretch and how it takes the colour channels, console, history, layers,
  histogram, tool panel, Workflows, Tool Bars,
  Default Arrangement, Lock Arrangement, Find Process, Minimise Process Window, Next Image and
  Previous Image
  (Ctrl+Page Down and Ctrl+Page Up, also Ctrl+Tab and Ctrl+Shift+Tab: the images in the order
  they were opened, around the ends, minimised ones passed over, `MainWindow::step_image`),
  Process Icons in Front, Arrange Icons), Process
  (one submenu per group of the tool panel, from the same table in `process_catalogue.cpp`, in the
  same order and under the same names and with the same symbols, also for a group of one process,
  the commands on channels included), Selection (below), Layer (below), Device and Help
  (including [Tutorials](ui-principles.md#easy-to-learn)). Under the menus
  is one row: the four tool bars, and after them the options of the active tool in a bar of their
  own; with the labelled buttons on (an option, below) the first bar is the main tool bar in a row
  of its own above it. At the bottom one status line (`status_line.{h,cpp}`, the window's
  `QStatusBar`) holds the hints and explanations of the main window, with the device at its right;
  it shows the first there is of: a message (`showMessage`, the result of an action or a problem,
  for its time), an explanation of what is under the pointer or has the keyboard focus (the status
  tips of menus, of the tool bars' buttons and of controls, taken from the `QStatusTipEvent`s that
  reach the window so that they never wipe out a message, and what the side panels and the process
  icons say about the row under the pointer, through `StatusLine::set_explanation`, gone when the
  pointer leaves), and at rest the hint of the active tool. A text that does not fit is cut at its
  end with an ellipsis and whole in the line's tooltip. Process windows keep their own explanation
  line. The look is the program's own style (`style.{h,cpp}`, `style_controls.{h,cpp}`,
  `style_windows.cpp`): a QProxyStyle over Fusion that draws every control, menu, bar and floating
  window title itself, with a palette of grey steps and one accent colour. The greys come from a
  theme (`Theme`: dark, the default, or light) whose values (`ThemeTones`: the surfaces, lines,
  text greys, the problem colour, the slider knob, the channel colours and the palette's light
  and shadow, the workspace grey and the greys of what lies on it) are defined in `style.cpp`;
  the workspace is near black in the dark theme and a mid grey in the light one, and the accent
  schemes have tones of their own for what lies on it (`workspace_accent_colour` and the focus and
  muted tones beside it, which the style uses for the frames of the windows of the workspace).
  `set_theme` sets the palette of the application and the tooltips again, gives every widget with
  a palette of its own the colours of the new theme (a role equal to the old application palette
  inherits again, another is looked up among the named colours of the old theme and takes the
  same name's value in the new one; a widget on the old workspace grey takes the new one, its
  text looked up among the colours of what lies on the workspace first), gives a `QMdiArea` on
  the old workspace grey the new one, recolours the text of read-only text views and the extra
  selections of editors the same way, and has every widget drawn again; an image view and a
  thumbnail draw their pixels again when the workspace grey around the image is another; `Settings`
  stores the theme under
  `appearance/theme` and applies it when it is made, before the accent scheme. The accent is a named
  scheme (`AccentScheme`: teal, the default, or violet, the first look) whose tones (`AccentTones`:
  the accent, its fill under the pointer and pressed, the text on it, the focus, the muted frame of
  the active window, and the tint and shares of selected rows and checked buttons) are defined in
  one place in `style.cpp` for each theme; every widget asks `style.h` for them when it paints, none
  keeps a copy.
  `set_accent_scheme` sets the palette of the application again (the selection of text, the links)
  and has every widget drawn again, so a choice in Edit › Settings › Appearance
  (`appearance_panel.{h,cpp}`) shows at once in every window; `Settings` stores it under
  `appearance/accent` and applies the stored scheme when it is made, before the main window. The
  named colours, the contrast functions and the looks of buttons (normal, primary, quiet, and the
  switch look of check boxes) are in `style.h`; `style_test.cpp` checks the contrast ratios and
  draws the controls to check their pixels, `accent_scheme_test.cpp` checks the tones of both
  schemes, the restyling of open windows and that no widget paints violet under teal
  (`STARBENCH_TEST_ACCENT=violet` runs the whole app test program in the violet scheme),
  `theme_test.cpp` checks every named colour, the steps and the contrast ratios in both themes and
  both schemes, the controls drawn in the light theme, the stored choice and the restyling of open
  windows, panels, process windows and tooltips (`STARBENCH_TEST_THEME=light` starts the app test
  program in the light theme), and `starbench_app_tour --style` shows a gallery of all controls in
  all states (in the scheme of `STARBENCH_TOUR_ACCENT`, teal unless it says violet, and the theme
  of `STARBENCH_TOUR_THEME`, dark unless it says light). The frame of a floating window is two
  pixels
  wide, so the windows are resized from a band along it that is not drawn, 8 pixels outside the
  frame and 3 within it, the line included (`window_edge_grip.{h,cpp}`, an event filter of the
  application): it belongs to the topmost window at that place, moves both edges near a corner,
  keeps a window's least size, and takes the click from what lies under it. That click is taken
  where the window system delivers it, at the main window's `QWindow`: Qt gives the keyboard focus
  to the widget under the pointer before the application's event filters see a press, and a
  window below that got the focus became the active one, came to the front over the band and got
  the press instead of the resize. The moved edges of an image window snap, and so does one
  moved by its bar
  (`window_snap.{h,cpp}`): an edge within 8 pixels of an edge of another window beside it or of
  the visible workspace jumps flush to it, computed anew from the pointer at every movement, so
  moving on lets go; Shift held switches it off. The workspace moves a window by its bar itself
  (`QMdiSubWindow`); `WindowSnap` follows the press on the bar to its release and corrects the
  window's place whenever it moves in between. Minimised windows snap among themselves when
  `MinimisedWindows` moves them. A tool window snaps to nothing and is none of the windows an
  image window snaps to (`WindowSnap::snaps(const QMdiSubWindow&)`: not the holder of a
  `FloatingProcessWindow`), held or floating: it lies over the images wherever the pointer puts
  it (Floating process windows, below). View › Arrange Windows (`window_arrangement.{h,cpp}`)
  computes the frames of side by side, grid and cascade on the viewport as a rule on rectangles
  alone (`arranged_frames`, tested without a workspace) and applies them to the image windows
  the main window hands it (shown, not minimised, in opening order), restoring a maximised one
  first, as the workspace keeps every window maximised while one is. The interface font is
  carried with the program
  (`program_font.{h,cpp}`, the files under `app/fonts` as a Qt resource) and set at the size the
  system chooses, so that the program looks the same on every system.

## Tool panel

<!-- MOVED FROM docs/architecture.md 12666-12726 -->

- **Tool panel.** A panel at the left (View › Tool Panel, Ctrl+Shift+T; it folds to a narrow
  strip) lists the processes in groups (`app/src/tool_panel.h`). The groups come from one table
  in `app/src/process_catalogue.cpp` that names the processes of each group; a process the table
  does not name is listed under "Other", so a new process appears without a change of the panel.
  Above the groups, while nothing is searched, are the favourites (`FavouriteProcesses`, kept in
  the settings by identifier in the user's order) and the five entries opened last that are no
  favourites (`RecentProcesses` keeps twenty, so that five remain). Folded groups are kept by
  their untranslated titles (`CatalogueGroup::key`). Each row of a process starts with the symbol
  of the process (process symbols, above) at 16 pixels; the rows are as high as the font needs,
  at least 20 pixels (`ToolPanelMeasures`), a title as high after the room before it, and a label
  too long for the panel's width is cut at its end. The rows are drawn by `ToolPanelDelegate`
  and the tree itself (full width, no indentation, the title of the group in view pinned over
  the top); the selection fill and accent bar come from `draw_panel_row_background` in
  `style.h`, shared with the layers and history panels and with `ListRowDelegate`
  (`list_rows.{h,cpp}`), which draws the rows of the File Browser and of the frame lists of the
  windows of preprocessing in the same way (20 pixels, the bar in the first cell only, symbols
  tinted secondary at rest, the columns of metadata muted; `list_rows_test.cpp`). The titles of
  the groups are drawn by `draw_section_title` (`section_title.h`), and folding a group by a
  click runs a `FoldTransition` over the list's viewport. A bridge whose program is not found is
  marked from `external_tool_status`, which finds without running, looked up when the panel is
  made, when the settings dialog closes and when an entry is opened. A dragged process shows
  `process_icon_picture`, the process icon it becomes on the workspace. The search field (View ›
  Find Process, Ctrl+F)
  keeps the processes whose label, identifier or summary contains every word typed, and makes
  the first of them current; Enter or
  a double-click opens a process window, Down goes from the field into the list and Escape
  clears it. The summary of a process is its tooltip, and the status line shows it while the
  pointer is on its row, and for the current process while the keyboard is in the list or in the
  search field with a search typed. The list reaches the bottom of the panel. A process dragged
  onto the workspace becomes a process icon with its defaults; dragged onto an image window, it
  opens its process window pinned to that image (one without parameters is applied to it, see
  below). With both panels unfolded, the workspace at
  1366 × 768 is 916 pixels wide with the panel's default width of 208 pixels; folding the tool
  panel gives it 182 more.

  The panel and the Process menu also list the commands on channels (Combine Channels, Split
  Channels, Extract Luminance) in a group Channels between Background and
  Colour, since that is where users look for them (with the process LRGB Combination, which
  reads other images and so is no adjustment layer), and Integration in a group Preprocessing
  before all others (Integration, below). An entry of the list is a `CatalogueEntry`
  (`process_catalogue.h`): an engine process or a `CatalogueCommand`, a row of a small table of
  identifiers, labels and summaries in the same file, whose texts are also the status tips of
  File › Channels. Both kinds share what the list needs (identifier, translated label and
  summary, symbol), so `catalogue_groups`, the search, the panel's rows and the processes used
  last (stored by identifier; identifiers that are neither a process nor a command are skipped)
  handle them alike; the menu of adjustment layers passes no commands and gets the processes
  alone. The panel signals `open_requested(entry)` and the main window decides in one place,
  `MainWindow::open_entry`: a process window for a process (or the step itself for a process
  applied at once, below), `ChannelCommands::run(identifier)`
  for a command, which is also what File › Channels calls, so the three places act alike, with
  the same status messages when no colour image is active, and note the command as used when it
  acted. The Process menu's entries stay enabled, as those of the processes do (apart from the
  processes applied at once, below, which need an image); File › Channels
  keeps disabling the three commands that need a colour image. A command does less than a
  process: its row has no drag flag and gives no drag data, and the drop targets look an
  identifier up among the processes only, so no process icon, process window or step comes of
  its row (the windows of Calibration, Cosmetic Correction, Debayer, Star Alignment, Local
  Normalisation, Integration and Plate Solve keep their settings as icons of commands, below); there
  are no process instances of it, no "apply again" in the history, and it is no MCP tool and no
  process of the Python API (the channel functions of Python and the command line are separate, see
  Channels). No command has the identifier of a process, which the tests check.

## Preview resolution

<!-- MOVED FROM docs/architecture.md 13504-13558 -->

- **Preview resolution.** How finely the quick pass is computed is one setting for all images,
  chosen in View › Preview Resolution and kept in the settings (`preview/resolution`,
  `app/src/preview_resolution.h`): Automatic, the view's stride as above and the default, so that a
  large image follows a slider without any setting while the full preview follows at rest; 1/2,
  1/4 and 1/8, blocks of 2, 4 or 8 pixels a side, larger where the view shows fewer pixels
  (`reduced_stride`), where a span in which no block starts shows the block that holds it;
  and Full, no quick pass. How a process may be reduced is declared with it
  (`ProcessDeclaration::reduced_preview`, `reduced_preview_with` in `starbench/process.h`):
  *exact* for pointwise processes, previewed on one or two means per k by k block of the part
  shown, bit for bit the step's samples at k = 1 with unchanged measurements;
  *scaled* for Gaussian Blur, Convolution with a shape, Unsharp Mask and
  Dark Structure Enhancement (unless
  `ProcessDeclaration::previewed_full_with` says its values have no counterpart on a copy),
  local processes whose sizes are lengths in pixels (`ParameterDeclaration::scaling`, `PixelScaling::length`), previewed on the
  means of k by k blocks of the whole image with the lengths divided by k (`reduced_parameters`,
  `block_means`), about what the result looks like at that size, with blocks no larger than its
  lengths allow: a length may declare the shortest it may become on the copy
  (`ParameterDeclaration::shortest_reduced`, 0.75 px for the radius of Gaussian Blur and of
  Unsharp Mask), and the stride is then at most the length over it (`largest_reduction`), a
  divisor of the view's stride or else at most a fifth of it, so that blocks do not reach across
  the view's spans where its origin lies on the blocks' grid (`limited_stride`; off the grid each
  span shows the blocks that start in it, shifted by up to a block less one pixel, and a fine
  effect shows only part of itself until the exact pass replaces it): finer than the view where
  needed, and below 2 no quick
  pass at all, since a Gaussian narrower than that hardly reaches the neighbouring block and the
  copy would show almost none of the effect (at radius 1.5 and a view of 1:4 a copy of blocks of
  4 showed 0.29 of it). The quick pass takes the smallest reduction limit among the request
  and all adjustment layers that scale in the render. The preview is *full* for other processes,
  previewed at full size as before, because a reduced copy would mislead: noise reduction and
  sharpening judge the noise of single pixels or of the finest scale, star selections and
  morphology act on stars of a few pixels, stretches, Dynamic Range Compression, Masked Stretch,
  gradient removal and neutralisation measure the whole image, and the rest change the size, read
  other images or the catalogue, or run another program. The visible area at full resolution was
  not taken for them: most measure the whole image, and the others need a margin as wide as their
  reach. `tests/reduced_preview_test.cpp` checks that every process declares one, that exact is
  pointwise, that every length of a scaled process scales and nothing else does, that only a
  length has a shortest length on the copy and how far it lets the copy be reduced, and that a
  reduced copy renders as the document at its pixels. The exact preview follows at rest only
  while it is affordable: when the last exact preview of the process on the image, or without one
  the quick pass scaled by the pixels, took more than 2 s (`set_full_preview_budget`), it waits,
  the marks say "Full Preview for the exact one", and Full Preview in the process window asks for
  it (`compute_full_preview`). Asking is for that one preview: the next ones of the process on
  the image wait again unless the one asked for took no more than a quarter of that time
  (`full_preview_waits`). The title bar says "preview 1/4 of 6000 × 4000"; the readout gives
  a pointwise preview's exact values and, for a scaled one, the reduced copy's sample marked
  "reduced preview". The reduced copy is kept while it serves the same grid, state and kept
  measurements and is counted with the render cache (`ImageSession::render_cache_memory`), as are
  the kept measurements; it runs on the CPU, as the
  quick pass always has, and the exact preview on the device of the Device menu with the same
  variant rule as before. `app/tests/preview_resolution_test.cpp` checks layers, masks and
  adjustment layers bit for bit at stride 1 and as the request on the blocks' means below, the
  chosen strides, the scaled preview against block means, the share of the real effect a fine
  sharpening shows at views of 1:4 and 1:8 and the strides its radius allows,
  Full Preview, Apply after a reduced preview, a change of the document, the words of the title
  bar and the process window, and that the choice is kept.

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 13559-13566 segments 1, 2 reworded, 3 -->

  Sources. Read as well, nothing taken: Pleiades Astrophoto, PixInsight Class Library
  reference, class `pcl::ProcessInterface` (descriptive text only),
  https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1ProcessInterface.html (read
  2026-12-11). Siril (GPL-3.0),
  "Region of Interest Processing",
  https://siril.readthedocs.io/en/latest/GUI/roi.html; Seti Astro Suite Pro (Franklin Marek,
  GPL-3.0), `src/setiastro/saspro/curve_editor_pro.py`,
  https://github.com/setiastro/setiastrosuitepro.
