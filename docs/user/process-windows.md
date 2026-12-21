<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Process windows

This page holds text moved from the former documentation and is not rewritten yet.

## Rows, target line and help

<!-- MOVED FROM README.md 342-368 segments 2, 4, 5 -->

Process
windows come from the Process menu. A process window's rows
read label, number, slider, the numbers of all rows in one column and the sliders in the next. Above
its buttons the target line names what the window acts on ("Target: M31", muted "follows the active
image"); the pin at the end of the line keeps the window on that image whichever image is active
("Target: M31 · pinned") until you release it or close the image, and the Apply button then simply
reads "Apply". The "?" button beside Reset, or F1, opens the help of the process below its
settings: its whole description and what each setting does, as text to read and copy; the button
or Escape closes it, and Help in the context menu of the tool panel (or F1 there) opens a window
with it open. A process that takes up the method, an idea or code of another free program names
it in a quiet line above its settings ("Method: Star Stretch of Seti Astro Suite Pro,
Franklin Marek"); Help › About Starbench lists them all under Acknowledgements.

## Window size

<!-- MOVED FROM README.md 638-639 -->

Drag an edge of a stretch window to give the histogram more height or width. The window
keeps its size when you change settings or reopen it.

## Process icons

<!-- MOVED FROM README.md 874-923 segment 5 -->

"Keep as Icon" in a process window keeps the process with its settings as a process
icon on the workspace, and a process dragged out of the tool panel becomes one with its defaults.
The button can be dragged too, as the icon it would make: onto the workspace to place the icon
there, onto an image to apply the settings as one step, onto another window of the process to
load them there, or onto the Layers panel to add them as an adjustment layer (a process icon or a
process from the tool panel can be dropped there too).
Dragged onto an image instead, a process opens for that image, and so do Plate Solve and the
measuring windows.
Double-click an icon to open it, drag it onto an image to apply it as a step you can undo, or drag
it onto the window of the same process to load its settings there. An icon applied to an image
runs in the window of its process, which opens (or, already open, takes the icon's settings) so
that its progress, Cancel and result are in sight. A process without settings,
such as Invert, has no window: double-clicking its icon applies it, and dragging it from the tool
panel onto an image applies it to that image. The context menu applies several
selected icons to the active image in order, and stops with a clear message at the first that fails.
The windows of Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation,
Integration and Drizzle Integration have "Keep as Icon" too: their icon keeps the options and the
window's other settings (for Calibration also the masters, for Cosmetic Correction its master
dark, defect map and defect list, for Local Normalisation the reference file, an open image there
by its name) and the files it works on: the lights or frames in their order, each switched on or
off and the reference as you set them, Drizzle's record, and the output folder or file.
Double-clicking it opens the window with all of them again; files that are no longer there are
named, and the others are loaded. An icon saved by an earlier version leaves the window's files as
they are. It is never applied to an image.
So has Plate Solve: its icon keeps the search radius, the distortion order, and a centre or scale
you typed; what the header gave stays "from the image". Dropped on an image or applied from its
menu, it solves that image in the Plate Solve window, with its progress and Cancel.
Icons last for the run: File › Save Process Icons… and Load Process Icons… keep them and bring
them back, and with "Keep the process icons between runs" in the settings (off at first) they are
kept in your data folder and are there again at the next start. The files are of one kind
([format](../formats/process-icon.md)).

## The graphical program

<!-- MOVED FROM docs/architecture.md 12727-12823 -->

- **Windows shared by processes** (`WindowMethod` in `process_catalogue.h`). Gradient Removal and
  Gradient Removal by Reference stay two processes of the engine, the command line, Python and
  the MCP tools, but the program shows them as one window, Gradient Removal, with the choice
  Method at its top: Polynomial and Flexible surface are options of `gradient_removal`'s `model`
  (whose own row `ParameterForm::hide_parameter` hides), By reference is
  `reference_gradient_removal`. A window of either process is a `ProcessWindow` of that process,
  with its own form, help, credits, preview rule and icons, titled with the first method's
  process. Choosing a method of the other process emits `method_requested`, and
  `MainWindow::switch_method` makes a window of that process in the old frame's place (the frame
  is made anew there, the old window goes), which takes over the shared Result
  (`shared_window_parameters`), the Background choice, the pin, the preview where it has one and
  the open help (`ProcessWindow::take_over_from`) and the frame's remembered minimised place; a
  running step or a window bound to an adjustment layer keeps its process, and the method shown
  follows settings loaded with the form's signals blocked (the bound layer, undo, redo). Reset
  keeps the method. The help view lists Method first among the settings in place of the hidden
  row (`process_help_text`). `catalogue_groups` leaves the served process out, `listed_entry`
  maps it onto the window's entry for favourites and the entries used last, and the search finds
  the window by the other process's name in English and translated, its identifier and the
  methods' names. The place of the window is kept under the first process's identifier; while
  that has none, a place kept under the other identifier is used. An icon or a step of either
  process opens a window of its process with its method; an icon dropped on the window of the
  other process, or applied to an image while only that window is open, switches it, and the
  status line says when changed settings gave way. A run of icons starts the next icon only once
  the window of the last step has heard that it ended, so icons of both processes share one
  window. `gradient_window_test.cpp` checks the switch and what it carries, both processes
  applied against the processes applied directly, icons and runs of them, history steps reopened
  and applied again, drops, the lists, the places, bound layers, the help and the German texts.
- **Processes applied at once** (`app/src/direct_processes.{h,cpp}`). A process without
  parameters that runs no external program (`applies_at_once`; Invert) has no window to set it
  up. `DirectProcesses` makes one `QAction` per such process, named by its identifier, with its
  symbol, its shortcut (`direct_process_shortcut`: Ctrl+I for Invert; Ctrl+Shift+I is Process
  Icons in Front) and as status tip its summary and what it acts on. The same action stands in
  every list of the Process menu (its group, All Processes, Recently Used) and is added to the
  main window, so that its shortcut is one shortcut. It applies the process with its (empty)
  parameters to the active image through `ImageSession::apply` on the device of the Device menu,
  the path of process windows and process icons: the target rule (the active layer, or its mask
  with Edit Mask), the selection, one step of the history, the console line written by the
  session; the step's message or the refusal goes to the status line, and the process is noted
  as used. The action follows the active image (`active_image_changed`, the session's
  `busy_changed`, `history_changed` and `active_layer_changed`) and is disabled, with the
  reason as its tooltip, without an image, while a step runs and where `no_target_reason` finds
  no target. `MainWindow::open_entry` sends such a process there instead of opening a window, so
  the tool panel and the menu act alike; a drop of it from the tool panel onto an image window
  applies it to that image; a double-click on its process icon applies the icon to the active
  image, and the icon's context menu has no Open; the history panel offers no "Open with These
  Settings" for its steps. Its window is still made for an adjustment layer of it (the menu of
  adjustment layers admits it by `suits_adjustment_layer`), where it shows the target line and
  the flatten button.
- **Process icons.** A process icon keeps a process with settings under a name on the workspace
  (`app/src/process_icons.h` for the icons, `process_icon_layer.h` for drawing them and the mouse
  and keys, `process_icon_workspace.h` for applying, dropping, menus and files). Icons are made with
  "Keep as Icon" in a process window (a click, or a drag of the button to a place), by dragging a
  process out of the tool panel, by loading a file, and through
  `MainWindow::add_process_icon(process, parameters, name)`, which the history uses. The button
  Keep as Icon of every window that has it is one class, `ProcessIconHandle`
  (`process_icon_handle.h`): a click keeps the icon in a free place; dragged past the drag
  distance it carries the icon in the data and through the drop code of an icon dragged on the
  workspace, so that the workspace makes the icon where it lands, an image applies it (or refuses
  an icon of a command on files), and another window of the process or command takes its
  settings; its own window takes nothing (`ProcessIconHandle::dragged`). Settings that fail the
  process's check start no drag: the drag keeps the icon as a click does. Dropped on the layers
  panel, the button, an icon and a process of the tool panel become an adjustment layer
  (`LayersPanel::process_drop` and `drop_process`, through `LayerActions::new_adjustment_layer`
  with the parameters; `ImageSession::adjustment_layer_problem` gives the refusal while
  dragging). They lie on a
  layer behind the windows; new icons go to the first free place in rows at the bottom of the
  workspace, preferring places no window covers. View › Process Icons in Front (Ctrl+Shift+I) puts
  the layer in front of the windows until Escape, a click on an empty place or the activation of a
  window. Each icon is a chip like a control that shows its name, its process's label and the symbol
  of its process (process symbols, above) in the secondary text colour; selected icons have the fill
  of a selected row and a frame in the accent colour, and when several are selected a number at each
  gives the order in which they are applied. The tooltip and the status bar list the parameters that
  differ from the defaults in words, such as "Midtone: 0.15 instead of 0.5"; a point list as its
  number of points with the points, a text in quotation marks, both shortened to a line. Icons are
  selected with a click, Ctrl or Shift and a click, a rubber band or Ctrl+A; they are moved by
  dragging or with Ctrl and the arrow keys, renamed in place (F2 or the menu), duplicated (Ctrl+D)
  and deleted (Delete). The arrow keys move the focus between icons, Space selects, Enter opens and
  the Menu key opens the context menu. A double-click opens a process window with the icon's
  settings (an icon of a process applied at once is applied to the active image instead); on the
  empty background of the workspace it asks for images to open, as File > Open does. An icon dropped
  onto an image window is applied to it as a step of its history, through `ImageSession::apply`;
  dropped onto the process window of the same process, it loads its settings there. "Apply Selected
  in Order" (context menu) applies the selected icons to the active image one after the other in
  reading order (rows from the top, each from the left), as one step each; it stops at the first
  step that fails or is refused and says which step it was, why, which icons were applied before it
  (Edit › Undo takes them back) and which were not. Positions are kept as the user placed them and
  shown within the workspace when it is smaller. The icons last for the run unless the user
  switched on "Keep the process icons between runs" in the settings (`Settings::keep_process_icons`,
  off at first): then they are kept in `process-icons.sbicons` in the data location
  (`QStandardPaths::AppDataLocation`), every change is written within a moment through a
  temporary file, and the next start reads them. Switched on during a run, the icons on the
  workspace are kept in place of the file's (`keep_icons_as_set`, which `main.cpp` uses): written
  within a moment when there are any, and the file is not read into the workspace; an empty
  workspace leaves the file as it is until the first change. Switched off, the file stays as it
  is. The format is described in [Process icon files](../formats/process-icon.md);
  reading never runs a process. Tests give the icons files of their own, and only `main.cpp` uses
  the data location.

<!-- MOVED FROM docs/architecture.md 12914-12972 -->

- **Process windows.** Generated from the declaration of a process: one control per parameter by
  its type (number field and slider, check box, list, curve editor, text editor), in sections
  by the parameters' groups. Labels and controls stand in columns of one grid for all sections,
  so that they line up from one section to the next: the labels, then the number fields, then
  the sliders, which take the width; check boxes and lists span the last two columns from the
  numbers' left edge. The labels' column keeps the width of the widest label of any section,
  folded or not, and the number fields share one width, the widest a field asks for its range
  (`form_layout::set_one_width`), with right-aligned digits. Below the settings, from top to
  bottom: the target line (`TargetLine`, `target_line.{h,cpp}`: the target symbol, the target's text with the
  image's name as a marker that the line cuts in its middle where it is narrow, a muted note that
  gives way first, and the pin as its child at the right end); and one command row: Keep as Icon,
  Preview, the help button, Reset and the apply button, whose place the progress and Cancel take
  while a step runs. The target line asks room for a name of at most 20 average characters and,
  whatever it
  says, at least for "Target:" with such a name and "follows the active image", so that the
  window keeps its width when the target changes. The apply button reads "Apply" or "Select";
  its tooltip holds what the button used to say ("Apply to M31 › Stars through the selection")
  and the file. The spacings are those of `app/src/form_layout.h`, made of the steps of
  `app/src/spacing.h` (4, 8, 12, 16 and 24 pixels, each with its uses), from which every layout
  of the program takes its margins and spacings, and which the style gives a layout that sets
  none (`spacing_test.cpp`); the rows of settings use `parameter_row_spacing`. A parameter that
  the values do not use (`used_when`) keeps its row,
  disabled, with its value. The controls keep a value set from
  outside (a history step, an icon, a file) exactly until the user changes it, also where the
  fields show fewer decimals. Values the engine refuses, and combinations that
  `Process::check` refuses, are shown with the engine's words and disable Apply. With a target,
  the parameters are also checked against its size (`Process::check_for`, such as a crop
  rectangle that must lie inside the image): the problem line says why ("Cannot apply or
  preview: ..."), Apply is disabled, and the check follows the target's size through steps, undo
  and redo. Applying a crop twice is not prevented by anything else: the message of the step
  gives the new size and the old one, and undo is one step. The problem line and the message
  line share one `SteadyTextPlace` below the command row, which keeps its height whether either
  shows: two lines (three for a process that waits for the star catalogue), or the lines of the
  longest message known up front (no image, the licence of a bridge, the problems of the settings
  the window opens with), so that the window keeps its size as they come and go.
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

<!-- MOVED FROM docs/architecture.md 13008-13065 -->

- **Sections.** `ParameterForm` starts a section wherever the group of the next parameter
  differs from the one before; parameters without a group stand above the sections without a
  header, and advanced ones without a group form the last section, "Fine tuning". A section's
  header (a `SectionTitle` of `section_title.h`, object name `section_<group>`) folds and unfolds
  the rows below it on a click of its title or chevron, or on Space or Enter; its accessible
  description says whether it is folded. `section_title.h` holds the one section title of the
  program: its measures (`SectionTitleMeasures`), its font (a pixel smaller, `title_weight`,
  spaced by 0.2 pixels) and `draw_section_title`, used by `SectionTitle`, by the group titles of
  the tool panel and by the style for the labels of group boxes (the Settings dialog), there
  without a chevron. A fold by the user runs a `FoldTransition` of 120 ms (OutCubic) over the
  rows' viewport: a cover widget beside the viewport, transparent for the mouse, draws a picture
  of the area taken before the change with the rows below the section's title at their height
  of the moment, and for an opening a picture taken once the window has its new height. The
  window and its layout take their end state at once, so the buttons move once, as without the
  transition. `set_fold_transitions` switches the transitions on, off, or to the system's
  animations (`QApplication::isEffectEnabled(Qt::UI_General)`); the tests switch them off in
  `test_main.cpp`, and `section_title_test.cpp` switches them on, checks that nothing above the
  folded rows changes while one runs, and ends them with `FoldTransition::finish_all`. A section
  of advanced parameters starts folded, and so does one named in the declaration's
  `folded_groups`; the main window opens the latter where the workspace has room for the window
  with it open, unless the user has decided about it. A
  row hidden by a fold keeps its value
  and its enabled state. Rows that the process window adds (the parts of a star removal, the
  combination of a selection) go into the last section that starts open, or above the sections
  where all start folded; the "Fine adjustment" row is the last of the section that holds the
  symmetry point. The width of the form is measured with every section open, so that the
  window keeps its width as sections fold. Which sections the user folded is kept per process
  (`SectionMemory`, `section_memory.{h,cpp}`): in the main window for the session and in the
  settings (`process_sections/<process>/folded` and `.../unfolded`, the untranslated group
  titles) for the next start. Folding by the program (a step or icon loaded into the window
  unfolds the sections whose values differ from their defaults) is not remembered, and Reset
  leaves the sections as they are.
- **A process window opens with the defaults.** `MainWindow::open_process_window` makes every
  window with the defaults of its process; nothing is kept from one window of a process to the
  next, in the session or in the settings. A caller that opens the window for a process icon, a
  step of the history or an adjustment layer sets their settings afterwards. Earlier versions
  kept the settings each process had the last time (`process_windows/last_settings/<process>`)
  and a switch for opening with them (`process_windows/open_with_last_settings`); `Settings`
  removes both keys when it is made, so that nothing unread stays in the store. Why not: see
  docs/developer/ui-principles.md, "Windows and panels".
- **The window of Image Header.** A process declared `header_only` shows a `HeaderEditor`
  (`app/src/header_editor.{h,cpp}`) in the place of its settings, which stay hidden: a tab
  Keywords with the header as a table (#, Name, Value, Comment, Status) over a model that builds
  its rows once per change and hands the view only the rows in sight (fixed row heights, fixed
  column widths, a filter that reads the rows directly), so that tens of thousands of HISTORY
  records stay responsive; and a tab Properties (`image_properties`). The writer's records come
  first, dimmed, with the reason as their tooltip. A cell edited in place, Add (a keyword,
  COMMENT or HISTORY after the chosen record), Remove and Move Up and Down each become one edit
  of the list, relative to the header as the edits before left it; an edit of the record the
  latest edit added or set changes that edit instead where the header comes out the same.
  Status marks added, changed, moved and removed records (removed ones stay struck through in
  their place) and says who reads a keyword. The table sorts by any column for looking; the
  column # sorts it back into the order of the file, and moving needs that order and no search.
  The edits are the form's text parameter both ways, so Keep as Icon, Reset, an icon opened or
  applied, and a step opened from the history work as in every window. The table follows the
  target and its history; the pending edits stay and are shown on the new header, and the
  problem line says when they do not fit it. After Apply the edits are cleared. The target line
  names the image without a layer or the selection, and there is no preview.

<!-- MOVED FROM docs/architecture.md 13205-13328 -->

  - *Enumeration.* `process_windows()` lists the floating and the minimised process windows in
    the order they were opened (a number set on each when it opens), so the layers panel finds
    the window of an adjustment layer either way and brings it back to the front, and the active
    image reaches every process window. Process icons dropped on a frame, held or floating, load
    into it as on a minimised one (`ProcessIconWorkspace::watch_floating`, and the holder's
    widget is looked through). The MCP tools list images
    only, never process windows, and apply processes without opening any; no coordinates of
    windows pass through them. The main window hides its floating frames while it is minimised
    and shows them again with it, also where the system would leave tool windows on the screen
    (the held ones go with the workspace), and closes all frames first when it closes.
  - *What is kept* (`ProcessWindowPlaces`, `process_window_places.{h,cpp}`): per kind of tool
    window (the process identifier, or the window's key such as `plate_solve`) the corner of its
    frame in global coordinates (`process_windows/<key>/position`) and, for a resizable one, its
    size (`.../size`), written when a window opens, is moved or resized by the user, is
    minimised or closes. A window opens at the kept corner, else at the top right of the visible
    workspace, in the state that place means (held where it lies within the workspace); one
    opened where another frame lies already moves a step down. A frame
    that lies on no screen any more (a monitor that is gone, or a kept frame restored after
    that) is brought onto the nearest screen (`FloatingProcessWindow::onto_screen`). The tests
    replace the room of the offscreen platform's one screen (`set_room_for_tests`,
    `test::ScreenRoom`) to try the screens users have.
- **Curve editor.** A point list parameter is edited in a plot (`app/src/curve_editor.h`), for any
  process that has one; limits, counts, decimals, examples and how the points are joined come from
  the declaration. Where a choice of the process chooses the curve (the curve shape of `curves`),
  the form gives the editor the chosen curve with every change of the values, and the plot and
  the pictures of the examples are drawn again with it at once. The rules (`PointListEditing`)
  keep x strictly between the neighbours, the number of points within the limits, and every
  value rounded to the decimals; the plot draws the curve from `point_curve_values` at every
  column. A click adds a point on the curve and drags
  it, a double-click or Delete removes one (not below the least number, which is said), Escape
  during a drag puts the point back; Tab reaches the plot, the arrow keys move the selected point
  by a hundredth of the range (with Shift by one step of the decimals), Ctrl and the arrows, Home
  and End select, Insert adds a point halfway to the next. Below the plot, number fields give the
  selected point exactly; Examples, Default, Pointer and Log complete it. Behind the curve is the
  histogram of what x stands for (`PointInput`, for Curves chosen by Acts on: the samples per
  channel, the luminance, L* / 100, C* / 200, a*, b*, the HSV hue or saturation, or one channel
  in its colour), computed by `point_input_image`; the marker, the name of the axis in the
  plot's corner and the tooltips of points and fields follow it. For the hue, a* and b* a strip
  of the colours of the axis (`point_input_colours`) runs along the bottom and the left of the
  plot, and for a* and b* their grey, the middle, is marked on both axes. It is drawn linear or
  with Log on a logarithmic scale as in
  the stretch windows, each channel with its own line pattern, computed on a thread of the pool
  and again when the target or its state changes.
  With Pointer on, the samples under the pointer in an image window of the target are marked with
  a line per channel, its letter, and a dot where it meets the curve. While a point is dragged the
  value is reported at most every 60 ms, so the preview follows without piling up requests.
- **Stretch editor.** `midtone_stretch`, `generalised_hyperbolic_stretch` and `arcsinh_stretch`
  have a histogram above their controls (`app/src/stretch_editor.h`), and so does Range Selection
  (`brightness_selection`): its histogram is that of the values its limits apply to, computed by
  `range_selection_values` on a thread of the pool whenever the target or Select by and Measured
  on change, shown over the whole range, with the weights (`range_selection_weights`) as the
  curve, handles for the lower and the upper limit and, below, the weights the pixels get before
  the blur; its Pointer marks the value of the pixel under the pointer, from those values. A
  check box Link limits below the upper limit (a table of `parameter_form.cpp`, a setting of the
  window rather than a parameter) moves the other limit by as much as the one the user moves,
  by its row or its handle, so that the width of the range stays; at 0 or 1 both stop. The form
  asks `StretchEditor::create` for one by the process identifier: a table keyed by identifier
  binds the parameters to handles below the plot, names the curve (`starbench/stretch_curve.h`,
  `starbench/selection_curve.h`) and the values of a selection, and says whether clipping is
  counted and whether a Peak button sets the symmetry point; the declaration stays plain data.
  The number fields stay and follow the handles both ways: black point, midtone (drawn at
  black + m (white - black)) and white point, or LP, SP and HP, each kept between its
  neighbours. Drag, or Tab to the plot, Ctrl and the arrows to choose a handle and the arrows
  to move it by a hundredth of the range shown (with Shift a thousandth); Escape during a drag
  puts it back. The plot (`app/src/histogram_plot.h`, which also draws the curve editor's
  histogram and pointer marker) shows each RGB channel in its colour, linear or logarithmic,
  with the transfer curve over it; the wheel zooms about the pointer, a drag on the empty plot
  or Shift and the wheel moves the range, and Whole range shows 0 to 1 again. The first view
  is fitted to the sky background: from ten interquartile ranges below the median of the
  samples to twenty above it. The input histogram, pointer marker and clipping figures follow
  the pixels or mask selected by `Document::target`, including when the active layer changes
  without a history step. An adjustment layer's own window uses `Document::adjustment_input`.
  With All layers the composite provides a common reference. A process that makes a selection
  reads the composite directly. The histogram is computed once per target state on
  a thread of the pool, in bins that follow the float format (each octave from 2^-24 to 1 cut
  into 4096 bins, so a bin is a 4096th of its brightness wide: 2.6e-7 at a background of
  0.001). Below it, the histogram of the result in 1024 bins is computed from those bins
  through the curve, not from the image, so that it follows every move at once: the samples
  of an input bin are taken as spread evenly between the curve's values at its edges. It
  differs from the histogram of the stretched image only by samples whose bin straddles an
  output bin edge (tested against the stretched image). For the midtone stretch a line gives
  the samples at or below the black point and at or above the white point, with their share;
  for the linear curve of the hyperbolic stretch those at or below its black point. A click on
  the plot (pressed and released within 4 pixels, not on a handle) sets the symmetry point, or
  the black point of the linear curve, to the brightness there; a longer drag moves the range.
  Only the handles of parameters the chosen curve uses are shown. Values from handles, clicks
  and Peak are kept to the seven decimals of the points (the steps of the arrow keys too).
  The two stretches with targets (above) have `TargetButton`s as the curve editor has, RGB, R,
  G and B, with one button Reset whose click sets the stretch of the target back and whose menu
  holds Reset Stretch and Reset All Stretches; they lead the row of the view's buttons below
  the plots, so that they take no line of their own and the window keeps the least height it
  has without them. The row of a single channel's parameter shows the label and help of the
  row of all channels (`ParameterForm::shown_parameter`), so that the labels' column keeps its
  size; its own label and help are its accessible name and
  description. The editor gives the table's functions the parameters with the target's values in the places of those
  of all channels (`target_values`) and turns their edits back into the target's identifiers,
  so that the table stays one per process; the form shows the rows of the target edited
  (`decides_row`, `row_shown`) and the fine adjustment offers its settings. The histogram is
  that of the target's input, the image after the stretches before it in the step (at most
  `chain_pixels` of it, as for Curves, computed on a thread of the pool), the pointer's marker
  goes through them on one pixel, and the histogram of the result goes through the rest of the
  step channel by channel. A single channel's target draws its channel strongly and the others
  at a third (`HistogramPlot::set_emphasis`); the other changed stretches are drawn pale
  (`set_other_curves`). A grey image, or Each channel by itself, disables R, G and B; a
  `SteadyText` line says which stretches a grey image keeps without applying them.
  The arcsinh stretch has the black point as its handle (a click sets it), the curve of each
  channel and the clipping at the black point and at 1. Its buttons Black point and Strength
  find them in the target on a thread of the pool (`arcsinh_stretch_settings`), fill them in
  and set their choices to Given value, so that they can be changed; while a setting is to be
  found when the process runs, the editor finds it too, draws the curve with it, and a
  `SteadyText` line below the plot, shown only while it has something to say so that the editor
  keeps the least height of the other stretches, says what was found or why nothing could be.
- **Fine adjustment.** At the end of the section of the points of
  `generalised_hyperbolic_stretch` (a flag of the stretch editor's table), which starts folded
  for room, a row "Fine adjustment" (`app/src/fine_adjustment.h`) chooses
  one real parameter of the declaration and changes it with a slider that springs back to its
  centre: a drag changes the value from where it started, in proportion to how far the slider
  is from its centre, by up to a throw of 10 %, 1 %, 0.1 %, 0.01 % or 0.001 % of the
  parameter's range at either end; the arrow keys change it by a hundredth of the throw. The
  value is kept to at least seven decimals, within the parameter's range and, for a point with
  a handle, between its neighbours; the field, the plot and the preview follow while it is
  dragged. Parameters the curve does not use cannot be chosen; those of the targets the stretch
  editor does not edit are not listed (`FineAdjustment::set_offered`), and the settings of the
  target edited are listed by the labels of those of all channels.

<!-- MOVED FROM docs/architecture.md 13341-13369 -->

- **Text editor.** A text parameter is edited in a fixed-width field of several lines
  (`app/src/expression_editor.h`): the value is reported, and checked by the engine, when typing
  pauses for 300 ms or the field loses the focus. The problem line says what is wrong in the
  engine's words, and the name, number or character where the engine found the mistake
  (`Process::check_problem`) is underlined with a wave and tinted. Examples come from the
  declaration, named by what they do where the declaration says so (`example_labels`), the text
  in the tooltip; when the declaration has a reference, a list under the field shows it by group,
  and a double-click writes a name or call at the cursor with its arguments selected. A window
  can add a group of its own at the top (`set_inserted_entries`: Pixel Math's open images),
  whose entries are written as they are.
- **Matrix editor and kernel view.** A text that holds a matrix (`TextParameter::holds_matrix`,
  the weights of Convolution) is edited in a grid of number fields (`app/src/matrix_editor.h`):
  odd numbers of rows and columns up to 15, more adding zeros all around and fewer cutting all
  around so that the centre stays, the centre field framed in the accent colour and in bold, the
  examples as templates, the sum of the weights below, a table pasted into a field replacing the
  matrix (a text the process's reader takes as a matrix with the reader's meaning, semicolons
  ending rows; lines of two or more fields each with semicolons between them, and a text the
  reader refuses, as a spreadsheet's table, tabs or semicolons between numbers, line ends
  between rows and decimal commas), the arrow keys
  moving between fields, and a switch to the text in the text editor. Large grids scroll inside
  a room of five by five fields. The grid writes one row per line with single spaces, each number
  as the shortest text that reads back as it; a text set from outside stays word for word until
  a field changes, and one the process's reader refuses (`read_convolution_matrix`) is shown as
  text, unchanged, with the mistake marked and the grid unavailable. Below the choice of the
  kernel a view (`app/src/kernel_view.h`) draws the weights of `convolution_kernel`, row 0 at the
  top, negative ones in the accent colour with a bar across, and says the size; a shape larger
  than the picture is drawn from weights some taps apart, computed without the others, so that
  a kernel of 2001 x 2001 taps costs fewer than 9,000 weights per change. For a kernel image it says
  the size and channels of the open image.

## Target line

<!-- MOVED FROM docs/architecture.md 13370-13375 -->

- **Target.** The target line names the target, "Target: <image>", with the muted note "follows
  the active image", or "Target: <image> · pinned". Where the window is too narrow for the text,
  the note gives way first, then the image's name is cut in its middle; the tooltips of the line
  and of the apply button give it whole, with the file; the name never makes the window wider.
  The target is the active image; the pin fixes it to the image that is the target when the pin
  is set. With no image, Apply is disabled and the line reads "Target: no image is open".
