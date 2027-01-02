<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Workspace

The workspace is the area of the main window where image windows lie. Around it are the menus,
the tool bars, the panels and one status line. The View menu controls how they are shown.

## Start

While no image is open, the workspace shows the logo in grey, how to open an image (Ctrl+O, a
double-click on the empty workspace or dropping a file on the window), a link to the tutorials
and the images opened last, which open with a click. File › Open Recent lists more. A picture
with the logo and the step being loaded shows while the program starts.

## Read the status line

The line at the bottom shows messages, what the item under the pointer or with the keyboard focus
does, and otherwise what the chosen tool does and would act on. A text that does not fit is
whole in its tooltip. The device used for processing stands at its right (Device menu).

## Move and fold the panels

The panels shown at first are Processes (the tool panel), History, Layers, Histogram and Console. The tool panel
is at the left, Layers, History and Histogram at the right, the console at the bottom.
View › Workflows opens one more; see [History and variants](history-and-variants.md). View › Process
Icons opens a list of the [process icons](process-windows.md#arrange-the-icons).

- Drag a panel by its header to another edge, onto another panel (they stack as tabs) or out of
  the window, also to another screen.
- Click the title or its arrow to fold a panel. Panels docked at one edge fold together.
  Click a folded strip to unfold it.
- Right-click a header for Float as a Window, Put Back into the Main Window, Unfold, Fold Away
  and Hide. A floating panel has buttons to put it back and to hide it.
- A View menu entry is checked while its panel is shown and unfolded. Choose it to show or hide
  the panel.

The arrangement is kept for the next start. A window on a screen that is gone is moved onto one
that is there. View › Default Arrangement puts panels and tool bars back as at the first start.
View › Lock Arrangement holds panels and tool bars where they are and at their sizes, so that
nothing moves by accident. While locked, Default Arrangement is greyed. Folding, showing, hiding and
choosing tabs still work. A refused drag says so in the status line. Image windows are not
locked.

## Use the tool bars

The bars are Undo and Redo, Pointer and Move, Selection Tools and Painting Tools, followed by
the options of the active tool. Drag a bar by its grip to another edge or out of the window.
View › Tool Bars shows or hides each bar. The tools of a hidden bar can still be chosen from the
menus and by their keys.

View › Labelled Buttons (on at first) turns the first bar into the Main Tool Bar, in a row of
its own: Open, Save As, Undo, Redo and Show Selection Only, with names beside their symbols. The
arrow beside Show Selection Only offers the other ways of showing the selection. Switched off,
the bar holds Undo and Redo alone.

## Find a process

The tool panel (View › Tool Panel, Ctrl+Shift+T) lists the processes in groups, with your
Favourites and the last five used at the top.

- Click a group title to fold it. Alt+click folds the others.
- Press Ctrl+F (View › Find Process, or Process › Find Process) and type. All the words you type
  must be in the name, the identifier (such as `gradient_removal`) or the summary. A process that
  shares its window with others, such as Gradient Removal, is found by their names too. Press Enter to
  open the first match, the down arrow to go into the list, Esc to clear. If nothing matches and a
  word is one typing mistake away from a word of a name, a button offers the search with the
  corrected word.
- Press Enter or double-click a row to open it. Press F1 for its help.
- Right-click a row for Open, Help, Add to Favourites (or Remove from Favourites, Move Up, Move
  Down) and Keep as Icon.
- To hide processes you do not use, remove their ticks in
  [Edit › Settings › Tool Panel](settings.md#tool-panel). The search still finds them.
- Drag a process onto the workspace to make a [process icon](process-windows.md) with its
  defaults. Drag it onto an image to open it for that image; a process without settings, such as
  Invert, is applied to the image at once. Plate Solve and the measuring windows open for that
  image too.

The Process menu lists Find Process, Recently Used, All Processes and then the groups of the
panel. The group Channels also holds Combine Channels, Split Channels and Extract Luminance.
These, Statistics, Line Profile, Star Measurement, Aberration Inspector, Field Illumination and
Frame Review are tools rather than processes and cannot be kept as process icons. In the tool panel, a bridge whose program is not found is
marked "not found".

## Save and switch workspaces

A named workspace brings a session back. Use File › Workspaces.

1. Save each edited image first, as a Starbench project to keep its layers, history and variants
   (see [Opening and saving](opening-and-saving.md)).
2. Choose Save Workspace As. The file is a `.sbworkspace` file.

A workspace keeps the paths of the files, small previews, window positions, zoom, view centres,
display stretch, the panel arrangement, process windows with their settings and process icons.
For files that did not change it also remembers how data numbers were scaled and whether saved
layers or a changed XISF picture were opened. Of the tool windows, only process windows are
stored.

Keep the workspace private if the paths, settings or previews contain personal information.
See [Privacy and support](../privacy.md).

- Open Workspace or Recent Workspaces switches. Only one workspace is active at a time.
- The active image opens first. Press Load Image in another preview to load it and its pinned
  process windows. A missing or changed file stays as a preview; press Locate Image to select
  it again. The process windows pinned to the original file are not restored then; the program
  asks first.
- Save Workspace updates the active workspace, including previews still waiting to load.
- If the process icons in a workspace were written by a newer Starbench, the console says so on
  opening, and Save Workspace asks before it writes over the file.
- Close Workspace asks whether to save first. It then returns to your ordinary process icons.
  Clearing the recent list leaves the files on disk.

## Settings

Under Edit › Settings, tab Appearance:

| Setting | What it does |
|---|---|
| Theme | Dark or Light. |
| Accent colour | Colour of switches, selections and focus. |
| Workspace background | Logo or Plain. Plain shows no logo, hint or recent images. |
| Show the start picture | Shows the picture while the program starts. |

To switch the start picture off for one run, set the environment variable
`STARBENCH_NO_START_PICTURE=1`. `STARBENCH_START_PICTURE_STEP_TIME=3000` holds every step of
the start for that many milliseconds; a click ends it. See [Settings](settings.md).

## Limits

- Saving a workspace is refused while an image has unsaved changes, has no file or is busy, or
  while a process runs. Save the images first; one with applied steps or layers has to be saved as a
  Starbench project, since the workspace opens it from its file.
- Saving is also refused while the file of an image or of a waiting preview is missing or has
  changed; locate it or close that window. If the workspace file has changed on disk, save
  under another name.
- A workspace holds up to 256 images and 64 process windows.
- Closing or switching a workspace is refused while a task runs, an edited image is not saved or a tool
  window other than a process window is open. File › Close All Process Windows closes every process
  and tool window, also floating and minimised ones; the images and the panels stay. If Preprocessing
  or a window that works on files, such as Calibration or Integration, is running, it asks once,
  naming all that runs: **Cancel and Close** cancels the runs, **Keep Running** leaves every window
  open. Closing one such window asks as well. A step that runs on an image goes on.

## See also

- [Image windows](image-windows.md)
- [Process windows](process-windows.md)
- [History and variants](history-and-variants.md)
