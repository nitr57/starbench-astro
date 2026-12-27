<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Image Header

`image_header` · Menu: Information · Linear data: either · GPU: CPU only

Image Header shows the header of an image and changes it: the keywords with their values and comments,
their names and their order. It never changes a pixel.

## When to use it

- You want to know what a file says about the exposure, the camera, the filter or the object.
- A process does not find what it needs, or groups frames wrongly, because a keyword is missing or
  wrong. The column **Status** says which part of Starbench reads a keyword.
- You want to note something in the file, as a `HISTORY` or `COMMENT` record, or take something out of
  it before you pass it on.
- To set or change the astrometric solution, use [Plate Solve](../procedures/plate_solve.md). The
  keywords of a solution cannot be changed one by one here.

## In the program

The window shows the image in two tabs. **Keywords** is a table of the header in the order of the file:

- Double-click a name, a value or a comment to change it, or press F2. A value is written as in a FITS
  file, see [Values](#values). Any other text is taken as text, except one that starts with a quotation
  mark but is no text in that form: it is refused.
- **Add** puts a new keyword, `COMMENT` or `HISTORY` after the chosen record. **Remove** takes out the
  chosen records.
- **Move Up** and **Move Down** move a record by one place. They work while the table is sorted by the
  column **#** and the search is empty.
- **Copy** puts the chosen rows, or all rows shown, on the clipboard as lines of a FITS header.
- The search field keeps the rows whose name, value, comment or status contains the text.

Changes wait until Apply and are marked in the column **Status**; a removed record is struck through
until then. The same column says which part of Starbench reads a keyword, and the tip of the row says
what for. Apply makes all changes one step of the history, which Undo takes back. **Reset** drops the
waiting changes.

Records that the file writer sets itself are dimmed and cannot be edited, see
[below](#records-of-the-file-writer). The row `DATE` shows when the file of the image was written;
for an XISF file that is its property `XISF:CreationTime`. The next save sets it anew.

**Properties** lists what Starbench itself holds about the image: its size, the astrometric
solution, the colour profile with its size and name and the display function, each with its type in the names of XISF [S2].
The properties of an XISF file are not kept when it is opened. Its keywords are, and the solution is
read from them.

There is no preview, because the picture does not change. The process acts on the header of the image,
which all its layers share, and cannot be an adjustment layer. **Keep as Icon** keeps the edits, not the
header, so the icon makes the same edits in other images.

## Parameters

<!-- BEGIN GENERATED PARAMETERS image_header -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Edits | `edits` | text of at most 32000 bytes | empty | The edits of the header, one per line, such as set FILTER = 'Ha' / filter used, add HISTORY 'flat from 3 May', remove AIRMASS, rename TEMP to CCD-TEMP, move OBJECT at start. |

<!-- END GENERATED PARAMETERS image_header -->

The window writes this list for you. You need its form for the command line and Python.

### Edits

| Edit | What it does |
|---|---|
| `set NAME = VALUE / COMMENT` | changes the value, and the comment if one is given; without `/` the old comment stays; adds the keyword at the end if it is missing |
| `set NAME / COMMENT` | changes the comment only; `/` with nothing after it clears it |
| `set HISTORY#2 'text'` | replaces the text of the second `HISTORY` record |
| `add NAME PLACE = VALUE / COMMENT` | adds a keyword that is not there yet |
| `add HISTORY PLACE 'text'` | adds a record of text |
| `remove NAME` | removes every record of this name; `remove NAME#2` only the second |
| `rename NAME to NEWNAME` | changes the name of a record; the new name must not be taken, unless it is one of a record of text |
| `move NAME PLACE` | moves a record |

- PLACE is `at start`, `at end`, `before OTHER` or `after OTHER`. With `add` it can be left out and is
  then the end.
- `NAME#2` stands for the second record of a name, in every edit but for the new record of `add`.
  The count follows the header as the edits before have left it.
- Without a number, `remove` takes every record of the name and every other edit the first one. So
  `set HISTORY 'text'` replaces the first record of the history, and its text is lost. To append to the
  history use `add HISTORY 'text'`.
- Records of text are `COMMENT`, `HISTORY`, `HIERARCH` and records with the blank name, written `''`.
  They may repeat. No edit gives another name a second record, and none turns a keyword with a value
  into a record of text or back.
- Small letters in names are taken as capitals.

Code: `engine/src/header/header_keywords.cpp`, type `Records`, function `find`, for the record an edit
means; the same file, function `apply_edit`, for what it does.

For example, a header holds `FILTER = 'Ha' / Ha filter` and two records `HISTORY`:

| Edit | Header afterwards |
|---|---|
| `set FILTER = 'R'` | `FILTER = 'R' / Ha filter`: the old comment is now wrong |
| `set FILTER = 'R' / R filter` | `FILTER = 'R' / R filter` |
| `add HISTORY 'Flat frames replaced'` | three records `HISTORY`, the new one at the end |
| `set HISTORY 'Flat frames replaced'` | two records `HISTORY`; the text of the first is gone |

### Values

A value is written as in a FITS file [S1]:

| Value | Written as |
|---|---|
| Text | `'Field 1'`, a quotation mark inside doubled |
| True or false | `T` or `F` |
| Whole number | `120` |
| Real number | `1.5` or `2E-3` |
| Undefined | nothing after the `=` |

### Limits

The FITS Standard sets these [S1]; an edit that breaks one is refused.

- A name has at most 8 characters: A to Z, 0 to 9, `-` and `_`.
- Texts and comments hold the ASCII characters from space to `~`, so no accents or umlauts.
- A record of text holds at most 72 characters.
- The value of these keywords holds at most 68 characters, where a quotation mark counts twice:
  `ORIGIN`, `DATE-OBS`, `TELESCOP`, `INSTRUME`, `OBSERVER`, `OBJECT`, `AUTHOR`, `REFERENC`, `BUNIT` and
  `EXTNAME`. Longer texts of other keywords are continued over several records.
- A comment must fit into its record beside the value. The comment of a long text that is continued over
  several records is continued with it; it may then have only single spaces, and words of at most 64
  characters. A comment that was too long before the edit does not stop you from changing the value or the
  name: it stays in the image, and a FITS file gets as much of it as fits.

### Records of the file writer

These records say how a file stores the image. The writer sets them, and an edit that names one is
refused: `SIMPLE`, `XTENSION`, `BITPIX`, `NAXIS`, `NAXIS1` and so on, `EXTEND`, `PCOUNT`, `GCOUNT`,
`GROUPS`, `BSCALE`, `BZERO`, `BLANK`, `ROWORDER`, `DATE`, `CHECKSUM`, `DATASUM`, `CONTINUE` and `END`.
`DATE` is the time in UTC at which a FITS file was written. `DATE-OBS`, the time of the exposure, is an
ordinary keyword.

## Method

1. The list of edits is read. A mistake is reported with its place, and nothing is changed.

   Code: `engine/src/header/header_keywords.cpp`, function `read_header_edits`.

2. The edits run in their order, each on the header the one before has left.

   Code: `engine/src/header/header_keywords.cpp`, functions `apply_header_edits` and `apply_edit`.

3. If the header held an astrometric solution Starbench can read, its keywords are compared with those
   before. They must be unchanged in name and value, or all be gone. If they are unchanged, the solution
   must still be readable.

   Code: `engine/src/header/header_keywords.cpp`, functions `apply_header_edits` and
   `solution_keywords`.

4. If an edit cannot run, or the solution would be changed in part or become unreadable, the header stays
   as it was. The
   message names the edit and the reason.

   Code: `engine/src/processes/image_header.cpp`, type `ImageHeader`, function `compute_metadata`.

## Mathematics

There is no mathematics in this process: it edits a list of records.

## Edge cases, NaN and colour

- NaN: the samples are not read, so samples without a value stay as they are.
- Values outside 0 to 1: they stay as they are.
- Colour, alpha and further channels: all channels share one header.
- Selection and mask: they have no effect, because no pixel changes.
- A record the header does not have: `remove` does nothing, with or without a number. `rename`, `move`,
  `set` with a number such as `NAME#2`, and `set` with a comment only stop with a message. So do `add` and
  `move` if the header has no OTHER, and moving a record next to itself.
- The astrometric solution: if the header holds one Starbench can read, its keywords may be moved, their
  comments changed, or all of them removed. Every other change of them is refused, because a solution
  changed in part would be a wrong one. Without such a solution, keywords such as `CRVAL1` are edited
  like any others.
- `EQUINOX` with a solution: if the header names `FK5` or no reference system, an `EQUINOX` other than
  2000 would make the solution unreadable, and such an edit is refused. With `ICRS` it is free.
- Beside the solution: the keywords of the pointing and the optics, such as `RA`, `DEC` and `FOCALLEN`,
  are not part of it; Plate Solve can start its search from them. What each keyword means is on the page [World
  coordinates](../methods/world-coordinates.md#which-keywords-are-read).
- The flux calibration: it stays, because no pixel changes. Its
  [keywords](../methods/flux-scale.md#the-keywords), such as `PHOTZP`, can be edited. If the edits
  change, remove or add some of them, the step is made and a warning names them: in the console, in the
  error stream of the command line, and in Python as a `UserWarning`. There is no warning if only
  comments or the order change, or if none of these keywords is left. Nothing compares them with the
  samples. A changed zero point is used as it stands, so the brightness
  of the sky in Statistics and a scale that [Gradient Removal by
  Reference](reference_gradient_removal.md) takes from the header no longer fit the image. A colour
  image that lacks one of its three zero points counts as not calibrated. To measure the scale anew,
  use [Flux Calibration](flux_calibration.md).
- The solution and the flux calibration together: where the pixel scale of the solution differs from
  `FLUXPSCL`, as in images that earlier versions of Starbench resampled, the zero points are
  [corrected by it](../methods/flux-scale.md#when-the-image-is-resampled). If you remove the solution of
  such an image, that correction is lost.
- Files: FITS and XISF files keep the header. TIFF files keep no keywords, only the colour profile.

`tests/image_header_test.cpp` checks each kind of edit, the limits above, the rule for the solution, and
that edited keywords come back from a FITS file as they were held.

## GPU

<!-- BEGIN GENERATED GPU image_header -->

The process runs on the CPU only.

<!-- END GENERATED GPU image_header -->

There is nothing to compute; see [GPU exactness](../methods/gpu-exactness.md) for the processes that do.

## From the command line and Python

- `starbench-cli header input.xisf` prints the header, with `--json` in a form for programs and with
  `--properties` also the properties.
- `starbench-cli header input.xisf output.xisf --edit "set FILTER = 'Ha' / filter used"` writes a copy
  with the edited header. `--edit` can be given several times, and `--edits` names a file with one edit
  per line. The output must be a FITS or XISF file. It keeps the sample format of the input unless
  `--samples` says otherwise, and an existing file is replaced only with `--overwrite`. See
  [Command line](../cli.md).
- `starbench.image_header(image, edits="set FILTER = 'Ha' / filter used\nremove AIRMASS")` changes the
  header in place. `starbench.read_header(path)` reads the header of a file without its pixels,
  `starbench.image_properties(image)` gives the properties and `starbench.keyword_uses("FILTER")` says
  what reads a keyword. See [Python](../python.md).

## Sources

- [S1] FITS Standard, version 4.0 (IAU FITS Working Group, 2018), sections 4.1.2, 4.2.1 to 4.2.4,
  4.4.1.1, 4.4.2.1 and 4.4.2.4. Used for: names, values, comments, records of text, and the records
  the file writer sets.
- [S2] XISF Version 1.0 Specification, revision 2 (version 1.02, October 2026), section 11.6 and
  chapter 8. Used for: the FITS keywords in XISF files, and the types of the properties.

## See also

- [Plate Solve](../procedures/plate_solve.md), to make a new astrometric solution
- [Statistics](../procedures/statistics.md), for the numbers of the pixels
- [Flux scale](../methods/flux-scale.md) and [World coordinates](../methods/world-coordinates.md), for the
  meaning of these keywords
- [Header keywords](../formats/header-keywords.md), for the rules and the keywords in detail
- [Image files](../formats/image-files.md)
