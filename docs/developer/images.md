<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Images

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM docs/architecture.md 1444-1461 -->

An image in memory (`starbench::Image`) holds 32-bit floating-point samples, stored planar: one
contiguous plane per channel, the planes one after the other in a single buffer. Within a plane the
rows run from the top row to the bottom row, each from left to right. Any number of channels is
possible; 1 (mono) and 3 (RGB) are the common cases. The nominal sample range is 0 to 1. Values
outside it and NaN are kept as they are; the image itself never clamps.

Statistics per channel (`starbench/statistics.h`, `starbench-cli stats`) count the finite samples
and ignore NaN and infinities: minimum, maximum, mean and standard deviation, summed in double
precision in a fixed order, and the exact median and median absolute deviation (MAD), found by radix
selection rather than by sorting a copy of the samples. They are the same with any number of
threads.
Options add further statistics, a region, a mask and a range ("Image statistics" below).

Each image carries its metadata: the header keywords in file order (name, a value that is logical,
integer, real, string or none, and a comment), including COMMENT and HISTORY entries, an
optional ICC profile as opaque bytes, and an optional display function. Keywords that only
describe how the samples are stored, such as BITPIX, NAXISn, BZERO and BSCALE in FITS, are not
kept; writers generate them.

<!-- MOVED FROM docs/architecture.md 1545-1577 -->

- **Row order:** FITS has no rule for it. The ROWORDER keyword (`'TOP-DOWN'` or `'BOTTOM-UP'`, a
  convention documented by Siril and N.I.N.A.) is honoured when present; without it the first row in
  the file is taken as the top row, which a load option can change. Starbench writes FITS files top
  row first and says so with `ROWORDER = 'TOP-DOWN'`.
- **Saving** writes a temporary file next to the target and renames it over the target at the end,
  so a failed save leaves an existing file untouched. Progress reaches 100% after the rename.
  FITS counts chunks of samples, TIFF counts strips and XISF tracks encoding and writing. A
  project counts its work in the time it is expected to take (`io/save_progress.h`, with costs per
  byte measured by `engine_benchmark save`): loading snapshots not read yet, hashing and copying
  the composite, compressing each subblock (by its compressed share, learnt as the blocks are
  written), the disk, and, where asked (`digest`), reading the file back for its SHA-256 digest
  before it takes its name; a picture saved with its digest shares its progress between writing
  and that reading in the same way. The blocks of a snapshot still in the project's file count
  by the size its file gives, which the first pass over the header learns. Where the system can
  write parts of a file, which `DiskPieces` asks before anything is written, a project goes to
  the disk in pieces of 64 MiB while it is written, so that the wait for the disk is spread over
  the writing: on Linux `sync_file_range` starts the writing of each piece and later waits for
  it, which promises nothing about the file's metadata or the device's own cache. The final
  flush is `fsync` of the file (or the system's equivalent), which on some systems does not
  reach the device's cache either; the rename after it is not made durable by a flush of the
  folder. Elsewhere the progress counts the final flush with all of the file from the start.
  Once pieces go to the disk, every failed call fails the save at once, one a signal
  interrupted (`EINTR`) too: the system keeps the mark of a failed write with the open file,
  shared by duplicates of its descriptor, and a call that reports it can take it, so that the
  final flush through the same open file, or the same call asked again, no longer reports it.
  Only the probe on the still empty file is asked again after an interruption. A failed save
  tries to remove its temporary file. The digest cost follows
  the SHA-256 implementation chosen at run time. File digests and XISF SHA-256 checksums share
  `external/sha256.h`, which passes whole blocks directly to the processor's SHA instructions
  (x86-64 with SHA, SSSE3 and SSE4.1, or AArch64 with SHA-2) or to the portable rounds; a
  compiler that does not take those instructions, and a universal build for Apple, get the
  portable rounds alone.
- **Errors** are reported as `ImageIoError`, with a message that names the file and the problem.

<!-- MOVED FROM docs/architecture.md 1698-1708; 1709-1710 segments 1, 3; 1711-1724 -->

Header inspection refuses developed colour images such as linear RGB DNG, Foveon sensors,
floating-point samples and sensors with a grid turned by 45 degrees. It also checks the decoder
LibRaw chose. Integer Deflate DNG is unsupported. Sony ARW with Compression 7 and one 14-bit
sample per pixel needs a decoder that can follow tile offsets and place each cell of 2 × 2
pixels. A single scan in row order can use the general lossless JPEG decoder. Panasonic RW2
with RawFormat 8 needs its own decoder. LibRaw 0.22.3 selects the camera decoders for files
such as those of the Sony ILCE-1 and Panasonic DC-GH6 where 0.21.5 selects unsuitable ones.
Unsupported formats and damaged data give `ImageIoError`.

For DNG mosaics with one sample per pixel, `engine/src/io/dng_mosaic.cpp` reads uncompressed
samples of 8 to 16 bits and JPEG compression 7. It reads each tile or strip at its own offset
and checks that it is whole. Sub-tile blocks and interleaved rows or
columns are refused at inspection. `lossless_jpeg.cpp` accepts only lossless JPEG process 14 with
Huffman coding (ITU-T T.81, annex H), in a single scan without subsampling or a point transform.
Rows cannot be read singly from raw files, so Integration, Drizzle Integration and
`combine_frames` decode each frame once into a temporary file (`decode_indirect_frames`).
The decoded numbers occupy two bytes per pixel of the whole sensor, including masked pixels.
Preview memory estimates include them and the DNG reader checks LibRaw's raw memory limit before
allocating them.

DNG tiles and strips run on the threads of the execution context and check for cancellation between
rows. LibRaw's loops over parts of CR3, compressed RAF and RawFormat 8 RW2 also use the context's
thread limit. They run in parallel only where LibRaw is built with OpenMP, since only then does
it guard its memory and file. A cancellation sets LibRaw's cancellation flag. Decoders that check
it between rows can stop there. A CR3 plane or compressed RAF strip already started runs to its
end before cancellation takes effect.

## Reading files on several threads

<!-- MOVED FROM docs/architecture.md 1631-1649 segment 2 -->

Where
the samples of an image lie in the file without compression (FITS, XISF data blocks attached to the
file, and TIFF strips and tiles without compression), a whole image is read by up to 16 threads at
once, each through a file of its own, a few MiB at a time: straight into the image where the file
holds 32-bit floating point samples as the image does (the usual XISF master, and TIFF strips of one
sample per pixel in Orientation 1), through small buffers where they are converted. Compressed TIFF
strips and tiles, and uncompressed ones with FillOrder 2, are decoded by libtiff on several threads
at once, each through a libtiff handle of its own, since a handle must not be shared. The decoded
strips or tiles held at once take at most an eighth of the image's memory (or 4 MiB); only a file
whose single compressed strip or tile is larger than that, such as a whole image in one compressed
strip, is read by libtiff row by row (or tile by tile) on one thread. Every way gives the same
samples, bit for bit (tested for every layout against reading row by row on one thread), and a file
that changes while it is read fails with `ImageIoError`. A file of some hundred megabytes then opens
in the time its memory takes to be filled, and a compressed one about ten times faster than on one
thread. libXISF, libtiff and LibRaw are optional at build time: they are built by default and can be
left out with the CMake options `STARBENCH_WITH_XISF`, `STARBENCH_WITH_TIFF` and
`STARBENCH_WITH_RAW`; a build without them
still recognises such files and reports them as not supported by the build (project files need XISF
as well).
