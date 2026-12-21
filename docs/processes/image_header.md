<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Image Header

This page holds text moved from the former documentation and is not rewritten yet.

`image_header` · Menu: Information · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1756-1772 -->

Process › Information › Image Header shows the header keywords of the active image as a table in
the order of the file, with a second tab of the typed properties Starbench holds (size, the
astrometric solution with its matrices, the ICC profile, the display function). Double-click a
name, value or comment to change it; Add puts a keyword, COMMENT or HISTORY after the chosen
record, Remove and Move Up and Down do what they say, Copy puts the rows on the clipboard as
header lines. Changes are marked in the column Status until Apply makes them one step of the
history, which Undo takes back; the column also says which process reads a keyword. The records
the FITS writer writes itself (SIMPLE, BITPIX, NAXIS...) are shown dimmed and cannot be edited.
One of them is DATE, the time in UTC at which a FITS file is saved: the writer sets it with every
save, and the DATE of a file you open is not part of the image's header, since it says when that
file was written. The row DATE shows what the file of the image says now (of an XISF file its
`XISF:CreationTime`, which records the time of the save there) and changes when you save;
`starbench-cli info` prints it as `written`, and the File Browser shows it in the details of a
file. DATE-OBS and the other times of the exposure are ordinary keywords and stay as they are.
The keywords of an astrometric solution are changed only as a whole: remove all of them, or
solve the image again with Plate Solve. Keep as Icon keeps the edits, not the header, so the icon
applies them to other images. FITS and XISF files keep the header; TIFF files keep none.

## Parameters

<!-- BEGIN GENERATED PARAMETERS image_header -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Edits | `edits` | text of at most 32000 bytes | empty | The edits of the header, one per line, such as set FILTER = 'Ha' / filter used, add HISTORY 'flat from 3 May', remove AIRMASS, rename TEMP to CCD-TEMP, move OBJECT at start. |

<!-- END GENERATED PARAMETERS image_header -->

## Method

## Header

<!-- MOVED FROM docs/architecture.md 1821-1837 -->

**The edits.** An edit is one operation on the ordered list of records, written as one line:
`set NAME[#n] = VALUE [/ COMMENT]` (a missing record is added at the end; without `= VALUE`
only the comment changes, `/` alone clears it), `set HISTORY[#n] 'TEXT'` for the text of a
commentary record, `add NAME [PLACE] = VALUE [/ COMMENT]`, `remove NAME[#n]` (every record of
the name without `#n`), `rename NAME[#n] to NEWNAME` and `move NAME[#n] PLACE`, where PLACE is
`at start`, `at end`, `before NAME[#n]` or `after NAME[#n]` (a record of the header as it is
before the move). `#n` counts the records of a name from 1 in the header as the edits before
left it. Values are written as a FITS record writes them: a string in quotes with a quote inside
doubled (4.2.1.1), T or F (4.2.2), an integer (4.2.3), a real with `.`, E or D (4.2.4), nothing
for an undefined value. `HeaderEdit` holds one edit, `read_header_edits` and `header_edits_text`
convert between the list and its text, which is the process's one text parameter, so that a
step, a process icon and a script keep the edits, never a copy of a header.
`apply_header_edits` runs them in order, each on the header the one before left; an edit that
cannot run (a record it names is missing, a second record of a valued name, a value that breaks
a rule) stops them, the header is left as it was, and the result names the edit and the reason.
The result also says for each record where it came from (its index before the edits, the edit
that added it, whether it was changed or moved), which the window marks.

<!-- MOVED FROM docs/architecture.md 1922-1933 -->

**Files.** FITS files keep every record of the header in its order, long strings continued, and
read them back as they were held (tested for 32-bit floating point and 16-bit integer samples).
XISF files keep them as FITSKeyword elements, read back the same. TIFF files keep no keywords,
only the ICC profile; the process's description says so. `starbench-cli header <file>` prints the
header (`--json` with types, readers and the solution flag, `--properties` with the properties),
and `starbench-cli header <input> <output> --edit "<edit>"... [--edits <file>]` writes the edited
image to a new file, keeping the input's integer sample format unless `--samples` says otherwise
and refusing an existing output without `--overwrite`. In Python `starbench.image_header(image,
edits=...)` is the process, `starbench.read_header(path)` reads a file's header without its
pixels, `starbench.image_properties(image_or_path)` and `starbench.keyword_uses(name)` give the
properties and the readers. The MCP tools `image_header` and `edit_image_header` read the header
of an open image and apply edits as one step.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU image_header -->

The process runs on the CPU only.

<!-- END GENERATED GPU image_header -->

## From the command line and Python

## Sources

## See also
