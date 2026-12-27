<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# History and variants

Each image has its own history of steps. You can undo, go back to an earlier state, keep snapshots,
branch into variants and follow a workflow. The History panel is View › History (Ctrl+Shift+H); it
lies below the layers panel.

## Undo and redo

Edit › Undo (Ctrl+Z) and Redo (Ctrl+Shift+Z) act on the active image and name the step, one step at
a time. They bring back the earlier samples bit for bit. A new step after an undo drops the steps
that were undone.

Showing or hiding a layer, switching a mask off and on, and choosing the active layer are not steps.

## The History panel

The panel lists saved steps first, then the state the image opened in and the steps of this session.
One numbering from 1 runs through all of them, the saved steps included, and each step has its time.
The current state has a bar at the left; undone states are dimmed and in italics. Snapshots are rows
marked with a diamond.

- **Click** a row of this session to move the image there, in one go; you can cancel it. No step is
  added. Rows saved in an earlier session and snapshot rows do nothing on a click.
- With the list focused, Up, Down, Home and End move through the states of this session.
- **Double-click** a process step to open its process with those settings. Steps of processes
  without settings, and steps in which a process changed the selection itself, do not open this way.
- The right-click menu has **Go to This State**, **Open … with These Settings**, **Keep as Icon**,
  **Branch from Here…**, **Recompute to Here in a New Image**, **Edit Comment…**,
  **Create Snapshot** and **Create Workflow from History…**. Some entries apply only to some rows.

A mark on each row says where the state is kept: memory, recomputed when you choose it, disk, or no
longer available. A state marked "no longer available" cannot be chosen; its tooltip says why.

## How long history is kept

Starbench keeps states in memory, recomputes some cheap steps, and writes others to a folder on
disk. By default memory takes up to a quarter of the computer's memory (2 GiB if it cannot be read),
shared by all open images, and disk up to 16 GiB while keeping at least 1 GiB free. You set this in
Edit › Settings; see [Settings](settings.md). When the folder is full, cannot be used or is switched
off, older states that cannot be recomputed are dropped for good, and undo stops there. For a full
or unusable folder the console says so.

Undo and redo last for the run of the program and end when you close the image. To keep the list of
steps, save a project.

## History in a project

A project file keeps the applied steps, comments, named snapshots, variants and workflow. Undone
steps are not saved. After reopening, saved steps can be read but not undone: undo starts at the
saved state.

- **Snapshots**: choose **Create Snapshot** (the + button). Their menu has Branch from Snapshot,
  Open Snapshot as New Image, Restore Snapshot, Rename and Delete. Restoring keeps your current
  state as another snapshot, and undo and redo start over. Double-click a snapshot to rename it.
  Snapshots keep the picture, layers and selection and can add much to the file size. **Delete
  Snapshot** asks first and cannot be undone.
- **Recompute to Here in a New Image** repeats the steps from an earlier snapshot of the same
  branch, in a new image. It needs such a snapshot. It is refused, with no step run, when a step
  cannot be repeated: for example a brush stroke, a move, a merge or another change of the layers,
  or a step that used an outside program, a script, other images or the star catalogue. The result
  can differ if a process has changed in another version.

## Variants

View › **Variants…** (also the button in the History panel) keeps several versions of one image. The
list shows Variant, Status and Comment. The first one is called "Original".

- **Branch from Current…** makes a new variant with a name and comment. You can also branch from a
  history state or a snapshot.
- **Switch** (or a double-click) shows a variant. Your edits are kept.
- **Make Main**, **Edit…** and **Delete…** act on the selected variant. The current variant cannot
  be deleted. Delete asks first and cannot be undone: the variant and its undo history are gone, its
  branches stay.
- **Compare with** and **Live Comparison…** compare two variants.
- **Open Settings** opens the process of the chosen step with its settings.

Variants are kept only in a saved project. After reopening, each starts a new undo history. The
composite picture in the file shows the current variant. If a branch needs repeating steps,
Starbench warns that the result may differ.

## Workflows

View › **Workflows** shows the steps of a workflow and selects the next one not done. Choose one of
the built-in templates ("From stack to picture", "RGB galaxies", "Narrowband colours", "Stars") or
your own. The "…" menu creates, imports, exports, saves and removes workflows. **From History…**
builds one from the image's history, with the steps you pick; edits without reusable settings become
manual instructions. If a step's layer is missing, choose another or "Active target". Removing a
workflow leaves image and history unchanged.

Settings you change in an opened step stay with this image. Choose **Use Current Settings for Template**
on the step before you save a template or export the workflow, or they are left out. A step bound to a
layer can only be applied to that layer; **Apply to All Fields** is off for it. A step with [Convert to
sRGB](../processes/convert_to_srgb.md) cannot be bound to a layer, since the process always acts on every
layer.

Each step has **Open**, **Apply** or **Done**, and **Skip**. Its right-click menu has Edit Step…,
Use Current Settings for Template, Mark Done, Reopen Step and Remove Step. Drag processes or process
icons into the list, and drag steps to reorder them. After a command that is not a process, mark the
step done yourself.

A workflow belongs to its image and is saved, with its progress, in the project; templates are kept
in the program's settings. Exported workflow files end in `.sbworkflow`. Review comments,
expressions and file paths before you share a project or workflow. A plain picture export leaves out
history and workflow.

## Unsaved changes

An image counts as modified when its state differs from the one opened or last saved. Undoing back
to that state clears the mark, unless a new step has dropped that state. Showing or hiding a layer
or switching a mask, snapshots, comments, variants and the workflow also count; a changed display
stretch does not. A save as a plain picture does not clear the mark of an
image with applied steps; that and what closing asks is on [Opening and
saving](opening-and-saving.md).

## Limits

- One step runs on an image at a time; another is refused with a message.
- Steps that run on the graphics card, use outside programs or use other images are never
  recomputed: they are kept in memory or written to disk, and dropped when there is no room.

## See also

- [Layers and masks](layers-and-masks.md)
- [Process windows](process-windows.md)
- [Settings](settings.md)
- [Project files](../formats/project.md)
