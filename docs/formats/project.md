<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Project files

A Starbench project stores one image with its layers, masks and their switches, groups, clipping,
blend modes, opacities, visibility, names, adjustment settings, active layer, selection and
display stretch. It also keeps applied steps, comments, named snapshots and the image's workflow.
File › Save As writes one when "XISF with layers (Starbench project)" is chosen. The
program proposes it for an image with more than a picture can hold, and for an image opened from
a project. File › Open reads it back with its layers. The code is in
`engine/include/starbench/project_file.h` and `engine/src/io/project_file.cpp`; the Python module
has `read_project` and `save_project`.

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

A project is one monolithic XISF file (XISF Version 1.0 Specification, section 9.2) with the
extension `.xisf`. The core `Image` element holds the composite as a 32-bit floating-point
image. Compatible XISF readers can open it without interpreting the separate `sb:Project`
element in Starbench's XML namespace (section 7 of the specification). If the composite is
compressed, the reader must also support Zstandard with byte shuffling (`zstd+sh`).

Saving in another program may discard the project element and its layers. The file's
description warns about this. If the project element survives, Starbench uses the stored
hash to detect a changed composite when it reopens the file.

## Layout

```xml
<?xml version="1.0" encoding="UTF-8"?>
<xisf version="1.0" xmlns="(the XISF namespace)" …
      xmlns:sb="urn:x-starbench:project">
  <Image id="composite" geometry="6000:4000:3" sampleFormat="Float32" bounds="0:1"
         colorSpace="RGB" location="attachment:8192:288000000">
    <FITSKeyword name="OBJECT" value="'M 42'" comment=""/>
    <DisplayFunction m="…" s="…" h="…" l="…" r="…"/>
    <ICCProfile location="attachment:288006144:3144"/>
  </Image>
  <sb:Project format="1.1" reader="1.1" program="0.1.21" active="7" next-layer="8"
              composite-hash="xxh64:9f3c51d0a2b4c6e8">
    <sb:View stretch="on" choice="automatic" together="true"/>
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

- The first and only core `Image`, with the id `composite`: the document flattened as it shows
  (`Document::flattened_image`), 32-bit floating point, planar, little-endian, attached at a
  multiple of 4096 bytes. By default it is uncompressed for direct row access and previews.
  With **Compress losslessly**, the writer shuffles the bytes of the samples and streams them
  into one zstd frame (`compression="zstd+sh:<size>:4"`). Readers need no subblock support for
  the picture. The composite hash always covers the original samples.
- Its children carry the document's metadata once: the header keywords as `FITSKeyword`, the ICC
  profile, and the display function the window's display stretch gives, as a flat XISF file of
  the program writes them. Layers have no metadata of their own.
- On reading, the document takes the metadata from the file's image as it is then, so that
  keywords another program edited in place, which moves every attachment, are kept.

### The project element

`sb:Project`, a child of the root, in the namespace `urn:x-starbench:project` (the prefix is
whatever the file declares). Its attributes:

- `format`: the format version the file was written in, `"<major>.<minor>"`. The writer uses
  `"1.1"` for ordinary projects and `"1.2"` for projects containing variants.
- `reader`: the oldest format version that renders the file correctly. A reader whose format
  version is at least that reads the file and ignores the elements and attributes it does not
  know; one whose version is older opens the composite only (see "Reading").
- `program`: the version of Starbench that wrote the file. Processes have no version of their
  own, so this says which program's settings the adjustment layers have.
- `active`: the id of the active layer; `active-mask="true"` when its mask is chosen.
- `next-layer` gives the next unused layer identifier, also stored on each snapshot.
  When reading older projects, identifiers in the saved history remain reserved even if
  their layers have been deleted.
- `composite-hash`: `xxh64:` and, in 16 lower-case hexadecimal digits, XXH64 with seed 0 (the
  xxHash specification, Yann Collet) of the composite's samples as its data block holds them:
  32-bit floats, little-endian, plane after plane. It is computed from the samples as read, so a
  composite that another program stored in another way with the same 32-bit values counts as the
  same.

Its children, in this order (a reader takes them by name, not by position):

- `sb:View`: settings of the window's view as attributes: `stretch` (`on` or `off`), `choice`
  (`automatic` or `by-hand`; the transfers set by hand are those of the display function),
  `together` (whether the channels of a colour image are stretched together).
- One `sb:Step` per applied step, then the optional `sb:Workflow`.
- `sb:Selection`: the selection's samples as a block, with `inverted` and `enabled`.
- The layers and groups of the top level, from the bottom up. A group is `sb:Group`, with the
  layers and groups in it as its children, again from the bottom up; the stack in the program
  holds the layers of a group directly below the group's own entry, as `starbench/document.h`
  describes. Groups lie at most 60 deep, one inside the other: with `xisf`, `sb:Project`,
  `sb:Layer` and its block that makes the 64 levels of elements the reader takes
  (`max_xml_depth`); the writer refuses a document with a layer deeper, before it touches the
  file.
- One `sb:Snapshot` per named snapshot.
  See [History, workflows and snapshots](#history-workflows-and-snapshots).

Layers and groups have these attributes: `id` (the layer's identifier, a positive integer unique in
the file, kept as it is, at most 2^63 - 1, `largest_layer_id`, so that the layers made after reading
are numbered on above it without running out), `name`, `visible`, `opacity` (the shortest decimal
text that reads back as the same double), and `mask-enabled` where the layer has a mask. A layer,
`sb:Layer`, also has `kind` (`pixel` or `adjustment`), `blend` (the blend mode's identifier,
`blend_mode_identifier`, such as `soft_light`) and `clipped="true"` where it is clipped to the layer
below. An adjustment layer has `process`, the process's identifier, and one `sb:Parameter` child per
parameter with `id` and `value` in the engine's text form (`ParameterSet::to_text`, as process icon
files hold them); a parameter the file does not list takes the value it had before it existed
(`stored_defaults`), and a choice given as a former option is read as its present one.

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

A block may carry a `checksum` (section 10.5), which the writer does not write and which another
program may add: `sha-1`, `sha-256`, `sha-512`, `sha3-256` or `sha3-512` (and the names without the
hyphen), with the digest in hexadecimal over the block as stored. The reader verifies it before
it decodes the block, with the engine's own hash functions (`io/sha_digest.h`, after FIPS 180-4
and FIPS 202), and refuses a project whose block does not match with `ImageIoError` naming the
block, such as "sb:Pixels of sb:Layer '1'"; a block with a checksum of another algorithm is
refused too, since it cannot be verified. Other XISF images are verified the same way, and an
image with a checksum of an unknown algorithm is unavailable, as the specification asks.

### History, workflows and snapshots

A project stores applied steps in order as `sb:Step` children. The writer copies the archive
from previous sessions once, then appends live steps up to the undo position. Each entry holds
its description, step kind, Starbench version, time when known (milliseconds since the Unix
epoch), optional comment and target layer identifier with its mask flag. A process entry also
keeps the identifier, label, selection and model choices and a typed `sb:Value` per parameter.
The types are `bool`, `int`, `real`, `text` and `points`. Step kinds, model choices and selection
combinations use the zero-based declaration order of `StepKind`, `ModelKept` and
`SelectionCombination` in format 1.1. New values must preserve these assignments. Reading
the record needs no installed process. Reusing the settings checks today's declaration.

The optional pair of attributes `hidden` and `disabled-masks` on a process step lists the
space-separated layer identifiers whose visibility or mask was switched off when the process
started. An empty list means all were on. Recomputing a selection from a snapshot requires
these attributes because it reads the composite and switching visibility leaves no history
step. Older projects can still be opened and their saved selections used.

The optional `sb:Workflow` holds the active workflow as escaped JSON in its `json` attribute.
Its step identifiers match the `workflow` attribute of successful guided edits. An identifier
counts towards progress only while the matching edit belongs to the applied history. Manual
completion, skipping, notes, layer bindings and parameter drafts belong to the workflow itself.
The engine keeps the JSON opaque. Opening a project never runs workflow commands.
Importing a pixel or mask edit from history binds it to that part of its original layer.
A guided window with an explicit target requires the same image, layer and part to preview
or apply the edit. A step set to follow the active target keeps following it.

Each named `sb:Snapshot` holds a separate stack, active target, selection, history and workflow
as of capture. Its optional `ms` attribute records capture time in milliseconds since the Unix
epoch. A matching prefix of the main history gives its position. Snapshots on other branches
remain available independently. Snapshots do not contain snapshots. The extra nesting leaves
room for 59 groups.
Its `sb:Composite` is a compressed Float32 block with its own geometry, FITS keywords, display
function if present and optional `sb:Profile` (ICC bytes in hexadecimal). Pixel layers, masks
and selections use the same block format as the main document. The application opens this
picture and stack as an independent unsaved image. Further edits can render adjustment layers
with the installed process implementations. Layers and snapshots sharing immutable pixels
can reference the same attachment. The reader shares these pixels when geometry and decoding
instructions agree. The application opens the current stack and the history of each snapshot.
Snapshot pixels are read on demand from the original open file, even if its path has since
been replaced. Opening or restoring a snapshot decodes its stack on a worker. When saving an
opened project, the writer sizes the header from the recorded dimensions and layer structure
without decoding snapshot pixels. It processes deferred blocks one at a time. References to
the same attachment with matching geometry and decoding instructions share one read and
one write. Checksummed blocks are verified separately. Masks and selections are checked for
values outside the unit interval even when a pixel layer uses the same attachment.

After decoding and validating a block, the writer can reuse its original compressed bytes
when the codec, shuffle and subblock sizes match the project format. Otherwise it compresses
the decoded samples. The progress estimate counts shared attachments once and removes the
cost of any further duplicate as soon as the writer identifies it. A damaged snapshot block
can be reported on use or save. A failed save leaves the destination unchanged.

### Variants

A variant is a snapshot with a non-empty `variant` identifier. Its name is the snapshot name.
The `parent` attribute gives the identifier of its parent, empty for the root. The optional
`comment` belongs to the branch. The application's `thumbnail` is a base64-encoded 72 × 48
RGB preview with three bytes per pixel, in row order. The engine treats it as opaque text
of at most 128 KiB. These fields are available without decoding the image blocks.

Exactly one variant has `primary="true"`. The project's `active-variant` identifies the one
currently open, which can differ from the main variant. The application saves the current
state as the tip of that branch. The core XISF image always shows the current composite.
Both reading and writing check the identifiers, parent links, single root, absence of cycles
and choice of main and active variants. A branch stores its editable result and the applied
history, including the shared prefix. Opening a tree does not replay processes. In projects
with variants, independently rendered blocks can share an attachment too. The writer groups
candidates by hash, then verifies their geometry and compares every sample bit for bit.
If the earlier pixels have been released, the comparison reads back one subblock at a time
from the temporary output file.

### Metadata

`XISF:CreationTime`, `XISF:CreatorApplication` ("Starbench" and the version) and
`XISF:Description`, which says in words that the image is the composed picture, that the layers
follow in elements only Starbench reads, and that saving the file in another program keeps only
the picture. No FITS keyword says so: programs copy keywords into the files they derive, where it
would then be false.

## Writing

The writer reserves room for the header at the start of a file beside the target, writes the
composite and the ICC profile, then each block, its subblocks compressed by several threads at
once (as many at a time as `ProjectSaveOptions::memory_limit` allows, 256 MiB by default, at
least one), and writes the header last into the room left for it, followed by zeros. The file is
then flushed to the disk and renamed over the target, so a failed save leaves an existing file as
it was. The program saves on a worker thread from a copy of the document.

## Reading

- A file whose `reader` version is newer than the reader's (`ProjectProblem::newer_format`), or
  with an adjustment layer whose process, parameter or value the reader does not know or refuses
  (`ProjectProblem::unknown_process`; leaving the layer out would change the picture), opens as
  its composite. The program says "written by a newer Starbench; opened as a flat picture; its
  layers are not kept if you save it here" (or names the process), and saving to the same file
  asks first.
- A composite whose hash differs from the one written (`ProjectReading::composite_changed`):
  another program changed the picture and kept the project element. The program says so and lets
  the user open the layers as saved, which drop that change, or the changed picture alone.
- Damaged or truncated files, and layers that break the rules of the document model (sizes, mask
  values, identifiers, the order of groups, clipping without a base, an active layer that is not
  there), fail with `ImageIoError`; the composite may still open as a picture.
- Saved steps appear before the saved state. Live undo and redo start at that state.
  A 1.0 project has an empty archive.

## Other readers

The File Browser marks a project as such and previews its composite. The command-line tool reads
the composite (`info` says that the file is a project), Python's `load_image` too, while
`read_project` reads the layers. The MCP server's `open_image` opens a project with its layers, as
File › Open does, and says what kind of file an image has. Its `save_image` accepts
`project: true` for float32 XISF, the default for a layered image, a selection, edits or an
existing project. With `project: false` it writes the composite. If the file omits layers, the
result reports their count in `flattened_layers` and the session stays modified.

## Versions

- 1.2 adds variants. It requires a 1.2 reader to preserve the tree when saving again.
- 1.1 adds the archive, workflow and named snapshots. It requires a 1.1 reader to avoid
  silently discarding these records on a round trip through an older application.
- 1.0 stores the composite, layers, selection and view.
