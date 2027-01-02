<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Images

This page describes the image in memory and the code that brings it out of a file and into one. It is
for someone who works with samples, or who changes the reading or writing of a format. What stands in
the files is on the pages [Image files](../formats/image-files.md),
[Header keywords](../formats/header-keywords.md) and [Export](../formats/export.md).

## Files

| File | What it carries |
|---|---|
| `engine/include/starbench/image.h` | `Image`, `ImageMetadata`, `HeaderKeyword`, `DisplayFunction` |
| `engine/include/starbench/image_io.h`, `engine/src/io/image_io.cpp` | loading, saving, inspecting; `ImageRowReader`; the table of formats |
| `engine/src/io/opened_image.cpp` | the colour pattern of an image that leaves its file |
| `engine/src/io/format_notes.cpp` | what a format does not hold, and what a replaced file held |
| `engine/src/io/format.h` | the interface between that and a format: `FormatHandler`, `RowAccess`, `FormatError` |
| `engine/src/io/fits_format.cpp`, `engine/src/io/tiff_format.cpp`, `engine/src/io/xisf_format.cpp`, `engine/src/io/raw_format.cpp` | one format each |
| `engine/src/io/xisf_header.h` | the header and the data blocks of an XISF file, shared with the project file |
| `engine/src/io/dng_mosaic.h`, `engine/src/io/lossless_jpeg.h` | the pixels of DNG files |
| `engine/src/io/sample_conversion.h` | integers to samples and back |
| `engine/src/io/binary_file.h`, `engine/src/io/save_progress.h` | files, flushing to the disk, digests, progress of a save |
| `engine/include/starbench/image_preview.h` | a reduced copy of a file |
| `engine/include/starbench/image_export.h` | PNG and JPEG |
| `engine/include/starbench/colour_profile.h` | what the ICC profile of an image says |
| `engine/include/starbench/header_keywords.h`, `engine/include/starbench/result_metadata.h` | editing a header; the header of an image made from others |
| `engine/include/starbench/data_numbers.h`, `engine/include/starbench/sample_range.h` | images in data numbers; counts of samples outside 0 to 1 |
| `engine/include/starbench/statistics.h` | statistics of the samples |
| `engine/include/starbench/frame_io.h` | open images as inputs of the commands on frames |

## The image in memory

`Image` holds 32-bit floating-point samples in one buffer, plane after plane. A plane is one channel:
the top row first, each row from left to right. `plane(c)` gives one channel, `samples()` all of them.
There can be any number of channels.

The nominal range is 0 to 1. Values outside it, infinities and NaN are allowed, and the class never
clamps. What each step does with such samples is on the page
[Value ranges](../methods/value-ranges.md).

`Image(width, height, channels)` fills the samples with 0. `Image::uninitialized` leaves them
undefined, for code that writes every sample anyway. That saves a pass over the memory, and the
threads that fill the image touch its pages first.

`Image` is a value: a copy has samples of its own. The document, its layers and its history share an
image through a pointer to a constant image; see [Document model](document-model.md).
`detail::ImageWithMetadata` (`engine/src/image_with_metadata.h`) gives a process the samples of such an image
with the metadata of the document, without a copy of the samples. The image it reads must outlive it.

### Metadata

`ImageMetadata` travels with the image:

| Field | Contents |
|---|---|
| `keywords` | the header keywords in the order of the file: name, value, comment. A value is nothing, a logical value, a 64-bit integer, a double or a text. `COMMENT`, `HISTORY` and the blank name have no value; their text is the comment. |
| `icc_profile` | the bytes of a colour profile, kept as they are. `read_colour_profile` (`starbench/colour_profile.h`) says what they mean, and only the process [Convert to sRGB](../processes/convert_to_srgb.md) converts the samples |
| `display_function` | how the image is meant to be shown, from an XISF file |

Keywords that only say how the samples are stored, such as `BITPIX` or `BZERO`, are not kept. The
writers make them anew (`written_by_writers`).

Facts about the file rather than the image, such as its format, the order of its rows or its time of
writing, are in `ImageFileInfo`.

**The display function** is metadata only. No process reads or changes it; a change of it in a document
is a step of the kind `set_metadata`. `starbench/display.h` converts between it and the display stretch
(`display_transfers_of`, `display_function_of`). [Display stretch](../procedures/display_stretch.md)
describes what the program does with it. The XISF reader leaves out a function that breaks the
specification and reads the image without it.

### Colour mosaics

A raw frame of a colour camera is an image of one channel. Its pattern is in the keyword `BAYERPAT`, or
in an element of an XISF file that comes as `ImageFileInfo::cfa_pattern`. `read_cfa_pattern`
(`starbench/colour_filter_array.h`) gives the pattern on the pixel grid as loaded. When the program
opens a file, `name_cfa_pattern_as_loaded` writes that pattern into the keyword, because the element
and the order of the rows do not travel with the image. `load_image_with_pattern` is `load_image` with
that step, for the command line and Python. `load_image` itself leaves the keywords as they are, for the
steps on frames, which give `read_cfa_pattern` the description of the file; for an image whose keyword is
already set, that would count the order of the rows twice. A step that writes an image of the pixels of a raw
frame sets the keyword with the same function before, since the file it writes has its rows top down and no
element. For a header alone, and for a part of the frame, the function takes the header, the size and the
corner of the part.

## Reading a file

`load_image` does the following:

1. `detect_format` finds the format from the first 80 bytes. The name decides for raw files alone: a file
   with a raw extension is read as raw if it begins like a TIFF file, as most raw files do, or like none
   of the formats.
2. The format reads the samples. Integers are divided by the largest number of their type, signed
   ones by that of the unsigned type of the same width. Floating-point samples are taken as stored;
   in a FITS file its zero point and scale are applied to them.
3. Problems become `ImageIoError` with the name of the file. A format throws `FormatError` without the
   name; `with_file_context` adds it. A cancellation stays `ProcessCancelled`.

What each format yields:

| Format | Image | Metadata |
|---|---|---|
| FITS | the first image of the file; the rows turned if the file has them from the bottom | the keywords of that header |
| XISF | the image `LoadOptions::image` | keywords, profile, display function; the exposure from a property if no keyword gives it |
| TIFF | the first image | profile, no header |
| raw file of a camera | the image `LoadOptions::image`: the visible part of the mosaic, one channel, the camera's numbers divided by 65535 | keywords made from the capture data |

**Data numbers.** The engine's `load_image` never rescales floating-point samples. The program, the
command line (`convert`, `apply`) and Python's `load_image` call `scale_data_numbers` after it. The rule
and its reason are in [Value ranges](../methods/value-ranges.md#images-in-data-numbers).

**Damaged samples.** While an XISF image is read, its floating-point samples are counted against the
bounds that the file declares (`ImplausibleSamples`). If any lies too far outside, the context gets one
caution and the counts as findings. No honest overshoot and no unscaled data of up to 32 bits come near
the limit, while bytes read from the wrong place give such values for about a third of the samples
(`engine/include/starbench/image_io.h`). The other formats declare no bounds.

### Headers alone

`inspect_image` gives `ImageFileInfo` without the pixels. `inspect_image_header` leaves out the colour
profile too and reads no data block of an XISF file: a property held in a block is listed by its name
only. The File Browser and the windows of frames use it, because a stacked image can carry many
megabytes of properties. `list_images` names the images of a file, also those that cannot be read, with
the reason.

### Threads

A whole image is read by several threads where its samples lie in the file without compression: FITS,
attached blocks of XISF, strips and tiles of TIFF. There are as many threads as cores, at most 16
(`reading_threads`), each with a file of its own. Compressed parts of a TIFF file are decoded by several
threads, each with a handle of its own; what they hold at once is at most an eighth of the image or
4 MiB. A file with larger parts is read by one thread. The subblocks of a compressed XISF block are
decoded in parallel. Every way gives the same samples; the tests compare them.

Each thread checks the size of the file when it opens it, and for compressed TIFF the layout too. If the
file has changed, the reading fails with `ImageIoError`. A change that keeps the size (and that layout)
is not noticed: the samples can then come partly from the old file and partly from the new one.

### Rows

`ImageRowReader` reads a range of rows with the samples `load_image` would give. If `direct()` is true, it
reads only these rows: FITS files and uncompressed attached XISF blocks. For every other file each read
decodes the whole image. Callers that read a file many times decode it once themselves; the commands
that combine frames do so in `FrameSet::decode_indirect_frames`
([Preprocessing](preprocessing.md)). A reader may be used from several threads.

### Previews

`ImagePreviewReader` takes every n-th row and column, or the mean of 2 × 2 cells of a colour mosaic. It
says how many bytes it will read and hold before it reads anything, so that a caller can decide whether
to load a preview by itself.

### Raw files

A library decodes raw files (`engine/src/io/raw_format.cpp`), with one exception: the pixels of most DNG
files are decoded by `engine/src/io/dng_mosaic.cpp`. Its header gives the reasons: the library leaves the
pixels of a damaged tile undefined without an error, misplaces the samples of some tiles, and reads
uncompressed strips as if they followed each other. The file reads uncompressed samples of 8 to 16 bits and
lossless JPEG (`engine/src/io/lossless_jpeg.h`), each tile at its own offset, and checks that it is whole.

What cannot be read is refused when the file is inspected, before anything is decoded: developed images,
several colours in one pixel, floating-point samples, other arrangements of pixels, sub-tile blocks and
interleaved rows in a DNG file, compressions for which the library has no decoder, and files for which the
library in use chose a decoder that does not suit them (`RawFile::check_decoder`).

- `ImageFileInfo::raw_bytes` is the size of the decoded numbers of the whole sensor. The memory estimate
  of a preview includes it. The DNG reader checks the library's memory limit before it allocates.
- Tiles are decoded on the threads of the context, with a check for cancellation between rows. The
  library's own loops run on them too, but only where the library was built with OpenMP, because only
  then does it guard its memory and its file.
- A thread passes the cancellation on to the library (`CancelWatch`). A decoder that does not look at it
  runs to its end.
- `file_decoder` gives the name and version of the library. The record of a preprocessing run includes it
  in the digest of a raw frame.

## Writing a file

`save_image` writes a temporary file next to the target and renames it at the end
(`save_through_temporary_file`). A failed save removes the temporary file and leaves the old one.

- **Checks.** `check_destination` refuses the extension of a raw file, and a file that is a raw file
  under any name. All writers of images, exports, projects, registration records and local normalisation
  data pass it.
- **Without replacing.** With `SaveOptions::replace_existing` off, the new file takes its name in one step
  that no other writer can come between: an exclusive rename or a hard link
  (`rename_without_replacing`). A file system that has neither gets an error.
- **Before the name.** `SaveOptions::before_publish` is called with the closed temporary file. If it
  throws, the target stays as it was.
- **Digest.** With `SaveOptions::digest` the file is read back for its SHA-256 before it gets its name.
  `Sha256` (`engine/src/external/sha256.h`) uses the instructions of the processor where it has them.

**Limited samples.** Each writer counts the samples that an integer format limits in the loop that
converts them (`quantize_counted`), so the count costs no pass of its own. `SaveResult::limited` returns
it, and the context gets one caution and the findings. The commands that write integer frames keep the
count for each frame. What the user sees is in
[Value ranges](../methods/value-ranges.md#what-starbench-reports).

**XISF.** A library writes the file. It has no display function, no weights of the channels and no
checksums, so `engine/src/io/xisf_format.cpp` adds these to the header on the way to the file and
moves the attached blocks. The checksum of the samples is taken as they pass and is put into the
header last. If a display function or checksums were added, the header is read back with the checks
of the reader, and the display function is compared. The numbers of the display function are
written in the shortest text that reads back as the same double.

### Progress and the disk

The progress of a save is a share of its expected time. FITS counts blocks of samples, TIFF strips, XISF
encoding and writing. `engine/src/io/save_progress.h` holds the costs per byte for a project and for a
digest, and how they were measured. The value 1 is reported after the rename.

A project goes to the disk in pieces of 64 MiB while it is written (`DiskPieces`), so that the wait is
spread over the writing. On Linux the writing of each piece is started and later waited for. Where the
system cannot write a part of a file, the final flush has all of it. The rules:

- Whether the system can write parts is asked while the file is still empty.
- After that, every failed call ends the save, also one that a signal interrupted. The system keeps the
  mark of a failed write with the open file, and the call that reports it can take the mark. A later
  flush would then report success.
- The flush promises what the system's call promises. On some systems it does not reach the device's own
  cache. The rename is not made durable, since the folder is not flushed.

### Saving in the program

`propose_save_file` and `with_save_extension` (`app/src/file_io.h`) make the name that Save As offers.
The session remembers the identity of its file (`file_identity`: size and times). If it has changed when
the image is saved, the program asks. If the target does not exist when the save starts, the file is saved
with `replace_existing` off, so one that appears meanwhile is not replaced.
`ImageSession::save_as` writes the composite it shows on a worker.
The last check of the target, the rename and the reading of the new identity form one section that only
one session enters at a time, so that other windows can compress their files meanwhile.

## Export

`export_image` writes the PNG and JPEG files that all parts of the program make. `export_pixels` prepares
the samples in this order: the channels a display shows, the display transfers or the scaling of data
numbers, the resampling to the longest side. The writer then rounds them to integers. The tests use
`export_pixels` as the reference.
The two libraries leave a function by a jump when they fail. So a function that calls them holds no
object with a destructor across the call, and callbacks catch exceptions before they return.

## The header

`starbench/header_keywords.h` treats the header as a list of records and applies edits to it. A
`HeaderEdit` is one operation. `read_header_edits` and `header_edits_text` convert between the list and
its text, which is the parameter of the process [Image Header](../processes/image_header.md). So a
step, an icon and a script keep the edits and not a copy of a header.

`apply_header_edits` runs the edits in order. One that cannot run stops them and leaves the header as it
was; the result names the edit and the reason. It also says for each record where it came from, which
the window marks. A record is checked with the code of the FITS writer and read back, so the rule and
the writer cannot drift apart. `records_written_by_writers` gives the records a writer will add, and
`image_properties` the typed facts Starbench holds about the image.

Commands that make one image from several take the header from `starbench/result_metadata.h`. Its comment
gives the rule for each kind of keyword, and [Header keywords](../formats/header-keywords.md) describes
the result.

## Statistics

`image_statistics` counts the finite samples of each channel and leaves out NaN and infinities. Sums run in
double precision in a fixed order. Median and MAD are exact, found by radix selection. So the values do
not depend on the number of threads. `StatisticsOptions` adds further values, a region, a mask and a
range. [Statistics](../procedures/statistics.md) describes the values,
[Robust statistics](../methods/robust-statistics.md) their formulas.

## Libraries

FITS is read and written by the engine alone, and so is the reading of XISF. libXISF writes XISF files,
libtiff reads and writes TIFF, LibRaw reads raw files. libpng and libjpeg-turbo write the exports, zlib
and zstd compress. [Building](building.md) names their versions and options, and
[Licensing](../licensing.md) their licences. A build without one of the formats still recognises its
files and says that the build does not support them.

## Adding a format

1. Add a value to `FileFormat` and its names in `format_name` and `format_extensions`.
2. Write the functions of a `FormatHandler`: signature, inspecting, reading, writing. Throw `FormatError`
   without the name of the file. Use `engine/src/io/sample_conversion.h` for integers, and report
   progress and stop at the cancellation of the context.
3. Give `open_rows` if single rows can be read. Return null for a file where they cannot.
4. Add the entry to the table in `engine/src/io/image_io.cpp`, behind the option of its library if it has
   one.
5. Test that the rows read alone, on one thread and on several have the same bits, and that damaged
   files give `ImageIoError`.

## Tests

| Test | What it covers |
|---|---|
| `tests/image_test.cpp` | the class and its metadata |
| `tests/image_io_test.cpp` | recognition, errors, replacing, cancellation, progress |
| `tests/fits_test.cpp`, `tests/tiff_test.cpp`, `tests/xisf_test.cpp`, `tests/raw_test.cpp` | the formats |
| `tests/row_reader_test.cpp` | rows against whole images |
| `tests/image_preview_test.cpp` | reduced copies |
| `tests/image_export_test.cpp` | the samples, tags and profiles of exports |
| `tests/colour_profile_test.cpp` | reading colour profiles, damaged and misleading ones included |
| `tests/saved_sample_range_test.cpp`, `tests/data_numbers_test.cpp` | counts of limited samples; data numbers |
| `tests/image_header_test.cpp` | edits of the header |
| `tests/statistics_test.cpp`, `tests/statistics_options_test.cpp` | statistics |
| `tests/sha256_test.cpp` | the digest, with and without the processor's instructions |
