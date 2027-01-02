<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# GUI

This page describes the code of the graphical program `starbench`: which files and classes make up
its windows, how data and control pass between them, and where a new window, panel, editor or tool
goes. It is for a developer who changes the program. What the program looks like and why is in
[User interface principles](ui-principles.md). What a user does with it is in the [user
guide](../user/README.md).

The sources are in `app/src/`, the tests in `app/tests/`, the translations in `app/translations/`.
The program is built with Qt Widgets, from Qt 6.4 on, when the option `STARBENCH_WITH_APP` is on,
which is the default. All of it except `app/src/main.cpp` is the library `starbench_app_core`,
which the tests link as well. The engine does not depend on Qt. The leading comment of each header
in `app/src/` specifies the behaviour of its part in detail; this page gives the overview and the
rules that span several files.

## Overview

| Part | Main classes |
| --- | --- |
| Main window | `MainWindow` owns the workspace, the panels and the services shared by the windows |
| One open image | `ImageSession` holds the document and runs all work on it; `ImageWindow` and `ImageView` show it |
| Processes | `ProcessWindow` and `ParameterForm`, generated from the declaration of a process |
| Commands | Windows of their own for work on files, channels and measurements; `CatalogueCommand` lists them |
| Panels | `ToolPanel`, `LayersPanel`, `HistoryPanel`, `HistogramPanel`, `ConsolePanel` |
| Tools on the image | `SelectionTools` and the classes for painting, gradients and moving |

Four rules hold across all parts:

- **Only `ImageSession` starts work on image data of an open image.** A window asks the session for
  a preview or a step. It does not call `Process::apply` or `Document::apply` on the document.
- **The session's document is used on the GUI thread.** Work in the background gets a copy.
- **No `QObject` is touched from a thread of the engine.** Results come back through
  `run_in_background`; see [Threads](#threads-and-what-runs-where).
- **Each text for the user goes through `tr()`.** `app/CMakeLists.txt` switches off the silent
  conversion from C strings to `QString`, so that a forgotten text does not compile.

## Start of the program

Files: `app/src/main.cpp`, `app/src/command_line.{h,cpp}`, `app/src/start_picture.{h,cpp}`,
`app/src/log.{h,cpp}`, `app/src/program_log.{h,cpp}`, `app/src/branding.{h,cpp}`.

`main` works in this order:

1. It sets up the memory allocator (see [Compute
   layer](compute-layer.md#memory-over-a-long-session)) and parses the command line, before a
   `QApplication` exists.
2. It catches the messages of Qt, sets the font and the style, and opens the `QSettings`.
3. It installs the translations and makes `Settings`, which applies the stored theme and accent.
4. It shows the start picture and makes `MainWindow` with the global thread pool.
5. It loads the process icons that are kept between runs, and starts the program log.
6. It restores the arrangement of the main window, shows it and opens the files of the command
   line.

`--self-test` makes and draws the main window with temporary settings and exits. After the event
loop ends, `main` waits for the work of the global thread pool.

`StartPicture` is a `QSplashScreen` that `StartRun` keeps up to date. The main window reports its
steps with `report_start_step`. The picture stays at least `start_picture_least_time`, unless files
or `--mcp` are given on the command line; a click or a key ends the wait. It is not shown on the
offscreen and minimal platforms, in a self-test, or with `STARBENCH_NO_START_PICTURE` set.
`STARBENCH_START_PICTURE_STEP_TIME` holds each step for looking at it. The clock of a `StartRun` is
passed in, so its test runs without waiting.

The mark and the lettering are drawn as vector paths from `app/src/branding_drawing.cpp`.
`packaging/icons/generate.py --drawing` writes that file from the SVG sources. `paint_lockup` draws
them into a rectangle.

`Log` holds the messages of a session. The console panel shows them. The program log
(`app/src/program_log_window.{h,cpp}`) also shows details: the facts of the start and the warnings
of Qt, which a message handler collects from every thread and passes on to the handler before it.
The log keeps the last 10000 entries. When it is full, the oldest tenth goes.

`Log::add_entry` masks common credentials before storing a message or sending
it to the console. The program log also filters direct writes such as fatal Qt messages.
It replaces the home folder with `~`, the user name (three or more characters) with `<user>`
and the computer name with `<host>`. File names, other paths and free text may remain.
The window asks users to check excerpts before sharing them. Each run writes its log line by
line, to `logs/starbench.log` in the user's data location (`QStandardPaths::AppDataLocation`):
a file holds at most 1 MiB, a longer run goes on in a new one, and the last four files are kept
(`starbench.1.log` is the one before the newest). Qt's fatal errors are written at once, since
the program ends after them. The file is not written by `--self-test` or the tests, which make
their own main windows; nothing leaves the computer.

## Main window and workspace

Files: `app/src/main_window.{h,cpp}`, `app/src/workspace_menu.cpp`, `app/src/workspace_file.cpp`,
`app/src/workspace_background.{h,cpp}`, `app/src/astronomy_menu.cpp`.

`MainWindow` builds the menus and panels, opens every window and answers the requests that parts of
the program send through signals. It knows the active image and tells the others of a change with
`active_image_changed` and `open_images_changed`. Commands that need several open images ask it by
name: `open_session_named`, `open_image_named` and `open_image_names`.

The workspace is a `QMdiArea`. It holds the image windows, minimised windows of every kind and tool
windows that lie within it. Image windows are not windows of the operating system, because Wayland
does not let a program place or restore those. The workspace also has a layer for the process icons
that covers the whole viewport.

Three functions open windows:

- `open_process_window` for a process,
- `open_tool_window` for a window of a command, with a key under which its place is kept, and
- `open_made_image` for a new image that a command computed. It opens unsaved, and its history
  starts with a sentence that names its origin.

`open_entry` decides which of these an entry of the process list gets. The tool panel, the Process
menu and the search all call it.

`WorkspaceBackgroundPainter` filters the paint events of the viewport and draws the logo and, while
no image is open, a line about opening images and the last images used (`RecentImages`). It draws
them once into a pixmap per size, pixel ratio and scheme. It takes clicks from the layer of the
process icons, which covers it.

`app/src/workspace_file.cpp` saves and opens a whole workspace. The file holds references to saved
images, not the images. It also holds the arrangement of the panels, the process icons and the
process windows with their settings. On opening, only the active image becomes a document; the
other windows keep a small picture, their view and their pinned process windows until they are
needed.

### Panels and tool bars

Files: `app/src/panel_dock.{h,cpp}`, `app/src/small_widgets.{h,cpp}`,
`app/src/main_tool_bar.{h,cpp}`, `app/src/status_line.{h,cpp}`.

Each panel lies in a `PanelDock`, a `QDockWidget` whose title bar is the panel's own `PanelHeader`.
`PanelArrangement` knows all docks and tool bars and gives the entries of the View menu
(`view_action`). A folded panel at the left or right edge becomes a `FoldedPanelStrip`; at the top
or bottom, or floating, only its header stays. Panels at one edge fold together.

The tools lie in four `SectionBar`s: undo and redo, pointer and move, selection tools, and painting
tools. Each can move to another edge or float. The bar with the options of the active tool stays at
the top. `MainToolBar` adds labelled buttons to the first bar. It is an option, on by default. Each
button takes the action of the menu as its default action, so text, shortcut and state stay those
of the menu.

`PanelArrangement::store` writes geometry, state and folding to the settings when the window
closes. `MainWindow::restore_arrangement` reads them back. `main` calls it, not the constructor, so
that tests start from the default arrangement. The stored state has a version. A state of another
version is not used. A panel that the state does not name is at its default place, shown unless it
is hidden by default. A window that would lie on no screen is moved onto one.

`PanelArrangement::set_locked` holds the arrangement. It stops each gesture where it begins: the
dock widgets lose the features for moving, `SectionBar` ignores its handle, and an event filter
takes the presses on the separators, for which Qt has no switch. The sizes of the panels are not
fixed, because fixed heights in a column would hold the height of the main window.

`StatusLine` is the status bar. It shows the first there is of a message, an explanation of what is
under the pointer, and the hint of the active tool. Explanations reach it as `QStatusTipEvent` or
through `set_explanation`, so they never wipe out a message.

### Arranging windows

Files: `app/src/window_snap.{h,cpp}`, `app/src/window_edge_grip.{h,cpp}`,
`app/src/window_arrangement.{h,cpp}`.

`WindowSnap` lets the edge of an image window jump to an edge of another window or of the workspace
within 8 pixels; Shift switches it off. A minimised window takes only other minimised windows and
the workspace. Tool windows do not take part. `WindowEdgeGrip` gives a window of the workspace a
band for resizing that reaches 8 pixels outside its frame and 3 inside. A window that is minimised,
rolled up to its bar or maximised, or that has a fixed size, has none. It takes the click at the
`QWindow` of the main window, because Qt gives the focus to the widget under the pointer before an
event filter of the application sees the press. `arranged_frames` computes side by side, grid and
cascade as a rule on rectangles, which the tests check without a workspace.

### Tool windows

Files: `app/src/floating_process_window.{h,cpp}`, `app/src/process_window_places.{h,cpp}`.

Process windows and the windows of the commands lie in a `FloatingProcessWindow`, their frame. The
frame is in one of three states:

- **Held.** A frame that lies within the visible workspace is the widget of a frameless
  `QMdiSubWindow`, its `holder`. It is stacked with the image windows.
- **Floating.** Any other frame is a window of the operating system. It is a child of the main
  window with `Qt::Tool | Qt::FramelessWindowHint`, so the system keeps it above the main window,
  gives it no entry in the task bar and hides it with the main window. `Qt::WindowStaysOnTopHint`
  is never set, so the windows are never above other programs. `Qt::Dialog` was not taken, because
  some systems centre dialogs or let them go behind the main window.
- **Minimised.** The contents move into a `QMdiSubWindow` that is shown minimised.

A change of state moves the widget and copies nothing, so parameters, preview, folding and a
running step go on (`hold`, `float_free`, `take_contents`). A frame changes between held and
floating only when it is moved by its bar or shown. A window dragged out of the workspace floats at
once; a window is held only when it is let go, so it does not jump under the pointer. Where the
system places the windows (Wayland, `system_places_windows`), each frame floats, the system moves
and resizes it, and no place is kept.

The frame draws its bar with `CC_TitleBar` of the style, the code that also draws the bars of the
image windows. The bar has buttons to minimise and close, but none to maximise.

A window without a part that gains from room has a fixed size. `ParameterForm::gains_from_room`
says whether there is one, such as a plot or an editor, and `ProcessWindow::resizable` passes it
on. `fit_to_contents` sets the size again when the contents ask for another height. It keeps the
command row on the screen. If the room is not enough, the plot shrinks first, then the settings
scroll.

Activating a tool window does not change the active image: the main window takes only image windows
from the activation reports of the workspace. Commands that act on a tool window ask
`FloatingProcessWindow::active` or `current_tool_window`.

`ProcessWindowPlaces` keeps the place of each kind of window, and the size of a resizable one,
under `process_windows/<key>/`. The process identifier or the key of the window is the key.
`process_windows` lists all open process windows, floating or minimised, in the order they were
opened.

The list of windows of the workspace contains the holders of the tool windows too. Code that means
images takes `MainWindow::image_windows`.

### Minimised windows

Files: `app/src/minimised_windows.{h,cpp}`, `app/src/image_thumbnail.{h,cpp}`,
`app/src/style_windows.cpp`.

`MinimisedWindows` decides where every minimised window lies. `QMdiArea` places minimised windows
in rows from the bottom and does so again on many occasions. The class therefore moves a window
back whenever something else moved it, and keeps its own stacking order, with the minimised windows
in front. A window is minimised where its bar was, below other minimised windows that lie there,
and goes back to that place the next time.

A minimised image window shows a picture of its image. `ImageView::thumbnail` computes it on a
thread, only while the window is minimised with its picture on, and only when the image changed.

The button that folds the picture is not a widget. It is one more part of the title bar that only
the program's style knows (`MinimisedWindows::face_button`, `QStyle::SC_CustomBase`). The style
places it, draws it and finds it under the pointer, and `MinimisedWindows` acts on the click. This
keeps it one of the buttons of the bar with the least code; a child widget would have to copy the
look of the drawn buttons and follow the states of the bar itself.

Minimised windows can be selected together, with clicks or the rubber band of the layer of process
icons. Closing several goes through `MainWindow::confirm_discard`, which asks once for all images.

## Style, icons and shared widgets

Files: `app/src/style.{h,cpp}`, `app/src/style_controls.{h,cpp}`, `app/src/style_windows.cpp`,
`app/src/spacing.h`, `app/src/form_layout.h`, `app/src/icons.{h,cpp}`,
`app/src/process_symbols.{h,cpp}`, `app/src/section_title.{h,cpp}`, `app/src/list_rows.{h,cpp}`,
`app/src/steady_text.{h,cpp}`, `app/src/text_popup.{h,cpp}`, `app/src/help_tip.{h,cpp}`.

The style is a `QProxyStyle` over Fusion that draws all controls, menus and window bars itself. Its
colours come from a theme (`Theme`: dark or light, values in `ThemeTones`) and an accent scheme
(`AccentScheme`, values in `AccentTones`), both defined in `app/src/style.cpp`.

- A widget asks `app/src/style.h` for a colour when it paints and keeps no copy. `set_theme` and
  `set_accent_scheme` then change every open window at once.
- Margins and spacings come from the steps in `app/src/spacing.h`: 4, 8, 12, 16 and 24 pixels.
  `app/tests/spacing_test.cpp` checks the layouts.
- The interface font is carried with the program (`program_font.{h,cpp}`, the files under
  `app/fonts` as a Qt resource) and set at the size the system chooses, so that the program looks
  the same on every system.

**Icons.** `app/src/icons.cpp` draws each icon as vectors on a grid of 16 by 16 units. `draw_icon`
draws one into a box; `line_icon` makes a `QIcon` that draws itself in the palette's colour at the
size asked for. So no pixmaps are prepared, and a changed palette shows at once.

**Process symbols.** `app/src/process_symbols.cpp` holds one symbol per process and command, keyed
by the identifier, in the hand of the icons. `draw_process_symbol` and `process_symbol_icon` draw
them in the tool panel, the Process menu, the process icons and the title bars. The symbols of
bridges carry a common mark, an arrow that leaves at the top right.
`app/tests/process_symbols_test.cpp` fails for a process without a symbol, and checks that each
differs from the others at 16 pixels.

**Section titles.** `SectionTitle` and `draw_section_title` give the one title that folds a
section, in forms, the tool panel and group boxes. `FoldTransition` slides the rows for 120 ms over
a picture taken before; the layout has its final state at once. The tests switch the transitions
off.

**Texts that change.** A text that changes while a window is in use is a `SteadyText`: a label
whose size does not depend on its text. It keeps the room of a stated number of lines or of its
longest possible text (`set_possible_texts`) and cuts a longer one with an ellipsis, whole in the
tooltip. A click on a cut text opens a `TextPopup` with the whole text to read and copy
(`SteadyText::show_all`), except where a click on the place has a meaning of its own
(`set_opens_whole`): the problem line of Preprocessing opens Check. `SteadyTextPlace` gives
several texts that come and go one such place. So no window moves its buttons when a message
appears.

**Explanations.** `HelpTip` answers the tooltips of a window. It shows the widget's own tooltip
first and the explanation of the control below it. During a drag there is no tooltip, and over the
image it would cover the picture; a process window therefore gives such words as `image_hint`,
which the main window shows in the status line.

## Image windows and rendering

Files: `app/src/image_window.{h,cpp}`, `app/src/image_view.{h,cpp}`,
`app/src/image_view_layout.{h,cpp}`, `app/src/image_window_strip.{h,cpp}`,
`app/src/title_bar_contents.{h,cpp}`, `app/src/image_drops.{h,cpp}`,
`app/src/image_comparison.{h,cpp}`, `app/src/display_stretch.{h,cpp}`,
`app/src/selection_overlay.{h,cpp}`.

An `ImageWindow` owns the `ImageSession` of its image, the `ImageView` that shows it, and the strip
with the name tab at the left. It lies in a `QMdiSubWindow` of the workspace.

**From samples to the screen.** `ImageView` shows `ImageSession::shown`: the render of the document
or a preview. The engine converts the visible rectangle with `render_display`
(`engine/include/starbench/display.h`) into 8-bit pixels at the zoom of the view. Zoomed out, a
screen pixel is the mean of the samples it covers after the display transfer; zoomed in, it is the
nearest sample. A NaN shows in a fixed colour; zoomed out it is left out of the mean, and the colour
shows only where a channel has no other sample. There is no colour management and no path on the
GPU. What lies over the image is drawn after the conversion: the selection overlay, the marks, the
outlines of tools. The cost of a paint depends on the size of the view, not on that of the image.

**Zoom.** The wheel goes by whole ratios (`ImageView::zoom_steps`), so that each step shows whole
image pixels or whole screen pixels. `ImageView::Fit` says by which rule a view goes on fitting the
image until the user zooms or pans. A view remembers its zoom and position for the sizes it showed.
When a crop is undone or its preview ends, it shows the image as before.

**Scroll bars.** `ImageViewLayout` shares the room between the view, two scroll bars and their
corner. `scroll_bars_needed` decides from the room, the zoom and the image size alone, so a bar
cannot swing in and out. Commands that fit the image use the room without bars (`ImageView::room`),
so a fitted image has none.

**Title bar.** The style draws the bar of a `QMdiSubWindow`, and the bar cannot hold widgets. The
window publishes its texts through the interface `TitleBarSource`, and the style draws them in the
place of the title. `title_cells` lets whole cells give way in a narrow window, in a fixed order.
The title of the window stays the name of the image, which the lists of windows and the MCP tools
read.

**Names.** `ImageSession::name` is the name of an open image. `name_without_extension`
(`app/src/file_io.h`) derives it from the file: it cuts only an extension that the engine's table
of formats knows. Names of open images differ without regard to case;
`MainWindow::unique_image_name` adds a number in brackets. Renaming is not a step and does not mark
the image as changed.

**Copies.** `ImageSession::make_copy` copies the current state, or with `with_history` the whole
document. Both share the samples; see [Copies](document-model.md#copies). A step that runs on the
original stays with it.

**Drops of a name tab.** `ImageDrops` watches the sub-windows and takes only the data of name tabs,
so that no widget of the image window has to accept drops. `ImageDrops::zone_at` decides by the
geometry of the widgets. `ImageDrops::answer` gives, for each move, what a drop would do or why it
is refused. On the name tab, a drop calls `match_view`, which shows both images at one zoom and
place; elsewhere it adds a layer, or with Shift sets the selection. `ImageComparison` keeps several
windows matched through the same `match_view`. A press on a tab makes its window active. If the
press becomes a drag, `ImageDrops` makes the image active that was so before, so that the layers
panel keeps showing the target of the drop.

### Display stretch

Files: `app/src/display_stretch.{h,cpp}`, `app/src/display_stretch_window.{h,cpp}`.

The display stretch is a state of the image window and never a step. It has two parts: a switch,
and a `DisplayStretchChoice` that says how the image is brightened. The choice is automatic, with
`DisplayStretchSettings`, or a set of transfers given by hand. The automatic transfers come from
`suggest_display_transfers` in the engine and the statistics of the state shown.

- The program does not guess whether an image is linear. Only one thing changes the switch besides
  the user: a step whose process declares `ProcessDeclaration::stretches`. It switches the display
  stretch off, because the image would be brightened twice. `ImageSession` remembers the state that
  the step made (`stretch_position_`), so an undo switches it on again. When the user sets the
  switch (`display_stretch_set_by_user`), this ends.
- A preview is shown with the transfers of the state it starts from, so that the picture changes by
  what the process does and not by a new measurement. The preview of a stretch is shown without any
  transfer (`Shown::stretch_preview`), which is the picture that Apply leaves.
- `ImageView::stretch_for` gives the transfers of a window. Whatever shows or writes the image as
  the window shows it takes them from there or from `document_display_stretch`.
- Saving as XISF records the transfers under the names `per_channel_function_name` or
  `hand_function_name`. A file with such a function opens with the same choice.

The window Display Stretch is a command with a declaration of its own that is never registered as a
process. So it does not appear among the processes of the command line, Python or the MCP server.
Its Apply runs Auto Stretch or Histogram Stretch as a step. It refuses where the step would not
give the picture shown, for example with a selection or several layers.

## The image session

Files: `app/src/image_session.{h,cpp}`, `app/src/image_session_gradient.cpp`,
`app/src/image_session_transform.cpp`, `app/src/image_session_variants.cpp`,
`app/src/background.h`, `app/src/file_io.{h,cpp}`.

`ImageSession` is the boundary between the windows and the [document model](document-model.md). It
holds one `Document`, its render with statistics, the preview, and the step that runs. Its state is
read through `shown`, `document` and the queries; its signals `shown_changed`, `history_changed`,
`busy_changed` and `active_layer_changed` say what changed.

### Steps

A step runs in four parts:

1. The session copies the document. This copies the bookkeeping, no samples.
2. A thread of the pool changes the copy and renders it.
3. If it succeeded, the copy and its render replace the document and what is shown (`Adoption`).
4. The end is reported with a `StepResult`, which names what was done, the time, the device and
   what the process found.

A step that fails or is cancelled is dropped with its copy, so the document and its history stay as
they were. One step runs on an image at a time; another is refused with a message. Undo, redo and
moves in the history are steps too, because restoring a state can read or compute. While a step
runs, the windows show the last render and the GUI thread may read the history.

**Progress.** `app/src/step_feedback.h` holds how a running step and its end look: the ring in the
title bar of a process window, and the mark on the image, which appears only for a step that takes
longer than a moment. The message of its end, and the reason of a failed preview in the mark above
it, is cut after three lines like a `SteadyText` (`CutText`); a click on it opens it whole and
leaves the mark. `StepActivity` (`app/src/step_activity.{h,cpp}`) shows the running step in
the status line with a button that cancels it.

What a process reads besides its image comes through sources that the main window sets: the star
catalogue, other open images by name (`set_image_source`), their headers, and the device
(`set_device_source`). They are read on the GUI thread when a step starts.

**Devices.** A step runs on the device of the Device menu. If the device fails, the step fails, and
the process window offers to repeat it on the CPU. Rendering the layers is different:
`run_on_device` repeats the render on the CPU and warns, because the image must not stay without a
picture. When the choice of device changes, only those images are rendered again whose render
depends on it (`Document::depends_on_accuracy`).

**The removed part.** A process can name a part it takes out of the image (`Process::takes_out`),
such as the stars. `RemovedPart` says what becomes of it. As a layer it is added in the same run,
as two more steps of the history: the new layer and its blend mode. As a separate image it is
handed to the main window through `part_taken_out`, which opens it with `open_made_image`. A new
window starts at `standard_removed_part`, a layer above in mode Screen. The formulas are on
[Removed part](../methods/removed-part.md).

**Unsaved changes.** The session compares the current state with the position at which the image
was opened or saved, and also the visibility of layers and the switches of masks, which are no
steps. Changes of snapshots, variants, comments of steps and the workflow count as well
(`project_changed`). An image with more than a picture (`has_project_data`, layers) stays modified
after a save as a plain picture.

**Closing.** `MainWindow::confirm_discard` asks one question for all windows that close together. It
names the steps and runs that closing cancels, the images with unsaved changes and the images of
which only the picture is saved (`ImageSession::closing_loss`). `closing_loss` also finds that
nothing is lost where another unchanged file holds the state shown, such as the file the image was
opened from. Quitting (`MainWindow::closeEvent`) asks before that about a running download of the star
catalogue and about process icons changed since the open workspace was saved.

A tool window whose work ends with it is a `RunningWork` (`app/src/running_work.h`): Preprocessing,
the windows that work on frame files, the measuring of Frame Review and the Frames page of Star
Measurement. It asks in its own `closeEvent`; its frame closes its contents first and stays if they
refuse. `confirm_discard` cancels the work before the windows close, so none of them asks again.
Measurements that start by themselves for the active image, such as Statistics, ask nothing.

The destructor of the session sets the cancel flags of the step and of the preview, and nothing that
still runs is delivered, so the result of the step is lost. Saving and exporting have no cancel flag.
Their end is delivered to `FileWrites` (`app/src/file_writes.h`), which outlives the session: a
failure after the image was closed goes to the console and to a message box. Quitting waits for these
writes first (`MainWindow::wait_for_writes`) and does not go on if one fails. An image with unsaved
changes counts as changed until the end of its save arrives, so closing it before that still asks.

**Saving.** Saving and exporting write the render that is shown and do not render again, because
after a change of the device a new render could differ. `MainWindow::save_image_file` checks the
target against the identity of the file recorded at the last opening or saving.
`ImageSession::save_as` checks nothing by itself: `MainWindow::save_checked_image` gives it a
`SaveOptions::before_publish` that refuses a target changed during the saving. `propose_save_file`
and `with_save_extension` choose the name and the format. A layered image is saved as a project or,
on request, as its composite.

`MainWindow::confirm_replacing` asks once before a file is replaced, whatever the reasons: the file was
chosen in Save As, it changed on disk, or more than its image is lost with it (`replacing_text` in
`app/src/save_losses.cpp`). What the format does not hold and what the replaced file held is found in the
background work of `save_as` and told with its end: always in `StepResult::notes`, and in the message and
the console, where a loss of the format that the image already heard with its last save is left out.

**Opening.** `load_in_background` reads a file on the pool. `MainWindow::open_files` calls it for
each file. What of a project was not read goes with the image (`UnreadParts`,
`ImageSession::file_unread`) until a save succeeds. A project gets the whole budget of the render
cache for its first render; see [Settings](#settings-and-help).

**Colour profiles.** `app/src/colour_profiles.{h,cpp}` says what an ICC profile other than sRGB means for
an image that was opened. `foreign_profile` reads the profile and the statistics that the load measured
for the display, so nothing more is computed on the image. `MainWindow::open_loaded` writes the note,
with the name the image has once a workspace has set it. For a stretched picture it also hands the image
to `ColourProfileOffer`. Stretched is one that `suggest_display_transfers` leaves as it is because its
median is at the target or above; where the median is 0 or below, it is left as well, but not taken for
stretched. The offer keeps one message box: an image that arrives while it is open joins it. The button
applies `convert_to_srgb` through `DirectProcesses::apply` to each image that is still open and still has
the profile it was named with. Projects and images that a workspace brings back
(`LoadedImage::from_workspace`) get the note only, and so do images opened through `open_file_image`,
which the [MCP server](mcp-server.md) uses. `ImageSession::export_image` adds `export_profile_text` to
its message and to `StepResult::notes`. The name of a profile comes from the file: show it as plain text
only.

### New images from an image

`layer_image` gives the pixels of a layer for New Image from Layer. A group gives what its layers
make over black, through `Document::merge_group` on a copy. `app/src/mask_images.{h,cpp}` makes a
grey image from a selection. In the other direction, `layer_from_image_problem`,
`mask_from_image_problem` and `selection_from_image_problem` decide once whether another image can
become a layer, a mask or the selection. Menus, drops, the session and the MCP tools all ask these
functions, so they refuse with the same words. A layer needs the same size, the same pixel scale
within `pixel_scale_tolerance` where both images have one, and a number of channels that fits.

## Preview and histogram

Files: `app/src/image_session.{h,cpp}`, `app/src/quick_preview.{h,cpp}`,
`app/src/preview_resolution.{h,cpp}`, `app/src/histogram_panel.{h,cpp}`,
`app/src/live_histogram.{h,cpp}`, `app/src/histogram_plot.{h,cpp}`.

A window with Preview on calls `ImageSession::show_preview`; one bound to an adjustment layer calls
`show_adjustment_preview`. An image has one preview at a time. It is a render of a copy of the
document, computed as the step computes it. No preview enters the document, a saved file or the
history.

`MainWindow::start_preview` switches Preview on in a window the user has just opened, after its
settings and its target are set, unless `Settings::preview_on_opening` is off.
`ProcessWindow::start_preview` leaves out the windows that start without one. Code that opens a
window with `open_process_window` alone gets it with Preview off.

Two passes answer a request:

1. **The quick pass** shows within a short time an approximate or exact result for the part in
   view.
2. **The exact pass** computes the whole image. It starts when the parameters have rested for 150
   ms and no mouse button is held, so that it does not compete with quick passes while a slider
   moves.

Both follow the rule that the latest request wins. A new request sets the cancel flag of the
running one, and of the requests that wait only the last is computed. A result is shown only if no
newer request came and the document did not change.

If the last exact preview of the process on this image took more than 2 seconds, or is expected to,
the exact pass waits until the user asks for it (`full_preview_waits`, `compute_full_preview`).

### The quick pass

The view tells the session which part it shows at which zoom (`ViewArea`). The quick pass reduces
the whole document, with layers, masks and selection, to the means of blocks of k by k pixels
(`Document::reduced_copy`, `block_means`). It applies the process to this small document and
renders it on the CPU. The view then draws the blocks through the same route as the image. The
reduced document is kept while the area, the zoom and the state stay the same.

`ProcessDeclaration::reduced_preview` says what a process allows:

| Kind | Processes | Quick pass |
| --- | --- | --- |
| exact | Those that work pixel by pixel | On the blocks in view. At k = 1, from a zoom of 50 % up, the samples are those of the exact result, bit for bit. |
| scaled | Gaussian Blur, Convolution with a shape, Unsharp Mask and Dark Structure Enhancement: local, with sizes that are lengths in pixels | On blocks of the whole image, with the lengths divided by k (`reduced_parameters`). |
| full | All others | None: a reduced copy would mislead, for example about the noise of single pixels. |

- For a scaled process, `largest_reduction` limits k, so that a length does not become shorter than
  its declaration allows (`shortest_reduced`). Below k = 2 there is no quick pass.
- In a pointwise stack, an adjustment layer is previewed on two means per block, one for the
  brighter and one for the darker pixels (`split_adjustment_blocks`). A single star would otherwise
  turn a whole block white under a strong stretch.
- An adjustment layer whose process measures its input and can run with a given measurement
  (`Process::runs_measured`) uses the one kept from an exact render, for the same input
  (`Document::adjustment_input_key`). Without one, and for such a process previewed on its target,
  only the exact pass runs.
- A result that is only about right says so (`QuickPreview::approximate`). Readers of values, such
  as the readout of the title bar, take them from `shown_samples`, which computes the pixel asked
  for.
- Where the previewed change can reach what a measuring layer above it receives, the result is
  approximate also at k = 1 (`Document::adjustment_input_depends_on`).

`PreviewResolution` is the user's choice for all images: automatic, blocks of 2, 4 or 8 pixels a
side, or no quick pass. The blocks are larger where the view shows fewer pixels, and smaller where
a length of a scaled process would become too short (`limited_stride`). `Settings` keeps the choice
under `preview/resolution`.

### Reuse of a preview

- **By Apply.** An exact preview computed with the reference can become the step: the session
  adopts the copy with its new history step, statistics and messages. Request, layers, target,
  metadata, selection and state must be the same. A preview from another device or a fast variant,
  or one that read other images, is computed anew.
- **By the same preview.** When a preview ends while it shows its exact result, the session keeps
  it (`preview_kept`). The same request then shows it at once. Any change of the document drops it.
  It is kept only while it fits beside the composites within the limit of the render cache, and it
  counts in `render_cache_memory`. The result of a quick pass, of a failed preview or of one that
  read other open images is not kept.
- **By the document.** Composites that a preview computed below the layer it changes go back to the
  cache of the document (`Document::take_composites`).

### Histogram

`HistogramPanel` counts the samples of the whole image shown, before the display stretch and
without regard to the selection. `LiveHistogram::of` gives the one worker for an image that the
panel, the curve editor and the views share. During a quick pass it counts an estimate, which the
exact pass replaces. One computation runs at a time; changes that come meanwhile are joined, and
nothing is counted while the panel is hidden. `HistogramPlot` draws the plot here and in the
editors.

The panel and the curve editor each hold a `ClippingBar` with the switches of the clipping warnings.
`LiveHistogram` keeps for each warning the bar that switched it on. The warning ends when that bar
is hidden, destroyed or follows another image; the other bar shows the same state meanwhile.

## Process windows and editors of parameters

Files: `app/src/process_window.{h,cpp}`, `app/src/parameter_form.{h,cpp}`,
`app/src/target_line.{h,cpp}`, `app/src/section_memory.{h,cpp}`,
`app/src/parameter_memory.{h,cpp}`, `app/src/process_help.{h,cpp}`,
`app/src/direct_processes.{h,cpp}`, `app/src/layer_input.{h,cpp}`.

`ProcessWindow` is one class for every process. It takes everything from the
[declaration](process-declarations.md) of its process: `ParameterForm` makes one control per
parameter, in sections by group, and `Process::check` and `Process::check_for` decide what is
refused. Below the form stand the target line, a `SteadyTextPlace` for problems and messages, and
one command row.

A window opens with the defaults of its process and nothing of an earlier window. Whoever opens it
for an icon, a step of the history or an adjustment layer sets the parameters afterwards
(`show_parameters`). `Settings` removes keys that older versions stored for this.

Annotation is the exception: `ParameterMemory` keeps its settings under `process_parameters/annotate`
at every change of a form, and `make_process_window` and `LayerActions::first_parameters` start with
them. It leaves out values of one image (`value_of_one_image`) and sets that `Process::check` refuses.

**Target.** A window follows the active image or is pinned to one (`set_pinned`). The pin is not
kept for the next start. The layer is always the one the image's layers panel chooses; see
[Targets](document-model.md#targets-and-applying-a-process). `bind_to_adjustment_layer` binds a
window to a layer instead. Such a window has no Apply and no pin. A change shows at once and is
stored in the layer 400 ms after the last one, when no mouse button is held. The stores of one
editing run are one step.

**Processes that always act on every layer.** `ProcessDeclaration::every_layer` (Convert to sRGB) needs
no choice: `ImageSession::apply` and `show_preview` take all layers whatever the caller asks, so that a
preview can become the step. The window names all layers in its disabled chooser and says nothing of the
selection. `all_layers_problem` gives the reason while Edit Mask is in the way. A step of such a process
in a workflow has no target: `WorkflowPanel` ignores a stored one and disables the choice. In the view,
`Shown::whole_image_preview` keeps "through the selection" out of the mark.

**What the window measures.** A panel or editor that needs samples works on what the process
receives: the pixels or mask of the target, or for an adjustment layer
`Document::adjustment_input`, which `app/src/layer_input.h` computes on a thread and only when it
changed.

**Processes that share a window.** `WindowMethod` in `app/src/process_catalogue.h` lets two
processes appear as one window with a choice of method, as both kinds of Gradient Removal do. Each
window is still a `ProcessWindow` of one process. `MainWindow::switch_method` replaces one by the
other in the same frame, and `take_over_from` carries over what they share. The process list,
favourites and places know only the first process.

**Processes without a window.** `applies_at_once` holds for a process without parameters that runs
no outside program and no script. `DirectProcesses` makes one `QAction` for each. It stands in the
menus and applies the process to the active image. `MainWindow::open_entry` sends the process there.

**Processes that read other images.** The form lists open images by name (`set_image_names`), and
the window reads them through the sources that the main window sets (`set_image_source`).
`MainWindow::notify_open_images_changed` tells the windows when an image opens, closes, changes or
is renamed. The parameters hold the name only, so an icon works with whatever image has that name.

**Results as new images.** Some windows have a choice Result, for example for a selection made as a
mask image, or LRGB Combination and Pixel Math. For a new image the window asks
`ChannelCommands::make_new_images`, which computes on the pool and opens the result.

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

### Form and sections

`ParameterForm` starts a section where the group of the next parameter differs. All sections share
the columns of one grid, and the width is measured with every section open, so the window keeps its
width when one is folded. A section of advanced parameters, or one named in `folded_groups`, starts
folded. `SectionMemory` keeps what the user folded, per process; what the program unfolds is not
kept.

A parameter that the values do not use (`used_when`) keeps its value. Its row is disabled, or
hidden where the condition says so (`ParameterCondition::hide`). A value set from outside stays
exact until the user changes it, also where the field shows fewer decimals.

The slider of a whole number moves on the steps of its parameter, the minimum plus a whole number of
steps, and the maximum (`on_step_grid` in `app/src/parameter_form.cpp`). So a logarithmic slider gives
only values that the arrows of the number field reach. A value typed between them stays as typed.

The rows lie in a scroll area whose size hint is that of the rows, so a form that fits looks as it
would without one. Only a form in a process window may scroll (`allow_scrolling`).

### Editors

| Kind of parameter | Editor |
| --- | --- |
| Number, switch, choice | Rows in `app/src/parameter_form.cpp` |
| List of points | `CurveEditor` (`app/src/curve_editor.{h,cpp}`) |
| Text | `ExpressionEditor` (`app/src/expression_editor.{h,cpp}`) |
| Text that holds a matrix | `MatrixEditor` (`app/src/matrix_editor.{h,cpp}`) |
| Limits and points of a stretch, limits of a range | `StretchEditor` (`app/src/stretch_editor.{h,cpp}`) above the rows |
| A real parameter in small steps | `FineAdjustment` (`app/src/fine_adjustment.{h,cpp}`) |
| Layers of Multiscale Detail | `MultiscaleEditor` (`app/src/multiscale_editor.{h,cpp}`) |

- **Curve editor.** Limits, decimals, examples and the way the points are joined come from the
  declaration. The engine computes the curve drawn (`point_curve_values`), by the code of the
  process. `PointListEditing` holds the rules for moving points, without widgets. During a drag the
  editor reports at most every 60 ms. Where the parameter has mask strokes, `MaskBrushTool`
  (`app/src/mask_brush_tool.{h,cpp}`) paints them on the image and gives the text back.
- **Stretch editor.** One table in `app/src/stretch_editor.cpp`, keyed by the identifier of the
  process, binds parameters to handles and names the curve. The declarations know nothing of it.
  `StretchEditor::create` returns an editor for a process in the table. The curves come from
  `engine/include/starbench/stretch_curve.h` and `engine/include/starbench/selection_curve.h`. The
  histogram has fine bins that follow the float format (`FloatBins`), so the histogram of the
  result is computed from the bins and follows each move without reading the image. The rows and
  the handles both go through the same parameters.
- **Expression editor.** It reports a change when typing pauses for 300 ms. The mistake that
  `Process::check_problem` returns is underlined at its place. A window can add entries to the
  reference list (`set_inserted_entries`), as Pixel Math does with the open images of the same
  size.
- **Matrix editor and kernel view.** The engine reads the text (`read_convolution_matrix`) and
  gives the weights that `KernelView` (`app/src/kernel_view.{h,cpp}`) draws, both from
  `engine/include/starbench/convolution_kernel.h`. A text set from outside stays word for word
  until a field changes.
- **Fine adjustment.** Its slider springs back to the centre and changes the parameter in
  proportion to the distance.
- **Multiscale editor.** The eye of a layer shows that layer alone. It previews
  `multiscale_detail_preview`, a process outside the process list with an identifier of its own, so
  its result can never be taken for a prepared step. The presets are `MultiscaleEditor::presets`; the form
  sets them like loaded settings.

### Panels of single processes

Some processes have a panel or an overlay on the image besides the form. `ProcessWindow` makes it
by the identifier of the process:

| Process | Class and file |
| --- | --- |
| Crop, Rotate, Resample | `GeometryPanel`, `app/src/geometry_panel.{h,cpp}`; the geometry of the crop frame is in `app/src/crop_frame.{h,cpp}` |
| Halo Removal | `HaloPanel`, `app/src/halo_panel.{h,cpp}` |
| Gradient Removal | `GradientGrid`, `app/src/gradient_grid.{h,cpp}` |
| Faint Stars | `FaintStarPanel`, `app/src/faint_star_panel.{h,cpp}` |
| Colour Ranges | `ColourRangesPanel`, `app/src/colour_ranges_panel.{h,cpp}` |
| Statistical Stretch | `BlackPointLine`, `app/src/black_point_line.{h,cpp}` |
| Spectrophotometric Colour Calibration, Broadband Star Colour | `ColourCalibrationPanel`, `app/src/colour_calibration_panel.{h,cpp}`, in the scroll area of the form |
| Dual-Band Separation | `DualBandPanel`, `app/src/dual_band_panel.{h,cpp}` |
| Continuum Subtraction | `ContinuumPanel`, `app/src/continuum_panel.{h,cpp}`, in the scroll area of the form |
| Annotate | `ObjectCataloguePanel`, `app/src/object_catalogue_panel.{h,cpp}` |
| Match Fields | `MatchPanel`, `app/src/match_panel.{h,cpp}`, in the scroll area of the form |
| Image Header | `HeaderEditor`, `app/src/header_editor.{h,cpp}`, in place of the form |

What these parts have in common:

- **Findings.** A panel measures nothing of its own where the process reports what it found. The
  computation of the preview hands its findings to the session (`preview_findings`), a step hands
  them over in `StepResult::findings`. The panel keeps them with the settings and the samples they
  belong to and dims them when either changed. `GradientGrid` and `FaintStarPanel` draw the
  findings of the exact preview only.
- **Picking on the image.** `HaloOverlay` and `ColourRangesOverlay` are children of the view that
  let the mouse through unless picking is on. Their base `PickingOverlay`
  (`app/src/image_picking.{h,cpp}`), which the line of Line Profile shares, sees to it that one
  window owns the click: switching picking on in one window switches it off in every other on the
  same view (`stop_others`). While the target shows the preview of another window, whose coordinates
  may differ, picking does not start.
- **Edits as text.** `HeaderEditor` and `GradientGrid` write their edits into a text parameter. So
  Keep as Icon, Reset and the history work as for any other parameter.
- **Suggestions.** `CameraSuggestionBox` (`app/src/camera_suggestion_box.{h,cpp}`) shows what the
  header says about sensor and filter. A form takes only the kind of camera by itself, and only
  while the user has set nothing. A sensor or filter is taken with the button alone, since a wrong
  one changes the result.

## Process icons

Files: `app/src/process_icons.{h,cpp}`, `app/src/process_icon_file.{h,cpp}`,
`app/src/process_icon_layer.{h,cpp}`, `app/src/process_icon_panel.{h,cpp}`,
`app/src/process_icon_workspace.{h,cpp}`, `app/src/process_icon_handle.{h,cpp}`,
`app/src/command_icons.{h,cpp}`.

A `ProcessIcon` keeps the settings of a process, or of a command, under a name on the workspace.

| Class | Task |
| --- | --- |
| `ProcessIcons` | The icons as data: names, positions, selection, storage between runs |
| `ProcessIconLayer` | Draws them on a layer over the workspace and takes the mouse and keys |
| `ProcessIconWorkspace` | Opens, applies, loads and drops them; menus and files |
| `ProcessIconPanel` | The same icons as a list in a panel, which is hidden at first |
| `ProcessIconHandle` | The button Keep as Icon of each window; dragged, it carries an icon |

`ProcessIconPanel` has no icons of its own: its rows follow `ProcessIcons::changed` and
`selection_changed`, and what is done in it is done to the icons. Its rows are in
`ProcessIcons::in_reading_order`, the order in which several icons are applied. While it drags rows,
`ProcessIconLayer::set_dragged` names the icons to the workspace, which then moves them instead of
adding copies, and the panel does not take them back. Its dock is added as hidden by default
(`PanelArrangement::add`): an arrangement or a workspace file stored before there was the panel
leaves it hidden, and so does Default Arrangement.

An icon of a process is a `ProcessStep` with a name, a position and the choices of the process
window. It is applied through a process window: `ProcessIconWorkspace` loads the settings and
choices into it, fixes it on the image and applies as the button Apply does. A process that
`applies_at_once` accepts, one without parameters that runs no outside program and no script, goes
to `ImageSession::apply` directly. Each icon of a process makes one step, or three if it adds the
removed part as a layer. One that makes a mask image makes none; the image opens as a new one.
Applying several runs them one after the other and stops at the first that fails. Icons are written
in the format of [Process icon files](../formats/process-icon.md). Reading a file never runs a
process. Apart from a saved workspace, which holds its icons, they are kept between runs only if the
user chose it (`Settings::keep_process_icons`), in the data folder of the program;
`keep_icons_as_set`, which only `main` calls, connects them to that file.

**Icons of commands.** An `IconCommand` is a row of a table in `app/src/command_icons.cpp`: the
declaration of the options, the fields that are no parameters, the lists of files and the paths.
The icon stores the options as parameters, so descriptions, renaming, storage and the file format
work for both kinds without a branch. The windows implement `CommandIconWindow`: `icon` gives the
settings, `load_icon` takes them and names the files that are missing. An icon of a command that
works on files is refused on an image.

Two commands are applied to an image. An icon of Display Stretch sets the display stretch without a
step. An icon of Plate Solve is run by `PlateSolveCommand::apply_icon`, which opens the window,
loads the icon and solves as Run does. It keeps a centre or scale only where the user changed what
the image gave, so on another image the values come from that image. Cancel is the window's. The
command line and the MCP tool `plate_solve` take the same hint from the header with what is given
instead, so the icon needs no answer from the user beyond what Run may ask (the catalogue access,
which may ask before going online).

## Tool panel and process list

Files: `app/src/tool_panel.{h,cpp}`, `app/src/tool_panel_settings.{h,cpp}`,
`app/src/process_catalogue.{h,cpp}`.

`app/src/process_catalogue.cpp` holds the table of groups. The tool panel, the Process menu and the
search all read it through `catalogue_groups`. A process that no group names appears under Other,
so a new process shows without a change here; processes of scripts are in the group Scripts.

An entry is a `CatalogueEntry`: a process of the engine or a `CatalogueCommand`. A command has an
identifier, a label and a summary, and opens a window or acts at once. It is not a process: it has
no step of its own in the history, and the lists of processes of Python, the command line and the
MCP server do not contain it. No command has the identifier of a process, which the tests check.
`on_image` says that its row can be dropped on an image, and `search_words` gives further words to
find it by.

`FavouriteProcesses`, `RecentProcesses` and `HiddenProcesses` keep identifiers in the settings. An
identifier that is unknown now, such as that of a script that is not loaded, is skipped. Favourites
and hidden entries keep it stored, a favourite in its place, until the script is loaded again.
`HiddenProcesses` keeps what the user hid from the tool panel on the page `ToolPanelSettings` of the
settings, not what is shown, so a new process shows. Only the panel without a search leaves the
hidden entries out.

A row of a process, or of a command whose settings an icon can keep, becomes a process icon with
default settings when it is dropped on the workspace. A process dropped on an image window opens
its process window pinned to that image. One without parameters is applied to the image at once
(`applies_at_once`).

## Layers panel and history panel

Files: `app/src/layers_panel.{h,cpp}`, `app/src/layer_actions.{h,cpp}`,
`app/src/history_panel.{h,cpp}`, `app/src/history_text.{h,cpp}`, `app/src/variants_dialog.{h,cpp}`.

`LayersPanel` lists the layers of the active image. `LayerActions` owns the actions on layers, which
the Layer menu, the buttons of the panel and its context menu share. The names and refusals come
from the engine where it has them (`flatten_problem`, `merge_down_problem`, `merge_layers_problem`,
`clip_problem`), so that a disabled entry gives the reason of the step it would make.

- Each action is a step of the session on a worker thread. Showing a layer and switching a mask
  also run there but add no entry to the history.
- Choosing a layer calls `ImageSession::set_active_layer`, which is not a step.
- Ctrl+click and Shift+click call `ImageSession::select_layers`. The session keeps the selected
  layers for each position of the history, outside the document, and `selected_layers()` always
  holds the active one. Duplicate, Remove, Group and Merge act on them; everything else asks the
  document for its active layer and needs to know nothing of a selection. `selected_layers_changed`
  is emitted only when the active layer stays, so that the windows that follow the active layer are
  not disturbed.
- `suits_adjustment_layer` decides from the declaration which processes the menu offers as
  adjustment layers. A process whose defaults cannot run (`defaults_incomplete`) is not offered.
- Drops: a name tab on a row becomes the mask of that layer (`mask_drop`), a process or icon
  becomes an adjustment layer (`process_drop`), and a row dropped on the empty workspace becomes a
  new image.
- Folding a group is a state of the panel, not of the document. What is selected is always listed,
  since a command would otherwise act on layers that are not seen.

`HistoryPanel` shows a `HistoryModel`, an item model, so it stays fast with many steps. It lists
the archived steps first, then the steps of the session. `step_description` in
`app/src/history_text.h` gives the words for a step in menus, log and panel; it leaves out the
layer while the image has only one. `HistoryPanel` moves with `ImageSession::move_to` and shows
from `Document::state_info` where a state is kept. Icons kept from the panel go to the main window
by a signal, so the panel does not know the workspace.

## Tools on the image

Files: `app/src/selection_tools.{h,cpp}`, `app/src/selection_menu.{h,cpp}`,
`app/src/magic_wand.{h,cpp}`, `app/src/paint_tools.{h,cpp}`, `app/src/clone_stamp.{h,cpp}`,
`app/src/brush_adjustment.h`, `app/src/gradient_tool.{h,cpp}`, `app/src/move_tool.{h,cpp}`,
`app/src/transform_window.{h,cpp}`, `app/src/transform_handles.{h,cpp}`,
`app/src/transform_preview.{h,cpp}`, `app/src/selection_overlay.{h,cpp}`.

`SelectionTool` names every tool, also those that paint. `SelectionTools` owns the actions as one
exclusive group across the tool bars, the options bar and the hint for the status line. The tools
that draw shapes are in the same file; the others have classes of their own.

All tools work in the same way:

1. While the mouse moves, the tool draws an outline or a cheap preview over the view, in image
   coordinates.
2. On release it calls the session, for example `paint_stroke`, `select_similar` or
   `transform_layer`. The session runs one step on a worker thread.
3. If the tool cannot act, the hint says why, for example on a hidden layer. `transform_problem`
   gives the reason to the hint, the window of Free Transform and the MCP tool alike.

A stroke released while the last one is still computed waits for it. Any other running step refuses
new strokes.

- **Modifier keys** held at the press choose how a selection combines. Later they change the shape,
  and count only after they were released once.
- **Alt and a drag** change the size or hardness of the brush (`BrushAdjustment`). Holding Ctrl as
  well does the same, because some window managers take Alt with a mouse button for themselves. For
  the same reason either mouse button works.
- **Arrow keys** move the layer while Move is the tool. An event filter of `MoveTools` catches them
  anywhere in the main window except in widgets that use arrows themselves.
- **The selection overlay** is converted by the engine at the zoom of the view, so its cost depends
  on the view only. It shows the selection (`Shown::selection`). `Shown::mask` is set where it shows
  the mask of the active layer instead: without a selection, or while the mask is the target of the
  editing. The preview of a new selection goes before both.

The healing brushes find or fit their source in the engine (`engine/src/document/brush.cpp`). While
a worker looks for the source, a tint marks the stroke.

**Free Transform.** `TransformPreview` computes what Apply would give, at the resolution of the
screen, on a thread of its own. It reduces the layers to a small proxy document of block means,
transforms the active layer in it and renders it with `Document::render`, so masks, groups and
blend modes take part. The view draws the result as a stand-in (`ImageView::set_stand_in`), and the
document stays unchanged. The preview is approximate: it interpolates bilinearly, or with the
nearest pixel, and computes adjustment layers above the layer on block means.
`app/src/transform_handles.h` holds the geometry of the handles without widgets.

## Channel and information windows

Files: `app/src/channel_commands.{h,cpp}`, `app/src/channel_dialog.{h,cpp}`,
`app/src/channel_split_window.{h,cpp}`, `app/src/plate_solve.{h,cpp}`,
`app/src/plate_solve_window.{h,cpp}`, `app/src/statistics_window.{h,cpp}`,
`app/src/line_profile_window.{h,cpp}`, `app/src/line_profile_plot.{h,cpp}`,
`app/src/profile_line.{h,cpp}`, `app/src/image_picking.{h,cpp}`,
`app/src/star_field_window.{h,cpp}`, `app/src/star_measurement_window.{h,cpp}`,
`app/src/aberration_inspector_window.{h,cpp}`, `app/src/field_illumination_window.{h,cpp}`,
`app/src/field_contours.{h,cpp}`.

**Commands that make images.** `ChannelCommands` runs combining, splitting and the extractions,
also LRGB Combination and Pixel Math when their result is a new image. File › Channels and the
process list both call `ChannelCommands::run`. The work runs on the pool, on the composite of the
image without the display stretch. The results open unsaved, and their history starts with a
sentence that says what they were made from.

**Plate Solve.** `PlateSolveCommand` is a command because it asks the star catalogue and because it
changes the header; [Plate Solve](../procedures/plate_solve.md) describes its use. Its window hands
the settings to the command, which writes the solution as one step.

**Information windows.** Statistics, Line Profile, Star Measurement, Aberration Inspector and Field
Illumination change nothing and make no step. They share one pattern:

- They measure the render of the document (`ImageSession::image`), not a preview and not the
  display stretch. They follow the active image or one that is pinned.
- A change of the image or the options makes a request after a short pause. A new request cancels
  the running one, and only the result of the newest is shown.
- The old values stay, dimmed, while a computation runs. The cells of the tables have the width of
  the widest value, so nothing moves.

`StarFieldWindow` is the common base of the two windows that measure stars. In it, in Statistics, in
Line Profile and in Field Illumination, `set_computation` lets a test end computations in an order
of its choice. `field_contours` computes the bands and lines of the maps.

**The line of Line Profile.** `LineProfileWindow` differs from its siblings in two points:

- A drag asks for many profiles in a row. One computation runs at a time and is not cancelled; the
  newest request waits and replaces any other that waits. The old curve is dimmed only after a
  moment, so that it does not flicker.
- It draws on the image. `LineProfileOverlay` is a child of the view of the image measured. Its mask
  is the band around the line, so every other press reaches the view, its tool or the frame of
  another window as without it. While a line is drawn the mask is the whole view. `profile_line`
  holds the geometry without widgets: what a press takes, what a drag makes of the line, and the
  text of the CSV file.

Copy and Save compare at the click what is shown with what is wanted (`may_export`), since the
dimming comes later. The window keeps the lines by image and image size and forgets them when it
closes. They are never part of the document. While the view shows other coordinates (a preview that
changes the size, or `transform_shown_on`), the line and the drawing wait.

The menu Astronomy (`app/src/astronomy_menu.cpp`) opens further tools for looking and planning,
such as Live Comparison and Narrowband Studio.

## Files and the File Browser

Files: `app/src/file_io.{h,cpp}`, `app/src/file_dialogs.{h,cpp}`,
`app/src/file_browser_window.{h,cpp}`, `app/src/file_browser_files.{h,cpp}`,
`app/src/file_targets.{h,cpp}`.

`app/src/file_dialogs.h` has the only calls that ask the user for files or a folder. They take and
return what the functions of `QFileDialog` do. Behind them stands the File Browser in a choosing
mode or the dialog of the system, as the settings say. In a sandbox the dialog of the system is the
default, because it is the way to files outside.

The File Browser has two layers. `app/src/file_browser_files.h` lists folders, reads headers, keeps
the cache and applies filters without widgets. `FileBrowserWindow` shows them. A file that the
system would run rather than show (`runs_when_opened`) is never handed to the system by the browser
itself.

`FileTargets` is a relay between the browser and the windows that take frames. A window adds itself
while it exists, and its Browse... button asks through the relay, so neither side knows the other
or the main window.

When a file is opened or saved, the session keeps what the file says about its time of writing
(`ImageSession::file_written`). The Image Header window and the File Browser show it.

## Preprocessing windows

Files: `app/src/pipeline_window.{h,cpp}`, `app/src/pipeline_pages.cpp`,
`app/src/preprocessing_frames.{h,cpp}`, `app/src/calibration_window.{h,cpp}`,
`app/src/master_dialog.{h,cpp}`, `app/src/frame_batch_window.{h,cpp}`,
`app/src/star_alignment_window.{h,cpp}`, `app/src/local_normalisation_window.{h,cpp}`,
`app/src/integration_window.{h,cpp}`, `app/src/drizzle_window.{h,cpp}`,
`app/src/frame_workspace.{h,cpp}`, `app/src/open_image_input.{h,cpp}`.

What the engine does is on [Preprocessing](preprocessing.md).

### Windows for one operation

Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation, Integration and
Drizzle Integration are commands, not processes: they work on lists of frames and change no open
image. So they have no target line, no preview and no step in a history. Cosmetic Correction and
Debayer are one class, `FrameBatchWindow`, to which `CosmeticCorrectionWindow` and `DebayerWindow`
give the options, texts and work. Drizzle Integration is a command of its own and not a mode of
Integration, because it takes a registration record and half of the options of Integration mean
nothing for it.

They are built alike:

- **Options** are a `ParameterForm` of a declaration that only the window and its icons use, such
  as `integration_declaration`. A file next to the window, such as
  `app/src/integration_run.{h,cpp}`, holds the declaration, turns the parameters into the options
  of the engine and writes the report. The MCP tool uses the same functions.
- **What keeps a run from starting** stands in a `SteadyText` that is also the tooltip of the
  disabled button.
- **A run** goes to the pool, with progress and Cancel in the place of the primary button. Closing
  the window cancels it.
- **Kept:** the options and the suffix or keyword, in the settings under the identifier of the
  command. A value that the declaration refuses stays at its default. The frames are kept only in a
  process icon.

**Open images as inputs.** `FrameWorkspace` is the part of a frame window that offers open images
as inputs and new images as outputs. Until a run begins, a choice follows its session. `begin`
takes the renders and headers on the GUI thread into a `FrameIO`, which the worker reads instead of
files. It shares only immutable images and the buffers for the results. `finish` hands the results
on through `image_made`. Star Alignment does the same with `OpenImageChoice` from
`app/src/open_image_input.h`.

### The Preprocessing window

`PipelineWindow` holds an arrangement of frames and settings. The engine makes the plan, checks it
and runs it. The pages are in `app/src/pipeline_pages.cpp`. Checks of earlier runs and of changed
files happen in the background, and a result that belongs to an output folder no longer chosen is
dropped.

### Frame Review

Files: `app/src/frame_review_window.{h,cpp}`, `app/src/frame_review_frames.{h,cpp}`,
`app/src/frame_review_cache.{h,cpp}`, `app/src/frame_review_rules.{h,cpp}`,
`app/src/frame_review_rules_panel.{h,cpp}`, `app/src/frame_review_view.{h,cpp}`,
`app/src/frame_review_plot.{h,cpp}`, `app/src/frame_review_link.{h,cpp}`.

There is one Frame Review in the program. Windows with a list of frames hold a `FrameReviewButtons`
and ask through the relay `FrameReviews`. Leave Out goes back through hooks that each list provides
(`review_hooks`).

- **Reading.** `read_reduced` makes a copy of a frame from the means of blocks, a band of rows at a
  time where the file allows it. The full frame is read only when the view shows more than the copy
  holds.
- **Cache.** `FrameCache` reads on a pool of its own: the frame shown first, then those ahead in
  the direction of travel. Its budget is half the budget of the render caches, at least 256 MB. The
  window never waits for a read.
- **Measuring.** Several frames are measured at once. Where a frame has many stars, a sample of 500
  is fitted (`review_sample_stars`). Tests tagged `[star_field]` in `tests/star_field_test.cpp`
  compare the medians of a sample with those of all stars.
- **Numbers** are kept by path, size and time of change in a file of the cache folder,
  `NumbersStore`. A lock file guards it against another run of the program.
- **Rules** are the engine's, so a preprocessing run applies the same ones.
  `app/src/frame_review_rules.h` adds the words for the user.
- **Marks** are kept by path for the session. Moving rejected files uses `QFile::rename`, which
  never writes over a file, and nothing is deleted.

## Settings and help

Files: `app/src/settings.{h,cpp}`, `app/src/settings_dialog.{h,cpp}`,
`app/src/render_cache_budget.{h,cpp}`, `app/src/compute_devices.{h,cpp}`,
`app/src/about_dialog.{h,cpp}`, `app/src/whats_new.{h,cpp}`, `app/src/update_checker.{h,cpp}`,
`app/src/guided_panel.{h,cpp}`, `app/src/learning_panel.{h,cpp}`, `app/src/workflow_panel.{h,cpp}`.

`Settings` holds what the user sets in Edit › Settings, stores it with `QSettings` and applies it
at once. Options of the command line, such as `--history-directory`, hold for one run and are not
stored. Other parts of the program add their own pages to `SettingsDialog`.

**Render cache budget.** `RenderCacheBudget` shares one amount of memory between the render caches
of all open images. By default it is a quarter of the physical memory, at least 2 GiB. The images
are ordered by use. The active one may hold the whole budget, each further one what those before it
leave. The limits are set again when a history, the active image or the budget changes. The engine
alone, as the command line and Python use it, keeps its own limit of 2 GiB for each document.

**Device.** `ComputeDevices` lists the CPU and the GPU devices and holds the choice of the Device
menu. The first start takes the device the engine would choose if it is a discrete or integrated
GPU (`default_device`). A software driver is not offered (`offered_device`), since it computes on
the same processor as the code for the CPU, only slower; tests reach it through
`ComputeDevices::choose`. A `MainWindow` made without `DeviceAtStart::stored`, as in the tests,
starts on the CPU. `ComputeDevices::preview` decides when a preview uses the fast variant of a
process. The path on the GPU is on [GPU](gpu.md).

**Help.** `ProcessHelpView` shows the help of a process from its declaration. `CHANGELOG.md` is
compiled in as a resource of the dialog of the Help menu. `UpdateChecker`
(`app/src/update_checker.{h,cpp}`) looks for a newer version; see [Update
checks](../privacy.md#update-checks). `GuidedPanel` is the base of `LearningPanel`, for exercises on
a generated image, and of `WorkflowPanel`, for a sequence of steps on the user's image.

- **Help.** The last menu opens one dialog over the main window (`about_dialog.{h,cpp}`), as Edit ›
  Settings does, on the tab of its entry: About, What's New, Licences or Acknowledgements; About
  Starbench has `QAction::AboutRole`, which moves it into the application menu on macOS. About shows
  the logo, the version, the licence and the system information that the main window gathers
  (`MainWindow::run_information`: devices, threads and the paths of the settings, the history, the
  catalogue and the process icons); Copy puts it on the clipboard as plain text with local paths
  omitted, while the window cuts long paths in their middle and shows them whole in their tooltips.
  The logo is `packaging/icons/logo-on-dark.svg`, a resource of the program, whose few path elements
  the dialog reads and draws itself rather than depending on Qt SVG; without it the dialog shows the
  program's icon and the name. Licences shows the notices of the build (see
  [Packages](packaging.md#packages)) verbatim. Acknowledgements takes single credit and
  licence lines from them and adds text of its own and the credits of the processes. The
  acknowledgements are HTML whose links take the accent colour when the text is set, so the dialog sets it again when the palette
  changes; links open in the system's browser only when clicked. The dialog is at most 780 × 720 and
  smaller on a smaller screen, where the About tab scrolls.

Further windows are described with their subject: assistants on [MCP server](mcp-server.md),
scripts on [Script host](script-host.md), outside programs on [Bridges](bridges.md) and the star
catalogue on [Star catalogue services](star-catalogue-services.md).

## Texts of the engine in the program

Files: `app/src/language.{h,cpp}`, `app/src/engine_texts.cpp`, `app/src/source_texts.{h,cpp}`,
`app/src/pipeline_texts.{h,cpp}`.

The engine knows no translations; its labels, help and messages are English. The program translates
them when it shows them, with `translated_engine_text`. `app/src/engine_texts.cpp` is generated
from the declarations, so that the tools of Qt find the texts. A test fails when it is out of date.
Texts with values in them, such as messages of a preprocessing run, go through `engine_text`. The
MCP server gives its answers in English in every language of the program. How to add texts and
languages is on [Translations](translations.md#texts-of-the-engine).

## Threads and what runs where

File: `app/src/background.h`.

| Thread | Work |
| --- | --- |
| GUI thread | All widgets, all `QObject`s, every session's `Document`, the conversion of the visible part for the screen |
| Global `QThreadPool` | Steps, previews, loading and saving, histograms, statistics, runs on frames |
| Pool of `TransformPreview` | The preview of Free Transform |
| Pools of the File Browser and of Frame Review | Listing folders, reading headers and frames, previews of files, measuring, moving files. They are never destroyed, so leaving the program does not wait for a drive that does not answer. |
| Pool of the practice window of the stacking lesson (`app/src/stacking_lesson.cpp`) | The work of its `PipelineWindow` |
| Threads of `app/src/quick_preview.cpp` and `app/src/transform_preview.cpp` | The parallel parts of a quick pass and of the preview of Free Transform |
| Thread of `CatalogueDownloader` | A download of the star catalogue, which goes on while the user works |
| Threads of the engine | The parallel parts of one computation; see [Compute layer](compute-layer.md) |

`run_in_background` is the way from the GUI thread to a worker and back. It takes the pool, a
receiver, the work and a function for the end. The rules:

- The work runs engine code on data it owns through shared pointers or copies. It touches no
  `QObject`.
- The end and each report of progress arrive on the thread of the receiver. If the receiver is
  gone, nothing is delivered.
- An exception becomes a `Failure` that says whether the work failed, was cancelled, a GPU device
  failed, or memory ran out. Only a failure of the GPU leads to the offer to run on the CPU.
- Cancelling sets a flag that the engine reads (`ExecutionContext::cancel`).

The callbacks of the engine for progress and finished frames may come from several of its threads
at once. A window passes them on as progress or as queued calls.

## How to add something

**A process.** Write it in the engine; see [Process declarations](process-declarations.md). The
program shows it without further code. Then:

1. Add its identifier to a group in `app/src/process_catalogue.cpp`; without this it appears under
   Other.
2. Add a symbol in `app/src/process_symbols.cpp`. The test fails without one.
3. Generate `app/src/engine_texts.cpp` again; see
   [Translations](translations.md#texts-of-the-engine).

**An editor for a kind of parameter.** Write the widget without knowledge of a process: it takes
its limits from the declaration, has a function that sets the value and a signal that reports an
edit. Make it in `app/src/parameter_form.cpp`. For a stretch, a row in the table of
`app/src/stretch_editor.cpp` is enough. If the editor gains from room, let
`ParameterForm::gains_from_room` say so.

**A panel for one process.** Make it in the constructor of `ProcessWindow`, by the identifier, as
the panels above. Give it the form and let it write only through parameters.

**A command with a window.**

1. Add a `CatalogueCommand` to `app/src/process_catalogue.cpp` and a symbol.
2. Open the window from `MainWindow::open_entry` with `open_tool_window` and a key for its place.
3. If its settings can be an icon, add a row to `app/src/command_icons.cpp`, implement
   `CommandIconWindow`, use a `ProcessIconHandle`, and add the window to
   `MainWindow::open_command_window` and `MainWindow::command_window`.
4. If it takes frames, use `FrameWorkspace`, add it to `FileTargets` and put `FrameReviewButtons`
   above its list.

**A panel of the main window.** Give the widget a `PanelHeader`, put it into a `PanelDock` and make
it known to `PanelArrangement`. Follow the signal `active_image_changed`.

**A tool on the image.** Add a value to `SelectionTool`, and its action, icon, key and hint in
`app/src/selection_tools.cpp`. Handle the mouse in a class of its own, and let `ImageSession` make
the step.

For looks, words and behaviour, follow [User interface principles](ui-principles.md).

## Tests

The tests in `app/tests/` run with a `QApplication` on the offscreen platform.
`app/tests/test_main.cpp` starts it. `app/tests/app_test_support.{h,cpp}` has the helpers, among
them `TestSettings`, settings in a file of the test's own, and `ScreenRoom`, which gives the test a
screen of a chosen size. The environment variables `STARBENCH_TEST_ACCENT` and
`STARBENCH_TEST_THEME` run the tests in another accent scheme or theme. Most files are named after
the source they test, such as `app/tests/curve_editor_test.cpp`. The others by subject:

| Subject | Files |
| --- | --- |
| Session and steps | `app/tests/image_session_test.cpp`, `app/tests/history_move_test.cpp`, `app/tests/copy_history_test.cpp`, `app/tests/size_change_test.cpp` |
| Previews | `app/tests/quick_preview_test.cpp`, `app/tests/quick_preview_layers_test.cpp`, `app/tests/preview_resolution_test.cpp`, `app/tests/preview_keep_test.cpp`, `app/tests/preview_on_opening_test.cpp`, `app/tests/fast_preview_test.cpp` |
| Display stretch | `app/tests/display_stretch_test.cpp`, `app/tests/display_stretch_channels_test.cpp`, `app/tests/display_function_test.cpp`, `app/tests/display_stretch_window_test.cpp` |
| Windows and panels | `app/tests/floating_windows_test.cpp`, `app/tests/minimised_windows_test.cpp`, `app/tests/window_snap_test.cpp`, `app/tests/panel_dock_test.cpp` |
| Layers and masks | `app/tests/layers_test.cpp`, `app/tests/layer_selection_test.cpp`, `app/tests/layer_cache_test.cpp`, `app/tests/layer_device_test.cpp`, `app/tests/mask_images_test.cpp`, `app/tests/mask_switch_test.cpp` |
| Icons | `app/tests/process_icons_test.cpp`, `app/tests/process_icon_file_test.cpp`, `app/tests/command_icons_test.cpp` |
| Open images as inputs | `app/tests/open_image_inputs_test.cpp` |
| Translations | `app/tests/language_test.cpp` |

`app/tests/quick_preview_test.cpp` and `app/tests/preview_resolution_test.cpp` compare quick and
exact results bit for bit where the table under [The quick pass](#the-quick-pass) says so.
`tests/reduced_preview_test.cpp` checks what each process declares for a reduced preview.

Two programs are not tests. `starbench_app_tour` (`app/tests/app_tour.cpp`) takes pictures of the
main window for a review; `STARBENCH_TOUR_ACCENT` and `STARBENCH_TOUR_THEME` choose their accent
scheme and theme. `app/tests/interactive_benchmark.cpp` measures the time from an input to the
picture. How to run the tests is on [Testing](testing.md).
