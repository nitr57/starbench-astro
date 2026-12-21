<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Annotation data

This page holds text moved from the former documentation and is not rewritten yet.

## Annotation

<!-- MOVED FROM docs/architecture.md 8881-8983 -->

- **Objects** (`starbench/annotation.h`, `object_list.cpp`, `object_catalogue.cpp`). A
  `SkyObject` has a kind (thirteen: galaxy, galaxy group, open and globular cluster, cluster
  with nebula, planetary, emission and reflection nebula, nebula of unknown kind, dark nebula,
  supernova remnant, star, other), a
  designation, further designations, a common name, a position (ICRS degrees), the axes in
  arcminutes, the position angle, a magnitude and the constellation. The parameter `objects`
  holds them as text, one line of eleven fields separated by `|` (written and read in the C
  locale; a mistake is reported with its line and offset, which the form marks). The catalogue is
  read from four files that are downloaded, never shipped: OpenNGC's `NGC.csv` and
  `addendum.csv` (by the names of their header columns; `Dup` and `NonEx` rows left out, single
  and double stars only with a Messier number or a name; designations normalised to "NGC 224",
  "IC 434", "M 31", "C 30"; common names without a leading "the" and with Greek letters for the
  Bayer abbreviations; three entries corrected by a table that gives each reason),
  `IAU-CSN.txt` (by its tokens read back from the date column, so that
  names with spaces stay whole) and `ybsc5.gz` (fixed columns; Bayer letters in Greek with the
  index raised, Flamsteed numbers; the IAU's name joins the star of its HR number). Each file is
  pinned by length and SHA-256 (`object_catalogue_files`); `download_object_catalogue` fetches
  the missing ones through an `HttpTransport` (`get_part`), refuses one that differs and stores
  each atomically; `install_object_catalogue_files` recognises files given by hand by their
  checksum. `open_object_catalogue` reads a complete folder once and keeps it while the files'
  times and sizes stay; its error says how to download. `field_object_list` gives the objects
  within the field's radius times 1.25 plus 0.05 degrees, which a layer keeps, so that a crop or a
  rotation afterwards still finds them.
- **Optional sets** (`catalogue_sets.*`, `sky_frames.*`). Further catalogues, each a set of files
  of VizieR (CDS, Strasbourg) fetched from its mirror at `vizier.cfa.harvard.edu` with the same
  pins, atomic storing and checksums of hand-given files as the catalogue, each with its ReadMe
  (`object_catalogue_sets`): Sharpless VII/20, van den Bergh VII/21, Barnard VII/220A, Lynds
  VII/9 (bright) and VII/7A (dark), the Strasbourg-ESO planetary nebulae V/84, Arp VII/192,
  Hickson VII/213, UGC VII/26D and Abell VII/110A; `constellations` (VI/49) holds the boundaries,
  no objects, and `constellation_lines` the figure lines (below), no objects either. Each table is
  read by the byte columns its ReadMe gives. Positions of B1875
  (Barnard) and B1950 (Sharpless, Hickson, UGC, Abell, Strasbourg-ESO) are precessed to J2000 with
  the IAU 1976 angles (J. H. Lieske et al., A&A 58 (1977) 1-16, in the form of J. Meeus,
  Astronomical Algorithms, 2nd ed., 1998, ch. 21), from the Besselian epoch's Julian date; the
  E-terms of aberration of FK4, under an arcsecond, are left out, which the tables' own precision
  (to the minute of arc or the tenth of a degree) does not show. Galactic positions (Lynds, van
  den Bergh) are turned into ICRS by the matrix of the Hipparcos catalogue (ESA SP-1200, 1997,
  vol. 1, section 1.5.3). Van den Bergh's nebulae take the J2000 position of the star that lights
  them, from the Bright Star Catalogue, where its HD number is there. Sizes: Lynds's dark clouds
  from their area as a circle; Abell's clusters as 1.7 Mpc (Abell's radius for h = 1, so 2 × 1.7
  / z degrees in this approximation, at most 3 degrees), with the median redshift of the cluster's
  distance class where it has none; the Strasbourg-ESO nebulae from the diameters table. Kinds:
  Sharpless emission nebula, Lynds bright nebula of unknown kind, Lynds and Barnard dark nebula,
  van den Bergh reflection nebula, Arp, UGC galaxy, Hickson and Abell group or cluster of galaxies,
  Strasbourg-ESO planetary nebula. **Cross-identification** (`cross_identify`), applied set by set
  to the objects read so far: an entry is the same object as one already there when they share a
  designation (Arp's numbers excepted, which name a member as much as a pair) and their sizes are
  within a factor of 3; else when it is of the same family (bright nebulae; dark nebulae;
  galaxies; groups and clusters of galaxies; planetary nebulae) within the larger of the set's
  positional precision (van den Bergh 4', Lynds, Barnard, UGC and Abell 1', the others 0.5') and
  a quarter of the smaller size, the sizes within a factor of 2.5, nearest first. The object keeps
  its designation and gains the other as a further designation, and takes the size, angle and
  magnitude it lacks; an entry without a match is added before the stars. So the designation an
  object is labelled with is the best known: Messier, then NGC and IC, then the order of the sets.
  `field_object_list` writes the sets it used in a header line ("# catalogues: sharpless, ldn"),
  which `object_list_sets` reads, so that a layer whose kept objects come from other sets than
  its parameter `catalogues` names is settled again. The credit line names a set where an object
  in the picture carries one of its designations (`set_designation_prefix`, such as "Sh 2-").
- **Constellations** (`constellations.*`). The boundaries of VI/49 (`bound_18.dat`, after
  Delporte 1930): corners at the equinox of B1875 by constellation, each edge a meridian or a
  parallel of 1875. `field_constellation_list` keeps the outlines near the field as the text of
  the parameter `constellations` (an abbreviation and the corners, in hours and degrees, per
  line). Whether a position lies in an outline is found at B1875 by counting the parallel edges
  north of it (with the pole's outline, Ursa Minor, the other way round). The borders are the
  edges, split where another outline has a corner and each drawn once, followed in steps of about
  twelve pixels at B1875 and precessed point by point, so that a parallel of 1875 is drawn as the
  arc it is on the sky.
- **Figure lines** (`constellations.*`, the set `constellation_lines` of `catalogue_sets.cpp`).
  The stick figures of the constellations are those of the IAU's constellation charts, made with
  Sky & Telescope (R. Sinnott and R. Fienberg; the figures by A. MacRobert after H. A. Rey) and
  published by the IAU under CC BY 4.0, as d3-celestial (O. Frohn, BSD-3-Clause) gives them in
  `data/constellations.lines.json`: GeoJSON, a feature per constellation with its IAU abbreviation
  as `id`, a `MultiLineString` of the stars each line joins (longitude for right ascension, from
  -180 to 180 degrees, so that 12h to 24h stand below zero; latitude for declination; J2000, as
  the file's readme states), and a `rank` that is not used. Serpens comes as two features, its
  head and its tail, which are read as one figure of two lines; no other constellation is in
  parts. The file is fetched from the release tag v0.7.32 at `raw.githubusercontent.com`, with
  the data readme and the licence of the repository, pinned by length and SHA-256 like every set,
  and never compiled in. `read_constellation_lines` brings longitudes below zero to 0..360 and
  refuses, naming the feature, a file that is no JSON, has no list of features, names no
  constellation, has a feature without lines (neither `MultiLineString` nor `LineString`), a line
  of fewer than two stars or a star that is not a longitude and a latitude in degrees, or holds
  no figure. `field_figure_list` keeps the lines that pass within the margin of
  `field_object_list` as the text of the parameter `figures` (per row an abbreviation and the
  stars in hours and degrees, to a millionth; the rows of one constellation follow each other),
  narrowing the margin where the text would exceed `maximum_figure_list_length`; a field no line
  reaches keeps `figure_list_none`, so that the parameter counts as kept. Which lines pass near
  is decided on the sphere (`arc_distance`: the distance to the great-circle arc, or to its
  nearer end), so that a line across right ascension 0 or over a pole is found as any other.
- **Letters** (`glyph_table.cpp`, `text.*`). The outlines, advances and kerning of the characters
  Annotation uses, from Inter Regular and Medium and Noto Serif Italic (OFL-1.1), generated by
  `make_glyph_table.py` from the font files, whose checksums it checks; the table carries a
  checksum that a test recomputes. A face without a character takes it from the next (Greek
  letters from Noto Serif). `lay_out` turns a line into contours in pixels, quadratic segments
  flattened to 0.05 pixels, with kerning and 0.06 em more space between two capitals. A table
  rather than FreeType: no library to build on every platform, the same letters everywhere,
  and a few hundred glyphs suffice.
- **Drawing** (`raster.*`). Paths of polygon contours are filled with the non-zero rule by exact
  coverage along x and 16 lines per pixel along y; a stroke is a path of quads and discs; a halo
  is the coverage grown by a Euclidean distance transform (P. F. Felzenszwalb and D. P.
  Huttenlocher, "Distance Transforms of Sampled Functions", Theory of Computing 8 (2012) 415-428)
  and painted under all lines and letters at once, so that halos never cover a line. A mono
  picture gets the luminance of the colours.

## Tests of the figure lines

<!-- MOVED FROM docs/architecture.md 9173-9194 -->

- **Tests of the figure lines** (`tests/annotation_figures_test.cpp`, all with invented figures;
  no file of the set is in the repository). The reading at J2000 (a longitude below zero), the
  merging of Serpens, and each refusal with its reason; the text of `figures` and its mistakes;
  arcs across right ascension 0 and over the pole; in the picture, on a field of 33 by 22
  degrees with a line that runs behind the camera and one wholly behind it, that every point lies
  in the frame and on its arc and that the middle of every segment does too (a segment through
  the point at infinity would not); a line through the pole drawn through it; the gap at a star,
  unmarked and marked; the order of painting (where a marker or label is opaque, which is where
  it does not change with the sky below, the line changes nothing); Chart's default and the
  setting in Quiet and Poster; the legend; a step that keeps its figures and replays without the
  file, and an older step without the parameters, which draws no lines; the messages without the
  file; the set's download through a replaced transport; and the credit. The command line, Python
  and the MCP tools are tested once each.
  The grid is ticks of 0.45 em on the frame (outwards at the top and bottom, inwards at the
  sides), with right ascension above the frame and declination inside its left edge where no
  leader or marker is. The caption below: the title in the serif italic at 1.7 em, the
  designation beside it, then columns with headers in small capitals (centre, field,
  orientation, date, optics, exposure, image credit), the credit line, and at its right the
  compass and the scale bar. Figure lines, chosen, are thinner (0.05 em) and fainter (0.45) than
  in the other styles, stop short of the stars as there (a callout's brackets or ring count as
  its marker), and take no part in the layout of callouts and leaders. Painting order: borders,
  figure lines, margins, hairline, ticks, halo, lines, letters.

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 9219-9239 segments 1, 2 reworded, 3, 4 reworded, 5, 6 reworded, 7, 8, 9 -->

Sources of the figure lines. The data: O. Frohn, d3-celestial, release tag v0.7.32 of 2020-09-13
(BSD-3-Clause), `data/constellations.lines.json` (last changed 2020-03-20) and `data/readme.md`,
https://github.com/ofrohn/d3-celestial, whose readme names the IAU's charts as the source of the
lines, with some lines changed by its author; its issues 161 and 162, where the author answered
on 2026-12-04 that the IAU's data are credited under their own licence, CC BY 4.0, in the short
form the program uses, without naming the lines he changed; the
IAU's page of the constellations
(https://www.iau.org/public/themes/constellations/, read in the Internet Archive's copy of
2025-01-08, the page itself being gone) and its copyright page (copy of 2024-12-17). Read:
Siril (Team free-astro, GPL-3.0-or-later; its documentation of annotations,
https://siril.readthedocs.io/en/latest/astrometry/annotations.html, and `data/constellations.csv`
with `src/io/annotation_catalogues.c` of its repository); Seti Astro Suite Pro
(Franklin Marek, GPL-3.0, commit f7ae9f4 of 2026-12-09,
`src/setiastro/saspro/skychart_engine.py` and the data readme beside it). Starbench takes d3-celestial's lines because their origin and licence are
stated by their source; no code of either program was used. Read as well, nothing taken: Andrés
del Pozo and Pleiades Astrophoto S.L., "PixInsight Reference Documentation | AnnotateImage",
generated 2026-09-16, https://pixinsight.com/doc/scripts/AnnotateImage/AnnotateImage.html.
The [d3-celestial data inventory][sky-lines] lists the constellation lines separately.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15173 -->

[sky-lines]: https://github.com/ofrohn/d3-celestial/blob/master/readme.md
