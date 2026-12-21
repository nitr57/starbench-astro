<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Image files

This page holds text moved from the former documentation and is not rewritten yet.

## Images

<!-- MOVED FROM docs/architecture.md 1463-1497 -->

The display function (`DisplayFunction` in `starbench/image.h`) is how the image is meant to be
shown on the screen, as an XISF file stores it (the DisplayFunction core element of the XISF
Version 1.0 Specification, sections 8.5.6 and 11.9): for red (or grey), green, blue and lightness
a midtones balance m, shadows and highlights clipping points s and h, and a range expansion l
and r. A sample in 0..1 is clipped (0 below s, 1 above h, linear between; s itself when s
equals h), then the midtones transfer function maps 0, m and 1 to 0, 1/2 and 1, then the
expansion gives (y - l) / (r - l). The specification's ranges are 0 <= m, s, h <= 1 with s <= h,
l <= 0 and r >= 1, so the expansion maps 0..1 into 0..1 and lowers the contrast; all five
attributes are mandatory, and name, optional, is any Unicode text. The lightness component
applies to a display of the lightness (CIE L*) of a colour image; for a grey image the first
component is the grey, and green and blue do not apply. Other programs write a display function
when an image is saved with a screen stretch on. It is display metadata and lies outside the
pixel pipeline: it travels with the metadata from the reader
through the document (whose metadata it is part of, so that a change of it is a `set_metadata`
step) to the writer, and no process reads or changes it. The XISF reader returns it as the file
has it (a child of the Image element, or a top-level element the image names with a Reference),
the identity too; one that does not follow the specification (a mandatory attribute missing, not
four numbers, a value outside its range) is left out and the image is read without it, as the
specification asks of an element a reader cannot use. The XISF writer writes it when the image
has one, each number in its shortest text that reads back as the same double, so that it comes
back bit for bit; libXISF writes no display function, so its element is added to the header
libXISF writes on the way to the file, the attached blocks move behind the longer header, and
the result is read back through the reader's checks. A file without one is exactly what libXISF
writes. FITS and TIFF have no place for it: their writers ignore it and their readers never give
one. `starbench/display.h` converts between a display function and display transfers
(`display_transfers_of`, `display_function_of`; see "Display stretch" under Windows).

Image files are read and written with `load_image`, `save_image` and `inspect_image`. Reading
recognises the format from the file content, writing from the file name extension unless the format
is given. These rules hold for every format:

- **Integer samples** are divided by the full range of the stored type: 255 for 8 bits, 65535 for
  16 bits, 4294967295 for 32 bits and 2^64 - 1 for 64 bits. In FITS the division applies to the
  physical value after BSCALE and BZERO; signed and scaled data follow the same rule and can give
  values outside 0 to 1.

<!-- MOVED FROM docs/architecture.md 1525-1544 -->

- **Saving as integers** maps 0 to 1 onto the full range of the type, rounds to the nearest value,
  clamps values outside the range and stores NaN as 0. Saving as 32-bit floating point keeps every
  value. Since Starbench allows samples outside 0 to 1, a save that clamps says so, as a caution
  and not a question: each writer counts the samples it limits (above 1 with the highest, below 0
  with the lowest, infinite, without a value; `SampleRangeCount`, `starbench/sample_range.h`) in
  the loop that converts them, so the count costs no pass of its own; `save_image` returns it
  (`SaveResult::limited`) and, once the file has its name, reports it to the `ExecutionContext` it
  may be given: one caution (`stored_range_caution`) and findings of kind `stored` with the file's
  name and the sample format. `export_image` does the same for the integers of a PNG or JPEG file
  (`ExportResult::limited`, counted on the pixels written, after the transfers). Every caller gets
  it: the program's Save, Save As and Export add a sentence of their own to the message in the
  status line and a warning line in the console (`saved_samples_message`), never a dialog; the
  command line prints a `starbench-cli: warning:` line (convert, apply, header); Python's
  `save_image` gives a `UserWarning`; the MCP tool `save_image`, also with `background`, returns
  `sample_range` with kind `stored`. The frame tools that offer integer outputs (calibration,
  cosmetic correction, debayering) keep the count of each frame (`CalibratedFrame::limited`,
  `CosmeticFrame::limited`, `DebayeredFrame::limited`), which their windows, the command line,
  Python (the frame's `warnings`) and MCP (the frame's `sample_range`) show. The count
  rides in the loop that converts the samples to integers anyway (`quantize_counted`), so a save
  makes no second pass over the image.

<!-- MOVED FROM docs/architecture.md 1651-1696 -->

**Camera raw files** (`FileFormat::raw`, `engine/src/io/raw_format.cpp`) give one channel with the
mosaic of the visible area of the sensor. LibRaw opens the file. Starbench takes the samples
without rotation, white balance, subtraction of the black level or interpolation of colours.
A sample is the camera's number divided by 65535 whatever the bit depth. Darks or bias frames
take away the black level as for an astronomy camera. Where the camera stores numbers through a
curve or table, calibration needs the linear numbers they stand for. Each DNG exposure uses its
own `LinearizationTable` or, if absent, that of the first directory (IFD0). Without either table
the numbers are taken as stored.

Most raw formats begin like TIFF. Their extensions (`format_extensions`, including DNG, NEF and
ARW) tell them from developed TIFF files. CR2, CR3, CRW, RAF, ORF and RW2 have signatures of their
own. A CR2 named `light.tif` or `light.bin` still gives a FITS result in Local Normalisation and
the journal includes the LibRaw version in the digest of the input. Raw formats are read only
(`format_writable`). File › Save asks for another name and the frame tools default to FITS for
raw inputs. `check_destination` refuses a name with a raw extension and a file that begins like a
raw file under any name. Image writers, exports, projects, registration records and local
normalisation data all pass it.

The capture data become header keywords. INSTRUME gives the make and model, EXPTIME the exposure,
ISOSPEED and GAIN the ISO setting (frames are matched by GAIN). A setting of 65535 stands for a
higher one and gives neither keyword. READOUTM gives the bit depth, such as "14 bit", so that
frames taken at 12 and 14 bits, whose numbers have different scales, are grouped and matched
separately. DATE-LOC gives the camera's clock and DATE-OBS the time in UTC where the file gives
the offset. The date of the DNG file itself is that of its conversion. FOCALLEN and FOCRATIO come
from a lens that reports its aperture. Darks are matched by the temperature of the cooled sensor,
so the camera body's temperature is left out.

BAYERPAT gives the colours row by row from the first visible pixel. A Bayer cell gives four
letters even where the file repeats the cell. A sensor without colour filters has no entry.
A pattern of four places in one row is marked "(1x4)" and a CFALayout other than 1 is
named explicitly, so neither passes for Bayer. The 6 × 6 pattern of X-Trans has 36 letters.
Debayer refuses patterns it does not know. Preprocessing reports a problem for such lights while
Debayer is on (`FrameFacts::unknown_cfa_pattern`). Where lights would otherwise form one group,
those with a Bayer pattern, those without colour filters and those of each unknown pattern give
separate groups (`|CFA=` in the key, `colour_filters_of`). Bayer lights that begin at another
colour stay together. Stacks are split and named in the same way, since the registered images of a
debayered and another group do not fit each other. Registration resamples a mosaic across its
filters, so `register_frames` and `align_image` take BAYERPAT out of their results and say that
they are grey. The plan says so too where Debayer is off. Drizzle Integration takes the colours of
Bayer mosaics from the frames themselves.

`list_images` lists the exposures of a series such as a burst or pixel shift. In a DNG file they
are the single-sample images of the first image's size, bit depth and photometric interpretation,
even with directories of other sizes between them. The halves of a dual-pixel sensor are not
separate exposures. The program opens each exposure in its own window. Frame tools and
preprocessing take the first, and the plan warns of further images in lights and raw frames.

## Sample values

<!-- MOVED AND REWORDED FROM docs/architecture.md 1498-1510; 1511-1514 segments 2 reworded, 3; 1515-1524 -->

- **Floating-point samples** are taken as they are stored, without rescaling. Where the program,
  `starbench-cli` (convert, apply) and Python's `load_image` open a file for the user, they then
  apply `scale_data_numbers` (`starbench/data_numbers.h`): when more than half of the finite
  samples lie above 1, the samples are data numbers (counts of 0 to 65535, as some programs and
  capture software write them) and every sample is multiplied by 1/65535, in double precision and
  rounded once. The factor is fixed, never taken from the extremes, so that the zero point and the
  linearity stay; samples above 65535 stay above 1 and negative ones negative. DATAMIN and DATAMAX
  follow the samples, a HISTORY keyword records the scaling (PEDESTAL stays in data numbers, as
  calibration reads it), so the header saved with the image stays true. The console and status
  line (the error stream, a Python `UserWarning`) say what was done; Edit › Settings › Files,
  `--as-stored` and `as_stored=True` keep the samples as stored. The rule is that of calibration's
  `detect_data_numbers` (`data_numbers_by_count`, one function for both), so a few samples above 1
  (an image composed for a high dynamic range, overshoots of a sharpening) leave an image as it is.
A scale by the extremes would move the zero point with the darkest
  sample. Other full scales (255, 4095, 16383) were considered: 12- and 14-bit cameras write
  their counts scaled to 16 bits in most capture programs, DATAMAX is written by some programs as
  the full scale and by others as the largest sample, and the original BITPIX of a converted file is
  not recorded, so none of them can be told reliably; 1/65535 keeps such data linear and below 1,
  only darker. The processes that assume 0 to 1 (`ProcessDeclaration::assumes_unit_range`: the
  stretches, Curves, Dynamic Range Compression) refuse an image with a channel in data numbers
  with Auto Stretch's message (`require_unit_range`, before anything is computed), except as
  adjustment layers, which take the composite below them as it is
  (`ExecutionContext::composite`); the display
  stretch shows such an image as the scaled one would look, and the histogram's line says that most
  samples lie above 1.

## Reading files

<!-- MOVED FROM docs/architecture.md 1579-1630; 1631-1649 segment 1 -->

`inspect_image_header` gives what `inspect_image` gives, without the ICC profile, from the header
alone. For XISF it reads the XML header with the engine's own parser and decodes no data block;
properties are listed with their values where the header holds them, and by name where a data
block holds them, which is never decoded: masters of other programs carry large attached
properties, and decoding them would make a header read of such a file cost as much as reading a
good part of it. The tests compare both for files libXISF wrote, files the engine wrote and
hand-built ones. The File Browser and the windows of frames read headers this way.

Each format is one entry in a table in the engine: its name, extensions, a check of the file
signature, and functions to inspect, read and write. FITS is implemented from the FITS Standard 4.0
without any library. XISF is read by the engine's own code (`engine/src/io/xisf_header.h`: the
header, its XML and the data blocks, with zlib and zstd for those codecs and its own LZ4 block
decoder, the subblocks of a compressed block decoded in parallel). For ordinary XISF images
libXISF writes the chosen sample format with optional lossless compression (byte shuffling
and zstd, or zlib if a system libXISF lacks zstd). The [project writer](project.md)
streams the optional compressed composite directly through zstd.
TIFF is read and written through libtiff; the raw files of cameras are read through LibRaw (see
Camera raw files below). A block's checksum (section 10.5: SHA-1, SHA-256,
SHA-512, SHA3-256 and SHA3-512, by the engine's own hash functions in `io/sha_digest.h` after
FIPS 180-4 and FIPS 202) is verified over the block as stored before it is decoded; a block that
does not match fails with `ImageIoError` naming it. A data block in a place the reader does not
support (a `url()` or `path()` location, an encoding other than base64, an unknown codec or
checksum algorithm) makes only its own element unavailable, as section 7 of the specification
asks: an image with such a block cannot be read, a property or an ICC profile with one is left
out, and the rest of the file is read. A data block whose position and size do not fit the file
(running past its end, or starting within the header) fails with `ImageIoError`. Floating-point
samples are taken as stored whatever the bounds attribute says, but as they are read they are
counted against it (0 to 1 without one): infinite samples, and finite ones more than 2^32 widths
of the bounds beyond them, cannot be what the file declares (no honest overshoot and no unscaled
data of up to 32 bits come near; bytes read one place off, as from a block written a byte early,
give such values for about a third of the samples). Samples without a value do not count, since
calibrated frames hold them where the flat was too low; infinite ones always count, and Float64
samples are compared before they are narrowed. `load_image` then reports one caution
through its context, with the count and share, the bounds and the range of the samples and that
the file may be damaged and should be written again, and `ImplausibleSamples` as findings; the
count is made by the reading threads on each block while it is in the cache, and adds a few per
cent at most to the time an uncompressed master takes to load, nothing measurable to a compressed
one. Calibration puts it among
the remarks of a master or as the first remark of a light, the program's Open in the console, the
command line on its error stream. Where an image names its exposure by a property only, the reader
gives it as a keyword with the comment "from the property" and the property's name: XISF 1.0
(11.5.3.4) defines Instrument:ExposureTime as the total effective exposure time, so
Instrument:FrameExposureTime, which masters of other programs carry for the exposure of one frame,
gives EXPTIME and wins, or DIT beside a TEXPTIME of the file (a total, beside which EXPTIME is the
total too); Instrument:ExposureTime alone gives EXPTIME for a single frame and TEXPTIME
for an integration (NCOMBINE above 1, else an imageType of a master), which then has no exposure of
one frame. A keyword that is empty, not a number or not finite gives no exposure and hides none: the
next keyword of the name is read. A negative exposure property counts as none. An XISF unit can
hold several images: `list_images` lists
them (index from 0, id, size, or why one cannot be read), and `LoadOptions::image`,
`inspect_image` and `ImageRowReader` take the index; each image comes with its own keywords, ICC
profile, display function and properties. A Starbench project (`docs/formats/project.md`) is an XISF
file whose one image is the composite; `load_image` reads that, and `read_project` the layers.

## File formats

<!-- MOVED FROM docs/architecture.md 11241-11242 -->

FITS, XISF and TIFF, and the raw files of cameras for reading. XISF is implemented from its
published specification or through libXISF.
