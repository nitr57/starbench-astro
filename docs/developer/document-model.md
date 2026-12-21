<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Document model

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM docs/architecture.md 9824-9944 -->

- Every image is internally a stack of layers. A plain image is a stack with one layer.
- There is one history per image. Each step records which layer or mask it acted on, or that it
  acted on the whole image.
- "Apply" acts on the active layer. Crop and resample act on the whole image.
- An adjustment layer is an ordinary process computed live on what lies below it. Only processes that
  keep the image size can be adjustment layers.
- Process icons and replay contain process steps only, never brush strokes or structural edits.
- Two separate terms:
  - a **selection** limits where a process acts and may be soft;
  - a **layer mask** controls the visibility of a layer.

The model is built and tested in the engine, which has no user interface. Main memory is
authoritative.

What exists in the engine (`starbench/document.h`, `starbench/layer.h`,
`starbench/process_sequence.h`):

- **Documents** (`Document`) have a width, height and number of channels, which only a whole-image
  step changes (and undo and redo restore), and hold the image's metadata. A document made from
  an `Image` has one pixel layer, named "Image", that takes over the image's samples without
  copying them; `flattened_image` gives back the composite with the metadata. A document always
  has at least one pixel layer.
- **Layers** (`Layer`) have an identifier (`LayerId`) that survives moving, renaming, undo and redo
  and is never given to another layer of the document, a name, a visibility flag, an opacity from
  0 to 1, a blend mode (`BlendMode`) and an optional layer mask. A pixel layer has samples of the
  document's size; an adjustment layer holds a process and a parameter set that passed the
  process's check. Layers are added at a position (a pixel layer also with its blend mode,
  opacity and where its pixels came from, `NewPixelLayer`, in the same step; from an image of
  any size placed centred, `add_image_layer`, which the program offers only for an image of the
  document's size, see Layer from another image), removed, moved,
  duplicated (the copy shares
  the samples), renamed, shown and hidden (not a step, see History below), given a blend mode
  (step kind `set_blend_mode`), and
  masks are set, replaced and removed. A mask is switched off and on again without being removed
  (`set_layer_mask_enabled`, `Layer::mask_enabled`; not a step, see History below): a layer or a
  group whose mask is off is composed exactly as without it, bit for bit, and keeps it to be
  chosen, painted on, processed and transformed. A mask that a step sets, replaces or makes (from
  weights in Merge Down, by the eraser or a transform on a layer without one) is on; a layer
  without a mask reports the switch on and keeps it as the user left it, so a mask that undo or
  redo brings back is as it was left. The eraser refuses a layer whose mask is off, since its
  stroke would not show; on the mask itself it paints as on any mask. Masks and the selection are
  single-channel images of the document's size with values from 0 to 1; NaN and values outside
  that range are refused, never clamped. Inverting the selection flips a flag, so inverting twice
  gives back exactly the selection that was set.
- **Groups** (`LayerKind::group`). A group holds layers; it has a name, a visibility flag, an
  opacity and an optional mask, no pixels, no process and no blend mode of its own. The stack
  stays one list from the bottom: a group's layers (groups among them, with theirs) lie directly
  below the group's own entry, and each layer names the group it is in (`Layer::parent`;
  `Document::children` lists a group's layers). Positions, `layer_at` and `layer_count` count
  groups too. The layers of a group act on what lies below the group exactly as if they were not
  grouped; the group then mixes their result c with what lies below it, b, by
  `b + (c − b) · opacity · mask`, with the same rounding and special values as a layer's mixing.
  A group that is visible with opacity 1 and no mask changes nothing, bit for bit, and costs
  nothing; a hidden group, or one with opacity 0, gives exactly what lies below it, and its
  layers are not computed. A new layer goes into the group of the layer directly below its
  position, so a layer added directly above a group lies beside it. `add_group` adds an empty
  group, `group_layer` puts a layer into a new group at its place, `ungroup` removes a group and
  leaves its layers where it was (its visibility, opacity and mask are dropped, so the picture
  changes unless the group changed nothing), `move_layer(id, group, index)` moves a layer, a
  group with everything in it, into a group at an index among its layers (`move_layer(id,
  index)` moves it within its own group), and removing and duplicating a group take everything
  in it. Each is one step (kinds `add_group`, `group_layer`, `ungroup`, `move_layer`); a layer
  that changes groups gets a new revision, and the render cache keys every group that shows, so
  a cached composite is never taken for another grouping. A group's mask is painted, filled,
  given a gradient, processed and made from the selection like a layer's mask, and the eraser
  adds one to it; its pixels are refused to the brush, the clone stamp, gradients, fills and
  processes, and `transform_layer` refuses a group. With a group active, the target rule acts on
  the next pixel layer below the group's entry: the top pixel layer in the group, or the one
  below the group, as for an active adjustment layer. The clone source "image" (the composite up
  to and including the layer painted on) closes the groups that layer is in, as if the layers
  above it in them were not there. Steps that change the size (crop, resample, rotations) take
  group masks along like layer masks.
- **Clipping** (`Layer::clipped`, `Document::set_layer_clipped`, `clip_base`, `clipped_layers`,
  `clip_problem`). A pixel or adjustment layer can be clipped to the layer below it; its base is
  the nearest layer below it in its group that is not clipped, and a base with the layers clipped
  to it is a unit. A unit computes a content c: it starts as the base's own samples, whatever the
  base's blend mode, opacity and mask (for an adjustment base, c = process(below)); each clipped
  layer that is visible with an opacity above 0 then acts on c from the bottom up as a layer acts
  on what lies below it, with a = opacity × mask value: a pixel layer gives `c + (B(c, s) − c) ·
  a`, an adjustment layer `c + (B(c, process(c)) − c) · a`. The unit then gives what the base
  alone would give with c as its sample: `below + (B(below, c) − below) · a_base`, with the
  base's blend mode, opacity and mask. With the same rounding and special values as every
  mixing, so a unit whose clipped layers are all hidden or at opacity 0 gives exactly what its
  base alone gives, bit for bit, and costs nothing more. A hidden base, or one at opacity 0,
  gives exactly what lies below it, and none of its clipped layers is computed. A group is never
  clipped and never a base; a unit lies within one group. The render cache keeps the content of
  each clipped layer under that layer and the unit's result under its top clipped layer, and the
  chain of revisions marks where a unit starts and where it ends, so a cached composite is never
  taken for the same layers unclipped, nor the content up to a clipped layer for the unit's
  result when the clipped layers above it are hidden and it becomes the top. Rules of the
  edits: clipping refuses a group, the bottom layer of the stack or of a group, and a layer
  directly above a group, with the reason (`clip_problem`).
  `set_layer_clipped` is one step (kinds `clip_layer`, "Clip the layer 'Curves' to 'Stars'",
  and `release_layer`, "Release the layer 'Curves' from 'Stars'"); a released layer in the
  middle of a unit becomes the base of the clipped layers above it. New layers are not clipped
  unless asked (`NewPixelLayer::clipped`, the `clipped` argument of `add_adjustment_layer`),
  which the description says (", clipped to 'Stars'"); a new layer that is not clipped, put into
  a unit, becomes the base of the clipped layers above it. Every step that changes the stack
  keeps the flag and applies one rule in the same step: a clipped layer with nothing but a group,
  or nothing at all, below it in its group is released. So removing or moving a base leaves its
  clipped layers clipped to the next layer below them, or released; a clipped layer moved
  elsewhere clips to what lies below it there. Duplicating a clipped layer puts the copy directly
  above it, clipped to the same base; duplicating a base copies the whole unit above it ("Duplicate
  the layer 'Stars' and the layers clipped to it"), the base's copy becoming active. Group Layer
  on a base takes its unit into the new group; on a clipped layer it releases that layer and the
  clipped layers above it, since a group then lies below them. The target rule, the clone source
  "image", painting, transforms, size-changing steps and replay treat clipped layers as any other
  layer.
- **Flattening** (`Document::render`) builds the composite from the bottom up, starting from black.
  Each layer's blend mode combines the sample below, b, with the layer's sample s (for an
  adjustment layer s = process(below), the process applied to the whole composite below it) into
  the blended sample B(b, s); with a = opacity × mask value the layer gives
  `below + (B(below, s) - below) * a`. In the normal mode, which new layers have, B(b, s) = s: a
  pixel layer gives `below + (layer - below) * a` and an adjustment layer
  `below + (process(below) - below) * a`. a = 0 gives exactly the sample below and a = 1 exactly
  the blended sample, bit for bit, also for NaN and infinities. In between, finite samples are
  mixed in double precision and rounded once, so the result lies between the two; NaN and
  infinities are decided without arithmetic (NaN wins, an infinity wins over a finite sample,
  opposite infinities give NaN). Invisible layers are skipped, and nothing below the topmost
  visible, fully opaque pixel layer in the normal mode without a mask is computed. When the
  composite is one layer's own samples, render hands them out without a copy.

<!-- MOVED FROM docs/architecture.md 10023-10171 -->

- **Merging layers** (`flatten_adjustment_layer`, `merge_down`, `flatten_image`, with
  `flatten_problem`, `flatten_target` and `merge_down_problem` saying beforehand why one would be
  refused). Each puts what layers do into pixels as one step that is not replayable and keeps the
  picture: `render` gives the same composite before and after, bit for bit where the header says so,
  otherwise within the rounding of 32-bit floats. "The pixels" of an adjustment layer are the lowest
  layer contributing to the composite below it: the topmost visible pixel layer below that covers
  everything below itself (normal mode, opacity 1, no mask). If it is the only contributor,
  flattening changes only that layer, to exactly what render computed for it (with the mask as the
  weights); otherwise it receives the composite up to and including the adjustment layer, and the
  layers between (named in the step's description) are merged into it. Merge Down is exact where the
  lower layer covers everything below it (an adjustment layer above it is then flattened into it);
  two normal pixel layers otherwise give the "over" result with the weight w = a + b − ab as mask or
  opacity; everything else (other blend modes over a layer that does not cover, an adjustment layer
  over such a layer, a hidden layer on either side, an adjustment layer below) is refused with a
  message that says why. A mask that is switched off counts as no mask in all of this, so nothing
  is refused for it and the picture stays what render shows: a step that keeps a layer's
  properties (flattening into that layer alone, Merge Down within a unit, Merge Group) keeps its
  mask with the switch off, and one that gives the receiving layer a mask from the weights, or
  none, drops a mask that was off (Flatten Image too, also of a single layer, which is then a step
  that removes the mask). Flatten Image leaves one pixel layer holding the composite, with the
  identifier and name of the lowest visible pixel layer; hidden layers, layers with opacity 0 and
  layers covered by others are dropped, and so are groups (a layer in a hidden group counts as
  hidden). Flattening an adjustment layer and Merge Down stay within the layer's group: a group that
  shows between an adjustment layer and its pixels, the bottom layer of a group, a group as either
  layer of Merge Down and an adjustment layer in a group whose layers below it do not cover what
  lies below the group are refused with the reason. Merge Group (`merge_group`, step kind
  `merge_group`) makes a group one pixel layer that holds the composite of the stack up to and
  including the group's layers (where they do not cover what lies below the group, that lies in its
  pixels as well), with the group's identifier, name, place, visibility, opacity and mask, so the
  picture stays exactly the same. With clipping, a unit counts as one contributor (a hidden base
  brings none of its clipped layers). A clipped layer merges down, or a clipped adjustment layer
  flattens, only inside its unit, into the layer directly below it there that shows: where that
  is the pixel base, or a clipped pixel layer that is normal, opaque and without mask, it gets
  exactly what the unit made at that point, bit for bit, and keeps its blend mode, opacity, mask
  and clipping; two other clipped normal pixel layers give the "over" result and stay clipped.
  Refused with the reason: a layer that has layers clipped to it (merged or flattened, it would
  leave them without their base), a layer that is not clipped onto a clipped one, a clipped
  adjustment layer over a layer that lets the rest of its unit show through, and a clipped
  layer into an adjustment layer. Flatten Image always works and leaves one layer that is not
  clipped. The layer receiving the pixels keeps its identifier and name and
  becomes active. The composites come from a copy of the render cache, so the document's own cache
  is unchanged by them; the new pixels are history images of their own, except that a single listed
  process in the normal mode at opacity 1 flattened on the CPU is recomputed like a process step.
  Such a layer is flattened on the CPU also when a device is given, if the process gives the same
  samples there (no GPU implementation, or tolerance 0); a process with a tolerance above 0 is
  flattened from the device's composite when a device is given or when the cached composite of
  the layer came from one, and those pixels are kept, not recomputed. Either way the picture
  does not change.
- **Input of an adjustment layer** (`Document::adjustment_input`, `adjustment_input_key`,
  `engine/src/document/render.cpp`). What the render hands the layer's process: the composite
  below it, through the groups it is in, or in a unit the base's samples or what the base and
  the clipped layers below it made of them, as if the layer, its groups and its base took part,
  and without the layers above it. It is rendered from a copy of the render cache up to the
  level below the layer, so a cached composite is taken as it is (bit for bit what the render
  handed the process) and the document is unchanged. The key is the cache's chain of that
  composite: it says without computing whether the input changed, so a change of the layer's
  own parameters, visibility or opacity, or of a layer above it, keeps it. A process window
  bound to the layer measures this input (`app/src/layer_input.h`).
- **Editing runs.** `set_adjustment_parameters` with `ParameterEdit::continue_step` continues
  the last step instead of adding one when that step changed the parameters of the same layer
  and nothing was undone after it, so that an editing run in the layer's window is one step.
  Back at the parameters from before the run, the step is removed. No image is involved, so the
  history storage is untouched.
- **Render cache.** The composite up to each visible layer is kept, keyed by the content revisions
  of the layers it depends on. Renaming a layer, changing its visibility or switching its mask
  changes its history revision and keeps its content revision. Every layer in a key takes part, so
  its visibility is fixed by the key. A render starts from the highest cached composite that is
  still valid, so a change of the parameters, opacity, blend mode, visibility or mask of one layer
  computes nothing below that layer, and an unchanged document renders without computing anything or
  allocating an image. The composite of a layer that does not take part (hidden, in a hidden group,
  or clipped to a hidden base) is kept as standby while it equals what the layer would have if it,
  its groups and its base were shown now; so showing a layer again computes nothing of it, and only
  the layers above it are computed again. A change of that layer or of anything below it drops the
  standby composite before anything is computed, as every composite that became invalid is dropped
  before the new ones are made. Switching a mask off or on keeps the content revision too, and the
  key of a layer whose mask is off carries a mark for it, so a composite is never taken for the
  other switch; the composite of the switch left is kept as standby while nothing below the layer
  changed, so switching back and forth computes only the layers above it, as showing and hiding
  does. The standby composites go first when the cache is over its limit. Opacity is part of the
  layer: opacity 0 and back computes the layer again. The metadata has a revision too, taken from
  the same counter whenever a recorded state has other metadata than the state before it (undo and
  redo restore it with the metadata). It follows, in the key, every adjustment layer whose process
  declares `reads_metadata`, so a header edit (`set_metadata`, Image Header, a plate solution)
  computes those layers and everything above them again and drops their standby composites, while
  pixel layers and the processes that do not read the header keep theirs: a header edit costs
  nothing in a stack of stretches and curves. A revision in the key of every adjustment layer would
  have been simpler, but would compute the whole stack again after any header edit, although none of
  the processes of the list that can be adjustment layers reads the header; `tests/process_test.cpp`
  checks that every such process that does not declare it gives the same samples whatever the header
  says. A selection made in a replay after a header step renders the replayed state afresh rather
  than taking the document's composite. The selection, the history and the other open images never
  reach an adjustment layer's process (processes that read other images or ask the catalogue cannot
  be adjustment layers), and the layer's mask is part of its content revision. The cache holds at
  most one image per layer. It has a limit (2 GiB unless set otherwise); beyond it, composites are
  dropped in this order: those of layers that left the document, the standby composites, then the
  others from the bottom up, the input of the active layer and the final composite last. The program
  sets the limits of the open images from one budget (Edit › Settings › History › Layer Composites,
  `render_cache_budget.h`). The key holds no device: a composite that is still valid is reused
  whatever device the next render names, so choosing another device changes no picture by itself; a
  layer is computed on the new device only when the content of it or of a layer below it changes,
  or when its composite was dropped from the cache. Each entry notes whether a process in it ran on
  a device, which flattening reads (above).
  `RenderStatistics` counts the adjustment layers a render processed and how many of them ran on the
  device.
- **Applying a process** (`Document::apply`) acts on the target of the rule below, or on an explicit
  target: the pixels of a pixel layer or a mask. The process runs through `Process::apply`, on the
  CPU or a GPU device, on a copy of the target, because the original stays for undo. With a
  selection, the result is mixed with the original by the selection's weights, with the same
  exactness rule; the selection limits processes on masks as well. A failed or cancelled step
  leaves the document, its history and its render cache as they were.
- **Whole-image steps.** A process that changes the image size (crop, rotate, resample) is never
  applied to a single target; `apply` without a target applies it to every distinct image of the
  document: the
  pixels of every pixel layer, every mask and the selection, each once even if layers share it;
  masks and the selection with the parameters the declaration's `mask_parameters` change (the
  geometric processes fill new parts of them with 0, whatever fill the pixels get).
  The selection does not limit it and keeps its inversion; adjustment layers stay and work on the
  composite of the new size. The results must fit together (pixel layers of one size, masks and
  the selection single-channel with that size and values from 0 to 1), otherwise the step is
  refused with `DocumentError`. It is one step of kind `whole_image_process`, without a target,
  replayable; the new size and the metadata of the bottom pixel layer's result become the
  document's.
- **History.** Every change is a step with a description, its kind and its target; process steps
  also hold the process identifier and the parameters and can be replayed. Each step also holds the
  moment it was recorded (`HistoryStep::recorded`), from the document's step clock: the system
  clock unless the caller sets another (`Document::set_step_clock`, which the tests use for fixed
  times); copies take the clock along, all steps of one call share one moment, and a step that an
  editing run continues keeps the moment it began. The temporary history files hold only images.
  An [XISF project](../formats/project.md) stores the applied steps and their recorded times in
  the archive. Reopening starts a new undo history at the saved state. Each live step keeps the
  state after it, including the document's size, but the states share every layer and image that
  the step did not change, so a step costs only the images it replaced (a whole-image step
  replaces them all). Changes of the selection are steps (below). Choosing the active layer is not a
  step, but undo and redo restore it as it was. Showing and hiding a layer or a group is not a step
  either: toggling the eye to compare is looking, and it must neither fill the history nor discard
  the steps that can be redone, as a new step after an undo would. It changes the current state and
  its stored form in place, and undo, redo and moves leave it as it is: a layer that the state left
  and the state reached both hold keeps its visibility, and a layer that only the state reached
  holds has the visibility it had when the document last held it, which the stored states all
  agree on, so the direct way to a state and the way step by step give the same. Everything else
  undo and redo restore stays exact in every tier of the storage, and rendering, flattening,
  merging and saving read the current visibility. Switching a mask off and on follows the same
  rules (its switch is part of what this paragraph calls visibility), with one addition: a step
  that sets, replaces or makes a mask switches it on in every state that holds the layer, as
  Flatten Image shows the layer it keeps, and a layer without a mask keeps its switch for a mask
  that a state it reaches has, so undoing the removal of a mask that was off gives it back off.
  The program counts a switched mask as a change of the image that is not saved yet, as it does a
  hidden layer. The steps always stay readable and replayable;
  only how far undo and redo reach depends on where the images of the states are kept.

<!-- MOVED FROM docs/architecture.md 10243-10440 -->

- **Selection shapes** (`starbench/selection_shape.h`). `select_shape` makes the selection from a
  `SelectionShape` (rectangle, ellipse, polygon, or the freehand lasso as a polygon of its
  points) in image pixels as doubles, pixel (i, j) being the square from (i, j) to
  (i + 1, j + 1). `shape_coverage` gives each pixel the fraction of its square inside the shape:
  exact for an axis-aligned rectangle, exact along x and sampled on 16 lines per row along y
  for the others (scan-line fill with the non-zero winding rule, so self-crossing lassos work).
  Rectangles and ellipses turn clockwise about their centre. Quarter turns retain exact
  rectangle coverage. For other angles the four rotated corners define a polygon. Horizontal
  chords of an ellipse come from its rotated equation. Parts outside the image are left out.
  An optional feather blurs
  the coverage (`gaussian_blur`, radius 0.3 to 5000); the result combines with the selection by
  `SelectionCombination` exactly as `select` does. Step kind `set_selection`, described as
  "Rectangle selection", "Add an ellipse to the selection", "Intersect the selection with a
  polygon (feather 2 px)" and so on; the weights are kept with the step like those of
  `set_selection`, not recomputed. A 6000 × 4000 image takes about 20 to 40 ms for a shape and
  about 80 ms with a feather (`tests/selection_shape_test.cpp`).
- **Brush strokes** (`starbench/brush.h`, `src/document/brush.cpp`). `Document::paint_stroke`
  paints a `BrushStroke` (a path of points in image pixels and a `Brush`: diameter, hardness,
  opacity, flow) with a value per channel into a layer's pixels, or a grey into its mask;
  `Document::erase_stroke` paints 0 into the target mask, or into the layer's mask, added as
  white in the same step if the layer has none. The bottom layer's pixels cannot be erased (a
  document has no transparency, only the black the composite starts from), nor can the pixels of
  an adjustment layer be painted. The weight of a pixel is opacity × footprint × build-up: the
  footprint is the brush's round profile (1 inside hardness × radius, a smoothstep out to the
  radius, at least one pixel wide for anti-aliasing) at the exact distance from the pixel to the
  path, and the build-up 1 − (1 − flow)^(E / c) grows with the exposure E, the integral along the
  path of a parabolic kernel, computed in closed form per segment. So a stroke never covers more
  than its opacity however often it crosses itself, does not depend on how densely the points
  lie (no dab spacing), and is the same for any number of threads. The formulas and their
  sources are in the header. The selection's weights scale the paint. Only the tiles of 64 × 64
  pixels within reach of the path are computed; a stroke across a 6000 × 4000 image takes about
  20 ms, one of 500 pixels with a low flow about 0.14 s (`tests/document_paint_test.cpp`). One
  stroke is one step of kind `paint` ("Brush stroke on 'Stars'", "Eraser stroke on the mask of
  'Stars'"); its image is kept with the step, not recomputed.
- **Clone strokes** (same files). `Document::clone_stroke` paints with the same weights as a
  brush stroke, but at pixel p it mixes in the source's samples at p + offset, a `PixelOffset`
  of whole pixels (at most 10^9 either way): no interpolation, so the noise of the copied pixels
  stays as it is, and a hard stroke at opacity 1 copies them exactly. Where p + offset lies
  outside the image nothing is painted. The source is read as it was before the stroke, so a
  stroke never takes what it has just painted. `CloneSource::layer` takes the target layer's own
  pixels; `CloneSource::image` the composite of the layers from the bottom up to and including
  the target. Layers above are left out, since they act on the target's result and would apply
  twice; the target is included so that a retouch layer can take from its own earlier strokes.
  Only pixel layers are cloned on, not masks. Steps are of kind `paint` ("Clone stroke on
  'Retouch' from the image, offset (12, -40)"). A stroke across a 6000 × 4000 image takes about
  20 ms, one that needs the composite rendered about 0.13 s (`tests/document_clone_test.cpp`).
- **Gradients and fills** (`starbench/gradient.h`, `src/document/gradient.cpp`).
  `Document::paint_gradient` paints a `Gradient` (linear or radial, from a start to an end point
  in image pixels, optionally smoothstep, with an opacity) from one value per channel to
  another into a layer's pixels, or from one grey to another into its mask; `Document::fill`
  paints one value. Each pixel is evaluated at its centre in double precision: t is the
  projection onto the line from start to end (linear) or the distance from the start over the
  radius (radial), clamped to 0 to 1, so the gradient keeps its end values beyond the ends; the
  value is rounded once and mixed in by the mixing rule with opacity × the selection's weight.
  The formulas and their sources (the axial and radial shadings of the PDF specification, and
  smoothstep) are in the header. Steps of kind `gradient` ("Linear gradient on the mask of
  'Curves'") and `fill` ("Fill 'Stars'"), refused like brush strokes on the pixels of an
  adjustment layer; a gradient or fill that the selection excludes everywhere records nothing. A
  6000 × 4000 colour image takes about 25 ms for either (`tests/document_gradient_test.cpp`).
- **Transforms of layers** (`starbench/layer_transform.h`, `src/document/layer_transform.cpp`).
  `Document::transform_layer` moves, scales, rotates or flips one layer as one step of kind
  `transform_layer` ("Move the layer 'Stars' by (12, -40)", "Transform the layer 'Stars' (scale
  50 %, rotation 12.5°, moved by (3.5, 0))"); the document keeps its size and the selection does
  not limit it. A point q of the layer lands at T(q) = c + R(a) S (q − c) + d: scaled by S =
  diag(sx, sy) (negative flips), rotated by a degrees clockwise as shown, both about the pivot c
  (by default the centre of the image, moved to a pixel corner for odd quarter turns of an image
  whose width and height differ by an odd number, so that those stay exact), then moved by d.
  Each new pixel centre p is mapped back, q = T⁻¹(p), and resampled from the old samples with
  nearest neighbour, bilinear, bicubic (Keys 1981, a = −1/2) or Lanczos-3 (Duchon 1979,
  Turkowski 1990), separably along the layer's axes, with clamp-to-edge, in double precision and
  rounded once; when scaling down, the kernels are widened by 1/|s| so that they average over the
  pixel's footprint (Heckbert 1989). Bicubic and Lanczos-3 are clamped to the range of the
  samples with non-zero weight, so there is no ringing around stars, and the light the clamp
  changes is given back to the pixels near by, as in registration (Resampling, above), so that
  stars keep their light (without registration's ringing limit); a mask is limited plainly. The
  bottom layer without a mask, mixed with black by its coverage, gives the light back by the
  coverage too, so that it keeps the coverage-weighted sum of the unclamped kernel.
  Whole-pixel moves, flips and
  quarter turns copy the samples bit for bit. A pixel layer moves its pixels and mask together,
  an adjustment layer only its mask (one without a mask is refused). Where the moved frame covers
  a pixel only partly or not at all, a layer above the bottom one gets that coverage in its mask
  (a mask is added if needed), and the bottom layer, which has no transparency, is multiplied by
  it (black outside). Results do not depend on the number of threads. A 6000 × 4000 colour layer
  takes about 0.02 s for a whole-pixel move or a flip, 0.1 s for a bilinear sub-pixel move and
  0.2 to 0.5 s for a rotation with scaling (`tests/document_transform_test.cpp`).
- **Selections by similarity** (`starbench/similarity.h`, `src/document/similarity.cpp`).
  `Document::select_similar` selects the pixels of the composite whose values lie within a
  tolerance of a seed pixel, measured as shown through the automatic display stretch or as
  sample values; the distance is |Δ| for grey and the root mean square over red, green and blue
  for colour; a softness lets the weight fall off by a smoothstep. The values are compared after
  a Gaussian smoothing of `smoothing` pixels (default 2, 0 for none) with the filter of
  `gaussian_blur` (`multiscale/plane_filters.h`, mirror borders, pixels without a value left out
  by normalised convolution), so that the selection follows structures rather than the noise of
  single pixels; the header records the measurements behind the default. Contiguous selections
  keep the 4-connected region of the seed, found by a scanline seed fill with an explicit stack of
  runs (Smith 1979, Heckbert 1990, cited in the header), so no recursion; every pixel is pushed
  at most once. The result is feathered and combined as the selection shapes are (step kind
  `set_selection`, "Add similar to (120, 85) to the selection (tolerance 0.1, smoothing 2
  px)"). A 6000 × 4000 image takes about 0.1 to 0.16 s as shown and 0.01 to 0.06 s on sample
  values without smoothing, about 0.25 s with the default smoothing
  (`tests/document_similarity_test.cpp`).
- **History storage** (`starbench/history.h`). The images of the states live in a
  `HistoryStorage`, one for all documents of the process unless a document is given its own (as
  tests do). It has one memory budget for all of them (a quarter of the physical memory unless set
  otherwise), and each image that only histories hold moves between three tiers on its own:
  1. *Memory*: the images used most recently; undo and redo take them as they are.
  2. *Recomputed*: an image that a process of the process list made on the CPU is dropped and
     made again from the nearest kept image when undo or redo needs it. CPU results do not depend
     on the number of threads (tested for every process), so this gives the same samples, bit for
     bit. Every image keeps its own size, and each image of a whole-image step is recomputed from
     the image it was made from. An image is dropped only if recomputing it, and every dropped
     image whose recomputation passes through it, takes at most the recompute limit (0.5 s unless
     set otherwise) of the step time measured when the steps ran; otherwise it is kept as a
     checkpoint.
     Recomputation runs on the CPU, so the rule for devices is that only what the CPU computed
     gets a recipe: a step on a device is never recomputed, not even with tolerance 0, whose
     results may differ from the CPU's in the bits of NaN, which the hash compares. Rendering
     adjustment layers records nothing in the history, so it runs on any device; where layers
     become pixels, merging and flattening keep that rule (above). Moving in the history renders
     the restored state on the chosen device; only the recomputation is bound to the CPU.
  3. *Disk*: images that cannot or should not be recomputed (steps on a GPU device, which agree
     with the CPU only within a tolerance; images from outside, such as the opened image; images
     beyond the recompute limit) are written raw to a directory of the process inside the
     history directory, and read back when needed. The engine has no default directory; without
     one, such images are dropped for good, the oldest first, and undo stops there. The files take
     at most the disk budget (16 GiB unless set otherwise) and leave 1 GiB free; beyond that the
     files used least recently are deleted. A file is written only after the files deleted to
     make room for it are gone and the free space, found out again, holds it, so the files never
     go beyond the budget or into the reserve while one is written; room is made in full or not
     at all. Two limits: where the free space cannot be found out, only the budget limits the
     files, and a write fails if the disk is full; and where a file chosen to make room cannot
     be deleted, the files deleted with it stay deleted although the new one is not written. A
     file counts against the budget until its deletion succeeded; one that cannot be deleted is
     tried again whenever room is needed, when the settings change and when the storage ends. A
     failed write in a folder that the settings left meanwhile does not switch off the folder in
     use. A file is deleted as soon as no state refers to it.
     The directory of a process is named `starbench-history-<unique part>` and has a lock file
     that the process holds while it runs; directories whose lock nobody holds are left over from
     a crash and are removed when a storage next uses the history directory.

  Every image that leaves memory gets a 64-bit hash of its samples; an image read back or
  recomputed must match it. A file that is gone, of another size or with other samples, or a
  recomputation that differs, makes the undo throw `DocumentError` and leaves the document
  exactly as it was; such a state is never shown. If the directory cannot be written, the storage
  works as without one until its settings are set again and reports this once as a
  `HistoryEvent`; an image for which there is no room, and a file that cannot be deleted, are
  reported as well (`disk_problem`), while the storage goes on using the directory. An image that
  something outside the history holds counts against the memory budget once it is released; the
  storage's thread looks for that every second while it would matter. Moving images out of
  memory, writing and deleting happen on a thread of the storage, so applying a step does not
  wait for the disk; that thread yields to the foreground:
  it starts no hashing, writing or releasing while a restore runs or shortly after a state was
  restored, used or added, unless the history has been above its memory budget for a second or
  has grown by more than a quarter of the budget since (`history_store.h`). Reading back and
  recomputing happen on the thread that undoes, with progress and cancellation.
  `Document::state_info` tells for each state whether it is in memory, on disk, recomputed (and the step time measured when those
  steps ran) or unavailable, and `HistoryStorage::usage` the memory and disk in use; both are
  cheap and never touch the disk.
- **Moves.** `Document::move_to(position)` goes to any state of the history directly: it restores
  only the target state, with exactly the samples that repeated undo or redo give, and never
  touches the states between (their images stay where they are). Its cost is the cost of the
  target state that `state_info` reports. Like undo and redo it polls for cancellation, reports
  progress, throws `DocumentError` for a state that cannot be restored (and `ProcessCancelled`
  when cancelled) and then leaves the document exactly as it was. `Document::can_move_to` says
  whether a state can be reached: the current one, and every state that is not unavailable, also
  behind one that is; stepwise undo and redo stop at the first unavailable state.
- **Copies.** `Document::copy_of_current_state` makes a document that starts from the current
  state with a history of its own: no steps, the copied state as its first. It shares the images
  of that state, its cached render and the history storage, so that it costs no samples; the two
  documents change independently from then on. Copying a `Document` takes the whole history
  instead: the steps, the position and the stored states, whose records (images, recipes and
  files) are shared, not copied. It costs the bookkeeping of the states and steps, writes and
  hashes nothing, and adds nothing to the memory or disk budget; each record keeps its tier,
  which moves for both documents at once. Neither document's end deletes a file the other
  still refers to, also after the other dropped the steps it undid or was destroyed; the
  budgets still apply to the shared records as to any: a file that the disk budget deletes
  to make room (the one used least recently) is gone for both, as it would be for one
  document, and a state that needs it cannot be restored in either. A new step of either makes
  records of its own, as any step does (`tests/document_storage_test.cpp`).
- **Replay.** The replayable steps of a history, or of a part of it, form a `ProcessSequence`:
  process identifiers, labels and parameter values, nothing tied to a document, so that it can be
  written to a file. Applied to another document or layer, a sequence is all or nothing: every
  step is checked before the first runs, and if one fails, none of them is kept. Replayed without
  a target, steps that change the size act on the whole image and the others on the target of
  the rule; with an explicit target, a step that changes the size is refused.
- **Threads.** A document is used by one thread at a time; rendering, applying, undo and redo use
  the threads of the execution context. Images that the document hands out are immutable and may
  be read from any thread. Copies of a document share only such images and may be used on
  different threads without any lock of the caller, also while the history storage moves their
  images between its tiers: the storage changes and reads the tier of each image only under its
  own lock, never holds it while an image is computed, written or read, and deletes a file only
  when no state refers to it and no thread reads it (see `starbench/document.h`).

Measured on a 6224 × 4168 RGB image (311 MB) with 64 threads: a document made from the image and
its first render take no measurable time and copy nothing; an `auto_stretch` adjustment layer
renders in 0.13 s and holds one more image in the cache; applying `midtone_stretch` takes 0.06 s
and leaves the original in the history; undo and redo of states in memory take no measurable
time.

## Selection steps

<!-- MOVED FROM docs/architecture.md 10187-10213 -->

- **Selection steps.** Besides setting a selection from weights (`set_selection`, such as the
  grey of another image through `grey_weights`, stored and not linked to it), inverting it and
  clearing it, a document makes and changes its selection with processes:
  - `select` runs a process that makes a selection (`ProcessDeclaration::makes_selection`; its
    result is single-channel with weights from 0 to 1: `star_selection`, `brightness_selection`)
    on the composite and combines the result r with the selection's samples s by
    `SelectionCombination`: replace (r), add (s + (1 - s) r), subtract (s (1 - r)) or intersect
    (s r), each through the mixing rule, also for an inverted selection. Step kind
    `select_by_process`, described as "Select with <label>", "Add <label> to the selection" and
    so on.
  - `selection_mask_image(process, ...)` gives the selection the process would make, as replace
    makes it, as a grey image with the document's header, without a step and without touching
    the selection there is; `selection_image()` gives the selection as it acts (inverted, switched
    off). Both are the engine's `starbench/mask_image.h`, which the program's mask images use.
  - `apply_to_selection` runs a process on the selection's weights; `feather_selection`
    (`gaussian_blur`), `grow_selection` and `shrink_selection` (local maximum and minimum of
    `morphological_filter` over a disk) are its named forms. Step kind `process_on_selection`,
    described in the words of the operation ("Feather the selection (radius 3 px)").
  - `set_selection_enabled` switches the selection off (processes act everywhere, the weights
    stay) and on again; step kind `switch_selection`.

  All of them are replayable (`ProcessStep::selection_combination`, `on_selection`), and the
  history recomputes their images like any process result, so they go through the three tiers
  below like other steps (tested for memory, recomputation and disk in
  `tests/document_selection_test.cpp`). Both generators are plain processes too: on the command
  line and in Python their result is the weights as a single-channel image; a Python
  `Document.select` makes the selection of a document from them, as the program does.

## Sources

<!-- MOVED FROM docs/architecture.md 10173-10186 segments 1, 3, 5, 7, 9 -->

  Sources for switching a mask, read 2026-12-12; no code was taken: GIMP (GPL-3.0-or-later),
  "Disable Layer Masks", https://docs.gimp.org/3.2/en/gimp-layer-mask-disable.html. Pleiades Astrophoto, "Using Masks in PixInsight",
  https://www.pixinsight.com/doc/legacy/LE/15_masks/using_masks/using_masks.html. Siril
  (GPL-3.0-or-later), "Image Masks",
  https://siril.readthedocs.io/en/latest/processing/masks.html; Seti Astro
  Suite Pro (GPL-3.0), src/setiastro/saspro/layers_dock.py and
  src/setiastro/saspro/gui/mixins/mask_mixin.py, https://github.com/setiastro/setiastrosuitepro.
