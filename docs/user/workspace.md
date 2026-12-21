<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Workspace

This page holds text moved from the former documentation and is not rewritten yet.

## Start view

<!-- MOVED FROM README.md 383-461 segment 5 -->

The workspace shows the logo in a grey
just above it
and, while no image is open, how to open an image and the images opened last, which open with a
click (File › Open Recent lists more). A picture with the logo and the step being loaded
shows while the program starts. Both can be switched off in the Appearance tab (Workspace
background: Logo or Plain; Show the start picture), the start picture also for one run with the
environment variable `STARBENCH_NO_START_PICTURE=1`; `STARBENCH_START_PICTURE_STEP_TIME=3000` holds
every step of the start for that many milliseconds, to look at the picture (a click ends it).

## Named workspaces

<!-- MOVED FROM README.md 529-544 -->

**Named workspaces.** File › Workspaces › Save Workspace As stores a session in a
`.sbworkspace` file. Save each edited image first, as a Starbench project to include its
layers and variants. A workspace keeps paths to the files, small previews, window positions,
zoom, view centres, display stretch, the panel arrangement, process windows and process
icons. For unchanged files it remembers how you scaled the data numbers and whether you
opened the saved layers or the changed XISF picture. It also keeps the reusable settings
of each process window. Separate tools such as batch windows have their own files.
Keep the workspace private if the paths, settings or previews contain personal information.

Use Open Workspace or Recent Workspaces to switch. Only one workspace is active at a time.
The active image opens first. Choose Load Image in another preview to load the full picture
and its pinned processes. Missing or changed files remain visible as previews. Choose
Locate Image to select the file again. Pinned processes stay with the original file.
Save Workspace updates the active workspace, including previews still waiting to load.
Close Workspace returns to the ordinary process icons. Clearing the recent list leaves
the files on disk.

## Tool bars

<!-- MOVED FROM README.md 792-822 segment 2 -->

The line under the tool bars says what the chosen tool
does, and what it would act on, at every moment. Each group of tools is a bar of its own with a
grip at its start: drag it to another edge of the window or out of it, or hide it in View › Tool
Bars; View › Default Arrangement puts everything back. View › Lock Arrangement holds the panels
and the tool bars where they are and at their sizes, so that nothing is moved by accident: their
headers, handles and the lines between them no longer drag, while folding, showing and hiding
them still work. The first bar is the Main Tool Bar, in a
row of its own under the menus: Open, Save As, Undo, Redo and Show Selection Only, the three
commands of the menus with their names beside their symbols (the arrow beside Show Selection Only
offers the other ways of showing the selection). View › Labelled Buttons switches these three
off and on; off, the first bar holds Undo and Redo alone, in the row of the other bars.

## Tool panel

<!-- MOVED FROM README.md 874-923 segment 1 -->

The tool panel at the left (View › Tool Panel, Ctrl+Shift+T) lists the processes in groups, with the
ones you used last at the top; type into its search field (Ctrl+F, or Find Process at the top of the
Process menu) and press Enter to open the first match. The Process menu lists, below Find Process,
the processes used last and all processes by name, then the groups of the panel. Its group Channels,
also in the Process menu, holds the commands of File › Channels: Combine Channels, Split Channels
and Extract Luminance. They make new images rather than change one, so they cannot be kept as
process icons; nor can Statistics, Star Measurement, Aberration Inspector and Field Illumination
in the group Information, which only tell about an image.

## Panels and their arrangement

<!-- MOVED FROM docs/architecture.md 11412-11521 -->

- **Panels and their arrangement** (`panel_dock.{h,cpp}`). The tool panel, the history, the
  layers, the histogram and the console each lie in a `QDockWidget` of the main window
  (`PanelDock`) whose title bar is the panel's own header (`PanelHeader` in `small_widgets.h`),
  docked and floating, so
  there is one kind of header and no title bar of the system. Dragging the header docks the panel
  at another edge, stacks it onto another panel as tabs, or floats it as a window of its own
  (a frameless tool window of the main window, also on another screen); a press starts both a
  click and the dock widget's drag, and once the pointer has moved by the distance of a drag the
  click is given up, so folding and moving do not interfere. The header says that it can be
  taken: a grip of six points at its right end (`Icon::grip`), which brightens, and an open hand
  as the pointer, wherever a drag moves the panel (everything but the chevron and the title,
  which fold it), with a tooltip that says where a panel can go. Where the system moves windows
  itself (Wayland) the header asks it to. A floating panel has a frame line, is resized from a
  band of
  five pixels inside it, and has two buttons in its header that put it back where it was docked
  and hide it; the header's context menu floats, puts back, folds and hides. Its status tips are
  sent on to the main window, whose status line would otherwise not see them across the window
  boundary, and the main window's shortcuts keep working while it is active.
  Folding is the dock widget's: at the left or right edge the panel is replaced by its folded
  strip (`FoldedPanelStrip`) and the dock widget's greatest width becomes the strip's; at the top
  and bottom and floating the body gets a greatest height of zero, so that the dock widget is as
  high as its header. The main window then gives the room to the workspace, and the panel sits at
  the very edge: folded, the console is exactly its header, directly above the status line, and
  unfolded it can be made as low as two lines of messages (the least height of its text field).
  The panels docked at one edge fold and unfold together; a panel brought to an edge
  takes the state of the panels there from it, and unfolding gives every panel at the edge the
  size it had before the edge narrowed, all in one call to `resizeDocks`. The View menu's entries
  (`PanelArrangement::view_action`) are checked while a panel is shown unfolded and in front;
  choosing one shows, unfolds and raises the panel, or hides it. The tools lie in four tool bars
  (`SectionBar`, a `QToolBar` each): Undo and Redo, Pointer and Move, Selection Tools, Painting
  Tools, side by side at the top in that order by default, the row no longer than the one strip
  with separators was (476 pixels against 475; the handles take the separators' place). Each
  moves on its own by its handle (seven pixels; with the margin before it the drag takes it from
  the bar's edge) to every edge, vertical at the left and right, and out of the window, where it
  is a frameless tool window of the main window with the bar's name as its title; its status tips
  are sent on to the main window as a floating panel's are. The style draws the handle as the
  panels' grip (`Icon::grip`, turned across a vertical bar), in the secondary text colour and in
  the text colour while the pointer is over it; there the pointer is an open hand (closed while
  dragging) and the tooltip names the bar and says where it can go. The tools of all bars are one
  `QActionGroup`; the shapes and the pointer are also in the Selection menu and the painting
  tools and the move tool in the Layer menu, so that a hidden bar's tools are still chosen by
  their keys (a shortcut counts only for an action in a visible widget or menu). The options bar
  is not movable and stays at the top after the bars there, so that a vertical bar leaves no
  option out of reach. View › Tool Bars has an entry per bar (the bar's `toggleViewAction`),
  checked while it is shown. The labelled buttons (`main_tool_bar.{h,cpp}`, `MainToolBar`, made
  in `MainWindow::build_menus`) are an option of the View menu (Labelled Buttons, before Tool
  Bars, stored under `main_window/labelled_buttons` when it is chosen, on when nothing is
  stored): they put File › Open, File › Save As and Selection › Show Selection Only into the
  first bar around Undo and Redo, which is then titled Main Tool Bar. Each button is a
  `QToolButton` whose default action is the menu's action (so text, tip, shortcut, enabled and
  checked state are the action's), held by a `QWidgetAction`, with a line icon of its own
  (`Icon::folder`, `Icon::on_disk`, `Icon::selection_on`) that it sets again whenever the action
  changes, since the menus show these entries without one; Show Selection Only has a split
  button whose menu holds the three actions of its group. Names beside the symbols along the
  window, the symbols alone in a vertical bar. At 1366 pixels the labelled bar (393 pixels) and
  the row of the other bars and the widest options (476 and 882) do not fit one row, so at the
  top the bar has a row of its own above the others (`insertToolBar` before the first of them and
  `insertToolBarBreak`), made before the buttons go in so that the bar is never laid out too
  narrow, and again after `PanelArrangement::tool_bars_placed` (emitted by `move_tool_bar` and
  `restore_default`). Switched off, the bar goes back to the front of the others' row and the
  buttons' actions are removed, not hidden, so that the bars, the panels and the workspace have
  the geometry they have without the option. The test settings and the tour store it off;
  removing the option is removing these two files and their lines in `build_menus`, the
  signal, `TestSettings` and the tour. When the main window
  closes, `PanelArrangement::store` writes its geometry (`saveGeometry`: place, size, and whether
  it is maximised, with the size it has when it is not), its state (`saveState` with a version,
  2 since the tools lie in bars of their own; the state holds the places of the panels and the
  bars, floating geometries and which are hidden), the folded panels and their unfolded sizes to
  the settings; `MainWindow::restore_arrangement`,
  which `main.cpp` calls before the window is shown and not the constructor, so that tests and
  tours start from the default arrangement, restores the geometry first and the state after it. A
  window or a floating panel or bar that would lie on no screen is moved onto one; a state of
  another version (version 1 had the tools in one strip) or one that cannot be read leaves the
  default arrangement (View › Default Arrangement, which does not change the window's size), with
  the window's geometry and the folded panels from the settings all the same (the panels of an
  edge as the first of them, since they fold together); what such a state held about where the
  panels were, their sizes and the strip is not used. A panel that a stored state does not name
  (the histogram panel, in a state stored before the program had it) is found by taking every
  panel out of the window before `restoreState`, which puts back only the panels the state names,
  hidden and floating ones included; it is then shown at its default place (below the panel it
  lies below by default where that one is docked at the same edge, otherwise after the panels of
  its edge), folded as the panels at that edge are, and the rest of the stored arrangement stays.
  The dock separators are one pixel wide, as the splitters are, and the main window grabs them
  in a band of five pixels.
  View › Lock Arrangement (`PanelArrangement::set_locked`, stored as
  `main_window/arrangement_locked`, off where nothing is stored) holds the panels and the bars,
  one state gated where each gesture starts: the dock widgets lose `DockWidgetMovable` and
  `DockWidgetFloatable`, which `PanelHeader` asks before it passes a press on to its dock widget
  and draws its grip, so that a header drags nothing, docked or floating (Qt itself still moves
  a floating dock widget that is not movable); a floating panel's band of the frame takes the
  presses and moves without buttons there and does nothing, which also keeps them from the
  dock widget's own resizer; `SectionBar::set_locked` takes the presses on the handle before
  `QToolBar` starts its drag and has the style leave the grip out (the property
  `starbench_grip_held`), keeping the handle's room so that no bar shifts, rather than
  `setMovable(false)`, which would take the handle away and narrow every bar; the main window's
  tab bars of stacked panels are not movable, also those it makes while locked (the main window's
  `ChildPolished`, since it makes them movable). Qt has no switch for the separators of the main
  window: an event filter on the main window takes the presses, the moves and the hovers on a
  separator, which is where the main window lays a plain widget of its own over a one-pixel
  separator (`qt_qmainwindow_extended_splitter`) or, with a style whose separators are wider, a
  point of the main window itself among the docked panels and the workspace. Fixing the sizes of
  the docks while locked was the other way; it was not taken, since fixed heights in a column
  would hold the main window's height and the sizes would need restoring exactly afterwards,
  while the filter leaves the layout as it is: a resize of the main window shares the room as
  without the lock, and unlocking changes nothing. Each refused press emits
  `PanelArrangement::refused` once and shows the locked tip in the status line for eight
  seconds. Default Arrangement is disabled while locked, its status tip and tooltip saying why
  (the View menu shows tooltips, so that Match View of and Compare Images, which set theirs to
  say why they are disabled, show them there too); folding, the strips, the View
  menu's entries and the functions of `PanelArrangement` stay free. No MCP tool moves panels.
