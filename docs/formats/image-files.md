<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Image files

This page says which image files Starbench opens and saves, how it turns their samples into an image,
and what of an image each format keeps. The formats themselves are defined by their
[specifications](#sources). Pictures for sharing are on the page [Export](export.md), files with layers
on the page [Project files](project.md).

## File formats

FITS, XISF and TIFF, and the raw files of cameras for reading. XISF is implemented from its
published specification or through libXISF.

## Names and recognition

| Format | Extensions | Opened | Saved |
|---|---|---|---|
| FITS | `.fits`, `.fit`, `.fts` | yes | yes |
| XISF | `.xisf` | yes | yes |
| TIFF | `.tif`, `.tiff` | yes | yes |
| Camera raw | `.dng`, `.cr2`, `.cr3`, `.crw`, `.nef`, `.nrw`, `.arw`, `.sr2`, `.raf`, `.orf`, `.rw2`, `.rwl`, `.pef`, `.srw`, `.3fr`, `.iiq`, `.erf` | yes | no |

**When a file is opened,** its content decides and not its name. There is one exception: most raw files
begin like TIFF files. Such a file is read as a raw file if it has the extension of one. A file with such
an extension that begins like none of the formats is read as a raw file too. A raw file with a beginning
of its own is recognised under any name. Anything else is refused: "unknown file format (not a FITS,
XISF, TIFF or camera raw file)".

**When a file is saved,** the extension decides, unless the format is chosen. Capitals and small letters
are alike. XISF, TIFF and camera raw files are parts that a build of Starbench can leave out. Such a
build says that it "was built without" the support.

Messages about a file begin with its path.

## What a file keeps

This table is about saving an image and opening the file again.

| Part of the image | FITS | XISF | TIFF |
|---|---|---|---|
| Samples as 32-bit floating point | exact, NaN and infinity too; see [images in data numbers](#opening-samples) | the same | the same |
| Samples as integers | [cut and rounded](#saving-samples) | the same | the same |
| Channels | any number | any number | 1 or 3; others are refused |
| Header keywords | yes, with the [limits of a FITS record](#fits) | yes, with [limits](#xisf) | **no** |
| Astrometric solution | yes, as keywords | yes, as keywords | **no** |
| Weights of the channels | as keywords | as keywords and as a property | **no** |
| Colour filter pattern of a raw frame | as the keyword `BAYERPAT` | as the keyword `BAYERPAT` | **no** |
| Colour profile (ICC) | **no** | yes | yes |
| Display function | **no** | yes | **no** |
| Layers, masks, selection, history | **no** | only in a [project](project.md) | **no** |

The command line and Python say after a save what the format does not hold of this image, and which
format does: "TIFF does not hold 11 header keywords and the astrometric solution; save as FITS or XISF
to keep them." The command line does so with a warning line and the exit status of a success, Python with a
`UserWarning`. The same is said of keywords that are cut, of characters that are replaced and of the other
[limits of a FITS record](#fits). Exports to PNG and JPEG and the commands that write frames or stacks say
nothing. The window says it in the status line and as a warning in the console, once for an image until the
loss or the format changes, and the MCP tool `save_image` returns it as `notes`. For an image with layers the
window asks first, see [Opening and saving](../user/opening-and-saving.md). Steps that write
frames, such as Calibration and Integration, need the header and write FITS and XISF only.

Some parts of a file are lost as soon as Starbench opens it, because they never become part of the image:

- **FITS:** all further images, tables and other extensions of the file, and with them their keywords. If
  the first header has no image, the keywords of the first header.
- **XISF:** the id of the image, properties, previews and thumbnails, resolution, orientation and
  bounds. What is taken from properties is listed [below](#xisf).
- **TIFF:** all further images, channels beyond grey or RGB, and all tags apart from the colour profile.
- **Samples with more than 32 bits** and 32-bit integers are rounded to 32-bit floating point.

If you save such an image over its file, these parts are gone from the file. What happens then depends on
where you save:

- **The window** says so in its question whether to replace the file, when that file holds several images or
  tables beside its image, whether the image came from it or not, and when it is another Starbench project.
  Images are counted in XISF, FITS and TIFF files. Export asks only whether to replace the file.
- **The MCP tool `save_image`** replaces a file only with `overwrite`, and one with several images or tables
  not even then. With `overwrite` it replaces a Starbench project.
- **`starbench-cli convert`, `apply`, `solve`, the images of `illumination` and `aberration`, and Python's
  `save_image`** replace an existing file without asking, but not one that holds several images, or tables
  beside its image: "the file holds 2 images and 1 table, and saving would replace everything in it with one
  image; choose another file name". A Starbench project is refused likewise: "the file is a Starbench project,
  and saving would replace its layers with one image; choose another file name". Nothing is written then.
  `save_project` in Python replaces a project.
- **Any other part** that was in the replaced file is named after the save: "the file that was replaced also
  held 57 properties and the resolution, now lost. Save under another name to keep such a file." The window
  says it in similar words, for the layers of a project it replaced too.

The same checks protect a file whose format Starbench recognises but whose header it cannot
inspect, for example a FITS file whose first image has four axes.

In a FITS file, an extension with an image of two axes or more counts as an image, compressed or not. The
channels of a colour image are one image. In a TIFF file every page counts, except those marked as a reduced
copy. An extension that cannot be read ends the count.

Code: `engine/src/io/format_notes.cpp`, functions `format_losses`, `saving_notes` and
`check_replaces_one_image`; `app/src/save_losses.cpp`, functions `format_loss_texts` and `replacing_text`.

## Samples

An image in Starbench has 32-bit floating-point samples, with 0 for black and 1 for white.
[Value ranges](../methods/value-ranges.md) gives the formulas.

### Opening samples

- **Integers** are divided by the largest number of their type: 255, 65535, 4294967295 or
  2<sup>64</sup> - 1. Signed integers are divided by the same number and can give negative samples.
- **Floating-point samples** are taken as stored.
- **Images in data numbers:** if more than half of the finite samples of a floating-point image are above
  1, every sample is multiplied by 1/65535, with a message. The program does this when it opens a file, as
  do `starbench-cli convert` and `apply` and Python's `load_image`. `DATAMIN` and `DATAMAX` follow, and
  `HISTORY` records it. It can be [switched off](../methods/value-ranges.md#images-in-data-numbers). The
  steps that work on lists of frames and `starbench-cli stats` do not do this.

### Saving samples

The samples can be `u8`, `u16`, `u32` (integers without a sign) or `f32` (32-bit floating point), which
is the default. The window offers `u16` and `f32`. Saving as integers multiplies by the largest number of
the type and rounds to the nearest. Values below 0 and NaN become 0, values above 1 the largest number.
The file is written all the same, and Starbench
[reports](../methods/value-ranges.md#what-starbench-reports) how many samples were changed.

### Replacing a file

A file is written under a temporary name in the same folder and then renamed. If writing fails, the old
file stays. Where a file is not to be replaced, an existing one stops the save: "the file exists and is
not to be replaced".

## FITS

FITS files follow the FITS Standard [S1].

**What is read.** The image of the first header, or if that has none, the first image extension with
data. The keywords come from the header of this image alone.

- Samples of 8, 16, 32 and 64-bit integers and 32 and 64-bit floating point. `BSCALE` and `BZERO` are
  applied first. Integers equal to `BLANK` become NaN.
- Two axes, or three with the channels as the third. Further axes of length 1 are ignored.
- `ROWORDER` with `BOTTOM-UP` [S2] turns the rows round, and the astrometric solution with them. A solution
  that cannot be read is then removed. Without `ROWORDER`, or with another value, the first row of the
  file is the top row. Calibration, the combination of masters and Cosmetic Correction find the order
  of such a master themselves; see [Calibration](../procedures/calibration.md#inputs).

**What is refused.**

| File | Message |
|---|---|
| header without its end, or data cut short | "the primary header has no END record (truncated or damaged file)", "the file is truncated: …" |
| `SIMPLE` is `F` | "the file declares SIMPLE = F: …" |
| compressed image | "tile-compressed FITS images are not supported" |
| random groups | "random-groups data are not supported" |
| one axis, or more than three | "one-dimensional data are not supported (NAXIS = 1)", "data with N axes are not supported (only 2 or 3)" |
| no image | "the file contains no image data" |

**What is written.** One header and one image without extensions, the top row first, channel after
channel. The header starts with the
[records of the file](header-keywords.md#records-of-the-file); the keywords of the image follow in their
order.

- Characters outside the printable ASCII range become `?`.
- Long texts go on in `CONTINUE` records. The texts of `DATE-OBS`, `ORIGIN`, `TELESCOP`, `INSTRUME`,
  `OBSERVER`, `OBJECT`, `AUTHOR`, `REFERENC`, `BUNIT` and `EXTNAME` may not, and are cut to 68 characters.
- A comment beside a number is cut where its record ends.
- A number that is infinite or NaN is written as a keyword without a value.
- A keyword whose name breaks the rules is left out.

The window [Image Header](../processes/image_header.md#limits) refuses edits that would run into the last
four. Keywords read from a file, a FITS file too, or set in Python can run into them. The command line and
Python then name the keywords after the save.

## XISF

XISF files follow the XISF specification, version 1.0 [S3].

**What is read.** Files that hold everything in one piece, with grey or RGB images and any further channels,
as integers of 8 to 64 bits without a sign or as 32 or 64-bit floating point. Channels may be stored one
after the other or pixel by pixel, in either byte order.

| Part of the file | What becomes of it |
|---|---|
| `FITSKeyword` | a [header keyword](header-keywords.md), without the records of the file |
| `ICCProfile` | the colour profile, kept as it is; [Convert to sRGB](../processes/convert_to_srgb.md) converts the samples by it |
| `DisplayFunction` | the [display function](#the-display-function) |
| `ColorFilterArray` | the pattern, if it is one of 2 × 2 pixels; it counts before `BAYERPAT` |
| Property `PCL:ImageWeight` | the [weights](../methods/frame-weights.md#stored-weights) of the channels, as keywords; written again from them |
| Properties `Instrument:FrameExposureTime`, `Instrument:ExposureTime` | the [exposure](header-keywords.md#exposure-from-xisf-properties), if no keyword gives it |
| Property `XISF:CreationTime` | shown as the time of writing |

- **Data blocks** may be attached, inline or embedded (both as base64), and compressed with zlib, LZ4,
  LZ4-HC or zstd, with or without byte shuffling and in several parts.
- **Checksums** (SHA-1, SHA-256, SHA-512, SHA3-256, SHA3-512) [S5] are checked before a block is used. A wrong
  one is refused: "the data block of … does not match its checksum (damaged file)".
- **A block that Starbench cannot reach or decode,** for example one in another file, makes only its own
  element unreadable. An image without its samples is refused; a profile or property is left out.
- **Refused** are complex samples, the colour space CIE L\*a\*b\*, images with other than two dimensions,
  and blocks that lie outside the file.

**Damaged samples.** Floating-point samples are compared with the bounds the file declares, or with 0 to 1
if it declares none. If samples are infinite, or farther outside than 2<sup>32</sup> times the width of
the bounds, the image is loaded as it is, with a warning that "the file may be damaged and should be
written again".

**Several images.** An XISF file can hold several. The program opens each in its own window; with more than
8 it first asks "Open each of them in a window of its own, or only the first?". On the command line
`--image` takes the id or the number, counted from 0; without it the first is taken. Steps that work on
lists of frames take the first image, and Preprocessing warns about the others. An image that cannot be read
does not keep the others from being opened.

**What is written.** One image, channel after channel, little-endian: grey for one or two channels, RGB
for three and more, the channels beyond being alpha channels. With it go the keywords, the colour profile,
the display function and the weights. The image type of the file follows `IMAGETYP`. Characters outside
the printable ASCII range in keywords become `?`, as in FITS, but texts and comments are not cut. A keyword
whose name breaks the rules is left out, and a number that is infinite or NaN is written without a value;
the command line and Python name such keywords after the save.

**Compress losslessly** in Save As compresses the samples with zstd and byte shuffling, or with zlib if
the build has no zstd. The command line and Python write without compression.

**Add checksums**, beside it and off by default, gives each data block (the samples, the colour profile and
the weights) a SHA-256 checksum [S5] of its bytes as stored, compressed if they are. A file damaged later is
then refused when it is read, as said above, instead of giving wrong samples. Header keywords are not covered.
`--checksums` of `starbench-cli convert` and `apply`, and `checksums=True` of `save_image` in Python, do the
same. Writing and reading take a little longer.

### The display function

The display function says how the image is meant to be shown [S3]; no sample is changed by it. It has five
attributes, `m`, `s`, `h`, `l` and `r`: the midtones balance, the clipping points of shadows and highlights,
and the lower and upper end of the expanded range. Each holds four numbers separated by colons, for red (or
grey), green, blue and lightness.

```text
<DisplayFunction m="0.01:0.01:0.01:0.5" s="0.002:0.002:0.002:0" h="1:1:1:1" l="0:0:0:0" r="1:1:1:1"/>
```

- `m`, `s` and `h` lie from 0 to 1, with `s` not above `h`; `l` is 0 or less, `r` is 1 or more. An element
  that breaks this is left out, and the image is read without it. An image with such a function cannot be
  saved: "the display function cannot be written: a parameter lies outside its range".
- The numbers are written so that they read back exactly.
- `name` is optional. Starbench writes `Starbench display stretch set by hand` for a stretch set by hand and
  `Starbench display stretch per channel` for channels stretched apart, and opens the image that way again.
- The part for the lightness is kept but not shown.

When the program uses and saves it stands under
[Display stretch](../procedures/display_stretch.md#in-xisf-files). `starbench-cli convert` keeps the function
of an XISF file.

## TIFF

**What is read.** The first image of the file, classic TIFF [S4] or BigTIFF, in strips or tiles, in
either byte order. Grey images and RGB; samples of 8 to 64-bit integers with or without a sign and
32 or 64-bit floating point. A grey image that stores white as 0 is turned round; with signed
integers it is refused. The orientation in the file is applied. Compressed files are read if the
build has the decoder; otherwise the message is "the compression … is not supported by this build".

Samples of other widths, such as 1 or 12 bits or 16-bit floating point, are refused: "… samples are not
supported; supported are 8, 16, 32 and 64-bit integers and 32 and 64-bit floating point". So are complex
samples.

Other colour models, such as palettes or CMYK, are refused: "the photometric interpretation … is not
supported; only greyscale (MinIsBlack, MinIsWhite) and RGB images are". Channels beyond grey or RGB, such as
an alpha channel, are left out; a message comes only when the file is [replaced](#what-a-file-keeps).

**What is written.** One image without compression, grey or RGB, with the colour profile. Above 4 GiB the
file is a BigTIFF. Other numbers of channels are refused: "TIFF files hold greyscale (1 channel) or RGB (3
channels) images; this image has N channels".

## Camera raw files

A raw file gives one channel with the visible area of the sensor, the top row first. Each sample is the
number the camera stored, divided by 65535 whatever the bit depth. If the camera stored its numbers through
a curve or table, the linear numbers are restored first. The black level is not subtracted, and there is no
white balance, no interpolation of colours and no rotation. Darks or bias frames take the black level away.

The capture data [S6] become keywords:

| Keyword | From the file |
|---|---|
| `INSTRUME` | maker and model |
| `EXPTIME` | exposure in seconds |
| `GAIN`, `ISOSPEED` | ISO speed; neither if the file gives 0 or 65535, which stands for a higher speed |
| `READOUTM` | bit depth, such as `14 bit`, so that frames of different depth are kept apart |
| `DATE-LOC` | start of the exposure on the clock of the camera |
| `DATE-OBS` | the same in UTC, if the file gives the offset |
| `FOCALLEN`, `FOCRATIO` | focal length in mm and focal ratio, if the lens gives its aperture |
| `BAYERPAT` | colours from the first visible pixel, row by row |

- **Pattern:** a Bayer sensor gives four letters. An array of 6 × 6 gives 36, a pattern in one row the
  addition `(1x4)`, an unusual layout in a DNG file its number. A sensor without colour filters gives no
  `BAYERPAT`.
- **Date:** the date that a converter wrote into a DNG file is not used. A DNG file without a
  date of the exposure gives neither `DATE-LOC` nor `DATE-OBS`.
- **Temperature:** that of the camera body is not taken over, since it is not that of a cooled sensor.
- **Several exposures** in one file open and count as several images like those of an XISF file. These are
  the images of a `.dng` file that have the size and form of the first, the exposures of a series in a
  `.cr3` file, and those of a pixel shift in a `.pef` file. The halves of a dual-pixel sensor do not count as
  exposures. Of any other raw file only the first image is read.
- **Refused** are sensors with several colours in one pixel, files whose image is already developed (linear
  DNG), floating-point raw files, other arrangements of the pixels, files in a compression that cannot be
  decoded, and damaged files.

Raw files are never written or replaced. A name with a raw extension is refused: "camera raw files can only
be read, not written". So is a raw file under another name: "this is a camera raw file under another
extension, which is never replaced; choose another file name".

## The colour pattern of a raw frame

When a raw colour frame is opened, `BAYERPAT` is set to the colours of its pixels as they lie in the image,
the top row first. Saved files keep it so. The window, the commands that read one image and write another,
such as `starbench-cli convert` and `apply`, and Python's `load_image` all do this:

- **A pattern given by `ColorFilterArray`** in an XISF file becomes `BAYERPAT`, also where the file has another
  `BAYERPAT`.
- **A FITS file with `BOTTOM-UP` rows** is loaded with the top row first, and `BAYERPAT` is moved with the rows.

`XBAYROFF` and `YBAYROFF` are then counted in and removed. A keyword that names the pattern already stays as
it is.

The results that [Make Master](../procedures/masters.md),
[Cosmetic Correction](../procedures/cosmetic_correction.md),
[Local Normalisation](../procedures/local_normalisation.md) and [Integration](../procedures/integration.md)
make of raw frames name the pattern in the same way, and so does a superbias. An integration of a part of the
frames moves it to the corner of that part; it leaves a pattern that is no Bayer pattern as the header has it.

Code: `engine/src/io/opened_image.cpp`, function `name_cfa_pattern_as_loaded`.

## Sources

- [S1] IAU FITS Working Group, Definition of the Flexible Image Transport System (FITS), Version 4.0, 2018.
  Used for: FITS files.
- [S2] The convention for the row order that Siril and N.I.N.A. document publicly: Siril
  documentation, "Orientation of FITS images",
  https://siril.readthedocs.io/en/stable/file-formats/FITS.html; N.I.N.A. documentation,
  https://nighttime-imaging.eu/docs/master/site/advanced/file_formats/fits/. Used for: `ROWORDER`.
- [S3] XISF Version 1.0 Specification, revision 2 (version 1.02, October 2026). Used for: XISF files;
  sections 8.5.6 and 11.9 for the display function, 10 for data blocks, compression and checksums.
- [S4] TIFF, Revision 6.0, 1992. Used for: TIFF files.
- [S5] NIST, FIPS 180-4 and FIPS 202. Used for: the checksums.
- [S6] CIPA DC-008-Translation-2019, "Exchangeable image file format for digital still cameras:
  Exif Version 2.32", Camera & Imaging Products Association, 2019. Used for: the capture data of
  camera raw files.
- Libraries: libXISF writes XISF files, libtiff reads and writes TIFF files, LibRaw reads camera raw files,
  zlib and zstd decode compressed blocks.
