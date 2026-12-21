<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# File browser

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM README.md 1050-1068 -->

File › Browse Files (Ctrl+Shift+O) opens the File Browser: the FITS, XISF, TIFF and camera raw files
of a folder (or one format, or all files), or of it and its subfolders, with what their headers say
(type, object, filter, exposure, date, temperature, gain and offset, binning, size, and whether they
hold an astrometric solution; more columns from the menu of the column headings). Filter them by
type, filter, exposure and night, group them, and see what a selection adds up to; a frame whose
temperature, gain, offset, binning or size differs from the others of its kind is marked. At the
right, the details of the current file (among them Written, when the file itself says it was
written, above Modified, when the file system says it changed) and a preview, stretched as the
program shows images and read
from every n-th row and column where the format allows; a preview that would read much over a
network waits for a click. Back and Forward (also Alt+Left, Alt+Right and the mouse's side buttons)
go through the folders visited, and your Favourites keep the folders you use, under names you give
them. Open opens the selected files as images and closes the browser, or adds them to the window of
frames chosen under To; the rows can also be dragged onto the workspace or a window of frames, and
the windows of frames have a Browse... button that opens the browser for them. Headers are read in
the background and kept for the session, a folder on a network drive that does not answer never
holds the window, and the browser writes nothing into your folders but the folders you make with New
Folder. Add Files and Add Folder of each window of frames start in the folder it added from last,
and Add Folder takes several folders at once: select them with Ctrl or Shift and a click.

<!-- MOVED FROM docs/architecture.md 13831-13931 -->

File › Browse Files opens one floating tool window (`file_browser_window.{h,cpp}`) that lists the
image files of a folder with what their headers say. What it decides is in files without widgets:
`file_browser_files.{h,cpp}` lists folders (`list_folder`, with subfolders each folder once),
reads headers (`read_file_header`: `inspect_image_header` and `frame_header` of the
preprocessing window, plus local time, camera, telescope, focal length, pixel size, Bayer pattern
and whether `read_world_coordinates` finds a solution), keeps them for the session
(`HeaderCache`, by path, size and time of change, in memory only), and makes the filters, groups,
summaries and marks of frames that differ from the others of their type, filter and exposure in
the settings the windows of frames compare. `file_browser_model.{h,cpp}` is the table, an item
model with rows of groups, which sorts files without a value last and drags rows out as file URLs.

- **Threads.** Listings run on a pool of four threads and header reads on a pool of six, both the
  browser's own and never destroyed, so that a network drive that does not answer holds only
  those threads, and neither closing the window nor leaving the program waits for it. Headers are
  read eight files per task in the order of the rows; a new folder stops the reads of the last
  one, whose results still go into the cache. After 2 s without a listing the window says the
  folder has not answered and offers Stop Waiting.
- **Targets.** `file_targets.{h,cpp}` is a relay: the windows of frames (Preprocessing,
  Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation, Integration)
  offer themselves as targets with `make_browse_button`, whose Browse... button asks the main
  window, through the relay, to open the browser with them as target. Files the browser adds
  become the folder that window remembers for Add Files (`remembered_frame_folder` in
  `file_io.h`, "frame_folders/<window>" in the settings).
- **Kinds.** The window lists every file (`list_folder` with `every_file`); the kind chosen
  (`FileKind`, from `image_kinds` or from the filter of a request by `kinds_of_filter`) filters
  the rows, and headers are read only of image files of the kind shown. A file that is no image
  (`FileEntry::image` false) shows name, size and date and is never read.
- **Content.** What a request asks for decides what the window shows (`Content`, from
  `content_of` of its kinds): images, files that are no images, or programs. For the last two the
  filters, Group by, the details pane, the preview and the column menu are hidden, the grouping
  is none without being remembered, and the columns are name, size, date and Contents
  (`contents_column`). Of files that are no images the header pool reads, instead of headers,
  `describe_file`: a file of process icons names their processes, an arrangement of
  Preprocessing or a registration record says its kind and its number of frames (files up to
  4 MB, `describable` by suffix); where no file of the folder says anything the column stays
  hidden. A request for a program
  (`open_program`) has the kinds of `program_kinds`, Programs and All files: Programs takes the
  files `list_folder` marks as `FileEntry::program`, executable files on Linux and macOS (links
  followed), `.app` bundles on macOS listed as files, and `.exe`, `.com`, `.bat` and `.cmd` on
  Windows; under All files the others are muted, and choosing one is refused in the footer with
  the reason (`FileBrowserModel::not_runnable_text`), also for a link to nothing.
- **Details and preview.** The details pane (on unless switched off, `file_browser/details`) holds
  the preview (`file_browser_preview.{h,cpp}`, switch `file_browser/preview`) above a form of the
  header's fields, the ones a frame is checked for first on top; values are one line each, cut
  to the pane with the whole value in the tooltip. The preview waits 250 ms after the cursor
  moved, then reads on a pool of two threads of low priority that is never destroyed; a new file
  stops the read between rows and drops its result. Before reading it asks
  `ImagePreviewReader::bytes_to_read` and `memory` and whether the file lies on a network drive
  (`on_network_drive`, by the file system type): over 32 MB on a network drive, 256 MB elsewhere
  or 1 GB of memory, it waits for the button that names the cost. The picture is stretched as
  `choose_display_stretch` decides for a new image (statistics of the reduced samples), samples
  in data numbers scaled to 0 to 1 as Calibration detects them, and kept in a session cache of
  64 MB by path, size and time of change.
- **History.** Back and Forward are lists of folders; leaving a folder keeps its selection,
  current row and scroll position (`Visit`), given back when it is shown again. An event filter on
  the application takes the mouse's side buttons over any widget of the window; Backspace in the
  table goes up, selecting the folder come from.
- **Favourites.** `read_favourites` and `write_favourites` keep the folders under
  `file_browser/favourites` (an array of name and path); the first read takes over the folders of
  `file_browser/pinned` once and removes the key. The places tree accepts dropped folder rows
  (`FileBrowserModel::folders_mime_type`) and text paths of folders the window lists; whether a
  favourite's folder is there is asked on the listing pool.
- **The program's own files.** Browsing, the kinds are `browse_kinds`: those of `image_kinds`,
  then Process icons, Scripts, Arrangements and registration records, Curves, Texts and logs,
  and All files. Of those files (`contents_readable`, by suffix) the header pool reads
  `read_contents`, kept in a second session cache so that the cache of headers holds headers
  only: the use (`FileUse`), a line for the Contents column, and what the details pane shows in
  a read-only text in the place of the preview (the icons, the frames with their kind or status,
  the points of a curve that `read_curve_text` reads, the first 40 lines of a text; at most
  64 KiB read of a text, 1 MiB of a curve). Under such a kind the columns are those of other
  files and the filters and Group by are off. Open, Return, a double click and the first entry
  of a row's menu call `use_selected`: images open as before; otherwise the window calls the
  handler the main window set for the use (`set_use_handler`), which takes the path of the menu
  entry for it: Load Process Icons, Load Arrangement of Preprocessing, the record of Drizzle
  Integration, the import of curves of Spectrophotometric Colour Calibration (the kind asked in
  the footer), and `ScriptLibrary::open_script`, which opens the process of a script of the
  script folder and says why it opens nothing else. Its answer is the window's notice, and the
  window stays open. A text, or a file without a use, goes to the system's program
  (`QDesktopServices::openUrl` behind `set_system_opener`, which the test program replaces);
  that is also a row's menu entry for every file the program has no use for. Programs and files
  the system would run (`runs_when_opened`, scripts on Windows too) are never handed on. A
  selection with images opens the images and names what it left out. Open Script Folder
  (`ScriptLibrary::show_folder_requested`) and Open Log Folder of the program log
  (`ProgramLogWindow::show_folder_requested`) open the browser at their folder with Scripts or
  Texts and logs as the kind.
- **Choosing.** `file_dialogs.{h,cpp}` is the one place that asks for files, a folder or a
  program, and the only file that uses `QFileDialog`: `open_files`, `open_file`, `choose_folder`
  and `save_file` take and give what the `QFileDialog` functions do, `open_program` asks for a
  program without kinds. Every window and dialog of the program asks through them.
  Behind them a hook (tests), else the system's dialog where `files/chooser` says so or, by
  default, in a sandbox (`/.flatpak-info`, `FLATPAK_ID`, or `SNAP` with `SNAP_NAME`), else
  `FileChooserDialog`: a modal dialog over the asking window holding its own `FileBrowserWindow`
  in a choosing mode (`set_request`), which shares the settings but not the tool window's folder.
  The dialog is a child of the window that asked, also of a modal dialog such as Settings, so it
  stands in front of it; afterwards that window is activated again with the focus where it was.
  Closing the window that asked while the dialog is open cancels the request and closes the
  window after the caller had its empty answer; hiding or deleting it cancels the request (the
  dialog lives on the heap, guarded by a `QPointer`).
  Saving checks the folder and a file of the name on the listing pool before it answers, and asks
  in the window's footer before a file is replaced. The tool window emits `close_requested` after
  Open has handed files to the workspace; the main window then closes its frame.

## Program files and scripts

<!-- MOVED FROM README.md 1106-1118 -->

The File Browser is also the way to the program's own files: choose Process icons, Scripts,
Arrangements and registration records, Curves or Texts and logs as the kind. In the place of the
preview it shows what such a file holds (its process icons, frames, points or first lines), and
Open does with it what the menus do: process icons go onto the workspace, an arrangement into
Preprocessing, a registration record into Drizzle Integration, a curve, once you have said which
kind it is, into the curves of Spectrophotometric Colour Calibration, and a script of the script
folder opens its process. A text, a log or another file the program has no use for goes to the
system's program for it (also from a row's menu: Open with the System's Program); a program is
never started. Scripts › Open Script Folder and Open Log Folder in the program log show
their folders in the File Browser. Scripts › Add Sample Scripts copies the sample scripts that come
with Starbench into the script folder: Finishing, familiar sliders for the last touches on a
stretched image (exposure, tones, contrast, clarity, vibrance and saturation), which is also a
model for writing your own. Like every script, it runs only after you have allowed it.
