<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Export

This page holds text moved from the former documentation and is not rewritten yet.

## Export to PNG and JPEG

<!-- MOVED FROM docs/architecture.md 11246-11297 -->

`export_image(image, path, options, context)` (`starbench/image_export.h`,
`engine/src/io/image_export.cpp`) is the one entry point behind File › Export of the program,
`starbench-cli convert` to a .png, .jpg or .jpeg file, Python's `save_image` to such a file and the
MCP tool `save_image` with such a path. It writes a picture for sharing, not an image the program
works on: nothing reads these files back, and they are not formats of the table above. What it
writes, in this order (`export_pixels`, which the tests use as the reference):

- The shown channels, as the display shows them (`display_channel_count`): grey for one or two
  channels (the first), colour from the first three otherwise.
- With `options.transfers` (one `DisplayTransfer` per shown channel), the display's
  transformation of `display_values` ("As shown": the program passes the display stretch the
  window applies to the document's state, `ImageView::document_display_stretch`, through the
  function the window itself draws with, so that the file is what the window shows); without,
  the samples as they are, and an image in data numbers (`starbench/data_numbers.h`) divided by
  65535 first, which `ExportResult::data_numbers` reports.
- With `options.longest_side`, the process `resample` (interpolation `auto`) to that longer side,
  the other side in proportion; after the transfers, as the display transfers and then reduces.
- Integers by the rounding of the other writers (`detail::quantize`): values outside 0 to 1
  clipped, NaN 0, rounded to the nearest. PNG 8 or 16 bits (big-endian, as PNG stores them), JPEG
  8 bits.

The samples are taken as sRGB and the file says so. PNG carries an sRGB chunk (rendering intent
perceptual) with the gAMA and cHRM chunks PNG recommends beside it for readers without sRGB
support (cHRM only for colour), and no iCCP, which PNG forbids together with sRGB. JPEG carries
an ICC profile in APP2 markers (ICC.1 annex B.4): untagged JPEG files are shown as sRGB by most
viewers, but a colour-managed viewer on a wide-gamut screen may show them unmanaged, and a
profile of about 2 KiB removes the doubt. The profile is made by Starbench's own code
(`engine/src/io/icc_profile.{h,cpp}`) from the numbers of IEC 61966-2-1: an ICC version 2.4
display profile with the sRGB primaries adapted to D50 by the Bradford transform, the D50 white
point and a tone curve of 1024 points; a grey image gets a grey profile with the same curve. Its
bytes are the same in every build (a fixed date), and the tests parse it. JPEG uses quality 92 by
default with Huffman tables optimised for the image; from quality 90 up the chroma keeps its full
resolution (4:4:4), since stars of one or two pixels lose their colour at 4:2:0, below 90 it is
halved in both directions (4:2:0), as most JPEG files are. No header keyword, ICC profile of the
image or property goes into the file: FITS headers name observers, sites and instruments. The
only text is the program and its version (a PNG tEXt "Software", a JPEG comment).

The file is written under a temporary name and renamed, as the other writers do. libpng and
libjpeg-turbo leave by longjmp on an error, so the functions that call them hold no object with a
destructor across the calls; their callbacks catch C++ exceptions before they hand an error to the
library. An installed libjpeg is taken only if it is libjpeg-turbo (`LIBJPEG_TURBO_VERSION` in
`jconfig.h`); otherwise the pinned release is built, as a separate CMake project
(`ExternalProject`), since libjpeg-turbo does not support being added as a subdirectory, without
its SIMD code, which needs an assembler.

Sources: W3C, Portable Network Graphics (PNG) Specification, Third Edition, 2025, sections
11.3.2.5 (sRGB), 11.3.2.2 (gAMA), 11.3.2.1 (cHRM), 11.3.3.2 and 11.3.3.1 (text);
<https://www.w3.org/TR/png-3/>. libpng manual, <http://www.libpng.org/pub/png/libpng-manual.txt>.
libjpeg-turbo, `libjpeg.txt` of its source. International Color Consortium, ICC.1:2001-04, File
Format for Color Profiles, sections 6.1 to 6.5 and annexes A.3.1.1, B.4 and E.1.2;
<https://www.color.org/ICC_Minor_Revision_for_Web.pdf>. IEC 61966-2-1:1999, Multimedia systems
and equipment, Colour measurement and management, Part 2-1: Default RGB colour space, sRGB.
