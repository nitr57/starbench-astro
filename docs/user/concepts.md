<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Concepts

This page holds text moved from the former documentation and is not rewritten yet.

## What a process acts on

<!-- MOVED FROM docs/architecture.md 10444-10481 -->

A process window either follows the selection in the layers panel or is pinned to a fixed target.

- If it follows and a layer is selected, it acts on that layer.
- If a layer mask is selected, it acts on the mask.
- If an adjustment layer itself is selected (it has no pixels of its own), it acts on the next pixel
  layer below.
- If a group is selected (it has no pixels either), it acts in the same way on the next pixel
  layer below the group's row in the layers panel: the top pixel layer in the group, or the one
  below the group if the group holds none.
- The target line of the window always names the target, above the apply button, which reads
  "Apply".

In the program a pinned window keeps its image and acts on the layer that image's layers panel
chooses, by the same rule: the layer is the image's own choice, kept with it, while a layer kept by
the window would be lost to an undo that removes it. The pin is a state of the window
(`ProcessWindow::set_pinned`, also set when a process is dropped onto an image) and is not kept
for the next start, since no image is open then; closing the pinned image releases it.

In the engine, `Document::target` gives the target by this rule from the active layer, and `apply`
with an explicit `Target` is the pinned form.

A process window can also act on all layers (the chooser in its target line, see
[ui-principles.md](../developer/ui-principles.md)): `Document::apply_to_all_layers` applies the process to the
pixels of every pixel layer, bottom up, as one step of the history (`ProcessStep::all_layers`, so
that a replay acts on every pixel layer again). Each layer is computed as `apply` with that layer
as the target would compute it: groups are walked through, adjustment layers skipped, hidden
layers included, masks untouched, the selection mixed into each layer alike, and a measuring
process measures each layer for itself. Layers that share their pixels and come to the same
metadata are computed once; where a layer between them changed the metadata, each is computed. Only
one layer is computed at a time, and the step costs what the changed layers cost. A process that
is not repeatable (a bridge, a script) keeps each layer's result; a failure or a cancellation in
any layer leaves the document as it was. A process that makes a selection, changes only the
header or changes the size is refused with a sentence: the last acts on every layer, mask and
the selection already (`apply_to_whole_image`). The window's choice, the preview of all layers
(`ImageSession::show_preview`) and the MCP tool's `all_layers` argument go through the same
call; Python's `Document.apply` takes `all_layers=True`. The preview of all layers has a quick
pass on the reduced copy, each pixel layer of it processed as the step processes it (see "Quick
pass of previews").
