<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Project files

A Starbench project stores one image with its layers, masks and their switches, groups, clipping,
blend modes, opacities, visibility, names, adjustment settings, active layer, selection and
display stretch. It also keeps applied steps, comments, named snapshots, variants and the
image's workflow. File › Save As writes one when "XISF with layers (Starbench project)" is chosen. The
program proposes it for an image with more than a picture can hold, and for an image opened from
a project. File › Open reads it back with its layers. Python has `read_project` and `save_project`.
[Opening and saving](../user/opening-and-saving.md) is the page for using them.

File › Save writes an open Starbench project directly. For a new image or a picture opened
from disk, Save first opens Save As so the original can be kept. After a successful save, Save
uses that file and sample format until the image is closed or saved under another name.
Saving a picture still asks before flattening layers or omitting project data.
If the file has changed since opening or saving, Save offers to keep both versions with
Save As. Save As asks about replacement after choosing the final extension. Starbench checks
the identity, size and timestamps of an existing destination again just before replacing it.
If there was no file when the name was chosen, the save requires exclusive creation.
The check and replacement of an existing file are separate file system operations. Another
application could still change the destination between them.

A project is one monolithic XISF file ([S1], section 9.2) with the
extension `.xisf`. The core `Image` element holds the composite as a 32-bit floating-point
image. Compatible XISF readers can open it without interpreting the separate `sb:Project`
element in Starbench's XML namespace (section 7 of the specification). If the composite is
compressed, the reader must also support Zstandard with byte shuffling (`zstd+sh`).

Saving in another program may discard the project element and its layers. The file's
description warns about this. If the project element survives, Starbench uses the stored
hash to detect a changed composite when it reopens the file.

**What a project does not hold:** the steps undone at the moment of saving, the images of earlier states, and
the undo and redo of other variants. After reopening, undo starts at the saved state.

## Layout

```xml
<?xml version="1.0" encoding="UTF-8"?>
<xisf version="1.0" xmlns="(the XISF namespace)" …
      xmlns:sb="urn:x-starbench:project">
  <Image id="composite" geometry="6000:4000:3" sampleFormat="Float32" bounds="0:1"
         colorSpace="RGB" location="attachment:8192:288000000">
    <FITSKeyword name="OBJECT" value="'M 42'" comment=""/>
    <DisplayFunction m="…" s="…" h="…" l="…" r="…"/>
    <ICCProfile location="attachment:288010240:3144"/>
  </Image>
  <sb:Project format="1.1" reader="1.1" program="0.1.21" active="7" next-layer="8"
              composite-hash="xxh64:9f3c51d0a2b4c6e8">
    <sb:View stretch="on" choice="automatic" together="true"/>
    <sb:Step kind="0" text="Curves" program="0.1.21" ms="1797609600000" layer="1"
             process="curves" label="Curves" model="0">
      <sb:Value id="interpolation" type="text" value="monotone"/>
    </sb:Step>
    <sb:Selection inverted="false" enabled="true" geometry="6000:4000:1" sampleFormat="Float32"
                  location="attachment:…:…" compression="zstd+sh:96000000:4" subblocks="…"/>
    <sb:Layer kind="pixel" id="1" name="Image" visible="true" opacity="1" blend="normal">
      <sb:Pixels geometry="6000:4000:3" sampleFormat="Float32" location="attachment:…:…"
                 compression="zstd+sh:288000000:4" subblocks="11800000,16777216:…"/>
    </sb:Layer>
    <sb:Group id="5" name="Stars" visible="true" opacity="0.8" mask-enabled="true">
      <sb:Mask geometry="6000:4000:1" sampleFormat="Float32" location="…" compression="…"
               subblocks="…"/>
      <sb:Layer kind="pixel" id="6" name="Star layer" visible="true" opacity="1" blend="screen">
        <sb:Pixels … />
      </sb:Layer>
      <sb:Layer kind="adjustment" id="7" name="Curves" visible="true" opacity="0.65"
                blend="normal" clipped="true" process="curves">
        <sb:Parameter id="interpolation" value="monotone"/>
        <sb:Parameter id="…" value="0,0; 0.25,0.31; 1,1"/>
      </sb:Layer>
    </sb:Group>
  </sb:Project>
  <Metadata>
    <Property id="XISF:CreationTime" type="TimePoint" value="2026-12-18T16:00:00Z"/>
    <Property id="XISF:CreatorApplication" type="String">Starbench 0.1.21</Property>
    <Property id="XISF:Description" type="String">Starbench project. …</Property>
  </Metadata>
</xisf>
```

The header is written without line breaks or indentation; the example shows them for reading.

### The composite

- The first and only core `Image`, with the id `composite`: the document flattened as it shows, 32-bit
  floating point, planar, little-endian, attached at a multiple of 4096 bytes. By default it is
  uncompressed for direct row access and previews. With **Compress losslessly**, the writer shuffles the
  bytes of the samples and streams them into one zstd frame (`compression="zstd+sh:<size>:4"`). Readers
  need no subblock support for the picture. The composite hash always covers the original samples.
- Its children carry the document's metadata once: the header keywords as `FITSKeyword`, the ICC
  profile, and the display function the window's display stretch gives, as a flat XISF file of
  the program writes them. An astrometric solution has no element of its own; it is in the header keywords.
  Layers have no metadata of their own.
- On reading, the document takes the metadata from the file's image as it is then, so that
  keywords another program edited in place, which moves every attachment, are kept.

### The project element

`sb:Project`, a child of the root, in the namespace `urn:x-starbench:project` (the prefix is
whatever the file declares). Its attributes:

- `format`: the format version the file was written in, `"<major>.<minor>"`. The writer uses
  `"1.1"` for ordinary projects and `"1.2"` for projects containing variants.
- `reader`: the oldest format version that renders the file correctly; missing, it is `format`. A reader
  whose format version is at least that reads the file and ignores the elements and attributes it does
  not know. They are gone when it saves the project again; Python's `read_project` warns of that when
  `format` is newer than its own. One whose version is older opens the composite only (see
  [Reading](#reading)).
- `program`: the version of Starbench that wrote the file. Processes have no version of their
  own, so this says which program's settings the adjustment layers have.
- `active`: the id of the active layer, required; `active-mask="true"` when its mask is chosen.
- `active-variant`: the variant that is open, only in projects with [variants](#variants).
- `next-layer` gives the next unused layer identifier, also stored on each snapshot.
  When reading older projects, identifiers in the saved history remain reserved even if
  their layers have been deleted.
- `composite-hash`: `xxh64:` and, in 16 lower-case hexadecimal digits, XXH64 with seed 0 (the
  xxHash specification [S2]) of the composite's samples as its data block holds them:
  32-bit floats, little-endian, plane after plane. It is computed from the samples as read, so a
  composite that another program stored in another way with the same 32-bit values counts as the
  same. A missing hash counts as a changed composite.

Its children, in this order (a reader takes them by name, not by position):

- `sb:View`: settings of the window's view as attributes: `stretch` (`on` or `off`), `choice`
  (`automatic` or `by-hand`; the transfers set by hand are those of the display function),
  `together` (`true` or `false`: whether the channels of a colour image are stretched together). A project
  saved from Python has none.
- One `sb:Step` per applied step, then the optional `sb:Workflow`.
- `sb:Selection`: the selection's samples as a block, with `inverted` (missing: `false`) and `enabled`
  (missing: `true`).
- The layers and groups of the top level, from the bottom up. A group is `sb:Group`, with the layers and
  groups in it as its children, again from the bottom up; the stack in the program holds the layers of a
  group directly below the group's own entry. Groups lie at most 60 deep, one inside the other: with
  `xisf`, `sb:Project`, `sb:Layer` and its block that makes the 64 levels of elements the reader takes;
  the writer refuses a document with a layer deeper, before it touches the file.
- One `sb:Snapshot` per named snapshot.
  See [History, workflows and snapshots](#history-workflows-and-snapshots).

Layers and groups have these attributes:

| Attribute | On | Meaning | If missing |
|---|---|---|---|
| `id` | both | the layer's identifier, a positive integer unique among the layers and groups of one state (the open one, a snapshot or a variant; several states can hold the same identifier), kept as it is, at most 2^63 - 1, so that the layers made after reading are numbered on above it without running out | refused |
| `name` | both | the name | empty |
| `visible` | both | `true` or `false` | `true` |
| `opacity` | both | 0 to 1, the shortest decimal text that reads back as the same double | 1 |
| `mask-enabled` | both, with a mask | whether the mask is switched on | `true` |
| `kind` | `sb:Layer` | `pixel` or `adjustment` | refused |
| `blend` | `sb:Layer` | the [blend mode](../methods/blend-modes.md)'s identifier, such as `soft_light` | `normal` |
| `clipped` | `sb:Layer` | `true` where it is clipped to the layer below | `false` |
| `process` | adjustment layer | the process's identifier | |

A blend mode or kind that the reader does not know makes it refuse the file.

An adjustment layer has one `sb:Parameter` child per parameter with `id` and `value` in the text form that
[process icon files](process-icon.md) use too. To keep layers editable in earlier versions, the writer
omits `star_edits` of Faint Stars when empty and `blend` of Multiscale Detail when set to `add`.
A parameter the file does not list takes the default of the running version. The exceptions are choices and
switches for which the program knows an earlier default: they take that one. A choice given as a former
option is read as its present one.

When a poster moves the sky, the public image carries the visible field's coordinates.
An optional `sb:SourceHeader` in `sb:Project` holds the document's original FITS keywords
so that reopening the layer applies the change once. A reframed pixel layer can carry
its own sky coordinates and pixel sizes as `FITSKeyword` children of `sb:Pixels`. A mix
of different fields carries a history note in place of a single sky solution. A snapshot
stores its visible grid in an optional `sb:Grid` child of `sb:Composite`, separate from
the snapshot document's keywords.

Blocks: `sb:Pixels` (a pixel layer's samples, the document's size and channels) and `sb:Mask`
(a single-channel image of the document's size, values from 0 to 1) are children of their layer
or group; the selection's block is the `sb:Selection` element itself. Each has `geometry`,
`sampleFormat="Float32"` and a data block location of the specification (section 10.3), always an
attachment at a multiple of 4096 bytes, compressed with zstd after byte shuffling with an item
size of 4 (`compression="zstd+sh:<size>:4"`, section 10.6), in subblocks of 16 MiB before
compression (`subblocks`). A subblock that zstd would not make smaller is stored as it is, with
equal compressed and uncompressed sizes (10.6.1), and the reader of projects takes such a
subblock as stored, without trying to decode it. The specification lets a decoder try to
decompress a subblock of equal sizes, for files of older encoders, and keep the result where it
has the stated size; the reader of other XISF images does so, but in a project bytes that also
form a valid compressed frame of the same size would otherwise be read as something else. Every
sample comes back bit for bit, values outside 0 to 1, infinities and NaN with its payload
included.

A block may carry a `checksum` (section 10.5). With **Add checksums** in Save As, or `checksums=True` of
Python's `save_project`, the writer gives one to every data block: the composite, its ICC profile, and
each layer, mask, selection and snapshot. It is `sha-256:` and the digest of the bytes as stored,
compressed if they are. Without the option, which is off by default, the file has none. The attribute is
the specification's own, so the format version stays the same. The program keeps the setting of an opened
project when it saves it. What stands in the header itself, such as keywords, steps, settings and the ICC
profile of a snapshot, is not covered.

The reader takes checksums with any of these algorithms, whoever wrote the file: `sha-1`, `sha-256`,
`sha-512`, `sha3-256` or `sha3-512` (and the names without the hyphen), with the digest in hexadecimal
over the block as stored. The reader verifies it before it decodes the block ([S3]) and refuses a project
whose block does not match with a message naming the block, such as "sb:Pixels of sb:Layer '1'"; a block
with a checksum of another algorithm is refused too, since it cannot be verified. Other XISF images are
verified the same way, and an image with a checksum of an unknown algorithm is unavailable, as the
specification asks.

### History, workflows and snapshots

A project stores applied steps in order as `sb:Step` children. The writer copies the archive
from previous sessions once, then appends live steps up to the undo position. Reading
the record needs no installed process. Reusing the settings checks today's declaration.

| Attribute of `sb:Step` | Meaning |
|---|---|
| `kind` | the kind of step, a number of the list below; required |
| `text` | the description, as the history shows it |
| `program` | the version of Starbench that made the step |
| `ms` | the time, in milliseconds since the Unix epoch, when known |
| `comment` | the comment, if there is one |
| `workflow` | the identifier of the step of the workflow it belongs to, if any |
| `layer`, `mask` | the target layer's identifier, and `mask="true"` when its mask was the target |
| `process`, `label` | for a step of a process: its identifier and label |
| `model` | what became of the fitted model: 0 not kept, 1 separate image, 2 layer; required with `process` |
| `selection` | `true` when the process worked on the selection |
| `all` | `true` when it worked on all layers |
| `combine` | how a selection was combined: 0 replace, 1 add, 2 subtract, 3 intersect |
| `hidden`, `disabled-masks` | see below |

A process step has one `sb:Value` child per parameter with `id`, `type` (`bool`, `int`, `real`, `text` or
`points`) and `value`.

The numbers of `kind`:

- 0 a process, 1 a process on the whole image, 16 a selection made by a process, 17 a process on the selection
- 2 add, 3 remove, 4 move, 5 duplicate, 6 rename a layer; 7 opacity, 8 blend mode; 25 transform a layer
- 9 set, 10 remove a mask; 11 the settings of an adjustment layer
- 12 set, 13 clear, 14 invert, 18 switch the selection on or off
- 15 the metadata
- 19 flatten an adjustment layer, 20 merge down, 21 flatten the image
- 22 paint, 23 gradient, 24 fill
- 26 add a group, 27 group, 28 ungroup, 29 merge a group; 30 clip a layer, 31 release it

A new kind gets a new number; those given keep theirs. A file with a number that the reader does not know,
also in a snapshot, opens as a flat picture (see [Reading](#reading)).

The optional pair of attributes `hidden` and `disabled-masks` on a process step lists the space-separated
layer identifiers whose visibility or mask was switched off when the process started. An empty list means
all were on. One without the other is refused. Recomputing a selection from a snapshot requires these
attributes because it reads the composite and switching visibility leaves no history step. Older projects
can still be opened and their saved selections used.

The optional `sb:Workflow` holds the active workflow as escaped JSON in its `json` attribute.
Its step identifiers match the `workflow` attribute of successful guided edits. An identifier
counts towards progress only while the matching edit belongs to the applied history. Manual
completion, skipping, notes, layer bindings and parameter drafts belong to the workflow itself.
A reader need not understand the JSON to keep it. Opening a project never runs workflow commands.
Importing a pixel or mask edit from history binds it to that part of its original layer. If the layer or
the mask is no longer there, the edit becomes a step to be done by hand.
A guided window with an explicit target requires the same image, layer and part to preview
or apply the edit. A step set to follow the active target keeps following it.

Each named `sb:Snapshot` holds a separate stack, active target, selection, history and workflow
as of capture. Its optional `ms` attribute records capture time in milliseconds since the Unix
epoch. A matching prefix of the main history gives its position. Snapshots on other branches
remain available independently. Snapshots do not contain snapshots. The extra nesting leaves
room for 59 groups.

Its attributes are `name`, `ms`, `active`, `active-mask` and `next-layer`, and those of a
[variant](#variants).
Its `sb:Composite` is a compressed Float32 block with its own geometry, FITS keywords, display
function if present and optional `sb:Profile` (its attribute `hex` holds the ICC bytes in lower-case
hexadecimal). A snapshot can have any number of channels, as the document can. Pixel layers, masks
and selections use the same block format as the main document. The application opens this
picture and stack as an independent unsaved image. Further edits can render adjustment layers
with the installed process implementations. Layers and snapshots sharing immutable pixels
can reference the same attachment. The reader shares these pixels when geometry, decoding
instructions and checksum agree. The application opens the current stack and the history of each snapshot.
Snapshot pixels are read on demand from the original open file, even if its path has since
been replaced. Opening or restoring a snapshot decodes its stack on a worker. When saving an
opened project, the writer sizes the header from the recorded dimensions and layer structure
without decoding snapshot pixels. It processes deferred blocks one at a time. References to
the same attachment with matching geometry, decoding instructions and checksum share one read and
one write. A reference with another checksum is verified separately. Masks and selections are checked for
values outside the unit interval even when a pixel layer uses the same attachment.

After decoding and validating a block, the writer can reuse its original compressed bytes when the codec,
shuffle and subblock sizes match the project format. Otherwise it compresses the decoded samples. The
progress estimate counts shared attachments once and removes the cost of any further duplicate as soon as
the writer identifies it. The checksum of a reused block is computed anew from the bytes written. A
damaged snapshot block can be reported on use or save. A failed save leaves the destination unchanged.

### Variants

A variant is a snapshot with a non-empty `variant` identifier. Its name is the snapshot name. The
`parent` attribute gives the identifier of its parent, empty for the root. The optional `comment` belongs
to the branch. The application's `thumbnail` is a base64-encoded 72 × 48 RGB preview with three bytes per
pixel, in row order. The text is at most 128 KiB long. These fields are available without decoding the
image blocks.

Exactly one variant has `primary="true"`. The project's `active-variant` identifies the one
currently open, which can differ from the main variant. The application saves the current
state as the tip of that branch. The core XISF image always shows the current composite.
Both reading and writing check the identifiers, parent links, single root, absence of cycles
and choice of main and active variants. A branch stores its editable result and the applied
history, including the shared prefix. Opening a tree does not replay processes. In projects
with variants, and where snapshots are still read from the opened file, independently rendered blocks can
share an attachment too. The writer groups
candidates by hash, then verifies their geometry and compares every sample bit for bit.
If the earlier pixels have been released, the comparison reads back one subblock at a time
from the temporary output file.

### Metadata

`XISF:CreationTime`, `XISF:CreatorApplication` ("Starbench" and the version) and `XISF:Description`:
"Starbench project. The image is the composite. Starbench stores the editable layers separately in this
file. Saving this file in another program may discard the layers." No FITS keyword says so: programs copy
keywords into the files they derive, where it would then be false.

## Writing

The writer reserves room for the header at the start of a file beside the target, writes the composite
and the ICC profile, then each block, its subblocks compressed by several threads at once (as many at a
time as 256 MiB of memory allow, at least one), and writes the header last into the room left for it,
followed by zeros. The file is then flushed to the disk and renamed over the target, so a failed save
leaves an existing file as it was. The program saves on a worker thread from a copy of the document.

## Reading

- **A newer format.** A file whose `reader` version is newer than the reader's opens as its composite. The
  program says "… is a Starbench project written by a newer Starbench; it was opened as a flat picture. Its
  layers are not kept if you save it here." The same happens when a step, also one of a snapshot or a
  variant, has a number of its `kind` that the reader does not know.
- **An unknown process.** A project also opens as a flat picture when one of its current layers is an
  adjustment layer with a process, a parameter or a value that the reader does not know or refuses, since
  leaving the layer out would change the picture. The message names the process.
- **An unknown process in a snapshot or a variant.** Only that snapshot or variant is left out; the current
  layers and the others are read. The tree of variants is joined as if it had been deleted: its children move
  to its parent, the first child of a root takes its place, and for the main variant the open one becomes the
  main one. The next save writes the project without it. The program and Python's `read_project` name it. If it
  is the variant that is open, the project opens as a flat picture.
- **A newer `format` that this reader may read** (its `reader` version is not newer): the layers are read and
  what the reader does not know is passed over. The program and Python's `read_project` say so.
- **Saving over a file that was not read whole** asks first, with Cancel as the default: for a flat picture "…
  is a Starbench project that was opened as a flat picture. Saving here replaces its layers with this image.",
  for the others that the parts left out are removed from the file. Save under another name to keep the project.
  The MCP tool `open_image` gives what was not read as `file_not_read`; `save_image` replaces the file only with
  `overwrite`.
- **A changed composite.** If the hash differs from the one written, another program changed the picture and
  kept the project element. The program says so and lets the user open the layers as saved or the changed
  picture alone. The layers do not have that change, and saving them drops it from the file.
- **Damaged files.** A file is refused when its header is damaged, or when the composite or a block of
  the current layers is cut off, does not decode or does not match its size or its checksum. So is one
  with a step whose `kind` is no number, also in a snapshot, or with current layers that break the rules of
  the document (sizes, mask values, identifiers, the order of groups, clipping without a base, an active
  layer that is not there). If the header and the composite are whole, File › Open and the MCP tool
  `open_image` then open the composite as a flat picture and say why the layers could not be read; they do not
  when memory ran out. The command-line tool and Python's `load_image` read the composite too.
- **Damaged snapshots and variants.** The blocks they do not share with the current layers lie behind
  those, and are checked, their checksums included, only when the snapshot or variant is used or the
  project is saved. A file cut off or damaged there opens without a message. The error comes when the
  snapshot or variant is used, and saving the project fails; the file that was there stays.
- **Damage that is not found.** This concerns projects saved without checksums. If changed bytes in a
  layer still decode, the wrong values are read without a message; in a mask or a selection only values
  outside 0 to 1 are noticed. In the composite such damage changes the hash and is reported as a change
  by another program.
- Saved steps appear before the saved state. Live undo and redo start at that state.
  A 1.0 project has an empty archive.

## Other readers

The File Browser marks a project as such and previews its composite. The command-line tool reads
the composite (`info` says that the file is a project), Python's `load_image` too, while
`read_project` reads the layers. Where a project would open as a flat picture, `read_project` raises an error,
and for a changed composite it gives a warning. The MCP server's `open_image` opens a project with its layers, as
File › Open does, and says what kind of file an image has. Its `save_image` accepts
`project: true` for float32 XISF, the default for a layered image, a selection, edits or an
existing project. With `project: false` it writes the composite. If the file omits layers, the
result reports their count in `flattened_layers` and the session stays modified.

## Versions

The writer gives a project the lowest of these versions that holds it: 1.1, or 1.2 with variants.

- 1.2 adds variants. It requires a 1.2 reader to preserve the tree when saving again.
- 1.1 adds the archive, workflow and named snapshots. It requires a 1.1 reader to avoid
  silently discarding these records on a round trip through an older application.
- 1.0 stores the composite, layers, selection and view.

## Sources

- [S1] XISF Version 1.0 Specification, revision 2 (version 1.02, October 2026). Used for: the file, its
  blocks, their compression and checksums, and elements of other namespaces.
- [S2] Y. Collet, "xxHash fast digest algorithm",
  https://github.com/Cyan4973/xxHash/blob/dev/doc/xxhash_spec.md. Used for: the hash of the
  composite.
- [S3] NIST, FIPS 180-4 and FIPS 202. Used for: the checksums.

## See also

- [Opening and saving](../user/opening-and-saving.md)
- [Layers and masks](../user/layers-and-masks.md)
- [History and variants](../user/history-and-variants.md)
- [Image files](image-files.md)
- [Document model](../developer/document-model.md), for the code
