<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star catalogue files

Starbench keeps catalogue stars on disk in a folder of small binary files, one for each tile of the sky.
There are two such folders: the local catalogue, which you fill yourself, and the cache, which fills as you
work. [Star catalogue](../user/star-catalogue.md) in the user guide says how to use them, and
[Star catalogue](../procedures/star_catalogue.md) how a process gets its stars from them. The origin and the
terms of the data stand in [Distribution review of bundled data](../data-licences.md) and
[Licensing](../licensing.md#star-catalogue-data).

## Format

**The catalogue format, version 1.** The local catalogue and the cache have the same format, so
tiles can be copied from one to the other. A folder holds:
- `starbench-catalogue.txt`, the marker: the lines `Starbench star catalogue`, `format 1`,
  `catalogue Gaia DR3`, `tiles HEALPix nested order 6`. A folder whose marker names another
  format is refused, never overwritten.
- `tiles/<index / 256>/<index>.stars` for each tile that was fetched (also when it has no star),
  and `tiles/<index / 256>/<index>.spectra` for the spectra fetched in it.

All numbers are little-endian; reals are IEEE 754.

| `.stars` header (64 bytes) | |
| --- | --- |
| 0 | magic `SBSTARS1` (8 bytes) |
| 8 | u16 version (1), u16 header size (64), u16 record size (52), u8 order (6), u8 0 |
| 16 | i64 tile index |
| 24 | u64 number of records |
| 32 | f64 complete through G (every source of the tile with G up to this is there) |
| 40 | f64 epoch of the positions (2016.0) |
| 48 | i64 time of the fetch (seconds since 1970, UTC; 0 if unknown) |
| 56 | u32 catalogue (1: Gaia DR3), u32 origin (0: not recorded, 1: the Gaia archive, 2: VizieR, 3: the files of Gaia DR3 for bulk download) |

A `.stars` record (52 bytes), sorted by G and then source_id: i64 source_id, f64 ra, f64 dec
(degrees), f32 parallax (mas), f32 pm_ra (mas/yr, times cos dec), f32 pm_dec (mas/yr), f32 G,
f32 BP, f32 RP (NaN where Gaia has no value), u32 flags (bit 0: Gaia has a sampled spectrum).

A `.spectra` file has a header of 32 bytes (magic `SBSPECT1`, u16 version 1, u16 header size 32,
u16 samples 343, u8 order 6, u8 origins (bit 0 the Gaia archive, bit 1 VizieR, bit 2 the files
of Gaia DR3 for bulk download, none: not recorded),
i64 tile index, u64 number of records) and records of 2752
bytes sorted by source_id: i64 source_id, f32[343] flux, f32[343] flux error. Files are written
to a temporary name and renamed, so a reader never sees half a file; a file of the wrong size or
magic counts as missing and is fetched again. The origins take bytes that were 0 and that
readers of format 1 skip, so files written before they were recorded read alike, as not recorded.

## Example

The files of tile 12345, whose number divided by 256 gives the folder 48:

```text
starbench-catalogue.txt
tiles/48/12345.stars
tiles/48/12345.spectra
```

With two stars and the spectrum of one of them, `12345.stars` has 64 + 2 · 52 = 168 bytes and
`12345.spectra` has 32 + 2752 = 2784 bytes.

## Values of a spectrum

The samples of a spectrum belong to the wavelengths 336, 338, 340 … 1020 nm. Flux and error are in
W m<sup>-2</sup> nm<sup>-1</sup>.

## Writing

- The marker is written with the first tile.
- A temporary file has the name of the file with `.tmp-` and two numbers after it. A program that lists the
  folder should skip such names.
- If a file cannot be written, the step ends with "cannot create the catalogue folder …" or "cannot write
  the catalogue file …".

## Reading

- A marker with another first line is refused: "… is not a Starbench star catalogue (its
  starbench-catalogue.txt is of another kind)". A marker with another format is refused with "the star
  catalogue in … has the format 2, which this version of Starbench cannot read".
- A folder without a marker, or whose marker has no line `format`, is taken: each file says itself what it
  holds, and is checked as follows.
- A `.stars` file is used only if its magic, version, sizes, order, epoch and catalogue are those of the
  table, the tile index is that of its name, the magnitude at 32 is a finite number, and its size fits the
  number of records. All its positions must have a right ascension from 0 to below 360 and a declination from
  -90 to 90.
- A `.spectra` file is used only if its magic, version, sizes, order and tile index are right and its size
  fits the number of records.
