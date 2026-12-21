<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Settings

This page holds text moved from the former documentation and is not rewritten yet.

## Numbers and history

<!-- MOVED FROM README.md 383-461 segments 4, 6 -->

Number fields use a point as the decimal separator
whatever the system's language; a typed comma works too. Older states that do not fit into memory
are recomputed or written to the history folder and come back exactly as they were; Edit › Settings
chooses the folder (by default `history` in your cache folder) and how much memory and disk space
the history may use, and how much memory the layer composites of all open images may keep
(Automatic: a quarter of the computer's memory, at least 2 GiB; the image in front keeps its
composites first), so that changing, showing or hiding a layer computes only the layers above
it; its Appearance tab chooses the theme of the interface, dark or light, and the
accent colour, teal or violet, which every open window shows at once; the workspace is near
black in the dark theme and a mid grey in the light one. `--history-directory <folder>` and
`--no-history-directory` choose the folder for one run; `--self-test` checks the installation (see
Downloads). Steps and previews run on the graphics card if the computer has one (a discrete or an
integrated GPU with a Vulkan driver), otherwise on the CPU; the Device menu chooses, and the program
starts with what you chose last. A software Vulkan driver (such as lavapipe), which computes on the
processor more slowly than the CPU itself, does not appear there; the command line, Python and the
MCP tools can still name it. Results on a GPU agree with those on the CPU within the tolerance
each process states. Previews on a GPU may use a faster variant in 32-bit floating point, within a
tolerance of its own; steps use it only for Masked Stretch, whose result then lies within 0.0001 of
the exact one, and the console says so; choose the CPU in the Device menu for the exact result.

## Help menu

<!-- MOVED FROM README.md 925-933 -->

The Help menu, the last of the bar, opens one window with three tabs. About shows the version, the
licence and the system information: the versions of Starbench and Qt, the operating system and
the platform plugin, the compiler and the build type, each GPU device with its driver and Vulkan
version, the device in use, the threads, and where the settings, the history, the star catalogue's
cache and the process icons are kept. Copy omits local paths. Before sharing a bug report,
check the copied text and any relevant log excerpts for personal details, file names and keys.
Licences lists Starbench and the software and data of other authors in this build, with
version and licence, and shows the full text of each; Acknowledgements gives the credit that the
Gaia data and the reference spectra ask for. On macOS, About Starbench is in the application menu.

## The graphical program

<!-- MOVED FROM docs/architecture.md 11555-11592 -->

- **Background of the workspace** (`workspace_background.{h,cpp}`). A
  `WorkspaceBackgroundPainter` filters the paint events of the workspace's viewport and paints in
  place of QMdiArea's fill: the surface, the lock-up in `workspace_logo_colour()` with its star
  in `workspace_logo_star_colour()`, and below it, while no image window is open (asked again
  whenever a window joins or leaves the workspace, once the event loop is back, as a window is
  added before it holds its contents), the line about opening images in the muted text grey
  (docs/developer/ui-principles.md, The workspace). Lock-up and line are drawn once per size, pixel ratio,
  accent scheme and font, with and without the line, into a pixmap that each paint copies onto whole
  device pixels. The choice Logo or Plain is a setting (`appearance/workspace_background`) that,
  like the accent scheme, applies to every workspace at once (`set_workspace_background`). Below
  the line the painter lists the first four of `RecentImages` (`recent_images.{h,cpp}`: the last
  ten images opened, newest first, in the settings as `files/recent_images`; the main window
  notes an image once it has opened, whichever way, and File › Open Recent lists them all with
  Clear Recent); the lines are laid out below the line without moving the lock-up and drawn into
  the same pixmap, its key holding the list and the entry under the pointer. The painter takes
  the mouse events of the layer of the process icons, which covers the viewport, where no icon
  lies (`take_clicks_from`) and signals `recent_image_chosen`; `MainWindow::open_recent` opens it
  through `open_files`, or, for a file that is gone, says so and drops it from the list.
  `recent_images_test.cpp` checks the list, the menu, a click on the workspace and a gone file.
- **Start picture** (`start_picture.{h,cpp}`). `main()` reads the settings, then shows a
  `StartPicture` (a `QSplashScreen` without the always-on-top hint, opaque, centred on the screen
  of the main window's stored place, its artwork drawn at that screen's pixel ratio: a field of
  stars from a fixed seed with SplitMix64, the glow behind the mark drawn at 16 bits a channel
  and dithered to 8, the glowing lock-up, the version and the licence line) and runs the start
  through a `StartRun`. The main window reports its steps (`report_start_step`: the search for
  graphics devices, which takes most of a start, then the panels and menus) and `main()` its own
  (the process icons, the restored windows); the picture repaints at once, as the start does not
  return to the event loop. Before the main window is shown the run waits out the rest of
  `start_picture_least_time` in a start by hand, in an event loop that a click or a key on the
  picture ends; with files on the command line or `--mcp` it does not wait. The picture closes
  once the main window is on the screen. `STARBENCH_START_PICTURE_STEP_TIME` (milliseconds, at
  most a minute) makes the run hold the picture as it appears and at every step, in the same
  event loop, until the picture is skipped: for looking at the picture, not for use. It is not
  shown with the setting
  (`appearance/start_picture`) off, with `STARBENCH_NO_START_PICTURE` set, on the offscreen and
  minimal platforms, or by `--self-test`; the tests and the tour make main windows without a run.
  The clock and the waiting of a `StartRun` are given, so that `start_picture_test.cpp` runs a
  start without time passing.

<!-- MOVED FROM docs/architecture.md 13635-13713 -->

- **Settings.** Edit › Settings chooses the history folder (by default `history` in the user's
  cache location, `QStandardPaths::CacheLocation`), the memory budget of the histories of all
  images and the disk budget of the folder; they are stored with `QSettings` and apply at once to
  the history storage of the process. Below them, on the same page, Layer Composites chooses
  the memory budget of the render caches of all open images (`app/src/render_cache_budget.h`):
  Automatic (the default) is a quarter of the physical memory, as the history takes by default,
  so that both together leave half of it to the images and the work on them, and never below the
  engine's 2 GiB; a value in GiB otherwise, from 0.5 GiB up to the physical memory. A refused
  value in the settings file counts as Automatic. The images are ordered by use, the active one
  (or one just opened) first: it may hold the whole budget, and each following one what those
  before it leave, the ones used longest ago giving way first. While all fit, nothing is trimmed,
  so switching between them computes nothing. The limits are set again after every step of an
  image (its history changed), when the active image changes, when an image closes and when the
  budget changes. A project is rendered on opening with the whole budget as its limit (the
  limit it gets once open), not the engine's 2 GiB, which holds no composite of a large image.
  A preview renders a copy of the document; the composites it computed below what it changes,
  also of a preview that a newer request cancelled, come back to the document's cache
  (`Document::take_composites`, which takes a composite only where both hold the very same
  layers up to it, since copies may give a changed layer the same new revision), and so do
  those of the quick pass to its reduced copy; without that every preview computes the layers
  below again while the document holds none. With a limit of one composite and the top layer
  active, the composite below it is kept rather than the final one. The console says once per
  limit when a render could not keep the composites of all layers
  (`RenderStatistics::dropped_composites`). Tests inject the physical memory
  (`Settings::set_physical_memory`). The engine, the command line and Python keep the engine's
  own limit of 2 GiB per document.
  Its Appearance tab chooses the accent colour, teal or
  violet, which every open window shows as soon as it is chosen; OK stores it and Cancel puts the
  stored one back. `--history-directory <folder>` and `--no-history-directory`
  choose the folder for one run without storing it. The console says once when the history
  starts writing to its folder and when it cannot use it. Tests use a settings file and folders
  of their own in the build tree.
- **Device.** The Device menu lists the CPU and every usable GPU device but a software driver
  (`offered_device`: lavapipe and the like compute on the same processor cores as the CPU's own
  code, only slower), which it leaves out without a word, and marks the one the engine would
  choose. With only a software driver it looks as on a machine without a GPU device ("No GPU
  device", disabled).
  Such a device stays reachable through `ComputeDevices::choose`, which the tests use on machines
  whose only Vulkan device is the software one, and in the command line, Python and MCP; a stored
  choice that names it gives the default again, with a line in the console. The program starts
  on the device the engine would choose if it is a discrete or an integrated GPU (`default_device`
  in `compute_devices.h`; a software or virtual device is not taken, since the CPU's own code is
  faster than a GPU emulated on it), otherwise on the CPU. What the user chooses in
  the menu is stored by the device's name (`devices/choice` in the settings) and is what the next
  start uses; a stored device that is gone gives the default again. A main window
  made without `DeviceAtStart::stored`, as tests make it, starts on the CPU. A step that fails on
  a GPU device leaves the image
  unchanged and offers to run it on the CPU; it never moves to the CPU on its own. The image
  renders its layers on the chosen device too (`ImageSession::set_device_source`, which the main
  window points at the menu): after every change of the layers (adding, changing, removing,
  moving, showing or hiding an adjustment layer, opacity, blend mode, masks, clipping, groups),
  after undo, redo and moves in the history, for merging and flattening, saving and New Image
  from Layer, and for the MCP tools, which act through the same session. Adjustment layers whose
  process has a GPU implementation run there with the menu's accuracy (Fast variants, in the
  engine section). The rest of a change (selections, painting, transforms) runs on the CPU, as
  before. When the device fails in such a render (memory, a lost device, a process that refuses
  it, a device that cannot be opened), the same work runs again on the CPU and the console warns
  once in each failure episode (`run_on_device`, `render_fallback_text`): unlike a step, a
  change of the layers is not the device's work, and the image must not stay without its render.
  The line of a layer step that computed an adjustment layer says where, "(0.12 s on CPU)", as
  the line of a step does.
  Choosing another device renders again only the open images whose layers it changes (an
  adjustment layer with a fast variant that may be kept, when the choice moves between a GPU and
  the CPU); the others keep what their render caches hold (Render cache, above). Without GPU
  support in the build, the menu shows the CPU and the reason.
- **Help.** The last menu opens one dialog over the main window (`about_dialog.{h,cpp}`), as
  Edit › Settings does, on the tab of its entry: About, What's New, Licences or Acknowledgements;
  About Starbench has `QAction::AboutRole`, which moves it into the application menu on macOS. About
  shows the logo, the version, the licence and the system information that the main window
  gathers (`MainWindow::run_information`: devices, threads and the paths of the settings, the
  history, the catalogue and the process icons); Copy puts it on the clipboard as plain text with
  local paths omitted, while the window cuts long paths in their middle and shows them whole in
  their tooltips. The logo is `packaging/icons/logo-on-dark.svg`, a resource of the program,
  whose few path elements the dialog reads and draws itself rather than depending on Qt SVG;
  without it the dialog shows the program's icon and the name. Licences and Acknowledgements
  show the notices of the build (see Packages below) verbatim. The acknowledgements are HTML
  whose links take the accent colour when the text is set, so the dialog sets it again when the
  palette changes; links open in the system's browser only when clicked. The dialog is at most
  780 × 720 and smaller on a smaller screen, where the About tab scrolls.

<!-- MOVED FROM docs/architecture.md 13729-13749 -->

- **Program log** (`program_log.{h,cpp}`, `program_log_window.{h,cpp}`). The log of the main
  window (`log.h`) is what the console shows plus details that the console leaves out: at the
  start, `main()` adds the facts a problem report needs (the About window's system information
  without local path fields, the memory, largest buffer and 64-bit floating point of each GPU,
  the file formats of the build with the compressions of XISF it reads, and external tools by
  name and version), and it takes Qt's warnings and errors in from every thread through a message
  handler that passes them on to the one before (those of the start wait, at most 100, until the
  window's log is there). The log keeps its last 10000 entries; when it is full the oldest tenth
  goes and a line at the top says how many went. Help › Show Program Log opens the log as a tool
  window like Preprocessing, with a line per entry (date, time, severity, message), Show for the
  severities, a search, Copy, Save As (plain text in UTF-8) and Clear, which empties the log but
  not the console. `Log::add_entry` masks common credentials before storing a message or sending
  it to the console. The program log also filters direct writes such as fatal Qt messages.
  It replaces the home folder with `~`, the user name (three or more characters) with `<user>`
  and the computer name with `<host>`. File names, other paths and free text may remain.
  The window asks users to check excerpts before sharing them. Each run writes its log line by
  line, to `logs/starbench.log` in the user's data location (`QStandardPaths::AppDataLocation`):
  a file holds at most 1 MiB, a longer run goes on in a new one, and the last four files are kept
  (`starbench.1.log` is the one before the newest). Qt's fatal errors are written at once, since
  the program ends after them. The file is not written by `--self-test` or the tests, which make
  their own main windows; nothing leaves the computer.

## Numbers

<!-- MOVED FROM docs/architecture.md 13632-13634 -->

- **Numbers.** Number fields of the process windows and of the settings dialog show and read
  numbers in the C locale, whatever the system's locale: a point as the decimal separator and no
  group separators (`app/src/numbers.h`). A typed comma is read as a decimal point.
