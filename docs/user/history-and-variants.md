<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# History and variants

This page holds text moved from the former documentation and is not rewritten yet.

## History

<!-- MOVED FROM README.md 342-368 segment 6 -->

Every applied step
goes into the image's history: Edit › Undo (Ctrl+Z) and Redo
(Ctrl+Shift+Z) move through it, and the history panel at the right, below the layers (View ›
History, Ctrl+Shift+H), lists the steps in order, with their times when known. It marks the
current state and shows where each state is kept. Click a reachable state to restore it.
Double-click a compatible process step to open its settings or use its context menu to keep
it as a process icon.

## History over several sessions

<!-- MOVED FROM README.md 546-562 -->

**Working over several sessions.** Save as an XISF with layers (Starbench project) to keep
the history of your edits. History shows earlier steps above the saved state. Hover for details
or double-click a compatible process to open its settings. Undo starts at the saved state.
Right-click a step to edit its comment. Click **+** in the History header to capture the
current state. A diamond marks the snapshot in the list. Double-click it to rename it or
right-click to open it as a new image, restore it in place or delete it. Restoring keeps the
current state as another snapshot and starts a fresh undo history. Save the project after
making changes. Each snapshot stores the picture, editable layers and selection and can add
considerably to the size of the file and the memory needed to open it.

To revisit a later step, right-click that step and choose **Recompute to Here in a New Image**.
Starbench starts from the nearest earlier snapshot on the same branch. It checks the whole
range first. A brush stroke, an external tool or a process needing another image, for example,
blocks the run. Recomputing a selection uses the layer visibility and mask switches recorded
for that step. If an older project lacks those settings, you can still use the saved selection,
but Starbench stops before running any steps in that range. The new image uses the installed
processes, so results can differ from the original. Opening the file alone never starts a run.

## Variants

<!-- MOVED FROM README.md 564-579 -->

**View › Variants** shows the branches of one image with thumbnails and comments. Choose
**Branch from Current** or right-click a state in History and choose **Branch from Here**.
Give the branch a name and continue editing it. The original keeps its current edits.
You can also branch from a snapshot. An archived step needs a matching snapshot or a
repeatable sequence from one. Starbench warns before recomputing.

Double-click a variant to switch. Each keeps its layers, selection, workflow and edit history.
When you leave an unchanged variant loaded from a project, Starbench can release its pixels.
Select a variant and use **Compare with** to see two results in Live Comparison, aligned at
the top left. The comparison reads only the two pictures. **Open Settings** brings a process
step from the selected variant to the current one. **Make Main** marks your preferred result.
To delete a variant, switch to another first. Its children stay in the tree. Save as a
Starbench project to keep the tree and the current variant together. The composite in the
XISF file shows the current variant.
Undo and redo stay available as you switch within a session. After reopening, each variant
starts a new undo history at its saved state.

## Workflows

<!-- MOVED FROM README.md 581-595 -->

**View › Workflows** follows the active image. Choose a template or drag processes and process
icons into the list. Use the menu to add manual checks and the step menu to edit a name, group,
note or layer target. Drag steps to change their order. History › Create Workflow from History
lets you choose which applied steps to include. Edits without reusable settings become manual
instructions. A pixel or mask edit imported from history keeps its original target, even when
you change the method in Gradient Removal. If the layer is missing, choose a replacement in
the step editor or select **Active target** to follow your current selection of layer or mask.
**Apply to All Fields** is unavailable for a step bound to one target.

Open a step, inspect its preview and apply it in the process window. Mark other
tasks done from the step menu, or skip them. Reopening the project brings back the image's
own workflow and progress, including any saved parameter draft. The template stays independent.
Use Current Settings for Template on a step to adopt its draft before saving a template or
exporting a `.sbworkflow` file. Review comments, expressions and file paths before sharing
projects or templates. A plain picture export leaves out the archive and workflow.

## The graphical program

<!-- MOVED FROM docs/architecture.md 12610-12632 -->

- **History panel.** A panel at the right of the main window (View › History, Ctrl+Shift+H; it folds
  to a narrow strip) lists archived steps first, then the state the image opened in and the
  steps of this session. The panel lies below the layers panel. Its header names the image.
  A snapshot has an unnumbered row marked with a diamond. The other rows are numbered from
  1 in chronological order. Each ends with the time of day of its step
  (hh:mm:ss in local time, in digits of one width, from `HistoryStep::recorded`); the opened state
  and a step without a moment show no time. The history shows no previews, so it has no row for
  one. The current state is a selected row with an accent bar at its left edge and semibold text;
  undone states are dimmed and in italics. A mark at each row says where the
  state is kept (a dot in memory, a circular arrow recomputed when chosen, a cylinder on disk, a
  cross no longer available), with a word for the states not in memory and a sentence in the tooltip
  and in the status line while the pointer is on the row, which also gives the size to read back or
  the time to recompute. States that cannot be reached cannot be chosen and say why. A click moves
  the image to that state as one step of the session (`ImageSession::move_to`), with a progress bar
  and Cancel in the panel. A double-click or the context menu opens a compatible process
  with the recorded settings. Recomputing a range starts from a snapshot on the same branch
  and uses the installed processes, whose results can differ across versions.
  "Keep as Icon" in the context menu keeps the step's process and parameters as a process
  icon (the panel asks the main window through a signal and knows nothing of the workspace). A step
  with a text parameter, such as an expression, shows the text on one line after its description,
  shortened to the row, and whole in the tooltip and the status line. The panel is a list view on a
  model of its own (`HistoryModel`), so it stays fast with hundreds of steps, follows the active
  image and updates when the history changes; with no image open it says so in a sentence.

<!-- MOVED FROM docs/architecture.md 13606-13631 -->

- **Steps.** Apply runs on a worker thread with a progress bar and Cancel, as a step of the
  document's history. Success replaces what is shown and writes the step, its device and its
  parameters to the log; failure or cancellation leaves the image and its history as they were. Undo
  and redo (Edit menu, Ctrl+Z and Ctrl+Shift+Z) act on the active image and name the step, such as
  "Undo Histogram Stretch"; they also run as steps, since restoring the state (reading it back or
  recomputing it) and rendering can take time, and are written to the log. The menu, the log and the
  history panel describe steps by `step_description` (`app/src/history_text.h`): the engine's words
  without the layer name while the document has a single layer ("Histogram Stretch" for
  "Histogram Stretch on 'Image'", "Histogram Stretch on the mask" for a mask), and the engine's
  words with the
  layer name when there are more layers. `ImageSession::move_to` goes to any state of the history as
  one step: on a copy of the document it moves there directly (`Document::move_to`), restoring only
  that state, renders once, and the result replaces the session's document only when it succeeded;
  failure or cancellation leaves the document, its history and what is shown as they were. It
  refuses a move while another step runs and a state that cannot be restored any more; states behind
  such a state can be reached. When undo, redo or a move reads from disk or recomputes for longer
  than half a second, the image window's title bar says so, with the size to read and the time the
  recomputed steps took when they ran (reading, checking and rendering come on top). A new step
  after an undo drops the steps that were undone. One step runs on an image at a time; another is
  refused with a message, and the Edit menu is disabled meanwhile; when the history dropped the
  state before for good, the disabled Undo says why. An image is modified when its state differs
  from the one it was opened or last saved in: undoing back to that state clears the mark, unless a
  new step has dropped that state from the history. Showing or hiding a layer is no step but changes
  what saving writes, so the image is modified as well while a layer of the current state is shown
  or hidden otherwise than when the image was opened or last saved; showing or hiding it back at
  that state clears the mark.
