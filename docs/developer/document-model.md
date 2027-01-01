<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Document model

This page describes how Starbench holds an open image: its layers, masks and selection, the
history of its edits, its variants, and what a project file keeps of them. It is for a developer
who changes the document model or builds on it. What a user sees of it is in
[Layers and masks](../user/layers-and-masks.md) and
[History and variants](../user/history-and-variants.md).

The model is part of the engine, which has no user interface. The public classes are in
`engine/include/starbench/`, the implementation is in `engine/src/document/`. The graphical
program adds the variants and the settings of the history; see [Variants](#variants) and
[Tiers and limits](#tiers-and-limits). The comment at the top of
`engine/include/starbench/document.h` is the full specification of the behaviour; the comment at
the top of `engine/include/starbench/history.h` is that of the storage.

## Files

| Subject | Public header | Implementation |
| --- | --- | --- |
| Document, applying processes, replay, selection steps | `engine/include/starbench/document.h` | `engine/src/document/document.cpp`, `engine/src/document/process_sequence.cpp` |
| Layers, blend modes, selections, targets | `engine/include/starbench/layer.h` | `engine/src/document/layer.cpp` |
| Groups, clipping, merging | `engine/include/starbench/document.h` | `engine/src/document/groups.cpp`, `engine/src/document/clipping.cpp`, `engine/src/document/merging.cpp` |
| Rendering and its cache | `engine/include/starbench/document.h` | `engine/src/document/render.cpp`, `engine/src/document/blending.{h,cpp}`, `engine/src/document/mixing.{h,cpp}` |
| History of a document | `engine/include/starbench/document.h` | `engine/src/document/history.cpp` |
| Storage of the images of histories | `engine/include/starbench/history.h` | `engine/src/document/history_store.{h,cpp}`, `engine/src/document/history_files.{h,cpp}` |
| Brush, eraser and clone strokes | `engine/include/starbench/brush.h` | `engine/src/document/brush.cpp` |
| Gradients and fills | `engine/include/starbench/gradient.h` | `engine/src/document/gradient.cpp` |
| Transforms of layers | `engine/include/starbench/layer_transform.h` | `engine/src/document/layer_transform.cpp` |
| Selection by shape and by similarity | `engine/include/starbench/selection_shape.h`, `engine/include/starbench/similarity.h` | `engine/src/document/selection_shape.cpp`, `engine/src/document/similarity.cpp` |
| Selections as grey images | `engine/include/starbench/mask_image.h` | `engine/src/document/mask_image.cpp` |
| Project files, archive, snapshots | `engine/include/starbench/project_file.h` | `engine/src/io/project_file.cpp` |

`engine/src/document/document_implementation.h` holds the inside that these source files share:
`DocumentState`, `StoredState`, `Change`, `RenderCache` and `Document::Implementation`.

## The document

`Document` holds a width, a height, a number of channels, the image's metadata (header keywords
and ICC profile), a stack of layers, at most one selection, the active layer with a flag that says
whether its mask is chosen, one history and one render cache. A document made from an `Image` has
one pixel layer named "Image" that takes over the samples without a copy. `Document::assemble`
makes a document from a `DocumentContents`; reading a project uses it. `flattened_image` gives the
composite with the metadata as a plain image.

These rules hold for every state of a document:

- There is at least one pixel layer.
- Every pixel layer has the size and the number of channels of the document.
- Every mask and the selection are images with one channel, of the width and height of the
  document, with values from 0 to 1. A NaN or a value outside that range is refused, never clamped
  (`Implementation::check_weights`).
- Only a step that acts on the whole image changes the size, and it changes every layer, every mask
  and the selection together.
- A clipped layer has a base. `Implementation::release_unbased` releases those that lost it, and
  `Implementation::record` calls it for every state it records.
- An image that the document holds is never modified. A change makes new images for what it changes
  and shares all others between layers, states, copies of the document, the render cache and the
  caller.
- A function either does all it says or throws and leaves the document as it was. The comment of
  `document.h` names two exceptions: `render` drops stale composites and keeps the valid ones it
  finished before a failure, and a history or cache that runs out of memory while it is trimmed
  may stay above its limit.

A refused operation throws `DocumentError` with a message for the user. A process reports
`ProcessError`, `ParameterError`, `ProcessCancelled` or `GpuError`, which pass through unchanged.

One thread at a time may use a document; const functions may run on several threads at once.
`render` is not const, because it fills the cache. Copies of a document may be used on different
threads without a lock of the caller, also while they share images and the history storage. The
graphical program relies on this: it computes on copies (see
[Threads](gui.md#threads-and-what-runs-where)).

## Layers

`Layer` is immutable from outside; the document replaces a layer by a changed copy. The members are:

| Member | Meaning |
| --- | --- |
| `id` | `LayerId`, never 0. It survives moves, renames, undo and redo and is never given to another layer of the document, also not after an undo. |
| `name`, `visible`, `opacity`, `blend_mode` | Opacity is from 0 to 1. The modes are the values of `BlendMode`. |
| `kind` | `LayerKind`: pixel, adjustment or group. |
| `parent` | The group the layer is in, `LayerId{}` at the top level. |
| `clipped` | Whether the layer is clipped to the layer below it. |
| `mask`, `mask_enabled` | An optional mask and its switch. A layer without a mask reports the switch as on, but keeps it as the user left it. |
| `pixels` | The samples of a pixel layer. |
| `process`, `parameters` | The process of an adjustment layer, with parameters that passed its check. |

A layer also carries two revision numbers. Each change gives it a new revision. A change of the name,
of the visibility or of the mask switch keeps the content revision, which the render cache uses as
its key. The process of an adjustment layer must outlive the document; those of the process list
(`all_processes`) live as long as the program.

How a layer combines with what lies below it is in [Blend modes](../methods/blend-modes.md), and the
mixing by opacity, mask and selection in
[Mixing and tone range](../methods/mixing-and-tone-range.md).

### Pixel layers

`add_pixel_layer` adds a layer at a position; `NewPixelLayer` can give its blend mode, opacity,
clipping and the source named in the step's description, all in the same step. `duplicate_layer`
shares the samples with the original.

`remove_layers`, `duplicate_layers`, `group_layers` and `merge_layers` act on several layers in one
step of the same kind as the function for one. A group stands for everything in it, and a base for
its unit. Copies and new groups go to the topmost of the layers, above its whole unit. A clipped
layer that goes there without its base is released, since it would otherwise clip to whatever lies
below it; only copies of layers that are all clipped to one base stay in its unit.
`tests/document_several_layers_test.cpp` checks this on fixed stacks and on stacks made at random.

`add_image_layer` also accepts an image of another size. `centred_placement` lays it pixel for pixel
on the centre of the document. The layer stored has the size of the document: zeros where the image
does not reach, and a mask that hides them. The bottom layer and an image that covers the document
get no mask. The graphical program offers only images of the document's size.

### Adjustment layers

An adjustment layer computes its process on the composite below it each time that composite is
rendered. `check_repeatable` and `check_keeps_size` in
`engine/src/document/document.cpp` refuse a process as a layer if it

- changes the size of the image,
- changes only the header,
- asks a star catalogue,
- reads other images, unless its declaration allows a layer and the parameters name none,
- is not repeatable, such as one that runs an outside program, or
- is Gradient Removal set to measure the selection.

The process never receives the selection, the history or other open images.

`set_adjustment_parameters` records a step. With `ParameterEdit::continue_step` it changes the last
step instead, if that step set the parameters of the same layer and nothing was undone after it. So
an editing run in a process window is one step. When the parameters are back at those from before the
run, the step is removed. Whether a flux calibration in the header is still valid is decided from
the header before the step and the last parameters, not from the settings passed through in between.

`adjustment_input` gives the image that the render hands to the process of a layer: the composite
below it, or within a clipping unit the content made so far. It works on a copy of the cache and
leaves the document unchanged. `adjustment_input_key` says without computing whether that image
changed. A process window bound to a layer measures this image (`app/src/layer_input.h`).

### Groups

The stack is one flat list from the bottom. The layers of a group lie directly below the entry of
the group, so a group with its contents is one contiguous block. Positions, `layer_at` and
`layer_count` count groups. `Document::children` lists the layers of a group.

A group has a name, a visibility, an opacity and an optional mask, but no pixels, no process and no
blend mode. Its layers act on what lies below the group as if they were not grouped; the group then
mixes their result with what lies below it. A group that is visible, opaque and without a mask
changes nothing, bit for bit (`tests/document_group_test.cpp`). The layers of a hidden group are not
computed.

A new layer goes into the group of the layer directly below its position. `add_group`,
`group_layer`, `ungroup` and `move_layer` each make one step. `ungroup` drops the visibility,
opacity and mask of the group, so the picture can change. Removing, duplicating and moving a group
take its contents along.

### Clipping

A clipped layer acts on the content of its base instead of on the composite. The base is the nearest
layer below it in the same group that is not clipped. A base with the layers clipped to it is called
a unit. A group is never clipped and never a base. `clip_problem` gives the reason why a layer cannot
be clipped, `clip_base` its base, and `clipped_layers` the layers of a base.

Each step that changes the stack keeps the flag of a layer and applies one rule: a clipped layer
without a base is released in the same step. This has consequences:

- When a base is removed or moved, its clipped layers clip to the next layer below, or are released.
- A layer released from the middle of a unit becomes the base of the clipped layers above it.
- Duplicating a base duplicates its unit. Group Layer on a base takes the unit into the group.

### Merging

Five operations turn layers into pixels: `flatten_adjustment_layer`, `merge_down`, `merge_layers`,
`merge_group` and `flatten_image`. Each is one step that cannot be replayed, and each keeps the
picture that `render` gives. `tests/document_merge_test.cpp` checks this bit for bit where
`document.h` promises it, and otherwise within the rounding of 32-bit floats. `flatten_problem`,
`merge_down_problem` and `merge_layers_problem` give the reason for a refusal beforehand, so that a
menu can show it.

- `flatten_adjustment_layer` changes the lowest pixel layer that contributes to the composite below
  the adjustment layer. Layers in between are merged into it and named in the step.
- `merge_down` is refused where the result would depend on what lies below the lower layer.
- `merge_layers` merges a run of layers into the lowest of them. It never takes in what lies below
  the run. So one of the layers has to cover what is below it, all are normal pixel layers, or all
  lie in one unit with its base; anything else is refused, and merging them as a group is the way.
- `merge_group` makes a group one pixel layer that keeps the properties of the group.
- `flatten_image` always works and leaves one layer. Hidden and covered layers are dropped.

A mask that is switched off counts as no mask in all four. The first two work only among the layers
of one group, and for a clipped layer only within its unit; a layer that others are clipped to is
refused by both.

## Targets and applying a process

A process acts on a `Target`: a layer and a part of it, its pixels or its mask. `Document::target`
applies the target rule through `Implementation::default_target`:

1. the mask of the active layer, if it is chosen;
2. otherwise the active layer, if it is a pixel layer;
3. otherwise, for a group or an adjustment layer, the nearest pixel layer below it.

`apply` without a target follows this rule; `apply` with a target acts on that one. A pinned process
window keeps its image, not a layer: it follows the active layer of that image, because a layer kept
by the window would be lost to an undo that removes it.

`Implementation::apply_to_state` runs a step on one target in this order:

1. It checks the size rule, the parameters and the target.
2. It settles the parameters: what a process reads from a catalogue, from other images or from files
   is written into them (`Process::settle`), so that the step can run again without those sources.
   Settled parameters that still read other images, as those of Continuum Subtraction do, are the
   exception: the history keeps the result of the step. The reference model of Gradient Removal, for
   example, becomes text in its parameters.
3. It calls `compute_step`, which only reads the target (`Process::result_for`) and makes a new image, so
   the samples are not copied first. With a selection, the result is mixed with the
   original by the weights of the selection. A process that measures the selection itself, such as
   Gradient Removal with sampling inside or outside, receives it instead, and nothing is mixed.
4. It checks the result: the same number of channels, and values from 0 to 1 for a mask. A value
   outside is refused, not clamped.
5. It records the settled parameters and, if the step is repeatable, a recipe for the history.

A step on a mask leaves the metadata of the document unchanged. The recomputation of a dropped
image calls the same `compute_step`, so both give the same samples.

The other ways to apply a process are:

| Function | What it does |
| --- | --- |
| `apply` with a process that changes the size | Acts on every distinct image of the document once: pixel layers with the parameters, masks and the selection with the parameters that the declaration's `mask_parameters` give. The results must fit together. The selection does not limit it. |
| `apply` with a process that changes only the header | Changes the metadata and leaves the pixels. Edits may remove an astrometric solution as a whole; a change of a part of it is refused, since it would be a wrong solution. |
| `apply` with a process that acts on every layer (`every_layer`) | Works as `apply_to_all_layers`, with or without a target, but is not limited by the selection, and every layer is computed with the metadata from before the step. A mask as the target is refused: named, or chosen with Edit Mask when no target is named. A replay is not refused by Edit Mask, and a recorded step ignores the target of the replay as every step on all layers does. |
| `apply_to_all_layers` | Applies the process to the pixels of every pixel layer, hidden ones included, as one step. Layers that share pixels and metadata are computed once. `all_layers_exclusion` says why a process cannot be used this way. While the mask is chosen, it is refused, except for a process that acts on every layer (`every_layer`): it never means the mask. |
| `apply_keeping_model` | Also keeps what a fitted model took out. With `ModelKept::separate_image` the caller receives it as an image; with `ModelKept::layer` the original stays and the correction becomes an adjustment layer above it, through `Implementation::apply_as_layer`. |
| `select`, `apply_to_selection` | Make or change the selection; see [Selection](#selection). |
| `replay` | Runs a `ProcessSequence`; see [Replay](#replay). |

A correction laid as a layer is clipped to the target, unless the target is the bottom layer and
covers everything by itself. The selection becomes the mask of the new layer, or, where the process
measures it, part of the fit.

## Selection

`Selection` holds an image of weights, the flag `inverted` and the switch `enabled`. `weight` gives
the weight a process sees at a pixel. Inverting flips the flag, so inverting twice gives back exactly
the same selection. A selection that is switched off limits nothing and keeps its weights.

Each change of a selection is a step, because a selection can take real work to build:

- `set_selection` takes an image of weights. `grey_weights` makes weights from the grey of another
  image; they are stored, not linked to it.
- `select` runs a process whose declaration has `makes_selection` on the composite.
- `select_shape` takes a `SelectionShape`: rectangle, ellipse or polygon; a lasso is a polygon.
  `shape_coverage` gives each pixel the share of its square inside the shape.
- `select_similar` takes the pixels whose values lie near that of a seed pixel.
- `apply_to_selection` runs a process on the weights. `feather_selection`, `grow_selection` and
  `shrink_selection` are its named forms.
- `set_selection_enabled`, `invert_selection` and `clear_selection`.

`SelectionCombination` says how a new selection combines with the present one: replace, add, subtract
or intersect. `select` combines through a step of Pixel Math and keeps the uncombined result as an
intermediate image, so that the history can recompute the selection. `select` and `apply_to_selection`
can be replayed. Weights from a shape or from similar pixels are kept with the step, not recomputed.

`selection_mask_image` and `selection_image` give a selection as a grey image without making a step.
`set_layer_mask_from_selection` makes the selection the mask of a layer and clears it in the same
step. `add_adjustment_layer` does so for the new layer if `mask_from_selection` is set and the
selection is switched on; the graphical program and its MCP server always set it.

## Painting and transforms

Each stroke, gradient, fill and transform is one step. Its image is kept with the step, not
recomputed. The selection scales the paint, but does not limit a transform.

- `paint_stroke` paints a `BrushStroke` into pixels or a mask. The weights come from the exact
  distance to the path, so the result does not depend on how densely its points lie. Only tiles of
  64 × 64 pixels within reach of the path are computed.
- `erase_stroke` paints 0 into the mask of a layer and adds a white mask if there is none. On pixels
  it refuses the bottom layer, below which there is only black, and a layer whose mask is off,
  because the stroke would not show.
- `clone_stroke` takes samples moved by a whole number of pixels, without interpolation. Its
  `CloneSource` is the layer itself or the composite up to and including it; layers above are left
  out. The source is read as it was before the stroke. `CloneMode::copy` paints the samples as they
  are, `heal` fits them to the background around the target, and `spot_heal` finds the source itself.
  It works on pixels, not on masks.
- `paint_gradient` and `fill` paint a ramp or one value.
- `transform_layer` moves, scales, turns or flips one layer. A pixel layer takes its mask along; an
  adjustment layer moves only its mask, and a group is refused. Where the moved layer does not reach,
  a mask hides it; the bottom layer is mixed with black there. A plate solution in the header moves
  with the only pixel layer of a document; otherwise its keywords are removed.

The formulas are in the headers of the table above; those of the transform are also in
[Geometric transforms](../methods/geometric-transforms.md#layer-transforms). Except for the eraser,
which acts on the mask, strokes, gradients and fills are refused on the pixels of an adjustment layer
or a group.

## Rendering

`Document::render` builds the composite from the bottom up, starting from black. It skips layers that
do not show, and starts at the topmost visible pixel layer that covers everything below it. If the
composite is the samples of one layer, `render` returns that image without a copy. How the parts of
the stack work together is specified in `document.h` under "Flattening", "Groups" and "Clipping".

`RenderCache` keeps the composite up to each layer that was computed. A `CacheEntry` has a chain as
its key: the content revisions of the layers it is made of, with marks for

- the start and end of a unit,
- a mask that is switched off,
- an adjustment layer computed with its fast variant (`GpuAccuracy::fast`), and
- the revision of the metadata after each adjustment layer whose process declares `reads_metadata`.

A render starts from the highest entry whose chain still fits. A change of one layer therefore
computes nothing below it, and an unchanged document computes nothing. An edit of the header computes
only from the first layer that reads the header upwards; `tests/process_test.cpp` checks that a
process that does not declare `reads_metadata` gives the same samples whatever the header says.

The key does not contain the device. A valid composite is reused whatever device the next render
names, so choosing another device does not change the picture by itself. `CacheEntry::cpu` notes
whether a process in it ran on a device, which flattening needs to know.

A hidden layer keeps its composite as standby while that composite is still valid. The same applies
to a mask that was switched. Showing the layer again then computes only what lies above it.

The cache has a limit, 2 GiB by default (`Document::default_render_cache_limit`). Beyond it,
`Implementation::trim_render_cache` drops composites in this order: those of layers that are gone,
standby ones, the others from the bottom up, and last the input of the active layer and the final
composite. In the graphical program `RenderCacheBudget` (`app/src/render_cache_budget.h`) divides one
budget among the open images.

`last_render_statistics` returns `RenderStatistics`: how many layers were computed, reused and
processed, and how many ran on a device. Consecutive adjustment layers that work pixel by pixel may
be computed together in one pass where the composite between them would not be kept.

## History

A document has one history. `Implementation::steps` holds the steps and `Implementation::states` the
state after each, so there is one state more than there are steps. `current_position` says where the
document stands. A new step after an undo discards the undone steps.

A `HistoryStep` holds:

| Member | Meaning |
| --- | --- |
| `kind` | `StepKind`, what the step did. |
| `description` | A sentence for the user, in English. |
| `target` | The layer or mask it acted on, if there is one. |
| `process` | A `ProcessStep`: identifier, label, settled parameters, and what the step did with the selection, the model or all layers. |
| `replayable` | True for the steps that hold a process. |
| `recorded`, `program` | The time and the version of Starbench. The time comes from the step clock, which tests replace with `set_step_clock`. |
| `comment`, `workflow_step` | A note of the user, and the identifier of the guided step that made it. |
| `visibility` | For a process step, the layers that were hidden and the masks that were off when it ran. |

A `StoredState` holds everything undo and redo restore: the size, the layers, the selection, the
metadata and the active layer. In place of the images it holds records (`HistoryImage`). States share
the records and layers that a step did not change, so a step costs only the images it replaced.

Three choices are not steps, because they are a way of looking at the image:

- **The active layer.** Undo and redo restore it as it was.
- **Showing and hiding a layer or group.** Undo and redo leave it as it is now. A layer that only
  the restored state holds gets the visibility it had last. This gives the same result step by step
  and directly.
- **Switching a mask off and on.** The same rule holds. A step that sets a mask switches it on in
  every state that holds the layer.

`Implementation::visibility_changes` applies the last two in the stored states. The program still
counts them as unsaved changes.

`undo`, `redo` and `move_to` go to a state. `move_to` restores only the target state and does not
touch those between. It can also reach a state behind an unavailable one, where `undo` and `redo`
stop. `can_move_to` and `state_info` tell beforehand what is possible and what it costs.

### Tiers and limits

`HistoryStorage` keeps the images of all documents of the program, unless a document is given its own.
Each image that only histories hold is in one of three tiers:

| Tier | Which images | Limit in `HistorySettings` |
| --- | --- | --- |
| Memory | Those used most recently. | `memory_budget`: a quarter of the physical memory, or 2 GiB if that is unknown. |
| Recomputed | Those with a recipe that take little time to compute again. | `recompute_limit`: 0.5 s of step time, measured when the steps ran. |
| Disk | Those without a recipe, or beyond the recompute limit. | `disk_budget`: 16 GiB, and `disk_reserve`, 1 GiB, stays free. |

To make room for a new file, the storage deletes others: first the files of images that are in
memory anyway, then those of the images used least recently. An image whose file was deleted this
way is recomputed if it has a usable recipe, even beyond the recompute limit, and is otherwise
dropped for good. The same holds for an image that has to leave memory when there is no `directory`
or no room on the disk. Undo and redo stop at a state that holds an image dropped for good.

**Recipes.** A step gets a recipe if running it again gives the same samples bit for bit.
`step_is_repeatable` and `apply_to_state` require that the process is one of the process list,
declares itself `repeatable`, ran on the CPU with the reference, and did not depend on a catalogue, on
other images or on an earlier measurement that its settled parameters do not hold. A step computed on
a GPU device never gets a recipe, also not with tolerance 0, because the hash compares the bits of
NaN too. `tests/document_storage_test.cpp` checks for every process that states recomputed and read
back from disk are bit-identical.

**Checks.** Each image that leaves memory gets a 64-bit hash of its samples, and must match it when
it returns. A file that cannot be read back, or whose samples do not match, is deleted, and the
image is recomputed if it has a usable recipe. If it has none, or the recomputed samples do not
match, undo throws `DocumentError`, the document stays as it was, and the state counts as
unavailable. A recipe is usable while neither its input nor its selection has been dropped for good.
A wrong image is never shown.

**Files.** Each process of the operating system writes raw samples to a directory of its own named
`starbench-history-<unique part>`, next to a lock file that it holds while it runs. A directory that
nobody has locked is left over from a crash and is removed when the storage next uses the folder. A
file is deleted when no state refers to it. If the folder cannot be written, the storage works
without it until its settings are set again. `take_events` reports that and other trouble once each
as a `HistoryEvent`.

**Threads.** A thread of the storage moves images out of memory and writes and deletes files, so a
step does not wait for the disk. It gives way to the foreground while a state is restored and shortly
after, unless the history has been too large for a second or grows by more than a quarter of the
budget; `engine/src/document/history_store.h` gives the reasons. Reading back and recomputing happen
on the thread that calls undo, with progress and cancellation. The tier of an image changes only
under the lock of the store, and that lock is never held while an image is computed, read or written.

The engine has no default directory. The graphical program sets the storage from `HistoryChoice` in
`app/src/settings.h`: whether to use a folder, which one, the memory budget and the disk budget.
Without a stored choice the folder is `history` in the cache folder of the program. The recompute
limit has no setting there. The command line can name a folder for one run, which is not stored.

### Copies

- `copy_of_current_state` makes a document that starts at the current state with no steps.
- Copying a `Document` takes the whole history. The records are shared, so the copy writes nothing
  and adds nothing to the budgets. Either copy may end first; the other keeps its images.
- `reduced_copy` gives a smaller document for quick previews. If the reduction picks the same pixels
  of every image, its render equals that of the original at those pixels, as long as every layer
  above the bottom works pixel by pixel. A layer that measures its input needs the measurement of
  the original for that (`ExecutionContext::measured`; `tests/reduced_preview_test.cpp`). With block
  means the render is not the same.

### Replay

`process_sequence` returns the replayable steps, or a part of them, as a `ProcessSequence`:
identifiers, labels and parameters, with nothing tied to the document. `replay` runs a sequence on a
document. A `ProcessResolver` finds the process for each identifier. All steps are checked before
the first runs, and if one fails, none is kept. Steps recorded for the selection, for all layers or
for the header act on those again. Of the others, without a target, steps that change the size act
on the whole image and the rest on the target of the rule, which is evaluated once at the start.
With a target, a step that changes the size is refused.

## Project files

`save_project` and `read_project` in `engine/include/starbench/project_file.h` write and read a
project; [Project files](../formats/project.md) describes the format. A project holds the
composite, the layers with their masks, the selection, the active layer, the metadata, the settings
of the view and the archive. It does not hold the images of older states or the steps that are
undone when it is saved. Opening a project starts a new history for undo at the saved state.

The history ends with its document. When the program closes an image or quits, it asks about
unsaved changes and about a running step. The step is then cancelled and its result does not reach
the document; see [Steps](gui.md#steps).

`ProjectArchive` is what the document carries along from the file (`Document::archive`):

| Member | Meaning |
| --- | --- |
| `steps` | The steps applied in earlier sessions, for reading and for replay. `Document::applied_steps` returns them with those of this session up to the current position. |
| `snapshots` | A list of `ProjectSnapshot`. |
| `workflow` | The guided workflow as text that the engine does not interpret. |
| `active_variant` | The identifier of the open variant, empty without variants. |

A `ProjectSnapshot` is a named state with its document and composite. `Document::add_snapshot` makes
one from the current state. In a project that was opened with snapshots on demand, a snapshot holds a
`SnapshotSource` instead and `loaded` reads its pixels.

### Variants

A variant is a snapshot that has a `ProjectVariant`: an identifier, the identifier of its parent, a
comment, a small preview and the mark of the main variant. The engine stores and checks this tree.
What happens with it is in the graphical program, in `app/src/image_session_variants.cpp`:

- `branch_variant` starts a variant from the current state, a state of the history or a snapshot.
  The first branch also stores the image as it is at that moment as the main variant "Original",
  also when the branch starts from an earlier state or a snapshot.
- `switch_variant` stores the open variant and opens another.
- `mark_main_variant`, `edit_variant` and `remove_variant` change the tree. The open variant cannot
  be removed. The children of a removed variant move to its parent. If the root is removed, its
  first child takes its place and the other children go under that one. If the main variant is
  removed, the open one becomes the main one.
- `project_document` puts the open edits into the active variant when the project is saved.

While the program runs, `ImageSession` keeps the undo history of the variants that are not open in
memory, with its images in the shared storage. These histories are not saved. The window is
`app/src/variants_dialog.{h,cpp}`.

## How to add to the model

**A kind of step.** Add the value at the end of `StepKind`, because projects store its number,
counted from 0 in the order of declaration. The same holds for `ModelKept` and
`SelectionCombination`. A version that does not know the number of a `StepKind` opens the project as a
flat picture; one that does not know a number of the other two refuses it. See
[Project files](../formats/project.md). For a new `StepKind`, extend

- the reader in `engine/src/io/project_file.cpp`, which names the last value,
- the name for the MCP tools in `app/src/mcp_tools.cpp`, and
- the name for Python in `python/src/document.cpp`.

Write the function so that it makes a new `DocumentState`, checks everything, and calls `record` last.
Give a `PendingRecipe` only if the result can be computed again bit for bit.

**A blend mode.** Add the value to `BlendMode`, its identifier, group and name to the table in
`engine/src/document/layer.cpp`, its formula to `engine/src/document/blending.cpp`, its translated
name to `blend_mode_text` in `app/src/image_session.cpp`, and its explanation to
`app/src/layers_panel.cpp`. The identifier is stored in projects and must stay.

**A property of a layer.** Decide whether it changes the composite. If it does, a change must give a
new content revision (`changed_copy`), or a mark in the chain (`append_link`). Otherwise a stale
composite would be reused.

## Tests

| Subject | Test files |
| --- | --- |
| Structure, steps and target rule | `tests/document_test.cpp`, `tests/document_all_layers_test.cpp`, `tests/document_whole_image_test.cpp`, `tests/document_image_layer_test.cpp` |
| Groups, clipping, merging, blend modes | `tests/document_group_test.cpp`, `tests/document_clip_test.cpp`, `tests/document_merge_test.cpp`, `tests/document_blend_test.cpp` |
| Rendering and its cache | `tests/document_render_test.cpp`, `tests/document_render_visibility_test.cpp`, `tests/document_render_metadata_test.cpp`, `tests/document_adjustment_input_test.cpp`, `tests/document_gpu_test.cpp` |
| Looking without a step | `tests/document_visibility_test.cpp`, `tests/document_mask_switch_test.cpp` |
| History and its storage | `tests/document_history_test.cpp`, `tests/document_storage_test.cpp` |
| Selections | `tests/document_selection_test.cpp`, `tests/selection_shape_test.cpp`, `tests/document_similarity_test.cpp`, `tests/mask_image_test.cpp` |
| Painting and transforms | `tests/document_paint_test.cpp`, `tests/document_clone_test.cpp`, `tests/document_gradient_test.cpp`, `tests/document_transform_test.cpp` |
| Projects and variants | `tests/project_file_test.cpp`, `app/tests/project_open_test.cpp`, `app/tests/saving_losses_test.cpp`, `app/tests/variants_test.cpp` |
| Cache and history in the program | `app/tests/layer_cache_test.cpp`, `app/tests/render_cache_budget_test.cpp`, `app/tests/settings_test.cpp`, `app/tests/copy_history_test.cpp` |

`tests/document_render_test.cpp` compares the composite with a straightforward implementation written
for the test. The cache tests also compare each composite with a render without a cache.
