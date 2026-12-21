<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Header keywords

This page holds text moved from the former documentation and is not rewritten yet.

## Header

<!-- MOVED FROM docs/architecture.md 1815-1819 -->

`starbench/header_keywords.h` (`engine/src/header/`) treats the header keywords of an image as
data that can be looked at and edited, from the FITS Standard 4.0 (IAU FITS Working Group, 2018)
and the XISF Version 1.0 Specification, whose FITSKeyword element (11.6) holds the same records.
The process Image Header (`image_header`) applies a list of edits; the graphical program shows
the header as a table in its window.

<!-- MOVED FROM docs/architecture.md 1839-1920 -->

**Rules.** Every record an edit writes reads back from a FITS file as it is held. Names have up
to eight characters of A-Z, 0-9, `-` and `_` (4.1.2.1); the blank name only for commentary.
Values, comments and texts are ASCII from 32 to 126 (4.1.2.3). Reals are finite, integers fit in
64 bits. A string of a keyword that the Standard reserves and that must not be continued (DATE,
ORIGIN, DATE-OBS, TELESCOP, INSTRUME, OBSERVER, OBJECT, AUTHOR, REFERENC, BUNIT, EXTNAME) has at
most 68 characters, a quote counting twice (4.2.1.1); longer strings of other keywords are
continued over CONTINUE records (4.2.1.2), as the FITS writer writes them. A comment fits into
its record after the value, as the writer lays it out; commentary text has at most 72
characters (4.4.2.4). The check writes the record with the FITS writer's own code and reads it
back, so the rule and the writer cannot drift apart.

**Records the writers write.** The FITS writer derives SIMPLE, BITPIX, NAXIS, NAXISn, BZERO and
BSCALE (for integer samples) and ROWORDER from the image and the sample format chosen when
saving (4.4.1.1, 4.4.2.5); readers leave them out, together with EXTEND, XTENSION, PCOUNT,
GCOUNT, GROUPS, BLANK, CHECKSUM, DATASUM, CONTINUE and END. No edit may name them
(`written_by_writers`, with a reason for each). The window and `image_header` show the records
the writer will write before the header (`records_written_by_writers`), dimmed and not editable.

DATE is one of them. The Standard (4.4.2.1) defines it as the time at which the HDU was created,
so it describes a file and not the image: the FITS writer writes it after ROWORDER with every
file, as the UTC time of the save to the second (`YYYY-MM-DDThh:mm:ss`), and the readers of FITS
files and of the FITS keywords of XISF files leave it out, as they leave out the checksums.
Kept in the header, the time at which a camera program wrote a light frame would stand in every
file made from that frame as if it were theirs. `records_written_by_writers` lists DATE
without a value, like BITPIX, since the save sets it. The times of the exposure (DATE-OBS,
DATE-END, DATE-AVG, DATE-LOC and the like) are facts about the image and stay ordinary
keywords. An XISF file records the time of the save in the property `XISF:CreationTime` of its
metadata, which libXISF writes for a flat picture and the project writer for a project, so the
XISF writer writes no FITS keyword DATE. TIFF files hold no keywords and get no time.

What a file says of itself is still shown. `ImageFileInfo::written` (`inspect_image`,
`inspect_image_header`) gives the text of DATE of the image's HDU of a FITS file, or the value
of `XISF:CreationTime` of an XISF file, unchecked and as the file has it; it is empty where the
file does not say. `starbench-cli info` prints it as `written`. In the program the main window
hands it to the session of an image it opens (`ImageSession::file_written`), a save reads it
back from the header of the file it wrote, in the worker of the save, and the session emits
`file_path_changed`. The Image Header window puts it into the row DATE of the writer's records
(`HeaderEditor::set_file_written`): the row then holds what the image's file says now, with a
tooltip that says so, and is without a value for an image that has no file or whose file does
not say. The File Browser shows it in the details of a file as Written
(`browser::written_text`): as local time like Modified below it, a time without an offset taken
as UTC, as the Standard prescribes for DATE, and a text that is no date with a time as it is.

**Keywords Starbench reads.** `keyword_uses` says for a keyword which part of Starbench reads it
and what for: the pointing and scale hints of Plate Solve (RA, DEC, OBJCTRA, OBJCTDEC, FOCALLEN,
XPIXSZ, PIXSCALE and the others), the observation time and site, the exposure, temperature,
gain, offset, colour filter pattern and pedestal of Calibration and the frame lists, the noise
estimates NOISEnn of Integration, FILTER for Combine Channels, the world coordinate keywords for
Plate Solve, the colour calibration, crop, the transforms and registration. Such keywords stay
editable; the window says who reads them. The list is kept true by a test
(`tests/image_header_test.cpp`) that scans the engine's sources and the preprocessing windows for
the ways keywords are read by name (finding a keyword, reading a number or a text of it) and
fails for a name the table does not have. Keywords whose names the user chooses (the weight
keyword of Integration, the pedestal keyword of Calibration) are not in it.

**The astrometric solution.** In an image whose world coordinate keywords hold a solution that
`read_world_coordinates` reads, the edits may move those keywords and change their comments, or
remove all of them, which removes the solution, as a transform that cannot keep it does; they may
not change, add, rename or remove some of them, since a solution changed in part is a wrong one
that would still be shown and used. Plate Solve writes a new one. The result of such edits is
marked (`HeaderEditResult::solution_rule`) and holds the header after them, so that the window
can show the keywords going one by one while the problem line says that the edits cannot be
applied until all are gone. In an image without a solution Starbench reads, the world coordinate
keywords are edited like any other.

**Steps.** A process declared `header_only` changes the metadata and never a sample
(`Process::apply_to_metadata`; `apply` leaves the image's samples where they are). The document
records it as a `set_metadata` step that names the process and its parameters, so it is undone
and redone like any step, kept with the project and replayed on another image as the same edits
(a replay whose edits do not fit the other header fails with the reason). It acts on the image,
not on a layer, a mask or through the selection, and it cannot be an adjustment layer: the
document refuses it with a sentence. The step's description is "Image Header (set FILTER)", a
few words for the edits (`header_edits_summary`).

**Properties.** `image_properties` lists what Starbench holds about an image as typed values,
named as XISF names its property types (8.3): the size (`Image:Width`, UInt32), the number of
records, the solution where there is one (`Astrometry:ReferencePoint` and `ReferencePixel`,
F64Vector of 2, `Astrometry:LinearTransformation`, F64Matrix 2x2, the SIP polynomials as square
F64Matrix, the pixel scale, rotation, parity and centre), the ICC profile (ByteArray, its size)
and the display function (F64Matrix 4x5); long vectors and matrices are shortened, with their
sizes. The properties of an XISF file are not kept when it is read: the solution is read from
its FITS keywords.
