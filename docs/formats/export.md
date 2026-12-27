<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Export

An export is a PNG or JPEG file (`.png`, `.jpg`, `.jpeg`) with a picture of the image, for sharing. It is
written by File › Export… of the program, by `starbench-cli convert`, by Python's `save_image` and by the
MCP tool `save_image`. Starbench cannot open these files. To go on working with an image, save it as one of
the [image files](image-files.md) or as a [project](project.md).

## Format

| Property | PNG | JPEG |
|---|---|---|
| Bits per sample | 8 or 16; 8 by default | 8 |
| Colours | grey or RGB | grey or RGB |
| Compression | lossless, not interlaced | baseline, quality 1 to 100, 92 by default |
| Resolution of the colours | full | full from quality 90 (4:4:4), halved in both directions below (4:2:0) |
| Largest side in pixels | that of the format | 65500 |
| Colour space | sRGB [S5], as an `sRGB` chunk (perceptual) with `gAMA` and, for colour, `cHRM` [S1] | sRGB [S5], as an ICC profile in `APP2` markers [S4] |
| Text | a `tEXt` chunk [S1], `Software`: `Starbench` and the version | a comment, the same text |

Small stars keep their colour only if the colours have their full resolution. That is why it changes at
quality 90.

No header keyword, ICC profile of the image or property goes into the file: FITS headers name observers,
sites and instruments. The only text is the program and its version (a PNG tEXt "Software", a JPEG
comment).

### The ICC profile of a JPEG file

Starbench makes the profile itself; it is the same in every file of its kind. It is a display profile of
version 2.4 [S4] with the white point D50. For colour it holds the primaries of sRGB, adapted to D50 by the
Bradford transform. For grey it holds only the tone curve. The curve is that of sRGB as a table of 1024
points. A PNG file has no ICC profile, since the format does not allow one beside the `sRGB` chunk [S1].

## Writing

The picture is made in these steps:

1. **Channels.** An image with one or two channels gives a grey picture from the first. An image with more
   gives a colour picture from the first three. In the program and the MCP server the layers are flattened
   first.
2. **Brightness.** With **As shown**, the display stretch is applied, so that the file looks like the
   window. Only the program and the MCP server (`as_shown`) offer this. Otherwise the samples stay as they
   are, and an [image in data numbers](../methods/value-ranges.md#images-in-data-numbers) is divided by
   65535.
3. **Size.** With a longest side, the picture is [resampled](../processes/resample.md) to it, and the other
   side follows in proportion. The longest side is from 1 to 65535, for JPEG to 65500.
4. **Whole numbers.** Samples are multiplied by 255 or 65535 and rounded to the nearest. Values below 0 and
   NaN become 0, values above 1 the largest number. Starbench
   [reports](../methods/value-ranges.md#what-starbench-reports) how many were changed.

The samples are taken as sRGB. A linear image exported without its display stretch therefore looks very
dark. The export neither applies nor writes a colour profile of the image. If the profile of a colour image is
not sRGB, the colours of the file are wrong. A warning then names the profile: in the console and the status
line of the program, on the command line, in Python, and as a note in the answer of the MCP server. The file is
written all the same. If the warning advises it, apply [Convert to sRGB](../processes/convert_to_srgb.md) to
the stretched image and export again. Some profiles cannot be converted, such as those for CMYK or with tables. The warning then gives
the reason, and the image has to be converted in the program it comes from. An image with one or two channels
gets no warning, since a grey picture has no colours to convert.

PNG files are encoded as [S2] describes and JPEG files as [S3] does. The file is written under a temporary
name and then renamed, so a failed export leaves an existing file as
it was.

### Options

| Option | Program | `starbench-cli convert` | Python `save_image` | MCP `save_image` |
|---|---|---|---|---|
| PNG or JPEG | by the extension | by the extension | `format`: `png` or `jpeg`; without it by the extension | by the extension |
| Bits | Bits per sample | `--samples u8`, `u16` | `samples` | `sample_format` |
| Quality of a JPEG file | Quality | `--quality` | `quality` | `quality` |
| Longest side | Longest side | `--longest-side` | `longest_side` | `longest_side` |
| Display stretch | As shown | no | no | `as_shown` |

The extensions are `.png`, `.jpg` and `.jpeg`. The window adds one to a name without it. Elsewhere, without
`format`, a name with another extension is not an export: the image is saved as an
[image file](image-files.md), or refused if the extension is not known.

### What is refused

Refused before anything is written are:

- samples other than `u8` or `u16` for PNG (`uint8` or `uint16` in the MCP server) and other than 8 bits
  for JPEG
- a quality outside 1 to 100, or a quality for a PNG file
- a longest side out of the range above

| Case | Message |
|---|---|
| JPEG with more than 65500 pixels on a side | "A JPEG file holds at most 65500 pixels per side; this image has N. Give a longest side." |
| image without pixels | "An empty image cannot be exported." |

## Sources

- [S1] W3C, Portable Network Graphics (PNG) Specification, Third Edition, 2025,
  <https://www.w3.org/TR/png-3/>. Used for: the chunks `sRGB` (section 11.3.2.5), `gAMA` (11.3.2.2), `cHRM`
  (11.3.2.1) and `tEXt` (11.3.3.2 and 11.3.3.1).
- [S2] libpng manual, <http://www.libpng.org/pub/png/libpng-manual.txt>. Used for: writing PNG files with
  libpng.
- [S3] libjpeg-turbo, `libjpeg.txt` of its source. Used for: writing JPEG files with libjpeg-turbo.
- [S4] International Color Consortium, ICC.1:2001-04, File Format for Color Profiles,
  <https://www.color.org/ICC_Minor_Revision_for_Web.pdf>. Used for: the profile (sections 6.1 to 6.5,
  annexes A.3.1.1 and E.1.2) and its place in a JPEG file (annex B.4).
- [S5] IEC 61966-2-1:1999, Multimedia systems and equipment, Colour measurement and management, Part 2-1:
  Default RGB colour space, sRGB. Used for: the primaries and the tone curve.
